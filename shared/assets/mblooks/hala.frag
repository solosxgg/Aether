// Halation, o fim — `HalationPost_RGBx2`: out = imagem·(1 − alfa·t) + halo·t por canal, t = mín(1, Cor·Amount·0,01).
uniform highp sampler2D uHalo;
uniform highp sampler2D uAlfa;
uniform vec3 uT;
out vec4 fragColor;

void main() {
    vec4 x = texelFetch(uEntrada, pxMemoria(), 0);
    vec3 d = texelFetch(uHalo, pxMemoria(), 0).rgb;
    vec3 a = texelFetch(uAlfa, pxMemoria(), 0).rgb;
    fragColor = vec4(meia(x.rgb * (1.0 - a * uT) + d * uT), x.a);
}
