// DirectionBlurFilter, passo 1 (FUN_18001d660 / FUN_18001e0e0): a imagem girada para o traço ficar na horizontal, de
// tamanho W'×H' (FUN_180045f40). Cada canal do RGB split tem o seu giro; sem split os três são iguais.
//   parte 0 → (a do vermelho, R, G, B); parte 1 → (a do verde, a do azul, 0, 0).
uniform ivec2 uFonte;       // tamanho da camada (uEntrada, pré-multiplicada, 8 bits)
uniform int uModo;
uniform vec2 uGiroR;        // (cos, sen) = (p178, p180) do giro do canal
uniform vec2 uGiroG;
uniform vec2 uGiroB;
uniform int uParte;

vec4 amostra(vec2 cs, float u, float v) {
    float w = float(uFonte.x);
    float h = float(uFonte.y);
    float x = cs.y * v + (-0.0 - cs.x) * u + (w - 1.0) * 0.5;
    float y = (-0.0 - cs.y) * u + (-0.0 - cs.x) * v + (h - 1.0) * 0.5;
    bool d;
    x = borda(x, w, uModo, d);
    y = borda(y, h, uModo, d);
    return bilinear(uEntrada, uFonte, x, y);
}

void main() {
    ivec2 q = aqui();
    float u = float(q.x) - float(uTamanho.x - 1) * 0.5;
    float v = float(q.y) - float(uTamanho.y - 1) * 0.5;
    vec4 r = amostra(uGiroR, u, v);
    vec4 g = amostra(uGiroG, u, v);
    vec4 b = amostra(uGiroB, u, v);
    fragColor = uParte == 0 ? vec4(r.x, r.y, g.z, b.w) : vec4(g.x, b.x, 0.0, 0.0);
}
