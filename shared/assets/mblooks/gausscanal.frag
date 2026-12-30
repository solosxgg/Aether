// O blur por canal da Halation sem compute shader (GLES 3.0 / Desktop GL): um gaussiano separável,
// uma direção por passe, com um sigma por canal.
out vec4 fragColor;

uniform ivec2 uDirecao;
uniform vec3 uSigma;
uniform int uRaio;
/** Lê o alfa nos três canais (o alfa borrado também difere por canal). */
uniform bool uSoAlfa;

vec4 ler(ivec2 q) {
    q = clamp(q, ivec2(0), uTamanho - 1);
    if (uDePe) q.y = uTamanho.y - 1 - q.y;
    vec4 v = texelFetch(uEntrada, q, 0);
    return uSoAlfa ? v.aaaa : v;
}

void main() {
    ivec2 p = pxAe();
    vec3 s = max(uSigma, vec3(1e-4));
    vec4 k = -0.5 / (s.rgbb * s.rgbb);
    vec4 soma = ler(p);
    vec4 pesos = vec4(1.0);
    for (int i = 1; i <= uRaio; i++) {
        vec4 w = exp(float(i * i) * k);
        soma += (ler(p + uDirecao * i) + ler(p - uDirecao * i)) * w;
        pesos += 2.0 * w;
    }
    fragColor = meia(soma / pesos);
}
