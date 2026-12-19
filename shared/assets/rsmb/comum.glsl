// RSMB (ReelSmart Motion Blur, RE:Vision): o que todos os passes de render/PasseDoRsmb usam.
// Montagem (o Kotlin põe antes): "#version 310 es" e os #define do passe; este arquivo vem logo depois.
//
// Coordenadas de ÍNDICE (o centro do pixel i é i), como os kernels OpenCL do plugin lidos no .aex
// (tools/rsmb/decifrar_cl.py): read_imagef com amostra linear e CLAMP_TO_EDGE em (i + 0,5) é o bilinear abaixo,
// em float32 exato. O After Effects roda o caminho de CPU do plugin, que não arredonda os pesos como uma textura.
precision highp float;
precision highp int;
precision highp sampler2D;

uniform ivec2 uTam;     // o tamanho do nível em que este passe escreve (as imagens podem ser maiores)

vec4 ler(sampler2D t, ivec2 p, ivec2 tam) {
    return texelFetch(t, clamp(p, ivec2(0), tam - 1), 0);
}

vec4 bilinear(sampler2D t, vec2 p, ivec2 tam) {
    p = clamp(p, vec2(0.0), vec2(tam - 1));
    vec2 f = floor(p);
    ivec2 i0 = ivec2(f);
    ivec2 i1 = min(i0 + 1, tam - 1);
    vec2 a = p - f;
    vec4 v00 = texelFetch(t, i0, 0);
    vec4 v10 = texelFetch(t, ivec2(i1.x, i0.y), 0);
    vec4 v01 = texelFetch(t, ivec2(i0.x, i1.y), 0);
    vec4 v11 = texelFetch(t, i1, 0);
    vec4 cima = v00 + a.x * (v10 - v00);
    vec4 baixo = v01 + a.x * (v11 - v01);
    return cima + a.y * (baixo - cima);
}

// O ImageMatchBlock do block match: o SSD 3x3 entre o bloco de I1 em p e o de I0 em p - v (bilinear); o primeiro termo
// entra duas vezes, como no plugin. Falso quando o bloco deslocado cai fora (não casa). Em comum: casar.comp (o SSD do
// próprio vetor, em paralelo) e blockmatch.comp (o do vizinho já decidido) fazem a MESMA conta.
bool casar(sampler2D i1, sampler2D i0, ivec2 p, vec2 v, out float soma) {
    vec2 q = vec2(p) - v;
    soma = 0.0;
    if (q.x > float(uTam.x - 2) || q.y > float(uTam.y - 2) || q.x < 1.0 || q.y < 1.0) return false;
    int k = 0;
    for (int oy = -1; oy <= 1; oy++) {
        for (int ox = -1; ox <= 1; ox++) {
            float s = ler(i1, p + ivec2(ox, oy), uTam).r;
            float d = bilinear(i0, q + vec2(float(ox), float(oy)), uTam).r - s;
            soma += d * d;
            if (k == 0) soma += d * d;
            k++;
        }
    }
    return true;
}

// O gradiente do OCLImageCalcGrad: a média das diferenças de cada lado que existe.
vec2 gradienteDe(sampler2D img, ivec2 p, ivec2 tam) {
    float c = texelFetch(img, p, 0).r;
    vec2 g = vec2(0.0);
    vec2 n = vec2(0.0);
    if (p.x > 0) { g.x += c - texelFetch(img, p - ivec2(1, 0), 0).r; n.x += 1.0; }
    if (p.y > 0) { g.y += c - texelFetch(img, p - ivec2(0, 1), 0).r; n.y += 1.0; }
    if (p.x + 1 < tam.x) { g.x += texelFetch(img, p + ivec2(1, 0), 0).r - c; n.x += 1.0; }
    if (p.y + 1 < tam.y) { g.y += texelFetch(img, p + ivec2(0, 1), 0).r - c; n.y += 1.0; }
    return g / n;
}
