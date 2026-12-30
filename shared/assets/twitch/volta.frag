// DirectionBlurFilter, passo 2 (FUN_18001dd00 / FUN_18001eea0): de volta da imagem girada (W'×H') para a camada.
// Sem RGB split: a amostra mascarada, sem +0,5. Com split: cada canal do seu giro, os alfas somados ÷ 3, o Blur
// Holdout (uSeg), +0,5. Fim: o dos filtros pré-multiplicados.
uniform highp sampler2D uParte1;  // (a do verde, a do azul) da imagem girada
uniform ivec2 uGirada;            // W', H'
uniform int uModo;
uniform bool uRgb;
uniform vec2 uVoltaR;             // (cos, sen) = (p188, p190) do giro do canal
uniform vec2 uVoltaG;
uniform vec2 uVoltaB;
uniform bool uPreSaida;
uniform int uSeg;
uniform float uThr;
uniform float uSharp;

void coordenada(vec2 cs, float u, float v, out float x, out float y, out bool ox, out bool oy) {
    x = (-0.0 - cs.x) * u + cs.y * v + float(uGirada.x - 1) * 0.5;
    y = (-0.0 - cs.y) * u + (-0.0 - cs.x) * v + float(uGirada.y - 1) * 0.5;
    x = borda(x, float(uGirada.x), uModo, ox);
    y = borda(y, float(uGirada.y), uModo, oy);
}

void main() {
    ivec2 q = aqui();
    float u = (float(q.x) - float(uTamanho.x - 1) * 0.5) + 0.0;
    float v = 0.0 + (float(q.y) - float(uTamanho.y - 1) * 0.5);
    float xr; float yr; bool oxr; bool oyr;
    coordenada(uVoltaR, u, v, xr, yr, oxr, oyr);
    if (!uRgb) {
        bool ok = oxr && oyr;
        vec4 o = ok ? bilinear(uEntrada, uGirada, xr, yr) : vec4(0.0);
        fragColor = finalPre(o, uPreSaida);
        return;
    }
    float xg; float yg; bool oxg; bool oyg;
    float xb; float yb; bool oxb; bool oyb;
    coordenada(uVoltaG, u, v, xg, yg, oxg, oyg);
    coordenada(uVoltaB, u, v, xb, yb, oxb, oyb);
    bool okr = oxr && oyr && oyg;   // assim no plugin
    bool okg = oxg;
    bool okb = oxb && oyb;
    float a = 0.0; float R = 0.0; float G = 0.0; float B = 0.0;
    if (okr) { vec4 br = bilinear(uEntrada, uGirada, xr, yr); a = br.x; R = br.y; }
    if (okg) { G = bilinear(uEntrada, uGirada, xg, yg).z; a = a + bilinear(uParte1, uGirada, xg, yg).x; }
    if (okb) { B = bilinear(uEntrada, uGirada, xb, yb).w; a = a + bilinear(uParte1, uGirada, xb, yb).y; }
    a = a * 0.3333333333333333;
    vec4 p = vec4(a, R, G, B);
    if (uSeg == 2) { fragColor = trunc(clamp(p, 0.0, 255.0)); return; }
    if (uSeg == 1) p = segurar(p, uThr, uSharp);
    fragColor = finalPre(p + 0.5, uPreSaida);
}
