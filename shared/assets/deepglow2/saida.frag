// A saída no buffer da cadeia (cor reta, 8 bits), em contas inteiras como o plugin e o AE fazem em 8 bpc:
//  - a luz desce do GL para 8 bits (arredondada) com alfa 255;
//  - Unmult: o maior canal vira o alfa e a cor é trunc(c·255/maior);
//  - o AE compõe a camada original por cima (transfer_rect) em Screen ou Add, com a opacidade ⌈SO·2,55⌉, tudo
//    pré-multiplicado com arredondamento; com SO 0 a camada nem entra.
// Fora da caixa de trabalho, o buffer fica como estava. Na vista Glow Input sai o pré-processo puro (alfa 255).
uniform highp sampler2D uOriginal;
uniform ivec2 uBuffer;
uniform ivec2 uOrigem;      // canto da caixa de trabalho no buffer, em linhas do AE (0 = topo)
uniform bool uDePe;
uniform bool uUnmult;
uniform int uOpacidade;     // 0–255
uniform int uMistura;       // 1 Screen, 2 Add
uniform int uVista;         // 1 Final Result, 2 Glow Input

/** floor(x/d + 0,5) para x ≥ 0 e d > 0, em inteiros. */
int arred(int x, int d) { return (2 * x + d) / (2 * d); }

void main() {
    ivec2 m = ivec2(gl_FragCoord.xy);
    vec4 o = texelFetch(uOriginal, m, 0);
    ivec2 ae = ivec2(m.x, uDePe ? uBuffer.y - 1 - m.y : m.y);
    ivec2 p = ae - uOrigem;
    if (any(lessThan(p, ivec2(0))) || any(greaterThanEqual(p, uTamanho))) {
        fragColor = o;
        return;
    }
    ivec3 c = ivec3(floor(clamp(texelFetch(uEntrada, p, 0).rgb, 0.0, 1.0) * 255.0 + 0.5));
    if (uVista == 2) {
        fragColor = vec4(vec3(c) / 255.0, 1.0);
        return;
    }
    int a = 255;
    if (uUnmult) {
        int mx = max(max(c.r, c.g), c.b);
        c = mx > 0 ? (c * 255) / mx : ivec3(0);
        a = mx;
    }
    if (uOpacidade > 0) {
        ivec4 s = ivec4(floor(o * 255.0 + 0.5));
        ivec3 pg = ivec3(arred(c.r * a, 255), arred(c.g * a, 255), arred(c.b * a, 255));
        ivec3 ps = ivec3(arred(s.r * s.a, 255), arred(s.g * s.a, 255), arred(s.b * s.a, 255));
        ivec3 cheio;
        if (uMistura == 1) {
            cheio = pg + ps - ivec3(arred(pg.r * ps.r, 255), arred(pg.g * ps.g, 255), arred(pg.b * ps.b, 255));
        } else {
            cheio = min(pg + ps, ivec3(255));
        }
        int aCheio = a + s.a - arred(a * s.a, 255);
        ivec3 cor = pg + ivec3(arred((cheio.r - pg.r) * uOpacidade, 255), arred((cheio.g - pg.g) * uOpacidade, 255),
                               arred((cheio.b - pg.b) * uOpacidade, 255));
        a = a + arred((aCheio - a) * uOpacidade, 255);
        c = a > 0 ? min(ivec3(arred(cor.r * 255, a), arred(cor.g * 255, a), arred(cor.b * 255, a)), ivec3(255)) : ivec3(0);
    }
    fragColor = vec4(vec3(c) / 255.0, float(a) / 255.0);
}
