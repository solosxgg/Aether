// Auto Shoulder (`ashl`, linear): o `FXKernel_Shoulder2` (`tools/looks/dxil/163`) — x = mín(c, 5) por canal e
// (tanh(x) − x)·k + x, na ordem do kernel. O host (`0x1803ebb20`) é o ContasDoLooks.autoShoulder: k = Strength·0,01
// em float. Com k = 0 o canal ainda fica preso em 5.
uniform float uK;
out vec4 fragColor;

void main() {
    vec4 px = texelFetch(uEntrada, pxMemoria(), 0);
    vec3 x = min(px.rgb, vec3(5.0));
    // o tanh com a entrada presa em −10 embaixo (tanh(−10) já é −1 em float): o tanh da GPU que faz (eˣ − e⁻ˣ)/(eˣ + e⁻ˣ)
    // estoura em infinito/infinito = NaN com um negativo grande vindo de outra ferramenta
    vec3 t = tanh(max(x, vec3(-10.0)));
    fragColor = vec4(meia((t - x) * uK + x), px.a);
}
