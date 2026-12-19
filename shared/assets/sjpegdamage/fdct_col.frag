// 2/5 — o passe das COLUNAS da DCT rápida, a quantização do codificador (jcdctmgr.c: divisor da IFAST, arredonda para
// o zero), e já a volta do decodificador: o coeficiente × a tabela TROCADA (as escalas de frequência), mais os erros
// do Error Rate (o gancho que o plugin pôs dentro da IDCT soma nos coeficientes já desquantizados; a CPU os calcula,
// ver ContasDoJpegDamage.erros). Índice natural do coeficiente = v · 8 + u.
layout(location = 0) out ivec4 saida;

uniform highp isampler2D uLinhas;
uniform highp isampler2D uErros;
uniform bool uComErros;
uniform int uDiv[64];          // DESCALE(q · aanscale, 11): a tabela do Quality no codificador
uniform int uQ[64];            // a tabela trocada do decodificador (16 bits)

int quantiza(int t, int div) {
    int a = abs(t) + (div >> 1);
    int r = a >= div ? a / div : 0;
    return t < 0 ? -r : r;
}

void main() {
    ivec2 q = ivec2(gl_FragCoord.xy);
    int v = q.y & 7;
    int y0 = q.y - v;
    int i = v * 8 + (q.x & 7);
    int d[8];
#ifdef CROMA
    int e[8];
    for (int k = 0; k < 8; k++) {
        ivec2 l = texelFetch(uLinhas, ivec2(q.x, y0 + k), 0).xy;
        d[k] = l.x;
        e[k] = l.y;
    }
    ifast(d);
    ifast(e);
    ivec2 c = ivec2(quantiza(d[v], uDiv[i]), quantiza(e[v], uDiv[i])) * uQ[i];
#else
    for (int k = 0; k < 8; k++) d[k] = texelFetch(uLinhas, ivec2(q.x, y0 + k), 0).x;
    ifast(d);
    ivec2 c = ivec2(quantiza(d[v], uDiv[i]) * uQ[i], 0);
#endif
    if (uComErros) c += texelFetch(uErros, q, 0).xy;
    saida = ivec4(c, 0, 0);
}
