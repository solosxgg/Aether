// A descida de um nível: 13 leituras em volta do pixel (centro 1/8, cantos 1/32, meios das bordas 1/16, as quatro
// diagonais de meio passo 1/8). O passo é 1/uRes — o plugin passa o tamanho do nível de DESTINO.
uniform vec2 uRes;

void main() {
    vec2 uv = uvAqui();
    vec2 t = 1.0 / uRes;
    vec3 soma = texture(uEntrada, uv).rgb * 0.125;
    soma += (texture(uEntrada, uv + vec2(-2.0, 2.0) * t).rgb + texture(uEntrada, uv + vec2(2.0, 2.0) * t).rgb +
             texture(uEntrada, uv + vec2(-2.0, -2.0) * t).rgb + texture(uEntrada, uv + vec2(2.0, -2.0) * t).rgb) * 0.03125;
    soma += (texture(uEntrada, uv + vec2(0.0, 2.0) * t).rgb + texture(uEntrada, uv + vec2(-2.0, 0.0) * t).rgb +
             texture(uEntrada, uv + vec2(2.0, 0.0) * t).rgb + texture(uEntrada, uv + vec2(0.0, -2.0) * t).rgb) * 0.0625;
    soma += (texture(uEntrada, uv + vec2(-1.0, 1.0) * t).rgb + texture(uEntrada, uv + vec2(1.0, 1.0) * t).rgb +
             texture(uEntrada, uv + vec2(-1.0, -1.0) * t).rgb + texture(uEntrada, uv + vec2(1.0, -1.0) * t).rgb) * 0.125;
    fragColor = gravar(soma);
}
