// 7: cada pixel da camada recebe o pixel que caiu no lugar dele (a cor e o alfa juntos); fora da camada, a entrada.
uniform highp usampler2D uOrdem;
uniform highp usampler2D uTrechos;
uniform bool uAoContrario;     // do maior para o menor na direção em que a grade anda
uniform float uMistura;        // Mix With Source
uniform bool uOpaco;           // Opacity All Opaque
out vec4 fragColor;

void main() {
    ivec2 m = ivec2(gl_FragCoord.xy);
    ivec2 q = m - uOrigem;
    if (any(lessThan(q, ivec2(0))) || any(greaterThanEqual(q, uTamanho))) { fragColor = texelFetch(uEntrada, m, 0); return; }
    if (uDePe) q.y = uTamanho.y - 1 - q.y;
    vec4 s = camada(q), o = s;
    ivec2 t = elementoDe(q);
    if (t.x >= 0) {
        ivec2 f = ivec2(texelFetch(uTrechos, t, 0).rg);
        if (f.y > f.x) {
            int de = int(texelFetch(uOrdem, ivec2(uAoContrario ? f.x + f.y - t.x : t.x, t.y), 0).g);
            ivec2 p;
            int linha;
            bool ultimo;
            if (de != t.x && elemento(ivec2(de, t.y), p, linha, ultimo)) o = camada(p);
        }
    }
    if (uMistura > 0.0) {
        if (uNormal) {
            vec4 c = mix(vec4(o.rgb * o.a, o.a), vec4(s.rgb * s.a, s.a), uMistura);
            o = c.a > 0.0 ? vec4(c.rgb / c.a, c.a) : vec4(0.0);
        } else o = mix(o, s, uMistura);
    }
    if (uOpaco) o.a = 1.0;
    fragColor = floor(clamp(o, 0.0, 1.0) * 255.0 + 0.5) / 255.0;
}
