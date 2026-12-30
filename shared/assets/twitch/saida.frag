// A saída no buffer da cadeia (cor reta, 8 bits): o ARGB do Twitch na caixa da camada; fora dela, o buffer como
// estava. uLimpar: "Show Twitch Only" num quadro sem tranco (transparente).
uniform highp sampler2D uOriginal;
uniform ivec2 uBuffer;
uniform ivec2 uOrigem;
uniform bool uDePe;
uniform bool uLimpar;

void main() {
    ivec2 m = aqui();
    vec4 o = texelFetch(uOriginal, m, 0);
    ivec2 ae = ivec2(m.x, uDePe ? uBuffer.y - 1 - m.y : m.y);
    ivec2 p = ae - uOrigem;
    if (any(lessThan(p, ivec2(0))) || any(greaterThanEqual(p, uTamanho))) {
        fragColor = o;
        return;
    }
    if (uLimpar) { fragColor = vec4(0.0); return; }
    vec4 c = texelFetch(uEntrada, p, 0);
    fragColor = vec4(c.yzw, c.x) / 255.0;
}
