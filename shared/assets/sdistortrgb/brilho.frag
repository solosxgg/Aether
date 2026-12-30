// S_DistortRGB — 0: o brilho da lente (a própria camada): (5 R + 8 G + 3 B) / 16 da cor pré-multiplicada, os bits do
// float num RG32UI (medido no S_DistortChroma: tools/sdistortchroma/benchmark/LEIAME.md).
uniform float uLimiar;      // S_EmbossGlass: o Bumps Threshold (0 nos outros)
out uvec4 fragColor;

void main() {
    ivec2 p = ivec2(gl_FragCoord.xy);
    vec4 c = vec4(bytes(camada(p))) / 255.0;
    float l = dot(c.rgb * c.a, vec3(0.3125, 0.5, 0.1875));
    if (uLimiar != 0.0) l = max(l - uLimiar, 0.0);
    fragColor = uvec4(floatBitsToUint(l), 0u, 0u, 0u);
}
