// A camada como o plugin a recebe: o buffer da cadeia (cor reta, 8 bits) recortado na caixa da camada, em ARGB de
// 0 a 255 (x = A). Fora do buffer, transparente.
uniform ivec2 uBuffer;      // tamanho do buffer da cadeia
uniform ivec2 uOrigem;      // canto da camada no buffer, em linhas do AE (0 = topo)
uniform bool uDePe;         // o buffer da cadeia tem a linha 0 embaixo

void main() {
    ivec2 q = aqui() + uOrigem;
    if (any(lessThan(q, ivec2(0))) || any(greaterThanEqual(q, uBuffer))) {
        fragColor = vec4(0.0);
        return;
    }
    if (uDePe) q.y = uBuffer.y - 1 - q.y;
    vec4 c = floor(texelFetch(uEntrada, q, 0) * 255.0 + 0.5);
    fragColor = vec4(c.a, c.rgb);
}
