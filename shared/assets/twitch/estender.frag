// A linha estendida para a soma acumulada da caixa: j ↔ espelho(j − uNMax − 1) da linha de uEntrada.
uniform int uNMax;
uniform int uLargura;       // a largura da linha de verdade
void main() {
    ivec2 q = aqui();
    fragColor = texelFetch(uEntrada, ivec2(espelho(q.x - uNMax - 1, uLargura), q.y), 0);
}
