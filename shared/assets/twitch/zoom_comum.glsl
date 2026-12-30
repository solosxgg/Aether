// CrashZoomFilter (Scale Motion Blur): os raios ficam numa textura de (R + 1) colunas por raio; com mais raios que
// o lado máximo, em blocos lado a lado. uRaios = P (os pixels da borda), uR = amostras por raio.
uniform int uRaios;
uniform int uR;
uniform int uLinhas;        // raios por bloco (= altura da textura)

ivec2 texDoRaio(int p, int j) { return ivec2(j + (p / uLinhas) * (uR + 1), p % uLinhas); }
void raioDoTex(ivec2 t, out int p, out int j) { p = (t.x / (uR + 1)) * uLinhas + t.y; j = t.x % (uR + 1); }

/** O pixel da borda onde o raio p termina (no sentido horário a partir do canto de cima). */
vec2 pontaDoRaio(int p, int w, int h) {
    if (p < w) return vec2(float(p), 0.0);
    if (p < w + h) return vec2(float(w - 1), float(p - w));
    if (p < 2 * w + h) return vec2(float(2 * w - p - 1 + h), float(h - 1));
    return vec2(0.0, float(2 * (w + h) - p - 1));
}
