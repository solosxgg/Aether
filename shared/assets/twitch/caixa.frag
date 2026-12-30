// A caixa do desfoque de direção ao longo das linhas, com raio fracionário L por canal e índices espelhados:
//   saída(i) = (buf[i+n+1]·f + buf[i−n−1]·f + Σ_{k=i−n}^{i+n} buf[k]) / (2L + 1),  n = ⌊L⌋, f = L − n.
// Com n pequeno a soma é direta; com n grande ela sai da soma acumulada (uPrefixo, ver varredura.frag), cujo erro
// de float32 some na divisão por 2L + 1.
uniform vec4 uL;            // o raio de cada canal
uniform int uNMax;          // ⌊maior L⌋ (o deslocamento da soma acumulada)
uniform bool uComPrefixo;
uniform highp sampler2D uPrefixo; // soma acumulada inclusiva da linha estendida: j ↔ espelho(j − uNMax − 1)

const int DIRETO = 48;

float canal(vec4 v, int c) { return c == 0 ? v.x : (c == 1 ? v.y : (c == 2 ? v.z : v.w)); }

void main() {
    ivec2 q = aqui();
    int N = uTamanho.x;
    vec4 o = vec4(0.0);
    for (int c = 0; c < 4; c++) {
        float L = canal(uL, c);
        int n = int(floor(L));
        float f = L - float(n);
        float s = 0.0;
        if (!uComPrefixo || n <= DIRETO) {
            for (int k = -n; k <= n; k++) s += canal(texelFetch(uEntrada, ivec2(espelho(q.x + k, N), q.y), 0), c);
        } else {
            float hi = canal(texelFetch(uPrefixo, ivec2(q.x + n + uNMax + 1, q.y), 0), c);
            float lo = canal(texelFetch(uPrefixo, ivec2(q.x - n + uNMax, q.y), 0), c);
            s = hi - lo;
        }
        float hi = canal(texelFetch(uEntrada, ivec2(espelho(q.x + n + 1, N), q.y), 0), c);
        float lo = canal(texelFetch(uEntrada, ivec2(espelho(q.x - n - 1, N), q.y), 0), c);
        float kk = 1.0 / (L * 2.0 + 1.0);
        float r = (hi * f + lo * f + s) * kk;
        if (c == 0) o.x = r; else if (c == 1) o.y = r; else if (c == 2) o.z = r; else o.w = r;
    }
    fragColor = o;
}
