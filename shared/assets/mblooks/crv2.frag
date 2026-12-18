// Curves (`crv2`, vídeo) — `ColorKernel_Curves2` na ordem do DXIL (`tools/looks/dxil/052`), o mesmo da etapa 7 do
// csta.frag: o host é o das curvas do Colorista (o `ColoristaCurveMaker`, `0x1803c2850`; ContasDoLooks.curves, medido
// na rodada `crv2`). A tabela tem 1024 texels (R, G, B, 0) e o filtro da GPU do AE é LINEAR com o peso de 8 bits
// (`amostra1d`). Até x = 1 a cor lê a tabela em x + 1/4096; dali em diante a reta (x − 1)·inclinação + fim (a
// inclinação é a do R nos três canais).
uniform highp sampler2D uCurva;
uniform vec3 uFim;
uniform vec3 uIncl;
out vec4 fragColor;

float curva(int canal, float c, float incl, float fim) {
    float x = max(c, 0.0);
    float a = amostra1d(uCurva, 0, x + 0.000244140625)[canal];
    return x < 1.0 ? a : (x - 1.0) * incl + fim;
}

void main() {
    vec4 px = texelFetch(uEntrada, pxMemoria(), 0);
    vec3 c = px.rgb;
    fragColor = vec4(meia(vec3(curva(0, c.r, uIncl.r, uFim.r),
                               curva(1, c.g, uIncl.g, uFim.g),
                               curva(2, c.b, uIncl.b, uFim.b))), px.a);
}
