// 2: a grade: (a chave em 16 bits, entra na ordem?). Entra onde  máscara suavizada · (1 − recomeços) > sorteio da linha.
uniform highp usampler2D uMascara;   // limiar.frag depois das seis caixas
uniform float uCelula;               // a célula dos recomeços, em px da composição (0 = sem)
uniform float uEscala;               // a prévia reduzida
out uvec4 fragColor;

const float DENSIDADE = 0.735;       // medido: recomeços por célula, em média (Poisson)

/**
 * Os recomeços que caem no pixel: pontos soltos espalhados com peso bilinear (soma 1 nos quatro pixels). A regra e a
 * quantidade são as medidas; o lugar de cada um vem de um sorteio nosso.
 */
float recomeco(ivec2 p) {
    if (uCelula <= 0.0) return 0.0;
    vec2 m = vec2(p) + 0.5 - vec2(uTamanho) * 0.5;
    float lado = uCelula * uEscala;
    ivec2 c0 = ivec2(floor((m - 1.0) / lado)), c1 = ivec2(floor((m + 1.0) / lado));
    float s = 0.0;
    for (int y = c0.y; y <= c1.y; y++) for (int x = c0.x; x <= c1.x; x++) {
        uint h = embaralha(uint(x + 40000)) + uint(y + 40000);
        float u = sorteio(h, uint(uSemente), 0u), acum = exp(-DENSIDADE), parte = acum;
        for (int i = 1; i < 8 && u > acum; i++) {
            parte *= DENSIDADE / float(i);
            acum += parte;
            // na prévia reduzida cada ponto corta mais linhas: vão menos pontos
            if (uEscala < 1.0 && sorteio(h, uint(uSemente), uint(3 * i + 90)) > uEscala) continue;
            vec2 q = (vec2(x, y) + vec2(sorteio(h, uint(uSemente), uint(3 * i + 1)), sorteio(h, uint(uSemente), uint(3 * i + 2)))) * lado;
            vec2 w = max(1.0 - abs(m - q), 0.0);
            s += w.x * w.y;
        }
    }
    return min(s, 1.0);
}

void main() {
    ivec2 p;
    int linha;
    bool ultimo;
    if (!elemento(ivec2(gl_FragCoord.xy), p, linha, ultimo)) { fragColor = uvec4(0u); return; }
    float m = uintBitsToFloat(texelFetch(uMascara, p, 0).r);
    bool entra = !ultimo && m > 0.0 && m * (1.0 - recomeco(p)) > sorteDaLinha(int(floor(float(linha) / uEscala)), 7u);
    fragColor = uvec4(uint(floor(clamp(chave(camada(p)), 0.0, 1.0) * 65280.0 + 0.5)), entra ? 1u : 0u, 0u, 0u);
}
