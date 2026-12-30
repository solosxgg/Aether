// ============================================================================================================
//  Twitch (Video Copilot, twitch.aex) — o que todos os passes dividem (vem logo depois do `#version`).
//  Tradução de tools/twitch/modelo/pixel.py, o modelo conferido bit a bit contra o render do plugin (110/110).
//
//  Os alvos internos são RGBA32F com os pixels do plugin em ARGB de 0 a 255 (x = A, y = R, z = G, w = B), lidos com
//  texelFetch: o filtro é sempre o do plugin (bilinear, caixa, tenda), nunca o da GPU. A linha 0 é o TOPO da camada;
//  só o `subir` e a `saida` falam com o buffer da cadeia.
// ============================================================================================================
#ifdef GL_ES
precision highp float;
precision highp int;
#endif

uniform highp sampler2D uEntrada;
uniform ivec2 uTamanho;     // o alvo deste passe
out vec4 fragColor;

const float EPS = 1e-5;

ivec2 aqui() { return ivec2(gl_FragCoord.xy); }

/** fmod do C (resto com o sinal do dividendo). */
float fmodC(float a, float n) { return a - n * trunc(a / n); }

/** FUN_180007000: a coordenada ajustada pela borda (1 prende, 2 espelha, 3 ladrilha; 4 não mexe). */
float borda(float v, float n, int modo, out bool dentro) {
    dentro = v >= 0.0 && v < n;
    if (dentro) return v;
    if (modo == 1) return v >= 0.0 ? n - 1.0 : 0.0;
    if (modo == 2) {
        if (v >= 0.0) {
            float r = fmodC(v, n);
            int q = int(trunc(v / n)) & 1;
            if (q == 1) { r = n - r; if (r == n) r -= 1e-4; }
            return r;
        }
        float r = fmodC(v, n);
        int q = abs(int(trunc(v / n))) & 1;
        r = q == 0 ? -0.0 - r : r + n;
        if (r == n) r -= 1e-4;
        return r;
    }
    if (modo == 3) {
        if (v >= 0.0) return fmodC(v, n);
        float r = fmodC(v, n) + n;
        if (r == n) r -= 1e-4;
        return r;
    }
    return v;
}

/** FUN_18001c310: bilinear do plugin (4 canais, mesma ordem de somas). x, y já dentro da imagem. */
vec4 bilinear(highp sampler2D t, ivec2 tam, float x, float y) {
    int ix = int(trunc(x));
    int iy = int(trunc(y));
    float fx = x - float(ix);
    float fy = y - float(iy);
    float d3 = (1.0 - fx) * (1.0 - fy);
    float d9 = (1.0 - fy) * fx;
    float d12 = fy * fx;
    float d10 = (1.0 - fx) * fy;
    int jx = ix != tam.x - 1 ? ix + 1 : ix;
    int jy = iy != tam.y - 1 ? iy + 1 : iy;
    vec4 o = texelFetch(t, ivec2(ix, iy), 0) * d3;
    o = texelFetch(t, ivec2(jx, iy), 0) * d9 + o;
    o = texelFetch(t, ivec2(jx, jy), 0) * d12 + o;
    o = texelFetch(t, ivec2(ix, jy), 0) * d10 + o;
    return o;
}

/** O espelho com inteiros (divisão truncada), como o plugin indexa as caixas. */
int espelho(int k, int n) {
    int q = k / n; // truncada no GLSL também
    int r = k - q * n;
    if (k < 0) {
        int rn = (abs(q) & 1) == 0 ? -r : r + n;
        return rn == n ? rn - 1 : rn;
    }
    if (k >= n) return (abs(q) & 1) == 1 ? n - r - 1 : r;
    return k;
}

/** FUN_180006f20: a borda com inteiros (1 prende, 2 espelha, 3 ladrilha). */
int idxBorda(int k, int n, int modo) {
    if (k >= 0 && k < n) return k;
    if (modo == 1) return k >= n ? n - 1 : 0;
    if (modo == 2) return espelho(k, n);
    if (modo == 3) {
        int q = k / n;
        if (k >= n) return k - q * n;
        int ob = k - (q - 1) * n;
        return ob == n ? ob - 1 : ob;
    }
    return k;
}

/** FUN_1800147c0 (Blur Holdout): atenua o que vai para o desfoque. p = ARGB. */
vec4 segurar(vec4 p, float thr, float sharp) {
    float lum = ((p.w + p.z) + p.y) * 0.3333333333333333 * p.x * 0.00392156862745098 * 0.00392156862745098;
    if (lum < thr && lum >= 0.0) {
        float k = thr <= 0.0 ? 0.0 : pow(lum / thr, sharp);
        return p * k;
    }
    return p;
}

/** O fim dos filtros pré-multiplicados: prende, alfa ≥ maior cor, despré-multiplica (ou não) e trunca. */
vec4 finalPre(vec4 o, bool preSaida) {
    vec4 c = clamp(o, 0.0, 255.0);
    float m = c.w < c.z ? c.z : c.w;
    float mx = c.y <= m ? m : c.y;
    float a = c.x < mx ? (mx < 255.0 ? mx : 255.0) : c.x;
    vec3 rgb = c.yzw;
    if (!preSaida && a > 0.0) rgb *= 255.0 / a;
    return trunc(vec4(a, rgb));
}
