// 6: junta de dois em dois os blocos de `uMetade` já em ordem (o lugar sai de uma busca binária). Estável.
uniform highp usampler2D uOrdem;
uniform highp usampler2D uTrechos;
uniform int uMetade;
out uvec4 fragColor;

void main() {
    ivec2 t = ivec2(gl_FragCoord.xy);
    uvec4 meu = texelFetch(uOrdem, t, 0);
    ivec2 f = ivec2(texelFetch(uTrechos, t, 0).rg);
    fragColor = meu;
    int n = f.y - f.x + 1;
    if (n <= uMetade) return;
    int i = t.x - f.x, b0 = i / (2 * uMetade) * (2 * uMetade), lb = min(n - b0 - uMetade, uMetade);
    if (lb <= 0) return;
    int A = f.x + b0, B = A + uMetade, k = i - b0;
    int lo = max(0, k - lb), hi = min(k, uMetade);
    for (int volta = 0; volta < 15 && lo < hi; volta++) {
        int mid = (lo + hi) / 2;
        if (texelFetch(uOrdem, ivec2(A + mid, t.y), 0).r <= texelFetch(uOrdem, ivec2(B + k - mid - 1, t.y), 0).r) lo = mid + 1;
        else hi = mid;
    }
    int a = lo, b = k - lo;
    if (a >= uMetade) fragColor = texelFetch(uOrdem, ivec2(B + b, t.y), 0);
    else {
        uvec4 da = texelFetch(uOrdem, ivec2(A + a, t.y), 0);
        if (b >= lb) fragColor = da;
        else {
            uvec4 db = texelFetch(uOrdem, ivec2(B + b, t.y), 0);
            fragColor = da.r <= db.r ? da : db;
        }
    }
}
