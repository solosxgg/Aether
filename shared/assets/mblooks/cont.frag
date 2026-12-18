// Contrast (`cont`, linear) — `ColorKernel_ColorContrast` na ordem do DXIL (`tools/looks/dxil/038`); o host
// (`0x1803ee3e0` → `0x18041cfd0` → `0x180418450`) é o ContasDoLooks.contrast: a gama em volta do pivô. O kernel
// roda sempre (não há caso de "nada roda").
uniform float uA;     // max(0,001, Pivot) · 2^Exposure Compensation (o que multiplica no fim)
uniform float uB;     // 1 / max(0,001, Pivot) (o que divide antes)
uniform float uG;     // a gama: Contrast < 0 → 1 / (1 − Contrast); senão Contrast + 1
out vec4 fragColor;

void main() {
    vec4 px = texelFetch(uEntrada, pxMemoria(), 0);
    // o kernel trabalha canal por canal, nesta ordem: × uB, piso de 1e−6, log2, × uG, exp2, × uA
    vec3 c = max(px.rgb * uB, vec3(9.99999997e-07));
    fragColor = vec4(meia(exp2(log2(c) * uG) * uA), px.a);
}
