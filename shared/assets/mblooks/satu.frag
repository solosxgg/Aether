// Saturation (`satu`, linear) — o render do host (`0x1803fba60`) roda até dois kernels, cada um gravando o buffer
// (`meia(...)`, o float16 truncado do AE em 8 bpc): `ColorKernel_Saturation` (Saturation ≠ 100) com os pesos da luma
// do próprio bloco — a mesma conta do `husa.frag` — e o `CoreKernel_MulAdd` do Exposure (Exposure Compensation ≠ 0)
// com o ganho 2^stops. O host é o ContasDoLooks.saturation.
uniform bool uSat;
uniform float uSatV;
uniform vec3 uPesos;
uniform bool uExp;
uniform float uGanho;
out vec4 fragColor;

void main() {
    vec4 px = texelFetch(uEntrada, pxMemoria(), 0);
    vec3 y = px.rgb;
    if (uSat) {
        // o produto escalar do kernel em ordem ((r·R + g·G) + b·B): o `dot()` do GLSL soma noutra ordem
        float l = (y.r * uPesos.r + y.g * uPesos.g) + y.b * uPesos.b;
        y = meia((y - l) * uSatV + l);
    }
    if (uExp) y = meia(y * uGanho);
    fragColor = vec4(y, px.a);
}
