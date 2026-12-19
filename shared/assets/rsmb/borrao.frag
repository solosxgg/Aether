// RSMB 10: o borrão (motionBlurHigh, a qualidade Best): em cada pixel, v = Blur Amount x o fluxo (de meia resolução,
// lido bilinear em x vezes a razão das resoluções) / a razão / 2; n = int(max(|v| + 1, 2)); n amostras de x a x + v e
// n - 1 de x - v/(n-1) a x - v, a posição somada passo a passo como no kernel; média das que caem dentro da camada,
// lidas bilineares na cor PRÉ-multiplicada (a do After Effects). A saída volta a cor reta, a do buffer da camada.
//
// Tudo em coordenadas do After Effects (linha 0 = topo da camada): o retângulo da camada no buffer é uRet, e uDePe
// diz se o buffer guarda a linha 0 embaixo (cena guardada de pé).
// Montagem (o Kotlin põe antes): "#version 300 es".
precision highp float;
precision highp int;
precision highp sampler2D;

in vec2 vTexCoord;
out vec4 fragColor;

uniform sampler2D uCor;       // a camada no instante (RGBA8, cor reta), o buffer inteiro
uniform sampler2D uFluxo;     // o fluxo (rgba32f), em px da resolução dele
uniform ivec2 uTamFluxo;
uniform ivec4 uRet;           // x, y (do canto do buffer, em texels) e largura, altura da camada
uniform bool uDePe;
uniform float uQuantidade;    // Blur Amount (> 0) com o sinal do fim do fluxo: o Kotlin manda -Blur Amount
uniform int uMaxAmostras;

vec4 texelAe(ivec2 p) {
    // p em coordenadas da camada (linha 0 = topo), já dentro dela
    ivec2 q = uDePe ? ivec2(p.x, uRet.w - 1 - p.y) : p;
    vec4 c = texelFetch(uCor, uRet.xy + q, 0);
    return vec4(c.rgb * c.a, c.a);
}

vec4 corBilinear(vec2 p) {
    ivec2 tam = uRet.zw;
    p = clamp(p, vec2(0.0), vec2(tam - 1));
    vec2 f = floor(p);
    ivec2 i0 = ivec2(f);
    ivec2 i1 = min(i0 + 1, tam - 1);
    vec2 a = p - f;
    vec4 v00 = texelAe(i0);
    vec4 v10 = texelAe(ivec2(i1.x, i0.y));
    vec4 v01 = texelAe(ivec2(i0.x, i1.y));
    vec4 v11 = texelAe(i1);
    vec4 cima = v00 + a.x * (v10 - v00);
    vec4 baixo = v01 + a.x * (v11 - v01);
    return cima + a.y * (baixo - cima);
}

vec2 fluxoBilinear(vec2 p) {
    ivec2 tam = uTamFluxo;
    p = clamp(p, vec2(0.0), vec2(tam - 1));
    vec2 f = floor(p);
    ivec2 i0 = ivec2(f);
    ivec2 i1 = min(i0 + 1, tam - 1);
    vec2 a = p - f;
    vec2 v00 = texelFetch(uFluxo, i0, 0).xy;
    vec2 v10 = texelFetch(uFluxo, ivec2(i1.x, i0.y), 0).xy;
    vec2 v01 = texelFetch(uFluxo, ivec2(i0.x, i1.y), 0).xy;
    vec2 v11 = texelFetch(uFluxo, i1, 0).xy;
    vec2 cima = v00 + a.x * (v10 - v00);
    vec2 baixo = v01 + a.x * (v11 - v01);
    return cima + a.y * (baixo - cima);
}

void main() {
    ivec2 px = ivec2(gl_FragCoord.xy);
    ivec2 local = px - uRet.xy;
    if (local.x < 0 || local.y < 0 || local.x >= uRet.z || local.y >= uRet.w) {
        fragColor = texelFetch(uCor, px, 0);
        return;
    }
    if (uDePe) local.y = uRet.w - 1 - local.y;
    float W = float(uRet.z);
    float H = float(uRet.w);
    vec2 razao = vec2(uTamFluxo) / vec2(uRet.zw);
    vec2 escala = (0.5 / razao) * uQuantidade;
    vec2 v = escala * fluxoBilinear(vec2(local) * razao);
    float dist = length(v);
    int n = int(max(dist + 1.0, 2.0));
    n = min(n, uMaxAmostras);
    vec2 delta = v / float(n - 1);
    vec4 soma = vec4(0.0);
    float usados = 0.0;
    vec2 centro = vec2(local);
    vec2 f = centro;
    for (int l = 0; l < 4096; l++) {
        if (l >= n) break;
        if (!(f.x < 0.0 || f.x >= W || f.y < 0.0 || f.y >= H)) {
            soma += corBilinear(f);
            usados += 1.0;
        }
        f += delta;
    }
    f = centro - delta;
    for (int l = 1; l < 4096; l++) {
        if (l >= n) break;
        if (!(f.x < 0.0 || f.x >= W || f.y < 0.0 || f.y >= H)) {
            soma += corBilinear(f);
            usados += 1.0;
        }
        f -= delta;
    }
    vec4 m = soma / max(usados, 1.0);
    fragColor = m.a > 0.0 ? vec4(m.rgb / m.a, m.a) : vec4(0.0);
}
