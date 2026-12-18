// Shadows/Highlights (`shad`, vídeo), 2º passe — `FilmKernel_SHBlur` (`tools/looks/dxil/237`): o 3×3 das bordas do
// `shadbordas.frag`, preso na borda; centro 0,341344, lados 0,141897, cantos 0,022768, somados na ordem do kernel.
out vec4 fragColor;

void main() {
    ivec2 p = pxAe();
    ivec2 fim = uTamanho - 1;
    int xm = max(p.x - 1, 0), xp = min(p.x + 1, fim.x);
    int ym = max(p.y - 1, 0), yp = min(p.y + 1, fim.y);
    float ce = lerAe(uEntrada, ivec2(xm, ym)).r, cc = lerAe(uEntrada, ivec2(p.x, ym)).r, cd = lerAe(uEntrada, ivec2(xp, ym)).r;
    float me = lerAe(uEntrada, ivec2(xm, p.y)).r, mc = lerAe(uEntrada, p).r, md = lerAe(uEntrada, ivec2(xp, p.y)).r;
    float be = lerAe(uEntrada, ivec2(xm, yp)).r, bc = lerAe(uEntrada, ivec2(p.x, yp)).r, bd = lerAe(uEntrada, ivec2(xp, yp)).r;
    float lados = (((me + cc) + md) + bc) * 0.141897;
    float cantos = (((cd + ce) + be) + bd) * 0.022768;
    float b = (lados + mc * 0.341344) + cantos;
    fragColor = vec4(meia(vec3(b)), meia(b));
}
