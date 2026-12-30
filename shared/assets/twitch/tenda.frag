// GlowFilter (o Blur do Twitch): tenda de raio fracionário r, separável. Horizontal (FUN_18001f4b0): índices
// espelhados, sai truncada; vertical (FUN_180020030): a borda do Twitch, sai arredondada. As somas são inteiras
// (os pixels já são bytes), como as do plugin:
//   saída = ((f − ½)·Σcaixa + (esq·f/2 + (dir·f/2 + Σtenda))) · norma,  n = ⌊r⌋, f = r − n.
uniform float uRaio;
uniform int uEixo;          // 0 = horizontal, 1 = vertical
uniform int uModo;          // a borda na vertical

ivec4 pega(ivec2 q, int k, int N) {
    int i = uEixo == 0 ? espelho(q.x + k, N) : idxBorda(q.y + k, N, uModo);
    ivec2 a = uEixo == 0 ? ivec2(i, q.y) : ivec2(q.x, i);
    return ivec4(texelFetch(uEntrada, a, 0));
}

void main() {
    ivec2 q = aqui();
    int N = uEixo == 0 ? uTamanho.x : uTamanho.y;
    int n = int(uRaio);
    float f = uRaio - float(n);
    float f2 = f * 0.5;
    float d39 = f - 0.5;
    float S = n + 1 > 1 ? float((n * (n + 1)) / 2) : 0.0;
    float norma = 1.0 / (S * 2.0 + float(n + 1) + float(n * 2 + 1) * d39 + f);
    ivec4 tri = ivec4(0);
    ivec4 caixa = ivec4(0);
    for (int k = -n; k <= n; k++) {
        ivec4 t = pega(q, k, N);
        tri += t * (n + 1 - abs(k));
        caixa += t;
    }
    vec4 L = vec4(pega(q, -n - 1, N));
    vec4 R = vec4(pega(q, n + 1, N));
    vec4 o = (d39 * vec4(caixa) + (L * f2 + (R * f2 + vec4(tri)))) * norma;
    if (uEixo == 1) o += 0.5;
    fragColor = trunc(o);
}
