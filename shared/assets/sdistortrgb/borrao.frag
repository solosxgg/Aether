// S_DistortBlur no buffer da cadeia (05/12/2026). A receita (texto na sapphire_ae.dll, `Distort_Blur`):
//     g   = gira(Amount Rel · grad(brilho da Lente, Blur Lens, Blur Lens + 0,1), Rotate Blur Dir)    (o campo.frag, Amount 1)
//     saída = blur_warp(mipmap(Fonte, Wrap, 0), xy + g · (Warp Amount − Blur Amount/2), xy + g · (Warp Amount + Blur Amount/2),
//                       [1 1], 1, Wrap, Subpixel)
// O `blur_warp` é o do S_BlurMoCurves (lido do código, 0x180928700): a reta de uma ponta à outra em passos INTEIROS do eixo
// em que ela anda mais, com interpolação linear no outro; a primeira e a última coluna pesam 1 − fração; até 1000 passos;
// parada, uma leitura bilinear. Pesos [1 1] = todos iguais. A borda é dobrada UMA vez, na ponta do COMEÇO (medido: no S_BlurMoCurves é
// a do fim), e a reta sai dali com a mesma diferença. Partes copiadas de effects/sapphire-blur-mo-curves.xml.
// Fora do retângulo da camada, o buffer passa como estava.
uniform highp usampler2D uCampo;    // RG32UI: o g em unidades do Sapphire (campo.frag)
uniform vec2 uPontas;               // (Warp Amount − Blur Amount/2, Warp Amount + Blur Amount/2)
uniform float uRazao;               // f32(H/W)
uniform ivec2 uModo;                // Wrap X, Y: 1 = No, 2 = Tile, 3 = Reflect
uniform bool uSubpixel;
uniform int uMaxPassos;             // 512 (parado e na exportação) ou menos na prévia em movimento
out vec4 fragColor;

const int MAX_PASSOS = 1000;

int voltas(int n) { return uTamanho.x > 0 ? n : 0; }

/** A borda de um índice de pixel: 0 nada, 1 ladrilho, 2 espelho em volta do índice 0 e do índice n (medido). */
int dobrar(int i, int n, int modo) {
    if (i >= 0 && i < n) return i;
    if (modo == 1) { i = i - (i / n) * n; return i < 0 ? i + n : i; }
    if (modo == 2) {
        int p = 2 * n;
        int m = i - (i / p) * p;
        if (m < 0) m += p;
        if (m > n) m = p - m;
        return min(m, n - 1);
    }
    return i;
}

/** O pixel (i, j) da camada (j = 0 no TOPO), pré-multiplicado. */
vec4 pixel(ivec2 i) {
    int y = uDePe ? uTamanho.y - 1 - i.y : i.y;
    vec4 c = texelFetch(uEntrada, uOrigem + ivec2(i.x, y), 0);
    return vec4(c.rgb * c.a, c.a);
}

vec4 parado(vec2 p, ivec2 T, ivec2 md) {
    vec2 b = floor(p), f = p - b;
    vec4 soma = vec4(0.0);
    for (int k = 0; k < 4; k++) {
        ivec2 i = ivec2(b) + ivec2(k & 1, k >> 1);
        if ((md.x == 0 && (i.x < 0 || i.x >= T.x)) || (md.y == 0 && (i.y < 0 || i.y >= T.y))) continue;
        float w = ((k & 1) == 1 ? f.x : 1.0 - f.x) * ((k >> 1) == 1 ? f.y : 1.0 - f.y);
        soma += w * pixel(ivec2(dobrar(i.x, T.x, md.x), dobrar(i.y, T.y, md.y)));
    }
    return soma;
}

vec4 ponto(bool emx, int iu, int it, int tf, ivec2 T, ivec2 md) {
    int nu = emx ? T.x : T.y, nt = emx ? T.y : T.x;
    int mu = emx ? md.x : md.y, mt = emx ? md.y : md.x;
    if (mu == 0 && (iu < 0 || iu >= nu)) return vec4(0.0);
    if (mt == 0 && (tf < -1 || tf >= nt)) return vec4(0.0);
    iu = dobrar(iu, nu, mu);
    it = mt == 0 ? clamp(it, 0, nt - 1) : dobrar(it, nt, mt);
    return pixel(emx ? ivec2(iu, it) : ivec2(it, iu));
}

vec4 reta(vec2 p0, vec2 p1, ivec2 T, ivec2 md) {
    vec2 d = p1 - p0;
    if (d.x == 0.0 && d.y == 0.0) return parado(p0, T, md);
    bool emx = abs(d.x) >= abs(d.y);
    float u0 = emx ? p0.x : p0.y, u1 = emx ? p1.x : p1.y;
    float t0 = emx ? p0.y : p0.x, t1 = emx ? p1.y : p1.x;
    bool sobe = u1 > u0;
    float a = sobe ? floor(u0) : ceil(u0), b = sobe ? ceil(u1) : floor(u1);
    float fa = abs(u0 - a), fb = abs(b - u1), passo = sobe ? 1.0 : -1.0;
    int n = min(int(abs(b - a) + 0.5) + 1, 1000);
    float incl = (t1 - t0) / (u1 - u0);
    int teto = max(uMaxPassos, 1);
    int salto = (n + teto - 1) / teto;
    int m = (n + salto - 1) / salto;
    vec4 soma = vec4(0.0);
    float pesos = 0.0;
    for (int j = 0; j < voltas(m); j++) {
        int k = j * salto;
        float u = a + passo * float(k);
        float t = t0 + (u - u0) * incl;
        float w = 1.0;
        if (n > 1) {
            if (k == 0) w *= 1.0 - fa;
            if (k == n - 1) w *= 1.0 - fb;
        }
        float tf = floor(t), ft = t - tf;
        int iu = int(u), it = int(tf);
        if (!uSubpixel) { ft = 0.0; it = int(floor(t + 0.5)); tf = float(it); }
        soma += w * mix(ponto(emx, iu, it, it, T, md), ponto(emx, iu, it + 1, it, T, md), ft);
        pesos += w;
    }
    return pesos > 0.0 ? soma / pesos : vec4(0.0);
}

float antes(float c, float n, int modo) {
    if (modo == 1) return c - floor(c / n) * n;
    if (modo == 2) {
        float q = floor(c / n), r = c - q * n;
        return mod(q, 2.0) == 1.0 ? n - r : r;
    }
    return c;
}

void main() {
    ivec2 f = ivec2(gl_FragCoord.xy) - uOrigem;
    if (f.x < 0 || f.y < 0 || f.x >= uTamanho.x || f.y >= uTamanho.y) {
        fragColor = texelFetch(uEntrada, ivec2(gl_FragCoord.xy), 0);
        return;
    }
    ivec2 T = uTamanho;
    int r = uDePe ? T.y - 1 - f.y : f.y;
    vec2 g = uintBitsToFloat(texelFetch(uCampo, ivec2(f.x, r), 0).rg);
    // unidades do Sapphire -> índices de pixel (x de −1 a 1 na largura, y para cima)
    float meia = 0.5 * float(T.x);
    vec2 p = vec2(float(f.x), float(r));
    vec2 desl = vec2(g.x, -g.y) * meia;
    vec2 p0 = p + desl * uPontas.x;
    vec2 p1 = p + desl * uPontas.y;
    ivec2 md = uModo - 1;
    // a ponta do COMEÇO (Warp − Blur/2) é dobrada uma vez para dentro; a reta sai dali com a mesma diferença (rodada 31)
    vec2 q0 = vec2(antes(p0.x, float(T.x), md.x), antes(p0.y, float(T.y), md.y));
    p1 = q0 + (p1 - p0);
    p0 = q0;
    vec4 soma = reta(p0, p1, T, md);
    float alfa = min(soma.a, 1.0);
    vec4 o = alfa > 0.0 ? vec4(min(soma.rgb / alfa, vec3(1.0)), alfa) : vec4(0.0);
    fragColor = floor(clamp(o, 0.0, 1.0) * 255.0 + 0.5) / 255.0;
}
