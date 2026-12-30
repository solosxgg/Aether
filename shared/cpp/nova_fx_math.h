#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace nova_fx {

inline float ClampF(float v, float lo, float hi) {
    return std::max(lo, std::min(hi, v));
}

inline int ClampI(int v, int lo, int hi) {
    return std::max(lo, std::min(hi, v));
}

inline double ClampD(double v, double lo, double hi) {
    return std::max(lo, std::min(hi, v));
}

// ============================================================================
// Shared Gaussian pyramid helper (unichromab & univhs)
// Mirrors ContasDaAberracaoDoUniverse.piramide / nivel
// ============================================================================
struct PiramidePasso {
    float s[4]{};
    float d[4]{};
    float dR1 = 0.0f;
    int tesoura[4]{};
    bool desce = false;
    bool h = false;
    bool v = false;
    bool temPeso1 = false;
    float peso1 = -1.0f;
    bool temPeso2 = false;
    float peso2 = -1.0f;
};

struct PiramidePlano {
    std::vector<PiramidePasso> passos;
    int salvo = -1;
};

inline PiramidePasso MakePiramideNivel(
    int w, int h,
    double sW, double sH, double dW, double dH,
    bool desce, bool hBlur, bool vBlur, bool hasPeso1 = false, float peso1Val = -1.0f) {
    PiramidePasso p{};
    const float cw = static_cast<float>(w) * 0.5f;
    const float ch = static_cast<float>(h) * 0.5f;
    const float sL = cw - static_cast<float>(sW) * 0.5f;
    const float sB = ch - static_cast<float>(sH) * 0.5f;
    const float sR = static_cast<float>(static_cast<double>(sL) + sW - 1.0);
    const float sT = static_cast<float>(static_cast<double>(sB) + sH - 1.0);

    const float dL = cw - static_cast<float>(dW) * 0.5f;
    const float dB = ch - static_cast<float>(dH) * 0.5f;
    const float dR = static_cast<float>(static_cast<double>(dL) + dW - 1.0);
    const float dT = static_cast<float>(static_cast<double>(dB) + dH - 1.0);
    const float dR1 = static_cast<float>(static_cast<double>(dR) - 1.0);

    const int tx0 = std::max(0, static_cast<int>(dL - 2.0f));
    const int ty0 = std::max(0, static_cast<int>(dB - 2.0f));
    const int tx1 = std::min(w, static_cast<int>(dR + 2.0f));
    const int ty1 = std::min(h, static_cast<int>(dT + 2.0f));

    p.s[0] = sL; p.s[1] = sB; p.s[2] = sR; p.s[3] = sT;
    p.d[0] = dL; p.d[1] = dB; p.d[2] = dR; p.d[3] = dT;
    p.dR1 = dR1;
    p.tesoura[0] = tx0;
    p.tesoura[1] = ty0;
    p.tesoura[2] = std::min(w, (tx1 - tx0) + 1 + tx0);
    p.tesoura[3] = std::min(h, (ty1 - ty0) + 1 + ty0);
    p.desce = desce;
    p.h = hBlur;
    p.v = vBlur;
    p.temPeso1 = hasPeso1;
    p.peso1 = peso1Val;
    return p;
}

inline PiramidePlano CalcPiramide(int w, int h, float raioPct, bool escalaX, bool escalaY) {
    PiramidePlano out{};
    const float raw = (0.01f * raioPct) * static_cast<float>(w) * 1.5f + 0.5f;
    const double d = static_cast<double>(raw) - 0.5;
    if (d <= 0.0 && std::abs(d) >= 1e-4) {
        return out;
    }
    const bool aboveMax = (d >= 9.0);
    const double targetR = aboveMax ? 9.0 : std::max(0.0, d);

    std::vector<double> ws{static_cast<double>(w)};
    std::vector<double> hs{static_cast<double>(h)};
    double r = 0.0;
    double nextR = 0.0;
    int i = 0;
    int stopAt = -1;
    while (true) {
        const double factor = std::pow(static_cast<double>(1.3f), static_cast<double>(i + 1));
        nextR = 3.0 * factor + r;
        if (nextR >= targetR || i >= 20) {
            stopAt = i;
        }
        const double nw = static_cast<double>(w) / (escalaX ? factor : 1.0);
        const double nh = static_cast<double>(h) / (escalaY ? factor : 1.0);
        ws.push_back(nw);
        hs.push_back(nh);
        out.passos.push_back(MakePiramideNivel(w, h, ws[static_cast<size_t>(i)], hs[static_cast<size_t>(i)],
                                               nw, nh, true, escalaX, escalaY, false, -1.0f));
        if (nextR >= targetR || i >= 20 || nw <= 4.0 || nh <= 4.0) {
            break;
        }
        r = nextR;
        ++i;
    }

    double clampedTarget = targetR;
    if ((ws.back() <= 4.0 || hs.back() <= 4.0) && stopAt < 0) {
        clampedTarget = r + 1.0;
        nextR = clampedTarget;
    }
    out.salvo = stopAt;
    const double swLast = ws[static_cast<size_t>(i + 1)];
    const double shLast = hs[static_cast<size_t>(i + 1)];
    const double span = nextR - r;
    const float turnPeso = (span > 1e-12)
        ? static_cast<float>(ClampD((clampedTarget - r) / span, 0.0, 1.0))
        : 1.0f;
    out.passos.push_back(MakePiramideNivel(w, h, swLast, shLast,
                                           ws[static_cast<size_t>(i)], hs[static_cast<size_t>(i)],
                                           false, false, false, (stopAt >= 0), turnPeso));
    for (int k = i - 1; k >= 0; --k) {
        out.passos.push_back(MakePiramideNivel(w, h,
                                               ws[static_cast<size_t>(k + 1)], hs[static_cast<size_t>(k + 1)],
                                               ws[static_cast<size_t>(k)], hs[static_cast<size_t>(k)],
                                               false, false, false, false, -1.0f));
    }
    if (aboveMax && !out.passos.empty()) {
        out.passos.back().temPeso2 = true;
        out.passos.back().peso2 = static_cast<float>(d) / 9.0f;
    }
    return out;
}

// ============================================================================
// Engine 1: univhs (ContasDoVhsDoUniverse)
// ============================================================================
namespace vhs {

struct Values {
    int tapeStyle = 0;
    int frameStyle = 1;
    float imageOffset = 0.0f;
    bool colorControls = true;
    float blackLevel = 10.0f;
    float saturation = 100.0f;
    float lumaBlur = 2.0f;
    float chromaBlur = 5.0f;
    float sharpenRadius = 5.0f;
    float sharpenMix = 0.0f;
    float chromaOffsetX = 10.0f;
    float chromaOffsetY = 0.0f;
    float chromaWeaveX = 0.0f;
    float chromaWeaveY = 0.0f;
    float speedX = 1.0f;
    float speedY = 1.0f;
    float colorMix = 100.0f;
    float redOffset = 10.0f;
    float greenOffset = 0.0f;
    float blueOffset = -10.0f;
    float redBlur = 25.0f;
    float greenBlur = 55.0f;
    float blueBlur = 45.0f;
    bool tapeDamage = true;
    float popLines = 25.0f;
    bool popLinesOnly = false;
    float frameJitter = 2.0f;
    float interlace = 0.0f;
    float interlaceScale = 4.0f;
    float interlaceColor1[4] = {240.0f / 255.0f, 30.0f / 255.0f, 125.0f / 255.0f, 1.0f};
    float interlaceColor2[4] = {126.0f / 255.0f, 1.0f, 1.0f, 1.0f};
    int tapeNoiseType = 2;
    int tapeOffset = 0;
    float tapeNoise = 100.0f;
    float distortion = 3.0f;
    float noiseScale = 1.0f;
    bool wrinkle = true;
    float scrollSpeed = 5.0f;
    float percentChance = 40.0f;
    float wrinkleRadius = 5.0f;
    int randomSeed = 9300;
    float blend = 0.0f;
    float postNoise = 0.0f;
    bool renderAlpha = true;

    bool quatroPorTres() const { return frameStyle == 1; }
};

struct LinhaPop {
    bool active = false;
    float centro = 0.0f;
    int estilo = 0;
};

inline int64_t Quadro(int64_t timeUs, int64_t framePeriodUs) {
    if (framePeriodUs <= 0) return 0;
    return static_cast<int64_t>(std::floor(static_cast<double>(timeUs) / static_cast<double>(framePeriodUs)));
}

inline int64_t FloorMod(int64_t a, int64_t b) {
    const int64_t r = a % b;
    return (r < 0) ? (r + b) : r;
}

inline double Acaso(int64_t seed) {
    uint64_t x = static_cast<uint64_t>(seed);
    x = x * 0x9e3779b97f4a7c15ULL + 0x632be59bd9b4e019ULL;
    x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
    x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
    x = x ^ (x >> 31);
    return static_cast<double>(x >> 11) / 9007199254740992.0;
}

inline double Ruido1D(double x, int64_t seed) {
    const double fx = std::floor(x);
    const int64_t ix = static_cast<int64_t>(fx);
    const double t = x - static_cast<double>(ix);
    const int64_t base = seed * 7919LL + ix;
    const double g0 = Acaso(base) * 2.0 - 1.0;
    const double g1 = Acaso(base + 1LL) * 2.0 - 1.0;
    const double s = t * t * t * ((t * 6.0 - 15.0) * t + 10.0);
    return (1.0 - s) * (g0 * t) + (t - 1.0) * g1 * s;
}

inline float Tremor(const Values& v, double timeSec) {
    if (v.frameJitter == 0.0f) return 0.0f;
    const double amp = static_cast<double>(v.frameJitter) * 2.4;
    return static_cast<float>(Ruido1D(timeSec * 15.0, static_cast<int64_t>(v.randomSeed)) * amp);
}

inline void DeslocamentoDaCroma(const Values& v, int64_t quadro, float out[2]) {
    const double t = static_cast<double>(quadro) * 0.05;
    out[0] = v.chromaOffsetX + static_cast<float>(std::sin(t * static_cast<double>(v.speedX)) * static_cast<double>(v.chromaWeaveX));
    out[1] = v.chromaOffsetY + static_cast<float>(std::sin(t * static_cast<double>(v.speedY)) * static_cast<double>(v.chromaWeaveY));
}

inline void TipoDaFita(const Values& v, int64_t quadro, int& outTipo, float& outForte) {
    outForte = 0.0f;
    switch (v.tapeNoiseType) {
        case 6:
            outTipo = (FloorMod(quadro, 2LL) == 0LL) ? 1 : 2;
            break;
        case 7:
            outTipo = 3;
            outForte = 0.25f;
            break;
        case 8:
            outTipo = 4;
            break;
        default:
            outTipo = ClampI(v.tapeNoiseType - 1, 0, 4);
            break;
    }
}

inline int IndiceDaFita(const Values& v, int64_t quadro) {
    const int64_t period = (v.tapeNoiseType == 1 || v.tapeNoiseType == 5 || v.tapeNoiseType == 8) ? 30LL : 60LL;
    const int64_t total = static_cast<int64_t>(v.randomSeed) + static_cast<int64_t>(v.tapeOffset) + quadro;
    return static_cast<int>(FloorMod(total, period));
}

inline LinhaPop CalcLinhaPop(const Values& v, int64_t quadro) {
    LinhaPop res{};
    const int64_t k0 = static_cast<int64_t>(v.randomSeed) + 123456LL + quadro;
    if (std::floor(Acaso(k0) * 9.0) >= static_cast<double>(v.popLines) / 10.0) {
        return res;
    }
    const int64_t k1 = static_cast<int64_t>(v.randomSeed) + 1223533LL + quadro;
    const double u = Acaso(k1) * 2.0 - 1.0;
    const int estilo = static_cast<int>(std::floor(Acaso(k1 + 7777777LL) * 7.0)) + 1;
    res.active = true;
    res.centro = static_cast<float>(0.5 - u * 0.5);
    res.estilo = estilo;
    return res;
}

inline bool RolagemDaDobra(const Values& v, int64_t quadro, double stepSec, double& outRolagem) {
    if (!v.wrinkle || v.scrollSpeed <= 0.0f) return false;
    const double cycle = (stepSec * 0.5) / static_cast<double>(v.scrollSpeed);
    if (!(cycle > 0.0)) return false;
    const double qd = static_cast<double>(quadro);
    const int64_t idx = static_cast<int64_t>(std::floor(qd / cycle));
    const double rem = std::fmod(qd, cycle);
    const double roll = Acaso(static_cast<int64_t>(v.randomSeed) + 12345LL + idx);
    if (roll >= static_cast<double>(v.percentChance) / 100.0) return false;
    outRolagem = rem / cycle;
    return true;
}

inline void FaixaDaDobra(double rolagem, float wrinkleRadius, int h, float out[3]) {
    const double r = static_cast<double>(wrinkleRadius) / 100.0;
    const double hd = static_cast<double>(h);
    const double center = hd * rolagem;
    const double lo = (1.0 - r) * center;
    const double hi = (1.0 - rolagem) * (r * hd) + center;
    out[0] = static_cast<float>(lo);
    out[1] = static_cast<float>(hi);
    out[2] = static_cast<float>(center);
}

inline float Aperto(int w, int h) {
    const double targetW = (static_cast<double>(h) / 2.0) / (2.0 / 3.0);
    return static_cast<float>(static_cast<double>(w) / targetW);
}

inline float Corte(int w, int h) {
    const double targetW = (static_cast<double>(h) / 2.0) / (2.0 / 3.0);
    const double span = static_cast<double>(w) / targetW;
    return static_cast<float>((1.0 - span) / 2.0);
}

}  // namespace vhs

// ============================================================================
// Engine 2: sdistortrgb (Lgx8 / Ldx8 / Lhx8)
// ============================================================================
namespace distort {

struct Values {
    bool hasBlurAmount = false;
    float blurAmount = 1.0f;
    float warpAmount = 0.0f;
    bool subpixel = true;
    bool fine = false;
    bool hasFine = false;
    bool isEmbossGlass = false;
    float amount = 1.0f;
    float blurLens = 96.0f;
    float bumpsThreshold = 0.0f;
    float distortAmount = 1.0f;
    int steps = 5;
    float brightness = 1.0f;
    float hilightBrightness = 0.5f;
    float hilightSize = 0.5f;
    float lightDirX = 0.25f;
    float lightDirY = 0.25f;
    float lightColor[3] = {1.0f, 1.0f, 1.0f};
    float rotate = 0.0f;
    float warpRed = 0.5f;
    float warpGreen = 0.75f;
    float warpBlue = 1.0f;
    float colorFlag = 0.0f;
    float relX = 1.0f;
    float relY = 1.0f;
    int wrapX = 3;
    int wrapY = 3;
    bool useFilter = true;
};

struct EmbossGlassUniforms {
    float ganho = 0.0f;
    float pontasT[2]{1.0f, -0.5f};
    int passos = 5;
    float luz[3]{0.0f, 0.0f, 1.0f};
    float corDaLuz[3]{1.0f, 1.0f, 1.0f};
    float hilight[2]{16.0f, 0.5f};
    float razao = 1.0f;
};

inline EmbossGlassUniforms CalcEmbossGlassUniforms(const Values& v, int cw, int ch, float escala) {
    EmbossGlassUniforms out{};
    const int safeW = std::max(1, cw);
    const int safeH = std::max(1, ch);
    const float wF = static_cast<float>(safeW);
    const float hF = static_cast<float>(safeH);
    const float blurPx = std::max(v.blurLens * escala, 0.0f);
    const float fineScale = v.fine ? 0.1f : 1.0f;
    out.ganho = 0.4f * wF * (blurPx + wF / 80.0f) * v.amount * fineScale;
    out.pontasT[0] = v.warpBlue * v.distortAmount;
    out.pontasT[1] = -v.warpRed * v.distortAmount;
    out.passos = ClampI(v.steps, 3, 100);
    out.razao = hF / wF;

    const float lx = (v.lightDirX - 0.5f) * 2.0f;
    const float ly = (0.5f - v.lightDirY) * 2.0f * hF / wF;
    const float lz = 0.5f;
    const float len = std::sqrt(lx * lx + ly * ly + lz * lz);
    const float invLen = (len > 1e-12f) ? (1.0f / len) : 1.0f;
    out.luz[0] = lx * invLen;
    out.luz[1] = ly * invLen;
    out.luz[2] = lz * invLen;

    for (int i = 0; i < 3; ++i) {
        const float q = static_cast<float>(std::floor(static_cast<double>(v.lightColor[i]) * 255.0 + 0.5)) / 255.0f;
        out.corDaLuz[i] = q * v.brightness;
    }
    out.hilight[0] = 8.0f / std::max(v.hilightSize, 0.001f);
    out.hilight[1] = v.hilightBrightness;
    return out;
}

}  // namespace distort

// ============================================================================
// Engine 3: unichromab (ContasDaAberracaoDoUniverse)
// ============================================================================
namespace chromab {

struct Values {
    float masterDistortion = 1.0f;
    float masterScale = 1.0f;
    float redDistortion = 30.0f;
    float redScale = 1.01f;
    float greenDistortion = 25.0f;
    float greenScale = 1.0f;
    float blueDistortion = 20.0f;
    float blueScale = 0.99f;
    float lensDistortion = 0.0f;
    float flatten = 0.0f;
    float edgeBlur = 1.0f;
    float radialBlur = 3.0f;
    float edgeRadius = 800.0f;
    float edgeFalloff = 800.0f;
    float aspect = 1.0f;
    int lensTexture = 1;
    float textureAmount = 20.0f;
    float maskRadius = 800.0f;
    float maskFalloff = 800.0f;
    bool textureMask = true;
    bool linkAspect = true;
    float maskAspect = 1.0f;
    bool stretchMap = true;
};

struct Lente {
    float a[4] = {1.0f, 1.0f, 0.0f, 0.0f};  // (zoom/r, 1/r, k, flatten)
    float b[3] = {1.0f, 1.0f, 1.0f};        // (1/(1-flatten), sx, sy)
};

struct Canais {
    bool ligado[3] = {true, true, true};
    float invEscala[3] = {1.0f, 1.0f, 1.0f};
    Lente lentes[3]{};
};

struct Elipse {
    float a[4] = {0.0f, 0.0f, 1.0f, 1.0f};
    float b[4] = {1.0f, 0.5f, 0.003937f, 2.5f};
    float c[4] = {-0.5f, 2.0f, -2.0f, 0.0f};
};

struct Mascaras {
    Elipse borda{};
    Elipse textura{};
};

inline Lente CalcLente(float distorcao, float achato, int w, int h, double zoom = 1.0) {
    double k = static_cast<double>(distorcao * 0.01f) * 0.7;
    double fl = static_cast<double>(achato * 0.01f);
    const double dh = static_cast<double>(h);
    const double dw = static_cast<double>(w) * zoom;
    double v9 = dh * 0.5;
    const double rHalf = std::sqrt(dh * dh + dw * dw) * 0.5;
    const double v7 = zoom / std::max(1e-9, rHalf);
    const double v13 = 1.0 / std::max(1e-9, rHalf);

    if (k >= 0.0) {
        if (fl > 0.0) {
            fl *= 0.99;
            const double d = 1.0 - fl;
            v9 = std::max(d, 0.0) / d;
            v9 *= v9;
        } else {
            v9 = 1.0;
        }
        v9 = v9 * k + 1.0;
    } else {
        k *= 0.99;
        v9 = v9 / std::max(1e-9, rHalf);
        v9 *= v9;
        if (fl > 0.0) {
            fl *= 0.99;
            const double d = std::max(std::sqrt(v9) - fl, 0.0) / (1.0 - fl);
            v9 = d * d;
        }
        v9 = v9 * k + 1.0 - k;
    }
    const double b0 = (fl == 1.0) ? 0.0 : (1.0 / (1.0 - fl));
    const double invZoom = 1.0 / std::max(1e-9, v9);
    const double b1 = invZoom / std::max(1e-9, v7);
    const double b2 = invZoom / std::max(1e-9, v13);

    Lente l{};
    l.a[0] = static_cast<float>(v7);
    l.a[1] = static_cast<float>(v13);
    l.a[2] = static_cast<float>(k);
    l.a[3] = (fl > 0.0) ? static_cast<float>(fl) : 0.0f;
    l.b[0] = static_cast<float>(b0);
    l.b[1] = static_cast<float>(b1);
    l.b[2] = static_cast<float>(b2);
    return l;
}

inline Canais CalcCanais(const Values& v, int w, int h) {
    Canais out{};
    const float dists[3] = {v.redDistortion, v.greenDistortion, v.blueDistortion};
    const float scales[3] = {v.redScale, v.greenScale, v.blueScale};
    for (int i = 0; i < 3; ++i) {
        const double d = -static_cast<double>(dists[i]) * static_cast<double>(v.masterDistortion);
        const double sc = (1.0 - (1.0 - static_cast<double>(scales[i])) * static_cast<double>(v.masterScale)) * 100.0;
        const float scf = static_cast<float>(sc) * 0.01f;
        out.ligado[i] = (d != 0.0);
        out.invEscala[i] = (scf == 0.0f) ? 0.0f : (1.0f / scf);
        out.lentes[i] = CalcLente(static_cast<float>(d), v.flatten, w, h, 1.0);
    }
    return out;
}

inline Elipse CalcElipse(int w, int h, double cx, double cy, double rNorm, double asp, double f1Norm, double sNorm, double noise = 0.003937) {
    Elipse e{};
    const double dw = static_cast<double>(w);
    const double dh = static_cast<double>(h);
    const double rClamped = std::max(rNorm, 0.01) * dw;
    const double f1 = (f1Norm >= 1.0) ? (1.0 / std::max(f1Norm, 0.01)) : 1.0;
    const double s = ClampD(sNorm, 0.001, 0.999);
    const double expo = std::abs(s - 0.5) * 5.0 + 2.5;
    const double sm1 = s - 1.0;

    e.a[0] = static_cast<float>(cx * dw);
    e.a[1] = static_cast<float>(cy * dh);
    e.a[2] = static_cast<float>(1.0 / rClamped);
    e.a[3] = static_cast<float>(asp);
    e.b[0] = static_cast<float>(f1);
    e.b[1] = static_cast<float>(s);
    e.b[2] = static_cast<float>(noise);
    e.b[3] = static_cast<float>(expo);
    e.c[0] = static_cast<float>(sm1);
    e.c[1] = static_cast<float>(1.0 / s);
    e.c[2] = static_cast<float>(1.0 / sm1);
    e.c[3] = 0.0f;
    return e;
}

inline Mascaras CalcMascaras(const Values& v, int w, int h, double escala) {
    Mascaras m{};
    const double dw = std::max(1.0, static_cast<double>(w));
    const double er = static_cast<double>(v.edgeRadius) * escala / dw;
    const double ef = static_cast<double>(v.edgeFalloff) * escala / dw;
    const double asp1 = static_cast<double>(v.aspect);
    const double s = ef * 0.5;
    m.borda = CalcElipse(w, h, 0.5, 0.5, er, asp1, ef * 2.0, s);

    const double asp2 = v.linkAspect ? asp1 : static_cast<double>(v.maskAspect);
    const double mr = static_cast<double>(v.maskRadius) * escala / dw;
    const double mf = static_cast<double>(v.maskFalloff) * escala / dw;
    m.textura = CalcElipse(w, h, 0.5, 0.5, mr, asp2, mf * 2.0, s);
    return m;
}

inline void RaiosDoComposto(float edgeBlur, int count, float expo, std::vector<float>& out) {
    out.resize(static_cast<size_t>(count));
    for (int i = 0; i < count; ++i) {
        out[static_cast<size_t>(i)] = static_cast<float>(std::pow(static_cast<double>(i) / static_cast<double>(count), static_cast<double>(expo))) * edgeBlur;
    }
}

}  // namespace chromab

// ============================================================================
// Engine 4: swarpbubble (ContasDoWarpBubble)
// ============================================================================
namespace warpbubble {

struct BubbleValues {
    float amplitude = 0.25f;
    float frequency = 16.0f;
    float frequencyRelX = 1.0f;
    float octaves = 1.0f;
    float seed = 0.23f;
    float rotateWarpDir = 0.0f;
    float shiftStartX = 0.0f;
    float shiftStartY = 0.0f;
    float shiftSpeedX = 96.0f;
    float shiftSpeedY = 0.0f;
    float zDist = 1.0f;
    int wrapX = 3;
    int wrapY = 3;
    bool useFilter = true;
};

struct Termo {
    float coef = 0.0f;
    int base = 0;
    int passo = 1;
};

struct TabelaResult {
    bool valid = false;
    std::array<float, 4224> data{};  // 33x32 RGBA32F
    int maxNivelX = 0;
    int maxNivelY = 0;
};

struct Nivel {
    int inicio = 0;
    int tamanho = 0;
    int paridade = 0;
};

struct Passo {
    int parX = 0;
    int parY = 0;
    int iniX = 0;
    int iniY = 0;
    int w = 0;
    int h = 0;
    int octave = -1;
};

struct Piramide {
    int nx = 0;
    int ny = 0;
    int ix = 0;
    int iy = 0;
    float ampNivel = 0.0f;
    int seedInt = 0;
    float cosRot = 1.0f;
    float sinRot = 0.0f;
    float zDist = 1.0f;
    std::vector<float> posX;
    std::vector<float> posY;
    std::vector<Passo> passos;
};

struct Onda {
    float dirX = 0.0f;
    float dirY = 0.0f;
    float dispX = 0.0f;
    float dispY = 0.0f;
    float freq = 8.0f;
    float phase = 0.0f;
    float zDist = 1.0f;
};

struct Poca {
    float cx = 0.0f;
    float cy = 0.0f;
    float cosRot = 1.0f;
    float sinRot = 0.0f;
    float zDist = 1.0f;
    float zY = 1.0f / 0.75f;
    float freq = 8.0f;
    float phase = 0.0f;
    float ini = 0.0f;
    float kIni = 1e30f;
    float fim = 1.0f;
    float kFim = 1e30f;
    float amp = 0.09999084f;
};

struct Pino {
    bool valid = false;
    float hom[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    float bulgeX = 0.0f;
    float bulgeY = 0.0f;
    float minX = 0.0f;
    float maxX = 1.0f;
    float minY = 0.0f;
    float maxY = 1.0f;
    float aspect = 1.0f;
};

inline double Fixo(float f) {
    return static_cast<double>(f);
}

inline int Chao(float f) {
    return static_cast<int>(std::floor(static_cast<double>(f)));
}

inline int Teto(float f) {
    return static_cast<int>(std::ceil(static_cast<double>(f)));
}

inline int NiveisParaTamanho(int n) {
    int count = 1;
    int cur = n;
    while (cur > 1) {
        cur = (cur + 1) >> 1;
        ++count;
    }
    return count;
}

inline TabelaResult TabelaDosTermos(int w, int h, int wrapX, int wrapY) {
    TabelaResult res{};
    struct BordaAxis {
        int niveis = 0;
        std::vector<int> ns;
        std::vector<std::vector<Termo>> termos;
    };
    auto buildBorda = [](int size, int wrap) -> BordaAxis {
        BordaAxis b{};
        b.niveis = NiveisParaTamanho(size);
        b.ns.resize(static_cast<size_t>(b.niveis));
        b.ns[0] = size;
        for (int i = 1; i < b.niveis; ++i) {
            b.ns[static_cast<size_t>(i)] = (b.ns[static_cast<size_t>(i - 1)] + 1) >> 1;
        }
        b.termos.resize(static_cast<size_t>(b.niveis));
        b.termos[0].push_back(Termo{1.0f, size - 1, 1});
        for (int i = 0; i < b.niveis - 1; ++i) {
            const int nCur = b.ns[static_cast<size_t>(i)];
            const auto& prev = b.termos[static_cast<size_t>(i)];
            std::vector<Termo> next;
            next.reserve(prev.size() + 1);
            if ((nCur % 2) == 0) {
                next.push_back(Termo{0.5f, (nCur - 2) << i, 1 << i});
                for (const Termo& t : prev) {
                    next.push_back(Termo{t.coef * 0.5f, t.base, t.passo});
                }
            } else {
                for (const Termo& t : prev) {
                    next.push_back(Termo{t.coef * 0.5f, t.base, t.passo});
                }
                if (wrap == 2 && nCur != 1) {
                    next.push_back(Termo{0.5f, 0, 1 << i});
                }
            }
            b.termos[static_cast<size_t>(i + 1)] = std::move(next);
        }
        return b;
    };

    const BordaAxis axes[2] = {buildBorda(w, wrapX), buildBorda(h, wrapY)};
    for (int eixo = 0; eixo < 2; ++eixo) {
        const BordaAxis& b = axes[eixo];
        if (b.niveis > 16) return res;
        for (const auto& tlist : b.termos) {
            if (tlist.size() > 32) return res;
        }
        for (int lvl = 0; lvl < b.niveis; ++lvl) {
            const size_t rowBase = static_cast<size_t>((eixo * 16 + lvl) * 132);
            res.data[rowBase + 0] = static_cast<float>(b.ns[static_cast<size_t>(lvl)]);
            const auto& tlist = b.termos[static_cast<size_t>(lvl)];
            res.data[rowBase + 1] = static_cast<float>(tlist.size());
            for (size_t k = 0; k < tlist.size(); ++k) {
                const size_t off = rowBase + (k + 1) * 4;
                res.data[off + 0] = tlist[k].coef;
                res.data[off + 1] = static_cast<float>(tlist[k].base);
                res.data[off + 2] = static_cast<float>(tlist[k].passo);
            }
        }
    }
    res.maxNivelX = axes[0].niveis;
    res.maxNivelY = axes[1].niveis;
    res.valid = true;
    return res;
}

inline void Posicoes(float lo, float hi, int n, std::vector<float>& out) {
    out.resize(static_cast<size_t>(n));
    const float step = (hi - lo) / static_cast<float>(n);
    for (int i = 0; i < n; ++i) {
        out[static_cast<size_t>(i)] = lo + step * static_cast<float>(i);
    }
}

inline void BuildEixo(int outN, float lo, float hi, std::vector<Nivel>& outNiveis, std::vector<float>& outPos) {
    const bool validSpan = (hi - lo) > 0.0f;
    int ini = Chao(lo) - 1;
    int len = Teto(hi) + 1 - ini + 1;
    if (outN < len) len = outN;
    outNiveis.clear();
    outNiveis.push_back(Nivel{ini, len, 0});
    while (validSpan && (2 * len - 3) < outN && outNiveis.size() < 64) {
        lo += lo;
        hi += hi;
        const int nIni = Chao(lo) - 1;
        const int nFim = Teto(hi) + 1;
        const int prevChildIni = ini * 2 + 1;
        const int par = ClampI(nIni - prevChildIni, 0, 1);
        const int nLen = nFim - nIni + 1;
        outNiveis.push_back(Nivel{nIni, nLen, par});
        ini = nIni;
        len = nLen;
    }
    const float base = static_cast<float>(ini * 2 + 1);
    Posicoes((lo + lo) - base, (hi + hi) - base, outN, outPos);
}

inline Piramide CalcPiramide(const BubbleValues& v, int w, int h, double timeSec, double escala) {
    Piramide p{};
    const double dw = static_cast<double>(w);
    const double dh = static_cast<double>(h);
    const float aspect = static_cast<float>(dh / dw);
    const double invW2 = 2.0 / dw;

    const double sx = Fixo(v.shiftStartX) * escala * invW2 + Fixo(v.shiftSpeedX) * escala * invW2 * timeSec;
    const double sy = Fixo(v.shiftStartY) * escala * invW2 + Fixo(v.shiftSpeedY) * escala * invW2 * timeSec;

    const double z = Fixo(v.zDist);
    double spanX = 0.0;
    double spanY = 0.0;
    const double span = Fixo(v.frequency) * z * 2.0;
    const double spanXRaw = Fixo(v.frequencyRelX) * span;

    float fx = 0.0f;
    float fy = 0.0f;
    if (w >= 5) {
        fx = ClampF(std::abs(static_cast<float>(spanXRaw)), 0.0f, static_cast<float>((w - 4) >> 1));
    }
    if (h >= 5) {
        const float maxFy = static_cast<float>(h - 4) / (2.0f * aspect);
        fy = ClampF(std::abs(static_cast<float>(span)), 0.0f, maxFy);
    }
    spanX = sx;
    spanY = sy;

    const float fsx = static_cast<float>(spanX);
    const float fsy = static_cast<float>(spanY);
    std::vector<Nivel> nix, niy;
    BuildEixo(w, (-1.0f - fsx) * fx, (1.0f - fsx) * fx, nix, p.posX);
    BuildEixo(h, -(aspect + fsy) * fy, (aspect - fsy) * fy, niy, p.posY);

    p.seedInt = static_cast<int>(static_cast<float>(Fixo(v.seed)) * 4096.0f);
    const int nOct = std::max(1, static_cast<int>(Fixo(v.octaves)));

    const int numX = static_cast<int>(nix.size());
    const int numY = static_cast<int>(niy.size());
    const int nSteps = std::max(numX, numY);
    p.passos.reserve(static_cast<size_t>(nSteps));
    for (int i = 0; i < nSteps; ++i) {
        const bool hasX = i < numX;
        const bool hasY = i < numY;
        const int ixCur = hasX ? i : (numX - 1);
        const int iyCur = hasY ? i : (numY - 1);
        const Nivel& nx = nix[static_cast<size_t>(ixCur)];
        const Nivel& ny = niy[static_cast<size_t>(iyCur)];
        Passo step{};
        step.parX = hasX ? nx.paridade : 0;
        step.parY = hasY ? ny.paridade : 0;
        step.iniX = nx.inicio;
        step.iniY = ny.inicio;
        step.w = nx.tamanho;
        step.h = ny.tamanho;
        step.octave = (hasX && hasY && i < nOct) ? i : -1;
        p.passos.push_back(step);
    }

    const double rotRad = (Fixo(v.rotateWarpDir) / 360.0) * (2.0 * 3.141592653589793);
    p.nx = nix[0].tamanho;
    p.ny = niy[0].tamanho;
    p.ix = nix[0].inicio;
    p.iy = niy[0].inicio;
    p.ampNivel = 0.5f * static_cast<float>(Fixo(v.amplitude));
    p.cosRot = static_cast<float>(std::cos(rotRad));
    p.sinRot = static_cast<float>(std::sin(rotRad));
    p.zDist = static_cast<float>(z);
    return p;
}

inline Onda CalcOnda(float zDist, float angle, float displaceAngle, float amplitude, float frequency, float phaseStart, float phaseSpeed, double timeSec) {
    constexpr double kTau = 6.283185307179586;
    const double aRad = (-static_cast<double>(angle) / 360.0) * kTau;
    const double dRad = (-(static_cast<double>(angle) + static_cast<double>(displaceAngle)) / 360.0) * kTau;
    const double z = static_cast<double>(zDist);
    const double amp = static_cast<double>(amplitude);
    const double ph = static_cast<double>(phaseStart) + static_cast<double>(phaseSpeed) * timeSec;

    Onda o{};
    o.dirX = static_cast<float>(std::cos(aRad) * z);
    o.dirY = static_cast<float>(std::sin(aRad) * z);
    o.dispX = static_cast<float>(std::cos(dRad) * amp);
    o.dispY = static_cast<float>(std::sin(dRad) * amp);
    o.freq = frequency;
    o.phase = static_cast<float>(ph);
    o.zDist = zDist;
    return o;
}

inline Poca CalcPoca(
    int w, int h, float centerX, float centerY, float relHeight, float rotatePuddle,
    float zDist, float frequency, float phaseStart, float phaseSpeed,
    float innerRadius, float innerSoftness, float outerRadius, float outerSoftness,
    float amplitude, double timeSec, double escala) {
    constexpr double kTau = 6.283185307179586;
    const double dw = static_cast<double>(w);
    const double dh = static_cast<double>(h);
    const double cx = static_cast<double>(centerX) * 2.0 - 1.0;
    const double cy = (dh / dw) - (static_cast<double>(centerY) * 2.0 * dh / dw);
    const double rot = (static_cast<double>(rotatePuddle) / 360.0) * kTau;
    const double pxScale = escala / (dw * 0.5);
    const double rIn = static_cast<double>(innerRadius) * pxScale;
    const double sIn = static_cast<double>(innerSoftness) * pxScale;
    const double rOut = static_cast<double>(outerRadius) * pxScale;
    const double sOut = static_cast<double>(outerSoftness) * pxScale;
    const double z = static_cast<double>(zDist);

    Poca p{};
    p.cx = static_cast<float>(cx);
    p.cy = static_cast<float>(cy);
    p.cosRot = static_cast<float>(std::cos(rot));
    p.sinRot = static_cast<float>(std::sin(rot));
    p.zDist = static_cast<float>(z);
    p.zY = static_cast<float>(z / std::max(0.01, static_cast<double>(relHeight)));
    p.freq = frequency;
    p.phase = static_cast<float>(static_cast<double>(phaseStart) + static_cast<double>(phaseSpeed) * timeSec);
    p.ini = static_cast<float>(rIn - 0.5 * sIn);
    p.kIni = (sIn > 0.0) ? static_cast<float>(0.5 / sIn) : 1e30f;
    p.fim = static_cast<float>(rOut + 0.5 * sOut);
    p.kFim = (sOut > 0.0) ? static_cast<float>(0.5 / sOut) : 1e30f;
    p.amp = amplitude;
    return p;
}

inline bool SolveHomography(const double src[4][2], const double dst[4][2], double outH[9]) {
    double a[8][9]{};
    for (int i = 0; i < 4; ++i) {
        const double sx = src[i][0], sy = src[i][1];
        const double dx = dst[i][0], dy = dst[i][1];
        const int r0 = i * 2;
        a[r0][0] = sx; a[r0][1] = sy; a[r0][2] = 1.0;
        a[r0][3] = 0.0; a[r0][4] = 0.0; a[r0][5] = 0.0;
        a[r0][6] = -dx * sx; a[r0][7] = -dx * sy; a[r0][8] = dx;

        const int r1 = r0 + 1;
        a[r1][0] = 0.0; a[r1][1] = 0.0; a[r1][2] = 0.0;
        a[r1][3] = sx; a[r1][4] = sy; a[r1][5] = 1.0;
        a[r1][6] = -dy * sx; a[r1][7] = -dy * sy; a[r1][8] = dy;
    }
    for (int col = 0; col < 8; ++col) {
        int piv = col;
        double best = std::abs(a[col][col]);
        for (int row = col + 1; row < 8; ++row) {
            const double val = std::abs(a[row][col]);
            if (val > best) {
                best = val;
                piv = row;
            }
        }
        if (best < 1e-12) return false;
        if (piv != col) {
            for (int c = 0; c < 9; ++c) std::swap(a[col][c], a[piv][c]);
        }
        for (int row = 0; row < 8; ++row) {
            if (row == col) continue;
            const double f = a[row][col] / a[col][col];
            if (f == 0.0) continue;
            for (int c = col; c < 9; ++c) {
                a[row][c] -= a[col][c] * f;
            }
        }
    }
    for (int i = 0; i < 8; ++i) {
        outH[i] = a[i][8] / a[i][i];
    }
    outH[8] = 1.0;
    return true;
}

inline Pino CalcPino(
    int w, int h,
    const double dstNormalized[4][2],
    float bulgeX, float bulgeY) {
    static constexpr double kSrc[4][2] = {
        {0.0, 0.0},
        {1.0, 0.0},
        {0.0, 1.0},
        {1.0, 1.0},
    };
    const double asp = static_cast<double>(h) / std::max(1.0, static_cast<double>(w));
    double dstMapped[4][2]{};
    double minX = 1e30, maxX = -1e30, minY = 1e30, maxY = -1e30;
    for (int i = 0; i < 4; ++i) {
        const double x = dstNormalized[i][0] * 2.0 - 1.0;
        const double y = (1.0 - dstNormalized[i][1] * 2.0) * asp;
        dstMapped[i][0] = x;
        dstMapped[i][1] = y;
        minX = std::min(minX, x);
        maxX = std::max(maxX, x);
        minY = std::min(minY, y);
        maxY = std::max(maxY, y);
    }
    double hMat[9]{};
    Pino out{};
    if (!SolveHomography(dstMapped, kSrc, hMat)) {
        return out;
    }
    for (int i = 0; i < 9; ++i) out.hom[i] = static_cast<float>(hMat[i]);
    auto bulgeP = [](double b) -> double {
        if (b >= 0.0) return std::min(1.0, b * 0.5) * 4.0;
        return std::max(-0.99, b * 0.5) / std::max(0.01, 1.0 + b * 0.5);
    };
    out.valid = true;
    out.bulgeX = static_cast<float>(bulgeP(static_cast<double>(bulgeX)));
    out.bulgeY = static_cast<float>(bulgeP(static_cast<double>(bulgeY)));
    out.minX = static_cast<float>(minX);
    out.maxX = static_cast<float>(maxX);
    out.minY = static_cast<float>(minY);
    out.maxY = static_cast<float>(maxY);
    out.aspect = static_cast<float>(asp);
    return out;
}

inline void CalcTransformacao(
    int w, int h,
    float scaleX, float scaleY, float shiftX, float shiftY, float zDist,
    float rotateDeg, float swivelDeg, float tiltDeg, float perspectiveAmount,
    float shearX, float shearY, int wrapMenuX, int wrapMenuY,
    float outTr[20]) {
    std::fill(outTr, outTr + 20, 0.0f);
    constexpr float kDeg2Rad = 0.01745329238474369f;
    const float sw = -swivelDeg;
    const float ti = tiltDeg;
    const float stSq = sw * sw + ti * ti;
    if (stSq > 0.0f) {
        const float len = std::sqrt(stSq);
        const float persp = ClampF(perspectiveAmount, 0.25f, 4.0f);
        const float invPersp = 1.0f / persp;
        const float invLen = 1.0f / len;
        const double ang = static_cast<double>(len * kDeg2Rad);
        const float s = static_cast<float>(std::sin(ang));
        const float c = static_cast<float>(std::cos(ang));
        outTr[0] = 1.0f;
        outTr[1] = sw * invLen;
        outTr[2] = ti * invLen;
        outTr[3] = persp * s;
        outTr[4] = c;
        outTr[5] = invPersp * c;
        outTr[6] = c * persp;
        outTr[7] = s;
        outTr[8] = invPersp * s;
        outTr[9] = persp;
    }

    const double dw = static_cast<double>(w);
    const double dh = static_cast<double>(h);
    const double asp = dh / std::max(1.0, dw);
    const double sxN = static_cast<double>(shiftX) * 2.0 - 1.0;
    const double syN = asp - (static_cast<double>(shiftY) * 2.0 * dh / std::max(1.0, dw));
    outTr[10] = static_cast<float>(-sxN);
    outTr[11] = static_cast<float>(-syN);

    if (rotateDeg != 0.0f) {
        const double rad = static_cast<double>(rotateDeg * kDeg2Rad);
        outTr[12] = 1.0f;
        outTr[13] = static_cast<float>(std::sin(rad));
        outTr[14] = static_cast<float>(std::cos(rad));
    }

    auto safeScale = [](double x) -> double {
        return (std::abs(x) < 1e-4) ? (x < 0.0 ? -1e-4 : 1e-4) : x;
    };
    const double z = static_cast<double>(zDist);
    outTr[15] = static_cast<float>(z / safeScale(static_cast<double>(scaleX)));
    outTr[16] = static_cast<float>(z / safeScale(static_cast<double>(scaleY)));
    outTr[17] = static_cast<float>(-static_cast<double>(shearX));
    outTr[18] = static_cast<float>(-static_cast<double>(shearY));
    const int fx = (wrapMenuX == 0) ? 1 : 0;
    const int fy = (wrapMenuY == 0) ? 2 : 0;
    outTr[19] = static_cast<float>(fx + fy);
}

struct RadialParams {
    float centerX = 0.5f;
    float centerY = 0.5f;
    // Vortex (5)
    float vortexStart = -36.0f;
    float vortexSpeed = 0.0f;
    float angleOffset = 0.0f;
    float zDist = 1.0f;
    float innerRadius = 40.32f;
    // FishEye (6)
    float amount = 1.0f;
    float rotate = 0.0f;
    float shiftOrigX = 0.0f;
    float shiftOrigY = 0.0f;
    // Polar (7)
    float angle = 0.0f;
    float angleRepeats = 1.0f;
    float stretchX = 1.0f;
    float stretchY = 1.0f;
    float outerRadius = 806.4f;
    // Magnify (8)
    float magnifyRelX = 1.0f;
    float magnifyRelY = 1.0f;
    float lensRadius = 384.0f;
    float edgeWidth = 0.5f;
    float relHeight = 1.0f;
    float relWidth = 1.0f;
    float edgeShape = 1.0f;
};

struct RadialRes {
    float rad[4]{0.0f, 0.0f, 1.0f, 0.0f};
    float rad2[4]{0.0f, 0.0f, 0.0f, 0.0f};
    float rad3[4]{0.0f, 0.0f, 0.0f, 0.0f};
};

inline RadialRes CalcRadial(int fonte, const RadialParams& p, int w, int h, double timeSec, double escala) {
    RadialRes out{};
    constexpr double kTau = 6.283185307179586;
    const double dw = std::max(1.0, static_cast<double>(w));
    const double dh = std::max(1.0, static_cast<double>(h));
    const double aspect = dh / dw;
    const float cx = static_cast<float>(static_cast<double>(p.centerX) * 2.0 - 1.0);
    const float cy = static_cast<float>(aspect - static_cast<double>(p.centerY) * 2.0 * aspect);
    const double pxScale = escala / (dw * 0.5);

    out.rad[0] = cx;
    out.rad[1] = cy;

    if (fonte == 5) {
        // S_WarpVortex
        out.rad[2] = p.zDist;
        out.rad[3] = static_cast<float>(std::max(0.0, static_cast<double>(p.innerRadius) * pxScale));
        const double startDeg = static_cast<double>(p.vortexStart) + static_cast<double>(p.vortexSpeed) * timeSec;
        out.rad2[0] = static_cast<float>((startDeg / 360.0) * kTau);
        out.rad2[1] = static_cast<float>((static_cast<double>(p.angleOffset) / 360.0) * kTau);
    } else if (fonte == 6) {
        // S_WarpFishEye
        const double amt = static_cast<double>(p.amount);
        const double rotRad = (static_cast<double>(p.rotate) / 360.0) * kTau;
        out.rad[2] = static_cast<float>(static_cast<double>(p.zDist) / (1.0 + std::max(amt, 0.0)));
        out.rad[3] = p.amount;
        out.rad2[0] = static_cast<float>(std::cos(rotRad));
        out.rad2[1] = static_cast<float>(std::sin(rotRad));
        out.rad2[2] = static_cast<float>(-static_cast<double>(p.shiftOrigX) * pxScale);
        out.rad2[3] = static_cast<float>(static_cast<double>(p.shiftOrigY) * pxScale);
    } else if (fonte == 7) {
        // S_WarpPolar
        const double rIn = static_cast<double>(p.innerRadius) * pxScale;
        const double rOut = static_cast<double>(p.outerRadius) * pxScale;
        const double span = rOut - rIn;
        out.rad[2] = static_cast<float>(1.0 / std::max(static_cast<double>(p.stretchX), 0.01));
        out.rad[3] = static_cast<float>(1.0 / std::max(static_cast<double>(p.stretchY), 0.01));
        out.rad2[0] = static_cast<float>(static_cast<double>(p.angle) / 360.0);
        out.rad2[1] = p.angleRepeats;
        out.rad2[2] = static_cast<float>(rIn);
        out.rad2[3] = static_cast<float>((std::abs(span) > 1e-9) ? (1.0 / span) : 1e9);
    } else if (fonte == 8) {
        // S_WarpMagnify
        const double rotRad = (static_cast<double>(p.rotate) / 360.0) * kTau;
        const double lensR = static_cast<double>(p.lensRadius) * pxScale;
        const double ew = static_cast<double>(p.edgeWidth);
        const double edgePx = ew * lensR;
        const double rIn = lensR - edgePx;
        const double edgeDen = std::max(edgePx, 0.001);
        const double amt = static_cast<double>(p.amount);
        out.rad[2] = static_cast<float>(1.0 / std::max(static_cast<double>(p.relWidth), 0.01));
        out.rad[3] = static_cast<float>(1.0 / std::max(static_cast<double>(p.relHeight), 0.01));
        out.rad2[0] = static_cast<float>(std::cos(rotRad));
        out.rad2[1] = static_cast<float>(std::sin(rotRad));
        out.rad2[2] = static_cast<float>(rIn);
        out.rad2[3] = static_cast<float>(1.0 / edgeDen);
        out.rad3[0] = static_cast<float>(amt * static_cast<double>(p.magnifyRelX) - 1.0);
        out.rad3[1] = static_cast<float>(amt * static_cast<double>(p.magnifyRelY) - 1.0);
        out.rad3[2] = p.edgeShape;
    }
    return out;
}

}  // namespace warpbubble

// ============================================================================
// Engine 5: sjpegdamage (ContasDoJpegDamage)
// ============================================================================
namespace jpegdamage {

struct Values {
    float quality = 0.1f;
    int resFactor = 1;
    float resRelX = 1.0f;
    float allFreqScale = 1.0f;
    float xFreqScale = 1.0f;
    float yFreqScale = 1.0f;
    float lowFreqScale = 1.0f;
    float midFreqScale = 1.0f;
    float highFreqScale = 1.0f;
    float affectLuma = 1.0f;
    float affectChroma = 0.5f;
    float errorRate = 0.0f;
    float errBlockDensity = 0.75f;
    float errorAmp = 1.0f;
    float errorCoherence = 1.0f;
    int jitterFrames = 1;
    float randSeed = 0.123f;
    float scaleLights = 1.0f;
    float offsetDarks = 0.0f;
    float saturation = 1.0f;
};

struct Plano {
    int passoX = 1;
    int passoY = 1;
    int larguraReduzida = 1;
    int alturaReduzida = 1;
    int larguraY = 16;
    int alturaY = 16;
    int faixaY0[4]{};
    int faixaH[4]{};
    int faixaT[4]{};
    int32_t divLuma[64]{};
    int32_t divCroma[64]{};
    int32_t qLuma[64]{};
    int32_t qCroma[64]{};
    float saturacao = 1.0f;
    float luzes = 1.0f;
    float escuros = 0.0f;
    bool comErros = false;
    int passoDoContador = 0;
};

struct ChaveDosErros {
    int32_t semente = 0;
    int larguraReduzida = 0;
    int alturaReduzida = 0;
    float densidade = 0.0f;
    float amplitude = 0.0f;
    float taxa = 0.0f;
    float coerencia = 0.0f;

    bool operator==(const ChaveDosErros& o) const {
        return semente == o.semente &&
               larguraReduzida == o.larguraReduzida &&
               alturaReduzida == o.alturaReduzida &&
               densidade == o.densidade &&
               amplitude == o.amplitude &&
               taxa == o.taxa &&
               coerencia == o.coerencia;
    }
};

inline float Q16(float f) {
    return static_cast<float>(static_cast<double>(std::llround(static_cast<double>(f) * 65536.0)) / 65536.0);
}

inline int32_t Trunc(float f) {
    const double d = static_cast<double>(f);
    if (std::abs(d) < 2147483648.0) return static_cast<int32_t>(f);
    return INT32_MIN;
}

inline float Fma(float a, float b, float c) {
    return static_cast<float>(static_cast<double>(a) * static_cast<double>(b) + static_cast<double>(c));
}

inline float Remap(float v, float a, float b, float outA, float outB) {
    const float span = b - a;
    if (span == 0.0f) return outA;
    return Fma(outB - outA, (v - a) / span, outA);
}

inline int64_t Quadro(int64_t timeUs, int64_t framePeriodUs) {
    if (framePeriodUs <= 0) return 0;
    return static_cast<int64_t>(std::llround(static_cast<double>(timeUs) / static_cast<double>(framePeriodUs)));
}

inline int32_t SementeInteira(const Values& v, int64_t quadro) {
    const int64_t q = (v.jitterFrames != 0)
        ? (static_cast<int64_t>(std::floor(static_cast<double>(quadro) / static_cast<double>(v.jitterFrames))) *
           static_cast<int64_t>(v.jitterFrames))
        : 0LL;
    const float seedF = Q16(v.randSeed) + static_cast<float>(q);
    return static_cast<int32_t>(static_cast<uint32_t>(Trunc(seedF * 4096.0f)) * 33333u);
}

inline void TabelaPadrao(int q, const int32_t base[64], int32_t out[64]) {
    const int cq = ClampI(q, 1, 100);
    const int scale = (cq < 50) ? (5000 / cq) : (200 - cq * 2);
    for (int i = 0; i < 64; ++i) {
        out[i] = ClampI((base[i] * scale + 50) / 100, 1, 32767);
    }
}

inline void Divisores(const int32_t qTab[64], int32_t out[64]) {
    static constexpr int32_t kAanScales[64] = {
        16384, 22725, 21407, 19266, 16384, 12873, 8867, 4520,
        22725, 31521, 29692, 26722, 22725, 17855, 12299, 6270,
        21407, 29692, 27969, 25172, 21407, 16819, 11585, 5906,
        19266, 26722, 25172, 22654, 19266, 15137, 10426, 5315,
        16384, 22725, 21407, 19266, 16384, 12873, 8867, 4520,
        12873, 17855, 16819, 15137, 12873, 10114, 6967, 3552,
        8867, 12299, 11585, 10426, 8867, 6967, 4799, 2446,
        4520, 6270, 5906, 5315, 4520, 3552, 2446, 1247
    };
    for (int i = 0; i < 64; ++i) {
        out[i] = (qTab[i] * kAanScales[i] + 1024) >> 11;
    }
}

inline void TabelaTrocada(
    const int32_t stdTab[64], float low, float mid, float high,
    float xScale, float yScale, float affect, int32_t out[64]) {
    out[0] = stdTab[0];
    for (int i = 1; i < 64; ++i) {
        const int u = i & 7;
        const int v = i >> 3;
        const int m = std::max(u, v);
        float fx = 1.0f;
        if (u > 0) {
            fx = (xScale > 1.0f)
                ? Fma(xScale - 1.0f, static_cast<float>(std::max(u - v, 0)) / static_cast<float>(u), 1.0f)
                : xScale;
        }
        float fy = 1.0f;
        if (v > 0) {
            fy = (yScale > 1.0f)
                ? Fma(yScale - 1.0f, static_cast<float>(std::max(v - u, 0)) / static_cast<float>(v), 1.0f)
                : yScale;
        }
        const float ff = (m < 4)
            ? Remap(static_cast<float>(ClampI(m, 1, 3)), 1.0f, 3.0f, low, mid)
            : Remap(static_cast<float>(ClampI(m, 4, 6)), 4.0f, 6.0f, mid, high);
        const float scaled = Fma(fx * fy * ff - 1.0f, affect, 1.0f);
        out[i] = std::max(0, Trunc(static_cast<float>(stdTab[i]) * scaled)) & 0xffff;
    }
}

inline Plano CalcPlano(const Values& vIn, int w, int h) {
    Values v = vIn;
    v.quality = Q16(v.quality);
    v.resRelX = Q16(v.resRelX);
    v.allFreqScale = Q16(v.allFreqScale);
    v.xFreqScale = Q16(v.xFreqScale);
    v.yFreqScale = Q16(v.yFreqScale);
    v.lowFreqScale = Q16(v.lowFreqScale);
    v.midFreqScale = Q16(v.midFreqScale);
    v.highFreqScale = Q16(v.highFreqScale);
    v.affectLuma = Q16(v.affectLuma);
    v.affectChroma = Q16(v.affectChroma);
    v.errorRate = Q16(v.errorRate);
    v.errBlockDensity = Q16(v.errBlockDensity);
    v.errorAmp = Q16(v.errorAmp);
    v.errorCoherence = Q16(v.errorCoherence);
    v.randSeed = Q16(v.randSeed);
    v.scaleLights = Q16(v.scaleLights);
    v.offsetDarks = Q16(v.offsetDarks);
    v.saturation = Q16(v.saturation);

    static constexpr int32_t kStdLum[64] = {
        16, 11, 10, 16, 24, 40, 51, 61,
        12, 12, 14, 19, 26, 58, 60, 55,
        14, 13, 16, 24, 40, 57, 69, 56,
        14, 17, 22, 29, 51, 87, 80, 62,
        18, 22, 37, 56, 68, 109, 103, 77,
        24, 35, 55, 64, 81, 104, 113, 92,
        49, 64, 78, 87, 103, 121, 120, 101,
        72, 92, 95, 98, 112, 100, 103, 99
    };
    static constexpr int32_t kStdCro[64] = {
        17, 18, 24, 47, 99, 99, 99, 99,
        18, 21, 26, 66, 99, 99, 99, 99,
        24, 26, 56, 99, 99, 99, 99, 99,
        47, 66, 99, 99, 99, 99, 99, 99,
        99, 99, 99, 99, 99, 99, 99, 99,
        99, 99, 99, 99, 99, 99, 99, 99,
        99, 99, 99, 99, 99, 99, 99, 99,
        99, 99, 99, 99, 99, 99, 99, 99
    };

    Plano p{};
    p.passoX = std::max(1, Trunc(static_cast<float>(v.resFactor) * v.resRelX));
    p.passoY = std::max(1, v.resFactor);
    p.larguraReduzida = std::max(1, (w + p.passoX - 1) / p.passoX);
    p.alturaReduzida = std::max(1, (h + p.passoY - 1) / p.passoY);
    const int qInt = ClampI(static_cast<int>(static_cast<double>(v.quality) * 100.0 + 0.5), 0, 100);

    int32_t stdLum[64]{}, stdCro[64]{};
    TabelaPadrao(qInt, kStdLum, stdLum);
    TabelaPadrao(qInt, kStdCro, stdCro);

    const int bandH = ((p.alturaReduzida + 15) / 4) & -8;
    int yAccum = 0;
    for (int i = 0; i < 4; ++i) {
        p.faixaY0[i] = i * bandH;
        const int hCur = (i < 3) ? bandH : std::max(0, p.alturaReduzida - bandH * 3);
        p.faixaH[i] = hCur;
        p.faixaT[i] = yAccum;
        yAccum += ((hCur + 15) / 16) * 16;
    }

    p.alturaY = yAccum;
    p.larguraY = ((p.larguraReduzida + 15) / 16) * 16;

    const float sl = v.scaleLights;
    if (sl == 0.0f) {
        p.luzes = 0.0f;
    } else {
        const float sgn = (sl > 0.0f) ? 1.0f : -1.0f;
        p.luzes = sgn * std::max(0.0f, std::abs(sl) - v.offsetDarks);
    }
    p.escuros = v.offsetDarks;
    p.saturacao = v.saturation;

    Divisores(stdLum, p.divLuma);
    Divisores(stdCro, p.divCroma);
    const float low = v.lowFreqScale * v.allFreqScale;
    const float mid = v.midFreqScale * v.allFreqScale;
    const float high = v.highFreqScale * v.allFreqScale;
    TabelaTrocada(stdLum, low, mid, high, v.xFreqScale, v.yFreqScale, v.affectLuma, p.qLuma);
    TabelaTrocada(stdCro, low, mid, high, v.xFreqScale, v.yFreqScale, v.affectChroma, p.qCroma);

    p.passoDoContador = (bandH * p.larguraReduzida) >> 6;
    const int32_t coh = Trunc(static_cast<float>(static_cast<double>(v.errorCoherence * 0.0f) + 1.0));
    (void)coh;
    const double cohD = std::max(1.0, 0.5);
    const double dens2 = static_cast<double>(v.errBlockDensity) /
        (static_cast<double>(static_cast<float>(cohD)) * std::max(0.001, 1.0 - static_cast<double>(v.errBlockDensity)) + 1.0);
    p.comErros = (v.errorRate > 0.0f) && (static_cast<float>(dens2) > 0.0f) && (v.errorAmp * 1000.0f > 0.0f);
    return p;
}

inline ChaveDosErros CalcChaveDosErros(const Values& v, const Plano& p, int64_t quadro) {
    ChaveDosErros k{};
    k.semente = SementeInteira(v, quadro);
    k.larguraReduzida = p.larguraReduzida;
    k.alturaReduzida = p.alturaReduzida;
    k.densidade = Q16(v.errBlockDensity);
    k.amplitude = Q16(v.errorAmp);
    k.taxa = Q16(v.errorRate);
    k.coerencia = Q16(v.errorCoherence);
    return k;
}

inline int32_t Hash4(int32_t s, const uint32_t hash[256]) {
    uint32_t x = static_cast<uint32_t>(s);
    for (int i = 0; i < 4; ++i) {
        x = (x >> 8) + hash[x & 255u];
    }
    return static_cast<int32_t>(x);
}

inline void GerarErros(
    const Values& vIn,
    const Plano& p,
    int64_t quadro,
    const uint32_t hash[256],
    std::vector<int32_t>& outLuma,
    std::vector<int32_t>& outCroma) {
    const int cw = p.larguraY / 2;
    const size_t lumaCnt = static_cast<size_t>(p.larguraY) * static_cast<size_t>(p.alturaY);
    const size_t cromaCnt = static_cast<size_t>(cw) * static_cast<size_t>(p.alturaY / 2) * 2u;
    outLuma.assign(lumaCnt, 0);
    outCroma.assign(cromaCnt, 0);
    if (!p.comErros) return;

    const float dens = Q16(vIn.errBlockDensity);
    const float amp = Q16(vIn.errorAmp) * 1000.0f;
    const float taxa = Q16(vIn.errorRate);
    const float cohParam = Q16(vIn.errorCoherence);
    const int32_t seed = SementeInteira(vIn, quadro);
    const double lr = static_cast<double>(p.larguraReduzida);
    const double baseCohD = static_cast<double>(cohParam) * lr * 0.5 + 1.0;
    const int32_t coh = (std::abs(baseCohD) < 2147483648.0) ? static_cast<int32_t>(baseCohD) : INT32_MIN;
    const float halfCoh = static_cast<float>(std::max(1.0, static_cast<double>(coh) * 0.5));
    const double dens2D = static_cast<double>(dens) /
        (static_cast<double>(halfCoh) * std::max(0.001, 1.0 - static_cast<double>(dens)) + 1.0);
    const float dens2 = static_cast<float>(dens2D);
    if (!(dens2 > 0.0f && amp > 0.0f && taxa > 0.0f)) return;

    for (int band = 0; band < 4; ++band) {
        const int fh = p.faixaH[band];
        if (fh <= 0) continue;
        const int fy0 = p.faixaT[band];
        int contador = p.passoDoContador * band;
        int corrida = 0;

        const int bw8 = (p.larguraReduzida + 7) / 8;
        const int bh8 = (fh + 7) / 8;
        const int mw = (p.larguraReduzida + 15) / 16;
        const int mh = (fh + 15) / 16;
        int remX = bw8 % 2;
        if (remX == 0) remX = 2;
        int remY = bh8 % 2;
        if (remY == 0) remY = 2;

        auto stepErrors = [&](auto&& onCoeff) {
            const int curIdx = contador++;
            int32_t r = seed + curIdx;
            if (corrida == 0) {
                r = Hash4(r, hash);
                const float dUse = (curIdx == 0) ? dens : dens2;
                const double u = static_cast<double>(r & 1073741823) * 9.313225746154785e-10;
                if (!(static_cast<double>(dUse) > u)) return;
                const int cUse = (curIdx == 0) ? std::max(1, static_cast<int>(static_cast<double>(coh) * 0.5)) : coh;
                r = Hash4(r, hash);
                corrida = static_cast<int>(static_cast<double>(static_cast<float>(cUse)) * 9.313225746154785e-10 *
                                           static_cast<double>(r & 1073741823)) + 1;
            }
            --corrida;
            r = Hash4(r, hash);
            const int baseCnt = Trunc(taxa);
            const double uTaxa = static_cast<double>(r & 1073741823) * 9.313225746154785e-10;
            const int nErrs = (static_cast<double>(taxa - static_cast<float>(baseCnt)) > uTaxa) ? (baseCnt + 1) : baseCnt;
            for (int k = 0; k < nErrs; ++k) {
                r = Hash4(r, hash);
                const int cIdx = r & 63;
                const int cx = r & 7;
                const int cy = cIdx >> 3;
                const int coordMax = std::max(cx, cy);
                const int ampMax = static_cast<int>((1.0 - static_cast<double>(coordMax) * 0.1142857142857143) *
                                                    static_cast<double>(amp));
                r = Hash4(r, hash);
                const double uVal = static_cast<double>(r & 1073741823) * 9.313225746154785e-10;
                const int32_t delta = static_cast<int32_t>(uVal * static_cast<double>(ampMax * 2 + 1)) - ampMax;
                onCoeff(cx, cy, delta);
            }
        };

        for (int my = 0; my < mh; ++my) {
            for (int mx = 0; mx < mw; ++mx) {
                const int subW = (mx < mw - 1) ? 2 : remX;
                for (int sy = 0; sy < 2; ++sy) {
                    if (my < mh - 1 || sy < remY) {
                        for (int sx = 0; sx < subW; ++sx) {
                            const int bx = mx * 2 + sx;
                            const int by = my * 2 + sy;
                            stepErrors([&](int cx, int cy, int32_t delta) {
                                const size_t idx = static_cast<size_t>((by * 8 + fy0 + cy) * p.larguraY + bx * 8 + cx);
                                if (idx < outLuma.size()) outLuma[idx] += delta;
                            });
                        }
                    }
                }
                for (int ch = 0; ch < 2; ++ch) {
                    stepErrors([&](int cx, int cy, int32_t delta) {
                        const size_t idx = static_cast<size_t>(((my * 8 + (fy0 / 2) + cy) * cw + mx * 8 + cx) * 2 + ch);
                        if (idx < outCroma.size()) outCroma[idx] += delta;
                    });
                }
            }
        }
    }
}

}  // namespace jpegdamage

namespace rsmb {

struct LevelSize {
    int w = 0;
    int h = 0;
};

struct NivelInicial {
    int nivel = 0;
    float fator = 0.0f;
};

// Mirrors RsmbDoEfeito.tamanhos(w, h, passo): builds pyramid level resolutions down to >= 3x3.
inline std::vector<LevelSize> Tamanhos(int w, int h, int passo = 1) {
    int cw = w;
    int ch = h;
    for (int i = 0; i < passo; ++i) {
        cw /= 2;
        ch /= 2;
    }
    std::vector<LevelSize> out;
    out.push_back({std::max(1, cw), std::max(1, ch)});
    cw /= 2;
    ch /= 2;
    while (cw >= 3 && ch >= 3) {
        out.push_back({cw, ch});
        cw /= 2;
        ch /= 2;
    }
    return out;
}

// Mirrors RsmbDoEfeito.nivelInicial(numNiveis, sensibilidade): maps Motion Sensitivity [0..100] to start pyramid level & scale.
inline NivelInicial CalcNivelInicial(int numNiveis, float sensibilidade) {
    const float s = sensibilidade / 100.0f;
    if (s <= 0.0f || numNiveis <= 0) {
        return {0, 0.0f};
    }
    const double s2 = std::pow(static_cast<double>(s), 2.0);
    const float v = static_cast<float>(std::log(s2) / std::log(2.0)) + static_cast<float>(numNiveis);
    if (v < 0.0f) {
        return {0, 0.0f};
    }
    if (v >= static_cast<float>(numNiveis)) {
        return {numNiveis - 1, 1.0f};
    }
    const int lv = static_cast<int>(std::floor(static_cast<double>(v)));
    return {lv, v - static_cast<float>(lv)};
}

// Mirrors RsmbDoEfeito.pesosGauss(raio): 1D normalized Gaussian weights 2^(-i^2 / (raio/3)^2) for i = 0..raio.
inline std::array<float, 8> PesosGauss(int raio) {
    std::array<float, 8> w{};
    const float sigma = static_cast<float>(raio) / 3.0f;
    const float sigma2 = sigma * sigma;
    float halfSum = 0.0f;
    const int r = ClampI(raio, 0, 7);
    for (int i = 0; i <= r; ++i) {
        const double val = std::pow(2.0, -static_cast<double>(i * i) / static_cast<double>(sigma2));
        w[static_cast<size_t>(i)] = static_cast<float>(val);
        halfSum += w[static_cast<size_t>(i)];
    }
    const float total = halfSum * 2.0f - w[0];
    if (total > 0.0f) {
        for (int i = 0; i <= r; ++i) {
            w[static_cast<size_t>(i)] /= total;
        }
    }
    return w;
}

}  // namespace rsmb

// ============================================================================
// glowae (Glow AE, 2nd-order Deriche IR_GaussianBlur coefficients & pad)
// Mirrors Lpf5 / Lof5
// ============================================================================
namespace glowae {

struct DericheCoefs {
    float a0 = 0.0f;
    float a1 = 0.0f;
    float a2 = 0.0f;
    float a3 = 0.0f;
    float b1 = 0.0f;
    float b2 = 0.0f;
};

inline DericheCoefs CalcDericheCoefs(float sigma) {
    DericheCoefs c{};
    if (sigma <= 0.0f) return c;
    const double d = static_cast<double>(sigma);
    const double w = 0.8448 / d;
    const double e1 = std::exp(-1.26 / d);
    const double e2 = std::exp(-2.52 / d);
    const double cw = std::cos(w);
    const double sw = std::sin(w);
    const float db = static_cast<float>(1.0 - 2.0 * cw * e1 + e2);
    const double t1 = ((1.0 - cw * e1) / static_cast<double>(db)) * 0.9629;
    const double t2 = ((sw * e1) / static_cast<double>(db)) * 1.942;
    const float norm = static_cast<float>(2.0 * (t2 + t1) - 0.9629);
    const float k = 1.0f / norm;
    c.a0 = 0.9629f * k;
    const float c1 = 1.942f * k;
    c.a1 = static_cast<float>((sw * static_cast<double>(c1) - cw * static_cast<double>(c.a0)) * e1);
    c.b2 = static_cast<float>(e2);
    c.b1 = static_cast<float>(-2.0 * e1 * cw);
    c.a2 = c.a1 - c.b1 * c.a0;
    c.a3 = -c.b2 * c.a0;
    return c;
}

inline int CalcPad(float radiusScaled) {
    if (radiusScaled <= 0.0f) return 0;
    return static_cast<int>(std::ceil(static_cast<double>(radiusScaled))) + 2;
}

}  // namespace glowae

// ============================================================================
// sultraglow (Sapphire S_UltraGlow plan & AfterGlow math)
// Mirrors PasseDoSUltraGlow (Lq09 / Ldb9 / Lcb9)
// ============================================================================
namespace sultraglow {

struct AfterGlowPass {
    float wx[3]{};
    float wy[3]{};
    float mul[3]{};
};

struct Plan {
    float limiar[3]{};
    float primaryX[3]{};
    float primaryY[3]{};
    float mulMain[3]{};
    bool hasBias = false;
    bool negBias = false;
    float biasScale = 1.0f;
    float biasOffset = 0.0f;
    float biasWidth = 0.0f;
    std::vector<AfterGlowPass> afterGlows;
};

inline Plan CalcPlan(
    int baseW,
    double pixelScale,
    double brightness,
    const double colorRgb[3],
    double threshold,
    const double addRgb[3],
    double glowWidth,
    double glowFalloff,
    double glowBias,
    double widthX,
    double widthY,
    const double widthRgb[3],
    double afterGlowWidth,
    const double afterGlowRgb[3],
    double afterGlowStretchX,
    double afterGlowStretchY,
    double horizStreaks,
    double vertStreaks) {
    Plan p{};
    const double ps = (pixelScale > 0.0) ? pixelScale : 1.0;
    const double wCanvas = static_cast<double>(baseW);
    const double wOrig8 = (wCanvas / ps) * 0.125;
    const double wBuf8 = wCanvas * 0.125;

    const double mainW = glowWidth * ps;
    const double falloffDiv = std::pow(10.0, glowFalloff);

    const double biasNorm = glowBias / 120.0;
    const double bScale = std::min(std::abs(biasNorm) * 200.0 + 1.0, 300.0);
    const double bOff = -(bScale - 1.0) * 0.02;
    p.hasBias = (biasNorm != 0.0);
    p.negBias = (biasNorm <= 0.0);
    p.biasScale = static_cast<float>(bScale);
    p.biasOffset = static_cast<float>(p.negBias ? (1.0 - bOff) : bOff);
    p.biasWidth = static_cast<float>(std::abs(biasNorm) * 0.125 * wCanvas);

    for (int i = 0; i < 3; ++i) {
        p.limiar[i] = static_cast<float>(std::floor(addRgb[i] * 255.0 + 0.5) / 255.0 + threshold);
        p.primaryX[i] = static_cast<float>((mainW * widthX * widthRgb[i]) / falloffDiv);
        p.primaryY[i] = static_cast<float>((mainW * widthY * widthRgb[i]) / falloffDiv);
        p.mulMain[i] = static_cast<float>(colorRgb[i] * brightness);
    }

    const double agNorm = (wOrig8 > 0.0) ? (afterGlowWidth / wOrig8) : 0.0;
    const double halfBright = brightness * 0.5;
    struct RawAg {
        double weight;
        double kx;
        double ky;
        double scale;
        double amp;
    };
    const RawAg items[4] = {
        {agNorm, 1.0 + afterGlowStretchX, 1.0 + afterGlowStretchY, 0.69,
         halfBright * (1.4 + afterGlowStretchX + afterGlowStretchY)},
        {0.5 * agNorm * agNorm, 1.0 + 2.0 * afterGlowStretchX, 1.0 + 2.0 * afterGlowStretchY, 3.0,
         halfBright * (2.4 + 2.0 * afterGlowStretchX + 2.0 * afterGlowStretchY)},
        {vertStreaks, 0.089, 3.182, 0.44, halfBright * 0.714},
        {horizStreaks, 3.058, 0.09, 0.44, halfBright * 0.714},
    };
    for (const RawAg& it : items) {
        if (it.weight == 0.0) continue;
        AfterGlowPass ag{};
        const double baseLen = it.scale * it.weight * wBuf8;
        const float wx = static_cast<float>(baseLen * it.kx);
        const float wy = static_cast<float>(baseLen * it.ky);
        const float mulScale = static_cast<float>(it.amp * it.weight);
        for (int c = 0; c < 3; ++c) {
            ag.wx[c] = wx;
            ag.wy[c] = wy;
            ag.mul[c] = mulScale * static_cast<float>(afterGlowRgb[c]);
        }
        p.afterGlows.push_back(ag);
    }
    return p;
}

}  // namespace sultraglow

// ============================================================================
// tracery (DRAGOY Tracery grid run-length union-find, connections & tiling)
// Mirrors DeteccaoDoTracery & BlocosDoTracery
// ============================================================================
namespace tracery {

inline int PassoDaQualidade(int q) {
    switch (q) {
        case 1: return 2;
        case 2: return 4;
        case 3: return 8;
        case 4: return 16;
        case 5: return 32;
        default: return 64;
    }
}

inline int PontosDaGrade(int dim, int meio) {
    if (dim < 1 || meio < 1) return 0;
    return (dim - 1) / meio + 1;
}

inline int ProximoBit(const uint8_t* bytes, int rowByteOff, int x, int w, bool wanted) {
    while (x < w) {
        uint8_t b = bytes[rowByteOff + (x >> 3)];
        if (!wanted) b = static_cast<uint8_t>(~b);
        const unsigned int shifted = static_cast<unsigned int>(b) >> (x & 7);
        if (shifted != 0u) {
            const int tz = __builtin_ctz(shifted);
            return std::min(w, x + tz);
        }
        x = (x & ~7) + 8;
    }
    return w;
}

inline std::vector<float> CaixasDaGrade(
    const uint8_t* rgbaBytes,
    int gradeW,
    int gradeH,
    int cw,
    int ch,
    int meio) {
    std::vector<float> boxes;
    if (!rgbaBytes || gradeW < 1 || gradeH < 1 || meio < 2 || (meio & 1) != 0) {
        return boxes;
    }
    const int passoPx = meio / 2;
    const int cols32 = (gradeW + 31) / 32;
    const int rowStride = cols32 * 4;

    struct Trechos {
        std::vector<int> linha;
        std::vector<int> a;
        std::vector<int> b;
        std::vector<int> pai;
        int raiz(int x) {
            int r = x;
            while (pai[static_cast<size_t>(r)] != r) r = pai[static_cast<size_t>(r)];
            int cur = x;
            while (cur != r) {
                int p = pai[static_cast<size_t>(cur)];
                pai[static_cast<size_t>(cur)] = r;
                cur = p;
            }
            return r;
        }
        void unir(int u, int v) {
            const int ru = raiz(u);
            const int rv = raiz(v);
            if (ru != rv) pai[static_cast<size_t>(rv)] = ru;
        }
    } tr;

    int prevRowStart = 0;
    int prevRowEnd = 0;
    for (int y = 0; y < gradeH; ++y) {
        const int curRowStart = static_cast<int>(tr.a.size());
        const int byteOff = y * rowStride;
        int x = ProximoBit(rgbaBytes, byteOff, 0, gradeW, true);
        int pIdx = prevRowStart;
        while (x < gradeW) {
            const int endTrue = ProximoBit(rgbaBytes, byteOff, x + 1, gradeW, false);
            const int runEnd = endTrue - 1;
            const int id = static_cast<int>(tr.a.size());
            tr.linha.push_back(y);
            tr.a.push_back(x);
            tr.b.push_back(runEnd);
            tr.pai.push_back(id);
            while (pIdx < prevRowEnd && tr.b[static_cast<size_t>(pIdx)] < x - 1) {
                ++pIdx;
            }
            for (int k = pIdx; k < prevRowEnd && tr.a[static_cast<size_t>(k)] <= runEnd + 1; ++k) {
                tr.unir(id, k);
            }
            x = ProximoBit(rgbaBytes, byteOff, endTrue + 1, gradeW, true);
        }
        prevRowStart = curRowStart;
        prevRowEnd = static_cast<int>(tr.a.size());
    }

    const int n = static_cast<int>(tr.a.size());
    if (n == 0) return boxes;
    std::vector<int> minX(static_cast<size_t>(n), INT32_MAX);
    std::vector<int> maxX(static_cast<size_t>(n), -1);
    std::vector<int> minY(static_cast<size_t>(n), INT32_MAX);
    std::vector<int> maxY(static_cast<size_t>(n), -1);
    constexpr int64_t kInf = INT64_MAX;
    std::vector<int64_t> firstKey(static_cast<size_t>(n), kInf);

    for (int i = 0; i < n; ++i) {
        const int r = tr.raiz(i);
        const size_t ri = static_cast<size_t>(r);
        const size_t ii = static_cast<size_t>(i);
        const int y = tr.linha[ii];
        const int ra = tr.a[ii];
        const int rb = tr.b[ii];
        minX[ri] = std::min(minX[ri], ra);
        maxX[ri] = std::max(maxX[ri], rb);
        minY[ri] = std::min(minY[ri], y);
        maxY[ri] = std::max(maxY[ri], y);
        if ((y & 1) == 0) {
            const int aligned = ra + (ra & 1);
            if (aligned <= rb) {
                const int64_t key = static_cast<int64_t>(y) * static_cast<int64_t>(gradeW) +
                                    static_cast<int64_t>(aligned);
                if (key < firstKey[ri]) firstKey[ri] = key;
            }
        }
    }

    std::vector<uint64_t> packed;
    packed.reserve(static_cast<size_t>(n));
    for (int i = 0; i < n; ++i) {
        if (tr.raiz(i) == i && firstKey[static_cast<size_t>(i)] != kInf) {
            packed.push_back(
                (static_cast<uint64_t>(firstKey[static_cast<size_t>(i)]) << 32) |
                static_cast<uint32_t>(i));
        }
    }
    if (packed.size() > 1) {
        std::sort(packed.begin(), packed.end());
    }
    const int count = std::min(static_cast<int>(packed.size()), 512);
    boxes.resize(static_cast<size_t>(count) * 4u);
    const float fcw = static_cast<float>(cw);
    const float fch = static_cast<float>(ch);
    constexpr float kFolga = 0.005f;
    for (int i = 0; i < count; ++i) {
        const size_t idx = static_cast<size_t>(packed[static_cast<size_t>(i)] & 0xffffffffull);
        const size_t o = static_cast<size_t>(i) * 4u;
        boxes[o + 0] = std::max(0.0f, (static_cast<float>(minX[idx] * passoPx) + 0.5f) / fcw - kFolga);
        boxes[o + 1] = std::max(0.0f, (static_cast<float>(minY[idx] * passoPx) + 0.5f) / fch - kFolga);
        boxes[o + 2] = std::min(1.0f, (static_cast<float>(maxX[idx] * passoPx) + 0.5f) / fcw + kFolga);
        boxes[o + 3] = std::min(1.0f, (static_cast<float>(maxY[idx] * passoPx) + 0.5f) / fch + kFolga);
    }
    return boxes;
}

inline std::vector<int32_t> Ligacoes(int tipo, const std::vector<float>& caixas, float cw, float ch) {
    std::vector<int32_t> out;
    const int n = std::min(static_cast<int>(caixas.size() / 4u), 512);
    if (n <= 1) return out;
    if (tipo == 0) {
        const int lim = std::min(n - 1, 511);
        for (int i = 0; i < lim; ++i) {
            out.push_back(i);
            out.push_back(i + 1);
        }
        if (n >= 3) {
            out.push_back(lim);
            out.push_back(0);
        }
    } else if (tipo == 1) {
        for (int i = 1; i < n; ++i) {
            out.push_back(0);
            out.push_back(i);
        }
    } else if (tipo == 2) {
        for (int i = 0; i < n; ++i) {
            for (int j = i + 1; j < n; ++j) {
                out.push_back(i);
                out.push_back(j);
            }
        }
    } else if (tipo == 3) {
        const int m = std::min(n, 64);
        std::vector<float> cx(static_cast<size_t>(m));
        std::vector<float> cy(static_cast<size_t>(m));
        for (int i = 0; i < m; ++i) {
            const size_t o = static_cast<size_t>(i) * 4u;
            cx[static_cast<size_t>(i)] = (caixas[o + 0] + caixas[o + 2]) * 0.5f * cw;
            cy[static_cast<size_t>(i)] = (caixas[o + 1] + caixas[o + 3]) * 0.5f * ch;
        }
        std::vector<uint8_t> vis(static_cast<size_t>(m), 0u);
        vis[0] = 1u;
        for (int step = 1; step < m; ++step) {
            int bestU = -1;
            int bestV = -1;
            float bestD = 1e10f;
            for (int u = 0; u < m; ++u) {
                if (!vis[static_cast<size_t>(u)]) continue;
                for (int v = 0; v < m; ++v) {
                    if (vis[static_cast<size_t>(v)] || u == v) continue;
                    const float dx = cx[static_cast<size_t>(u)] - cx[static_cast<size_t>(v)];
                    const float dy = cy[static_cast<size_t>(u)] - cy[static_cast<size_t>(v)];
                    const float d = std::sqrt(dx * dx + dy * dy);
                    if (d < bestD) {
                        bestD = d;
                        bestU = u;
                        bestV = v;
                    }
                }
            }
            if (bestV >= 0) {
                vis[static_cast<size_t>(bestV)] = 1u;
                out.push_back(bestU);
                out.push_back(bestV);
            }
        }
    }
    return out;
}

struct TraceryMedidas {
    bool caixas = false;
    bool texto = false;
    float escalaDoTexto = 7.0f;
    float alturaDoTexto = -0.032f;
    float espessuraDaBorda = 2.0f;
    bool marcadores = false;
    float tamanhoDoMarcador = 5.0f;
    float tracoDoMarcador = 1.0f;
    bool linhas = false;
    float espessuraDaLinha = 1.0f;
    float curvatura = 0.5f;
    bool setas = false;
    float tamanhoDaSeta = 15.0f;
    float anguloDaSeta = 0.5f;
    float posicaoDaSeta = 0.5f;
};

struct TraceryListas {
    int nx = 1;
    int ny = 1;
    int lado = 32;
    std::vector<uint32_t> cabecalho;
    std::vector<uint32_t> indices;
};

inline TraceryListas CalcBlocos(
    const std::vector<float>& caixas,
    const std::vector<int32_t>& ligacoes,
    int cw,
    int ch,
    const TraceryMedidas& m) {
    constexpr int kLado = 32;
    constexpr int kMaxIndices = 0x400000;
    const int nBoxes = std::min(static_cast<int>(caixas.size() / 4u), 512);
    const int nLigs = static_cast<int>(ligacoes.size() / 2u);
    const int nx = std::max(1, (cw + kLado - 1) / kLado);
    const int ny = std::max(1, (ch + kLado - 1) / kLado);
    const int nBlocos = nx * ny;

    auto umBloco = [&]() -> TraceryListas {
        TraceryListas out;
        out.nx = 1;
        out.ny = 1;
        out.lado = std::max(cw, ch);
        out.cabecalho = {0u, static_cast<uint32_t>(nBoxes), static_cast<uint32_t>(nBoxes), static_cast<uint32_t>(nLigs)};
        out.indices.reserve(static_cast<size_t>(nBoxes + nLigs));
        for (int i = 0; i < nBoxes; ++i) out.indices.push_back(static_cast<uint32_t>(i));
        for (int i = 0; i < nLigs; ++i) out.indices.push_back(static_cast<uint32_t>(i));
        return out;
    };

    if (nBoxes == 0 && nLigs == 0) {
        TraceryListas empty;
        empty.nx = nx;
        empty.ny = ny;
        empty.lado = kLado;
        empty.cabecalho.assign(static_cast<size_t>(nBlocos) * 4u, 0u);
        return empty;
    }

    std::vector<std::vector<int>> blocoBoxes(static_cast<size_t>(nBlocos));
    std::vector<std::vector<int>> blocoLigs(static_cast<size_t>(nBlocos));
    std::vector<int> stamp(static_cast<size_t>(nBlocos), -1);

    const double dcw = static_cast<double>(cw);
    const double dch = static_cast<double>(ch);
    double boxPadL = 0.0, boxPadT = 0.0, boxPadR = 0.0, boxPadB = 0.0;
    if (m.caixas) {
        const double b = std::abs(static_cast<double>(m.espessuraDaBorda)) + 0.5;
        boxPadL = std::max(boxPadL, b);
        boxPadT = std::max(boxPadT, b);
        boxPadR = std::max(boxPadR, b);
        boxPadB = std::max(boxPadB, b);
    }
    if (m.marcadores) {
        const double mr = std::abs(static_cast<double>(m.tamanhoDoMarcador)) * 2.0 +
                          std::abs(static_cast<double>(m.tracoDoMarcador)) + 0.5;
        boxPadL = std::max(boxPadL, mr);
        boxPadT = std::max(boxPadT, mr);
        boxPadR = std::max(boxPadR, mr);
        boxPadB = std::max(boxPadB, mr);
    }
    if (m.texto) {
        const double ts = static_cast<double>(m.escalaDoTexto);
        const double gw = 4.0 * 0.65 * ts;
        const double gh = ts;
        const double top = -static_cast<double>(m.alturaDoTexto) * dch;
        boxPadR = std::max(boxPadR, gw + 4.0);
        boxPadT = std::max(boxPadT, std::max(0.0, top) + gh + 4.0);
        boxPadB = std::max(boxPadB, std::max(0.0, -top) + gh + 4.0);
    }

    int totalEntries = 0;
    auto markRange = [&](int gx0, int gy0, int gx1, int gy1, int id, bool isLine, int stampTag) {
        for (int by = gy0; by <= gy1; ++by) {
            for (int bx = gx0; bx <= gx1; ++bx) {
                const size_t bi = static_cast<size_t>(by * nx + bx);
                if (stamp[bi] == stampTag) continue;
                stamp[bi] = stampTag;
                if (isLine) blocoLigs[bi].push_back(id);
                else blocoBoxes[bi].push_back(id);
                ++totalEntries;
            }
        }
    };

    for (int i = 0; i < nBoxes; ++i) {
        const size_t o = static_cast<size_t>(i) * 4u;
        const double x0 = static_cast<double>(caixas[o + 0]) * dcw - boxPadL;
        const double y0 = static_cast<double>(caixas[o + 1]) * dch - boxPadT;
        const double x1 = static_cast<double>(caixas[o + 2]) * dcw + boxPadR;
        const double y1 = static_cast<double>(caixas[o + 3]) * dch + boxPadB;
        const int gx0 = ClampI(static_cast<int>(std::floor((x0 - 2.0) / kLado)), 0, nx - 1);
        const int gy0 = ClampI(static_cast<int>(std::floor((y0 - 2.0) / kLado)), 0, ny - 1);
        const int gx1 = ClampI(static_cast<int>(std::floor((x1 + 2.0) / kLado)), 0, nx - 1);
        const int gy1 = ClampI(static_cast<int>(std::floor((y1 + 2.0) / kLado)), 0, ny - 1);
        markRange(gx0, gy0, gx1, gy1, i, false, i);
        if (totalEntries > kMaxIndices) return umBloco();
    }

    if (m.linhas && nLigs > 0) {
        const double padL = std::abs(static_cast<double>(m.espessuraDaLinha)) + 0.5;
        const double arrowPad = m.setas ? (std::abs(static_cast<double>(m.tamanhoDaSeta)) + padL + 4.0) : 0.0;
        for (int i = 0; i < nLigs; ++i) {
            const int aIdx = ligacoes[static_cast<size_t>(i * 2)];
            const int bIdx = ligacoes[static_cast<size_t>(i * 2 + 1)];
            if (aIdx < 0 || aIdx >= nBoxes || bIdx < 0 || bIdx >= nBoxes) continue;
            const size_t ao = static_cast<size_t>(aIdx) * 4u;
            const size_t bo = static_cast<size_t>(bIdx) * 4u;
            const double ax = (static_cast<double>(caixas[ao + 0]) + static_cast<double>(caixas[ao + 2])) * 0.5 * dcw;
            const double ay = (static_cast<double>(caixas[ao + 1]) + static_cast<double>(caixas[ao + 3])) * 0.5 * dch;
            const double bx = (static_cast<double>(caixas[bo + 0]) + static_cast<double>(caixas[bo + 2])) * 0.5 * dcw;
            const double by = (static_cast<double>(caixas[bo + 1]) + static_cast<double>(caixas[bo + 3])) * 0.5 * dch;
            const double dx = bx - ax;
            const double dy = by - ay;
            const double len = std::sqrt(dx * dx + dy * dy);
            if (!(len >= 0.0)) continue;
            double offX = 0.0, offY = 0.0;
            if (len > 1e-6) {
                const double scale = (m.curvatura == 0.0f) ? 0.5 : static_cast<double>(m.curvatura);
                offX = (-dy / len) * (len * 0.5 * scale);
                offY = (dx / len) * (len * 0.5 * scale);
            }
            const double cx = (ax + bx) * 0.5 + offX;
            const double cy = (ay + by) * 0.5 + offY;
            if (!std::isfinite(ax) || !std::isfinite(ay) || !std::isfinite(cx) ||
                !std::isfinite(cy) || !std::isfinite(bx) || !std::isfinite(by)) {
                continue;
            }
            const double l1 = std::hypot(cx - ax, cy - ay);
            const double l2 = std::hypot(bx - cx, by - cy);
            const int segs = ClampI(static_cast<int>(std::ceil((l1 + l2) / 32.0)), 1, 256);
            const double d2x = ax - 2.0 * cx + bx;
            const double d2y = ay - 2.0 * cy + by;
            const double segErr = std::hypot(d2x, d2y) / (4.0 * static_cast<double>(segs * segs));
            const double rSeg = padL + segErr;
            const int tagBase = 512 + i;
            double px = ax, py = ay;
            for (int s = 1; s <= segs; ++s) {
                const double t = static_cast<double>(s) / static_cast<double>(segs);
                const double u = 1.0 - t;
                const double qx = u * u * ax + 2.0 * u * t * cx + t * t * bx;
                const double qy = u * u * ay + 2.0 * u * t * cy + t * t * by;
                const double sx0 = std::min(px, qx) - rSeg;
                const double sy0 = std::min(py, qy) - rSeg;
                const double sx1 = std::max(px, qx) + rSeg;
                const double sy1 = std::max(py, qy) + rSeg;
                const int gx0 = ClampI(static_cast<int>(std::floor((sx0 - 2.0) / kLado)), 0, nx - 1);
                const int gy0 = ClampI(static_cast<int>(std::floor((sy0 - 2.0) / kLado)), 0, ny - 1);
                const int gx1 = ClampI(static_cast<int>(std::floor((sx1 + 2.0) / kLado)), 0, nx - 1);
                const int gy1 = ClampI(static_cast<int>(std::floor((sy1 + 2.0) / kLado)), 0, ny - 1);
                markRange(gx0, gy0, gx1, gy1, i, true, tagBase);
                if (totalEntries > kMaxIndices) return umBloco();
                px = qx;
                py = qy;
            }
            if (m.setas) {
                const double t = ClampD(static_cast<double>(m.posicaoDaSeta), 0.0, 1.0);
                const double u = 1.0 - t;
                const double qx = u * u * ax + 2.0 * u * t * cx + t * t * bx;
                const double qy = u * u * ay + 2.0 * u * t * cy + t * t * by;
                const int gx0 = ClampI(static_cast<int>(std::floor((qx - arrowPad) / kLado)), 0, nx - 1);
                const int gy0 = ClampI(static_cast<int>(std::floor((qy - arrowPad) / kLado)), 0, ny - 1);
                const int gx1 = ClampI(static_cast<int>(std::floor((qx + arrowPad) / kLado)), 0, nx - 1);
                const int gy1 = ClampI(static_cast<int>(std::floor((qy + arrowPad) / kLado)), 0, ny - 1);
                markRange(gx0, gy0, gx1, gy1, i, true, tagBase);
                if (totalEntries > kMaxIndices) return umBloco();
            }
        }
    }

    TraceryListas out;
    out.nx = nx;
    out.ny = ny;
    out.lado = kLado;
    out.cabecalho.resize(static_cast<size_t>(nBlocos) * 4u);
    out.indices.reserve(static_cast<size_t>(totalEntries));
    for (int bi = 0; bi < nBlocos; ++bi) {
        const size_t sbi = static_cast<size_t>(bi);
        const size_t ho = sbi * 4u;
        out.cabecalho[ho + 0] = static_cast<uint32_t>(out.indices.size());
        out.cabecalho[ho + 1] = static_cast<uint32_t>(blocoBoxes[sbi].size());
        for (int idx : blocoBoxes[sbi]) out.indices.push_back(static_cast<uint32_t>(idx));
        out.cabecalho[ho + 2] = static_cast<uint32_t>(out.indices.size());
        out.cabecalho[ho + 3] = static_cast<uint32_t>(blocoLigs[sbi].size());
        for (int idx : blocoLigs[sbi]) out.indices.push_back(static_cast<uint32_t>(idx));
    }
    return out;
}

}  // namespace tracery

// ============================================================================
// curvetracer (Satori Curve Tracer CPU vision + Catmull-Rom + ribbon strips)
// Mirrors OpenCvDoCurveTracer, CurvasDoCurveTracer, DesenhoDoCurveTracer
// ============================================================================
namespace curvetracer {

struct Parametros {
    double imageSmoothing = 6.0;
    double lowLimit = 150.0;
    double highLimit = 500.0;
    double width = 2.5;
    double minimumLength = 0.0;
    double smoothing = 10.0;
    double additionalSmoothing = 0.0;
    double detail = 100.0;
    int lineStyle = 1;
    double lineStyleLength = 2.0;
    double lineStylePhase = 0.0;
    double lineEndingLength = 50.0;
    double lineEndingWidth = 0.0;
    int mainColor[3]{141, 144, 152};
    double mainOpacity = 100.0;
    double sourceColorMix = 0.0;
    double lightingCoverage = 60.0;
    double lightingWidthScale = 100.0;
    double lightingAngle = 0.0;
    int lightingColor[3]{205, 168, 30};
    double lightingOpacity = 100.0;
    double sketchingSteps = 0.0;
    double sketchSmoothing = 1.0;
    int sketchColor[3]{77, 77, 77};
    double sketchOpacity = 100.0;
    double sketchSourceColorMix = 0.0;
    double skipFrames = 0.0;
    double haloMain = 0.0;
    double haloHighlightBias = 0.0;
    double haloSize = 8.0;
    bool compositeOnOriginal = false;
    int blending = 1;
};

struct Entrada {
    double imageSmoothing = 6.0;
    double lowLimit = 150.0;
    double highLimit = 500.0;
    double minimumLength = 0.0;
    double smoothing = 10.0;
    double additionalSmoothing = 0.0;
    double detail = 100.0;
    double sketchingSteps = 0.0;
    double sketchSmoothing = 1.0;
};

inline int Fixo(double d) {
    return static_cast<int>(std::llround(d * 65536.0));
}

inline double Inteiro(double d) {
    return static_cast<double>(Fixo(d) >> 16);
}

inline Entrada MakeEntrada(const Parametros& p) {
    Entrada e;
    e.imageSmoothing = Inteiro(p.imageSmoothing);
    e.lowLimit = Inteiro(p.lowLimit);
    e.highLimit = Inteiro(p.highLimit);
    e.minimumLength = Inteiro(p.minimumLength);
    e.smoothing = Inteiro(p.smoothing);
    e.additionalSmoothing = Inteiro(p.additionalSmoothing);
    e.detail = p.detail;
    const int fx = Fixo(p.sketchingSteps) + 32768;
    e.sketchingSteps = static_cast<double>(fx >> 16);
    e.sketchSmoothing = Inteiro(p.sketchSmoothing);
    return e;
}

inline std::vector<int> NucleoGaussiano(int k) {
    if (k <= 1) return {256};
    if (k == 3) return {64, 128, 64};
    if (k == 5) return {16, 64, 96, 64, 16};
    if (k == 7) return {8, 28, 56, 72, 56, 28, 8};
    if (k == 9) return {4, 13, 30, 51, 60, 51, 30, 13, 4};
    const double sigma = static_cast<double>(k) * 0.15 + 0.35;
    const double scale = -0.125 / (sigma * sigma);
    const int half = (k - 1) / 2;
    std::vector<double> halfW(static_cast<size_t>(half));
    double halfSum = 0.0;
    int offset = -(k - 1);
    for (int i = 0; i < half; ++i) {
        const double val = std::exp(static_cast<double>(offset * offset) * scale);
        halfW[static_cast<size_t>(i)] = val;
        halfSum += val;
        offset += 2;
    }
    const double invSum = 1.0 / (2.0 * halfSum + 1.0);
    std::vector<int> out(static_cast<size_t>(k));
    int acc = 0;
    for (int i = 0; i < half; ++i) {
        const int iw = static_cast<int>(std::rint(halfW[static_cast<size_t>(i)] * invSum * 256.0));
        out[static_cast<size_t>(i)] = iw;
        out[static_cast<size_t>((k - 1) - i)] = iw;
        acc += iw;
    }
    out[static_cast<size_t>(half)] = 256 - (acc * 2);
    return out;
}

inline void EixoResize(int srcLen, int dstLen, std::vector<int>& idx, std::vector<int>& alpha) {
    idx.resize(static_cast<size_t>(dstLen));
    alpha.resize(static_cast<size_t>(dstLen));
    const double ratio = static_cast<double>(dstLen) / static_cast<double>(srcLen);
    const float invRatio = static_cast<float>(1.0 / ratio);
    for (int i = 0; i < dstLen; ++i) {
        const double fx = static_cast<double>((static_cast<float>(i) + 0.5f) * invRatio - 0.5f);
        int fl = static_cast<int>(std::floor(fx));
        double frac = static_cast<double>(static_cast<float>(fx - static_cast<double>(fl)));
        if (fl < 0) {
            fl = 0;
            frac = 0.0;
        }
        if (fl >= srcLen - 1) {
            fl = srcLen - 1;
            frac = 0.0;
        }
        idx[static_cast<size_t>(i)] = fl;
        alpha[static_cast<size_t>(i)] = static_cast<int>(std::rint(frac * 1024.0)) * 4;
    }
}

inline std::vector<uint8_t> Reduzir(const uint8_t* src, int srcW, int srcH, int dstW, int dstH) {
    if (srcW == dstW * 2 && srcH == dstH * 2) {
        std::vector<uint8_t> out(static_cast<size_t>(dstW) * static_cast<size_t>(dstH));
        for (int y = 0; y < dstH; ++y) {
            const int sy = (y * 2) * srcW;
            for (int x = 0; x < dstW; ++x) {
                const int i = sy + x * 2;
                const int sum = static_cast<int>(src[i]) + static_cast<int>(src[i + 1]) +
                                static_cast<int>(src[i + srcW]) + static_cast<int>(src[i + srcW + 1]);
                out[static_cast<size_t>(y * dstW + x)] = static_cast<uint8_t>((sum + 2) >> 2);
            }
        }
        return out;
    }
    std::vector<int> xIdx, xAlp, yIdx, yAlp;
    EixoResize(srcW, dstW, xIdx, xAlp);
    EixoResize(srcH, dstH, yIdx, yAlp);
    std::vector<uint8_t> out(static_cast<size_t>(dstW) * static_cast<size_t>(dstH));
    std::vector<int> row0(static_cast<size_t>(dstW));
    std::vector<int> row1(static_cast<size_t>(dstW));
    auto horiz = [&](int rowY, std::vector<int>& dstRow) {
        const int base = ClampI(rowY, 0, srcH - 1) * srcW;
        for (int x = 0; x < dstW; ++x) {
            const int ix = xIdx[static_cast<size_t>(x)];
            const int ax = xAlp[static_cast<size_t>(x)];
            const int a0 = static_cast<int>(src[base + ix]);
            const int a1 = static_cast<int>(src[base + std::min(ix + 1, srcW - 1)]);
            dstRow[static_cast<size_t>(x)] = a0 * (2048 - ax) + a1 * ax;
        }
    };
    for (int y = 0; y < dstH; ++y) {
        const int iy = yIdx[static_cast<size_t>(y)];
        horiz(iy, row0);
        horiz(std::min(iy + 1, srcH - 1), row1);
        const int ay = yAlp[static_cast<size_t>(y)];
        const int ay0 = 2048 - ay;
        for (int x = 0; x < dstW; ++x) {
            const int v = (row0[static_cast<size_t>(x)] * ay0 + row1[static_cast<size_t>(x)] * ay + 0x200000) >> 22;
            out[static_cast<size_t>(y * dstW + x)] = static_cast<uint8_t>(ClampI(v, 0, 255));
        }
    }
    return out;
}

inline std::vector<uint8_t> SuavizarEReduzir(
    const uint8_t* src, int srcW, int srcH, int k, int dstW, int dstH) {
    if (k <= 1) return Reduzir(src, srcW, srcH, dstW, dstH);
    const std::vector<int> kernel = NucleoGaussiano(k);
    const int half = k / 2;
    std::vector<int> activeCols;
    std::vector<int> activeRows;
    if (srcW == dstW * 2 && srcH == dstH * 2) {
        activeCols.resize(static_cast<size_t>(srcW));
        for (int i = 0; i < srcW; ++i) activeCols[static_cast<size_t>(i)] = i;
        activeRows.resize(static_cast<size_t>(srcH));
        for (int i = 0; i < srcH; ++i) activeRows[static_cast<size_t>(i)] = i;
    } else {
        std::vector<int> ix, ax, iy, ay;
        EixoResize(srcW, dstW, ix, ax);
        EixoResize(srcH, dstH, iy, ay);
        std::vector<uint8_t> usedC(static_cast<size_t>(srcW), 0u);
        for (int v : ix) {
            usedC[static_cast<size_t>(v)] = 1u;
            usedC[static_cast<size_t>(std::min(v + 1, srcW - 1))] = 1u;
        }
        for (int c = 0; c < srcW; ++c) {
            if (usedC[static_cast<size_t>(c)]) activeCols.push_back(c);
        }
        std::vector<uint8_t> usedR(static_cast<size_t>(srcH), 0u);
        for (int v : iy) {
            usedR[static_cast<size_t>(v)] = 1u;
            usedR[static_cast<size_t>(std::min(v + 1, srcH - 1))] = 1u;
        }
        for (int r = 0; r < srcH; ++r) {
            if (usedR[static_cast<size_t>(r)]) activeRows.push_back(r);
        }
    }

    std::vector<uint8_t> rowNeeded(static_cast<size_t>(srcH), 0u);
    for (int ar : activeRows) {
        for (int dy = -half; dy <= half; ++dy) {
            rowNeeded[static_cast<size_t>(ClampI(ar + dy, 0, srcH - 1))] = 1u;
        }
    }
    std::vector<int> hBuf(static_cast<size_t>(srcW) * static_cast<size_t>(srcH), 0);
    std::vector<int> rowPad(static_cast<size_t>(srcW + half * 2));
    for (int y = 0; y < srcH; ++y) {
        if (!rowNeeded[static_cast<size_t>(y)]) continue;
        const int base = y * srcW;
        for (size_t i = 0; i < rowPad.size(); ++i) {
            const int sx = ClampI(static_cast<int>(i) - half, 0, srcW - 1);
            rowPad[i] = static_cast<int>(src[base + sx]);
        }
        for (int x : activeCols) {
            int acc = 0;
            for (int t = 0; t < k; ++t) {
                acc += kernel[static_cast<size_t>(t)] * rowPad[static_cast<size_t>(x + t)];
            }
            hBuf[static_cast<size_t>(base + x)] = acc;
        }
    }
    std::vector<uint8_t> blurred(static_cast<size_t>(srcW) * static_cast<size_t>(srcH), 0u);
    for (int y : activeRows) {
        const int base = y * srcW;
        for (int x : activeCols) {
            int acc = 0;
            for (int t = 0; t < k; ++t) {
                const int sy = ClampI(y + t - half, 0, srcH - 1);
                acc += kernel[static_cast<size_t>(t)] * hBuf[static_cast<size_t>(sy * srcW + x)];
            }
            const int val = (acc + 32768) >> 16;
            blurred[static_cast<size_t>(base + x)] = static_cast<uint8_t>(ClampI(val, 0, 255));
        }
    }
    return Reduzir(blurred.data(), srcW, srcH, dstW, dstH);
}

inline std::vector<uint8_t> Canny(const uint8_t* img, int w, int h, double lowTh, double highTh) {
    static constexpr int kW[5] = {1, 4, 6, 4, 1};
    static constexpr int kD[5] = {-1, -2, 0, 2, 1};
    double lo = lowTh, hi = highTh;
    if (lo > hi) std::swap(lo, hi);
    const int iLo = static_cast<int>(std::floor(lo));
    const int iHi = static_cast<int>(std::floor(hi));

    const size_t npx = static_cast<size_t>(w) * static_cast<size_t>(h);
    std::vector<int> hx(npx), hy(npx), gx(npx), gy(npx);
    auto px = [&](int x, int y) -> int {
        const int cy = ClampI(y, 0, h - 1);
        const int cx = ClampI(x, 0, w - 1);
        return static_cast<int>(img[cy * w + cx]);
    };
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            int sx = 0, sy = 0;
            for (int i = 0; i < 5; ++i) {
                const int v = px(x + i - 2, y);
                sx += kD[i] * v;
                sy += kW[i] * v;
            }
            hx[static_cast<size_t>(y * w + x)] = sx;
            hy[static_cast<size_t>(y * w + x)] = sy;
        }
    }
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            int sx = 0, sy = 0;
            for (int i = 0; i < 5; ++i) {
                const int cy = ClampI(y + i - 2, 0, h - 1);
                const size_t idx = static_cast<size_t>(cy * w + x);
                sx += kW[i] * hx[idx];
                sy += kD[i] * hy[idx];
            }
            const size_t outIdx = static_cast<size_t>(y * w + x);
            gx[outIdx] = ClampI(sx, -32768, 32767);
            gy[outIdx] = ClampI(sy, -32768, 32767);
        }
    }

    const int mw = w + 2;
    const int mh = h + 2;
    std::vector<uint8_t> map(static_cast<size_t>(mw) * static_cast<size_t>(mh), 0u);
    std::fill(map.begin(), map.begin() + mw, static_cast<uint8_t>(1u));
    std::fill(map.begin() + (h + 1) * mw, map.end(), static_cast<uint8_t>(1u));
    std::vector<int> buf0(static_cast<size_t>(mw), 0);
    std::vector<int> buf1(static_cast<size_t>(mw), 0);
    std::vector<int> buf2(static_cast<size_t>(mw), 0);
    std::vector<int> stack;
    stack.reserve(std::max<size_t>(1024u, npx / 10u));

    auto push = [&](int idx) {
        map[static_cast<size_t>(idx)] = 2u;
        stack.push_back(idx);
    };

    int* rPrev = buf0.data();
    int* rCurr = buf1.data();
    int* rNext = buf2.data();
    for (int y = 0; y <= h; ++y) {
        int* fillRow = (y > 0) ? rNext : rCurr;
        if (y < h) {
            fillRow[0] = 0;
            fillRow[w + 1] = 0;
            for (int x = 0; x < w; ++x) {
                const size_t p = static_cast<size_t>(y * w + x);
                fillRow[x + 1] = std::abs(gx[p]) + std::abs(gy[p]);
            }
        } else {
            std::fill(fillRow, fillRow + mw, 0);
        }
        if (y > 0) {
            const int rowOff = y * mw;
            map[static_cast<size_t>(rowOff)] = 1u;
            map[static_cast<size_t>(rowOff + 1 + w)] = 1u;
            const int srcBase = (y - 1) * w;
            int prevFlag = 0;
            for (int x = 0; x < w; ++x) {
                const int m = rCurr[x + 1];
                int setEdge = 0;
                if (m > iLo) {
                    const int dx = gx[static_cast<size_t>(srcBase + x)];
                    const int dy = gy[static_cast<size_t>(srcBase + x)];
                    const int adx = std::abs(dx);
                    const int ady = std::abs(dy) << 15;
                    const int tg22x = adx * 13573;
                    if (ady < tg22x) {
                        if (m > rCurr[x] && m >= rCurr[x + 2]) setEdge = 1;
                    } else {
                        const int tg67x = tg22x + ((adx + adx) << 15);
                        if (ady > tg67x) {
                            if (m > rPrev[x + 1] && m >= rNext[x + 1]) setEdge = 1;
                        } else {
                            const int s = ((dx ^ dy) < 0) ? -1 : 1;
                            if (m > rPrev[(x + 1) - s] && m > rNext[(x + 1) + s]) setEdge = 1;
                        }
                    }
                    if (setEdge) {
                        const int dstIdx = rowOff + 1 + x;
                        if (m > iHi && prevFlag == 0 && map[static_cast<size_t>(dstIdx - mw)] != 2u) {
                            push(dstIdx);
                            prevFlag = 1;
                        } else {
                            map[static_cast<size_t>(dstIdx)] = 0u;
                        }
                    }
                }
                if (!setEdge) {
                    map[static_cast<size_t>(rowOff + 1 + x)] = 1u;
                    prevFlag = 0;
                }
            }
        }
        std::swap(rPrev, rCurr);
        std::swap(rCurr, rNext);
    }

    const int dirs[8] = {-1, 1, -mw - 1, -mw, -mw + 1, mw - 1, mw, mw + 1};
    while (!stack.empty()) {
        const int idx = stack.back();
        stack.pop_back();
        for (int d : dirs) {
            const int ni = idx + d;
            if (map[static_cast<size_t>(ni)] == 0u) {
                push(ni);
            }
        }
    }

    std::vector<uint8_t> out(npx, 0u);
    for (int y = 0; y < h; ++y) {
        const int sr = (y + 1) * mw + 1;
        for (int x = 0; x < w; ++x) {
            const int val = static_cast<int>(map[static_cast<size_t>(sr + x)]) >> 1;
            out[static_cast<size_t>(y * w + x)] = static_cast<uint8_t>(val ? 255 : 0);
        }
    }
    return out;
}

inline std::vector<std::vector<int>> Contornos(const uint8_t* edges, int w, int h) {
    std::vector<std::vector<int>> result;
    if (!edges || w <= 0 || h <= 0) return result;

    std::vector<int> xs, ys, link, nextEdge;
    xs.reserve(1024); ys.reserve(1024); link.reserve(1024); nextEdge.reserve(1024);
    auto novo = [&](int x, int y) -> int {
        const int id = static_cast<int>(xs.size());
        xs.push_back(x);
        ys.push_back(y);
        link.push_back(-1);
        nextEdge.push_back(-1);
        return id;
    };
    auto aceso = [&](int y, int x) -> bool {
        return edges[y * w + x] != 0u;
    };

    std::vector<int> heads1, heads2;
    const int c0 = novo(0, 0);
    int prevRight = c0;
    {
        int x = 0;
        while (x < w) {
            while (x < w && !aceso(0, x)) ++x;
            if (x == w) break;
            const int left = novo(x, 0);
            link[static_cast<size_t>(prevRight)] = left;
            while (x < w && aceso(0, x)) ++x;
            const int right = novo(x - 1, 0);
            link[static_cast<size_t>(left)] = right;
            nextEdge[static_cast<size_t>(left)] = right;
            heads1.push_back(left);
            prevRight = right;
        }
    }
    int prevStart = link[static_cast<size_t>(c0)];
    int prevNodes = static_cast<int>(xs.size()) - 1;
    link[static_cast<size_t>(prevRight)] = -1;

    for (int y = 1; y < h; ++y) {
        const int beforeN = static_cast<int>(xs.size());
        int tail = prevRight;
        int x = 0;
        while (x < w) {
            while (x < w && !aceso(y, x)) ++x;
            if (x == w) break;
            const int left = novo(x, y);
            link[static_cast<size_t>(tail)] = left;
            while (x < w && aceso(y, x)) ++x;
            const int right = novo(x - 1, y);
            link[static_cast<size_t>(left)] = right;
            tail = right;
        }
        const int curStart = link[static_cast<size_t>(prevRight)];
        const int curNodes = static_cast<int>(xs.size()) - beforeN;
        link[static_cast<size_t>(tail)] = -1;

        int upLeft = prevStart;
        int downLeft = curStart;
        int lastHead = -1;
        int iUp = 0;
        int iDown = 0;
        int state = 0;
        const int upRuns = prevNodes >> 1;
        const int downRuns = curNodes >> 1;

        while (iUp < upRuns && iDown < downRuns) {
            if (state == 0) {
                if (xs[static_cast<size_t>(link[static_cast<size_t>(upLeft)])] <
                    xs[static_cast<size_t>(link[static_cast<size_t>(downLeft)])]) {
                    if (xs[static_cast<size_t>(link[static_cast<size_t>(upLeft)])] >=
                        xs[static_cast<size_t>(downLeft)] - 1) {
                        nextEdge[static_cast<size_t>(downLeft)] = upLeft;
                        lastHead = link[static_cast<size_t>(upLeft)];
                        state = 1;
                    } else {
                        nextEdge[static_cast<size_t>(link[static_cast<size_t>(upLeft)])] = upLeft;
                    }
                    ++iUp;
                    upLeft = link[static_cast<size_t>(link[static_cast<size_t>(upLeft)])];
                } else {
                    if (xs[static_cast<size_t>(upLeft)] <=
                        xs[static_cast<size_t>(link[static_cast<size_t>(downLeft)])] + 1) {
                        nextEdge[static_cast<size_t>(downLeft)] = upLeft;
                        lastHead = link[static_cast<size_t>(downLeft)];
                        state = 2;
                    } else {
                        nextEdge[static_cast<size_t>(downLeft)] = link[static_cast<size_t>(downLeft)];
                        heads1.push_back(downLeft);
                    }
                    ++iDown;
                    downLeft = link[static_cast<size_t>(link[static_cast<size_t>(downLeft)])];
                }
            } else if (state == 1) {
                if (xs[static_cast<size_t>(upLeft)] >
                    xs[static_cast<size_t>(link[static_cast<size_t>(downLeft)])] + 1) {
                    nextEdge[static_cast<size_t>(lastHead)] = link[static_cast<size_t>(downLeft)];
                    lastHead = link[static_cast<size_t>(downLeft)];
                    ++iDown;
                    downLeft = link[static_cast<size_t>(link[static_cast<size_t>(downLeft)])];
                } else {
                    nextEdge[static_cast<size_t>(lastHead)] = upLeft;
                    if (xs[static_cast<size_t>(link[static_cast<size_t>(upLeft)])] <
                        xs[static_cast<size_t>(link[static_cast<size_t>(downLeft)])]) {
                        lastHead = link[static_cast<size_t>(upLeft)];
                        ++iUp;
                        upLeft = link[static_cast<size_t>(link[static_cast<size_t>(upLeft)])];
                    } else {
                        lastHead = link[static_cast<size_t>(downLeft)];
                        ++iDown;
                        downLeft = link[static_cast<size_t>(link[static_cast<size_t>(downLeft)])];
                        state = 2;
                    }
                }
            } else {
                if (xs[static_cast<size_t>(downLeft)] >
                    xs[static_cast<size_t>(link[static_cast<size_t>(upLeft)])] + 1) {
                    nextEdge[static_cast<size_t>(link[static_cast<size_t>(upLeft)])] = lastHead;
                    ++iUp;
                    upLeft = link[static_cast<size_t>(link[static_cast<size_t>(upLeft)])];
                    state = 0;
                } else {
                    heads2.push_back(downLeft);
                    nextEdge[static_cast<size_t>(downLeft)] = lastHead;
                    if (xs[static_cast<size_t>(link[static_cast<size_t>(downLeft)])] <
                        xs[static_cast<size_t>(link[static_cast<size_t>(upLeft)])]) {
                        ++iDown;
                        lastHead = link[static_cast<size_t>(downLeft)];
                        downLeft = link[static_cast<size_t>(link[static_cast<size_t>(downLeft)])];
                    } else {
                        ++iUp;
                        lastHead = link[static_cast<size_t>(upLeft)];
                        upLeft = link[static_cast<size_t>(link[static_cast<size_t>(upLeft)])];
                        state = 1;
                    }
                }
            }
        }
        while (iDown < downRuns) {
            if (state != 0) {
                nextEdge[static_cast<size_t>(lastHead)] = link[static_cast<size_t>(downLeft)];
                downLeft = link[static_cast<size_t>(link[static_cast<size_t>(downLeft)])];
                ++iDown;
                state = 0;
            } else {
                nextEdge[static_cast<size_t>(downLeft)] = link[static_cast<size_t>(downLeft)];
                heads1.push_back(downLeft);
                downLeft = link[static_cast<size_t>(link[static_cast<size_t>(downLeft)])];
                ++iDown;
            }
        }
        while (iUp < upRuns) {
            if (state != 0) {
                nextEdge[static_cast<size_t>(link[static_cast<size_t>(upLeft)])] = lastHead;
                upLeft = link[static_cast<size_t>(link[static_cast<size_t>(upLeft)])];
                ++iUp;
                state = 0;
            } else {
                nextEdge[static_cast<size_t>(link[static_cast<size_t>(upLeft)])] = upLeft;
                upLeft = link[static_cast<size_t>(link[static_cast<size_t>(upLeft)])];
                ++iUp;
            }
        }
        prevStart = curStart;
        prevNodes = curNodes;
        prevRight = tail;
    }

    int remRuns = prevNodes >> 1;
    for (int i = 0; i < remRuns && prevStart >= 0; ++i) {
        nextEdge[static_cast<size_t>(link[static_cast<size_t>(prevStart)])] = prevStart;
        prevStart = link[static_cast<size_t>(link[static_cast<size_t>(prevStart)])];
    }

    for (const std::vector<int>* list : {&heads1, &heads2}) {
        for (int startId : *list) {
            if (nextEdge[static_cast<size_t>(startId)] < 0) continue;
            std::vector<int> pts;
            int cur = startId;
            while (true) {
                pts.push_back(xs[static_cast<size_t>(cur)]);
                pts.push_back(ys[static_cast<size_t>(cur)]);
                const int nxt = nextEdge[static_cast<size_t>(cur)];
                nextEdge[static_cast<size_t>(cur)] = -1;
                if (nxt == startId || nxt < 0) break;
                cur = nxt;
            }
            result.push_back(std::move(pts));
        }
    }
    return result;
}

inline void Avaliar(const std::vector<float>& pts, float t, float out[2]) {
    const int n = static_cast<int>(pts.size() / 2u);
    auto clampIdx = [&](int idx) -> int {
        const uint16_t u = static_cast<uint16_t>(idx);
        return (static_cast<int>(u) < n) ? static_cast<int>(u) : (n - 1);
    };
    int k0 = 0, km1 = 0, k1 = 0, k2 = 0;
    float f = t;
    const int lim = n - 2;
    if (f < static_cast<float>(lim) && f > 2.0f) {
        const int fl = static_cast<int>(static_cast<long>(f));
        f -= static_cast<float>(fl);
        k0 = fl;
    } else {
        f += static_cast<float>(n * 10000);
        const int fl = static_cast<int>(static_cast<long>(f));
        k0 = fl % n;
        f -= static_cast<float>(fl);
    }
    const int16_t k0s = static_cast<int16_t>(k0);
    if (k0s > 0 && k0s < lim) {
        km1 = k0 - 1;
        k1 = k0 + 1;
        k2 = k0 + 2;
    } else if (k0s == 0) {
        km1 = (k0s - 1) % n;
        if (km1 < 0) km1 = (n * 10000 - 1) % n;
        k1 = 1;
        k2 = 2;
    } else {
        km1 = k0 - 1;
        k1 = (static_cast<int>(k0s) + 1) % n;
        k2 = (static_cast<int>(k0s) + 2) % n;
    }
    k0 = clampIdx(k0);
    k1 = clampIdx(k1);
    km1 = clampIdx(km1);
    k2 = clampIdx(k2);
    const float f2 = f * f;
    for (int c = 0; c < 2; ++c) {
        const float p0 = pts[static_cast<size_t>(k0 * 2 + c)];
        const float p1 = pts[static_cast<size_t>(k1 * 2 + c)];
        const float t0 = 0.5f * (p1 - pts[static_cast<size_t>(km1 * 2 + c)]);
        const float t1 = 0.5f * (pts[static_cast<size_t>(k2 * 2 + c)] - p0);
        const float a = 2.0f * p0 - 2.0f * p1 + t0 + t1;
        const float b = 3.0f * p1 - 3.0f * p0 - 2.0f * t0 - t1;
        out[c] = (a * f + b) * f2 + t0 * f + p0;
    }
}

inline std::vector<float> Reamostrar(const std::vector<float>& pts, int targetCount) {
    const int n = static_cast<int>(pts.size() / 2u);
    if (n <= 3) return pts;
    const int samples = n * 3;
    std::vector<float> arc(static_cast<size_t>(samples + 2), 0.0f);
    float a[2]{}, b[2]{};
    float totalLen = 0.0f;
    for (int i = 0; i < samples; ++i) {
        Avaliar(pts, static_cast<float>(i) / 3.0f, a);
        Avaliar(pts, static_cast<float>(i + 1) / 3.0f, b);
        const float dx = a[0] - b[0];
        const float dy = a[1] - b[1];
        totalLen += static_cast<float>(std::sqrt(static_cast<double>(dx * dx + dy * dy)));
        arc[static_cast<size_t>(i + 1)] = totalLen;
    }
    arc[static_cast<size_t>(samples + 1)] = totalLen;
    const int outN = std::max(targetCount, 0);
    std::vector<float> out(static_cast<size_t>(outN) * 2u, 0.0f);
    const float fOutN = static_cast<float>(targetCount);
    int seg = 0;
    for (int i = 0; i < targetCount; ++i) {
        const float want = (static_cast<float>(i) / fOutN) * totalLen;
        while (seg < samples && !(arc[static_cast<size_t>(seg)] <= want && want <= arc[static_cast<size_t>(seg + 1)])) {
            ++seg;
        }
        const int cs = (seg > samples) ? samples : seg;
        const float den = std::max(0.001f, arc[static_cast<size_t>(cs + 1)] - arc[static_cast<size_t>(cs)]);
        const float t = (static_cast<float>(seg) + (want - arc[static_cast<size_t>(cs)]) / den) / 3.0f;
        Avaliar(pts, t, a);
        out[static_cast<size_t>(i * 2)] = a[0];
        out[static_cast<size_t>(i * 2 + 1)] = a[1];
    }
    return out;
}

inline std::vector<float> SuavizarMais(const std::vector<float>& pts, int iters) {
    const int n = static_cast<int>(pts.size() / 2u);
    if (n == 0 || iters <= 0) return pts;
    std::vector<float> cur = pts;
    std::vector<float> nxt(pts.size());
    constexpr float kInv17 = 0.05882353f;
    for (int it = 0; it < iters; ++it) {
        for (int i = 0; i < n; ++i) {
            float sx = 0.0f, sy = 0.0f;
            for (int k = -8; k <= 8; ++k) {
                const int idx = ((i + k) % n + n) % n;
                sx += cur[static_cast<size_t>(idx * 2)];
                sy += cur[static_cast<size_t>(idx * 2 + 1)];
            }
            const float avgX = sx * kInv17;
            const float avgY = sy * kInv17;
            const float ang = static_cast<float>(i) * 3.1415927f / static_cast<float>(std::max(n - 1, 1));
            float w = static_cast<float>(1.0 - std::abs(std::sin(static_cast<double>(ang))));
            w = w * w; w = w * w; w = w * w;
            w = ClampF(w, 0.0f, 1.0f);
            nxt[static_cast<size_t>(i * 2)] = (cur[static_cast<size_t>(i * 2)] - avgX) * w + avgX;
            nxt[static_cast<size_t>(i * 2 + 1)] = (cur[static_cast<size_t>(i * 2 + 1)] - avgY) * w + avgY;
        }
        cur.swap(nxt);
    }
    return cur;
}

struct Curva {
    std::vector<float> pts;
    int copia = 0;
};

struct GeometriaRes {
    std::vector<Curva> curvas;
    int esc = 1;
};

inline GeometriaRes CalcGeometria(
    const uint8_t* gray, int cw, int ch, const Entrada& e, double scale) {
    GeometriaRes res;
    const int suave = static_cast<int>((e.imageSmoothing * 16.95 + 2.19) / 20.0 * scale);
    const double escTmp = (102.54 - scale * 14.95) / 100.0 * 100.0;
    const int esc = std::max(1, static_cast<int>(32.0f - static_cast<float>(ClampD(escTmp, 0.0, 100.0)) / 100.0f * 31.0f));
    const int passo = std::max(1, static_cast<int>((1.0f - static_cast<float>(e.detail) / 100.0f) * 24.0f + 1.0f));
    res.esc = esc;

    const int sw = cw / esc;
    const int sh = ch / esc;
    if (sw < 1 || sh < 1) return res;

    const float kernelF = static_cast<float>(suave) * 2.0f + 1.0f;
    const int k = (kernelF > 2.0f) ? static_cast<int>(kernelF) : 1;
    const std::vector<uint8_t> reduced = SuavizarEReduzir(gray, cw, ch, k, sw, sh);
    const std::vector<uint8_t> edges = Canny(reduced.data(), sw, sh, e.lowLimit, e.highLimit);
    const std::vector<std::vector<int>> conts = Contornos(edges.data(), sw, sh);

    const int copias = std::max(0, static_cast<int>(e.sketchingSteps)) + 1;
    const float fsw = static_cast<float>(sw);
    const float fsh = static_cast<float>(sh);

    for (const std::vector<int>& c : conts) {
        const int totalPairs = static_cast<int>(c.size() / 2u);
        const int kept = (totalPairs + passo - 1) / passo;
        std::vector<float> norm(static_cast<size_t>(kept) * 2u);
        int outI = 0;
        for (int i = 0; i < totalPairs; ++i) {
            if (i % passo == 0) {
                norm[static_cast<size_t>(outI++)] = (static_cast<float>(c[static_cast<size_t>(i * 2)]) / fsw) * 2.0f - 1.0f;
                norm[static_cast<size_t>(outI++)] = (static_cast<float>(c[static_cast<size_t>(i * 2 + 1)]) / fsh) * 2.0f - 1.0f;
            }
        }
        const int nPts = static_cast<int>(norm.size() / 2u);
        if (nPts <= 8) continue;

        double len = 0.0;
        float p0[2]{}, p1[2]{};
        Avaliar(norm, 0.0f, p0);
        for (int i = 0; i < nPts; ++i) {
            Avaliar(norm, static_cast<float>(i), p1);
            const float dx = p1[0] - p0[0];
            const float dy = p1[1] - p0[1];
            len += static_cast<double>(static_cast<float>(std::sqrt(static_cast<double>(dx * dx + dy * dy))));
            p0[0] = p1[0];
            p0[1] = p1[1];
        }
        if (len <= e.minimumLength * 0.01) continue;

        for (int cp = 0; cp < copias; ++cp) {
            const float divSm = std::max(1.0f, static_cast<float>(e.smoothing + e.sketchSmoothing * static_cast<double>(cp)));
            const int nSub = static_cast<int>(static_cast<float>(nPts) / divSm + 2.0f);
            std::vector<float> sm = Reamostrar(norm, nSub);
            sm = Reamostrar(sm, static_cast<int>(static_cast<float>(nPts) * 1.5f));
            if (e.additionalSmoothing > 0.0) {
                sm = SuavizarMais(sm, static_cast<int>(e.additionalSmoothing));
            }
            res.curvas.push_back({std::move(sm), cp});
        }
    }
    return res;
}

struct Faixas {
    std::vector<float> vertices;  // 7 floats per vertex: x, y, r, g, b, a, mix
    std::vector<int> inicios;
    std::vector<int> tamanhos;
};

inline Faixas BuildFaixas(
    const std::vector<Curva>& curvas, const Parametros& p, int cw, int ch, int esc) {
    Faixas f;
    const float fcw = static_cast<float>(cw) / static_cast<float>(esc);
    const float fch = static_cast<float>(ch) / static_cast<float>(esc);
    const float wx = static_cast<float>((p.width * 0.25) / static_cast<double>(fcw));
    const float wy = static_cast<float>((p.width * 0.25) / static_cast<double>(fch));
    const float ew = static_cast<float>(p.lineEndingWidth / 100.0);
    const float el = static_cast<float>(p.lineEndingLength / 100.0);

    auto makeCor = [](const int rgb[3], double opPct, float out[4]) {
        const float op = static_cast<float>(opPct / 100.0);
        out[0] = static_cast<float>(static_cast<double>(rgb[0]) / 255.0) * op;
        out[1] = static_cast<float>(static_cast<double>(rgb[1]) / 255.0) * op;
        out[2] = static_cast<float>(static_cast<double>(rgb[2]) / 255.0) * op;
        out[3] = op;
    };
    float mainRgb[4]{}, sketchRgb[4]{}, lightRgb[4]{};
    makeCor(p.mainColor, p.mainOpacity, mainRgb);
    makeCor(p.sketchColor, p.sketchOpacity, sketchRgb);
    makeCor(p.lightingColor, p.lightingOpacity, lightRgb);
    const float mainOp = static_cast<float>(p.mainOpacity / 100.0);
    const float sketchOp = static_cast<float>(p.sketchOpacity / 100.0);
    const float lightOp = static_cast<float>(p.lightingOpacity / 100.0);

    const float lightW = static_cast<float>(p.lightingWidthScale) * 0.01f;
    const float angRad = static_cast<float>(std::llround(p.lightingAngle * 65536.0)) / 23592960.0f * 6.2831855f;
    float lx = static_cast<float>(std::sin(static_cast<double>(angRad)));
    float ly = static_cast<float>(std::cos(static_cast<double>(angRad)));
    const float lLen = static_cast<float>(std::sqrt(static_cast<double>(lx * lx + ly * ly)));
    if (lLen > 1e-6f) { lx /= lLen; ly /= lLen; }
    const float lightCov = (1.0f - static_cast<float>(p.lightingCoverage * 0.01)) * 0.5f + 0.5f;

    const int dashLen = static_cast<int>(Inteiro(p.lineStyleLength));
    std::vector<float> dashMask;
    if (p.lineStyle == 2 && dashLen > 0) {
        int phase = static_cast<int>(static_cast<float>(std::llround(p.lineStylePhase * 65536.0)) / 23592960.0f * 64.0f);
        phase = (phase < 0) ? (63 - ((-phase) % 64)) : (phase % 64);
        dashMask.assign(static_cast<size_t>(std::max(64, dashLen)), 0.0f);
        for (int i = 0; i < dashLen; ++i) {
            dashMask[static_cast<size_t>((i + phase) % dashLen)] = (i < (dashLen >> 1)) ? 0.0f : 1.0f;
        }
    }

    const float mixMain = static_cast<float>(p.sourceColorMix / 100.0);
    const float mixSketch = static_cast<float>(p.sketchSourceColorMix / 100.0);

    auto calcNormal = [](float tx, float ty, float out[2]) {
        // Mirrors DesenhoDoCurveTracer.normal(tx, ty) via 2x cross with +Z => (-ty, tx) normalized
        const float nLen = static_cast<float>(std::sqrt(static_cast<double>(tx * tx + ty * ty)));
        if (nLen <= 1e-12f) {
            out[0] = 0.0f;
            out[1] = 1.0f;
            return;
        }
        const float inv = 1.0f / nLen;
        out[0] = -ty * inv;
        out[1] = tx * inv;
    };

    auto afinar = [](int idx, int nPts, float endW, float endL) -> float {
        const double s = std::sin(static_cast<double>(idx) * 6.2831854820251465 / static_cast<double>(nPts));
        float sf = static_cast<float>(s);
        sf *= sf; sf *= sf; sf *= sf;
        const float v = (1.0f - endW) * (1.0f - sf) + endW + endL;
        return ClampF(v, 0.0f, 1.0f);
    };

    auto pushVert = [&](float vx, float vy, const float rgb[3], float va, float vmix) {
        f.vertices.push_back(vx);
        f.vertices.push_back(vy);
        f.vertices.push_back(rgb[0]);
        f.vertices.push_back(rgb[1]);
        f.vertices.push_back(rgb[2]);
        f.vertices.push_back(va);
        f.vertices.push_back(vmix);
    };

    float nrm[2]{};
    for (int ci = static_cast<int>(curvas.size()) - 1; ci >= 0; --ci) {
        const Curva& cv = curvas[static_cast<size_t>(ci)];
        const int n = static_cast<int>(cv.pts.size() / 2u);
        if (n == 0) continue;

        const bool isMain = (cv.copia == 0);
        const float* colRgb = isMain ? mainRgb : sketchRgb;
        const float baseOp = isMain ? mainOp : sketchOp;
        const float colMix = isMain ? mixMain : mixSketch;

        f.inicios.push_back(static_cast<int>(f.vertices.size() / 7u));
        for (int i = 0; i < n; ++i) {
            const int nxt = (i + 1) % n;
            const float x0 = cv.pts[static_cast<size_t>(i * 2)];
            const float y0 = cv.pts[static_cast<size_t>(i * 2 + 1)];
            const float dx = cv.pts[static_cast<size_t>(nxt * 2)] - x0;
            const float dy = cv.pts[static_cast<size_t>(nxt * 2 + 1)] - y0;
            const float dLen = static_cast<float>(std::sqrt(static_cast<double>(dx * dx + dy * dy)));
            if (dLen > 1e-12f) {
                calcNormal(dx / dLen, dy / dLen, nrm);
            } else {
                nrm[0] = 0.0f;
                nrm[1] = 1.0f;
            }
            const float taper = afinar(i, n, ew, el);
            const float thick = taper * (nrm[0] * nrm[0] * wx + nrm[1] * nrm[1] * wy);
            const float alpha = dashMask.empty() ? baseOp : (dashMask[static_cast<size_t>(i % dashLen)] * baseOp);
            const float ox = nrm[0] * thick;
            const float oy = nrm[1] * thick;
            pushVert(x0 - ox, y0 - oy, colRgb, alpha, colMix);
            pushVert(x0 + ox, y0 + oy, colRgb, alpha, colMix);
        }
        f.tamanhos.push_back(n * 2);

        const int halfN = (n > 10) ? (n >> 1) : 0;
        if (halfN > 0 && isMain && lightOp != 0.0f) {
            const size_t stripStartFloats = f.vertices.size();
            f.inicios.push_back(static_cast<int>(stripStartFloats / 7u));
            bool anyLit = false;
            for (int i = 0; i < halfN; ++i) {
                const int nxt = (i + 1) % n;
                const float x0 = cv.pts[static_cast<size_t>(i * 2)];
                const float y0 = cv.pts[static_cast<size_t>(i * 2 + 1)];
                const float dx = (cv.pts[static_cast<size_t>(nxt * 2)] - x0) * 4.0f;
                const float dy = cv.pts[static_cast<size_t>(nxt * 2 + 1)] - y0;
                const float dLen = static_cast<float>(std::sqrt(static_cast<double>(dx * dx + dy * dy)));
                if (dLen > 1e-12f) {
                    calcNormal(dx / dLen, dy / dLen, nrm);
                } else {
                    nrm[0] = 0.0f;
                    nrm[1] = 1.0f;
                }
                const float dot = nrm[0] * lx + nrm[1] * ly;
                const bool lit = (dot > lightCov);
                if (lit) anyLit = true;
                const float taper = afinar(i, halfN, ew, el);
                const float thick = taper * (nrm[0] * nrm[0] * wx + nrm[1] * nrm[1] * wy) * lightW;
                const float alpha = (lit ? 1.0f : 0.0f) * lightOp;
                const float ox = nrm[0] * thick;
                const float oy = nrm[1] * thick;
                if (lit) {
                    pushVert(x0 - ox, y0 - oy, lightRgb, alpha, 0.0f);
                    pushVert(x0 + ox, y0 + oy, lightRgb, alpha, 0.0f);
                } else {
                    pushVert(x0 - ox, y0 - oy, colRgb, alpha, 0.0f);
                    pushVert(x0 + ox, y0 + oy, colRgb, alpha, 0.0f);
                }
            }
            if (anyLit) {
                f.tamanhos.push_back(halfN * 2);
            } else {
                f.vertices.resize(stripStartFloats);
                f.inicios.pop_back();
            }
        }
    }
    return f;
}

}  // namespace curvetracer

// ============================================================================
// FilmConvert Nitrate (FCLT 3D LUT + FCGS FFT grain synthesis)
// Mirrors Nova's GraoDoFilmConvert (Lli5 / Lni5 / Lk55#24 / Lh54#g0)
// ============================================================================
namespace filmconvert {

constexpr int kNumStocks = 19;
constexpr int kLutDim = 64;
constexpr int kLutTexW = 1024;
constexpr int kLutTexH = 512;
constexpr int kGrainGrid = 64;
constexpr int kGrainWindowLen = 513;

inline const char* PlateNameForStock(int stock) {
    static constexpr const char* kPlates[kNumStocks] = {
        "176ed792",  // 0: KD 5207 Vis3
        "06fa31de",  // 1: KD 5213 Vis3
        "a47111b4",  // 2: FJ 8543 VD
        "735c5075",  // 3: FJ 8553 ET
        "a47111b4",  // 4: FJ 8563 RL
        "4d551d36",  // 5: FJ Ast 100
        "4f67bfe1",  // 6: FJ Prov 100
        "4f67bfe1",  // 7: FJ Velv 100
        "176ed792",  // 8: FJ Neo
        "176ed792",  // 9: IL D400
        "176ed792",  // 10: IL D3200
        "176ed792",  // 11: IL FN FP
        "176ed792",  // 12: KD TMx 100
        "176ed792",  // 13: KD TrX 400
        "a0622ea8",  // 14: FJ H400 Pro
        "dcb9df0b",  // 15: FJ H160s Pro
        "bea3e890",  // 16: FJ SuperX 400
        "5c248a16",  // 17: KD P400 Ptra
        "5c248a16",  // 18: Plrd 600
    };
    const int idx = ClampI(stock, 0, kNumStocks - 1);
    return kPlates[idx];
}

inline uint64_t PlateSeedForStock(int stock) {
    static constexpr uint64_t kSeeds[kNumStocks] = {
        0x176ed792ULL, 0x06fa31deULL, 0xa47111b4ULL, 0x735c5075ULL, 0xa47111b4ULL,
        0x4d551d36ULL, 0x4f67bfe1ULL, 0x4f67bfe1ULL, 0x176ed792ULL, 0x176ed792ULL,
        0x176ed792ULL, 0x176ed792ULL, 0x176ed792ULL, 0x176ed792ULL, 0xa0622ea8ULL,
        0xdcb9df0bULL, 0xbea3e890ULL, 0x5c248a16ULL, 0x5c248a16ULL,
    };
    return kSeeds[ClampI(stock, 0, kNumStocks - 1)];
}

inline uint32_t ReadLeU32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8u) |
           (static_cast<uint32_t>(p[2]) << 16u) |
           (static_cast<uint32_t>(p[3]) << 24u);
}

inline int16_t ReadLeI16(const uint8_t* p) {
    const uint16_t u = static_cast<uint16_t>(
        static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8u));
    return static_cast<int16_t>(u);
}

inline float HalfToFloat(uint16_t h) {
    const uint32_t sign = (static_cast<uint32_t>(h) >> 15u) & 1u;
    const uint32_t exp = (static_cast<uint32_t>(h) >> 10u) & 0x1fu;
    const uint32_t mant = static_cast<uint32_t>(h) & 0x3ffu;
    float val = 0.0f;
    if (exp == 0u) {
        val = (static_cast<float>(mant) / 1024.0f) * 6.103515625e-5f;
    } else if (exp == 31u) {
        val = (mant == 0u) ? INFINITY : NAN;
    } else {
        const float m = 1.0f + static_cast<float>(mant) / 1024.0f;
        val = std::ldexp(m, static_cast<int>(exp) - 15);
    }
    return (sign != 0u) ? -val : val;
}

inline bool ParseLutHeader(const uint8_t* data, size_t size, int& outDim, size_t& outCompLen) {
    if (!data || size <= 16u) return false;
    if (data[0] != 'F' || data[1] != 'C' || data[2] != 'L' || data[3] != 'T') return false;
    const uint32_t ver = ReadLeU32(data + 4);
    const uint32_t dim = ReadLeU32(data + 8);
    const uint32_t compLen = ReadLeU32(data + 12);
    if (ver != 1u || dim != static_cast<uint32_t>(kLutDim)) return false;
    if (compLen == 0u || static_cast<size_t>(compLen) > size - 16u) return false;
    outDim = static_cast<int>(dim);
    outCompLen = static_cast<size_t>(compLen);
    return true;
}

inline bool DecodeLutFromInflated(
    const uint8_t* raw,
    size_t rawLen,
    int dim,
    std::vector<uint8_t>& outRgba) {
    if (!raw || dim != kLutDim) return false;
    const size_t n = static_cast<size_t>(dim);
    const size_t count = n * n * n * 3u;
    if (rawLen < count * 2u) return false;

    std::vector<int32_t> vals(count);
    for (size_t i = 0; i < count; ++i) {
        vals[i] = static_cast<int32_t>(ReadLeI16(raw + i * 2u));
    }

    const size_t row = n * 3u;
    const size_t slice = n * row;
    for (size_t z = 0; z < n; ++z) {
        for (size_t y = 0; y < n; ++y) {
            const size_t base = z * slice + y * row;
            for (size_t x = 1; x < n; ++x) {
                for (size_t c = 0; c < 3u; ++c) {
                    const size_t idx = base + x * 3u + c;
                    vals[idx] += vals[idx - 3u];
                }
            }
        }
    }
    for (size_t z = 0; z < n; ++z) {
        const size_t zBase = z * slice;
        for (size_t y = 1; y < n; ++y) {
            const size_t base = zBase + y * row;
            for (size_t k = 0; k < row; ++k) {
                const size_t idx = base + k;
                vals[idx] += vals[idx - row];
            }
        }
    }
    for (size_t z = 1; z < n; ++z) {
        const size_t base = z * slice;
        for (size_t k = 0; k < slice; ++k) {
            const size_t idx = base + k;
            vals[idx] += vals[idx - slice];
        }
    }

    outRgba.assign(static_cast<size_t>(kLutTexW) * static_cast<size_t>(kLutTexH) * 4u, 255u);
    for (size_t b = 0; b < n; ++b) {
        const size_t bx = (b % 8u) * n;
        const size_t by = (b / 8u) * n;
        for (size_t g = 0; g < n; ++g) {
            const size_t rowOff = (by + g) * static_cast<size_t>(kLutTexW);
            for (size_t r = 0; r < n; ++r) {
                const size_t srcOff = (b * n + g) * row + r * 3u;
                const size_t dstHi = (rowOff + bx + r) * 4u;
                const size_t dstLo = (rowOff + bx + r + 512u) * 4u;
                for (size_t c = 0; c < 3u; ++c) {
                    const int v = ClampI(vals[srcOff + c], 0, 65535);
                    outRgba[dstHi + c] = static_cast<uint8_t>((v >> 8) & 0xff);
                    outRgba[dstLo + c] = static_cast<uint8_t>(v & 0xff);
                }
                outRgba[dstHi + 3u] = 255u;
                outRgba[dstLo + 3u] = 255u;
            }
        }
    }
    return true;
}

struct GrainSig {
    int srcW = 0;
    int srcH = 0;
    int m = 0;
    std::vector<float> mats;
};

inline bool ParseGrainSig(const uint8_t* data, size_t size, GrainSig& out) {
    if (!data || size < 20u) return false;
    if (data[0] != 'F' || data[1] != 'C' || data[2] != 'G' || data[3] != 'S') return false;
    const uint32_t ver = ReadLeU32(data + 4);
    const uint32_t srcW = ReadLeU32(data + 8);
    const uint32_t srcH = ReadLeU32(data + 12);
    const uint32_t m = ReadLeU32(data + 16);
    if (ver != 1u || srcW == 0u || srcH == 0u || m != static_cast<uint32_t>(kGrainGrid)) return false;
    const size_t count = static_cast<size_t>(m) * static_cast<size_t>(m) * 9u;
    if (size < 20u + count * 2u) return false;

    out.srcW = static_cast<int>(srcW);
    out.srcH = static_cast<int>(srcH);
    out.m = static_cast<int>(m);
    out.mats.resize(count);
    for (size_t i = 0; i < count; ++i) {
        const uint16_t bits = static_cast<uint16_t>(
            static_cast<uint16_t>(data[20u + i * 2u]) |
            (static_cast<uint16_t>(data[20u + i * 2u + 1u]) << 8u));
        out.mats[i] = HalfToFloat(bits);
    }
    return true;
}

inline double SignedFreq(int idx, int n) {
    const int half = (n + 1) / 2;
    const int k = (idx < half) ? idx : (idx - n);
    return static_cast<double>(k) / static_cast<double>(n);
}

inline double Lanczos4Kernel(double x) {
    const double ax = std::abs(x);
    if (ax >= 4.0) return 0.0;
    if (ax < 1e-9) return 1.0;
    const double px = ax * 3.14159265358979323846;
    return (4.0 * std::sin(px) * std::sin(px * 0.25)) / (px * px);
}

inline std::vector<double> BuildGrainWindow() {
    constexpr double kPi2 = 6.28318530717958647692;
    std::vector<double> table(static_cast<size_t>(kGrainWindowLen), 0.0);
    for (int fIdx = 0; fIdx < kGrainWindowLen; ++fIdx) {
        const double freq = (static_cast<double>(fIdx) * 0.5) / 512.0;
        double acc = 0.0;
        for (int p = 0; p < 64; ++p) {
            const double phase = (static_cast<double>(p) + 0.5) / 64.0;
            double w[8]{};
            double wSum = 0.0;
            for (int k = 0; k < 8; ++k) {
                const double x = static_cast<double>(k - 3) - phase;
                const double wk = Lanczos4Kernel(x);
                w[k] = wk;
                wSum += wk;
            }
            double re = 0.0;
            double im = 0.0;
            for (int k = 0; k < 8; ++k) {
                const double x = static_cast<double>(k - 3) - phase;
                const double wn = w[k] / wSum;
                const double ang = kPi2 * freq * x;
                re += wn * std::cos(ang);
                im -= wn * std::sin(ang);
            }
            acc += re * re + im * im;
        }
        table[static_cast<size_t>(fIdx)] = acc / 64.0;
    }
    return table;
}

inline void Fft1D(std::vector<double>& re, std::vector<double>& im, int n, bool inverse) {
    int j = 0;
    for (int i = 1; i < n; ++i) {
        int bit = n >> 1;
        while ((j & bit) != 0) {
            j ^= bit;
            bit >>= 1;
        }
        j ^= bit;
        if (i < j) {
            std::swap(re[static_cast<size_t>(i)], re[static_cast<size_t>(j)]);
            std::swap(im[static_cast<size_t>(i)], im[static_cast<size_t>(j)]);
        }
    }
    constexpr double kTwoPi = 6.28318530717958647692;
    for (int len = 2; len <= n; len <<= 1) {
        const double ang = (kTwoPi / static_cast<double>(len)) * (inverse ? 1.0 : -1.0);
        const double wLenCos = std::cos(ang);
        const double wLenSin = std::sin(ang);
        const int half = len >> 1;
        for (int start = 0; start < n; start += len) {
            double wr = 1.0;
            double wi = 0.0;
            for (int k = 0; k < half; ++k) {
                const size_t i0 = static_cast<size_t>(start + k);
                const size_t i1 = static_cast<size_t>(start + k + half);
                const double ur = re[i0];
                const double ui = im[i0];
                const double vr = re[i1] * wr - im[i1] * wi;
                const double vi = re[i1] * wi + im[i1] * wr;
                re[i0] = ur + vr;
                im[i0] = ui + vi;
                re[i1] = ur - vr;
                im[i1] = ui - vi;
                const double nextWr = wr * wLenCos - wi * wLenSin;
                wi = wr * wLenSin + wi * wLenCos;
                wr = nextWr;
            }
        }
    }
    if (inverse) {
        const double invN = 1.0 / static_cast<double>(n);
        for (int i = 0; i < n; ++i) {
            re[static_cast<size_t>(i)] *= invN;
            im[static_cast<size_t>(i)] *= invN;
        }
    }
}

inline void Fft2D(std::vector<double>& re, std::vector<double>& im, int nx, int ny, bool inverse) {
    const size_t tmpSz = static_cast<size_t>(std::max(nx, ny));
    std::vector<double> tmpRe(tmpSz);
    std::vector<double> tmpIm(tmpSz);
    for (int y = 0; y < ny; ++y) {
        const size_t off = static_cast<size_t>(y) * static_cast<size_t>(nx);
        for (int x = 0; x < nx; ++x) {
            tmpRe[static_cast<size_t>(x)] = re[off + static_cast<size_t>(x)];
            tmpIm[static_cast<size_t>(x)] = im[off + static_cast<size_t>(x)];
        }
        Fft1D(tmpRe, tmpIm, nx, inverse);
        for (int x = 0; x < nx; ++x) {
            re[off + static_cast<size_t>(x)] = tmpRe[static_cast<size_t>(x)];
            im[off + static_cast<size_t>(x)] = tmpIm[static_cast<size_t>(x)];
        }
    }
    for (int x = 0; x < nx; ++x) {
        for (int y = 0; y < ny; ++y) {
            const size_t idx = static_cast<size_t>(y) * static_cast<size_t>(nx) + static_cast<size_t>(x);
            tmpRe[static_cast<size_t>(y)] = re[idx];
            tmpIm[static_cast<size_t>(y)] = im[idx];
        }
        Fft1D(tmpRe, tmpIm, ny, inverse);
        for (int y = 0; y < ny; ++y) {
            const size_t idx = static_cast<size_t>(y) * static_cast<size_t>(nx) + static_cast<size_t>(x);
            re[idx] = tmpRe[static_cast<size_t>(y)];
            im[idx] = tmpIm[static_cast<size_t>(y)];
        }
    }
}

inline std::vector<double> BuildResampleMatrix(double scale, int m, const std::vector<double>& window) {
    const size_t ms = static_cast<size_t>(m);
    std::vector<double> mat(static_cast<size_t>(kGrainGrid) * ms, 0.0);
    const int kMax = static_cast<int>(0.5 / scale) + 2;
    const size_t winMax = window.size() - 1u;
    for (int f = 0; f < kGrainGrid; ++f) {
        const double ff = SignedFreq(f, kGrainGrid);
        for (int k = -kMax; k <= kMax; ++k) {
            const double u = (ff + static_cast<double>(k)) * scale;
            const double au = std::abs(u);
            if (au > 0.5) continue;
            const double pos = (au / 0.5) * static_cast<double>(winMax);
            const size_t i0 = std::min(static_cast<size_t>(std::floor(pos)), winMax - 1u);
            const double frac = pos - static_cast<double>(i0);
            const double w = (1.0 - frac) * window[i0] + frac * window[i0 + 1u];
            if (w == 0.0) continue;
            double wrapped = std::fmod(u, 1.0);
            if (wrapped < 0.0) wrapped += 1.0;
            const double idxF = wrapped * static_cast<double>(m);
            const int iFloor = static_cast<int>(std::floor(idxF));
            const double t = idxF - static_cast<double>(iFloor);
            const int c0 = ((iFloor % m) + m) % m;
            const int c1 = (c0 + 1) % m;
            const size_t rowOff = static_cast<size_t>(f) * ms;
            mat[rowOff + static_cast<size_t>(c0)] += (1.0 - t) * w;
            mat[rowOff + static_cast<size_t>(c1)] += t * w;
        }
    }
    return mat;
}

class JavaRandom {
public:
    explicit JavaRandom(uint64_t seed)
        : state_((seed ^ 0x5DEECE66DULL) & ((1ULL << 48u) - 1ULL)) {}

    double nextGaussian() {
        if (hasNext_) {
            hasNext_ = false;
            return nextVal_;
        }
        double v1 = 0.0;
        double v2 = 0.0;
        double s = 0.0;
        do {
            v1 = 2.0 * nextDouble() - 1.0;
            v2 = 2.0 * nextDouble() - 1.0;
            s = v1 * v1 + v2 * v2;
        } while (s >= 1.0 || s == 0.0);
        const double mult = std::sqrt(-2.0 * std::log(s) / s);
        nextVal_ = v2 * mult;
        hasNext_ = true;
        return v1 * mult;
    }

private:
    uint32_t nextBits(int bits) {
        state_ = (state_ * 0x5DEECE66DULL + 0xBULL) & ((1ULL << 48u) - 1ULL);
        return static_cast<uint32_t>(state_ >> static_cast<unsigned>(48 - bits));
    }

    double nextDouble() {
        const uint64_t hi = static_cast<uint64_t>(nextBits(26)) << 27u;
        const uint64_t lo = static_cast<uint64_t>(nextBits(27));
        return static_cast<double>(hi + lo) / static_cast<double>(1ULL << 53u);
    }

    uint64_t state_;
    double nextVal_ = 0.0;
    bool hasNext_ = false;
};

inline int ComputeGrainTileT(float grainSize, int layerWidth) {
    const float s = std::max(grainSize * 0.75f, 0.5f);
    return std::max(16, static_cast<int>(static_cast<float>(layerWidth) * s));
}

inline bool SynthesizeGrain(
    const GrainSig& sig,
    int tileT,
    uint64_t seed,
    const std::vector<double>& window,
    int& outW,
    int& outH,
    std::vector<uint8_t>& outRgba) {
    if (sig.m != kGrainGrid || sig.srcW <= 0 || sig.srcH <= 0 ||
        sig.mats.size() < static_cast<size_t>(kGrainGrid * kGrainGrid * 9) ||
        window.size() != static_cast<size_t>(kGrainWindowLen)) {
        return false;
    }
    const int m = sig.m;
    const size_t ms = static_cast<size_t>(m);
    const float aspect = static_cast<float>(sig.srcW) / static_cast<float>(sig.srcH);
    const int tileT2 = std::max(8, static_cast<int>(std::rint(static_cast<double>(static_cast<float>(tileT) / aspect))));
    const double sx = static_cast<double>(tileT) / static_cast<double>(sig.srcW);
    const double sy = static_cast<double>(tileT2) / static_cast<double>(sig.srcH);

    const std::vector<double> wy = BuildResampleMatrix(sy, m, window);
    const std::vector<double> wx = BuildResampleMatrix(sx, m, window);

    // Separable resample of 3x3 spectral covariance grid: tmp[fy][fx][9]
    std::vector<double> tmp(static_cast<size_t>(kGrainGrid) * ms * 9u, 0.0);
    for (int fy = 0; fy < kGrainGrid; ++fy) {
        const size_t wyRow = static_cast<size_t>(fy) * ms;
        const size_t dstRow = static_cast<size_t>(fy) * ms * 9u;
        for (int ky = 0; ky < m; ++ky) {
            const double w = wy[wyRow + static_cast<size_t>(ky)];
            if (w == 0.0) continue;
            const size_t srcRow = static_cast<size_t>(ky) * ms * 9u;
            const size_t len = ms * 9u;
            for (size_t i = 0; i < len; ++i) {
                tmp[dstRow + i] += static_cast<double>(sig.mats[srcRow + i]) * w;
            }
        }
    }

    std::vector<float> spec(static_cast<size_t>(kGrainGrid * kGrainGrid * 9), 0.0f);
    double acc9[9]{};
    const double sxy = sx * sy;
    for (int fy = 0; fy < kGrainGrid; ++fy) {
        const size_t tmpRow = static_cast<size_t>(fy) * ms * 9u;
        for (int fx = 0; fx < kGrainGrid; ++fx) {
            for (int c = 0; c < 9; ++c) acc9[c] = 0.0;
            const size_t wxRow = static_cast<size_t>(fx) * ms;
            for (int kx = 0; kx < m; ++kx) {
                const double w = wx[wxRow + static_cast<size_t>(kx)];
                if (w == 0.0) continue;
                const size_t srcOff = tmpRow + static_cast<size_t>(kx) * 9u;
                for (int c = 0; c < 9; ++c) acc9[c] += tmp[srcOff + static_cast<size_t>(c)] * w;
            }
            const size_t dstOff = static_cast<size_t>((fy * kGrainGrid + fx) * 9);
            for (int c = 0; c < 9; ++c) {
                spec[dstOff + static_cast<size_t>(c)] = static_cast<float>(acc9[c] * sxy);
            }
        }
    }

    int w = 16;
    while (w < tileT) w <<= 1;
    w = std::min(1024, w);
    int h = 16;
    while (h < tileT2) h <<= 1;
    h = std::min(1024, h);
    outW = w;
    outH = h;

    const size_t nPx = static_cast<size_t>(w) * static_cast<size_t>(h);
    std::array<std::vector<double>, 3> re;
    std::array<std::vector<double>, 3> im;
    JavaRandom rng(seed);
    for (size_t c = 0; c < 3u; ++c) {
        re[c].resize(nPx);
        im[c].assign(nPx, 0.0);
        for (size_t i = 0; i < nPx; ++i) {
            re[c][i] = rng.nextGaussian();
        }
    }
    for (size_t c = 0; c < 3u; ++c) {
        Fft2D(re[c], im[c], w, h, false);
    }

    double s9[9]{};
    for (int y = 0; y < h; ++y) {
        double fy = SignedFreq(y, h);
        fy = std::fmod(fy, 1.0);
        if (fy < 0.0) fy += 1.0;
        fy *= static_cast<double>(kGrainGrid);
        const int iy = static_cast<int>(std::floor(fy));
        const double ty = fy - static_cast<double>(iy);
        for (int x = 0; x < w; ++x) {
            double fx = SignedFreq(x, w);
            fx = std::fmod(fx, 1.0);
            if (fx < 0.0) fx += 1.0;
            fx *= static_cast<double>(kGrainGrid);
            const int ix = static_cast<int>(std::floor(fx));
            const double tx = fx - static_cast<double>(ix);

            for (int c = 0; c < 9; ++c) s9[c] = 0.0;
            for (int dy = 0; dy < 2; ++dy) {
                const double wyB = (dy == 0) ? (1.0 - ty) : ty;
                const int syIdx = ((iy + dy) % kGrainGrid + kGrainGrid) % kGrainGrid;
                for (int dx = 0; dx < 2; ++dx) {
                    const double wxB = (dx == 0) ? (1.0 - tx) : tx;
                    const double bw = wyB * wxB;
                    const int sxIdx = ((ix + dx) % kGrainGrid + kGrainGrid) % kGrainGrid;
                    const size_t sOff = static_cast<size_t>((syIdx * kGrainGrid + sxIdx) * 9);
                    for (int c = 0; c < 9; ++c) {
                        s9[c] += static_cast<double>(spec[sOff + static_cast<size_t>(c)]) * bw;
                    }
                }
            }

            // 3x3 Hermitian Cholesky: S = L * L^H
            const double l00 = std::sqrt(std::max(s9[0], 1e-9));
            const double l10r = s9[3] / l00;
            const double l10i = -s9[4] / l00;
            const double l11 = std::sqrt(std::max(s9[1] - (l10r * l10r + l10i * l10i), 1e-9));
            const double l20r = s9[5] / l00;
            const double l20i = -s9[6] / l00;
            const double l21r = (s9[7] - (l20r * l10r + l20i * l10i)) / l11;
            const double l21i = (-s9[8] - (l20i * l10r - l20r * l10i)) / l11;
            const double d2 = s9[2] - (l20r * l20r + l20i * l20i) - (l21r * l21r + l21i * l21i);
            const double l22 = std::sqrt(std::max(d2, 1e-9));

            const size_t idx = static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x);
            const double z0r = re[0][idx];
            const double z0i = im[0][idx];
            const double z1r = re[1][idx];
            const double z1i = im[1][idx];
            const double z2r = re[2][idx];
            const double z2i = im[2][idx];

            re[0][idx] = l00 * z0r;
            im[0][idx] = l00 * z0i;
            re[1][idx] = l10r * z0r - l10i * z0i + l11 * z1r;
            im[1][idx] = l10r * z0i + l10i * z0r + l11 * z1i;
            re[2][idx] = l20r * z0r - l20i * z0i + l21r * z1r - l21i * z1i + l22 * z2r;
            im[2][idx] = l20r * z0i + l20i * z0r + l21r * z1i + l21i * z1r + l22 * z2i;
        }
    }

    for (size_t c = 0; c < 3u; ++c) {
        Fft2D(re[c], im[c], w, h, true);
    }

    outRgba.resize(nPx * 4u);
    for (size_t i = 0; i < nPx; ++i) {
        const size_t off = i * 4u;
        for (size_t c = 0; c < 3u; ++c) {
            const double v = ClampD(std::rint(re[c][i] + 127.5), 0.0, 255.0);
            outRgba[off + c] = static_cast<uint8_t>(v);
        }
        outRgba[off + 3u] = 255u;
    }
    return true;
}

}  // namespace filmconvert

namespace timefx {

inline int64_t RoundFrameParam(float v) {
    if (!std::isfinite(v)) return 0;
    return static_cast<int64_t>(std::floor(static_cast<double>(v) + 0.5));
}

inline double QuadroInteiro(double x) {
    if (!std::isfinite(x)) return 0.0;
    const double r = std::rint(x);
    return (std::abs(x - r) <= 0.001) ? r : x;
}

inline int64_t FreezeShownFrame(int64_t q, float freezeFrames, float frameStart) {
    const int64_t n = std::max<int64_t>(1, RoundFrameParam(freezeFrames));
    const int64_t i = RoundFrameParam(frameStart);
    const int64_t d = q - i;
    int64_t k = d / n;
    if (d < 0) k -= 1;
    const int64_t res = i + k * n;
    return std::max(res, std::min<int64_t>(q, 0));
}

inline double CalcFreezeFrameSceneMs(
    double currentSceneMs,
    double startMs,
    double endMs,
    double originOffsetSec,
    float freezeFrames,
    float frameStart,
    float fps) {
    if (!std::isfinite(currentSceneMs)) return startMs;
    const double safeFps = (std::isfinite(fps) && fps > 0.0f) ? static_cast<double>(fps) : 30.0;
    const double frameDurUs = 1000000.0 / safeFps;
    const double localUs = (currentSceneMs - startMs) * 1000.0;
    const double origUs = std::isfinite(originOffsetSec) ? (originOffsetSec * 1000000.0) : 0.0;
    const int64_t q = static_cast<int64_t>(std::floor(QuadroInteiro((localUs + origUs) / frameDurUs)));
    const int64_t shownQ = FreezeShownFrame(q, freezeFrames, frameStart);
    const int64_t deltaQ = q - shownQ;
    double outSceneMs = currentSceneMs;
    if (deltaQ != 0) {
        const double outUs = std::ceil((QuadroInteiro(localUs / frameDurUs) - static_cast<double>(deltaQ)) * frameDurUs - 1e-6);
        outSceneMs = startMs + outUs * 0.001;
    }
    if (endMs > startMs) {
        outSceneMs = ClampD(outSceneMs, startMs, std::max(startMs, endMs - 0.5));
    }
    return outSceneMs;
}

inline int ClampChannelShift(float rawShift) {
    if (!std::isfinite(rawShift)) return 0;
    const int64_t rounded = RoundFrameParam(rawShift);
    return ClampI(static_cast<int>(rounded), -120, 120);
}

inline double CalcTimeWarpChannelSceneMs(
    double currentSceneMs,
    double startMs,
    double endMs,
    float rawShiftFrames,
    float fps) {
    if (!std::isfinite(currentSceneMs)) return startMs;
    const int shift = ClampChannelShift(rawShiftFrames);
    if (shift == 0) {
        return (endMs > startMs) ? ClampD(currentSceneMs, startMs, std::max(startMs, endMs - 0.5)) : currentSceneMs;
    }
    const double safeFps = (std::isfinite(fps) && fps > 0.0f) ? static_cast<double>(fps) : 30.0;
    const double frameDurUs = 1000000.0 / safeFps;
    const double localUs = std::max(0.0, (currentSceneMs - startMs) * 1000.0);
    const double durUs = (endMs > startMs) ? std::max(frameDurUs, (endMs - startMs) * 1000.0) : std::max(frameDurUs, localUs + frameDurUs);
    const int64_t qNow = static_cast<int64_t>(std::floor(QuadroInteiro((localUs + frameDurUs * 0.5) / frameDurUs)));
    const int64_t qMax = std::max<int64_t>(qNow, static_cast<int64_t>(std::floor(QuadroInteiro((durUs - 1.0) / frameDurUs))));
    const int64_t qTarget = std::clamp<int64_t>(qNow + static_cast<int64_t>(shift), 0, qMax);
    if (qTarget == qNow) {
        return (endMs > startMs) ? ClampD(currentSceneMs, startMs, std::max(startMs, endMs - 0.5)) : currentSceneMs;
    }
    double targetMs = startMs + (static_cast<double>(qTarget) * frameDurUs + 1.0) * 0.001;
    if (endMs > startMs) {
        targetMs = ClampD(targetMs, startMs, std::max(startMs, endMs - 0.5));
    }
    return targetMs;
}

}  // namespace timefx

namespace tilefx {

struct TileState {
    bool active = false;
    bool paddedApplied = false;
    float centro[2] = {0.5f, 0.5f};
    float tam[2] = {1.0f, 1.0f};
    float saida[2] = {1.0f, 1.0f};
    int espelhar = 0;
    float fase = 0.0f;
    int faseH = 0;
};

inline int DivBaixo(int a, int b) {
    if (b <= 0) return 0;
    const float fb = static_cast<float>(b);
    int k = static_cast<int>(std::floor(static_cast<float>(a) / fb));
    int r = a - k * b;
    k += static_cast<int>(std::floor(static_cast<float>(r) / fb));
    r = a - k * b;
    if (r < 0) k -= 1;
    else if (r >= b) k += 1;
    return k;
}

inline void DobrarPar(int g, int n, bool mirror, int& qa, int& ka, int& qb, int& kb) {
    const int sn = std::max(1, n);
    ka = DivBaixo(g, sn);
    const int q = g - ka * sn;
    int q2 = q + 1;
    kb = ka;
    if (q2 == sn) {
        q2 = 0;
        kb = ka + 1;
    }
    qa = (mirror && (ka & 1) != 0) ? (sn - 1 - q) : q;
    qb = (mirror && (kb & 1) != 0) ? (sn - 1 - q2) : q2;
}

inline int FoldMirror(int g, int n) {
    const int sn = std::max(1, n);
    const int k = DivBaixo(g, sn);
    const int q = g - k * sn;
    return ((k & 1) != 0) ? (sn - 1 - q) : q;
}

inline int FoldRepeat(int g, int n) {
    const int sn = std::max(1, n);
    const int k = DivBaixo(g, sn);
    return g - k * sn;
}

// bordes: 0=Stretch, 1=Transparent, 2=Repeat, 3=Mirror. Returns -1 when Transparent out of bounds.
inline int TransformEdgeCoord(int c, int inicio, int n, int bordas) {
    const int sn = std::max(1, n);
    const int rel = c - inicio;
    if (rel >= 0 && rel < sn) return c;
    if (bordas == 0) {
        return inicio + ClampI(rel, 0, sn - 1);
    }
    if (bordas == 2) {
        return inicio + FoldRepeat(rel, sn);
    }
    if (bordas == 3) {
        return inicio + FoldMirror(rel, sn);
    }
    return -1;
}

}  // namespace tilefx

}  // namespace nova_fx

