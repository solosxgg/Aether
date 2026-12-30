// O alfa da camada (e o do texto, com o Use Text Alpha) no pixel p do quadro, linha 0 em cima.
uniform highp sampler2D uCamada;
uniform highp sampler2D uTexto;
uniform bool uTemTexto;
uniform bool uInverter;
uniform ivec3 uOrigem;  // x e linha do canto do quadro no buffer; altura do quadro quando a camada esta de pe, senao 0
ivec2 noBuffer(ivec2 p) { return ivec2(uOrigem.x + p.x, uOrigem.y + (uOrigem.z > 0 ? uOrigem.z - 1 - p.y : p.y)); }
float mascara(ivec2 p) {
    float v = texelFetch(uCamada, noBuffer(p), 0).a;
    if (uTemTexto) v *= texelFetch(uTexto, p, 0).a;
    return uInverter ? 1.0 - v : v;
}
