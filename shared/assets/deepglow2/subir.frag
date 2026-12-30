// A camada como o plugin a recebe: o buffer da cadeia (cor reta, 8 bits) recortado na caixa de trabalho (a camada
// mais as margens; fora do buffer, transparente) e multiplicado pelo alfa com truncamento, trunc(c·a·255)/255.
uniform ivec2 uBuffer;      // tamanho do buffer da cadeia
uniform ivec2 uOrigem;      // canto da caixa de trabalho no buffer, em linhas do AE (0 = topo)
uniform bool uDePe;         // o buffer da cadeia tem a linha 0 embaixo

void main() {
    ivec2 q = ivec2(gl_FragCoord.xy) + uOrigem;
    if (any(lessThan(q, ivec2(0))) || any(greaterThanEqual(q, uBuffer))) {
        fragColor = vec4(0.0, 0.0, 0.0, 1.0);
        return;
    }
    if (uDePe) q.y = uBuffer.y - 1 - q.y;
    vec4 c = texelFetch(uEntrada, q, 0);
    vec3 b = floor(min(c.rgb * c.a * 255.0, 255.0)) / 255.0;
    fragColor = vec4(meiaArredondada(b.r), meiaArredondada(b.g), meiaArredondada(b.b), 1.0);
}
