// 4-Way Color (`4way`, linear) — `ColorKernel_FourWayCC` na ordem do DXIL (`tools/looks/dxil/054`); o host
// (`0x1803f3430` → `0x18041e140` → `0x1804179e0`) é o ContasDoLooks.fourWay (`tools/looks/benchmark/fway.py`).
// A cor vai para um log (o do próprio kernel), recebe Exposure e Contrast ali, e cada faixa (realce, meio, sombra)
// soma a sua cor (com a Global já somada no host), satura em volta da luma e entra pelo seu peso — a tabela das
// faixas que o host monta pelo Midpoint e pelo Width (4096 texels; aqui em 1024 × 4, porque o GLES só garante 2048
// de largura). O Strength mistura com a cor no log, e o fim volta do log.
uniform highp sampler2D uFaixas; // r = peso da sombra, g = do meio, b = do realce; texel i em (i % 1024, i / 1024)
uniform vec3 uAlta;              // (Global + Highlight) − 1, por canal
uniform vec3 uMeio;              // (Global + Midtone) − 1
uniform vec3 uSombra;            // (Global + Shadow) − 1
uniform vec3 uSats;              // a saturação do realce, do meio e da sombra
uniform float uExposicao;
uniform float uContraste;
uniform float uForca;
out vec4 fragColor;

vec4 faixa(int i) {
    return texelFetch(uFaixas, ivec2(i & 1023, i >> 10), 0);
}

/** O `sampleLevel` da tabela: filtro linear com o peso de 8 bits da GPU do AE, coordenada presa na borda. */
vec4 amostraFaixas(float u) {
    float x = u * 4096.0 - 0.5;
    float i0 = floor(x);
    float f = peso8(x - i0);
    int a = clamp(int(i0), 0, 4095);
    int b = clamp(int(i0) + 1, 0, 4095);
    return faixa(a) * (1.0 - f) + faixa(b) * f;
}

// o produto escalar do kernel em ordem ((r·R + g·G) + b·B)
float luma(vec3 v) {
    return (v.r * 0.3098039925098419 + v.g * 0.6078429818153381) + v.b * 0.08235300332307816;
}

vec3 tom(vec3 u, vec3 cor, float s) {
    vec3 v = u + cor;
    float l = luma(v);
    return (v - l) * s + l;
}

void main() {
    vec4 px = texelFetch(uEntrada, pxMemoria(), 0);
    vec3 y = max(log2((max(px.rgb, vec3(0.0)) + 0.005208250135183334) * 0.9948187470436096) * 0.08819238096475601
        + 0.6695992350578308, vec3(0.0));
    vec3 u = (y + uExposicao) * (uContraste * 2.0 + 1.0) - uContraste;
    vec4 wr = amostraFaixas(u.r);
    vec4 wg = amostraFaixas(u.g);
    vec4 wb = amostraFaixas(u.b);
    vec3 alta = tom(u, uAlta, uSats.x) * vec3(wr.b, wg.b, wb.b);
    vec3 sombra = tom(u, uSombra, uSats.z) * vec3(wr.r, wg.r, wb.r);
    vec3 meio = tom(u, uMeio, uSats.y) * vec3(wr.g, wg.g, wb.g);
    vec3 o = (((alta - y) + sombra) + meio) * uForca + y;
    vec3 z = exp2((max(o, vec3(0.0)) + -0.6695992350578308) * 11.338848114013672);
    fragColor = vec4(meia(max(z * 1.0052082538604736 + -0.005208250135183334, vec3(0.0))), px.a);
}
