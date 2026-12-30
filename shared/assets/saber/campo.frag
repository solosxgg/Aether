#version 300 es
// O campo de ruido da distorcao, com metade do tamanho do quadro (0x16310). Turbulent = Perlin melhorado; Ridged = o
// RidgedMulti do noisepp; Fluid = o segundo empurrado pelo primeiro. Cada valor vai em duas partes (grossa e resto):
// num float de 16 bits so, o deslocamento erraria perto de 0,02 px.
precision highp float;
precision highp int;
uniform highp sampler2D uTabela; // 256 x (vetor do ruido, permutacao)
uniform float uEscala;
uniform vec2 uAnda;
uniform vec2 uSenCos;
uniform vec3 uDesvio1;
uniform vec3 uDesvio2;
uniform float uFase;
uniform float uAspecto;
uniform float uVies;
uniform int uOitavas;
uniform int uTipo;
uniform int uSemente;
uniform bool uPreso;
uniform bool uInverso;
out vec4 saida;

int perm(int i) { return int(texelFetch(uTabela, ivec2(i & 255, 0), 0).w); }
float inclina(int h, vec3 f) {
    int e = h & 15;
    float u = e < 8 ? f.x : f.y;
    float v = e < 4 ? f.y : (e == 12 || e == 14 ? f.x : f.z);
    return ((h & 2) != 0 ? -v : v) + ((h & 1) != 0 ? -u : u);
}
float suave(float t) { return ((6.0 * t - 15.0) * t + 10.0) * (t * t * t); }
float perlin(vec3 p) {
    vec3 b = floor(p);
    ivec3 i = ivec3(b) & 255;
    vec3 f = p - b;
    int a0 = perm(i.x) + i.y;
    int b0 = perm(i.x + 1) + i.y;
    int aa = perm(a0) + i.z;
    int ab = perm(a0 + 1) + i.z;
    int ba = perm(b0) + i.z;
    int bb = perm(b0 + 1) + i.z;
    float u = suave(f.x);
    float v = suave(f.y);
    float w = suave(f.z);
    vec3 g = f - 1.0;
    float c011 = inclina(perm(ab + 1), vec3(f.x, g.y, g.z));
    float c001 = inclina(perm(aa + 1), vec3(f.x, f.y, g.z));
    float c010 = inclina(perm(ab), vec3(f.x, g.y, f.z));
    float c000 = inclina(perm(aa), f);
    float l11 = (inclina(perm(bb + 1), g) - c011) * u + c011;
    float l01 = (inclina(perm(ba + 1), vec3(g.x, f.y, g.z)) - c001) * u + c001;
    float l10 = (inclina(perm(bb), vec3(g.x, g.y, f.z)) - c010) * u + c010;
    float l00 = (inclina(perm(ba), vec3(g.x, f.y, f.z)) - c000) * u + c000;
    float fundo = (l11 - l01) * v + l01;
    float frente = (l10 - l00) * v + l00;
    return (fundo - frente) * w + frente;
}
float turbulencia(vec3 p) {
    float peso = 1.0;
    float soma = 0.0;
    for (int o = 0; o < uOitavas; o++) {
        soma += (abs(perlin(p)) * 2.0 - 1.0) * peso;
        p.xy *= 2.0;
        peso *= 0.5;
    }
    return soma + 1.0;
}
float canto(int h, vec3 d) { return dot(texelFetch(uTabela, ivec2(((h >> 8) ^ h) & 255, 0), 0).xyz, d) * 2.12; }
float gradiente(vec3 p, int semente) {
    ivec3 i = ivec3(p);
    if (p.x <= 0.0) i.x--;
    if (p.y <= 0.0) i.y--;
    if (p.z <= 0.0) i.z--;
    vec3 d = p - vec3(i);
    vec3 s = (3.0 - (d + d)) * (d * d);
    vec3 e = p - vec3(i + 1);
    int h0 = semente * 1013 + i.x * 1619;
    int h1 = h0 + 1619;
    int a = i.y * 31337 + i.z * 6971;
    int b = a + 31337;
    int c = a + 6971;
    int g = b + 6971;
    vec3 r = 1.0 - s;
    float l00 = canto(h1 + a, vec3(e.x, d.y, d.z)) * s.x + canto(h0 + a, d) * r.x;
    float l10 = canto(h0 + b, vec3(d.x, e.y, d.z)) * r.x + canto(h1 + b, vec3(e.x, e.y, d.z)) * s.x;
    float l01 = canto(h0 + c, vec3(d.x, d.y, e.z)) * r.x + canto(h1 + c, vec3(e.x, d.y, e.z)) * s.x;
    float l11 = canto(h0 + g, vec3(d.x, e.y, e.z)) * r.x + canto(h1 + g, e) * s.x;
    return (l00 * r.y + l10 * s.y) * r.z + (l01 * r.y + l11 * s.y) * s.z;
}
float espinha(vec3 p) {
    float soma = 0.0;
    float peso = 1.0;
    float f = 1.0;
    for (int o = 0; o < uOitavas; o++) {
        float s = 1.0 - abs(gradiente(f * p, (uSemente + o) & 0x7fffffff));
        float sinal = s * s * peso;
        peso = clamp(2.0 * sinal, -1.0, 1.0);
        soma += sinal * (1.0 / f);
        f *= 2.0;
    }
    return soma * 1.25 - 1.0;
}
void main() {
    vec2 f = (floor(gl_FragCoord.xy) * 2.0) / uEscala + uAnda;
    vec2 p = uPreso ? vec2(f.x * uSenCos.x - uSenCos.y * f.y, f.x * uSenCos.y + uSenCos.x * f.y) : f;
    p.x *= uAspecto;
    vec3 a = vec3(p, uFase) + uDesvio1;
    vec3 b = vec3(p, uFase) + uDesvio2;
    vec2 v;
    if (uTipo == 1) {
        v = vec2(turbulencia(a), turbulencia(b));
    } else {
        if (uTipo == 2) {
            vec2 t = vec2(turbulencia(a), turbulencia(b));
            a.xy += t;
            b.xy += t;
        }
        v = vec2(espinha(a), espinha(b));
    }
    if (uVies != 1.0) v = pow(max(abs(v), vec2(1e-30)), vec2(uVies)) * vec2(v.x < 0.0 ? -1.0 : 1.0, v.y < 0.0 ? -1.0 : 1.0);
    if (uInverso) v = -v;
    vec2 grossa = floor(v * 256.0) / 256.0;
    saida = vec4(grossa, v - grossa);
}
