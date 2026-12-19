// Passe 1c do DRAGOY Tracery: a máscara binária SÓ nos pontos que a detecção lê, 32 pontos por pixel (em bits).
//
// A inundação do plugin parte dos pontos (k·s, l·s) e anda ±s/2: só os pontos (i·s/2, j·s/2) da camada são lidos
// (a "grade"). Aqui cada um é a mesma conta do mascara.frag (borrão vertical + 1 − smoothstep + step(0,5)), e o pixel
// (c, j) guarda os pontos i = 32·c … 32·c + 31 da linha j: o bit b do byte k é o ponto 32·c + 8·k + b. RGBA8: o byte
// volta exato (n/255 → n). A CPU lê ~1/32 do que leria com a máscara inteira (1/128 no Standard).
uniform usampler2D uHorizontal;  // o passe 1a: a coluna i da grade é a coluna i·uColunaH dele
uniform float uRaio;
uniform float uLimiar;           // Threshold, em % (cru, como o plugin manda)
uniform int uMeio;               // s/2: a distância entre dois pontos da grade, em px da camada
uniform int uColunaH;
uniform ivec2 uGrade;            // pontos da grade (largura, altura)
out vec4 fragColor;

float gaussiana(float x, float sigma) {
    return (1.0 / (sqrt(2.0 * 3.14159) * sigma)) * exp(-(x * x) / (2.0 * sigma * sigma));
}

float lido(ivec2 p) {
    p = clamp(p, ivec2(0), uTamanho - 1);
    return uintBitsToFloat(texelFetch(uHorizontal, ivec2(p.x * uColunaH, p.y), 0).r);
}

// O ponto (i, j) da grade está dentro da máscara (a conta do mascara.frag no pixel (i·s/2, j·s/2)).
bool dentro(int i, int j) {
    ivec2 p = ivec2(i, j * uMeio);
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
    return step(0.5, mask) > 0.5;
}

void main() {
    int c = int(gl_FragCoord.x);
    int j = int(gl_FragCoord.y);
    vec4 bytes = vec4(0.0);
    for (int k = 0; k < 4; k++) {
        int n = 0;
        for (int b = 0; b < 8; b++) {
            int i = c * 32 + k * 8 + b;
            if (i < uGrade.x && dentro(i, j)) n += 1 << b;
        }
        bytes[k] = float(n) / 255.0;
    }
    fragColor = bytes;
}
