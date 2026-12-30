#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace am::mblooks {

// ============================================================================
// Constants & Lookup Tables (verified 1:1 from Nova ContasDoLooks)
// ============================================================================

inline constexpr double kTx[34] = {
    0.0,   0.01,  0.025, 0.05,  0.075, 0.1,   0.125, 0.15,  0.175, 0.2,
    0.225, 0.25,  0.275, 0.3,   0.325, 0.35,  0.375, 0.4,   0.425, 0.45,
    0.475, 0.5,   0.55,  0.6,   0.65,  0.7,   0.75,  0.8,   0.85,  0.9,
    0.95,  1.0,   2.0,   4.0
};

inline constexpr double kTy[34] = {
    0.0,      0.00241,  0.004875, 0.0087,   0.01305,  0.0177,   0.022625, 0.02775,  0.031325, 0.0356,
    0.040275, 0.045,    0.05005,  0.0549,   0.059475, 0.06405,  0.068625, 0.0736,   0.079475, 0.08595,
    0.092625, 0.1015,   0.11165,  0.1152,   0.1248,   0.1351,   0.14625,  0.1592,   0.16915,  0.171,
    0.1767,   0.185,    0.37,     0.74
};

inline constexpr double kFaixasDoDll[8][4] = {
    {0.907, 0.963, 1.007, 1.048},
    {0.007, 0.048, 0.12,  0.152},
    {0.12,  0.152, 0.176, 0.229},
    {0.176, 0.229, 0.37,  0.445},
    {0.37,  0.445, 0.545, 0.613},
    {0.545, 0.613, 0.713, 0.753},
    {0.713, 0.753, 0.777, 0.823},
    {0.777, 0.823, 0.907, 0.963}
};

// IEEE-754 float bits 0x307ffffd (9.31322e-10f)
inline float ZeroHsl() {
    float v = 0.0f;
    const uint32_t bits = 0x307ffffdu;
    std::memcpy(&v, &bits, sizeof(v));
    return v;
}

inline constexpr float kPadroesSaturation[5] = {100.0f, 0.0f, 0.3086f, 0.6094f, 0.082f};
inline constexpr float kPadroesRangedSat[11] = {128.0f, 68.0f, 118.0f, 0.3f, 0.2f, 0.15f, 0.0f, 0.5719f, 0.5611f, 0.6094f, 0.0f};
inline constexpr float kPadroesMotor4Way[24] = {
    0.0f, 0.0f, 100.0f,
    50.0f, 50.0f, 50.0f, 100.0f,
    50.0f, 50.0f, 50.0f, 100.0f,
    50.0f, 50.0f, 50.0f, 100.0f,
    0.0f, 0.0f, 0.0f, 100.0f,
    50.0f, 50.0f, 0.0f, 0.0f, 0.0f
};
inline constexpr float kPadroesNegBleach[2] = {70.0f, -0.1f};
inline constexpr float kPadroesPrintBleach[2] = {50.0f, 1.0f};
inline constexpr float kPadroesTwoStrip[2] = {50.0f, 0.0f};
inline constexpr float kPadroesContrast[3] = {0.0f, 0.18f, 0.0f};
inline constexpr float kPadroesMotorSpotExposure[12] = {0.0f, 0.0f, 0.0f, 1.0f, 0.5f, 0.5f, 100.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f};
inline constexpr float kPadroesGradient[10] = {0.0f, 100.0f, 0.0f, -100.0f, 0.5f, 50.0f, 0.0f, 0.0f, 0.0f, 0.0f};
inline constexpr float kPadroesGradExposure[10] = {1.0f, 0.0f, -50.0f, 0.0f, 50.0f, 0.5f, 100.0f, 1.0f, 1.0f, 1.0f};
inline constexpr float kPadroesVignette[11] = {0.0f, 0.0f, 1.0f, 1.0f, 0.5f, 75.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f};
inline constexpr float kPadroesBlackWhite[3] = {0.2126f, 0.7152f, 0.0722f};
inline constexpr float kPadroesTelecine[3] = {5.0f, 40.0f, 1.0f};
inline constexpr float kPadroesFilmNeg[9] = {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 100.0f, 0.0f, 50.0f, 100.0f};
inline constexpr float kPadroesFilmPrint[10] = {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 100.0f, 0.0f, 0.0f, 50.0f, 100.0f};
inline constexpr float kPadroesChannelMixer[16] = {
    100.0f, 100.0f, 0.0f, 50.0f,
    0.2126f, 0.7152f, 0.0722f,
    1.0f, 0.0f, 0.0f,
    0.0f, 1.0f, 0.0f,
    0.0f, 0.0f, 1.0f
};
inline constexpr float kPadroesHaze[11] = {30.0f, 10.0f, 50.0f, -1.0f, 0.0f, 1.0f, 50.0f, 75.0f, 1.0f, 0.7f, 0.5f};
inline constexpr float kPadroesDiffusion[9] = {30.0f, 3.0f, 50.0f, 75.0f, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f};

struct Emulsao {
    const char* arquivo;
    bool pb;
    int tamanho;
    int contraste;
    int nivel;
};

inline constexpr Emulsao kEmulsoes[22] = {
    {"K5201_NORMAL_140904_01",   false,  5,  9, 19},
    {"K5205_NORMAL_140904_01",   false,  7,  9, 18},
    {"K5207_NORMAL_140904_01",   false,  5,  7, 13},
    {"K5218_NORMAL_141103_01",   false,  6,  9, 32},
    {"K5219_NORMAL_141103_01",   false,  5,  7, 28},
    {"K5229_NORMAL_140910_01",   false,  8, 11, 35},
    {"K5222_PUSH3_141008_01",    true,  50, 50, 50},
    {"K5231_PUSH2_141117_01",    true,  33, 33, 33},
    {"F8543_NORMAL_140904_01",   false,  4,  6,  9},
    {"F8546_NORMAL_140904_01",   false,  8, 11, 17},
    {"F8553_NORMAL_140910_01",   false,  8, 11, 17},
    {"F8573_NORMAL_140904_01",   false, 10, 14, 16},
    {"F8592_NORMAL_140904_01",   false,  9, 13, 14},
    {"F8621_NORMAL_140910_02",   false,  3,  5,  7},
    {"F8532_NORMAL_140910_01",   false,  9, 11, 13},
    {"P4300_NORMAL_140910_01",   false,  6,  9, 32},
    {"P4350_NORMAL_140910_01",   false,  7,  8, 33},
    {"P4400_NORMAL_140910_01",   false,  5, 11, 29},
    {"P4450_NORMAL_140910_01",   false,  7,  9, 27},
    {"P2000_NORMAL_140910_01",   true,  18, 18, 18},
    {"P2050_NORMAL_140910_01",   true,  16, 16, 16},
    {"P2100_NORMAL_140910_01",   true,  14, 14, 14},
};

inline constexpr Emulsao kEmulsoesDeCopia[4] = {
    {"PNT_K2383_140910_01",   false, 7,  9, 14},
    {"PNT_K2395_140910_01",   false, 9, 11, 18},
    {"PNT_F3510_140910_01",   false, 7,  9, 11},
    {"PNT_F3521XD_140910_01", false, 6,  7,  9},
};

inline constexpr Emulsao kSemEmulsao = {"", false, 8, 11, 35};

// ============================================================================
// Small Math Helpers
// ============================================================================

inline double ParamAt(const std::vector<float>& params, size_t idx) {
    return (idx < params.size()) ? static_cast<double>(params[idx]) : 0.0;
}

template <size_t N>
inline double ParamWithDef(const std::vector<float>& params, size_t idx, const float (&def)[N]) {
    if (idx < params.size()) return static_cast<double>(params[idx]);
    return (idx < N) ? static_cast<double>(def[idx]) : 0.0;
}

inline double ClampD(double v, double lo, double hi) {
    return std::max(lo, std::min(hi, v));
}

inline float ClampF(float v, float lo, float hi) {
    return std::max(lo, std::min(hi, v));
}

inline double MixD(double a, double b, double t) {
    return a + (b - a) * t;
}

/** Return whether a Looks tool code executes in video/sRGB color space. */
inline bool IsMbLooksVideoTool(const std::string& code) {
    return code == "lenv" || code == "csm2" || code == "cmix" || code == "Clar" ||
           code == "cosm" || code == "crv2" || code == "huer" || code == "csta" ||
           code == "duto" || code == "huey" || code == "husa" || code == "pop2" ||
           code == "mjo2" || code == "lgg2" || code == "logc" || code == "look" ||
           code == "mojo" || code == "shad" || code == "popt" || code == "reno" ||
           code == "rhsl" || code == "sspc" || code == "test";
}

inline float MeiaParaFloat(int h) {
    const int exp = (h >> 10) & 31;
    const int mant = h & 1023;
    if (exp == 0) {
        return static_cast<float>(mant) * 5.960464477539063e-8f;
    }
    const uint32_t bits = (static_cast<uint32_t>(exp + 112) << 23) | (static_cast<uint32_t>(mant) << 13);
    float f = 0.0f;
    std::memcpy(&f, &bits, sizeof(f));
    return f;
}

/** Build the 128x248 RGBA32F g^2.2 and g^(1/2.2) high/low split table for Colorista (`uPotencia`). */
inline std::vector<float> BuildPotenciaTable() {
    constexpr int kCount = 31744; // 128 * 248
    std::vector<float> out(static_cast<size_t>(kCount) * 4u, 0.0f);
    for (int i = 0; i < kCount; ++i) {
        const double v = static_cast<double>(MeiaParaFloat(i));
        const double p22 = std::pow(v, 2.2);
        const float f22 = static_cast<float>(p22);
        const double pInv = std::pow(v, 0.45454543828964233);
        const float fInv = static_cast<float>(pInv);
        const size_t base = static_cast<size_t>(i) * 4u;
        out[base + 0] = f22;
        out[base + 1] = static_cast<float>(p22 - static_cast<double>(f22));
        out[base + 2] = fInv;
        out[base + 3] = static_cast<float>(pInv - static_cast<double>(fInv));
    }
    return out;
}

inline int GrainSeedFiln(int frameIndex) {
    return (frameIndex + 1) * 268676;
}

inline int GrainSeedFilp(int frameIndex) {
    return (frameIndex + 1) * 123456;
}

inline float TamanhoDoBlur(float r) {
    const float clamped = std::min(4.0f, r);
    for (int i = 1; i < 34; ++i) {
        if (static_cast<float>(kTx[i]) > clamped) {
            const double t = (static_cast<double>(clamped) - kTx[i - 1]) / (kTx[i] - kTx[i - 1]);
            return static_cast<float>(MixD(kTy[i - 1], kTy[i], t));
        }
    }
    return 0.74f;
}

// ============================================================================
// Recursive Gaussian Coefficients (ContasDoLooks.gauss)
// ============================================================================

struct GaussParams {
    float a0 = 1.0f;
    float a1 = 0.0f;
    float a2 = 0.0f;
    float a3 = 0.0f;
    float b1 = 0.0f;
    float b2 = 0.0f;
    float coefP = 1.0f;
    float coefN = 0.0f;
};

inline GaussParams CalcGauss(double sigma) {
    const float s = std::max(0.1f, static_cast<float>(sigma));
    const float c = 1.695f / s;
    const float e = static_cast<float>(std::exp(-static_cast<double>(c)));
    const float b2 = static_cast<float>(std::exp(-2.0 * static_cast<double>(c)));
    const float b1 = e * -2.0f;
    const float oneMinusE = 1.0f - e;
    const float a0 = (oneMinusE * oneMinusE) / ((2.0f * c * e + 1.0f) - b2);
    const float a1 = (c - 1.0f) * a0 * e;
    const float a2 = (c + 1.0f) * a0 * e;
    const float a3 = -a0 * b2;
    const float normDenom = (1.0f - 2.0f * e) + b2;
    GaussParams g;
    g.a0 = a0;
    g.a1 = a1;
    g.a2 = a2;
    g.a3 = a3;
    g.b1 = b1;
    g.b2 = b2;
    g.coefP = (a1 + a0) / normDenom;
    g.coefN = (a3 + a2) / normDenom;
    return g;
}

// ============================================================================
// Curve & Spline Internals (Curves, Colorista, Mojo II, HSL Colors, 4-Way)
// ============================================================================

namespace detail {

struct CurvaDePontos {
    std::vector<std::array<double, 2>> pts;
    std::vector<std::array<double, 2>> alcas;
};

inline float Tensao(float x0, float x1, float y0, float y1) {
    if (y0 == y1 || x0 == x1) return 0.5f;
    const double dx = std::fabs(static_cast<double>(x0) - static_cast<double>(x1));
    const double dy = std::fabs(static_cast<double>(y0) - static_cast<double>(y1));
    const float r = static_cast<float>(dx / dy);
    if (r < 0.2f) return 0.2f;
    return (0.5f > r) ? r : 0.5f;
}

inline void Alcas(double x0, double y0, double x1, double y1, double x2, double y2,
                  std::array<double, 2>& outPrev, std::array<double, 2>& outNext) {
    const float fx0 = static_cast<float>(x0);
    const float fy0 = static_cast<float>(y0);
    const float fx1 = static_cast<float>(x1);
    const float fy1 = static_cast<float>(y1);
    const float fx2 = static_cast<float>(x2);
    const float fy2 = static_cast<float>(y2);
    const float t0 = Tensao(fx0, fx1, fy0, fy1);
    const float t1 = Tensao(fx1, fx2, fy1, fy2);
    const float d0 = static_cast<float>(std::sqrt(std::pow(fx1 - fx0, 2.0) + std::pow(fy1 - fy0, 2.0)));
    const float d1 = static_cast<float>(std::sqrt(std::pow(fx2 - fx1, 2.0) + std::pow(fy2 - fy1, 2.0)));
    const float dSum = d0 + d1;
    const float kPrev = (dSum != 0.0f) ? (t0 * d0 / dSum) : 0.0f;
    const float kNext = (dSum != 0.0f) ? (t1 - (d0 * t1 / dSum)) : 0.0f;
    const float dx = fx0 - fx2;
    const float dy = fy0 - fy2;
    outPrev = {static_cast<double>(dx * kPrev + fx1), static_cast<double>(dy * kPrev + fy1)};
    outNext = {static_cast<double>(fx1 - dx * kNext), static_cast<double>(fy1 - dy * kNext)};
}

inline CurvaDePontos BuildCurvaDePontos(const std::vector<std::array<double, 2>>& rawPts) {
    CurvaDePontos out;
    if (rawPts.empty() || rawPts[0][0] != 0.0) {
        out.pts.push_back({0.0, 0.0});
    }
    for (const auto& pt : rawPts) {
        const double ySum = pt[0] + pt[1];
        const double y = (ySum > 1.0) ? 1.0 : ((0.0 > ySum) ? 0.0 : ySum);
        out.pts.push_back({pt[0], y});
    }
    if (!out.pts.empty() && out.pts.back()[0] < 1.0) {
        out.pts.push_back({1.0, 1.0});
    }
    const size_t n = out.pts.size();
    if (n >= 3) {
        for (size_t i = 0; i + 2 < n; ++i) {
            std::array<double, 2> hPrev{}, hNext{};
            Alcas(out.pts[i][0], out.pts[i][1],
                  out.pts[i + 1][0], out.pts[i + 1][1],
                  out.pts[i + 2][0], out.pts[i + 2][1],
                  hPrev, hNext);
            out.alcas.push_back(hPrev);
            out.alcas.push_back(hNext);
        }
    }
    return out;
}

inline double Bezier(double p0, double p1, double p2, double p3, double t) {
    const double u = 1.0 - t;
    return std::pow(u, 3.0) * p0 + 3.0 * std::pow(u, 2.0) * t * p1 +
           3.0 * u * std::pow(t, 2.0) * p2 + std::pow(t, 3.0) * p3;
}

inline double AvaliarPontos(double x, const CurvaDePontos& cp) {
    const size_t nPts = cp.pts.size();
    if (nPts <= 2 || cp.alcas.empty()) {
        if (nPts == 2) {
            const double y0 = (cp.pts[0][0] == 0.0) ? cp.pts[0][1] : 0.0;
            const double y1 = (cp.pts[1][0] == 1.0) ? cp.pts[1][1] : 1.0;
            return ClampD(MixD(y0, y1, x), 0.0, 1.0);
        }
        return ClampD(x, 0.0, 1.0);
    }

    size_t prevIdx = 0;
    size_t nextIdx = 1;
    bool found = false;
    for (size_t i = 1; i < nPts; ++i) {
        if (x == cp.pts[i][0]) {
            return cp.pts[i][1];
        }
        if (cp.pts[i][0] > x) {
            prevIdx = i - 1;
            nextIdx = i;
            found = true;
            break;
        }
    }
    if (!found) {
        prevIdx = nPts - 1;
        nextIdx = nPts;
    }
    if (nextIdx == nPts) {
        --prevIdx;
        --nextIdx;
    }

    const double x0 = cp.pts[prevIdx][0];
    const double y0 = cp.pts[prevIdx][1];
    const double x3 = cp.pts[nextIdx][0];
    const double y3 = cp.pts[nextIdx][1];

    double c1x = 0.0, c1y = 0.0, c2x = 0.0, c2y = 0.0;
    constexpr double kTwoThirds = 0.6666666666666666;

    if (nextIdx == 1) {
        const float hx = static_cast<float>(cp.alcas[0][0]);
        const float hy = static_cast<float>(cp.alcas[0][1]);
        const float px0 = static_cast<float>(cp.pts[0][0]);
        const float py0 = static_cast<float>(cp.pts[0][1]);
        const float px1 = static_cast<float>(cp.pts[1][0]);
        const float py1 = static_cast<float>(cp.pts[1][1]);
        c1x = static_cast<double>(hx - px0) * kTwoThirds + static_cast<double>(px0);
        c1y = static_cast<double>(hy - py0) * kTwoThirds + static_cast<double>(py0);
        c2x = static_cast<double>(hx - px1) * kTwoThirds + static_cast<double>(px1);
        c2y = static_cast<double>(hy - py1) * kTwoThirds + static_cast<double>(py1);
    } else if (nextIdx == nPts - 1) {
        std::array<double, 2> hp{}, hn{};
        Alcas(cp.pts[nPts - 1][0], cp.pts[nPts - 1][1],
              cp.pts[nPts - 2][0], cp.pts[nPts - 2][1],
              cp.pts[nPts - 3][0], cp.pts[nPts - 3][1],
              hp, hn);
        const float hx = static_cast<float>(hp[0]);
        const float hy = static_cast<float>(hp[1]);
        const float pm2x = static_cast<float>(cp.pts[nPts - 2][0]);
        const float pm2y = static_cast<float>(cp.pts[nPts - 2][1]);
        const float pm1x = static_cast<float>(cp.pts[nPts - 1][0]);
        const float pm1y = static_cast<float>(cp.pts[nPts - 1][1]);
        c2x = static_cast<double>(hx - pm1x) * kTwoThirds + static_cast<double>(pm1x);
        c2y = static_cast<double>(hy - pm1y) * kTwoThirds + static_cast<double>(pm1y);
        c1x = static_cast<double>(hx - pm2x) * kTwoThirds + static_cast<double>(pm2x);
        c1y = static_cast<double>(hy - pm2y) * kTwoThirds + static_cast<double>(pm2y);
    } else {
        const size_t idxA = nextIdx * 2 - 3;
        const size_t idxB = nextIdx * 2 - 2;
        c1x = cp.alcas[idxA][0];
        c1y = cp.alcas[idxA][1];
        c2x = cp.alcas[idxB][0];
        c2y = cp.alcas[idxB][1];
    }

    const double dx = x3 - x0;
    double t = (dx != 0.0) ? ((x - x0) / dx) : 0.0;
    double bx = Bezier(x0, c1x, c2x, x3, t);
    constexpr double kTol = 1.0 / 1023.0;
    constexpr double kStep = 1.0 / 2046.0;
    const double dy = (y3 > y0) ? (y3 - y0) : (y0 - y3);
    const int minIter = static_cast<int>(std::max(dx / kTol, dy / kTol));
    for (int iter = 0; iter < 100000; ++iter) {
        const double err = (x > bx) ? (x - bx) : (bx - x);
        if (err <= kTol && minIter <= 0) break;
        const double tNext = (x > bx) ? (t + kStep) : (t - kStep);
        if (tNext < 0.0 || tNext > 1.0) break;
        t = tNext;
        bx = Bezier(x0, c1x, c2x, x3, t);
    }
    return ClampD(Bezier(y0, c1y, c2y, y3, t), 0.0, 1.0);
}

inline double Puxar(double c, double mid, double lo, double hi, double expPos, double expNeg) {
    if (c > 0.0) {
        return (mid - lo) * std::pow(std::pow(2.0, -c), expPos) + lo;
    }
    if (c < 0.0) {
        return (mid - hi) * std::pow(std::pow(2.0, c), expNeg) + hi;
    }
    return mid;
}

inline std::array<double, 6> PontosReguas(double cCon, double cSh, double cMi, double cHi, const double pOff[5]) {
    const double b0_con = Puxar(cCon, 1.0 / 6.0, 0.0, 0.5, 1.0, 0.4);
    const double b0_sh  = Puxar(cSh,  b0_con,    1.0, 0.0, 0.2, 0.4);
    const double r0     = Puxar(cMi,  b0_sh,     1.0, 0.0, 0.2, 1.0) + pOff[0];

    const double b1_con = Puxar(cCon, 1.0 / 3.0, 0.0, 0.5, 0.5, 0.8);
    const double b1_sh  = Puxar(cSh,  b1_con,    1.0, 0.0, 0.7, 0.8);
    const double r1     = Puxar(cMi,  b1_sh,     1.0, 0.0, 0.2, 0.5) + pOff[1];

    const double b2_sh  = Puxar(cSh,  0.5,       1.0, 0.0, 1.0, 0.8);
    const double b2_mi  = Puxar(cMi,  b2_sh,     1.0, 0.0, 0.08, 0.05);
    const double r2     = Puxar(cHi,  b2_mi,     1.0, 0.0, 0.05, 0.08) + pOff[2];

    const double b3_con = Puxar(cCon, 2.0 / 3.0, 1.0, 0.5, 0.5, 0.8);
    const double b3_sh  = Puxar(cSh,  b3_con,    1.0, 0.0, 0.7, 0.5);
    const double r3     = Puxar(cHi,  b3_sh,     1.0, 0.0, 0.5, 0.2) + pOff[3];

    const double b4_con = Puxar(cCon, 5.0 / 6.0, 1.0, 0.5, 1.0, 0.4);
    const double b4_sh  = Puxar(cSh,  b4_con,    1.0, 0.0, 0.4, 0.1);
    const double r4     = Puxar(cHi,  b4_sh,     1.0, 0.0, 1.0, 0.2) + pOff[4];

    return {
        ClampD(r0, 0.0, 1.0),
        ClampD(r1, 0.0, 1.0),
        ClampD(r2, 0.0, 1.0),
        ClampD(r3, 0.0, 1.0),
        ClampD(r4, 0.0, 1.0),
        1.0
    };
}

inline double AvaliarReguas(double x, const std::array<double, 6>& r) {
    constexpr double kInv12 = 1.0 / 12.0;
    constexpr double kInv6  = 1.0 / 6.0;
    const double pos = (x - kInv12) / kInv6;
    int seg = static_cast<int>(pos);
    if (seg >= 5) seg = 4;
    double b0 = 0.0;
    double pMid = 0.0;
    double b1 = 0.0;
    if (seg > 0) {
        pMid = r[static_cast<size_t>(seg)];
        b0 = (pMid + r[static_cast<size_t>(seg - 1)]) * 0.5;
        b1 = (r[static_cast<size_t>(seg + 1)] + pMid) * 0.5;
    } else {
        seg = 0;
        pMid = r[0];
        b0 = pMid * 0.5;
        b1 = (r[1] + pMid) * 0.5;
    }

    double y = 0.0;
    if (x < kInv12) {
        y = (x / kInv12) * b0;
    } else if (x > 11.0 / 12.0) {
        y = MixD(b1, 1.0, (x - (11.0 / 12.0)) / kInv12);
    } else {
        const double u = pos - static_cast<double>(seg);
        const double om = 1.0 - u;
        y = (om * om) * b0 + (2.0 * u * om) * pMid + (u * u) * b1;
    }
    return ClampD(y, 0.0, 1.0);
}

struct CurveMakerResult {
    std::vector<float> tabela; // 1024 * 4 floats (R, G, B, 0)
    float fim[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    float incl[4] = {1.0f, 1.0f, 1.0f, 1.0f};
};

inline CurveMakerResult RunCurveMaker(const float p161[161]) {
    struct GroupData {
        std::array<double, 6> reguas;
        CurvaDePontos pontos;
    };
    std::vector<GroupData> groups(4);
    for (int g = 0; g < 4; ++g) {
        double pOff[5];
        for (int k = 0; k < 5; ++k) {
            pOff[k] = static_cast<double>(p161[g * 9 + 4 + k]);
        }
        groups[static_cast<size_t>(g)].reguas = PontosReguas(
            static_cast<double>(p161[g * 9 + 0]),
            static_cast<double>(p161[g * 9 + 1]),
            static_cast<double>(p161[g * 9 + 2]),
            static_cast<double>(p161[g * 9 + 3]),
            pOff);

        const int base = g * 31;
        const int cnt = std::min(std::max(0, static_cast<int>(p161[base + 37])), 15);
        std::vector<std::array<double, 2>> raw;
        raw.reserve(static_cast<size_t>(cnt));
        for (int i = 0; i < cnt; ++i) {
            raw.push_back({
                static_cast<double>(p161[base + 38 + i * 2]),
                static_cast<double>(p161[base + 39 + i * 2])
            });
        }
        groups[static_cast<size_t>(g)].pontos = BuildCurvaDePontos(raw);
    }

    const float gammaSpace = p161[36];
    const double gD = static_cast<double>(gammaSpace);
    const double invGD = static_cast<double>(1.0f / gammaSpace);

    auto evalCanais = [&](double xGamma) -> std::array<double, 3> {
        double cVals[4];
        for (int g = 0; g < 4; ++g) {
            const double pVal = AvaliarPontos(xGamma, groups[static_cast<size_t>(g)].pontos);
            cVals[g] = AvaliarReguas(pVal, groups[static_cast<size_t>(g)].reguas);
        }
        const double masterRatio = (cVals[0] + 1.0) / (xGamma + 1.0);
        return {
            std::pow((cVals[1] + 1.0) * masterRatio - 1.0, invGD),
            std::pow((cVals[2] + 1.0) * masterRatio - 1.0, invGD),
            std::pow((cVals[3] + 1.0) * masterRatio - 1.0, invGD)
        };
    };

    CurveMakerResult res;
    res.tabela.assign(4096u, 0.0f);
    for (int i = 0; i < 1024; ++i) {
        const double u = static_cast<double>(i) / 1023.0;
        const auto c = evalCanais(std::pow(u, gD));
        res.tabela[static_cast<size_t>(i * 4 + 0)] = static_cast<float>(c[0]);
        res.tabela[static_cast<size_t>(i * 4 + 1)] = static_cast<float>(c[1]);
        res.tabela[static_cast<size_t>(i * 4 + 2)] = static_cast<float>(c[2]);
    }
    const auto cLo = evalCanais(std::pow(11.0 / 12.0, gD));
    const auto cHi = evalCanais(std::pow(1.0, gD));
    const float slope = static_cast<float>(cHi[0] - cLo[0]) / (1.0f / 12.0f);
    res.fim[0] = res.tabela[4092];
    res.fim[1] = res.tabela[4093];
    res.fim[2] = res.tabela[4094];
    res.fim[3] = 1.0f;
    res.incl[0] = slope;
    res.incl[1] = slope;
    res.incl[2] = slope;
    res.incl[3] = 1.0f;
    return res;
}

inline CurveMakerResult RunCurvaLooks(const double p36[36]) {
    std::array<std::array<double, 12>, 4> am{};
    for (int g = 0; g < 4; ++g) {
        const int base = g * 9;
        double pOff[5] = {p36[base + 4], p36[base + 5], p36[base + 6], p36[base + 7], p36[base + 8]};
        const auto pts = PontosReguas(p36[base + 0], p36[base + 1], p36[base + 2], p36[base + 3], pOff);
        am[static_cast<size_t>(g)] = {
            pts[0] * 0.5,             pts[0],
            (pts[1] + pts[0]) * 0.5,  pts[1],
            (pts[2] + pts[1]) * 0.5,  pts[2],
            (pts[3] + pts[2]) * 0.5,  pts[3],
            (pts[4] + pts[3]) * 0.5,  pts[4],
            (pts[5] + pts[4]) * 0.5,  pts[5]
        };
    }

    auto comMestre = [&](const std::array<double, 12>& ch, const std::array<double, 12>& ms) {
        std::array<double, 12> out = ch;
        const std::pair<int, double> nodes[4] = {
            {1, 1.0 / 6.0}, {3, 1.0 / 3.0}, {7, 2.0 / 3.0}, {9, 5.0 / 6.0}
        };
        for (const auto& [idx, nom] : nodes) {
            out[static_cast<size_t>(idx)] = std::min(1.0, (ms[static_cast<size_t>(idx)] / nom) * ch[static_cast<size_t>(idx)]);
        }
        out[5] = std::min(1.0, (ms[5] * 2.0) * ch[5]);
        out[11] = 1.0;
        out[0] = out[1] * 0.5;
        out[2] = (out[1] + out[3]) * 0.5;
        out[4] = (out[3] + out[5]) * 0.5;
        out[6] = (out[5] + out[7]) * 0.5;
        out[8] = (out[7] + out[9]) * 0.5;
        out[10] = (out[9] + out[11]) * 0.5;
        return out;
    };

    const std::array<std::array<double, 12>, 3> canais = {
        comMestre(am[1], am[0]),
        comMestre(am[2], am[0]),
        comMestre(am[3], am[0])
    };

    CurveMakerResult res;
    constexpr double kInv12 = 1.0 / 12.0;
    for (int c = 0; c < 3; ++c) {
        res.fim[c] = static_cast<float>(canais[static_cast<size_t>(c)][11]);
        res.incl[c] = static_cast<float>((canais[static_cast<size_t>(c)][11] - canais[static_cast<size_t>(c)][10]) / kInv12);
    }
    res.fim[3] = 1.0f;
    res.incl[3] = 1.0f;

    res.tabela.assign(4096u, 0.0f);
    double pos = 0.0;
    const double step = 6.0 / 1023.0;
    for (int i = 0; i < 1024; ++i) {
        for (int c = 0; c < 3; ++c) {
            const auto& arr = canais[static_cast<size_t>(c)];
            double y = 0.0;
            if (pos < 0.5) {
                y = (pos * 2.0) * arr[0];
            } else if (pos < 5.5) {
                const double rel = pos - 0.5;
                const int seg = static_cast<int>(std::floor(rel));
                const double t = rel - static_cast<double>(seg);
                const double om = 1.0 - t;
                y = (om * om) * arr[static_cast<size_t>(seg * 2)] +
                    (2.0 * t * om) * arr[static_cast<size_t>(seg * 2 + 1)] +
                    (t * t) * arr[static_cast<size_t>(seg * 2 + 2)];
            } else {
                y = MixD(arr[10], arr[11], (pos - 5.5) * 2.0);
            }
            res.tabela[static_cast<size_t>(i * 4 + c)] = static_cast<float>(y);
        }
        pos += step;
    }
    return res;
}

inline double PesoHsl(double h, const double f[4]) {
    const double f0 = f[0];
    double s = 0.0;
    double cur = f0;
    int idx = 0;
    while (true) {
        double d = h - cur;
        if (d < -0.5) d += 1.0;
        else if (d > 0.5) d -= 1.0;
        if (d <= 0.0) break;
        ++idx;
        const double next = f[idx];
        const double norm = d / (next - cur);
        if (norm <= 1.0) {
            s += norm;
            break;
        }
        s += 1.0;
        if (idx >= 3) break;
        cur = next;
    }
    if (s <= 0.0) return 0.0;
    if (s < 1.0) return (3.0 - 2.0 * s) * (s * s);
    if (s < 2.0) return 1.0;
    if (s < 3.0) {
        const double u = 3.0 - s;
        return (3.0 - 2.0 * u) * (u * u);
    }
    return 0.0;
}

inline float VoltaHsl(float d) {
    if (d > 0.5f) return d - 1.0f;
    if (d < -0.5f) return d + 1.0f;
    return d;
}

inline int ValeHsl(const float hArr[1024], int start) {
    const float first = hArr[start];
    float minVal = first;
    int minIdx = start;
    int idx = start;
    for (int step = 0; step < 1024; ++step) {
        const float cur = hArr[idx];
        if (static_cast<double>(VoltaHsl(cur - first)) > 1e-6) {
            return minIdx;
        }
        if (VoltaHsl(minVal - cur) > 0.0f) {
            minVal = cur;
            minIdx = idx;
        }
        idx = (idx + 1) & 1023;
    }
    return minIdx;
}

inline void AchatarHsl(float hArr[1024], int start, int end) {
    const float h0 = hArr[start];
    const float h1 = hArr[end];
    const float wrap = (h1 > h0) ? 0.0f : 1.0f;
    float mid = ((h0 + wrap) + h1) * 0.5f;
    if (mid >= 1.0f) mid -= 1.0f;

    int lWalk = start + 1024;
    int lIdx = start;
    while (lWalk > start) {
        const int wrapIdx = lWalk & 1023;
        if (VoltaHsl(mid - hArr[wrapIdx]) <= 1e-6f) break;
        --lWalk;
        lIdx = wrapIdx;
    }

    int rWalk = end;
    int rIdx = end;
    const int rLimit = end + 1024;
    while (rWalk < rLimit) {
        const int wrapIdx = rWalk & 1023;
        if (VoltaHsl(hArr[wrapIdx] - mid) <= 1e-6f) break;
        ++rWalk;
        rIdx = wrapIdx;
    }

    int spanEnd = (rIdx >= lIdx) ? rIdx : (rIdx + 1024);
    for (int i = lIdx;; ++i) {
        hArr[i & 1023] = mid;
        if (i == spanEnd) break;
    }
}

inline void DesdobrarHsl(float hArr[1024]) {
    float prev = hArr[0];
    int cur = 1;
    int runStart = 0;
    bool found = false;
    for (int step = 0; step < 1024; ++step) {
        const float v = hArr[cur];
        if (VoltaHsl(v - prev) > 1e-6f) {
            found = true;
            break;
        }
        runStart = cur;
        cur = (cur + 1) & 1023;
        prev = v;
    }
    if (!found) runStart = 0;

    int lastFlat = -1;
    for (int iter = 0; iter < 12; ++iter) {
        float a = hArr[runStart];
        int nxt = (runStart + 1) & 1023;
        bool dipped = false;
        for (int s = 0; s < 1024; ++s) {
            const float b = hArr[nxt];
            if (-VoltaHsl(b - a) > 1e-6f) {
                if (runStart <= lastFlat) return;
                const int end = ValeHsl(hArr, runStart);
                AchatarHsl(hArr, runStart, end);
                lastFlat = runStart;
                runStart = end;
                dipped = true;
                break;
            }
            runStart = nxt;
            nxt = (nxt + 1) & 1023;
            a = b;
        }
        if (!dipped) return;
    }
}

inline std::vector<float> AmostrasDaSatEq(const float vals[7], bool ehSat) {
    float xs[7];
    for (int i = 0; i < 7; ++i) xs[i] = static_cast<float>(i) / 6.0f;
    const int segs = 6;
    const float hStep = (1.0f / static_cast<float>(segs)) * 0.33f;
    float cx[21]{};
    float cy[21]{};
    for (int i = 0; i < 7; ++i) {
        const float v = vals[i];
        const float vPrev = (i > 0) ? vals[i - 1] : (v - (vals[i + 1] - v));
        const float vNext = (i < segs)
            ? vals[i + 1]
            : (ehSat ? v : (v + (v - vals[i - 1])));
        const float dPrev = (vPrev - v) * 0.33f;
        const float dNext = (vNext - v) * 0.33f;
        const float m = (dPrev + dNext) * 0.5f;
        float tL = dPrev - m;
        float tR = dNext - m;
        float sPrev = vPrev - v;
        float sNext = vNext - v;
        if (sPrev < 0.0f) sPrev = -sPrev;
        if (sNext < 0.0f) sNext = -sNext;
        const float sMin = std::min(sPrev, sNext);
        const float w = (sMin - 0.0f) / 0.18f;
        if (sMin <= 0.0f) {
            tL = 0.0f;
            tR = 0.0f;
        } else if (sMin < 0.18f) {
            tL = tL * w;
            tR = tR * w;
        }
        if (i == 0 && v < 0.0f) {
            const float f = (v - (-1.0f)) / 0.18f;
            if (v <= -1.0f) {
                tL = 0.0f;
            } else if (v < -0.82f) {
                tL = tL * f;
            }
            if (v <= -1.0f) {
                tR = 0.0f;
            } else if (v < -0.82f) {
                tR = tR * f;
            }
        } else if (v >= 0.0f) {
            const float f = (v - 0.82f) / 0.18f;
            if (v >= 1.0f) {
                tL = 0.0f;
                tR = 0.0f;
            } else if (v >= 0.82f) {
                tL = tL * (1.0f - f);
                tR = tR * (1.0f - f);
            }
        }
        const int b = i * 3;
        cx[b + 0] = xs[i] - hStep;
        cy[b + 0] = v + tL;
        cx[b + 1] = xs[i];
        cy[b + 1] = v;
        cx[b + 2] = xs[i] + hStep;
        cy[b + 2] = v + tR;
    }

    std::vector<float> out;
    out.reserve(1024);
    for (int seg = 0; seg < segs; ++seg) {
        const int b = seg * 3;
        const float p0x = cx[b + 1];
        const float p0y = cy[b + 1];
        const float p1y = cy[b + 2];
        const float p2y = cy[b + 3];
        const float p3x = cx[b + 4];
        const float p3y = cy[b + 4];
        const float span = std::min(1.0f, p3x) - std::max(0.0f, p0x);
        const float fCount = span * 1024.0f + 0.5f;
        const int iCount = static_cast<int>(fCount);
        const int n = std::max(iCount, 0);
        for (int k = 0; k < n; ++k) {
            const float t = static_cast<float>(static_cast<double>(k) / static_cast<double>(iCount));
            const float u = 1.0f - t;
            const float val = (u * u * u) * p0y + (3.0f * t * u * u) * p1y +
                              (3.0f * t * t * u) * p2y + (t * t * t) * p3y;
            out.push_back(val);
        }
    }
    out.push_back(cy[21 - 2]);
    return out;
}

inline std::vector<float> BuildSatEq(const std::vector<float>& params) {
    float c1In[7]{};
    float c2In[7]{};
    for (int i = 0; i < 7; ++i) {
        c1In[i] = static_cast<float>(ParamAt(params, static_cast<size_t>(202 + i)));
        c2In[i] = static_cast<float>(ParamAt(params, static_cast<size_t>(209 + i)));
    }
    const auto a1 = AmostrasDaSatEq(c1In, true);
    const auto a2 = AmostrasDaSatEq(c2In, false);
    const size_t n = std::min(a1.size(), a2.size());
    std::vector<float> tex(n * 4u, 0.0f);
    for (size_t i = 0; i < n; ++i) {
        tex[i * 4u + 0u] = std::max(0.0f, std::min(2.0f, a1[i] + 1.0f));
        tex[i * 4u + 1u] = std::max(0.0f, std::min(2.0f, a2[i] + 1.0f));
    }
    return tex;
}

inline std::array<std::array<float, 3>, 3> MatrizDeSaturacao(double s, const double w[3]) {
    const double oms = 1.0 - s;
    std::array<std::array<float, 3>, 3> m{};
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) {
            m[static_cast<size_t>(r)][static_cast<size_t>(c)] =
                static_cast<float>(w[c] * oms + ((r == c) ? s : 0.0));
        }
    }
    return m;
}

struct ElipseOut {
    float colU[3]{};
    float colV[3]{};
    float interno[2]{};
    float escala[2]{};
};

inline ElipseOut CalcElipseExact(double cx, double y0, double y1,
                                 double rx, double softFrac, double par, double innerFrac) {
    const double dCx = static_cast<double>(static_cast<float>(cx));
    const double dY0 = static_cast<double>(static_cast<float>(y0));
    const double dY1 = static_cast<double>(static_cast<float>(y1));
    const double dPar = static_cast<double>(static_cast<float>(par));
    double aLen = std::max(2.0, static_cast<double>(static_cast<float>(rx)) * dPar);
    const double mx = (dCx + dCx) * 0.5;
    const double my = (dY1 + dY0) * 0.5;
    const double dx = (dCx - mx) * dPar;
    const double dy = dY0 - my;
    double bLen = std::max(2.0, std::sqrt(dx * dx + dy * dy));
    const double minAxis = std::min(aLen, bLen);
    const double band = std::max(1.0, static_cast<double>(static_cast<float>(softFrac)) * 4.0 * minAxis);
    const double halfBand = band * 0.5;
    const double extraIn = innerFrac * halfBand;
    aLen = aLen - halfBand + extraIn;
    bLen = bLen - halfBand + extraIn;
    const double invOuterA = 1.0 / std::max(1.0, aLen + band);
    const double invOuterB = 1.0 / std::max(1.0, bLen + band);
    const double ix = ClampD(std::max(0.0, aLen) * invOuterA, 0.001, 0.999);
    const double iy = ClampD(std::max(0.0, bLen) * invOuterB, 0.001, 0.999);
    const double ang = std::atan2(dx, dy);
    const double cs = std::cos(ang);
    const double sn = std::sin(ang);

    ElipseOut out;
    out.colU[0] = static_cast<float>(dPar * cs * invOuterA);
    out.colU[1] = static_cast<float>((-sn) * invOuterA);
    out.colU[2] = static_cast<float>((((-my) * (-sn)) + (-mx * dPar * cs)) * invOuterA);
    out.colV[0] = static_cast<float>(dPar * sn * invOuterB);
    out.colV[1] = static_cast<float>(cs * invOuterB);
    out.colV[2] = static_cast<float>((((-my) * cs) + (-mx * dPar * sn)) * invOuterB);
    out.interno[0] = static_cast<float>(ix);
    out.interno[1] = static_cast<float>(iy);
    out.escala[0] = static_cast<float>(1.0 / (1.0 - ix));
    out.escala[1] = static_cast<float>(1.0 / (1.0 - iy));
    return out;
}

} // namespace detail

// ============================================================================
// Tool Calculator Results
// ============================================================================

struct CurvaRes {
    std::vector<float> tabela; // 1024*4
    float fim[4]{};
    float incl[4]{};
};

inline CurvaRes CalcCurves(const std::vector<float>& params) {
    float p[161]{};
    for (int i = 0; i < 161; ++i) {
        p[i] = (i == 36) ? 1.0f : static_cast<float>(ParamAt(params, static_cast<size_t>(i)));
    }
    const auto cm = detail::RunCurveMaker(p);
    CurvaRes out;
    out.tabela = cm.tabela;
    std::copy(cm.fim, cm.fim + 4, out.fim);
    std::copy(cm.incl, cm.incl + 4, out.incl);
    return out;
}

struct HslColorsRes {
    std::vector<float> tabela; // 1024*4
    bool matiz = false;
    bool saturacao = false;
    bool luminancia = false;
    bool vazia() const { return !matiz && !saturacao && !luminancia; }
};

inline HslColorsRes CalcHslColors(const std::vector<float>& params) {
    float hue[8]{}, sat[8]{}, lum[8]{};
    for (int i = 0; i < 8; ++i) {
        hue[i] = static_cast<float>(ParamAt(params, static_cast<size_t>(3 + i))) * 0.01f;
        sat[i] = static_cast<float>(ParamAt(params, static_cast<size_t>(11 + i))) * 0.01f;
        lum[i] = static_cast<float>(ParamAt(params, static_cast<size_t>(19 + i))) * 0.01f;
    }
    double hueShift[8]{};
    for (int i = 0; i < 8; ++i) {
        const double h = ClampD(static_cast<double>(hue[i]), -1.0, 1.0);
        const auto& f = kFaixasDoDll[i];
        const double delta = (h > 0.0) ? ((f[1] + f[2]) * 0.5 - f[0]) : (f[3] - (f[1] + f[2]) * 0.5);
        hueShift[i] = delta * h;
    }

    HslColorsRes res;
    res.tabela.assign(4096u, 0.0f);
    for (int i = 0; i < 1024; ++i) {
        const double baseH = static_cast<double>(i) * (1.0 / 1024.0);
        double hSum = baseH;
        double sSum = 0.0;
        double lSum = 0.0;
        for (int b = 0; b < 8; ++b) {
            const double w = detail::PesoHsl(baseH, kFaixasDoDll[b]);
            hSum += hueShift[b] * w;
            sSum += static_cast<double>(sat[b]) * w;
            lSum += static_cast<double>(lum[b]) * w;
        }
        if (hSum < 0.0) hSum += 1.0;
        if (hSum >= 1.0) hSum -= 1.0;
        const size_t idx = static_cast<size_t>(i * 4);
        res.tabela[idx + 0] = static_cast<float>(hSum);
        res.tabela[idx + 1] = static_cast<float>(sSum);
        res.tabela[idx + 2] = static_cast<float>(lSum);
    }

    float hOnly[1024];
    for (int i = 0; i < 1024; ++i) hOnly[i] = res.tabela[static_cast<size_t>(i * 4)];
    detail::DesdobrarHsl(hOnly);
    for (int i = 0; i < 1024; ++i) res.tabela[static_cast<size_t>(i * 4)] = hOnly[i];

    const float z = ZeroHsl();
    for (float& v : res.tabela) {
        if (std::fabs(v) < z) v = 0.0f;
    }
    for (int i = 0; i < 8; ++i) {
        if (hue[i] != 0.0f) res.matiz = true;
        if (sat[i] != 0.0f) res.saturacao = true;
        if (lum[i] != 0.0f) res.luminancia = true;
    }
    return res;
}

struct ColoristaRes {
    bool rodas = false;
    float lggForca = 1.0f;
    float lggGanho = 1.0f;
    float lggA[3]{};
    float lggGain[3]{};
    float lggGama[3]{};
    float lggM1[3]{};
    float lggInvG[3]{};
    float lggK[3]{};
    float lggR8[3]{};
    float lggR9[3]{};
    bool expo = false;
    float expoGanho = 1.0f;
    bool tt = false;
    float tt0[4]{};
    float tt1[4]{};
    float tt2[4]{};
    HslColorsRes hsl;
    bool rot = false;
    float rotV = 0.0f;
    bool sat = false;
    float satV = 1.0f;
    bool cont = false;
    std::vector<float> curvaC;
    float contFim[4]{};
    float contIncl[4]{};
    bool curvasOn = false;
    std::vector<float> curvas;
    float curvasFim[4]{};
    float curvasIncl = 1.0f;
    bool satEq = false;
    std::vector<float> satEqT;
    bool mistura = false;
    float misturaS = 1.0f;
};

inline ColoristaRes CalcColorista(const std::vector<float>& params) {
    ColoristaRes out;
    float lift[3]{}, gamma[3]{}, gain[3]{};
    bool allOne = true;
    for (int i = 0; i < 3; ++i) {
        const size_t liftIdx = static_cast<size_t>(3 + i);
        const size_t gammaIdx = static_cast<size_t>(6 + i);
        const size_t gainIdx = static_cast<size_t>(9 + i);
        lift[i] = (liftIdx < params.size()) ? params[liftIdx] : 1.0f;
        gamma[i] = std::max(0.1f, (gammaIdx < params.size()) ? params[gammaIdx] : 1.0f);
        gain[i] = (gainIdx < params.size()) ? params[gainIdx] : 1.0f;
        if (lift[i] != 1.0f || gamma[i] != 1.0f || gain[i] != 1.0f) allOne = false;
    }
    out.rodas = !allOne;
    out.lggForca = static_cast<float>(ParamAt(params, 1)) * 0.01f;
    out.lggGanho = static_cast<float>(std::pow(2.0, ParamAt(params, 2)));
    for (int i = 0; i < 3; ++i) {
        out.lggA[i] = lift[i] - 1.0f;
        out.lggGain[i] = gain[i];
        out.lggGama[i] = gamma[i];
        out.lggM1[i] = 2.0f - lift[i];
        out.lggInvG[i] = 1.0f / gamma[i];
        out.lggK[i] = std::max(1.0f - gamma[i], 0.0f) * 0.9f;
        out.lggR8[i] = 1.0f / (1.0f - out.lggK[i]);
        out.lggR9[i] = 1.0f / (out.lggK[i] - 1.0f);
    }

    const double expVal = ParamAt(params, 2);
    out.expo = (!out.rodas && expVal != 0.0);
    out.expoGanho = static_cast<float>(std::pow(2.0, expVal / 2.2));

    // tempTint(params[216], params[217]) (ContasDoLooks L5500..5680)
    const double tTemp = static_cast<double>(static_cast<float>(ParamAt(params, 216) * 0.01));
    const double tTint = static_cast<double>(static_cast<float>(ParamAt(params, 217) * 0.01));
    out.tt = (tTemp != 0.0 || tTint != 0.0 || static_cast<float>(expVal) != 0.0f);
    const double angle = -0.20943951023931953; // -12 deg in rad
    const double sn = std::sin(angle);
    const double cs = std::cos(angle);
    const double du = (tTemp * 0.1) * cs + (-tTemp * 0.1) * sn + tTint * 0.55861 * 0.15;
    const double dv = (-tTemp * 0.1) * cs - (tTemp * 0.1) * sn + tTint * 0.33609 * 0.15;
    const double toYuv[3][3] = {
        {0.2126,   0.7152,   0.0722},
        {-0.09991, -0.33609, 0.436},
        {0.615,    -0.55861, -0.05639}
    };
    const double toRgb[3][3] = {
        {1.0,  0.0,      1.28033},
        {1.0, -0.21482, -0.38059},
        {1.0,  2.12798,  0.0}
    };
    double mat[3][4]{};
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) {
            mat[r][c] = toRgb[r][0] * toYuv[0][c] + toRgb[r][1] * toYuv[1][c] + toRgb[r][2] * toYuv[2][c];
        }
        mat[r][3] = toRgb[r][1] * dv + toRgb[r][2] * du;
    }
    for (int c = 0; c < 4; ++c) {
        out.tt0[c] = static_cast<float>(mat[0][c]);
        out.tt1[c] = static_cast<float>(mat[1][c]);
        out.tt2[c] = static_cast<float>(mat[2][c]);
    }

    std::vector<float> hslIn(27, 0.0f);
    for (int i = 3; i < 27; ++i) {
        hslIn[static_cast<size_t>(i)] = static_cast<float>(ParamAt(params, static_cast<size_t>(i + 10)));
    }
    out.hsl = CalcHslColors(hslIn);

    double cCurveIn[36]{};
    cCurveIn[0] = ParamAt(params, 218);
    const auto cRes = detail::RunCurvaLooks(cCurveIn);
    out.cont = (ParamAt(params, 218) != 0.0);
    out.curvaC = cRes.tabela;
    std::copy(cRes.fim, cRes.fim + 4, out.contFim);
    std::copy(cRes.incl, cRes.incl + 4, out.contIncl);

    float crvIn[161]{};
    for (int i = 0; i < 161; ++i) {
        if (i < 36) crvIn[i] = static_cast<float>(ParamAt(params, static_cast<size_t>(i + 37)));
        else if (i == 36) crvIn[i] = 1.0f;
        else crvIn[i] = static_cast<float>(ParamAt(params, static_cast<size_t>(i + 41)));
    }
    bool crvAny = false;
    for (int i = 37; i <= 72; ++i) if (ParamAt(params, static_cast<size_t>(i)) != 0.0) { crvAny = true; break; }
    if (!crvAny) for (int i = 78; i <= 201; ++i) if (ParamAt(params, static_cast<size_t>(i)) != 0.0) { crvAny = true; break; }
    out.curvasOn = crvAny;
    const auto crvRes = detail::RunCurveMaker(crvIn);
    out.curvas = crvRes.tabela;
    std::copy(crvRes.fim, crvRes.fim + 4, out.curvasFim);
    out.curvasIncl = crvRes.incl[0];

    bool eqAny = false;
    for (int i = 202; i <= 215; ++i) {
        if (ParamAt(params, static_cast<size_t>(i)) != 0.0) { eqAny = true; break; }
    }
    out.satEq = eqAny;
    out.satEqT = eqAny ? detail::BuildSatEq(params) : std::vector<float>(16u, 0.0f);

    const double hRot = ParamAt(params, 220);
    out.rot = (hRot != 0.0);
    out.rotV = static_cast<float>(hRot) / 360.0f;

    const double satPct = (params.size() > 12) ? static_cast<double>(params[12]) : 0.0;
    out.sat = (params.size() > 12 && satPct != 100.0);
    out.satV = static_cast<float>(std::max(0.001, satPct * 0.01));

    const double p0 = ParamAt(params, 0);
    out.mistura = (p0 > 0.0 && p0 < 100.0);
    out.misturaS = static_cast<float>(ClampD(p0 * 0.01, 0.0, 1.0));
    return out;
}

inline std::vector<float> BuildFourWayFaixas(float midpoint, float width) {
    const double mid = static_cast<double>(midpoint);
    const double w = static_cast<double>(width);
    const double exp = std::pow((w - 0.0) / 100.0, 2.5) * 14.0 + 1.0;

    auto curvaS = [](double x) -> double {
        const double a = (2.0 * x < 0.0) ? 0.0 : std::min(1.0, 2.0 * x);
        const double lo = 0.5 * a * a;
        const double b = std::min(1.0, std::max(0.0, 1.0 - 2.0 * (x - 0.5)));
        const double hi = std::max(0.0, std::min(1.0, 0.5 - b * b * 0.5));
        return hi + lo;
    };
    auto faixa = [](double v, double dist) -> double {
        double e = 7.0;
        if (dist < 50.0) {
            if (dist > 0.0) e = 7.0 - (dist / 50.0) * 6.0;
        } else if (dist == 50.0) {
            e = 1.0;
        } else if (dist < 100.0) {
            e = ((dist - 50.0) / 50.0) * 6.0 + 1.0;
        }
        return 1.0 - std::pow(1.0 - v, e);
    };

    std::vector<float> tex(16384u, 0.0f);
    for (int i = 0; i < 4096; ++i) {
        const double x = static_cast<double>(i) / 4095.0;
        const double hiW = faixa(std::pow(curvaS(x), exp), 100.0 - mid);
        const double loW = faixa(std::pow(curvaS(1.0 - x), exp), mid);
        const size_t base = static_cast<size_t>(i * 4);
        tex[base + 0] = static_cast<float>(loW);
        tex[base + 1] = static_cast<float>(std::max(0.0, 1.0 - (loW + hiW)));
        tex[base + 2] = static_cast<float>(hiW);
    }
    return tex;
}

struct FourWayRes {
    float midpoint = 50.0f;
    float width = 50.0f;
    float alta[3]{};
    float meio[3]{};
    float sombra[3]{};
    float sats[3]{};
    float exposicao = 0.0f;
    float contraste = 1.0f;
    float forca = 1.0f;
};

inline FourWayRes CalcFourWay(const std::vector<float>& params) {
    float p[24]{};
    for (size_t i = 0; i < 24; ++i) p[i] = static_cast<float>(ParamWithDef(params, i, kPadroesMotor4Way));
    auto wheelRGB = [&](size_t idx, float (&out)[3]) {
        const double r = p[idx] * 0.01;
        const double g = p[idx + 1] * 0.01;
        const double b = p[idx + 2] * 0.01;
        const double lum = b * 0.082353 + g * 0.607843 + r * 0.309804;
        const double avg = lum * 3.0;
        out[0] = static_cast<float>((r + 1.0) - avg);
        out[1] = static_cast<float>((g + 1.0) - avg);
        out[2] = static_cast<float>((b + 1.0) - avg);
    };
    float globalC[3]{}, hiC[3]{}, midC[3]{}, shC[3]{};
    wheelRGB(3, hiC);
    wheelRGB(7, midC);
    wheelRGB(11, shC);
    wheelRGB(15, globalC);

    FourWayRes res;
    for (int i = 0; i < 3; ++i) {
        res.alta[i] = (globalC[i] + hiC[i]) - 1.0f;
        res.meio[i] = (globalC[i] + midC[i]) - 1.0f;
        res.sombra[i] = (globalC[i] + shC[i]) - 1.0f;
    }
    res.sats[0] = p[6] * 0.01f * (p[18] * 0.01f);
    res.sats[1] = p[10] * 0.01f * (p[18] * 0.01f);
    res.sats[2] = p[14] * 0.01f * (p[18] * 0.01f);
    double ex = p[0];
    if (ex <= -10.0) ex = -1.0;
    else if (ex >= 10.0) ex = 1.0;
    else ex /= 10.0;
    res.exposicao = static_cast<float>(ex * 0.088192);
    double co = static_cast<float>(p[1] * 0.01);
    if (co < 0.0) co *= 0.8;
    res.contraste = static_cast<float>(std::max(0.0, co + 1.0));
    res.forca = p[2] * 0.01f;
    res.midpoint = p[19];
    res.width = p[20];
    return res;
}

struct Mojo2Res {
    std::vector<float> curvas; // 1024 * 5 * 4 = 20480 floats
    float expoFim[3]{};
    float expoIncl[3]{};
    float vinheta[3]{};
    float p8 = 0.0f;
    float p9 = 0.0f;
    float tomSombra[3]{};
    float tomLuz[3]{};
    float saturacao = 1.0f;
    float azul[3]{};
    float pele[4]{};
    float contFim[3]{};
    float contIncl[3]{};
    float cor = 0.0f;
    float saida[2]{};
    float forca = 1.0f;
};

inline Mojo2Res CalcMojo2(const std::vector<float>& params, int width, int height) {
    double p[12]{};
    for (int i = 0; i < 12; ++i) p[i] = static_cast<double>(static_cast<float>(ParamAt(params, static_cast<size_t>(i))));
    const double forcaD = static_cast<double>(static_cast<float>(p[11] * 0.01));
    const double p0 = p[0];
    const float p0Div = static_cast<float>(p0) / 15.0f;
    double slopeExp = 1.0;
    if (p0 > 0.0) {
        if (p0 >= 15.0) slopeExp = 1.2000000476837158;
        else slopeExp = 1.0 - (p0Div - 2.0) * (0.20000000298023224 * p0Div);
    }
    const double q = static_cast<double>(static_cast<float>(std::pow(p0 / 200.0, 0.8) * 200.0));
    const double q3 = q / 50.0;
    const double baseExp = static_cast<double>(static_cast<float>(q3 * 4.0));
    const double m1 = static_cast<double>(static_cast<float>(q / 15.0));
    double hiExp = 0.0;
    if (q > 0.0) {
        if (q >= 15.0) hiExp = 3.0;
        else if (m1 + m1 < 1.0) hiExp = (m1 + m1) * 1.5;
        else {
            const double t = (m1 + m1) - 1.0;
            hiExp = -((t * (t - 2.0) - 1.0) * 1.5);
        }
    }
    const double expoTop = static_cast<double>(static_cast<float>(p[4] * 0.18f + (static_cast<float>(p[2]) * 0.1f + (static_cast<float>(baseExp) + static_cast<float>(hiExp)))));
    const double p4Div100 = p[4] / 100.0;
    const double shadowX0 = static_cast<double>(static_cast<float>(p4Div100 * 0.2));
    const double bleachScale = static_cast<double>(static_cast<float>(1.0 - p4Div100 * 0.1));
    const double q300 = q / 300.0;
    const double bleachLum = static_cast<double>(static_cast<float>(100.0 - 15.0 * q300));
    double satBase = bleachLum * (p[3] > 0.0 ? (1.0 - p[3] / 200.0) : (1.0 + (p[3] / -100.0) * 0.75));
    satBase = static_cast<double>(static_cast<float>(satBase));
    double p7Adj = (p[7] > 0.0) ? ((p[7] / 5.0) * 0.1) : ((p[7] / -5.0) * 0.4);
    satBase = static_cast<double>(static_cast<float>(satBase * (1.0 - p7Adj)));
    double p8T = (p[8] < 0.0) ? (p[8] / -300.0) : std::pow(p[8] / 200.0, 0.7);
    double satFinal = static_cast<double>(static_cast<float>((1.0 - p8T * 0.5) * satBase));
    double p9Den = (p[9] < 0.0) ? -300.0 : 200.0;
    satFinal = static_cast<double>(static_cast<float>(satFinal * (1.0 - (p[9] / p9Den) * 0.2)));
    const double corFinal = std::max(-1.0, static_cast<double>(static_cast<float>(satFinal) * static_cast<float>(forcaD)));

    const double p3q = q / 40.0;
    const double cS_r = static_cast<double>(static_cast<float>(1.0 - 0.4 * q3));
    const double cS_g = static_cast<double>(static_cast<float>(1.0 - 0.1 * q3));
    const double cL_r = static_cast<double>(static_cast<float>(0.38 * p3q + 1.0));
    const double cL_b = static_cast<double>(static_cast<float>(0.1 * p3q + 1.0));
    const double pShR = static_cast<double>(static_cast<float>(1.0 - 0.5 * q3));
    const double pShG = static_cast<double>(static_cast<float>(1.0 - 0.08 * q3));
    const double pLoR = static_cast<double>(static_cast<float>(0.4 * p3q + 1.0));
    const double pLoB = static_cast<double>(static_cast<float>(0.1 * p3q + 1.0));
    const double nShR = static_cast<double>(static_cast<float>(1.0 - 0.33 * q3));
    const double nShG = static_cast<double>(static_cast<float>(1.0 - 0.2 * q3));
    const double nLoR = static_cast<double>(static_cast<float>(0.29 * p3q + 1.0));
    const double nLoB = static_cast<double>(static_cast<float>(0.2 * p3q + 1.0));

    float fShR = 0.0f, fShG = 0.0f, fLoR = 0.0f, fLoB = 0.0f;
    float wTint = 0.0f;
    if (p[1] > 0.0) {
        wTint = static_cast<float>(std::min(1.0, std::max(0.0, static_cast<double>(static_cast<float>(p[1]) / 100.0f))));
        fShR = (static_cast<float>(pShR) - static_cast<float>(cS_r)) * wTint;
        fShG = (static_cast<float>(pShG) - static_cast<float>(cS_g)) * wTint;
        fLoR = (static_cast<float>(pLoR) - static_cast<float>(cL_r)) * wTint;
        fLoB = (static_cast<float>(pLoB) - static_cast<float>(cL_b)) * wTint;
    } else {
        wTint = static_cast<float>(std::min(1.0, std::max(0.0, static_cast<double>(static_cast<float>(p[1]) / -100.0f))));
        fShR = (static_cast<float>(nShR) - static_cast<float>(cS_r)) * wTint;
        fShG = (static_cast<float>(nShG) - static_cast<float>(cS_g)) * wTint;
        fLoR = (static_cast<float>(nLoR) - static_cast<float>(cL_r)) * wTint;
        fLoB = (static_cast<float>(nLoB) - static_cast<float>(cL_b)) * wTint;
    }
    const float liftBlue = static_cast<float>(q300 * 0.4);
    float tomSombra[3] = {
        fShR + static_cast<float>(cS_r) + liftBlue,
        fShG + static_cast<float>(cS_g) + liftBlue,
        liftBlue + 1.0f
    };
    float tomLuz[3] = {
        fLoR + static_cast<float>(cL_r),
        fLoB + static_cast<float>(cL_b),
        1.0f
    };

    const double qPow = std::pow(q / 200.0, slopeExp);
    const double midBase = static_cast<double>(static_cast<float>(50.0 * qPow));
    const double sOut = (midBase == 50.0) ? midBase : static_cast<double>(static_cast<float>((50.0 - midBase) * (p[5] / 50.0) + midBase));
    const double eOut = (midBase == 50.0) ? midBase : static_cast<double>(static_cast<float>((50.0 - midBase) * (p[6] / 50.0) + midBase));
    const double bOut = static_cast<double>(static_cast<float>(qPow * 50.0));

    double expCurve[36]{};
    expCurve[0] = expoTop * 0.1;
    double contCurve[36]{};
    contCurve[0] = 1.0 - qPow * 0.2;
    if (p[7] < 0.0) {
        const double t7 = std::pow(p[7] / -5.0, 1.2);
        contCurve[1] = 1.0 - (t7 + t7);
        contCurve[2] = 1.0 - t7 * 1.5;
        contCurve[3] = 1.0 - t7;
    } else {
        const double t7 = std::pow(p[7] / 5.0, 1.2);
        contCurve[1] = t7 + 1.0;
        contCurve[2] = t7 * 1.5 + 1.0;
        contCurve[3] = t7 * 1.4 + 1.0;
    }

    const float pScale = static_cast<float>((eOut / 50.0) * 0.17 + 1.0);
    const float p10Off = static_cast<float>(p[10] * -0.0018);
    const float skinHub = static_cast<float>(0.545833 - p[10] * 0.0003) - 0.03f;
    const float kSkinBend = static_cast<float>((sOut / 50.0) * 0.17);
    double skinCurve[36]{};
    skinCurve[14] = static_cast<double>(kSkinBend);
    skinCurve[16] = static_cast<double>(-kSkinBend);

    double blueCurve[36]{};
    const float bP = pScale;
    const float bSlope = static_cast<float>(1.1 - (eOut / 50.0) * 0.1) * bP;
    blueCurve[14] = static_cast<double>(bP + p10Off);
    blueCurve[15] = static_cast<double>(bSlope);
    blueCurve[16] = static_cast<double>(bP - p10Off);

    const auto cExpo = detail::RunCurvaLooks(expCurve);
    const auto cCont = detail::RunCurvaLooks(contCurve);
    const auto cBlue = detail::RunCurvaLooks(blueCurve);
    const auto cSkin = detail::RunCurvaLooks(skinCurve);

    const double wD = static_cast<double>(std::max(1, width));
    const double hD = static_cast<double>(std::max(1, height));
    const float invRaio = static_cast<float>(1.0 / (std::sqrt(std::pow((wD / hD) * 0.5, 2.0) + 0.25) * hD));

    Mojo2Res res;
    res.curvas.assign(20480u, 0.0f);
    std::copy(cCont.tabela.begin(), cCont.tabela.end(), res.curvas.begin() + 0 * 4096);
    std::copy(cExpo.tabela.begin(), cExpo.tabela.end(), res.curvas.begin() + 1 * 4096);
    std::copy(cExpo.tabela.begin(), cExpo.tabela.end(), res.curvas.begin() + 2 * 4096);
    std::copy(cBlue.tabela.begin(), cBlue.tabela.end(), res.curvas.begin() + 3 * 4096);
    std::copy(cSkin.tabela.begin(), cSkin.tabela.end(), res.curvas.begin() + 4 * 4096);

    for (int i = 0; i < 3; ++i) {
        res.expoFim[i] = cExpo.fim[i];
        res.expoIncl[i] = cExpo.incl[i];
        res.contFim[i] = cCont.fim[i];
        res.contIncl[i] = cCont.incl[i];
        res.tomSombra[i] = tomSombra[i];
        res.tomLuz[i] = tomLuz[i];
    }
    res.vinheta[0] = 0.01f;
    res.vinheta[1] = 0.2f;
    res.vinheta[2] = invRaio;
    res.p8 = static_cast<float>(p[8]);
    res.p9 = static_cast<float>(p[9]);
    res.saturacao = static_cast<float>(satFinal);
    res.azul[0] = static_cast<float>(sOut) * 0.01f;
    res.azul[1] = 0.5f;
    res.azul[2] = skinHub;
    res.pele[0] = static_cast<float>(eOut) * 0.01f;
    res.pele[1] = static_cast<float>(p[10]) * 0.01f;
    res.pele[2] = 0.35f;
    res.pele[3] = 0.069224f;
    res.cor = static_cast<float>(bOut) * 0.01f;
    res.saida[0] = static_cast<float>(shadowX0);
    res.saida[1] = static_cast<float>(bleachScale);
    res.forca = static_cast<float>(corFinal);
    return res;
}

struct FilmNegativeRes {
    int emulsao = 0;
    float e = 0.0f;
    float k = 0.0f;
    float s = 1.0f;
    float lo[3]{};
    float hi[3]{};
    float gama[3]{};
    float grao[3]{};
    int modo = 0;
    int semente = 0;
    float forca = 1.0f;
};

inline double FilnAdj(int emulIdx, int key) {
    switch (emulIdx) {
        case 0: return (key == 0) ? -0.44 : (key == 5 ? 23.91 : 0.0);
        case 1: return (key == 0) ? -0.27 : (key == 1 ? 11.05 : (key == 4 ? -4.37 : 0.0));
        case 2: return (key == 0) ? -0.21 : (key == 1 ? 25.0  : (key == 2 ? 2.0 : 0.0));
        case 5: return (key == 0) ? -0.55 : (key == 1 ? 14.0  : (key == 3 ? 2.31 : 0.0));
        case 8:
            if (key == 0) return -0.18; if (key == 1) return 18.0; if (key == 2) return 9.13;
            if (key == 3) return 4.88;  if (key == 4) return -9.51; if (key == 5) return 22.0;
            return 0.0;
        case 9:  return (key == 0) ? -0.18 : 0.0;
        case 10: return (key == 0) ? -0.64 : (key == 2 ? -1.93 : 0.0);
        case 11: return (key == 0) ? -0.15 : (key == 2 ? 5.53 : 0.0);
        case 12: return (key == 0) ? -0.20 : (key == 1 ? 3.0 : (key == 3 ? 3.34 : 0.0));
        case 13: return (key == 0) ? -0.32 : (key == 3 ? 4.0 : (key == 4 ? 2.0 : 0.0));
        case 14: return (key == 0) ? -0.33 : (key == 3 ? 7.46 : (key == 4 ? 4.37 : 0.0));
        default: return 0.0;
    }
}

inline FilmNegativeRes CalcFilmNegative(const std::vector<float>& params, int frameIndex) {
    const int rawIdx = static_cast<int>(ParamWithDef(params, 0, kPadroesFilmNeg) + 0.5);
    const int emIdx = std::clamp(rawIdx, 0, 21);
    auto getF = [&](size_t idx, int adjKey) -> float {
        return static_cast<float>(ParamWithDef(params, idx, kPadroesFilmNeg) + FilnAdj(rawIdx, adjKey));
    };
    const float temp = getF(1, 4);
    const float tint = getF(2, 3);
    const float expo = getF(3, 0);
    const float cont = getF(4, 1);
    const float satPct = getF(5, 2);
    const float gama = getF(6, 5);
    const double gr = ParamWithDef(params, 7, kPadroesFilmNeg);
    const float stPct = static_cast<float>(ParamWithDef(params, 8, kPadroesFilmNeg));

    double e = 0.0;
    if (expo <= -10.0f) e = -1.0;
    else if (expo >= 10.0f) e = 1.0;
    else e = ((static_cast<double>(expo) - (-10.0)) / 20.0) * 2.0 - 1.0;

    double k = 0.0;
    if (cont <= -100.0f) k = -0.2;
    else if (cont >= 200.0f) k = 1.0;
    else if (cont <= 100.0f) k = ((static_cast<double>(cont) - (-100.0)) / 200.0) * 0.4 - 0.2;
    else k = ((static_cast<double>(cont) - 100.0) / 100.0) * 0.8 + 0.2;

    float lo[3] = {1.0f, 1.0f, 1.0f};
    float hi[3] = {1.0f, 1.0f, 1.0f};
    float gm[3] = {1.0f, 1.0f, 1.0f};
    if (gama >= 0.0f) {
        const double x = static_cast<double>(gama) / 100.0;
        const double p = std::pow(x, 0.8);
        gm[0] = static_cast<float>(1.0 - 0.5674 * p);
        gm[1] = static_cast<float>(1.0 - 0.2996 * p);
        gm[2] = static_cast<float>(1.0 + 0.133 * p);
        lo[0] = static_cast<float>(-0.52 * x);
        lo[1] = static_cast<float>(-0.19 * x);
        lo[2] = static_cast<float>(0.08 * x);
    } else {
        const double x = static_cast<double>(-gama);
        auto cr = [](double v, double y) -> double { return (v <= 0.0) ? 0.0 : ((v >= 100.0) ? y : (v / 100.0) * y); };
        auto ds = [](double v, double r, double a) -> double { return (v <= 0.0) ? 1.0 : ((v >= 100.0) ? a : 1.0 - (v / 100.0) * r); };
        lo[0] = static_cast<float>(cr(x, 0.25));
        lo[1] = static_cast<float>(cr(x, 0.19));
        lo[2] = static_cast<float>(cr(x, 0.06));
        hi[0] = static_cast<float>(ds(x, 0.28, 0.72));
        hi[1] = static_cast<float>(ds(x, 0.23, 0.77));
        hi[2] = static_cast<float>(ds(x, 0.08, 0.92));
    }

    auto rampaExact = [](double v, double loW, double hiW, double span) -> float {
        if (v <= -100.0) return static_cast<float>(loW);
        if (v >= 100.0) return static_cast<float>(hiW);
        const double t = ((v - (-100.0)) / 200.0) * std::fabs(span);
        return static_cast<float>((hiW > loW) ? (t - std::fabs(loW)) : (std::fabs(loW) - t));
    };
    const float fTemp = rampaExact(temp, -0.1, 0.1, 0.2);
    const float fTint = rampaExact(tint, -0.1, 0.1, 0.2);
    const float fTempB = rampaExact(temp, 0.1, -0.1, 0.2);
    const float fTintG = rampaExact(tint, 0.03333, -0.03333, 0.06666);

    FilmNegativeRes out;
    out.emulsao = emIdx;
    out.e = static_cast<float>(e);
    out.k = static_cast<float>(k);
    out.s = std::max(0.0f, satPct * 0.01f);
    out.hi[0] = hi[0] + fTemp + fTint;
    out.hi[1] = hi[1] + fTintG;
    out.hi[2] = hi[2] + fTempB + fTint;
    out.lo[0] = lo[0] + fTemp + fTint;
    out.lo[1] = lo[1] + fTintG;
    out.lo[2] = lo[2] + fTempB + fTint;
    std::copy(gm, gm + 3, out.gama);

    const Emulsao& em = kEmulsoes[emIdx];
    const double grS = gr * 2e-5;
    out.grao[0] = static_cast<float>(em.tamanho * grS);
    out.grao[1] = static_cast<float>((em.pb ? em.tamanho : em.contraste) * grS);
    out.grao[2] = static_cast<float>((em.pb ? em.tamanho : em.nivel) * grS);
    out.modo = (grS > 0.0) ? (em.pb ? 1 : 2) : 0;
    out.semente = GrainSeedFiln(frameIndex);
    out.forca = stPct * 0.01f;
    return out;
}

struct FilmPrintRes {
    int emulsao = -1; // -1 = None
    bool comLut = false;
    int pele = 0;
    float c0 = 0.0f;
    float c1 = 0.0f;
    float e = 0.0f;
    float k = 0.0f;
    float s = 1.0f;
    float v = 0.0f;
    float lo[3]{};
    float hi[3]{};
    float m[3]{};
    float o[3]{};
    float gama[3]{};
    float grao[3]{};
    int modo = 0;
    int semente = 0;
    float forca = 1.0f;
};

inline FilmPrintRes CalcFilmPrint(const std::vector<float>& params, int frameIndex) {
    const int rawIdx = static_cast<int>(ParamWithDef(params, 0, kPadroesFilmPrint) + 0.5);
    const int emIdx = (rawIdx >= 0 && rawIdx < 4) ? rawIdx : -1;
    const float temp = static_cast<float>(ParamWithDef(params, 1, kPadroesFilmPrint));
    const float tint = static_cast<float>(ParamWithDef(params, 2, kPadroesFilmPrint));
    const float expo = static_cast<float>(ParamWithDef(params, 3, kPadroesFilmPrint));
    const float cont = static_cast<float>(ParamWithDef(params, 4, kPadroesFilmPrint));
    const float satPct = static_cast<float>(ParamWithDef(params, 5, kPadroesFilmPrint));
    const float skin = static_cast<float>(ParamWithDef(params, 6, kPadroesFilmPrint));
    const float vint = static_cast<float>(ParamWithDef(params, 7, kPadroesFilmPrint));
    const double gr = ParamWithDef(params, 8, kPadroesFilmPrint);
    const float stPct = static_cast<float>(ParamWithDef(params, 9, kPadroesFilmPrint));

    double e = 0.0;
    if (expo <= -10.0f) e = -1.0;
    else if (expo >= 10.0f) e = 1.0;
    else e = ((static_cast<double>(expo) - (-10.0)) / 20.0) * 2.0 - 1.0;

    double k = 0.0;
    if (cont <= -100.0f) k = -0.2;
    else if (cont >= 200.0f) k = 1.0;
    else if (cont <= 100.0f) k = ((static_cast<double>(cont) - (-100.0)) / 200.0) * 0.4 - 0.2;
    else k = ((static_cast<double>(cont) - 100.0) / 100.0) * 0.8 + 0.2;

    float mArr[3]{}, oArr[3]{}, gmArr[3]{};
    float vOut = 0.0f;
    if (vint >= 0.0f) {
        mArr[0] = 1.52f; mArr[1] = 1.19f; mArr[2] = 0.92f;
        oArr[0] = -0.52f; oArr[1] = -0.19f; oArr[2] = 0.08f;
        gmArr[0] = 0.4326f; gmArr[1] = 0.7004f; gmArr[2] = 1.133f;
        vOut = vint * 0.01f;
    } else {
        mArr[0] = 0.47f; mArr[1] = 0.58f; mArr[2] = 0.86f;
        oArr[0] = 0.25f; oArr[1] = 0.19f; oArr[2] = 0.06f;
        gmArr[0] = 1.0f; gmArr[1] = 1.0f; gmArr[2] = 1.0f;
        vOut = -vint * 0.01f;
    }

    auto rampaExact = [](double v, double loW, double hiW, double span) -> float {
        if (v <= -100.0) return static_cast<float>(loW);
        if (v >= 100.0) return static_cast<float>(hiW);
        const double t = ((v + 100.0) / 200.0) * std::fabs(span);
        return static_cast<float>((hiW > loW) ? (t - std::fabs(loW)) : (std::fabs(loW) - t));
    };
    const float fTemp = rampaExact(temp, -0.1, 0.1, 0.2);
    const float fTint = rampaExact(tint, -0.1, 0.1, 0.2);
    const float fTempB = rampaExact(temp, 0.1, -0.1, 0.2);
    const float fTintG = rampaExact(tint, 0.03333, -0.03333, 0.06666);

    float c0 = 1.0f;
    if (skin <= -100.0f) c0 = 2.0f;
    else if (skin < 100.0f) c0 = 2.0f - static_cast<float>((static_cast<double>(skin) + 100.0) / 200.0 * 2.0);
    else c0 = 0.0f;
    const double sAbs = std::pow(std::fabs(static_cast<double>(skin)) / 100.0, 0.5) * 0.85 + 0.1;
    const float c1 = static_cast<float>(std::pow(static_cast<double>(static_cast<float>(sAbs)), 0.2) * 1000.0 - 1000.0);

    const Emulsao& em = (emIdx >= 0) ? kEmulsoesDeCopia[emIdx] : kSemEmulsao;
    const double grS = gr * 3e-5;

    FilmPrintRes out;
    out.emulsao = emIdx;
    out.comLut = (emIdx >= 0);
    out.pele = (skin != 0.0f) ? 1 : 0;
    out.c0 = c0 * 0.01f;
    out.c1 = c1 * 0.01f;
    out.e = static_cast<float>(e);
    out.k = static_cast<float>(k);
    out.s = std::max(0.0f, satPct * 0.01f);
    out.v = vOut;
    out.lo[0] = fTemp + fTint;
    out.lo[1] = fTintG;
    out.lo[2] = fTempB + fTint;
    out.hi[0] = fTemp + 1.0f + fTint;
    out.hi[1] = fTintG + 1.0f;
    out.hi[2] = fTempB + 1.0f + fTint;
    std::copy(mArr, mArr + 3, out.m);
    std::copy(oArr, oArr + 3, out.o);
    std::copy(gmArr, gmArr + 3, out.gama);
    out.grao[0] = static_cast<float>(em.tamanho * grS);
    out.grao[1] = static_cast<float>((em.pb ? em.tamanho : em.contraste) * grS);
    out.grao[2] = static_cast<float>((em.pb ? em.tamanho : em.nivel) * grS);
    out.modo = (grS > 0.0) ? (em.pb ? 1 : 2) : 0;
    out.semente = GrainSeedFilp(frameIndex);
    out.forca = stPct * 0.01f;
    return out;
}

// ============================================================================
// Multi-pass Spatial Tools (Diffusion, Optical Diffusion, Edge Softness, Haze, Pop, Telecine)
// ============================================================================

struct DiffusionRes {
    bool hasPow = false;
    float biasPow = 1.0f;
    float invBiasPow = 1.0f;
    float sigma = 0.1f;
    float a = 0.5f;
    float hl = 0.75f;
    float c = 0.25f;
    float d = 1.0f;
    float tint[3]{1.0f, 1.0f, 1.0f};
};

inline DiffusionRes CalcDiffusion(const std::vector<float>& params, int width) {
    const double bias = ParamWithDef(params, 4, kPadroesDiffusion);
    DiffusionRes res;
    if (bias != 0.0) {
        res.hasPow = true;
        res.biasPow = static_cast<float>((bias < 0.0) ? (1.0 / (1.0 - bias)) : (bias + 1.0));
        res.invBiasPow = static_cast<float>((-bias < 0.0) ? (1.0 / (1.0 + bias)) : (1.0 - bias));
    }
    const double grade6 = ParamWithDef(params, 1, kPadroesDiffusion) / 6.0;
    res.sigma = static_cast<float>(width) * TamanhoDoBlur(static_cast<float>(ParamWithDef(params, 0, kPadroesDiffusion) * 0.01));
    res.a = static_cast<float>(grade6);
    res.hl = static_cast<float>(ParamWithDef(params, 3, kPadroesDiffusion) * 0.01);
    res.c = static_cast<float>((1.0 - ParamWithDef(params, 2, kPadroesDiffusion) * 0.01) * std::min(1.0, grade6));
    res.d = static_cast<float>(std::pow(2.0, ParamWithDef(params, 5, kPadroesDiffusion)));
    res.tint[0] = static_cast<float>(ParamWithDef(params, 6, kPadroesDiffusion));
    res.tint[1] = static_cast<float>(ParamWithDef(params, 7, kPadroesDiffusion));
    res.tint[2] = static_cast<float>(ParamWithDef(params, 8, kPadroesDiffusion));
    return res;
}

struct OpticalDiffusionRes {
    float lo = -0.01f;
    float hi = 0.0f;
    float c = 1.0f;
    std::vector<float> sigmas; // <= 0 => skip blur
    std::vector<float> pesos;
    float ganho = 1.0f;
    bool foraBranco = false;
};

inline OpticalDiffusionRes CalcOpticalDiffusion(const std::vector<float>& params, int width) {
    const float density = static_cast<float>(ParamAt(params, 0));
    const float sizeVal = static_cast<float>(ParamAt(params, 1));
    const float falloff = static_cast<float>(ParamAt(params, 2));
    const float glow = static_cast<float>(ParamAt(params, 3));
    const float hlOnly = static_cast<float>(ParamAt(params, 4));
    const float luster = static_cast<float>(ParamAt(params, 5));
    const float cr = std::max(static_cast<float>(ParamAt(params, 6)), 0.001f);
    const float cg = std::max(static_cast<float>(ParamAt(params, 7)), 0.001f);
    const float cb = std::max(static_cast<float>(ParamAt(params, 8)), 0.001f);
    const int qual = static_cast<int>(ParamAt(params, 10));
    const int layers = (qual == 0) ? 5 : ((qual == 2) ? 15 : ((qual == 3) ? 20 : 10));

    const bool monochromeCol = (cr == cg && cg == cb);
    const bool whiteBypass = monochromeCol && (static_cast<int>(ParamAt(params, 9)) != 1) && (ParamAt(params, 11) == 1.0);
    const float dens = density * 0.01f;
    const float maxRGB = std::max(cr, std::max(cg, cb));
    const float lum = dens * ((whiteBypass ? cr : maxRGB) / maxRGB);
    const float effDens = (luster > 0.0f)
        ? ((luster >= 100.0f) ? dens : (lum + (luster / 100.0f) * (dens - lum)))
        : lum;

    OpticalDiffusionRes res;
    if (hlOnly > 0.0f) {
        const float loSpread = std::max(0.0f, hlOnly - 50.0f) * hlOnly * 0.0001f;
        res.lo = loSpread;
        res.hi = loSpread + 1.0f;
        res.c = (hlOnly >= 50.0f) ? 0.0f : (1.0f - hlOnly / 50.0f);
    } else {
        res.lo = -0.01f;
        res.hi = 0.0f;
        res.c = 1.0f;
    }

    float falloffExp = 0.1f;
    if (falloff >= 100.0f) {
        falloffExp = (falloff >= 200.0f) ? 5.0f : (2.0f + ((falloff - 100.0f) / 100.0f) * 3.0f);
    } else if (falloff > 0.0f) {
        falloffExp = (falloff / 100.0f) * 1.9f + 0.1f;
    }

    const float sz = std::max(sizeVal, 0.1f);
    const float wF = static_cast<float>(width);
    const float pxScale = wF / 1920.0f;
    for (int i = 0; i < layers; ++i) {
        const int next = i + 1;
        const float t = (next < layers) ? (static_cast<float>(next) / static_cast<float>(layers)) : 1.0f;
        const float p = (t == 1.0f) ? 1.0f : static_cast<float>(std::pow(static_cast<double>(t), static_cast<double>(falloffExp)));
        const float sig = std::min((p * sz) * pxScale, 0.7f * wF);
        const float rev = ((layers - i) < layers) ? (static_cast<float>(layers - i) / static_cast<float>(layers)) : 1.0f;
        const float wt = std::min(1.0f, std::max(0.0f, (1.0f / static_cast<float>(next)) * rev * effDens));
        res.sigmas.push_back((sig >= 0.5f) ? sig : 0.0f);
        res.pesos.push_back(wt);
    }
    res.ganho = static_cast<float>(std::pow(2.0, static_cast<double>(glow)));
    res.foraBranco = !whiteBypass;
    return res;
}

struct EdgePassRes {
    float blurSigma = 0.0f;
    float colU[3]{};
    float colV[3]{};
    float interno[2]{};
    bool inverte = false;
};

inline std::vector<EdgePassRes> CalcEdgeSoftness(const std::vector<float>& params, int width, int height, double par) {
    const double blurSz = ParamAt(params, 0);
    if (blurSz <= 0.0) return {};
    const int nPasses = std::max(2, static_cast<int>(ParamAt(params, 1)));
    const double minFrac = std::min(1.0, blurSz / static_cast<double>(nPasses));
    const double ratioLog2 = std::log(blurSz / minFrac) / std::log(2.0);
    const double cx = (ParamAt(params, 2) * 0.01 + 0.5) * static_cast<double>(width);
    const double cy = (ParamAt(params, 3) * 0.01 + 0.5) * static_cast<double>(height);
    const double diag = std::sqrt((static_cast<double>(width) * par) * (static_cast<double>(width) * par) +
                                  static_cast<double>(height) * static_cast<double>(height)) / (static_cast<double>(width) * par);
    const double baseRx = std::max(1.0, diag * ParamAt(params, 4) * 50.0);
    const double spreadRx = ParamAt(params, 5) * baseRx;
    const double rxStep = (baseRx - (baseRx - spreadRx)) / static_cast<double>(nPasses); // spreadRx / nPasses

    std::vector<EdgePassRes> out;
    out.reserve(static_cast<size_t>(nPasses));
    for (int i = 0; i < nPasses; ++i) {
        const double stepPow = std::pow(2.0, static_cast<double>(i + 1) * ratioLog2 / static_cast<double>(nPasses));
        const float val = static_cast<float>(minFrac * stepPow) * 0.01f;
        const float sigma = TamanhoDoBlur(val) * static_cast<float>(width);
        const double r = ((baseRx + rxStep) / 50.0) * (static_cast<double>(width) * par);
        const double softness = (rxStep / (baseRx + rxStep)) * 0.75;
        const auto el = detail::CalcElipseExact(cx, cy - r, cy + r, (r / par) * ParamAt(params, 6), softness, par, 0.0);
        EdgePassRes ep;
        ep.blurSigma = sigma;
        std::copy(el.colU, el.colU + 3, ep.colU);
        std::copy(el.colV, el.colV + 3, ep.colV);
        std::copy(el.interno, el.interno + 2, ep.interno);
        ep.inverte = (i != nPasses - 1);
        out.push_back(ep);
    }
    return out;
}

struct HazeRes {
    float fim = 0.0f;
    float invB = 1.0f;
    float b = 0.0f;
    float k = -1.0f;
    float sigmaSuave = 0.1f;
    float sigmaAlcance = 0.1f;
    float colU[3]{};
    float colV[3]{};
    float interno[2]{};
    float escala[2]{};
    float shade = 0.5f;
    float expo = 0.5f;
    bool refl = true;
    float reflExpo = 1.0f;
    float tint[3]{1.0f, 0.7f, 0.5f};
};

inline HazeRes CalcHaze(const std::vector<float>& params, int width, int height, double par) {
    auto q = [&](size_t idx) -> double { return ParamWithDef(params, idx, kPadroesHaze); };
    const float wF = static_cast<float>(width);
    const float sp = std::max(0.01f, static_cast<float>(q(0)) * 0.01f);
    const float ladoB = 0.1f * sp * wF;
    const float ladoC = 0.5f * sp * wF;
    const float sigSuave = TamanhoDoBlur(static_cast<float>(static_cast<double>(static_cast<float>((q(1) * 0.14 * 0.01 + 0.01) * 2.5)) * 100.0 * 0.01)) * wF;
    const float sigAlc = static_cast<float>((q(2) * 0.85 * 0.01 + 0.15) * 2.5 * 100.0) * 0.0016f * wF;
    const double matteFrac = static_cast<double>(static_cast<float>(50.0 - q(6) * 0.1)) * 0.01;
    const double hOff = static_cast<double>(height) * matteFrac;
    const double cy = static_cast<double>(height) * 0.5;
    const auto el = detail::CalcElipseExact(
        static_cast<double>(static_cast<float>(static_cast<double>(width) * 0.5)),
        static_cast<double>(static_cast<float>(cy - hOff)),
        static_cast<double>(static_cast<float>(cy + hOff)),
        static_cast<double>(static_cast<float>(static_cast<double>(width) * matteFrac)),
        0.2, par, 0.5);

    HazeRes out;
    out.fim = wF - 1.0f;
    out.invB = 1.0f / ladoB;
    out.b = ladoB;
    out.k = -1.0f / (ladoC - ladoB);
    out.sigmaSuave = sigSuave;
    out.sigmaAlcance = sigAlc;
    std::copy(el.colU, el.colU + 3, out.colU);
    std::copy(el.colV, el.colV + 3, out.colV);
    std::copy(el.interno, el.interno + 2, out.interno);
    std::copy(el.escala, el.escala + 2, out.escala);
    out.shade = static_cast<float>(q(7) * 0.01);
    out.expo = static_cast<float>(std::pow(2.0, q(3)));
    out.refl = (q(5) == 1.0);
    out.reflExpo = static_cast<float>(std::pow(2.0, q(4)));
    out.tint[0] = static_cast<float>(q(8));
    out.tint[1] = static_cast<float>(q(9));
    out.tint[2] = static_cast<float>(q(10));
    return out;
}

struct PopRes {
    bool active = false;
    bool positivo = false;
    float sigma = 0.0f;
    float k = 0.0f;
    int raio = 0;
    float ks = 0.0f;
    float kr = 0.0f;
    float inclinacao = 0.0f;
};

inline PopRes CalcPop(const std::vector<float>& params, int width) {
    const double popRaw = ParamAt(params, 0) * 0.01;
    const double sizeVal = (params.size() > 1) ? static_cast<double>(params[1]) : 100.0;
    const double presVal = (params.size() > 2) ? static_cast<double>(params[2]) : 30.0;

    PopRes res;
    if (popRaw > 0.0) {
        res.active = true;
        res.positivo = true;
        const float val = static_cast<float>(sizeVal * 0.01 * (popRaw * 0.015 + 0.015) * 200.0 * 0.01);
        res.sigma = TamanhoDoBlur(val) * static_cast<float>(width);
        res.k = static_cast<float>(popRaw) * 0.9f;
    } else if (popRaw < 0.0) {
        res.active = true;
        res.positivo = false;
        const float s = static_cast<float>(5.0 - 20.0 * popRaw);
        const float d = static_cast<float>(sizeVal * 0.01 * static_cast<double>(static_cast<float>((static_cast<double>(width) / 1080.0) * static_cast<double>(s)))) * 0.5f;
        const float rClamped = static_cast<float>(ClampD(static_cast<double>(d), 1.0, 100.0));
        res.k = static_cast<float>(-popRaw * 0.97);
        res.raio = static_cast<int>(std::ceil(static_cast<double>(rClamped)));
        res.ks = (4.5f / (rClamped * rClamped)) * -1.442695f;
        res.kr = -18.033688f;
        res.inclinacao = static_cast<float>(std::pow(static_cast<double>(static_cast<float>(presVal) * 0.01f), 2.5) * 50.0);
    }
    return res;
}

// ============================================================================
// Single-Pass Parameter Calculators
// ============================================================================

struct ChannelMixerRes {
    bool mono = false;
    float r[3]{};
    float g[3]{};
    float b[3]{};
    float k = 1.0f;
};

inline ChannelMixerRes CalcChannelMixer(const std::vector<float>& params) {
    const float norm = static_cast<float>(ParamWithDef(params, 0, kPadroesChannelMixer)) * 0.01f;
    const float k = static_cast<float>(ParamWithDef(params, 1, kPadroesChannelMixer)) * 0.01f;
    const bool mono = (static_cast<int>(ParamWithDef(params, 2, kPadroesChannelMixer) + 0.5) != 0);
    auto row = [&](size_t idx, float (&dst)[3]) {
        const float c0 = static_cast<float>(ParamWithDef(params, idx, kPadroesChannelMixer));
        const float c1 = static_cast<float>(ParamWithDef(params, idx + 1, kPadroesChannelMixer));
        const float c2 = static_cast<float>(ParamWithDef(params, idx + 2, kPadroesChannelMixer));
        const float avgExcess = ((c0 + c1 + c2) - 1.0f) / 3.0f;
        dst[0] = (c0 - avgExcess - c0) * norm + c0;
        dst[1] = (c1 - avgExcess - c1) * norm + c1;
        dst[2] = (c2 - avgExcess - c2) * norm + c2;
    };
    ChannelMixerRes out;
    out.mono = mono;
    out.k = k;
    if (mono) {
        row(4, out.r);
    } else {
        row(7, out.r);
        row(10, out.g);
        row(13, out.b);
    }
    return out;
}

struct ChromAbRes {
    float escala[3]{1.0f, 1.0f, 1.0f};
};

inline ChromAbRes CalcChromaticAberration(const std::vector<float>& params) {
    auto lado = [](double v) -> float { return std::max(0.001f, 1.0f - static_cast<float>(v) * 0.003f); };
    const float r = lado(ParamAt(params, 0));
    const float g = lado(ParamAt(params, 1));
    const float b = lado(ParamAt(params, 2));
    float cr = r / (g * b);
    float cg = g / (r * b);
    float cb = b / (r * g);
    const float mn = std::min(cr, std::min(cg, cb));
    if (mn != 0.0f) {
        cr /= mn;
        cg /= mn;
        cb /= mn;
    }
    ChromAbRes out;
    out.escala[0] = 1.0f / std::max(1.0f, cr);
    out.escala[1] = 1.0f / std::max(1.0f, cg);
    out.escala[2] = 1.0f / std::max(1.0f, cb);
    return out;
}

struct DuotoneRes {
    float corA[3]{};
    float forcaA = 0.0f;
    float corB[3]{};
    float forcaB = 0.0f;
    float lo = 0.0f;
    float hi = 1.0f;
};

inline DuotoneRes CalcDuotone(const std::vector<float>& params) {
    const double bal = (params.size() > 8) ? static_cast<double>(params[8]) * 0.01 : 0.5;
    double lo = 0.0;
    double hi = 1.0;
    if (bal < 0.5) {
        lo = (bal <= 0.0) ? 1.0 : (1.0 - 2.0 * bal);
        hi = (bal <= 0.0) ? 1.05 : (1.05 - 2.0 * bal * 0.05);
    } else if (bal > 0.5) {
        lo = (bal >= 1.0) ? -0.05 : (-(bal - 0.5) * 2.0 * 0.05);
        hi = (bal >= 1.0) ? 0.0 : (1.0 - (bal - 0.5) * 2.0);
    }
    DuotoneRes out;
    out.corA[0] = static_cast<float>(ParamAt(params, 0));
    out.corA[1] = static_cast<float>(ParamAt(params, 1));
    out.corA[2] = static_cast<float>(ParamAt(params, 2));
    out.forcaA = static_cast<float>(ParamAt(params, 3) * 0.01);
    out.corB[0] = static_cast<float>(ParamAt(params, 4));
    out.corB[1] = static_cast<float>(ParamAt(params, 5));
    out.corB[2] = static_cast<float>(ParamAt(params, 6));
    out.forcaB = static_cast<float>(ParamAt(params, 7) * 0.01);
    out.lo = static_cast<float>(lo);
    out.hi = static_cast<float>(hi);
    return out;
}

struct RangedSatRes {
    float limiar[3]{};
    float invRealce = 1.0f;
    float invMeio[2]{};
    float invSombra = 1.0f;
    std::array<std::array<float, 3>, 3> sombra{};
    std::array<std::array<float, 3>, 3> meio{};
    std::array<std::array<float, 3>, 3> realce{};
    float ganho = 1.0f;
};

inline RangedSatRes CalcRangedSaturation(const std::vector<float>& params) {
    double w[3] = {
        ParamWithDef(params, 7, kPadroesRangedSat),
        ParamWithDef(params, 8, kPadroesRangedSat),
        ParamWithDef(params, 9, kPadroesRangedSat)
    };
    const float hr = std::max(0.001f, static_cast<float>(ParamWithDef(params, 5, kPadroesRangedSat)));
    const float mr = std::max(0.001f, static_cast<float>(ParamWithDef(params, 4, kPadroesRangedSat)));
    const float sr = std::max(0.001f, static_cast<float>(ParamWithDef(params, 3, kPadroesRangedSat)));
    const float oneMinusHr = 1.0f - hr;
    const float mrMinusOne = mr - 1.0f;

    RangedSatRes out;
    out.limiar[0] = hr;
    out.limiar[1] = mr;
    out.limiar[2] = sr;
    out.invRealce = (oneMinusHr > 0.0f) ? (1.0f / oneMinusHr) : 1.0f;
    out.invMeio[0] = (mr > 0.0f) ? (1.0f / mr) : 1.0f;
    out.invMeio[1] = (mrMinusOne < 0.0f) ? (1.0f / mrMinusOne) : -1.0f;
    out.invSombra = (sr > 0.0f) ? (1.0f / sr) : 1.0f;
    out.sombra = detail::MatrizDeSaturacao(ParamWithDef(params, 0, kPadroesRangedSat) * 0.01, w);
    out.meio = detail::MatrizDeSaturacao(ParamWithDef(params, 1, kPadroesRangedSat) * 0.01, w);
    out.realce = detail::MatrizDeSaturacao(ParamWithDef(params, 2, kPadroesRangedSat) * 0.01, w);
    out.ganho = static_cast<float>(std::pow(2.0, ParamWithDef(params, 6, kPadroesRangedSat)));
    return out;
}

struct LensDistortionRes {
    float k = 0.0f;
    float centro[2]{};
    float s[2]{};
    float invS[2]{};
    float escala = 1.0f;
    float flatten = 0.0f;
    float inv = 1.0f;
    bool neg = false;
};

inline LensDistortionRes CalcLensDistortion(const std::vector<float>& params, int width, int height, double par) {
    float k = static_cast<float>(ParamAt(params, 0) * 0.007);
    float flatten = static_cast<float>(ParamAt(params, 1) * 0.01);
    const float cx = static_cast<float>(width) * 0.5f;
    const float cy = static_cast<float>(height) * 0.5f;
    const double dPar = static_cast<double>(static_cast<float>(par));
    const double hD = static_cast<double>(height);
    const double wp = static_cast<double>(width) * dPar;
    const double halfDiag = std::sqrt(wp * wp + hD * hD) * 0.5;
    const double invHalfDiag = 1.0 / halfDiag;
    const float sx = static_cast<float>(dPar * invHalfDiag);
    const float sy = static_cast<float>(invHalfDiag);

    const bool neg = (k < 0.0f);
    double escala = 1.0;
    float invFlat = 1.0f;
    if (!neg) {
        double edgeR2 = 1.0;
        if (flatten > 0.0f) {
            flatten *= 0.99f;
            const double oneMinusF = 1.0 - static_cast<double>(flatten);
            const double t = std::max(0.0, oneMinusF) / oneMinusF;
            edgeR2 = t * t;
            invFlat = 1.0f / (1.0f - flatten);
        }
        escala = 1.0 / (1.0 + static_cast<double>(k) * edgeR2);
    } else {
        double rNorm = (hD * 0.5) / halfDiag;
        rNorm *= rNorm;
        k *= 0.99f;
        if (flatten > 0.0f) {
            flatten *= 0.99f;
            const double fD = static_cast<double>(flatten);
            const double t = std::max(0.0, std::sqrt(rNorm) - fD) / (1.0 - fD);
            rNorm = t * t;
            invFlat = 1.0f / (1.0f - flatten);
        }
        escala = 1.0 / ((1.0 - static_cast<double>(k)) + static_cast<double>(k) * rNorm);
    }

    LensDistortionRes out;
    out.k = k;
    out.centro[0] = cx;
    out.centro[1] = cy;
    out.s[0] = sx;
    out.s[1] = sy;
    out.invS[0] = 1.0f / sx;
    out.invS[1] = 1.0f / sy;
    out.escala = static_cast<float>(escala);
    out.flatten = flatten;
    out.inv = invFlat;
    out.neg = neg;
    return out;
}

struct LensVignetteRes {
    float centro[2]{};
    float aspecto = 1.0f;
    float invRaio = 1.0f;
    float expoente = 1.0f;
    float altas = 0.0f;
    float quantidade = 0.0f;
};

inline LensVignetteRes CalcLensVignette(const std::vector<float>& params, int width, int height, double par) {
    const float cxNorm = static_cast<float>(ParamAt(params, 3) * 0.01 + 0.5);
    const float cyNorm = static_cast<float>(ParamAt(params, 4) * 0.01 + 0.5);
    const double aspRaw = ParamAt(params, 5);
    float aspect = static_cast<float>((aspRaw == 0.0 || aspRaw == 1.0) ? par : (par / aspRaw));
    if (ParamAt(params, 6) == 1.0) aspect *= 0.5f;

    const float vParam = static_cast<float>(ParamAt(params, 0)) * 0.01f;
    const float expoente = vParam * 0.99f + 0.01f;
    const float altas = static_cast<float>(ParamAt(params, 2)) * 0.01f;
    float quant = static_cast<float>(ParamAt(params, 1)) * 0.01f;
    if (vParam > 0.0f && vParam < 0.05f) {
        quant *= (vParam / 0.05f);
    }

    const double fx = (cxNorm < 0.5f) ? 1.0 : 0.0;
    const double fy = (cyNorm < 0.5f) ? 1.0 : 0.0;
    const double aspD = static_cast<double>(aspect);
    const double dx = aspD * fx - aspD * static_cast<double>(cxNorm);
    const double hOverW = static_cast<double>(height) / static_cast<double>(width);
    const double dy = fy * hOverW - static_cast<double>(cyNorm) * hOverW;
    const float invRaio = static_cast<float>(1.0 / (std::sqrt(dx * dx + dy * dy) * static_cast<double>(width)));

    LensVignetteRes out;
    out.centro[0] = static_cast<float>(width) * cxNorm;
    out.centro[1] = static_cast<float>(height) * cyNorm;
    out.aspecto = aspect;
    out.invRaio = invRaio;
    out.expoente = expoente;
    out.altas = altas;
    out.quantidade = quant;
    return out;
}

struct VignetteRes {
    float centro[2]{};
    float aspecto = 1.0f;
    float invRaio = 1.0f;
    float invSpread = 1.0f;
    float curva[4]{};
    float k = 2.5f;
    float cor[3]{};
    float forca = 0.75f;
    float e = 1.0f;
};

inline VignetteRes CalcVignette(const std::vector<float>& params, int width, int height, double par) {
    auto p = [&](size_t idx) -> double { return ParamWithDef(params, idx, kPadroesVignette); };
    const double wp = static_cast<double>(width) * par;
    const double diag = std::sqrt(wp * wp + static_cast<double>(height) * static_cast<double>(height));
    const float radius = std::max(0.1f, static_cast<float>(p(2) * 0.5 * diag));
    const double aVal = p(10);
    const float aspecto = static_cast<float>((aVal == 0.0 || aVal == 1.0) ? par : (par / aVal));
    const float spread = std::max(0.01f, static_cast<float>(p(3)));
    const float s = ClampF(static_cast<float>(p(4)), 0.001f, 0.999f);
    const float sMinusOne = s - 1.0f;

    VignetteRes out;
    out.centro[0] = static_cast<float>((p(0) * 0.01 + 0.5) * static_cast<double>(width));
    out.centro[1] = static_cast<float>((p(1) * 0.01 + 0.5) * static_cast<double>(height));
    out.aspecto = aspecto;
    out.invRaio = 1.0f / radius;
    out.invSpread = (spread < 1.0f) ? (1.0f / spread) : 1.0f;
    out.curva[0] = s;
    out.curva[1] = sMinusOne;
    out.curva[2] = 1.0f / s;
    out.curva[3] = 1.0f / sMinusOne;
    out.k = std::fabs(s - 0.5f) * 5.0f + 2.5f;
    out.cor[0] = static_cast<float>(p(7));
    out.cor[1] = static_cast<float>(p(8));
    out.cor[2] = static_cast<float>(p(9));
    out.forca = static_cast<float>(p(5) * 0.01);
    out.e = static_cast<float>(std::pow(2.0, p(6)));
    return out;
}

struct GradienteRes {
    float sx = 0.0f;
    float sy = 0.0f;
    float dx = 0.0f;
    float dy = 0.0f;
    float par = 1.0f;
    float invL = 0.0f;
    float curva[4]{};
    float k = 2.5f;
    float cor[3]{};
    float forca = 0.5f;
    float e = 1.0f;
};

inline GradienteRes CalcGradient(const std::vector<float>& params, int width, int height, double par) {
    auto p = [&](size_t idx) -> double { return ParamWithDef(params, idx, kPadroesGradient); };
    const float sx = static_cast<float>((p(0) * 0.01 + 0.5) * static_cast<double>(width));
    const float sy = static_cast<float>((p(1) * 0.01 + 0.5) * static_cast<double>(height));
    const float ex = static_cast<float>((p(2) * 0.01 + 0.5) * static_cast<double>(width));
    const float ey = static_cast<float>((p(3) * 0.01 + 0.5) * static_cast<double>(height));
    const float fPar = static_cast<float>(par);
    float ddx = (ex - sx) * fPar;
    float ddy = ey - sy;
    const float len = static_cast<float>(std::sqrt(static_cast<double>(ddx * ddx + ddy * ddy)));
    float invL = 0.0f;
    if (len != 0.0f) {
        ddx /= len;
        ddy /= len;
        invL = 1.0f / len;
    }
    const float s = static_cast<float>(p(4));
    const float sm1 = s - 1.0f;

    GradienteRes out;
    out.sx = sx;
    out.sy = sy;
    out.dx = ddx;
    out.dy = ddy;
    out.par = fPar;
    out.invL = invL;
    out.curva[0] = s;
    out.curva[1] = sm1;
    out.curva[2] = (s > 0.0f) ? (1.0f / s) : 0.0f;
    out.curva[3] = (s < 1.0f) ? (1.0f / sm1) : 0.0f;
    out.k = std::fabs(s - 0.5f) * 5.0f + 2.5f;
    out.cor[0] = static_cast<float>(p(7));
    out.cor[1] = static_cast<float>(p(8));
    out.cor[2] = static_cast<float>(p(9));
    out.forca = static_cast<float>(p(5) * 0.01);
    out.e = static_cast<float>(std::pow(2.0, p(6)));
    return out;
}

inline GradienteRes CalcGradExposure(const std::vector<float>& params, int width, int height, double par) {
    auto p = [&](size_t idx) -> double { return ParamWithDef(params, idx, kPadroesGradExposure); };
    std::vector<float> sub(10, 0.0f);
    for (int i = 0; i < 6; ++i) sub[static_cast<size_t>(i)] = static_cast<float>(p(static_cast<size_t>(i + 1)));
    GradienteRes out = CalcGradient(sub, width, height, par);
    const double mult = std::pow(2.0, p(0));
    out.cor[0] = static_cast<float>(p(7) * mult);
    out.cor[1] = static_cast<float>(p(8) * mult);
    out.cor[2] = static_cast<float>(p(9) * mult);
    out.e = 1.0f;
    return out;
}

struct SpotExposureRes {
    float cx = 0.0f;
    float cy = 0.0f;
    float aspecto = 1.0f;
    float invRaio = 1.0f;
    float invSpread = 1.0f;
    float curva[4]{};
    float k = 2.5f;
    float tint[3]{1.0f, 1.0f, 1.0f};
    bool inverte = false;
};

inline SpotExposureRes CalcSpotExposure(const std::vector<float>& params, int width, int height, double par) {
    auto p = [&](size_t idx) -> double { return ParamWithDef(params, idx, kPadroesMotorSpotExposure); };
    const double mult = std::pow(2.0, p(0));
    const double wp = static_cast<double>(width) * par;
    const double diag = std::sqrt(wp * wp + static_cast<double>(height) * static_cast<double>(height));
    const float radius = std::max(0.1f, static_cast<float>(p(3) * 0.5 * diag));
    const double aVal = p(10);
    const float aspecto = static_cast<float>((aVal == 0.0 || aVal == 1.0) ? par : (par / aVal));
    const float spread = std::max(0.01f, static_cast<float>(p(4)));
    const float s = ClampF(static_cast<float>(p(5)), 0.001f, 0.999f);
    const float sm1 = s - 1.0f;

    SpotExposureRes out;
    out.cx = static_cast<float>((p(1) * 0.01 + 0.5) * static_cast<double>(width));
    out.cy = static_cast<float>((p(2) * 0.01 + 0.5) * static_cast<double>(height));
    out.aspecto = aspecto;
    out.invRaio = 1.0f / radius;
    out.invSpread = (spread < 1.0f) ? (1.0f / spread) : 1.0f;
    out.curva[0] = s;
    out.curva[1] = 1.0f / s;
    out.curva[2] = sm1;
    out.curva[3] = 1.0f / sm1;
    out.k = std::fabs(s - 0.5f) * 5.0f + 2.5f;
    out.tint[0] = static_cast<float>(p(7) * mult);
    out.tint[1] = static_cast<float>(p(8) * mult);
    out.tint[2] = static_cast<float>(p(9) * mult);
    out.inverte = (p(11) == 1.0);
    return out;
}

struct SCurveRes {
    float e = 1.0f;
    float s = 0.5f;
    float lo = 0.0f;
    float k = 1.0f;
    float g = 1.0f;
    float invS = 2.0f;
    float invUmMenosS = 2.0f;
    float mistura = 1.0f;
    bool logMode = false;
};

inline SCurveRes CalcSCurve(const std::vector<float>& params) {
    const float c = static_cast<float>(ParamAt(params, 0) * 0.1);
    const float e = (c == 0.0f) ? 1.0f : (c < 0.0f ? static_cast<float>(1.0 / (1.0 - 4.0 * static_cast<double>(c))) : static_cast<float>(1.0 + 4.0 * static_cast<double>(c)));
    const float s = static_cast<float>(ClampD(ParamAt(params, 1), 0.01, 0.99));
    const float lo = static_cast<float>(std::min(0.4, ParamAt(params, 3)));
    const float hi = static_cast<float>(std::max(0.6, ParamAt(params, 4)));
    SCurveRes out;
    out.e = e;
    out.s = s;
    out.lo = lo;
    out.k = static_cast<float>(1.0 / (static_cast<double>(hi) - static_cast<double>(lo)));
    out.g = static_cast<float>(1.0 / (ParamAt(params, 2) * 2.3 * static_cast<double>(e) + 1.0));
    out.invS = static_cast<float>(1.0 / static_cast<double>(s));
    out.invUmMenosS = static_cast<float>(1.0 / (1.0 - static_cast<double>(s)));
    out.mistura = 1.0f;
    out.logMode = (ParamAt(params, 5) == 1.0);
    return out;
}

struct LiftGammaGainRes {
    float f[4]{};
    float a[3]{};
    float invG[3]{};
    float gain[3]{};
    float m1[3]{};
};

inline LiftGammaGainRes CalcLiftGammaGain(const std::vector<float>& params) {
    const float gs = std::max(0.1f, static_cast<float>(ParamAt(params, 0)));
    LiftGammaGainRes out;
    out.f[0] = gs;
    out.f[1] = 1.0f / gs;
    out.f[2] = static_cast<float>(ParamAt(params, 1)) * 0.01f;
    out.f[3] = static_cast<float>(std::pow(2.0, ParamAt(params, 2)));
    for (int i = 0; i < 3; ++i) {
        out.a[i] = static_cast<float>(ParamAt(params, static_cast<size_t>(3 + i))) - 1.0f;
        const float gm = std::max(0.001f, static_cast<float>(ParamAt(params, static_cast<size_t>(6 + i))));
        out.invG[i] = 1.0f / std::max(0.1f, gm);
        out.gain[i] = static_cast<float>(ParamAt(params, static_cast<size_t>(9 + i)));
        out.m1[i] = 1.0f - out.a[i];
    }
    return out;
}

inline constexpr float kPadroesHalation[15] = {
    25.0f, 50.0f, 0.0f, 50.0f, 0.0f, 20.0f, 1.0f, 0.4f, 0.1f, 0.25f, 0.3f, 1.0f, 0.0f, 0.0f, 0.0f
};

inline float HalationRampa(float x, float x0, float x1, float y0, float y1) {
    if (x <= x0) return y0;
    if (x >= x1) return y1;
    const float t = (x - x0) / (x1 - x0);
    return (y1 - y0) * t + y0;
}

struct HalationLayerRes {
    bool hasBlur = false;
    float sigmaV[3]{0.0f, 0.0f, 0.0f};
    float sigmaH[3]{0.0f, 0.0f, 0.0f};
    float peso = 0.0f;
    float escalaX[3]{1.0f, 1.0f, 1.0f};
    float escalaY[3]{1.0f, 1.0f, 1.0f};
};

struct HalationRes {
    bool active = false;
    float lo = -0.01f;
    float hi = 0.0f;
    float c = 1.0f;
    std::vector<HalationLayerRes> camadas;
    float t[3]{0.0f, 0.0f, 0.0f};
};

inline HalationRes CalcHalation(const std::vector<float>& params, int width) {
    HalationRes out;
    const float amount = static_cast<float>(ParamWithDef(params, 0, kPadroesHalation));
    const float size = static_cast<float>(ParamWithDef(params, 1, kPadroesHalation));
    if (amount == 0.0f || size == 0.0f || width <= 0) {
        return out;
    }

    const bool anamorphic = static_cast<float>(ParamWithDef(params, 2, kPadroesHalation)) > 0.5f;
    const float falloff = static_cast<float>(ParamWithDef(params, 3, kPadroesHalation));
    const float hlOnly = static_cast<float>(ParamWithDef(params, 4, kPadroesHalation));
    const float radiate = static_cast<float>(ParamWithDef(params, 5, kPadroesHalation));

    auto readTrio = [&](size_t startIdx, float dst[3]) {
        dst[0] = static_cast<float>(ParamWithDef(params, startIdx + 0, kPadroesHalation));
        dst[1] = static_cast<float>(ParamWithDef(params, startIdx + 1, kPadroesHalation));
        dst[2] = static_cast<float>(ParamWithDef(params, startIdx + 2, kPadroesHalation));
        if (dst[0] == 0.0f && dst[1] == 0.0f && dst[2] == 0.0f) {
            dst[0] = 1.0f;
            dst[1] = 1.0f;
            dst[2] = 1.0f;
        }
    };
    float cor[3]{1.0f, 0.4f, 0.1f};
    float spread[3]{0.25f, 0.3f, 1.0f};
    readTrio(6, cor);
    readTrio(9, spread);

    const float sizeTwice = std::max(size + size, 0.01f);
    if (hlOnly > 0.0f) {
        out.lo = std::max(0.0f, hlOnly - 50.0f) * hlOnly * 1e-4f;
        out.hi = out.lo + 1.0f;
        out.c = (hlOnly >= 50.0f) ? 0.0f : (1.0f - hlOnly / 50.0f);
    } else {
        out.lo = -0.01f;
        out.hi = 0.0f;
        out.c = 1.0f;
    }

    const float expBlur = (falloff < 100.0f)
        ? HalationRampa(falloff, 0.0f, 100.0f, 0.1f, 2.0f)
        : HalationRampa(falloff, 100.0f, 200.0f, 2.0f, 5.0f);
    const float expRad = (falloff < 100.0f)
        ? HalationRampa(falloff, 0.0f, 100.0f, 1.0f, 2.5f)
        : HalationRampa(falloff, 100.0f, 200.0f, 2.5f, 5.0f);

    const float pxScale = static_cast<float>(width) / 1920.0f;
    const float maxCor = std::max(cor[0], std::max(cor[1], cor[2]));
    const float anScale = HalationRampa(sizeTwice, 0.0f, 100.0f, 1.0f, 1.005f);

    auto escalaFn = [](float s, float p) -> float {
        const float d = (p <= 0.0f) ? 1.0f : ((p >= 1.0f) ? s : ((s - 1.0f) * p + 1.0f));
        return 1.0f / d;
    };

    out.camadas.reserve(5);
    for (int layer = 1; layer <= 5; ++layer) {
        const float tLin = HalationRampa(static_cast<float>(layer), 0.0f, 5.0f, 0.0f, 1.0f);
        float pBlur = static_cast<float>(std::pow(static_cast<double>(tLin), static_cast<double>(expBlur)));
        if (pBlur >= 1.0f) {
            pBlur = sizeTwice;
        } else if (pBlur > 0.0f) {
            pBlur *= sizeTwice;
        } else {
            pBlur = 0.0f;
        }
        const float sigBase = pBlur * 0.1f * pxScale;

        HalationLayerRes lr;
        lr.hasBlur = true;
        for (int i = 0; i < 3; ++i) {
            lr.sigmaV[i] = spread[i] * sigBase * (anamorphic ? 0.75f : 1.0f);
            lr.sigmaH[i] = spread[i] * sigBase * (anamorphic ? 1.5f : 1.0f);
            if (lr.sigmaV[i] < 0.5f) {
                lr.hasBlur = false;
            }
        }

        const float tRad = HalationRampa(static_cast<float>(layer), 0.0f, 6.0f, 0.0f, 1.0f);
        const float pRad = static_cast<float>(std::pow(static_cast<double>(tRad), static_cast<double>(expRad)));
        for (int i = 0; i < 3; ++i) {
            const float chanRatio = (maxCor == 0.0f) ? 0.0f : (cor[i] / maxCor);
            const float radIn = (sizeTwice * 1e-4f * radiate) * chanRatio;
            const float radPct = HalationRampa(radIn, 0.0f, 100.0f, 1.0f, 2.0f);
            const float sX = anamorphic ? (radPct * anScale) : radPct;
            const float sY = radPct;
            lr.escalaX[i] = escalaFn(sX, pRad);
            lr.escalaY[i] = escalaFn(sY, pRad);
        }

        lr.peso = (1.0f / static_cast<float>(layer)) *
            HalationRampa(static_cast<float>(6 - layer), 0.0f, 5.0f, 0.0f, 1.0f);
        out.camadas.push_back(lr);
    }

    for (int i = 0; i < 3; ++i) {
        out.t[i] = std::min(1.0f, cor[i] * amount * 0.01f);
    }
    out.active = true;
    return out;
}

} // namespace am::mblooks
