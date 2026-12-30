// Halation (`hala`, linear), uma camada — `ApplyHalationLayer_RGBx2`: o realce borrado, com um sigma por canal, é lido
// com escala em volta do centro (o Radiate, por canal) e entra "over" no acumulador, cada canal com o alfa DELE:
// D = D·(1 − B.a·w) + B·w, em float16 truncado.
uniform highp sampler2D uCamada;     // rgb = a cor borrada; sem blur, o próprio realce (rgb·m, m)
uniform highp sampler2D uAlfa;       // rgb = o alfa borrado de cada canal; sem blur, o realce (m no .a)
uniform bool uSemBlur;
uniform bool uSoAlfa;
uniform bool uPrimeira;
uniform float uPeso;
uniform vec3 uEscalaX;
uniform vec3 uEscalaY;
out vec4 fragColor;

vec4 lerCor(ivec2 p) { return lerAe(uCamada, p); }
vec4 lerAlfa(ivec2 p) { vec4 v = lerAe(uAlfa, p); return uSemBlur ? v.aaaa : v; }

void main() {
    vec2 c = vec2(uTamanho) * 0.5;
    vec2 p = vec2(pxAe());
    ivec2 fim = uTamanho - 1;
    vec3 cor = vec3(0.0);
    vec3 alfa = vec3(0.0);
    for (int i = 0; i < 3; i++) {
        vec2 q = (p - c) * vec2(uEscalaX[i], uEscalaY[i]) + c;
        // o kernel converte com truncamento (não com piso) e tira a fração do piso
        ivec2 a = clamp(ivec2(q), ivec2(0), fim);
        ivec2 b = clamp(a + 1, ivec2(0), fim);
        vec2 f = q - floor(q);
        float a00 = lerAlfa(a)[i];
        float a01 = lerAlfa(ivec2(a.x, b.y))[i];
        float topo = f.x * (lerAlfa(ivec2(b.x, a.y))[i] - a00) + a00;
        float base = f.x * (lerAlfa(b)[i] - a01) + a01;
        alfa[i] = (base - topo) * f.y + topo;
        if (!uSoAlfa) {
            float c00 = lerCor(a)[i];
            float c01 = lerCor(ivec2(a.x, b.y))[i];
            topo = f.x * (lerCor(ivec2(b.x, a.y))[i] - c00) + c00;
            base = f.x * (lerCor(b)[i] - c01) + c01;
            cor[i] = (base - topo) * f.y + topo;
        }
    }
    vec3 d = uPrimeira ? vec3(0.0) : texelFetch(uEntrada, pxMemoria(), 0).rgb;
    alfa *= uPeso;
    fragColor = vec4(meia(d * (1.0 - alfa) + (uSoAlfa ? alfa : cor * uPeso)), 1.0);
}
