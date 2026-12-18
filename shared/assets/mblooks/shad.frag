// Shadows/Highlights (`shad`, vídeo), 4º passe — `FilmKernel_ShadowsHighlights` (`tools/looks/dxil/239`): o bilateral
// do canto (`uBil`) lido com filtro linear em (x/2, y/2) — o canto do texel, peso de 8 bits, sem a soma do filtro (com
// ela o resto subia 40×) — e misturado ao original pela máscara das bordas borradas (`uBordas`): k = clamp((dot(B,
// (0,3; 0,59; 0,11)) − 0,01)·5,263158)^0,90909, m = bil + k·(O − bil). L = (máx + mín)(m)/2; os pesos em S dos
// realces (a partir de L = 0,3) e das sombras (abaixo de L = 0,7); ganho = (1 − ws)·((1 − wh) + wh·2^Highlights) +
// ws·2^Shadows, aplicado no linear do próprio kernel (o sRGB com × 0,94787 e 0,41667, `decodVinheta`/`codVinheta`).
// Host: ContasDoLooks.shadowsHighlights (uSombras = 2^Shadows, uRealces = 2^Highlights, em float).
uniform highp sampler2D uBil;
uniform highp sampler2D uBordas;
uniform float uSombras;
uniform float uRealces;
out vec4 fragColor;

float pesoS(float t) {
    float a = clamp(t * 2.0, 0.0, 1.0);
    float u = clamp(1.0 - (t - 0.5) * 2.0, 0.0, 1.0);
    return clamp((a * a * 0.5 + 0.5) - u * u * 0.5, 0.0, 1.0);
}

void main() {
    ivec2 p = pxAe();
    vec4 px = lerAe(uEntrada, p);
    vec3 o = px.rgb;
    // o filtro linear no canto do texel: posição x/2 (sem o + 0,5), presa na borda do tamanho inteiro
    vec2 q = vec2(p) * 0.5 - 0.5;
    vec2 i0 = floor(q);
    vec2 f = vec2(peso8(q.x - i0.x), peso8(q.y - i0.y));
    ivec2 a = clamp(ivec2(i0), ivec2(0), uTamanho - 1);
    ivec2 b = clamp(ivec2(i0) + 1, ivec2(0), uTamanho - 1);
    vec3 v00 = lerAe(uBil, a).rgb;
    vec3 v10 = lerAe(uBil, ivec2(b.x, a.y)).rgb;
    vec3 v01 = lerAe(uBil, ivec2(a.x, b.y)).rgb;
    vec3 v11 = lerAe(uBil, b).rgb;
    vec3 c0 = v00 * (1.0 - f.x) + v10 * f.x;
    vec3 c1 = v01 * (1.0 - f.x) + v11 * f.x;
    vec3 bil = c0 * (1.0 - f.y) + c1 * f.y;

    vec3 bb = lerAe(uBordas, p).rgb;
    float k = min(max(dot(bb, vec3(0.3, 0.59, 0.11)) - 0.01, 0.0) * 5.263158, 1.0);
    k = k > 0.0 ? exp2(log2(k) * 0.90909) : 0.0;
    vec3 m = (o - bil) * k + bil;
    float s = max(m.r, max(m.g, m.b)) + min(m.r, min(m.g, m.b));
    float wh = pesoS(min(max(s * 0.5 - 0.3, 0.0) * 1.42857, 1.0));
    float ws = pesoS(clamp(1.0 - max(s * 0.714285, 0.0), 0.0, 1.0));
    float g = (1.0 - ws) * ((1.0 - wh) + wh * uRealces) + ws * uSombras;
    fragColor = vec4(meia(codVinheta(decodVinheta(o) * g)), px.a);
}
