// S_DistortRGB — 1..6: uma das três caixas de um eixo do borrão da lente (o desfoque do Sapphire medido no S_Glow e no
// S_DistortChroma): largura inteira W -> raios que somam W ((W + 2 − i) div 3); de W para W + 1 só a caixa W mod 3
// cresce, e a largura quebrada pesa as duas pontas novas. Borda espelhada repetindo o pixel da borda (abc|cba).
uniform highp usampler2D uEntradaF;   // RG32UI, o brilho até aqui
uniform bool uVertical;
uniform int uQual;                    // 0, 1, 2
uniform float uLargura;               // a largura do borrão em px (Blur Lens × a escala da prévia)
out uvec4 fragColor;

const int RAIO_MAX = 400;

int espelhar(int i, int n) {
    if (i >= 0 && i < n) return i;
    int p = 2 * n;
    i = i - (i / p) * p; if (i < 0) i += p;
    return i < n ? i : p - 1 - i;
}

float ler(ivec2 p) { return uintBitsToFloat(texelFetch(uEntradaF, p, 0).r); }

void main() {
    ivec2 p = ivec2(gl_FragCoord.xy);
    float w = max(uLargura, 0.0);
    float a = floor(w);
    float f = w - a;
    int ai = int(a);
    int r = (ai + 2 - uQual) / 3;
    if (ai - (ai / 3) * 3 != uQual) f = 0.0;
    r = min(r, RAIO_MAX);
    float dentro = (1.0 - f) / float(2 * r + 1) + f / float(2 * r + 3);
    float ponta = f / float(2 * r + 3);
    int n = uVertical ? uTamanho.y : uTamanho.x;
    int x = uVertical ? p.y : p.x;
    // Precisão: o gradiente deste borrão é ampliado dezenas de milhares de vezes (Amount 3 em 640 px: ×80 000), então a
    // soma é dos DESVIOS em relação ao pixel do centro (números pequenos), em blocos de 16, com o peso aplicado uma vez:
    // c0 + dentro · Σ(v − c0) + ponta · Σpontas(v − c0) é a mesma média, porque (2r + 1) · dentro + 2 · ponta = 1.
    // Somar peso · v termo a termo errava 1,8e-6 no brilho (0,13 px de campo); conferido em tools/sdistortrgb (gpu.py).
    float c0 = ler(p);
    float dentroSoma = 0.0;
    float bloco = 0.0;
    int noBloco = 0;
    // Os limites são os do raio de verdade: com o teto constante (−400..400 e `break`) o compilador do Adreno podia
    // desenrolar as 801 voltas (ver o warp.frag). A mesma soma, na mesma ordem.
    for (int d = -r; d <= r; d++) {
        int k = espelhar(x + d, n);
        bloco += ler(uVertical ? ivec2(p.x, k) : ivec2(k, p.y)) - c0;
        noBloco++;
        if (noBloco == 16) { dentroSoma += bloco; bloco = 0.0; noBloco = 0; }
    }
    dentroSoma += bloco;
    float soma = c0 + dentroSoma * dentro;
    if (ponta > 0.0) {
        int k1 = espelhar(x - r - 1, n);
        int k2 = espelhar(x + r + 1, n);
        float pontas = (ler(uVertical ? ivec2(p.x, k1) : ivec2(k1, p.y)) - c0) + (ler(uVertical ? ivec2(p.x, k2) : ivec2(k2, p.y)) - c0);
        soma += pontas * ponta;
    }
    fragColor = uvec4(floatBitsToUint(soma), 0u, 0u, 0u);
}
