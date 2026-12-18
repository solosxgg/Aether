// Film Print (`filp`, recebe LINEAR e devolve LINEAR) — o render `0x1803f2780` (tools/looks/benchmark/filp.py)
// num passe:
//  1. Skin Tone = 0: `FilmKernel_LinToCineon` (`dxil/223`); senão `FilmKernel_FilmPrintSkin` (`dxil/245`) — o mesmo
//     log preso em 0..1, a matiz HSL girada por uma janela em volta de 0,54 e de volta a RGB — e o float16 truncado
//     do buffer (`meia`);
//  2. `FilmKernel_FilmPrint` (`dxil/246`), no log:
//       a = (x + E)(2K + 1) − K;  a = a·(hi − lo) + lo;  V ≠ 0: b = máx(a·m + o, 0)^γ, a = (b − a)·V + a;
//       L = a·(0,3098, 0,6078, 0,0824);  a = (a − L)·S + L;  + grão (o hash do Film Negative);
//  3. `FilmKernel_CubeLut` (o do Film Negative: escala 31/32, deslocamento 1/64, peso de 8 bits) com a tabela da
//     emulsão de cópia — sai vídeo; sem emulsão ("None"), CineonToLin + LinToVid no lugar;
//  4. `FilmKernel_FilmPost` (`dxil/247`): vídeo → linear e (y − original)·força + original.
// O host é o `ContasDoLooks.filmPrint`.
precision highp sampler3D;

uniform highp sampler3D uLut;
uniform int uComLut;
uniform int uPele;
uniform float uC0;
uniform float uC1;
uniform float uE;
uniform float uK;
uniform float uS;
uniform float uV;
uniform vec3 uLo;
uniform vec3 uHi;
uniform vec3 uM;
uniform vec3 uO;
uniform vec3 uGama;
uniform vec3 uGrao;
uniform int uModo;
uniform int uSemente;
uniform float uForca;
out vec4 fragColor;

const int N = 32;

float linParaCineon(float x) {
    float y = log2((max(x, 0.0) + uintBitsToFloat(0x3BAAA9F8u)) * uintBitsToFloat(0x3F7EAC71u))
        * uintBitsToFloat(0x3DB49E35u);
    return max(y + uintBitsToFloat(0x3F2B6ADBu), 0.0);
}

float cineonParaLin(float x) {
    float y = exp2((x + uintBitsToFloat(0xBF2B6ADBu)) * uintBitsToFloat(0x41356BECu));
    return max(y * uintBitsToFloat(0x3F80AAAAu) + uintBitsToFloat(0xBBAAA9F8u), 0.0);
}

float linParaVideoDoFilme(float x) {
    float curva = exp2(log2(max(x, 0.0)) * uintBitsToFloat(0x3ED555C5u)) * uintBitsToFloat(0x3F870A3Du)
        + uintBitsToFloat(0xBD6147AEu);
    return max(x < uintBitsToFloat(0x3B4D2E1Cu) ? x * uintBitsToFloat(0x414EB852u) : curva, 0.0);
}

float videoParaLin(float v) {
    float curva = exp2(log2((max(v, 0.0) + 0.055) / 1.055) * 2.4);
    return max(v < 0.04045 ? v * 0.077399380 : curva, 0.0);
}

vec3 tabela(int r, int g, int b) { return texelFetch(uLut, ivec3(r, g, b), 0).rgb; }

vec3 amostrar(vec3 c) {
    vec3 t = c * float(N) - 0.5;
    vec3 i0 = floor(t);
    vec3 f = vec3(peso8(t.x - i0.x), peso8(t.y - i0.y), peso8(t.z - i0.z));
    ivec3 a = clamp(ivec3(i0), ivec3(0), ivec3(N - 1));
    ivec3 b = clamp(ivec3(i0) + 1, ivec3(0), ivec3(N - 1));
    vec3 c00 = tabela(a.x, a.y, a.z) * (1.0 - f.x) + tabela(b.x, a.y, a.z) * f.x;
    vec3 c10 = tabela(a.x, b.y, a.z) * (1.0 - f.x) + tabela(b.x, b.y, a.z) * f.x;
    vec3 c01 = tabela(a.x, a.y, b.z) * (1.0 - f.x) + tabela(b.x, a.y, b.z) * f.x;
    vec3 c11 = tabela(a.x, b.y, b.z) * (1.0 - f.x) + tabela(b.x, b.y, b.z) * f.x;
    vec3 c0 = c00 * (1.0 - f.y) + c10 * f.y;
    vec3 c1 = c01 * (1.0 - f.y) + c11 * f.y;
    return c0 * (1.0 - f.z) + c1 * f.z;
}

// --- o Skin Tone (`FilmKernel_FilmPrintSkin`), ramo a ramo
vec3 pele(vec3 x) {
    vec3 c = clamp(vec3(linParaCineon(x.r), linParaCineon(x.g), linParaCineon(x.b)), 0.0, 1.0);
    float r = c.r, g = c.g, b = c.b;
    float mn = min(r, min(g, b));
    float mx = max(r, max(g, b));
    float h = 0.0, s = 0.0, l = 0.0;
    float SEXTO = uintBitsToFloat(0x3E2AAAABu);
    float CINCO = uintBitsToFloat(0x3F555555u);
    if (mx == 0.0) {
        l = 0.0;
    } else if (mx == mn) {
        l = mx;
    } else {
        float soma = mx + mn;
        l = soma * 0.5;
        float d = mx - mn;
        s = d / (l <= 0.5 ? soma : (2.0 - mn) - mx);
        float k = SEXTO / d;
        if (!(r < g)) {
            if (!(g < b)) h = SEXTO - k * (mx - g);
            else if (!(b < r)) h = CINCO - k * (mx - r);
            else h = k * (mx - b) + CINCO;
        } else {
            if (!(r < b)) h = k * (mx - r) + SEXTO;
            else if (!(b < g)) h = k * (mx - g) + 0.5;
            else h = 0.5 - k * (mx - b);
        }
    }
    float C2 = uintBitsToFloat(0x3F0A3D70u);
    float h1 = fract(h + C2);
    float tri = min(min(h1, 1.0 - h1) * 2.0, 1.0);
    float t = clamp(tri * (1.0 - uC1) + uC1, 0.0, 1.0);
    float a1 = clamp(t * 2.0, 0.0, 1.0);
    a1 = a1 * a1 * 0.5;
    float a2 = clamp(1.0 - (t + -0.5) * 2.0, 0.0, 1.0);
    a2 = a2 * a2 * 0.5;
    float jan = clamp((a1 + 0.5) - a2, 0.0, 1.0);
    float H = clamp(fract((h1 - C2) + jan * uC0), 0.0, 1.0);
    float S = clamp(s, 0.0, 1.0);
    float L = clamp(l, 0.0, 1.0);
    if (L == 0.0) return vec3(0.0);
    if (S == 0.0) return vec3(L);
    float q = L <= 0.5 ? L * S + L : (L + S) - L * S;
    float p = L * 2.0 - q;
    float h6 = H * 6.0;
    float df = q - p;
    if (h6 <= 1.0) return vec3(q, df * h6 + p, p);
    if (h6 <= 3.0) {
        if (h6 <= 2.0) return vec3(df * (2.0 - h6) + p, q, p);
        return vec3(p, q, df * (h6 - 2.0) + p);
    }
    if (h6 <= 5.0) {
        if (h6 <= 4.0) return vec3(p, df * (4.0 - h6) + p, q);
        return vec3(df * (h6 - 4.0) + p, p, q);
    }
    return vec3(q, p, df * (6.0 - h6) + p);
}

// --- o grão (o do Film Negative)
const uint D = 0x9E3779B9u;
const uint K0 = 0xA341316Cu;  // −1556008596
const uint K1 = 0xC8013EA4u;  // −939442524
const uint K2 = 0xAD90777Du;  // −1383041155
const uint K3 = 0x7E95761Eu;  // 2123724318

uint sar5(uint v) { return uint(int(v) >> 5); }

float unif(uint v) {
    float t = float(int(v)) * uintBitsToFloat(0x37800080u);
    t = t - floor(t);
    return min(max(t, uintBitsToFloat(0x33D6BF95u)), 1.0);
}

float gauss(float uRaio, float uAng, float uEscolha) {
    float r = sqrt(log2(uRaio) * uintBitsToFloat(0xBFB17218u));
    float a = uAng * uintBitsToFloat(0x40C90FDBu);
    return (uEscolha < 0.5 ? sin(a) : cos(a)) * r;
}

vec3 grao() {
    ivec2 p = pxAe();
    uint idx = uint(p.y) * uint(uTamanho.x) + uint(p.x);
    uint s = uint(uSemente);
    uint v0 = s + idx * 526337u;
    uint v1 = (s << 3) + idx * 2097665u;
    uint v2 = (s << 6) + idx * 2097665u;
    uint soma = 0u;
    for (int i = 0; i < 15; i++) {
        soma += D;
        v0 += ((v1 << 4) + K0) & (v1 + soma) & (sar5(v1) + K1);
        v1 += ((v0 << 4) + K2) & (v0 + soma) & (sar5(v0) + K3);
        if (uModo == 2) v2 += ((v2 << 4) + K2) & (soma + v2) & (sar5(v2) + K3);
    }
    float u0 = unif(v0);
    float u1 = unif(v1);
    float meio = uintBitsToFloat(0x3ECCCCCDu);
    if (uModo == 1) return (gauss(u0, u1, u0) * meio) * uGrao;
    float u2 = unif(v2);
    return (uGrao * meio) * vec3(gauss(u0, u1, u0), gauss(u0, u2, u1), gauss(u2, u1, u2));
}

void main() {
    vec4 px = texelFetch(uEntrada, pxMemoria(), 0);
    vec3 orig = px.rgb;
    vec3 c = uPele != 0 ? pele(orig) : vec3(linParaCineon(orig.r), linParaCineon(orig.g), linParaCineon(orig.b));
    c = meia(c);
    vec3 a = (c + uE) * (uK * 2.0 + 1.0) - uK;
    a = a * (uHi - uLo) + uLo;
    if (uV != 0.0) {
        vec3 b = exp2(log2(max(a * uM + uO, 0.0)) * uGama);
        a = (b - a) * uV + a;
    }
    float L = (a.r * uintBitsToFloat(0x3E9E9EA1u) + a.g * uintBitsToFloat(0x3F1B9B99u)) + a.b * uintBitsToFloat(0x3DA8A8B1u);
    a = (a - L) * uS + L;
    if (uModo != 0) a = a + grao();
    a = meia(a);
    vec3 y;
    if (uComLut != 0) {
        vec3 lut = amostrar(a * 0.96875 + 0.015625);
        y = meia(a + (lut - a) * 1.0);
    } else {
        vec3 l = meia(vec3(cineonParaLin(a.r), cineonParaLin(a.g), cineonParaLin(a.b)));
        y = meia(vec3(linParaVideoDoFilme(l.r), linParaVideoDoFilme(l.g), linParaVideoDoFilme(l.b)));
    }
    y = vec3(videoParaLin(y.r), videoParaLin(y.g), videoParaLin(y.b));
    fragColor = vec4(meia((y - orig) * uForca + orig), px.a);
}
