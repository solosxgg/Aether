// 1/5 — a DCT rápida (jfdctfst.c), o passe das LINHAS de cada bloco 8 × 8: o texel (u, j) do bloco guarda a saída u
// da linha j. Sem CROMA: o Y (R32I); com CROMA: Cb e Cr reduzidos (RG32I). As amostras (0..255; a conta usa menos 128)
// vêm do plano do `plano.frag`.
layout(location = 0) out ivec4 saida;

uniform highp usampler2D uPlano;

void main() {
    ivec2 q = ivec2(gl_FragCoord.xy);
    int x0 = q.x & ~7;
    int u = q.x & 7;
    int d[8];
#ifdef CROMA
    int e[8];
    for (int k = 0; k < 8; k++) {
        ivec2 c = ivec2(texelFetch(uPlano, ivec2(x0 + k, q.y), 0).xy) - ivec2(128);
        d[k] = c.x;
        e[k] = c.y;
    }
    ifast(d);
    ifast(e);
    saida = ivec4(d[u], e[u], 0, 0);
#else
    for (int k = 0; k < 8; k++) d[k] = int(texelFetch(uPlano, ivec2(x0 + k, q.y), 0).x) - 128;
    ifast(d);
    saida = ivec4(d[u], 0, 0, 0);
#endif
}
