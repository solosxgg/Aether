// Film Negative (`filn`, recebe LINEAR e devolve LINEAR) — o render `0x1803f1ec0` (tools/looks/benchmark/filn.py)
// num passe:
//  1. `FilmKernel_LinToVid` (`dxil/222`): sRGB com expoente 0x3ED555C5, corte em x < 0,0031308, piso 0 — e o
//     float16 truncado do buffer (`meia`);
//  2. `FilmKernel_CubeLut` (`dxil/235`, o do `lutc`) com força 1, escala 31/32 e deslocamento 1/64: a tabela da
//     emulsão (32³, RGB32F, na ordem do `.cube`) com o filtro linear feito à mão e o peso de 8 bits (`peso8`), e de
//     novo o float16;
//  3. `FilmKernel_FilmNeg` (`dxil/244`), sobre a saída da LUT e o ORIGINAL (o px de entrada):
//       x = máx(lut, 0) + E;  x = x·(2K + 1) − K;  x += grão;  x = x·(hi − lo) + lo;  x = máx(x, 0)^gama;
//       L = x·(0,3098, 0,6078, 0,0824);  y = (L − 0,6696) + (x − L)·S;  y = 2^(y·11,3388)·1,0052 − 0,0052;  máx 0;
//       saída = (y − original)·força + original.
//     O grão: o hash do DXIL (15 voltas de um TEA com AND no lugar do XOR) do índice x + W·y (o px do AE, a largura
//     da camada) com a semente (quadro + 1)·0x41984, Box-Muller com seno ou cosseno escolhido por u < 0,5; mono
//     (`uModo` 1) ou um por canal (2); 0 sem grão.
// Medido na rodada `filn` (26/11/2026, 184 casos): as 22 emulsões, cada controle, o grão nos quadros 0, 1, 7 e 45, os
// 39 blocos da pasta — ≤ 1 nível. O host é o `ContasDoLooks.filmNegative`.
precision highp sampler3D;

uniform highp sampler3D uLut;
uniform float uE;
uniform float uK;
uniform float uS;
uniform vec3 uLo;
uniform vec3 uHi;
uniform vec3 uGama;
uniform vec3 uGrao;
uniform int uModo;
uniform int uSemente;
uniform float uForca;
out vec4 fragColor;

const int N = 32;

float linParaVideoDoFilme(float x) {
    float curva = exp2(log2(max(x, 0.0)) * uintBitsToFloat(0x3ED555C5u)) * uintBitsToFloat(0x3F870A3Du)
        + uintBitsToFloat(0xBD6147AEu);
    return max(x < uintBitsToFloat(0x3B4D2E1Cu) ? x * uintBitsToFloat(0x414EB852u) : curva, 0.0);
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

// --- o grão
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
    vec3 v = meia(vec3(linParaVideoDoFilme(orig.r), linParaVideoDoFilme(orig.g), linParaVideoDoFilme(orig.b)));
    vec3 lut = amostrar(v * 0.96875 + 0.015625);
    lut = meia(v + (lut - v) * 1.0);
    vec3 x = max(lut, 0.0) + uE;
    x = x * (uK * 2.0 + 1.0) - uK;
    if (uModo != 0) x = x + grao();
    x = x * (uHi - uLo) + uLo;
    x = max(x, 0.0);
    x = exp2(log2(x) * uGama);
    float L = (x.r * uintBitsToFloat(0x3E9E9EA1u) + x.g * uintBitsToFloat(0x3F1B9B99u)) + x.b * uintBitsToFloat(0x3DA8A8B1u);
    vec3 y = (L + uintBitsToFloat(0xBF2B6ADBu)) + (x - L) * uS;
    y = exp2(y * uintBitsToFloat(0x41356BECu));
    y = max(y * uintBitsToFloat(0x3F80AAAAu) + uintBitsToFloat(0xBBAAA9F8u), 0.0);
    fragColor = vec4(meia((y - orig) * uForca + orig), px.a);
}
