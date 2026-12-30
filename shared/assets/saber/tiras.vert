#version 300 es
// Uma tira do nucleo do Saber (MotorDoSaber.tiras): [a, b) em 1/16 de pixel, numa linha de pixels.
precision highp float;
precision highp int;
uniform highp sampler2D uTiras;
uniform vec2 uTamanho;
flat out vec4 vTira; // a, b, peso / 256, valor
void main() {
    vec4 t = texelFetch(uTiras, ivec2(gl_InstanceID & 1023, gl_InstanceID >> 10), 0);
    int linhaEPeso = int(t.z);
    int peso = (linhaEPeso & 15) + 1;
    float linha = float(linhaEPeso >> 4);
    float x0 = floor(t.x / 16.0);
    float x1 = floor((t.y - 1.0) / 16.0) + 1.0;
    vec2 p = vec2((gl_VertexID & 1) == 0 ? x0 : x1, linha + float(gl_VertexID >> 1));
    gl_Position = vec4(p / uTamanho * 2.0 - 1.0, 0.0, 1.0);
    vTira = vec4(t.xy, float(peso) / 256.0, t.w);
}
