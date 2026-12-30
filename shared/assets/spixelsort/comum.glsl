// ============================================================================================================
//  S_PixelSort (Sapphire) — o que os passes dividem (vem antes de cada shader desta pasta). Regras medidas no After
//  Effects: tools/sapphire5c/LEIAME.md e tools/sapphire5c/benchmark/linhas.py.
//
//  A ordenação corre numa GRADE (RG16UI): cada linha do efeito (reta, raio ou círculo) ocupa um trecho de uma linha da
//  grade, na ordem em que o efeito anda. Só `elementos.frag` e `saida.frag` conhecem a geometria.
// ============================================================================================================
precision highp float;
precision highp int;
precision highp sampler2D;
precision highp usampler2D;

uniform ivec2 uTamanho;        // a camada do AE (W × H), em px do buffer
uniform highp sampler2D uEntrada;
uniform ivec2 uOrigem;         // o canto da camada no buffer
uniform bool uDePe;            // a cena de pé conta as linhas ao contrário
uniform bool uNormal;          // Opacity Normal: a conta é na cor pré-multiplicada (senão, na reta)
uniform ivec2 uGrade;          // largura e altura da grade

/** O pixel (x, y) da camada (linha 0 = topo), reto, como o buffer o guarda. */
vec4 camada(ivec2 p) {
    if (uDePe) p.y = uTamanho.y - 1 - p.y;
    return texelFetch(uEntrada, p + uOrigem, 0);
}

uint embaralha(uint v) {
    v = v * 747796405u + 2891336453u;
    v = ((v >> ((v >> 28u) + 4u)) ^ v) * 277803737u;
    return (v >> 22u) ^ v;
}

float sorteio(uint a, uint b, uint c) {
    return (float(embaralha(embaralha(embaralha(a) + b) + c) >> 8u) + 0.5) / 16777216.0;
}
