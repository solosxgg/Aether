// 5: cada trecho em blocos de 8, cada bloco em ordem: (a chave, de que elemento ela veio). Empate fica na ordem da linha.
uniform highp usampler2D uElementos;
uniform highp usampler2D uTrechos;
out uvec4 fragColor;

const int BLOCO = 8;

void main() {
    ivec2 t = ivec2(gl_FragCoord.xy);
    uint meu = texelFetch(uElementos, t, 0).r;
    ivec2 f = ivec2(texelFetch(uTrechos, t, 0).rg);
    fragColor = uvec4(meu, uint(t.x), 0u, 0u);
    if (f.y <= f.x) return;
    int b0 = f.x + (t.x - f.x) / BLOCO * BLOCO, n = min(BLOCO, f.y + 1 - b0), r = t.x - b0;
    uint k[BLOCO];
    for (int j = 0; j < BLOCO; j++) k[j] = j < n ? texelFetch(uElementos, ivec2(b0 + j, t.y), 0).r : 0u;
    for (int j = 0; j < BLOCO; j++) {
        if (j >= n) break;
        int pos = 0;
        for (int l = 0; l < BLOCO; l++) if (l < n && (k[l] < k[j] || (k[l] == k[j] && l < j))) pos++;
        if (pos == r) { fragColor = uvec4(k[j], uint(b0 + j), 0u, 0u); return; }
    }
}
