#version 300 es
// Traz um brilho da grade menor para a altura do quadro (B-spline cubica); a largura fica para a cor, com a mesma conta.
precision highp float;
precision highp int;
uniform highp sampler2D uDe;
uniform int uGrade;
out vec4 saida;
//SPLINE
void main() {
    ivec2 p = ivec2(gl_FragCoord.xy);
    vec4 w;
    int i = spline(p.y, uGrade, w);
    saida = vec4(dot(w, vec4(
        texelFetch(uDe, ivec2(p.x, i), 0).r, texelFetch(uDe, ivec2(p.x, i + 1), 0).r,
        texelFetch(uDe, ivec2(p.x, i + 2), 0).r, texelFetch(uDe, ivec2(p.x, i + 3), 0).r)));
}
