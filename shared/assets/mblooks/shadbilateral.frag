// Shadows/Highlights (`shad`, vídeo), 3º passe — `FilmKernel_SHBilateral` (`tools/looks/dxil/236`) em meia resolução,
// no canto de cima (x < W/2, y < H/2, inteiros): o centro c0 = O(2x, 2y) e as 11 × 11 amostras O(2(x + i), 2(y + j)),
// i, j em −5..5, presas na borda, lidas no texel (filtro ponto: o AE lê o centro do texel; o DXIL leria o canto), com
// peso g[j]·1,9947114·g[i]·exp2(−18,033688·|Δrgb|²) — g = a gaussiana de 11 do kernel — e o centro somado mais uma vez
// com peso 1. Fora do canto fica o que o buffer já tinha: as bordas (`uBordas`), como no AE (a imagem ímpar lê a
// coluna/linha seguinte ao canto no passe final).
uniform highp sampler2D uBordas;
out vec4 fragColor;

const float G[11] = float[11](0.20961139, 0.36787945, 0.56978285, 0.7788008, 0.9394131, 1.0,
                              0.9394131, 0.7788008, 0.56978285, 0.36787945, 0.20961139);

void main() {
    ivec2 p = pxAe();
    ivec2 canto = uTamanho / 2;
    if (p.x >= canto.x || p.y >= canto.y) {
        fragColor = texelFetch(uBordas, pxMemoria(), 0);
        return;
    }
    ivec2 fim = uTamanho - 1;
    vec3 c0 = lerAe(uEntrada, min(p * 2, fim)).rgb;
    vec3 soma = c0;
    float peso = 1.0;
    for (int j = -5; j <= 5; j++) {
        float gj = G[j + 5] * 1.9947114;
        for (int i = -5; i <= 5; i++) {
            vec3 s = lerAe(uEntrada, clamp((p + ivec2(i, j)) * 2, ivec2(0), fim)).rgb;
            vec3 d = s - c0;
            vec3 q = d * d;
            float w = (gj * G[i + 5]) * exp2(((q.r + q.g) + q.b) * -18.033688);
            soma += s * w;
            peso += w;
        }
    }
    fragColor = vec4(meia(soma * (1.0 / peso)), 1.0);
}
