// S_DistortRGB — 7: o campo de deslocamento, em px da camada (medido no S_DistortChroma):
//   g = ((L[x+1] − L[x−1]) / 2, (L[y+1] − L[y−1]) / 2) do brilho borrado; no pixel da BORDA a diferença de um lado só,
//   inteira (a borda extrapolada, L[−1] = 2·L[0] − L[1]: medido no AE, tools/sdistortrgb/benchmark r1);
//   d = g · 0,4 · W · (Blur Lens + W/80) · Amount · (Rel X, Rel Y), girado pelo Rotate Warp Dir (+x para +y).
// Sai em unidades do Sapphire (largura = 2, y para cima): (dx · 2/W, −dy · 2/W), os bits do float num RG32UI.
uniform highp usampler2D uBorrado;    // RG32UI, o brilho depois das seis caixas
uniform float uGanho;                 // 0,4 · W · (Blur Lens + W/80) · Amount
uniform vec2 uRel;
uniform vec2 uGiro;                   // (cos, sin) do Rotate Warp Dir
out uvec4 fragColor;

float ler(ivec2 p) {
    return uintBitsToFloat(texelFetch(uBorrado, p, 0).r);
}

/** A derivada num eixo (`u` = o passo): central / 2 no miolo, a diferença de um lado só na borda. */
float derivada(ivec2 p, ivec2 u, int i, int n) {
    if (n < 2) return 0.0;
    if (i == 0) return ler(p + u) - ler(p);
    if (i == n - 1) return ler(p) - ler(p - u);
    return (ler(p + u) - ler(p - u)) * 0.5;
}

void main() {
    ivec2 p = ivec2(gl_FragCoord.xy);
    vec2 g = vec2(derivada(p, ivec2(1, 0), p.x, uTamanho.x), derivada(p, ivec2(0, 1), p.y, uTamanho.y));
    vec2 d = g * uGanho * uRel;
    d = vec2(d.x * uGiro.x - d.y * uGiro.y, d.x * uGiro.y + d.y * uGiro.x);
    float W = float(uTamanho.x);
    vec2 s = vec2(d.x * 2.0 / W, -d.y * 2.0 / W);
    fragColor = uvec4(floatBitsToUint(s.x), floatBitsToUint(s.y), 0u, 0u);
}
