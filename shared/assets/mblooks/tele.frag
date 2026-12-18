// Telecine Net (`tele`, linear), depois do desfoque B da imagem (`gauss.comp` com o Size, o Gaussiano do motor) —
// `CoreKernel_MulAddBlendBuffer` na ordem do DXIL (`tools/looks/dxil/015`): m = B·P + B·0; saída = (P − m)·k + m,
// k = 1 − Strength·0,01; o float16 do buffer; e o `MulAdd` do Exposure com 2^Exposure Compensation (1 sem ela), outro
// float16. Host: ContasDoLooks.telecineNet.
uniform highp sampler2D uBorrado;
uniform float uK;
uniform float uE;
out vec4 fragColor;

void main() {
    vec4 px = texelFetch(uEntrada, pxMemoria(), 0);
    vec3 c = px.rgb;
    vec3 b = texelFetch(uBorrado, pxMemoria(), 0).rgb;
    vec3 m = b * 0.0 + b * c;
    vec3 o = meia((c - m) * uK + m);
    fragColor = vec4(meia(o * uE), px.a);
}
