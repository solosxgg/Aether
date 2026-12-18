// Black & White (`mono`, linear) — `ColorKernel_Saturation` na ordem do DXIL (`tools/looks/dxil/037`); o host
// (`0x1803f8c80` → `0x18041f950`) é o ContasDoLooks.blackWhite. O cinza é o produto escalar da cor com os três
// componentes (crus, sem normalizar a soma); a saturação fixa de 0,001 deixa 0,1% da cor original. O kernel roda
// sempre.
uniform vec3 uPesos;   // Red/Green/Blue Component
uniform float uS;      // 0,001f
out vec4 fragColor;

void main() {
    vec4 px = texelFetch(uEntrada, pxMemoria(), 0);
    vec3 c = px.rgb;
    // o dot3 do kernel, em ordem: (r·R + g·G) + b·B
    float l = (c.r * uPesos.x + c.g * uPesos.y) + c.b * uPesos.z;
    fragColor = vec4(meia((c - l) * uS + l), px.a);
}
