// 4/5 — a IDCT ISLOW, o passe 2: a linha do bloco, saída na coluna x (DESCALE de 18 bits) e o range_limit: a
// amostra decodificada, 0..255 (R8UI / RG8UI: um byte por amostra).
layout(location = 0) out uvec4 saida;

uniform highp isampler2D uColunas;

void main() {
    ivec2 q = ivec2(gl_FragCoord.xy);
    int x = q.x & 7;
    int x0 = q.x - x;
    int a[8], o[8];
#ifdef CROMA
    int b[8], p[8];
    for (int k = 0; k < 8; k++) {
        ivec2 c = texelFetch(uColunas, ivec2(x0 + k, q.y), 0).xy;
        a[k] = c.x;
        b[k] = c.y;
    }
    islow(a, 18, o);
    islow(b, 18, p);
    saida = uvec4(uint(limite(o[x])), uint(limite(p[x])), 0u, 0u);
#else
    for (int k = 0; k < 8; k++) a[k] = texelFetch(uColunas, ivec2(x0 + k, q.y), 0).x;
    islow(a, 18, o);
    saida = uvec4(uint(limite(o[x])), 0u, 0u, 0u);
#endif
}
