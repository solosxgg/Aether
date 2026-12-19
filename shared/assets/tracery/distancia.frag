// Passe 1a do DRAGOY Tracery: a distância |RGB − Key Color| borrada na HORIZONTAL.
//
// O plugin faz, por pixel, a gaussiana 2D de raio ceil(Blur) e sigma = Blur sobre colorDistance(cor reta, keyColor),
// dividida pela soma dos pesos (`gaussianBlur` do frag do Tracery.aex). O peso exp(−(x² + y²)/2σ²) é o produto dos dois
// eixos e a constante some na divisão: dois passes de 1D dão a mesma conta (só a ordem das somas muda). A saída é o
// float em bits (alvo R32UI), linha 0 = linha de CIMA da camada.
// [uPassoX]: a coluna k do alvo é a coluna k·uPassoX da camada. Sem o Show Mask só as colunas da grade da detecção
// (o meio passo) são lidas depois, e só elas são feitas.
uniform sampler2D uEntrada;   // o buffer da cadeia, cor pré-multiplicada
uniform int uPassoX;
uniform vec4 uChave;          // Key Color (R, G, B, A) / 255
uniform float uRaio;          // Blur Strength (px da camada)
out uvec4 fragColor;

float distancia(ivec2 p) {
    vec4 c = texelFetch(uEntrada, doBuffer(p), 0);
    // O AE entrega a cor RETA (o plugin a pré-multiplica para mostrar, mas a chave mede a reta).
    vec3 reta = c.a > 0.0 ? c.rgb / c.a : vec3(0.0);
    return length(reta - uChave.rgb);
}

float gaussiana(float x, float sigma) {
    return (1.0 / (sqrt(2.0 * 3.14159) * sigma)) * exp(-(x * x) / (2.0 * sigma * sigma));
}

void main() {
    ivec2 p = ivec2(int(gl_FragCoord.x) * uPassoX, int(gl_FragCoord.y));
    float d;
    if (uRaio <= 0.0) {
        d = distancia(p);
    } else {
        int k = int(ceil(uRaio));
        float soma = 0.0;
        float pesos = 0.0;
        for (int x = -k; x <= k; ++x) {
            float w = gaussiana(float(x), uRaio);
            soma += distancia(p + ivec2(x, 0)) * w;
            pesos += w;
        }
        d = soma / pesos;
    }
    fragColor = uvec4(floatBitsToUint(d), 0u, 0u, 0u);
}
