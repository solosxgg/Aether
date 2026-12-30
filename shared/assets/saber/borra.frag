#version 300 es
// Um lado da gaussiana de um brilho, com os pesos do MotorDoSaber.pesosDoBrilho.
precision highp float;
precision highp int;
uniform highp sampler2D uDe;
uniform bool uDoQuadro;
uniform ivec2 uPasso;
uniform int uN;
uniform float uPesos[48];
out vec4 saida;
//LER
void main() {
    ivec2 p = ivec2(gl_FragCoord.xy);
    float soma = ler(p) * uPesos[0];
    for (int k = 1; k < uN; k++) soma += (ler(p + k * uPasso) + ler(p - k * uPasso)) * uPesos[k];
    saida = vec4(soma);
}
