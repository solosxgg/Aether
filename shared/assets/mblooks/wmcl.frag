// Warm/Cool (`wmcl`, linear): o `CoreKernel_MulAdd` do Exposure (`tools/looks/dxil/013`) com um ganho por canal —
// FMad(px, ganho, 0). O host (`0x180400f50`) é o ContasDoLooks.warmCool: (e·2^−t·2^−w, e·2^t, e·2^w), em float.
uniform vec3 uGanho;
out vec4 fragColor;

void main() {
    vec4 x = texelFetch(uEntrada, pxMemoria(), 0);
    fragColor = vec4(meia(x.rgb * uGanho), x.a);
}
