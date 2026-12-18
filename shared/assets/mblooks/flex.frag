// Lightflex (`flex`, linear): o `CoreKernel_AddMul` (`tools/looks/dxil/014`) — (px + soma)·ganho por canal, a soma
// antes (fadd) e o ganho depois (fmul). O host (`0x1803f5e40`) é o ContasDoLooks.lightflex: soma = a cor × 2^Boost,
// ganho = 2^Exposure Compensation, em float.
uniform vec3 uSoma;
uniform float uGanho;
out vec4 fragColor;

void main() {
    vec4 x = texelFetch(uEntrada, pxMemoria(), 0);
    fragColor = vec4(meia((x.rgb + uSoma) * uGanho), x.a);
}
