// 0/5 — o PLANO de amostras (0..255): RGB -> YCbCr (e a média 2 × 2 do croma) UMA vez por amostra, na grade dos
// alvos dos coeficientes (faixas empilhadas, borda repetida até o múltiplo de 16). Sem CROMA: o Y (R8UI); com CROMA:
// Cb e Cr reduzidos (RG8UI). Antes, cada texel do fdct_lin refazia a leitura da camada e a conta de cor das 8 amostras
// da sua linha (32 leituras e 32 conversões por texel no croma), e os 8 texels de uma linha faziam as mesmas.
layout(location = 0) out uvec4 saida;

void main() {
    ivec2 q = ivec2(gl_FragCoord.xy);
#ifdef CROMA
    int b = faixaDaLinha(q.y * 2);
    int yl = q.y - uFaixaT[b] / 2;
    saida = uvec4(cromaNaFaixa(b, q.x, yl), 0u, 0u);
#else
    int b = faixaDaLinha(q.y);
    int yl = q.y - uFaixaT[b];
    saida = uvec4(uint(lumaNaFaixa(b, q.x, yl)), 0u, 0u, 0u);
#endif
}
