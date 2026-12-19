// 3/5 — a IDCT ISLOW (jidctint.c), o passe 1: a coluna u do bloco, saída na linha r (DESCALE de 11 bits).
layout(location = 0) out ivec4 saida;

uniform highp isampler2D uCoef;

void main() {
    ivec2 q = ivec2(gl_FragCoord.xy);
    int r = q.y & 7;
    int y0 = q.y - r;
    int a[8], o[8];
#ifdef CROMA
    int b[8], p[8];
    for (int k = 0; k < 8; k++) {
        ivec2 c = texelFetch(uCoef, ivec2(q.x, y0 + k), 0).xy;
        a[k] = c.x;
        b[k] = c.y;
    }
    islow(a, 11, o);
    islow(b, 11, p);
    saida = ivec4(o[r], p[r], 0, 0);
#else
    for (int k = 0; k < 8; k++) a[k] = texelFetch(uCoef, ivec2(q.x, y0 + k), 0).x;
    islow(a, 11, o);
    saida = ivec4(o[r], 0, 0, 0);
#endif
}
