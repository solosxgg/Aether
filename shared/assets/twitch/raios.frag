// CrashZoom, passo 1 (FUN_18001c7c0): as amostras de cada raio, do centro (uCentro) até o pixel da borda, uma por
// unidade de comprimento; com Border 4 o que cai fora da camada vale 0. A coluna R fica 0.
uniform ivec2 uFonte;
uniform vec2 uCentro;
uniform int uModo;

void main() {
    int p; int j;
    raioDoTex(aqui(), p, j);
    if (p >= uRaios || j >= uR) { fragColor = vec4(0.0); return; }
    vec2 pt = pontaDoRaio(p, uFonte.x, uFonte.y);
    float dx = pt.x - uCentro.x;
    float dy = pt.y - uCentro.y;
    float ln = sqrt(dy * dy + dx * dx);
    float inv = ln > 0.0 ? 1.0 / ln : 0.0;
    float k = float(j);
    float yy = (k * dy) * inv + uCentro.y;
    float xx = (k * dx) * inv + uCentro.x;
    bool oy; bool ox;
    yy = borda(yy, float(uFonte.y), uModo, oy);
    xx = borda(xx, float(uFonte.x), uModo, ox);
    if (uModo == 4 && !(ox && oy)) { fragColor = vec4(0.0); return; }
    fragColor = bilinear(uEntrada, uFonte, xx, yy);
}
