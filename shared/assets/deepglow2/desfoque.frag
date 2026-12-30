// Uma passada do desfoque gaussiano de um nível: de −STEPS a +STEPS (de 1 em 1, a partir de −STEPS), peso
// exp(−x²/0,12) com x = i/STEPS, normalizado. Na aberração do glow cada canal tem os próprios passos (STEPS × o
// multiplicador dele, no mínimo 1). A passada horizontal leva o fade do nível.
uniform float uPassos;
uniform vec2 uStride;
uniform float uFade;
uniform bool uLargura;
uniform bool uAberracao;
uniform vec3 uMult;          // multiplicadores (r, g, b) da aberração do glow

float peso(float x) { return exp(-0.5 * (x * x) / 0.06); }

float canal(vec2 uv, int k, float m) {
    float n = max(uPassos * m, 1.0);
    float soma = 0.0, pesos = 0.0;
    for (float i = -n; i <= n; i++) {
        float w = peso(i / n);
        soma += w * texture(uEntrada, uv + i * uStride)[k];
        pesos += w;
    }
    return soma / pesos;
}

void main() {
    vec2 uv = uvAqui();
    vec3 c;
    if (uAberracao) {
        c = vec3(canal(uv, 0, uMult.r), canal(uv, 1, uMult.g), canal(uv, 2, uMult.b));
    } else {
        vec3 soma = vec3(0.0);
        float pesos = 0.0;
        for (float i = -uPassos; i <= uPassos; i++) {
            float w = peso(i / uPassos);
            soma += w * texture(uEntrada, uv + i * uStride).rgb;
            pesos += w;
        }
        c = soma / vec3(pesos);
    }
    if (uLargura) c *= vec3(uFade);
    fragColor = gravar(c);
}
