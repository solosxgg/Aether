#version 300 es
// Metade do tamanho por 1 3 3 1. As grades menores tem FOLGA pixels em volta, para o que passa da borda do quadro.
precision highp float;
precision highp int;
uniform highp sampler2D uDe;
uniform bool uDoQuadro; // le o nucleo no tamanho do quadro
out vec4 saida;
const int FOLGA = 4;
const float P[4] = float[4](0.125, 0.375, 0.375, 0.125);
//LER
void main() {
    ivec2 p = (ivec2(gl_FragCoord.xy) - FOLGA) * 2 + (uDoQuadro ? 0 : FOLGA);
    float soma = 0.0;
    for (int y = 0; y < 4; y++) {
        float l = 0.0;
        for (int x = 0; x < 4; x++) l += ler(p + ivec2(x - 1, y - 1)) * P[x];
        soma += l * P[y];
    }
    saida = vec4(soma);
}
