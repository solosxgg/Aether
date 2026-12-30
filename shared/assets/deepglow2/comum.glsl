// ============================================================================================================
//  Deep Glow 2 (Plugin Everything, PEDG2) — o que todos os passes dividem (vem logo depois do `#version`).
//  A conta foi lida no DeepGlow2.aex e conferida no After Effects: tools/deepglow2/benchmark (emu.py, comparar.py).
//
//  Os alvos internos são RGBA16F com filtro linear e borda espelhada, como os do plugin. A linha 0 deles é o TOPO
//  da camada (o plugin sobe a camada assim); só o `subir` e a `saida` falam com o buffer da cadeia.
// ============================================================================================================
#ifdef GL_ES
precision highp float;
precision highp int;
#endif

uniform highp sampler2D uEntrada;
uniform ivec2 uTamanho;     // o alvo deste passe
in vec2 vTexCoord;          // do quad de tela cheia (0,0 no canto da linha 0)
out vec4 fragColor;

/**
 * A coordenada do pixel no alvo, de 0 a 1. É a do quad interpolada, como no plugin — e não gl_FragCoord/tamanho, que
 * difere no último bit e muda o peso do filtro linear (1 ulp de float16 em ~0,4 % dos pixels por nível).
 */
vec2 uvAqui() { return vTexCoord; }

// A meia precisão como o plugin a recebe (medido na GPU do AE, uma RTX 3060): o que um shader grava num alvo
// RGB16F é TRUNCADO (para zero) a float16, e a subida da camada (bytes → RGB16F, pelo driver) ARREDONDA para o mais
// próximo. Cada aparelho grava float16 do seu jeito; aqui o valor já sai exato em float16, e a gravação não muda nada.
float ulpDaMeia(float a) {
    if (a < 6.103515625e-05) return 5.9604644775390625e-08;   // subnormais: 2^-24
    float e = floor(log2(a));
    if (exp2(e) > a) e -= 1.0;
    else if (exp2(e + 1.0) <= a) e += 1.0;
    return exp2(e - 10.0);
}
float meiaTruncada(float v) {
    float a = min(abs(v), 65504.0);
    float u = ulpDaMeia(a);
    return sign(v) * floor(a / u) * u;
}
float meiaArredondada(float v) {
    float a = min(abs(v), 65504.0);
    float u = ulpDaMeia(a);
    return sign(v) * floor(a / u + 0.5) * u;
}
vec4 gravar(vec3 c) { return vec4(meiaTruncada(c.r), meiaTruncada(c.g), meiaTruncada(c.b), 1.0); }
