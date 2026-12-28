// S_UltraGlow — a luz final (depois dos quatro After Glows) misturada com a fonte: o glow_rgba_combine_background da
// definição sem Background, que é o glow_rgba_combine do S_Glow (`assets/sglow/mistura.frag`, conferido lá no AE).
// Show = Threshold: o limiar (já passado por cada After Glow ligado), preso em 0..1, opaco.
//
// Montagem (o Kotlin põe antes): `#version 300 es`.

precision highp float;
precision highp int;
precision mediump sampler2D;

uniform sampler2D inputImg;
uniform highp sampler2D uLuz;       // RGBA32F
uniform int show;
uniform float affectAlpha;
uniform float sourceOpacity;
uniform int combine;
uniform float glowUnderSource;
uniform vec4 uPadFade;

in vec2 vTexCoord;
layout(location = 0) out vec4 fragColor;

void main() {
    ivec2 p = ivec2(gl_FragCoord.xy);
    vec3 l = texelFetch(uLuz, p, 0).rgb;
    if (show == 1) { fragColor = vec4(clamp(l, 0.0, 1.0), 1.0); return; }

    vec3 luz = clamp(l, 0.0, 1.0);
    float padFade = 1.0;
    if (uPadFade.x > 0.005) padFade *= smoothstep(0.0, uPadFade.x * 0.40, vTexCoord.x);
    if (uPadFade.y > 0.005) padFade *= smoothstep(0.0, uPadFade.y * 0.40, 1.0 - vTexCoord.x);
    if (uPadFade.z > 0.005) padFade *= smoothstep(0.0, uPadFade.z * 0.40, vTexCoord.y);
    if (uPadFade.w > 0.005) padFade *= smoothstep(0.0, uPadFade.w * 0.40, 1.0 - vTexCoord.y);
    luz *= padFade;
    float luzPeak = max(luz.r, max(luz.g, luz.b));
    luz *= smoothstep(0.002, 0.008, luzPeak);
    float aLuz = min(max(luz.r, max(luz.g, luz.b)) * affectAlpha, 1.0);
    vec4 fonte = texelFetch(inputImg, p, 0);
    float q = clamp(sourceOpacity, 0.0, 1.0);
    float aF = fonte.a * q;
    vec3 s = fonte.rgb * aF;

    vec3 cor;
    float alfa = 1.0 - (1.0 - aLuz) * (1.0 - aF);
    if (combine == 0) { cor = luz * s; alfa = aLuz * aF; }
    else if (combine == 1) { cor = luz + s; alfa = min(aLuz + aF, 1.0); }
    else if (combine == 2) cor = 1.0 - (1.0 - luz) * (1.0 - s);
    else if (combine == 3) cor = abs(luz - s);
    else cor = mix(2.0 * luz * s, 1.0 - 2.0 * (1.0 - luz) * (1.0 - s), vec3(greaterThanEqual(s, vec3(0.5))));

    float sob = clamp(glowUnderSource, 0.0, 1.0);
    cor = mix(cor, s + luz * (1.0 - aF), sob);
    alfa = mix(alfa, aF + aLuz * (1.0 - aF), sob);

    float glowPeak = max(luz.r, max(luz.g, luz.b));
    if (glowPeak > 0.006) {
        float h1 = fract(sin(dot(gl_FragCoord.xy, vec2(12.9898, 78.233))) * 43758.5453);
        float h2 = fract(sin(dot(gl_FragCoord.xy + vec2(17.13, 31.71), vec2(39.346, 11.135))) * 43758.5453);
        float tri = (h1 + h2 - 1.0) * (0.85 / 255.0) * smoothstep(0.006, 0.020, glowPeak);
        float cPeak = max(cor.r, max(cor.g, cor.b));
        vec3 hueDir = cPeak > 1e-4 ? (cor / cPeak) : vec3(1.0);
        cor = clamp(cor + hueDir * tri, 0.0, 1.0);
        if (alfa < 0.999) {
            alfa = clamp(alfa + tri * (1.0 - aF), 0.0, 1.0);
        }
    }

    cor = clamp(cor, 0.0, 1.0);
    fragColor = alfa > 0.0 ? vec4(min(cor / alfa, vec3(1.0)), alfa) : vec4(0.0);
}
