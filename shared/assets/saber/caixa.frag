#version 300 es
// Uma passada de um lado do borrao de caixa de raio fracionario (0x27720), que perto da borda da regiao divide so pelo que cabe nela.
precision highp float;
precision highp int;
uniform highp sampler2D uDe;
uniform ivec2 uPasso;   // (1, 0) ou (0, 1)
uniform ivec2 uFaixa;   // de onde ate onde a regiao vai neste lado
uniform float uR;
uniform bool uVerde;    // le a cobertura (B) em vez do nucleo (A)
uniform bool uTrava;    // a segunda metade de cada passada trava em 1
out vec4 saida;
//MASCARA
void main() {
    ivec2 p = ivec2(gl_FragCoord.xy);
    int i = p.x * uPasso.x + p.y * uPasso.y;
    int n = int(ceil(uR + 0.5));
    float soma = 0.0;
    for (int k = -n; k <= n; k++) {
        int j = i + k;
        if (j < uFaixa.x || j >= uFaixa.y) continue;
        ivec2 q = p + k * uPasso;
        vec4 t = texelFetch(uDe, q, 0);
        float v = uVerde ? t.g : t.r;
#ifdef COM_MASCARA
        v *= mascara(q);
#endif
        soma += v * clamp(uR + 0.5 - abs(float(k)), 0.0, 1.0);
    }
    float x = float(i - uFaixa.x) + 0.5;
    soma /= min(x + uR, float(uFaixa.y - uFaixa.x)) - max(x - uR, 0.0);
    saida = vec4(uTrava ? min(soma, 1.0) : soma);
}
