// 1: quem passa do Threshold (Sort Direction: acima ou até ele), 0 ou 1, nos bits do float (as caixas do borrão leem assim).
uniform float uLimiar;
uniform bool uAbaixo;
out uvec4 fragColor;

void main() {
    bool acima = chave(camada(ivec2(gl_FragCoord.xy))) >= uLimiar;     // medido com o Threshold em 0: o preto entra
    fragColor = uvec4(floatBitsToUint(acima != uAbaixo ? 1.0 : 0.0), 0u, 0u, 0u);
}
