// A volta de um desfoque calculado numa grade menor para o tamanho do nível (filtro linear). O desfoque de um nível
// largo é liso: o valor exato do plugin, tirado a cada D pixels e interpolado, fica a menos de 1 nível de 255.
void main() {
    fragColor = gravar(texture(uEntrada, uvAqui()).rgb);
}
