#version 300 es
// Somada (ONE, ONE): vermelho = a cobertura com o valor do traco (A), verde = a cobertura (B).
precision highp float;
flat in vec4 vTira;
out vec4 saida;
void main() {
    float x = floor(gl_FragCoord.x) * 16.0;
    float q = max(min(vTira.y, x + 16.0) - max(vTira.x, x), 0.0) * vTira.z;
    saida = vec4(q * vTira.w, q, 0.0, 0.0);
}
