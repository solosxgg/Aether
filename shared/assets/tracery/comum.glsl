// O comum dos passes do DRAGOY Tracery (ver render/PasseDoTracery.kt). O `#version 300 es` vem do Kotlin.
precision highp float;
precision highp int;
precision highp sampler2D;
precision highp usampler2D;

// A camada no buffer da cadeia: tamanho, coluna da esquerda e a primeira linha GL dela.
uniform ivec2 uTamanho;
uniform ivec2 uOrigem;
// O buffer da cadeia está "de pé" (GL: a linha 0 é a de BAIXO da imagem).
uniform bool uDePe;

// O pixel do buffer (x, linha GL) para o da camada com y = 0 EM CIMA (a convenção do plugin: o AE sobe o buffer sem
// inverter). Fora da camada: x ou y fora de [0, tamanho).
ivec2 daCamada(ivec2 frag) {
    int x = frag.x - uOrigem.x;
    int r = frag.y - uOrigem.y;
    int y = uDePe ? (uTamanho.y - 1 - r) : r;
    return ivec2(x, y);
}

// O pixel da camada (y em cima) para o buffer da cadeia, preso à camada (o CLAMP_TO_EDGE da textura do plugin).
ivec2 doBuffer(ivec2 p) {
    p = clamp(p, ivec2(0), uTamanho - 1);
    int r = uDePe ? (uTamanho.y - 1 - p.y) : p.y;
    return ivec2(p.x + uOrigem.x, r + uOrigem.y);
}
