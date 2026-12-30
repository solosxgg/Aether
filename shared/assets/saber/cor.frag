#version 300 es
// Os quatro brilhos juntos, a distorcao e a cor (0x1db90 com brilho, 0x1e120 sem). Com BRILHOS definido para na soma dos
// brilhos, que a distorcao le deslocada.
precision highp float;
precision highp int;
uniform highp sampler2D uNucleo;   // g = a cobertura
uniform highp sampler2D uBrilho0;
uniform highp sampler2D uBrilho1;
uniform highp sampler2D uBrilho2;
uniform highp sampler2D uBrilho3;
uniform ivec4 uGrades;
uniform vec4 uGanhos;
uniform ivec4 uTrechos[4];         // onde cada brilho existe: x0, y0, x1, y1
uniform float uPreGama;
uniform float uLuminosidade;
uniform bool uComBrilho;
out vec4 saida;
//MASCARA
//SPLINE

float potencia(float b, float e) { return e == 1.0 ? b : pow(max(b, 0.0), e); }

// O brilho ja vem na altura do quadro (sobe.frag); na grade 1, no tamanho dele.
float brilhoEm(highp sampler2D t, int grade, ivec4 trecho, ivec2 p) {
    if (any(lessThan(p, trecho.xy)) || any(greaterThanEqual(p, trecho.zw))) return 0.0;
    if (grade == 1) return texelFetch(t, p, 0).r;
    vec4 w;
    int i = spline(p.x, grade, w);
    return dot(w, vec4(
        texelFetch(t, ivec2(i, p.y), 0).r, texelFetch(t, ivec2(i + 1, p.y), 0).r,
        texelFetch(t, ivec2(i + 2, p.y), 0).r, texelFetch(t, ivec2(i + 3, p.y), 0).r));
}
float curva(float t, float peso) {
    t = potencia(t, uPreGama);
    return ((((t * 0.48 + 0.186286) * t + 0.333714) * t + 0.000485714) - t) * peso + t;
}
// x = os tres primeiros brilhos em tela, y = o nucleo com o halo
vec2 brilhos(ivec2 p) {
    float cheio = texelFetch(uNucleo, p, 0).g;
    if (!uComBrilho) return vec2(0.0, cheio);
    float v = (brilhoEm(uBrilho0, uGrades.x, uTrechos[0], p) * uGanhos.x - 0.005) * 1.0050251;
    // abaixo de zero, com o Glow Pre-Gamma mexido, a conta do plugin da NaN, e ele fica com zero
    float b = v < 0.0 && uPreGama != 1.0 ? 0.0 : max(curva(v, 0.5) * uLuminosidade, 0.0);
    v = curva(brilhoEm(uBrilho1, uGrades.y, uTrechos[1], p) * uGanhos.y, 1.0) * uLuminosidade;
    b = b * max(1.0 - v, 0.0) + max(v, 0.0);
    v = curva(brilhoEm(uBrilho2, uGrades.z, uTrechos[2], p) * uGanhos.z, 1.0) * uLuminosidade;
    b = b * max(1.0 - v, 0.0) + max(v, 0.0);
    v = curva(brilhoEm(uBrilho3, uGrades.w, uTrechos[3], p) * uGanhos.w, 1.0) * uLuminosidade;
    return vec2(b, clamp(v, 0.0, 1.0) * (1.0 - cheio) + cheio);
}

#ifdef BRILHOS
void main() { saida = vec4(brilhos(ivec2(gl_FragCoord.xy)), 0.0, 0.0); }
#else
uniform highp sampler2D uRampa;    // 256 x (alfa, r, g, b)
uniform float uSaturacao;
uniform float uGama;
uniform int uComposicao;           // 1 Transparent, 2 Black, 3 Add
uniform bool uAlfaNoBrilho;
uniform bool uAlfaNoNucleo;
uniform bool uPorCima;             // a cobertura parada por cima do nucleo distorcido (Blend On Top)

#ifdef DISTORCIDO
uniform highp sampler2D uSomados;  // a saida de BRILHOS
uniform highp sampler2D uCampoDoBrilho;
uniform highp sampler2D uCampoDoNucleo;
uniform bool uTorceBrilho;
uniform bool uTorceNucleo;
uniform vec4 uTorcer[2];           // quanto; o passo do borrao em x e y; amostras
uniform bool uMultiplica;
vec2 doCampo(highp sampler2D c, vec2 p) {
    ivec2 t = textureSize(c, 0) - 1;
    vec2 b = floor(p);
    vec2 f = p - b;
    ivec2 i = ivec2(b + 0.5); // corta em direcao a zero, como o plugin: em -1 le os pontos 0 e 1
    vec4 a = texelFetch(c, clamp(i, ivec2(0), t), 0);
    vec4 d = texelFetch(c, clamp(i + ivec2(1, 0), ivec2(0), t), 0);
    vec4 e = texelFetch(c, clamp(i + ivec2(0, 1), ivec2(0), t), 0);
    vec4 g = texelFetch(c, clamp(i + 1, ivec2(0), t), 0);
    return mix(mix(a.xy + a.zw, d.xy + d.zw, f.x), mix(e.xy + e.zw, g.xy + g.zw, f.x), f.y);
}
vec2 amostra(vec2 p) {
    ivec2 t = textureSize(uSomados, 0) - 1;
    p = clamp(p, vec2(-2.0), vec2(t) + 2.0);
    vec2 b = floor(p);
    vec2 f = p - b;
    ivec2 i = ivec2(b + 0.5); // corta em direcao a zero, como o plugin: em -1 le os pontos 0 e 1
    return mix(
        mix(texelFetch(uSomados, clamp(i, ivec2(0), t), 0).xy, texelFetch(uSomados, clamp(i + ivec2(1, 0), ivec2(0), t), 0).xy, f.x),
        mix(texelFetch(uSomados, clamp(i + ivec2(0, 1), ivec2(0), t), 0).xy, texelFetch(uSomados, clamp(i + 1, ivec2(0), t), 0).xy, f.x),
        f.y);
}
vec2 torcer(highp sampler2D campo, vec4 m, bool multiplica, ivec2 p) {
    vec2 soma = vec2(0.0);
    int n = int(m.w);
    for (int k = 0; k < n; k++) {
        vec2 d = doCampo(campo, (float(k) * m.yz + vec2(p)) * 0.5);
        if (multiplica) {
            soma += max(1.0 - (0.5 - (d.y + d.x) * 0.25) * m.x * 0.01, 0.0) * min(texelFetch(uSomados, p, 0).xy, vec2(1.0));
        } else {
            soma += amostra(m.x * d + vec2(p));
        }
    }
    return soma / m.w;
}
#endif

vec4 daRampa(float v) {
    int i = v < 0.0 || v >= 255.0 ? 255 : int(v);
    float f = min(v - float(i), 1.0);
    vec4 o = max((1.0 - f) * texelFetch(uRampa, ivec2(i, 0), 0) + f * texelFetch(uRampa, ivec2(min(i + 1, 255), 0), 0), 0.0);
    if (uSaturacao != 1.0) o.yzw = max(uSaturacao * o.yzw + (o.z + o.y + o.w) * 0.33333334 * (1.0 - uSaturacao), 0.0);
    return vec4(potencia(o.y, uGama), potencia(o.z, uGama), potencia(o.w, uGama), o.x);
}
void main() {
    ivec2 g = ivec2(gl_FragCoord.xy);
    ivec2 p = ivec2(g.x - uOrigem.x, uOrigem.z > 0 ? uOrigem.z - 1 - (g.y - uOrigem.y) : g.y - uOrigem.y);
    float topo = 0.0;
#ifdef DISTORCIDO
    vec2 s = texelFetch(uSomados, p, 0).xy;
    if (uTorceBrilho) s.x = torcer(uCampoDoBrilho, uTorcer[0], uMultiplica, p).x;
    if (uTorceNucleo) {
        s.y = torcer(uCampoDoNucleo, uTorcer[1], false, p).y;
        if (uPorCima) topo = texelFetch(uNucleo, p, 0).g;
    }
#else
    vec2 s = brilhos(p);
#endif
    vec4 camada = texelFetch(uCamada, g, 0);
    float m = uAlfaNoBrilho || uAlfaNoNucleo ? mascara(p) : 1.0;
    if (uAlfaNoNucleo) {
        s.y *= m;
        topo *= m;
    }
    vec4 o;
    if (uComBrilho) {
        if (uAlfaNoBrilho) s.x *= m;
        float n = s.y * uLuminosidade;
        float t = topo * uLuminosidade;
        o = daRampa(((max(1.0 - n, 0.0) * s.x + n) * max(1.0 - t, 0.0) + t) * 256.0);
    } else {
        o = daRampa(uLuminosidade * s.y * 256.0);
        if (uComposicao == 1) o.rgb = vec3(1.0);
        if (uComposicao == 2) o.a = 1.0;
    }
    if (uComposicao == 3) {
        float a = (1.0 - camada.a) * o.a + camada.a;
        o = vec4(a != 0.0 ? (o.a * o.rgb + camada.a * camada.rgb) / a : vec3(0.0), a);
    }
    // o plugin trunca; a folga cobre a conta que cai em 254,9999 onde a dele deu 255
    saida = floor(min(o * 255.0, 255.0) + 0.002) / 255.0;
}
#endif
