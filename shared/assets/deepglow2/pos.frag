// O pós-processo: a exposição, o Tint (Multiply / Overlay / Soft Light, uma ou duas cores), o Tone Mapping
// misturado pelo Mix, a volta da luz linear (pow 1/gama) e a trava em 1 do Screen.
uniform float uExposicao;
uniform int uMistura;
uniform int uModoDoTint;     // 1 Multiply, 2 Overlay, 3 Soft Light
uniform vec3 uCorDoTint;
uniform vec3 uCorDeFora;
uniform float uForcaDoTint;  // 0 = sem Tint
uniform bool uDuocolor;
uniform int uTonemap;        // 1 None, 3 ACES Filmic, 4 Filmic, 5 Hable Filmic, 6 Reinhard, 7 Reinhard 2, 9 Clamp Chroma
uniform float uMisturaDoTonemap;
uniform bool uCorrigeGama;
uniform float uGama;

vec3 sobrepor(vec3 base, vec3 cor) {
    return mix(2.0 * base * cor, 1.0 - 2.0 * (1.0 - base) * (1.0 - cor), step(0.5, base));
}

vec3 luzSuave(vec3 a, vec3 b) { return (vec3(1.0) - 2.0 * b) * pow(a, vec3(2.0)) + 2.0 * b * a; }

vec3 tingir(vec3 c, vec3 cor, float volta) {
    if (uModoDoTint == 1) return c * cor;
    if (uModoDoTint == 2) return pow(sobrepor(pow(c, vec3(0.45)), pow(cor, vec3(0.45))), vec3(volta));
    return luzSuave(c, cor);
}

vec3 tint(vec3 c) {
    if (uModoDoTint == 3) c = min(c, vec3(1.0));   // o Soft Light trava antes (e a base da mistura fica travada)
    vec3 t = tingir(c, uCorDoTint, 2.22);
    if (uDuocolor) t = mix(t, tingir(c, uCorDeFora, 2.2), min(c, vec3(1.0)));
    return max(mix(c, t, uForcaDoTint), vec3(0.0));
}

vec3 hablePedaco(vec3 x) {
    x = max(vec3(1e-5), x);
    return ((x * (0.15 * x + 0.05) + 0.004) / (x * (0.15 * x + 0.5) + 0.06)) - 0.02 / 0.3;
}

vec3 tonemap(vec3 c) {
    vec3 t = c;
    if (uTonemap == 3) {
        t = clamp((c * (2.51 * c + 0.03)) / (c * (2.43 * c + 0.59) + 0.14), 0.0, 1.0);
    } else if (uTonemap == 4) {
        vec3 x = max(vec3(0.0), c - 0.004);
        t = pow((x * (6.2 * x + 0.5)) / (x * (6.2 * x + 1.7) + 0.06), vec3(2.2));
    } else if (uTonemap == 5) {
        t = hablePedaco(c * 2.0) * (vec3(1.0) / hablePedaco(vec3(11.2)));
    } else if (uTonemap == 6) {
        t = c / (c + vec3(1.0));
    } else if (uTonemap == 7) {
        t = (c * (1.0 + c / 16.0)) / (1.0 + c);
    } else if (uTonemap == 9) {
        float l = dot(vec3(0.2126, 0.7152, 0.0722), t);
        t = max(mix(t, vec3(l), clamp(l, 0.0, 1.0)), vec3(0.0));
    }
    return mix(c, t, vec3(uMisturaDoTonemap));
}

void main() {
    vec3 c = texture(uEntrada, uvAqui()).rgb * vec3(uExposicao);
    if (uForcaDoTint > 0.0) c = tint(c);
    if (uTonemap >= 3 && uMisturaDoTonemap > 0.01) c = tonemap(c);
    if (uCorrigeGama) c = pow(c, vec3(1.0 / uGama));
    if (uMistura == 1) c = min(c, vec3(1.0));
    fragColor = gravar(c);
}
