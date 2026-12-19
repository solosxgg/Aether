// O passe final do plugin (halo + composição), copiado do CurveTracer.aex. As mudanças são só as do GLSL ES (literais
// em float, as divisões por int convertidas) e a leitura: o alvo das linhas e a camada por texelFetch no mesmo pixel
// que o filtro linear do plugin lia (centros exatos, borda presa). As texturas do plugin são ARGB (x = alfa): a camada
// do app chega RGBA pré-multiplicada, volta à cor reta (`reta`, como o AE entrega) e vira (a, r, g, b) aqui; a saída do plugin é ARGB com a cor reta, e volta
// pré-multiplicada para a cadeia.
uniform sampler2D MyTexture;
uniform sampler2D uEntrada;
uniform float width;
uniform float OverallBloom;
uniform float LightingBloom;
uniform float BloomKernelSize;
uniform vec3 LightingColor;
uniform float height;
uniform float showOrig;
out vec4 fragColor;

// A textura das linhas do plugin não tem GL_TEXTURE_WRAP: fica no GL_REPEAT de fábrica, e o halo perto da borda lê
// o outro lado da camada (medido 11/12 nos casos `halo` e `tudo` de tools/curvetracer/benchmark). A volta é feita à
// mão porque o `%` do GLSL com número negativo não é definido (o kernel vai no máximo Halo Size px além da borda).
vec4 tracos(ivec2 p) {
    ivec2 q = p + uTamanho * ivec2(lessThan(p, ivec2(0))) - uTamanho * ivec2(greaterThanEqual(p, uTamanho));
    return texelFetch(MyTexture, clamp(q, ivec2(0), uTamanho - 1), 0);
}

void main() {
    ivec2 frag = ivec2(gl_FragCoord.xy);
    ivec2 local = daCamada(frag);
    if (local.x < 0 || local.y < 0 || local.x >= uTamanho.x || local.y >= uTamanho.y) {
        fragColor = texelFetch(uEntrada, frag, 0);
        return;
    }
    vec4 outColor = tracos(local);
    float coun = 0.0;
    vec4 Acc = vec4(0.0);
    int Tx = int(BloomKernelSize * float(width) / float(width));
    int Ty = int(BloomKernelSize);
    if (OverallBloom > 0.01) {
        vec3 MaxValue = vec3(0.0);
        float MaxValueC = 0.000001;
        for (int y = -Ty; y < Ty + 1; y++)
            for (int x = -Tx; x < Tx + 1; x++) {
                vec4 Col = tracos(local + ivec2(x, y));
                if (length(Col.xyz) > 0.0001) { MaxValue.xyz += Col.xyz; MaxValueC += 1.0; }
            }
        MaxValue /= MaxValueC;
        for (int y = -Ty; y < Ty + 1; y++)
            for (int x = -Tx; x < Tx + 1; x++) {
                vec2 NormT = vec2(float(x), float(y));
                NormT.x /= float(Tx);
                NormT.y /= float(Ty);
                float VS = 1.0 / (1.0 + 0.5 * length(NormT) * length(NormT));
                vec4 Col = tracos(local + ivec2(x, y));
                Col.xyz = MaxValue.xyz;
                Acc += Col.xyzw * VS;
                coun += VS;
            }
        Acc /= coun;
        float Lighting_distance = 2.0 - 2.0 * length(LightingColor - MaxValue.xyz);
        Lighting_distance += (1.0 - Lighting_distance) * (1.0 - LightingBloom);
        Lighting_distance = clamp(Lighting_distance, 0.0, 1.0);
        Acc.w *= Lighting_distance;
    }
    Acc.xyzw = (1.0 + BloomKernelSize / 16.0) * Acc.wxyz;
    Acc = clamp(Acc, 0.0, 1.0);
    Acc.xyzw *= OverallBloom;
    vec4 e = reta(texelFetch(uEntrada, frag, 0));
    vec4 outBg = vec4(e.a, e.rgb);
    if (showOrig > 0.5) {
        if (outBg.x < 0.0001) outBg = vec4(0.0); else outBg.yzw /= outBg.x;
        float amix2 = 1.0;
        float alfa2 = Acc.x;
        Acc.x = clamp(outBg.x + (1.0 - outBg.x) * alfa2, 0.0, 1.0);
        if (Acc.x > 0.0) { amix2 = alfa2 / Acc.x; }
        Acc.yzw = amix2 * Acc.yzw + (1.0 - amix2) * outBg.yzw;
    }
    if (outColor.a < 0.0001) { outColor = vec4(0.0); } else outColor = vec4(outColor.w, outColor.x / outColor.w, outColor.y / outColor.w, outColor.z / outColor.w);
    float amix = 1.0;
    float alfa = outColor.x;
    outColor.x = Acc.x + (1.0 - Acc.x) * alfa;
    if (outColor.x > 0.0) { amix = alfa / outColor.x; }
    outColor.yzw = amix * outColor.yzw + (1.0 - amix) * Acc.yzw;
    outColor.x *= outBg.x;
    // ARGB com a cor reta → RGBA pré-multiplicada (a cadeia do app)
    float a = clamp(outColor.x, 0.0, 1.0);
    fragColor = vec4(clamp(outColor.yzw, 0.0, 1.0) * a, a);
}
