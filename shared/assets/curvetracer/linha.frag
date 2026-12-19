// O fragment das faixas do plugin: a cor do vértice, sem mais nada.
in vec4 vCor;
out vec4 fragColor;

void main() {
    fragColor = vCor.xyzw;
}
