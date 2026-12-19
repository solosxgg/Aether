// ============================================================================================================
//  S_JpegDamage (Sapphire) — o que todos os passes dividem (vem antes de cada shader desta pasta). A conta foi
//  lida na sapphire_ae.dll e conferida no After Effects, bit a bit: tools/sjpegdamage/LEIAME.md.
//
//  O plugin roda o libjpeg 6b de verdade: cada uma das 4 faixas da imagem vira um JPEG 4:2:0 (DCT rápida IFAST,
//  a tabela padrão do Quality) e volta com a tabela de quantização TROCADA pelas escalas de frequência (IDCT
//  ISLOW, "fancy upsampling"). Aqui é a mesma conta inteira, em alvos de inteiros de 32 bits (R32I / RG32I).
//
//  Os alvos (o aparelho fraco paga cada byte da memória da GPU, e o `FramebufferPool` só reaproveita um alvo do MESMO
//  formato): o plano de amostras e as amostras decodificadas, ambos 0..255 num R8UI / RG8UI (um reaproveita o alvo do
//  outro); as linhas da DCT, os coeficientes e as colunas da IDCT num R32I / RG32I (dão a volta nos valores grandes; as
//  colunas reaproveitam o alvo das linhas).
//
//  Os alvos dos coeficientes: Y em (16·⌈Wr/16⌉) × Σ 16·⌈h/16⌉ (as faixas empilhadas, cada uma no múltiplo de 16 de
//  um iMCU); Cb e Cr juntos num RG32I da metade. Linha 0 = o topo da faixa 0. Wr × Hr = a imagem reduzida pelo
//  Res Factor (um ponto da camada a cada Res Factor px, o canto de cima-esquerda).
// ============================================================================================================

precision highp float;
precision highp int;
precision highp sampler2D;
precision highp isampler2D;
precision highp usampler2D;

uniform ivec2 uTamanho;        // a camada (W × H), em px do buffer
uniform highp sampler2D uEntrada;
uniform ivec2 uOrigem;         // o canto da camada no buffer
uniform bool uDePe;            // a cena de pé conta as linhas ao contrário

uniform ivec2 uPasso;          // o Res Factor em x e em y (inteiros ≥ 1)
uniform ivec2 uReduzida;       // Wr × Hr
uniform ivec4 uFaixaY0;        // a primeira linha de cada faixa na imagem reduzida
uniform ivec4 uFaixaH;         // a altura de cada faixa (0 = vazia)
uniform ivec4 uFaixaT;         // a primeira linha de cada faixa no alvo do Y (o croma usa a metade)

/** O byte (reto, 0..255) do ponto (x, y) da imagem reduzida. O plugin passa por 12 bits (1,0 = 4096) e volta com >> 4:
 *  o byte da camada entra intacto. */
ivec3 reduzido(ivec2 pr) {
    ivec2 p = pr * uPasso;
    if (uDePe) p.y = uTamanho.y - 1 - p.y;
    vec4 c = texelFetch(uEntrada, p + uOrigem, 0);
    return ivec3(floor(clamp(c.rgb, 0.0, 1.0) * 255.0 + 0.5));
}

/** A faixa de uma linha do alvo do Y (o croma passa a linha × 2). As faixas vazias têm o mesmo começo da seguinte. */
int faixaDaLinha(int t) {
    int b = 3;
    while (b > 0 && t < uFaixaT[b]) b--;
    return b;
}

int faixaDaLinhaReduzida(int y) {
    int b = 3;
    while (b > 0 && y < uFaixaY0[b]) b--;
    return b;
}

// ---- jccolor.c: RGB -> YCbCr com as tabelas de 16 bits ---------------------------------------------------------
int lumaDe(ivec3 c) { return (19595 * c.r + 38470 * c.g + 7471 * c.b + 32768) >> 16; }
ivec2 cromaDe(ivec3 c) {
    int cb = (-11059 * c.r - 21709 * c.g + 32768 * c.b + (128 << 16) + 32767) >> 16;
    int cr = (32768 * c.r - 27439 * c.g - 5329 * c.b + (128 << 16) + 32767) >> 16;
    return ivec2(cb, cr);
}

/** O Y do ponto (x, y) da faixa b, com a borda repetida até o múltiplo de 16 (jcprepct / fullsize_downsample). */
int lumaNaFaixa(int b, int x, int y) {
    ivec2 pr = ivec2(min(x, uReduzida.x - 1), uFaixaY0[b] + min(y, uFaixaH[b] - 1));
    return lumaDe(reduzido(pr));
}

/** O Cb/Cr reduzido (h2v2_downsample: a soma 2 × 2 + o viés 1, 2, 1, 2… das colunas, >> 2). As linhas além de
 *  ⌈h/2⌉ repetem a última (o iMCU completado com a última linha reduzida). */
ivec2 cromaNaFaixa(int b, int cx, int cy) {
    int h = uFaixaH[b];
    int W = uReduzida.x;
    cy = min(cy, (h + 1) / 2 - 1);
    int y0 = uFaixaY0[b] + min(2 * cy, h - 1);
    int y1 = uFaixaY0[b] + min(2 * cy + 1, h - 1);
    int x0 = min(2 * cx, W - 1);
    int x1 = min(2 * cx + 1, W - 1);
    ivec2 s = cromaDe(reduzido(ivec2(x0, y0))) + cromaDe(reduzido(ivec2(x1, y0)))
            + cromaDe(reduzido(ivec2(x0, y1))) + cromaDe(reduzido(ivec2(x1, y1)));
    int vies = (cx & 1) == 0 ? 1 : 2;
    return (s + ivec2(vies)) >> 2;
}

// ---- jfdctfst.c (sem USE_ACCURATE_ROUNDING: MULTIPLY = (v · c) >> 8) ------------------------------------------
int M8(int v, int c) { return (v * c) >> 8; }

void ifast(inout int d[8]) {
    int t0 = d[0] + d[7], t7 = d[0] - d[7], t1 = d[1] + d[6], t6 = d[1] - d[6];
    int t2 = d[2] + d[5], t5 = d[2] - d[5], t3 = d[3] + d[4], t4 = d[3] - d[4];
    int t10 = t0 + t3, t13 = t0 - t3, t11 = t1 + t2, t12 = t1 - t2;
    d[0] = t10 + t11;
    d[4] = t10 - t11;
    int z1 = M8(t12 + t13, 181);
    d[2] = t13 + z1;
    d[6] = t13 - z1;
    t10 = t4 + t5;
    t11 = t5 + t6;
    t12 = t6 + t7;
    int z5 = M8(t10 - t12, 98);
    int z2 = M8(t10, 139) + z5;
    int z4 = M8(t12, 334) + z5;
    int z3 = M8(t11, 181);
    int z11 = t7 + z3, z13 = t7 - z3;
    d[5] = z13 + z2;
    d[3] = z13 - z2;
    d[1] = z11 + z4;
    d[7] = z11 - z4;
}

// ---- jidctint.c (inteiros de 32 bits que dão a volta, como o vpmulld do plugin) ---------------------------------
void islow(in int i[8], int sh, out int o[8]) {
    int z2 = i[2], z3 = i[6];
    int z1 = (z2 + z3) * 4433;
    int t2 = z1 + z3 * -15137;
    int t3 = z1 + z2 * 6270;
    int t0 = (i[0] + i[4]) << 13;
    int t1 = (i[0] - i[4]) << 13;
    int t10 = t0 + t3, t13 = t0 - t3, t11 = t1 + t2, t12 = t1 - t2;
    t0 = i[7]; t1 = i[5]; t2 = i[3]; t3 = i[1];
    z1 = t0 + t3; z2 = t1 + t2; z3 = t0 + t2;
    int z4 = t1 + t3;
    int z5 = (z3 + z4) * 9633;
    t0 *= 2446; t1 *= 16819; t2 *= 25172; t3 *= 12299;
    z1 *= -7373; z2 *= -20995; z3 *= -16069; z4 *= -3196;
    z3 += z5; z4 += z5;
    t0 += z1 + z3; t1 += z2 + z4; t2 += z2 + z3; t3 += z1 + z4;
    int r = 1 << (sh - 1);
    o[0] = (t10 + t3 + r) >> sh; o[7] = (t10 - t3 + r) >> sh;
    o[1] = (t11 + t2 + r) >> sh; o[6] = (t11 - t2 + r) >> sh;
    o[2] = (t12 + t1 + r) >> sh; o[5] = (t12 - t1 + r) >> sh;
    o[3] = (t13 + t0 + r) >> sh; o[4] = (t13 - t0 + r) >> sh;
}

/** O range_limit da IDCT (prepare_range_limit_table, índice = valor & 1023): o que passa de 383 dá a volta. */
int limite(int v) {
    int i = v & 1023;
    if (i < 128) return i + 128;
    if (i < 512) return 255;
    if (i < 896) return 0;
    return i - 896;
}
