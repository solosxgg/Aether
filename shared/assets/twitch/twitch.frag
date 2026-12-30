// TwitchFilter (vtable 0x18007fb20, linha FUN_180013dc0): Slide (com ou sem RGB split), Scale, Light, Color e a
// borda, numa amostra bilinear por canal. Ver twitch_filter em tools/twitch/modelo/pixel.py.
uniform float uEscala;      // d[0x23]
uniform vec2 uOrigemS;      // d[0x26], d[0x27]
uniform vec2 uDesl;         // d[0], d[1]
uniform bool uRgb;          // 0x14d
uniform vec2 uDr;           // d[4], d[5]
uniform vec2 uDg;           // d[6], d[7]
uniform vec2 uDb;           // d[8], d[9]
uniform int uRaw;           // o menu Border (0x144)
uniform int uModo;          // 0x148
uniform float uLuz;         // d[0x1e]
uniform bool uCor;          // 0x152
uniform vec3 uCorRgb;       // d[0x20..0x22]
uniform float uCorMix;      // d[0x1f]
uniform bool uPre;          // sai pré-multiplicado (vai para um desfoque)
uniform int uSeg;           // 0 nada; 1 atenua pelo Blur Holdout; 2 grava a cópia nítida do Holdout
uniform float uThr;
uniform float uSharp;

vec4 amostra(float x, float y, out bool ok) {
    float w = float(uTamanho.x);
    float h = float(uTamanho.y);
    bool ix;
    bool iy;
    float px = borda(x, w, uModo, ix);
    float py = borda(y, h, uModo, iy);
    ok = (ix && iy) || uRaw < 3;
    if (!ok) return vec4(0.0);
    return bilinear(uEntrada, uTamanho, px, py);
}

void main() {
    ivec2 q = aqui();
    float w = float(uTamanho.x);
    float h = float(uTamanho.y);
    float bx = ((float(q.x) - uOrigemS.x) * uEscala + uOrigemS.x) - 0.0;
    float by = ((float(q.y) - uOrigemS.y) * uEscala + uOrigemS.y) - 0.0;
    float A; float R; float G; float B;
    bool ok;
    if (!uRgb) {
        float px = bx + uDesl.x;
        float py = by + uDesl.y;
        if (abs(py) < EPS) py = 0.0;
        if (abs(px) < EPS) px = 0.0;
        if (abs(py - h) < EPS) py = h - 0.99;
        if (abs(px - w) < EPS) px = w - 0.99;
        vec4 o = amostra(px, py, ok);
        A = o.x; R = o.y; G = o.z; B = o.w;
    } else {
        bool okr; bool okg; bool okb;
        vec4 orr = amostra(bx + uDr.x, by + uDr.y, okr);
        vec4 og = amostra(bx + uDg.x, by + uDg.y, okg);
        vec4 ob = amostra(bx + uDb.x, by + uDb.y, okb);
        float a = okr ? orr.x : 0.0;
        R = okr ? orr.y : 0.0;
        if (okg) a = a + og.x;
        G = okg ? og.z : 0.0;
        if (okb) a = a + ob.x;
        B = okb ? ob.w : 0.0;
        A = a * 0.3333333333333333;
    }
    if (uLuz < 1.0) {
        float k = 1.0 / (uLuz * 0.8 + 0.2);
        R = (R - 127.5) * k + 127.5;
        G = (G - 127.5) * k + 127.5;
        B = (B - 127.5) * k + 127.5;
    }
    G = G * uLuz;
    R = R * uLuz;
    B = B * uLuz;
    if (uCor) {
        float B2 = B * uCorRgb.z;
        float G2 = G * uCorRgb.y;
        float R2 = R * uCorRgb.x;
        float r = ((B + G) + R) - ((B2 + G2) + R2);
        float m = B2 < G2 ? G2 : B2;
        float mx = R2 <= m ? m : R2;
        float t = r * 0.3333333333333333;
        float cap = 255.0 < mx + t ? 255.0 : mx + t;
        R2 = clamp(R2, 0.0, 255.0);
        G2 = clamp(G2, 0.0, 255.0);
        B2 = clamp(B2, 0.0, 255.0);
        R2 = R2 + t;
        r = r - t;
        if (cap < R2) { r = r + (R2 - cap); R2 = cap; }
        G2 = G2 + r * 0.5;
        r = r - r * 0.5;
        if (cap < G2) { r = r + (G2 - cap); G2 = cap; }
        float B3 = cap < B2 + r ? cap : B2 + r;
        float cmix = max(1.0 - uCorMix, 0.0);
        R = (R - R2) * cmix + R2;
        G = (G - G2) * cmix + G2;
        B = (B - B3) * cmix + B3;
    }
    vec4 p = clamp(vec4(A, R, G, B), 0.0, 255.0);
    if (uSeg == 2) { fragColor = trunc(p); return; }
    if (uSeg == 1) p = segurar(p, uThr, uSharp);
    if (uPre) {
        float k = p.x * 0.00392156862745098;
        p.yzw = p.yzw * k;
    }
    fragColor = trunc(p);
}
