// Passe 1b do DRAGOY Tracery: o borrão VERTICAL da distância e a máscara binária do plugin:
//   mask = 1 − smoothstep(0, Threshold/100, d);  binaryMask = step(0,5, mask)
// Saída RGBA8 (R = máscara 0 ou 1), linha 0 = linha de CIMA da camada: é ela que volta para a CPU (a detecção) e que o
// passe 2 mostra no Show Mask.
uniform usampler2D uHorizontal;
uniform float uRaio;
uniform float uLimiar;        // Threshold, em % (cru, como o plugin manda)
out vec4 fragColor;

float gaussiana(float x, float sigma) {
    return (1.0 / (sqrt(2.0 * 3.14159) * sigma)) * exp(-(x * x) / (2.0 * sigma * sigma));
}

float lido(ivec2 p) {
    p = clamp(p, ivec2(0), uTamanho - 1);
    return uintBitsToFloat(texelFetch(uHorizontal, p, 0).r);
}

void main() {
    ivec2 p = ivec2(gl_FragCoord.xy);
    float d;
    if (uRaio <= 0.0) {
        d = lido(p);
    } else {
        int k = int(ceil(uRaio));
        float soma = 0.0;
        float pesos = 0.0;
        for (int y = -k; y <= k; ++y) {
            float w = gaussiana(float(y), uRaio);
            soma += lido(p + ivec2(0, y)) * w;
            pesos += w;
        }
        d = soma / pesos;
    }
    float mask = 1.0 - smoothstep(0.0, uLimiar / 100.0, d);
    float binaria = step(0.5, mask);
    fragColor = vec4(binaria, binaria, binaria, 1.0);
}
