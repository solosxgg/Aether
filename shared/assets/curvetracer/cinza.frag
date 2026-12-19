// O cinza do plugin, (R + G + B) / 3 em inteiros sobre os bytes (cor reta) da camada (o `FUN_180128a70`), 4 pixels por texel
// (a linha 0 do alvo = a linha de cima da camada). Volta para a CPU por glReadPixels.
uniform sampler2D uEntrada;
out vec4 fragColor;

float cinza(int x, int y) {
    if (x >= uTamanho.x) return 0.0;
    vec4 c = reta(texelFetch(uEntrada, doBuffer(ivec2(x, y)), 0));
    ivec3 b = ivec3(floor(clamp(c.rgb, 0.0, 1.0) * 255.0 + 0.5));
    return float((b.r + b.g + b.b) / 3) / 255.0;
}

void main() {
    ivec2 t = ivec2(gl_FragCoord.xy);
    int x = t.x * 4;
    fragColor = vec4(cinza(x, t.y), cinza(x + 1, t.y), cinza(x + 2, t.y), cinza(x + 3, t.y));
}
