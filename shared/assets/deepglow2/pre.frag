// O pré-processo: a aberração por pixel (um canal lido de cada lado), o limiar (por canal ou pela luminância, com
// o viés de saturação), a trava em 1 do modo Screen e a ida para a luz linear (pow gama).
uniform float uLimiar;
uniform float uSuave;
uniform float uVies;
uniform float uGama;
uniform bool uCorrigeGama;
uniform int uMistura;        // 1 Screen, 2 Add
uniform int uVista;          // 1 Final Result, 2 Glow Input
uniform int uModoDoLimiar;   // 1 Chrominance, 2 Luminance
uniform int uModoDaAberracao;// 0 desligada, 1 R e G, 2 R e B, 3 G e B
uniform vec2 uAberracao;     // distância em fração do alvo

float saturacao(vec3 c) {
    float maior = max(max(c.r, c.g), c.b);
    if (maior > 1.0) c /= maior;
    float menor = min(min(c.r, c.g), c.b);
    return maior != 0.0 ? (maior - menor) / maior : 0.0;
}

void main() {
    vec2 uv = uvAqui();
    vec3 c = texture(uEntrada, uv).rgb;
    if (uModoDaAberracao != 0) {
        vec3 mais = texture(uEntrada, uv + uAberracao).rgb;
        vec3 menos = texture(uEntrada, uv - uAberracao).rgb;
        if (uModoDaAberracao == 1) { c.r = mais.r; c.g = menos.g; }
        else if (uModoDaAberracao == 2) { c.r = mais.r; c.b = menos.b; }
        else { c.g = mais.g; c.b = menos.b; }
    }
    c = max(c, vec3(0.0));
    if (uLimiar > 0.0) {
        float a = uLimiar - uSuave, b = uLimiar + uSuave;
        if (uModoDoLimiar == 2) {
            c *= smoothstep(a, b, dot(c, vec3(0.2126, 0.7152, 0.0722)));
        } else {
            vec3 copia = c;
            c *= smoothstep(vec3(a), vec3(b), c);
            if (uVies != 0.0) {
                float s = saturacao(copia);
                if (uVies < 0.0) s = 1.0 - s;
                copia *= smoothstep(a, b, s);
                c = mix(c, copia, abs(uVies));
            }
        }
    }
    if (uVista == 2) {
        if (uCorrigeGama) c = pow(c, vec3(1.0 / uGama));
    } else if (uMistura == 1) {
        c = min(c, vec3(1.0));
    }
    if (uCorrigeGama) c = pow(c, vec3(uGama));
    fragColor = gravar(c);
}
