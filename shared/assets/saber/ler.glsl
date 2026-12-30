// A imagem entra uma coluna a direita, e as linhas e colunas das pontas ficam em zero (0x1d1a0).
float ler(ivec2 p) {
    ivec2 t = textureSize(uDe, 0);
    if (uDoQuadro) {
        if (p.x < 1 || p.y < 1 || p.x > t.x - 2 || p.y > t.y - 2) return 0.0;
        return texelFetch(uDe, p - ivec2(1, 0), 0).r;
    }
    if (p.x < 0 || p.y < 0 || p.x >= t.x || p.y >= t.y) return 0.0;
    return texelFetch(uDe, p, 0).r;
}
