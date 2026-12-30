// S_EmbossGlass no buffer da cadeia (medido no After Effects: tools/sapphire5c/benchmark/vidro.py). O relevo é o campo do
// S_DistortRGB (campo.frag, com Bumps Scale no lugar do Amount) e serve às duas contas:
//   a imagem: `Steps` leituras em xy + campo · Distort Amount · t, t de +Warp Blue a −Warp Red, com as tendas do S_DistortChroma;
//             com Filter, cada leitura é a do S_WarpBubble (rip-map), com o nível misturado em reta entre o da ponta azul
//             e o da ponta vermelha (o das COORDENADAS inteiras, com a identidade);
//   a luz:    N = normalize(−campo, 1), l = normalize(Light Dir, 0,5); cor = (imagem · máx(N·l, 0) + brilho) · luz,
//             brilho = máx(2 (N·l) N.z − l.z, 0)^(8/Hilight Size) · Hilight Brightness;   alfa = o da camada, sem deformar.
uniform highp usampler2D uCampo;    // RG32UI: campo.frag
uniform float uRazao;               // f32(H/W)
uniform ivec2 uModo;                // Wrap X, Y: 1 = No, 2 = Tile, 3 = Reflect
uniform bool uFiltro;
uniform vec2 uMaxNivel;
uniform highp usampler2D uSatL;
uniform highp usampler2D uSatY;
uniform highp sampler2D uTermos;
uniform vec2 uPontasT;              // t da ponta azul e da vermelha, já × Distort Amount
uniform int uPassos;                // Steps
uniform vec3 uLuz;                  // a direção da luz, unitária
uniform vec3 uCorDaLuz;             // Light Color · Brightness
uniform vec2 uHilight;              // 8 / Hilight Size, Hilight Brightness
out vec4 fragColor;

const int MAX_TERMOS = 32;
const int MAX_PEDACOS = 64;

int voltas(int n) { return uTamanho.x > 0 ? n : 0; }

float pot2(int k) { return intBitsToFloat((127 + k) << 23); }

// ---- o nível do mipmap (0x1811ffaf0, modo 0) ---------------------------------------------------------------
/** O log2 por partes do Sapphire: expoente − 127 + (mantissa − 1); 0 se v ≤ 0. */
float log2Partes(float v) {
    if (!(v > 0.0)) return 0.0;
    uint b = floatBitsToUint(v);
    int e = int((b >> 23) & 255u) - 128;
    float m = uintBitsToFloat((b & 0x807FFFFFu) + 0x3F800000u);
    return float(e) + m;
}

/**
 * Um canal: |Δ| dos dois lados na horizontal e na vertical (na borda, um lado × 2), vezes e = W/4 nos DOIS eixos;
 * v = maior + 0,5 · menor.
 */
float nivelDe(float c, float cE, float cD, float cC, float cB, bvec4 tem, float e) {
    float h = 0.0;
    if (tem.x && tem.y) h = abs((cD - c) * e) + abs((c - cE) * e);
    else if (tem.y) h = abs((cD - c) * (2.0 * e));
    else if (tem.x) h = abs((c - cE) * (2.0 * e));
    float v = 0.0;
    if (tem.z && tem.w) v = abs((cB - c) * e) + abs((c - cC) * e);
    else if (tem.w) v = abs((cB - c) * (2.0 * e));
    else if (tem.z) v = abs((c - cC) * (2.0 * e));
    float comb = h <= v ? v + 0.5 * h : v * 0.5 + h;
    return log2Partes(comb);
}

// ---- o Wrap das coordenadas (0x1811e28e0) --------------------------------------------------------------------
/** O fmod do C (exato; o sinal é o do dividendo). */
float fmodC(float f, float n) {
    float r = f - n * trunc(f / n);
    if (f >= 0.0) {
        if (r < 0.0) r += n;
        else if (r >= n) r -= n;
    } else {
        if (r > 0.0) r -= n;
        else if (r <= -n) r += n;
    }
    return r;
}

/** No = como está (a leitura prende); Tile = fmod; Reflect = o mesmo, espelhado nos períodos ímpares. */
float envolve(float f, int n, int modo) {
    if (modo == 1) return f;
    float nf = float(n);
    float m = fmodC(f, nf);
    if (f < 0.0) m += nf;
    if (modo == 2) return m;
    bool impar = ((abs(int(f)) / max(n, 1)) & 1) != 0;
    bool espelha = f < 0.0 ? !impar : impar;
    return espelha ? nf - m : m;
}

// ---- o rip-map pela tabela de somas -------------------------------------------------------------------------
int largura(int eixo, int l) { return int(texelFetch(uTermos, ivec2(0, eixo * 16 + l), 0).x); }
int nTermos(int eixo, int l) { return int(texelFetch(uTermos, ivec2(0, eixo * 16 + l), 0).y); }
vec3 termo(int eixo, int l, int u) { return texelFetch(uTermos, ivec2(1 + u, eixo * 16 + l), 0).xyz; }

/** A folga do rip-map (1 texel antes, 2 depois): Reflect repete a borda, Tile pega o outro lado, No = −1 (zero). */
int resolve(int i, int n, int modo) {
    if (i >= 0 && i < n) return i;
    if (modo == 1) return -1;
    if (modo == 2) return i < 0 ? n - 1 : 0;
    return i < 0 ? 0 : n - 1;
}

/** A soma da tabela até (x, y), inclusive; 0 fora (x ou y < 0). Módulo 2^32. */
uvec4 sat(int x, int y) {
    if (x < 0 || y < 0) return uvec4(0u);
    uvec4 v = texelFetch(uSatL, ivec2(x, y), 0);
    int t = y >> 3;
    if (t > 0) v += texelFetch(uSatY, ivec2(x, t - 1), 0);
    return v;
}

uvec4 caixa(int x0, int y0, int lx, int ly) {
    int x1 = x0 + lx - 1;
    int y1 = y0 + ly - 1;
    return sat(x1, y1) - sat(x0 - 1, y1) - sat(x1, y0 - 1) + sat(x0 - 1, y0 - 1);
}

/** A média pré-multiplicada (0..1) do bloco; acima de 65 536 px, em pedaços (cada um cabe em 32 bits). */
vec4 media(int x0, int y0, int lx, int ly) {
    float area = float(lx) * float(ly);
    if (lx * ly <= 65536) return vec4(caixa(x0, y0, lx, ly)) / (65025.0 * area);
    int pedacos = min((lx * ly) >> 16, MAX_PEDACOS);
    int py = min(ly, pedacos);
    int px = max(1, pedacos / max(py, 1));
    int hy = ly / max(py, 1);
    int hx = lx / max(px, 1);
    int nx = min(px, MAX_PEDACOS);
    int ny = min(py, MAX_PEDACOS);
    vec4 s = vec4(0.0);
    for (int u = 0; u < nx; u++) {
        for (int v = 0; v < ny; v++) {
            s += vec4(caixa(x0 + u * hx, y0 + v * hy, hx, hy));
        }
    }
    return s / (65025.0 * area);
}

/** O nível (0, 0) é a própria camada (pré-multiplicada, em float). */
vec4 pixel(int i, int j) {
    int x = resolve(i, uTamanho.x, uModo.x);
    int y = resolve(j, uTamanho.y, uModo.y);
    if (x < 0 || y < 0) return vec4(0.0);
    vec4 c = camada(ivec2(x, y));
    return vec4(c.rgb * c.a, c.a);
}

/** O texel (i, j) — índice real, a folga incluída — do nível (a, b). */
vec4 texel(int a, int b, int i, int j) {
    if (a == 0 && b == 0) return pixel(i, j);
    int nA = largura(0, a);
    int nB = largura(1, b);
    int kx = resolve(i, nA, uModo.x);
    int ky = resolve(j, nB, uModo.y);
    if (kx < 0 || ky < 0) return vec4(0.0);
    int sa = 1 << a;
    int sb = 1 << b;
    bool bx = kx == nA - 1;
    bool by = ky == nB - 1;
    if (!bx && !by) return media(kx * sa, ky * sb, sa, sb);
    int tx = min(bx ? nTermos(0, a) : 1, MAX_TERMOS);
    int ty = min(by ? nTermos(1, b) : 1, MAX_TERMOS);
    vec4 s = vec4(0.0);
    for (int u = 0; u < tx; u++) {
        vec3 ex = bx ? termo(0, a, u) : vec3(1.0, float(kx * sa), float(sa));
        for (int v = 0; v < ty; v++) {
            vec3 ey = by ? termo(1, b, v) : vec3(1.0, float(ky * sb), float(sb));
            s += (ex.x * ey.x) * media(int(ex.y), int(ey.y), int(ex.z), int(ey.z));
        }
    }
    return s;
}

/** O bilinear do Sapphire num nível (posição em coordenadas de centro do nível): i = trunc(f + 1), taps i − 1 e i. */
vec4 bilinear(int a, int b, float x, float y) {
    float x1 = x + 1.0;
    float y1 = y + 1.0;
    int ix = int(x1);
    int iy = int(y1);
    float tx = x1 - float(ix);
    float ty = y1 - float(iy);
    float txy = tx * ty;
    float w00 = ((1.0 - tx) - ty) + txy;
    float w10 = tx - txy;
    float w01 = ty - txy;
    int i0 = ix - 1;
    int j0 = iy - 1;
    vec4 p00, p10, p01, p11;
    int sa = 1 << a;
    int sb = 1 << b;
    if ((a > 0 || b > 0) && sa * sb <= 65536 && i0 >= 0 && j0 >= 0 &&
        i0 + 1 <= largura(0, a) - 2 && j0 + 1 <= largura(1, b) - 2) {
        // os quatro texels no miolo: 9 cantos da tabela em vez de 16
        int X0 = i0 * sa - 1, X1 = X0 + sa, X2 = X1 + sa;
        int Y0 = j0 * sb - 1, Y1 = Y0 + sb, Y2 = Y1 + sb;
        uvec4 s00 = sat(X0, Y0), s10 = sat(X1, Y0), s20 = sat(X2, Y0);
        uvec4 s01 = sat(X0, Y1), s11 = sat(X1, Y1), s21 = sat(X2, Y1);
        uvec4 s02 = sat(X0, Y2), s12 = sat(X1, Y2), s22 = sat(X2, Y2);
        float k = 1.0 / (65025.0 * float(sa) * float(sb));
        p00 = vec4(s11 - s01 - s10 + s00) * k;
        p10 = vec4(s21 - s11 - s20 + s10) * k;
        p01 = vec4(s12 - s02 - s11 + s01) * k;
        p11 = vec4(s22 - s12 - s21 + s11) * k;
    } else {
        for (int i = 0; i < voltas(4); i++) {
            vec4 t = texel(a, b, i0 + (i & 1), j0 + (i >> 1));
            if (i == 0) p00 = t;
            else if (i == 1) p10 = t;
            else if (i == 2) p01 = t;
            else p11 = t;
        }
    }
    return p00 * w00 + p10 * w10 + p11 * txy + p01 * w01;
}
vec2 relevo(int k, int r) { return uintBitsToFloat(texelFetch(uCampo, ivec2(k, r), 0).rg); }

vec2 coords(int k, int r, float t) {
    float W = float(uTamanho.x);
    return vec2(-1.0 + float(2 * k + 1) / W, uRazao - float(2 * r + 1) / W) + relevo(k, r) * t;
}

/** O nível (x, y) das coordenadas de uma ponta do espectro. */
vec2 nivelDaPonta(int k, int r, float t) {
    int W = uTamanho.x, H = uTamanho.y;
    vec2 c = coords(k, r, t);
    bvec4 tem = bvec4(k > 0, k < W - 1, r > 0, r < H - 1);
    vec2 cE = tem.x ? coords(k - 1, r, t) : c;
    vec2 cD = tem.y ? coords(k + 1, r, t) : c;
    vec2 cC = tem.z ? coords(k, r - 1, t) : c;
    vec2 cB = tem.w ? coords(k, r + 1, t) : c;
    float e = float(W) * 0.25;
    return vec2(nivelDe(c.x, cE.x, cD.x, cC.x, cB.x, tem, e), nivelDe(c.y, cE.y, cD.y, cC.y, cB.y, tem, e));
}

/** Uma amostra do nível (a, b): a posição levada ao nível, presa em [−1, n] no Wrap No. */
vec4 noNivel(int a, int b, float fx, float fy) {
    float gx = (fx + 0.5) * pot2(-a) - 0.5;
    float gy = (fy + 0.5) * pot2(-b) - 0.5;
    if (uModo.x == 1) gx = clamp(gx, -1.0, float(largura(0, a)));
    if (uModo.y == 1) gy = clamp(gy, -1.0, float(largura(1, b)));
    return bilinear(a, b, gx, gy);
}

/** A imagem em `c`, no nível `n` (≤ 0 nos dois eixos = a própria camada). Um `bilinear` só no código, num laço. */
vec4 ler(vec2 c, vec2 n) {
    float Wf = float(uTamanho.x);
    float fx = envolve((c.x + 1.0) * 0.5 * Wf - 0.5, uTamanho.x, uModo.x);
    float fy = envolve((1.0 - c.y) * 0.5 * Wf + (float(uTamanho.y - uTamanho.x) * 0.5 - 0.5), uTamanho.y, uModo.y);
    vec2 d = vec2(0.0);
    if (n.x > 0.0 || n.y > 0.0) d = vec2(n.x >= 0.0 ? min(n.x, uMaxNivel.x) : 0.0, n.y >= 0.0 ? min(n.y, uMaxNivel.y) : 0.0);
    ivec2 l = ivec2(d);
    vec2 t = d - vec2(l);
    int q = d == vec2(0.0) ? 1 : (t.x == t.y ? 2 : 3);
    float menor = min(t.x, t.y), maior = max(t.x, t.y);
    ivec2 lado = t.y < t.x ? ivec2(1, 0) : ivec2(0, 1);
    vec4 s = vec4(0.0);
    for (int i = 0; i < voltas(q); i++) {
        ivec2 a = i == 0 ? l : (i == 1 ? l + 1 : l + lado);
        float p = i == 0 ? 1.0 - maior : (i == 1 ? menor : maior - menor);
        if (q == 1) p = 1.0;
        if (p != 0.0) s += p * noNivel(a.x, a.y, fx, fy);
    }
    return s;
}

/** As três tendas do espectro em `s` (0 = a ponta do Warp Blue, 1 = a do Warp Red): R, G, B. */
vec3 tendas(float s) {
    float b = clamp(1.0 - 2.0 * s, 0.0, 1.0);
    float r = clamp(2.0 * s - 1.0, 0.0, 1.0);
    vec3 e = vec3(r, (1.0 - b - r) * 0.5, b);
    return sqrt(e / (e.r + e.g + e.b));
}

void main() {
    ivec2 m = ivec2(gl_FragCoord.xy);
    ivec2 q = m - uOrigem;
    if (any(lessThan(q, ivec2(0))) || any(greaterThanEqual(q, uTamanho))) {
        fragColor = texelFetch(uEntrada, m, 0);
        return;
    }
    int k = q.x;
    int r = uDePe ? uTamanho.y - 1 - q.y : q.y;
    float al = camada(ivec2(k, r)).a;
    if (al <= 0.0) { fragColor = vec4(0.0); return; }

    int n = max(voltas(uPassos), 2);
    vec3 somas = vec3(0.0);
    for (int i = 0; i < n; i++) somas += tendas(float(i) / float(n - 1));
    vec2 n0 = vec2(0.0), n1 = vec2(0.0);
    if (uFiltro) { n0 = nivelDaPonta(k, r, uPontasT.x); n1 = nivelDaPonta(k, r, uPontasT.y); }
    vec3 cor = vec3(0.0);
    for (int i = 0; i < n; i++) {
        float z = float(i) / float(n - 1);
        cor += ler(coords(k, r, mix(uPontasT.x, uPontasT.y, z)), mix(n0, n1, z)).rgb * (tendas(z) / somas);
    }

    vec3 N = normalize(vec3(-relevo(k, r), 1.0));
    float nl = dot(N, uLuz);
    float reflexo = max(2.0 * nl * N.z - uLuz.z, 0.0);
    float alto = reflexo > 0.0 ? pow(reflexo, uHilight.x) * uHilight.y : 0.0;
    vec3 o = clamp((cor * max(nl, 0.0) + alto) * uCorDaLuz, 0.0, al);
    fragColor = floor(clamp(vec4(o / al, al), 0.0, 1.0) * 255.0 + 0.5) / 255.0;
}
