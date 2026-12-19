// O vértice das faixas do plugin: a posição já em −1…1 (y = −1 na linha de cima da camada) e a cor puxada para a da
// imagem pelo Source Color Mix (o `TextureCrossFade`, lendo a camada com filtro linear e borda presa, como lá).
layout(location = 0) in vec2 aPosicao;
layout(location = 1) in vec4 aCor;
layout(location = 2) in float aMistura;
uniform sampler2D uEntrada;
uniform vec2 uBuffer;
out vec4 vCor;

void main() {
    gl_Position = vec4(aPosicao, 0.0, 1.0);
    vCor = aCor;
    if (aMistura != 0.0) {
        vec2 p = (aPosicao + vec2(1.0)) * 0.5 * vec2(uTamanho);
        p = clamp(p, vec2(0.5), vec2(uTamanho) - vec2(0.5));
        float y = uDePe ? float(uOrigem.y + uTamanho.y) - p.y : float(uOrigem.y) + p.y;
        vec4 fonte = reta(texture(uEntrada, vec2(float(uOrigem.x) + p.x, y) / uBuffer));
        vCor.xyz += (fonte.rgb - vCor.xyz) * aMistura;
    }
}
