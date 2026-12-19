// O comum dos passes do Satori Curve Tracer (ver render/PasseDoCurveTracer.kt). O `#version 300 es` vem do Kotlin.
precision highp float;
precision highp int;
precision highp sampler2D;

// A camada no buffer da cadeia: tamanho, coluna da esquerda e a primeira linha GL dela.
uniform ivec2 uTamanho;
uniform ivec2 uOrigem;
// O buffer da cadeia está "de pé" (GL: a linha 0 é a de BAIXO da imagem).
uniform bool uDePe;

// A camada do app chega pré-multiplicada; o AE de 8 bpc entrega ao plugin a cor RETA (medido no ZT Auto Shader).
vec4 reta(vec4 c) {
    return c.a > 0.0 ? vec4(c.rgb / c.a, c.a) : vec4(0.0);
}

// O pixel do buffer (x, linha GL) para o da camada com y = 0 EM CIMA (a convenção do plugin: o AE sobe a imagem sem
// inverter, e a linha 0 dela é o y = −1 do GL do plugin). Fora da camada: x ou y fora de [0, tamanho).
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
