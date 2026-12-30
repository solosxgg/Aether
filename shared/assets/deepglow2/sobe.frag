// A subida de um nível para o de cima: tenda 3×3 (1 2 1 / 2 4 2 / 1 2 1, ÷16) com passo (1/uEntradaRes)·(uEntradaRes/
// uSaida) — o plugin conta assim, e em float isso não é exatamente 1/uSaida. A mistura com o que já está no alvo
// (Screen: 1, 1 − src; Add: 1, 1) é a do GL, ligada pelo passe.
uniform vec2 uEntradaRes;
uniform vec2 uSaida;

void main() {
    vec2 uv = uvAqui();
    vec2 o = (1.0 / uEntradaRes) * (uEntradaRes / uSaida);
    vec3 c = texture(uEntrada, uv).rgb * 4.0;
    c += (texture(uEntrada, uv + vec2(0.0, o.y)).rgb + texture(uEntrada, uv + vec2(-o.x, 0.0)).rgb +
          texture(uEntrada, uv + vec2(o.x, 0.0)).rgb + texture(uEntrada, uv + vec2(0.0, -o.y)).rgb) * 2.0;
    c += texture(uEntrada, uv + vec2(-o.x, o.y)).rgb + texture(uEntrada, uv + vec2(o.x, o.y)).rgb +
         texture(uEntrada, uv + vec2(-o.x, -o.y)).rgb + texture(uEntrada, uv + vec2(o.x, -o.y)).rgb;
    fragColor = gravar(c * (1.0 / 16.0));
}
