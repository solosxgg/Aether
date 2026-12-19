// 5/5 — no buffer da cadeia: o "fancy upsampling" h2v2 do croma (jdsample.c, bordas repetidas em ⌈W/2⌉ × ⌈h/2⌉),
// YCbCr -> RGB (jdcolor.c), o Res Factor de volta (vizinho mais próximo), e a cor do plugin: o byte v volta como
// v/256 (12 bits, 1,0 = 4096), sat_scale e SCALE_LIGHTS_OFFSET_DARKS em float, o AE arredonda para 8 bits.
// A cor é a RETA; o alfa passa intacto (conferido no AE). Fora do retângulo da camada, a entrada passa intocada.
out vec4 fragColor;

uniform highp usampler2D uY;
uniform highp usampler2D uC;
uniform float uSat;
uniform float uLuzes;          // sinal(Scale Lights) · max(0, |Scale Lights| − Offset Darks)
uniform float uEscuros;        // Offset Darks

ivec2 croma(int x, int y) { return ivec2(texelFetch(uC, ivec2(x, y), 0).xy); }

void main() {
    ivec2 m = ivec2(gl_FragCoord.xy);
    ivec2 q = m - uOrigem;
    vec4 fonte = texelFetch(uEntrada, m, 0);
    if (any(lessThan(q, ivec2(0))) || any(greaterThanEqual(q, uTamanho))) {
        fragColor = fonte;
        return;
    }
    int y = uDePe ? uTamanho.y - 1 - q.y : q.y;
    int xr = q.x / uPasso.x;
    int yr = y / uPasso.y;
    int b = faixaDaLinhaReduzida(yr);
    int yl = yr - uFaixaY0[b];
    int t = uFaixaT[b];
    int Y = int(texelFetch(uY, ivec2(xr, t + yl), 0).x);
    // fancy upsampling: a linha mais perto × 3 + a vizinha (acima nas pares, abaixo nas ímpares); depois as colunas
    int dh = (uFaixaH[b] + 1) / 2;
    int dw = (uReduzida.x + 1) / 2;
    int tc = t / 2;
    int r = yl >> 1;
    int rv = clamp((yl & 1) == 1 ? r + 1 : r - 1, 0, dh - 1);
    int c = xr >> 1;
    int cv = clamp((xr & 1) == 1 ? c + 1 : c - 1, 0, dw - 1);
    ivec2 este = 3 * croma(c, tc + r) + croma(c, tc + rv);
    ivec2 vizinha = 3 * croma(cv, tc + r) + croma(cv, tc + rv);
    ivec2 cc = (xr & 1) == 0 ? (3 * este + vizinha + 8) >> 4 : (3 * este + vizinha + 7) >> 4;
    int cb = cc.x - 128;
    int cr = cc.y - 128;
    ivec3 rgb = clamp(ivec3(
        Y + ((91881 * cr + 32768) >> 16),
        Y + ((-22554 * cb + 32768 - 46802 * cr) >> 16),
        Y + ((116130 * cb + 32768) >> 16)), 0, 255);
    vec3 cor = vec3(rgb) / 256.0;
    float mono = (0.1875 * cor.b + 0.5 * cor.g) + 0.3125 * cor.r;
    cor = uSat * cor + (1.0 - uSat) * mono;
    cor = cor * uLuzes + uEscuros;
    fragColor = vec4(floor(clamp(cor, 0.0, 1.0) * 255.0 + 0.5) / 255.0, fonte.a);
}
