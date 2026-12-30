// 4: p ← p(p(p(p))): o alcance dos ponteiros vezes 4; no fim, o começo e o fim do trecho de cada elemento.
uniform highp usampler2D uPonteiros;
out uvec4 fragColor;

void main() {
    ivec2 t = ivec2(gl_FragCoord.xy);
    uvec2 p = texelFetch(uPonteiros, t, 0).rg;
    for (int k = 0; k < 3; k++) {
        p = uvec2(texelFetch(uPonteiros, ivec2(int(p.x), t.y), 0).r, texelFetch(uPonteiros, ivec2(int(p.y), t.y), 0).g);
    }
    fragColor = uvec4(p, 0u, 0u);
}
