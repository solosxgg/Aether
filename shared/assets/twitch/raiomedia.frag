// CrashZoom, passo 3: a média de cada raio entre j·mín e j·máx + 1 (a escala do quadro e a do anterior), com as
// pontas fracionárias, a partir da soma acumulada exclusiva S (uSoma inclusiva: S[j] = I[j − 1]; S[R] = V[0], assim
// no plugin). Sai truncado e com a volta do byte, como no plugin.
uniform highp sampler2D uSoma;
uniform float uMin;         // p78
uniform float uMax;         // p80

vec4 V(int p, int j) { return j >= uR ? vec4(0.0) : texelFetch(uEntrada, texDoRaio(p, j), 0); }
vec4 S(int p, int j) {
    if (j == 0) return vec4(0.0);
    if (j >= uR) return j == uR ? V(p, 0) : vec4(0.0);
    return texelFetch(uSoma, texDoRaio(p, j - 1), 0);
}

void main() {
    int p; int j;
    raioDoTex(aqui(), p, j);
    if (p >= uRaios || j >= uR) { fragColor = vec4(0.0); return; }
    float a = float(j) * uMin;
    float b = float(j) * uMax + 1.0;
    int ia = int(floor(a));
    int ib = int(floor(b));
    float f30 = b - float(ib);
    float f42 = float(ia) - a;
    float k41 = 1.0 / (b - a);
    vec4 o = (V(p, ia) * f42 + (V(p, ib) * f30 + (S(p, ib) - S(p, ia)))) * k41;
    // O plugin guarda num byte: fora de 0–255 dá a volta (a última amostra, que lê a coluna R, sai lixo assim mesmo).
    fragColor = vec4(ivec4(trunc(o)) & ivec4(255));
}
