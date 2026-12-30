#version 300 es
// O nucleo sem o miolo (o que passa de 0,9 depois do borrao de caixa nao brilha, 0x2a020) e a cobertura com o Core Softness.
precision highp float;
precision highp int;
uniform highp sampler2D uDe;
uniform highp sampler2D uCaixaA;
uniform highp sampler2D uCaixaB;
uniform ivec4 uRegiao;
uniform bool uTemA;
uniform bool uTemB;
out vec4 saida;
//MASCARA
void main() {
    ivec2 p = ivec2(gl_FragCoord.xy);
    vec2 v = texelFetch(uDe, p, 0).rg;
#ifdef COM_MASCARA
    v.r *= mascara(p);
#endif
    if (all(greaterThanEqual(p, uRegiao.xy)) && all(lessThan(p, uRegiao.zw))) {
        float tira = uTemA ? clamp((texelFetch(uCaixaA, p, 0).r - 0.9) * 10.0, 0.0, 1.0) : 0.0;
        v.r = clamp(v.r - tira, 0.0, 1.0);
        if (uTemB) v.g = texelFetch(uCaixaB, p, 0).r;
    }
    saida = vec4(v, 0.0, 0.0);
}
