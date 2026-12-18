// Ranged Saturation (`dsat`, linear) — `ColorKernel_ThreeSat` na ordem do DXIL (`tools/looks/dxil/047`); o host
// (`0x1803f0480` → `0x1804208d0` → `0x18041b9a0`) é o ContasDoLooks.rangedSaturation. Três saturações (sombra, meio,
// realce), cada uma uma matriz (s·I + (1 − s)·pesos do bloco), misturadas por máscaras da luma Rec. 709 FIXA;
// saída = máx(y, 0)·2^Exposure. O kernel roda sempre.
uniform vec3 uLimiar;     // realce, meio e sombra (cada um com o piso de 0,001)
uniform float uInvRealce; // 1/(1 − realce)
uniform vec2 uInvMeio;    // 1/meio, 1/(meio − 1)
uniform float uInvSombra; // 1/sombra
uniform vec3 uSombraR;    // uma coluna da matriz por canal de saída
uniform vec3 uSombraG;
uniform vec3 uSombraB;
uniform vec3 uMeioR;
uniform vec3 uMeioG;
uniform vec3 uMeioB;
uniform vec3 uRealceR;
uniform vec3 uRealceG;
uniform vec3 uRealceB;
uniform float uGanho;
out vec4 fragColor;

// o produto escalar do kernel em ordem ((r·R + g·G) + b·B)
float d3(vec3 x, vec3 w) {
    return (x.r * w.r + x.g * w.g) + x.b * w.b;
}

vec3 faixa(vec3 y, vec3 cr, vec3 cg, vec3 cb, float m) {
    vec3 o = vec3(d3(y, cr), d3(y, cg), d3(y, cb));
    return (o - y) * m + y;
}

void main() {
    vec4 px = texelFetch(uEntrada, pxMemoria(), 0);
    vec3 c = px.rgb;
    float l = d3(c, vec3(0.2126, 0.7152, 0.0722));
    float mMeio = min(max(l < uLimiar.y ? l * uInvMeio.x : (l + -1.0) * uInvMeio.y, 0.0), 1.0);
    float mSombra = min(max((uLimiar.z - l) * uInvSombra, 0.0), 1.0);
    float mRealce = min(max((l - uLimiar.x) * uInvRealce, 0.0), 1.0);
    vec3 y = faixa(c, uSombraR, uSombraG, uSombraB, mSombra);
    y = faixa(y, uMeioR, uMeioG, uMeioB, mMeio);
    y = faixa(y, uRealceR, uRealceG, uRealceB, mRealce);
    fragColor = vec4(meia(max(y, vec3(0.0)) * uGanho), px.a);
}
