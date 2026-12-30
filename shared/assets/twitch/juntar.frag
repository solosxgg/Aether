// JoinBlurFilter (FUN_180015fd0): o desfoque (pré-multiplicado) com a força (Boost) e a tinta, despré-multiplicado,
// misturado sobre a cópia nítida do Holdout (uSeguro) pelo Transfer Mode (FUN_1800269e0) com a opacidade.
uniform highp sampler2D uSeguro;
uniform float uForca;       // d[0x18]
uniform vec3 uTinta;        // d[0x1a..0x1c]
uniform float uOpacidade;   // d[0x19]
uniform int uModoT;         // 0 nenhum; 1, 3, 4, 5, 7
uniform bool uPreSaida;

const float K = 0.00392156862745098;

vec4 f42690(vec4 p) {
    float A = p.x;
    float m = p.w < p.z ? p.z : p.w;
    float mx = p.y <= m ? m : p.y;
    if (mx <= A) return A > 0.0 ? vec4(A, p.yzw * (255.0 / A)) : p;
    if (mx < 255.0 && mx != 0.0) return vec4(mx, p.yzw * (255.0 / mx));
    return vec4(255.0, p.yzw);
}

float ov(float dc, float sc) {
    float x = dc * K;
    float y = sc * K;
    float xh = min(x, 1.0);
    float yh = min(y, 1.0);
    return (0.5 <= x ? 1.0 - (1.0 - yh) * (1.0 - xh) * 2.0 : x * y * 2.0) * 255.0;
}

vec4 modo(vec4 d, vec4 s, int m) {
    if (m == 1) {
        float k = (255.0 - s.x) * d.x * 1.5378700499807765e-05;
        float a7 = s.x * K;
        vec3 c = a7 * s.yzw + k * d.yzw;
        float A = (255.0 - s.x) * d.x * K + s.x;
        return A > 0.0 ? vec4(A, c * (255.0 / A)) : vec4(A, c);
    }
    if (m == 3) {
        float d7 = d.x * K;
        float a13 = s.x * K;
        float R = (1.0 - a13 * s.y * K) * d7 * d.y + a13 * s.y;
        float G = (1.0 - s.z * a13 * K) * d7 * d.z + s.z * a13;
        float B = (1.0 - s.w * a13 * K) * d7 * d.w + s.w * a13;
        return f42690(vec4(d.x, R, G, B));
    }
    if (m == 5) {
        float a17 = d.x * K;
        float a20 = s.x * K;
        return f42690(vec4(d.x, a20 * s.y + a17 * d.y, a20 * s.z + a17 * d.z, a20 * s.w + a17 * d.w));
    }
    if (m == 7) {
        float a12 = d.x * K;
        float d2 = a12 * d.w; float d8 = a12 * d.y; float d12 = a12 * d.z;
        float d13 = d2 * s.w * K;
        float d6 = s.x * K;
        float d16 = d8 * s.y * K;
        float d19 = d12 * s.z * K;
        float d10 = 1.0 - s.x * K;
        float d9 = 1.0 - d.x * K;
        float R = (d8 - d16) * d10 + d16 + s.y * d6 * d9;
        float A = d9 * s.x + d.x;
        float G = (d12 - d19) * d10 + d19 + s.z * d6 * d9;
        float B = (d2 - d13) * d10 + d13 + s.w * d6 * d9;
        return f42690(vec4(A, R, G, B));
    }
    if (m == 4) {
        float d8 = d.x * K;
        float d12 = d8 * d.y; float d13 = d8 * d.z; float d7 = d8 * d.w;
        float d19 = s.x * K;
        float R1 = ov(d12, s.y); float G1 = ov(d13, s.z); float B1 = ov(d7, s.w);
        float d9 = 1.0 - d8;
        float d20 = s.x * K;
        float R = (R1 - d12) * d20 + d12 + d9 * s.y * d19;
        float G = (G1 - d13) * d20 + d13 + d9 * s.z * d19;
        float B = (B1 - d7) * d20 + d7 + d9 * (s.w * d19);
        float A = d.x <= 0.0 ? 0.0 : (255.0 < d.x ? 255.0 : d.x);
        return A > 0.0 ? vec4(A, vec3(R, G, B) * (255.0 / A)) : vec4(A, R, G, B);
    }
    return s;
}

void main() {
    ivec2 q = aqui();
    vec4 f = texelFetch(uEntrada, q, 0);
    float A = f.x;
    float R = f.y * uForca * uTinta.x;
    float G = f.z * uForca * uTinta.y;
    float B = f.w * uForca * uTinta.z;
    float m = B < G ? G : B;
    float mx = R <= m ? m : R;
    float a = A < mx ? (mx < 255.0 ? mx : 255.0) : A;
    if (a > 0.0) { float k = 255.0 / a; R *= k; G *= k; B *= k; }
    vec4 o = vec4(a, R, G, B);
    if (uModoT > 0) {
        vec4 hd = texelFetch(uSeguro, q, 0);
        vec4 r = modo(hd, o, uModoT);
        o = (r - hd) * uOpacidade + hd;
    }
    o = clamp(o, 0.0, 255.0);
    if (uPreSaida) o.yzw *= o.x * K;
    fragColor = trunc(o);
}
