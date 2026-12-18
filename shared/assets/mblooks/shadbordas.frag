// Shadows/Highlights (`shad`, vídeo), 1º passe — `FilmKernel_SHFindEdges` (`tools/looks/dxil/238`): e = Σ_rgb |2c −
// c(x, y − 1) − c(x − 1, y)|, o vizinho de cima e o da esquerda presos na borda (linha/coluna 0 se repetem), gravado
// nos 4 canais. Host: ContasDoLooks.shadowsHighlights; modelo: tools/looks/benchmark/shad.py.
out vec4 fragColor;

void main() {
    ivec2 p = pxAe();
    vec3 c = lerAe(uEntrada, p).rgb;
    vec3 cima = lerAe(uEntrada, ivec2(p.x, max(p.y - 1, 0))).rgb;
    vec3 esq = lerAe(uEntrada, ivec2(max(p.x - 1, 0), p.y)).rgb;
    vec3 t = (-cima - esq) + c * 2.0;
    float e = (abs(t.g) + abs(t.r)) + abs(t.b);
    fragColor = vec4(meia(vec3(e)), meia(e));
}
