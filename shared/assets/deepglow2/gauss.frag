// O desfoque de um nível largo numa grade menor (o caminho rápido): um gaussiano de verdade, passo de 1 pixel da grade
// na direção uDir, com o sigma (em passos) de cada canal. O sigma já desconta o quanto a grade menor borrou; o nível
// sai com a mesma largura do desfoque do plugin (que, nesses níveis, já é um gaussiano bem amostrado).
// Com o mesmo sigma nos três canais (sem a aberração do glow), dois pixels vizinhos saem numa leitura só do filtro
// linear (a grade da leitura é a do alvo, então o peso cai certinho entre os dois).
uniform vec2 uDir;          // um passo, em uv
uniform vec3 uSigma;        // sigma em passos (r, g, b)
uniform int uRaio;          // passos de cada lado
uniform float uFade;
uniform bool uLargura;
uniform bool uPares;        // os três sigmas iguais: leituras aos pares

void main() {
    vec2 uv = uvAqui();
    vec3 k = -0.5 / (uSigma * uSigma);
    vec3 soma = texture(uEntrada, uv).rgb;
    vec3 pesos = vec3(1.0);
    if (uPares) {
        for (int i = 1; i <= uRaio; i += 2) {
            float a = float(i), b = a + 1.0;
            float wa = exp(k.r * a * a), wb = exp(k.r * b * b);
            float w = wa + wb;
            float o = (a * wa + b * wb) / w;
            soma += w * (texture(uEntrada, uv + o * uDir).rgb + texture(uEntrada, uv - o * uDir).rgb);
            pesos += vec3(2.0 * w);
        }
    } else {
        for (int i = 1; i <= uRaio; i++) {
            float x = float(i);
            vec3 w = exp(k * (x * x));
            soma += w * (texture(uEntrada, uv + x * uDir).rgb + texture(uEntrada, uv - x * uDir).rgb);
            pesos += 2.0 * w;
        }
    }
    vec3 c = soma / pesos;
    if (uLargura) c *= vec3(uFade);
    fragColor = gravar(c);
}
