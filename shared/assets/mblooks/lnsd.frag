// Lens Distortion (`lnsd`, linear) — `FilmKernel_LensDistortPos` / `FilmKernel_LensDistortNeg` (`tools/looks/dxil/233`
// e `234`): a distorção radial inversa a partir do centro, com a textura em filtro LINEAR e borda presa. O host
// (`0x18044ac20`) é o ContasDoLooks.lensDistortion; o kernel usa o índice do pixel SEM +0,5 e o alfa do próprio pixel.
uniform float uK;
uniform vec2 uCentro;
uniform vec2 uS;        // (sx, sy): 1 / meia diagonal (× aspecto do pixel no x)
uniform vec2 uInvS;     // (1/sx, 1/sy), em float
uniform float uEscala;
uniform float uFlatten;
uniform float uInv;     // 1 / (1 − Flatten)
uniform bool uNeg;      // Neg: fator = r2·k + (1 − k)
out vec4 fragColor;

void main() {
    vec2 p = vec2(pxAe());
    vec4 px = texelFetch(uEntrada, pxMemoria(), 0);
    vec2 d = uS * (p - uCentro);
    float r2 = d.x * d.x + d.y * d.y;
    if (uFlatten > 0.0) {
        float t = max(sqrt(r2) - uFlatten, 0.0) * uInv;
        r2 = t * t;
    }
    float fator = r2 * uK + (uNeg ? 1.0 - uK : 1.0);
    // a ordem do kernel OpenCL que o AE roda (medida na rodada `lnsd`, 08/11/2026): o compilador junta as constantes
    // (1/s)·escala antes e multiplica por (d·fator); a amostra na posição em pixels, sem a ida e volta do /tamanho
    // (com elas, 1,6× e 1,3× mais valores a 1 nível)
    vec2 pos = (0.5 + uCentro) + (uInvS * uEscala) * (d * fator);
    vec4 v = bilinear(uEntrada, pos);
    fragColor = vec4(meia(v.rgb), px.a);
}
