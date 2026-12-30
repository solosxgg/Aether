// CrashZoom, passo 4 (FUN_18001cde0): cada pixel acha o seu raio (onde a reta do centro por ele cruza a borda) e a
// distância, e mistura os dois raios vizinhos nas duas amostras vizinhas. Depois o Blur Holdout (uSeg) e o fim
// pré-multiplicado com +0,5.
uniform vec2 uCentro;
uniform bool uPreSaida;
uniform int uSeg;
uniform float uThr;
uniform float uSharp;

vec4 ray(int p, int j) { return texelFetch(uEntrada, texDoRaio(p, j), 0); }

void main() {
    ivec2 q = aqui();
    int w = uTamanho.x;
    int h = uTamanho.y;
    float cx = uCentro.x;
    float cy = uCentro.y;
    float dyy = float(q.y) - cy;
    float dxx = float(q.x) - cx;
    float r = sqrt(dxx * dxx + dyy * dyy);
    bool zero = r == 0.0;
    float rs = zero ? 1.0 : r;
    dyy = dyy * (1.0 / rs);
    dxx = dxx * (1.0 / rs);
    float t = 0.0;
    float x;
    float y;
    // Folga F: nos pixels da própria borda (e nos cantos) o float32 cai um fio fora do intervalo que o double do
    // plugin acerta, e o pixel pegaria o raio 0. Com a folga, o ponto é preso ao lado; nos cantos os dois lados dão o
    // mesmo t.
    const float F = 1e-3;
    float W1 = float(w - 1);
    float H1 = float(h - 1);
    if (dyy < 0.0) { x = ((-0.0 - cy) / dyy) * dxx + cx; if (x >= -F && x <= W1 + F) t = clamp(x, 0.0, W1); }
    if (dyy > 0.0) { x = ((H1 - cy) / dyy) * dxx + cx; if (x >= -F && x <= W1 + F) t = float(h - 1 + w * 2) - clamp(x, 0.0, W1); }
    if (dxx < 0.0) { y = ((-0.0 - cx) / dxx) * dyy + cy; if (y >= -F && y <= H1 + F) t = float((h + w) * 2 - 1) - clamp(y, 0.0, H1); }
    if (dxx > 0.0) { y = ((W1 - cx) / dxx) * dyy + cy; if (y >= -F && y <= H1 + F) t = float(w) + clamp(y, 0.0, H1); }
    int P = uRaios;
    int i12 = int(floor(t));
    if (i12 >= P) i12 = 0;
    int i3 = i12 + 1 >= P ? 0 : i12 + 1;
    int i13 = min(int(floor(r)), uR - 1);
    int i14 = min(i13 + 1, uR - 1);
    vec4 o;
    if (zero) {
        o = ray(0, 0);
    } else {
        vec4 p6 = ray(i12, i13);
        vec4 p7 = ray(i3, i13);
        vec4 p8 = ray(i12, i14);
        vec4 p9 = ray(i3, i14);
        float d15 = (1.0 - t) + float(i12);
        float ft = t - float(i12);
        float d27 = r - float(i13);
        float d24 = (1.0 - r) + float(i13);
        o = d27 * (p9 * ft + p8 * d15) + d24 * (p7 * ft + p6 * d15);
    }
    if (uSeg == 2) { fragColor = trunc(clamp(o, 0.0, 255.0)); return; }
    if (uSeg == 1) o = segurar(o, uThr, uSharp);
    fragColor = finalPre(o + 0.5, uPreSaida);
}
