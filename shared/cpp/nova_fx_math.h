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
    float amount = 1.0f;
    float blurLens = 96.0f;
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

}  // namespace nova_fx
