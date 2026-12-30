// 3: o vizinho de cada lado que está no mesmo trecho (ou ele mesmo).
uniform highp usampler2D uElementos;
out uvec4 fragColor;

bool entra(int x, int y) { return x >= 0 && x < uGrade.x && texelFetch(uElementos, ivec2(x, y), 0).g != 0u; }

void main() {
    ivec2 t = ivec2(gl_FragCoord.xy);
    bool q = entra(t.x, t.y);
    fragColor = uvec4(uint(q && entra(t.x - 1, t.y) ? t.x - 1 : t.x), uint(q && entra(t.x + 1, t.y) ? t.x + 1 : t.x), 0u, 0u);
}
