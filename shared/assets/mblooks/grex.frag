// Grad Exposure (`grex`, linear) — `FXKernel_GradientMul` na ordem do DXIL (`tools/looks/dxil/159`); o host (`0x1803f3ac0`
// → `0x180440d70` → `0x18043cbd0`, o mesmo do Gradient) é o ContasDoLooks.gradExposure. A reta e a curva S são as do
// `grad.frag`; a diferença é a cor (já × 2^Stops) e a ordem: saída = ((c·cor − c)·força)·m + c. O kernel roda sempre.
uniform vec2 uInicio;
uniform vec2 uDirecao;   // (ex − sx)·par, ey − sy, já divididos pelo comprimento
uniform float uPar;
uniform float uInvL;     // 1/comprimento (0 com início = fim)
uniform vec4 uCurva;     // s, s − 1, 1/s, 1/(s − 1) — s = Falloff, sem prender
uniform float uK;        // |s − 0,5|·5 + 2,5
uniform vec3 uCor;       // (Red, Green, Blue)·2^Stops
uniform float uForca;    // Strength·0,01
out vec4 fragColor;

// x^k da GPU (exp2(log2 x)·k), com 0 no zero: o log₂(0) = −∞ do kernel dá 0
float potS(float x, float k) {
    return x > 0.0 ? exp2(log2(x) * k) : 0.0;
}

void main() {
    vec4 px = texelFetch(uEntrada, pxMemoria(), 0);
    vec3 c = px.rgb;
    vec2 p = vec2(pxAe());
    float d = (uDirecao.x * (p.x - uInicio.x)) * uPar + (p.y - uInicio.y) * uDirecao.y;
    float t = clamp(1.0 - d * uInvL, 0.0, 1.0);
    float s = uCurva.x;
    // as pontas como no kernel do AE (o fmin/fmax da GPU devolve o lado que não é NaN): s ≤ 0 → lo = s; s ≥ 1 → hi = s
    float lo = s > 0.0 ? min(potS(t * uCurva.z, uK) * s, s) : s;
    float hi = s < 1.0 ? max(potS((t - 1.0) * uCurva.w, uK) * uCurva.y + 1.0, s) : s;
    float m = lo - s + hi;
    vec3 o = ((c * uCor - c) * uForca) * m + c;
    fragColor = vec4(meia(o), px.a);
}
