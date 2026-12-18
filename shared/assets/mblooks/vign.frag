// Vignette (`vign`, linear) — `FXKernel_Vignette` na ordem do DXIL (`tools/looks/dxil/160`); o host (`0x180400bf0` →
// `0x1804428a0` → `0x18043f7f0`) é o ContasDoLooks.vignette. A elipse do Spot Exposure com a borda pela curva S de
// meio em Falloff: no meio nada muda, fora dela a imagem vai para a cor; Strength e Exposure Compensation no fim. O
// kernel roda sempre.
uniform vec2 uCentro;
uniform float uAspecto;
uniform float uInvRaio;
uniform float uInvSpread;
uniform vec4 uCurva;   // s, s − 1, 1/s, 1/(s − 1)
uniform float uK;      // |s − 0,5|·5 + 2,5
uniform vec3 uCor;
uniform float uForca;  // Strength·0,01
uniform float uE;      // 2^Exposure Compensation
out vec4 fragColor;

// x^k da GPU (exp2(log2 x)·k), com 0 no zero: o log₂(0) = −∞ do kernel dá 0, e nem toda GPU de celular garante isso
float potS(float x, float k) {
    return x > 0.0 ? exp2(log2(x) * k) : 0.0;
}

void main() {
    vec4 px = texelFetch(uEntrada, pxMemoria(), 0);
    vec3 c = px.rgb;
    vec2 p = vec2(pxAe());
    float a = uAspecto * (p.x - uCentro.x);
    float b = p.y - uCentro.y;
    float d = sqrt(a * a + b * b) * uInvRaio;
    float t = clamp((1.0 - clamp(d, 0.0, 1.0)) * uInvSpread, 0.0, 1.0);
    float s = uCurva.x;
    float lo = min(potS(t * uCurva.z, uK) * s, s);
    float hi = max(potS((t - 1.0) * uCurva.w, uK) * uCurva.y + 1.0, s);
    float m = lo - s + hi;
    vec3 g = m * (1.0 - uCor) + uCor;
    vec3 o = ((g * c - c) * uForca + c) * uE;
    fragColor = vec4(meia(o), px.a);
}
