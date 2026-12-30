#include "gl_deep_glow2.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

#ifdef __ANDROID__
#include <GLES3/gl3.h>
#endif

namespace am {
namespace deepglow2 {
namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kHalfPi = 1.57079632679489661923;

struct FadeEntry {
    int start;
    int len;
};

constexpr FadeEntry kFadeTable[9] = {
    {0, 20},
    {0, 40},
    {55, 55},
    {10, 70},
    {20, 100},
    {35, 105},
    {60, 100},
    {90, 90},
    {110, 110},
};

struct QualityPreset {
    float steps;
    float res;
    int margin;
};

bool LookupPreset(int q, QualityPreset& out) {
    switch (q) {
        case 1: out = {0.25f, 0.80f, 75}; return true;
        case 2: out = {0.25f, 0.85f, 55}; return true;
        case 3: out = {0.33f, 0.90f, 45}; return true;
        case 4: out = {0.50f, 0.90f, 40}; return true;
        case 5: out = {0.50f, 0.97f, 30}; return true;
        case 6: out = {1.00f, 1.00f, 10}; return true;
        default: return false;
    }
}

void CalcCorner(
    double radius,
    double aspect,
    double cosH,
    double sinH,
    double cosV,
    double sinV,
    double sx,
    double sy,
    double outCorner[2]) {
    const double baseX = radius * sx;
    const double baseY = radius * sy;
    double x0, y0, x1, y1, t;
    if (aspect >= 1.0) {
        x0 = baseX;
        y0 = baseY;
        x1 = cosH * sx;
        y1 = sinV * sy;
        t = aspect - 1.0;
    } else {
        x0 = cosV * sx;
        y0 = sinH * sy;
        x1 = baseX;
        y1 = baseY;
        t = aspect;
    }
    const double u = std::clamp(t, 0.0, 1.0);
    outCorner[0] = (1.0 - u) * x0 + u * x1;
    outCorner[1] = (1.0 - u) * y0 + u * y1;
}

int Metade(int n) {
    return std::max(1, (n + 1) / 2);
}

uint64_t MakeTramaKey(float passos, double stride, double sigma) {
    const int64_t a = static_cast<int64_t>(std::llround(static_cast<double>(passos) * 1000.0));
    const int64_t b = static_cast<int64_t>(std::llround(stride * 100000.0));
    const int64_t c = static_cast<int64_t>(std::llround(sigma * 10000.0));
    uint64_t h = 14695981039346656037ULL;
    auto mix64 = [&](int64_t val) {
        h ^= static_cast<uint64_t>(val);
        h *= 1099511628211ULL;
    };
    mix64(a);
    mix64(b);
    mix64(c);
    return h;
}

double CachedTrama(TramaCache* cache, float passos, double stride, double sigma) {
    if (!cache) return CalcTrama(passos, stride, sigma);
    const uint64_t key = MakeTramaKey(passos, stride, sigma);
    auto it = cache->find(key);
    if (it != cache->end()) return it->second;
    if (cache->size() >= 4096u) cache->clear();
    const double val = CalcTrama(passos, stride, sigma);
    (*cache)[key] = val;
    return val;
}

} // namespace

int NormalizeQuality(int rawQual) {
    if (rawQual == 7) return 6;
    if (rawQual >= 1 && rawQual <= 8) return rawQual;
    return 3;
}

int NormalizeTint(int rawTint) {
    if (rawTint == 2) return 3;
    if (rawTint == 1 || rawTint == 3 || rawTint == 4) return rawTint;
    return 1;
}

bool IsCustomQuality(int qualidade) {
    const int q = NormalizeQuality(qualidade);
    return q == 6 || q == 8;
}

float CalcGama(const Valores& v) {
    if (v.gamaAuto) return 2.4f;
    return static_cast<float>(static_cast<double>(v.gama) * 0.012 + 1.0);
}

float CalcMaiorMultiplicador(const Valores& v) {
    if (!v.aberracaoDoGlow) return 1.0f;
    float mx = v.multiplicadores[0] * 0.01f;
    mx = std::max(mx, v.multiplicadores[1] * 0.01f);
    mx = std::max(mx, v.multiplicadores[2] * 0.01f);
    return std::max(mx, 0.0f);
}

bool CalcMultiplicadoresDoGlow(const Valores& v, float outMult[3]) {
    if (!v.aberracaoDoGlow) return false;
    bool allOne = true;
    for (int i = 0; i < 3; ++i) {
        outMult[i] = static_cast<float>(static_cast<double>(v.multiplicadores[i]) * 0.01);
        if (std::fabs(outMult[i] - 1.0f) > 1e-6f) {
            allOne = false;
        }
    }
    return !allOne;
}

void CalcMultEscala(const Valores& v, float scale, float& outSteps, float& outRes) {
    const float safeScale = (std::isfinite(scale) && scale > 0.001f) ? scale : 1.0f;
    QualityPreset qp{};
    if (LookupPreset(NormalizeQuality(v.qualidade), qp)) {
        outSteps = qp.steps / safeScale;
        outRes = qp.res;
    } else {
        outSteps = v.passos / safeScale;
        outRes = static_cast<float>(static_cast<double>(v.resolucao) * 0.01);
    }
}

void CalcMargens(const Valores& v, float scale, int outMargens[4]) {
    const float safeScale = (std::isfinite(scale) && scale > 0.001f) ? scale : 1.0f;
    const float mult = CalcMaiorMultiplicador(v);
    const double raioPx = static_cast<double>(std::max(0.0f, v.raio)) * safeScale * mult;
    const double kFactor = v.anguloLigado ? 0.9 : 0.7;
    const double baseR = static_cast<float>(kFactor * 0.7 * raioPx);

    double angleRad = 0.0;
    if (v.anguloLigado) {
        const float degMod = std::fmod(v.angulo, 360.0f);
        angleRad = static_cast<float>(degMod * (kPi / 180.0));
    }
    const double aspect = static_cast<double>(v.aspecto);
    const double cosH = std::fabs(std::cos(angleRad)) * raioPx;
    const double sinH = std::fabs(std::sin(angleRad)) * raioPx;
    const double cosV = std::fabs(std::cos(angleRad + kHalfPi)) * raioPx;
    const double sinV = std::fabs(std::sin(angleRad + kHalfPi)) * raioPx;

    double c0[2], c1[2], c2[2], c3[2];
    CalcCorner(baseR, aspect, cosH, sinH, cosV, sinV, -1.0, -1.0, c0);
    CalcCorner(baseR, aspect, cosH, sinH, cosV, sinV, 1.0, -1.0, c1);
    CalcCorner(baseR, aspect, cosH, sinH, cosV, sinV, 1.0, 1.0, c2);
    CalcCorner(baseR, aspect, cosH, sinH, cosV, sinV, -1.0, 1.0, c3);

    int left = -static_cast<int>(std::floor(std::min(c0[0], c3[0])));
    int top = -static_cast<int>(std::ceil(std::max(c0[1], c1[1])));
    int right = static_cast<int>(std::floor(std::min(c1[0], c2[0])));
    int bottom = static_cast<int>(std::ceil(std::max(c2[1], c3[1])));

    const int q = NormalizeQuality(v.qualidade);
    QualityPreset qp{};
    int presetPad = LookupPreset(q, qp) ? static_cast<int>(static_cast<float>(qp.margin) * safeScale) : 0;
    int extraPad = static_cast<int>(std::ceil(8.0 / static_cast<double>(safeScale)));
    if (q == 8) {
        const double resFrac = static_cast<double>(v.resolucao) * 0.01;
        presetPad = static_cast<int>((1.1 - resFrac) * (40.0 * static_cast<double>(safeScale)));
        extraPad = static_cast<int>(std::ceil(static_cast<double>(extraPad) * 0.5));
    }
    const int pad = presetPad + extraPad;
    outMargens[0] = std::max(0, left + pad);
    outMargens[1] = std::max(0, top + pad);
    outMargens[2] = std::max(0, right + pad);
    outMargens[3] = std::max(0, bottom + pad);
}

std::vector<Nivel> CalcNiveis(const Valores& v, int workW, int workH, float scale) {
    const float safeScale = (std::isfinite(scale) && scale > 0.001f) ? scale : 1.0f;
    float r = std::max(0.0f, v.raio) * safeScale;
    const float rOrig = r / safeScale;
    const int q = NormalizeQuality(v.qualidade);
    float stepsMult = 1.0f;
    float resMult = 1.0f;
    CalcMultEscala(v, safeScale, stepsMult, resMult);

    const double aspectPos = static_cast<double>(v.aspecto);
    const double aspectNeg = std::fabs(2.0 - aspectPos);

    int count = 1;
    while (count < 11) {
        r = static_cast<float>(static_cast<double>(r) * 0.5);
        if (r <= 1.0f) break;
        ++count;
    }
    if (count >= 11) count = 10;

    std::vector<float> rs;
    std::vector<float> ress;
    std::vector<float> fades;
    rs.reserve(static_cast<size_t>(count));
    ress.reserve(static_cast<size_t>(count));
    fades.reserve(static_cast<size_t>(count));

    int finalCount = count;
    for (int i = 0; i < finalCount; ++i) {
        float curR = (i == 0) ? r : static_cast<float>(static_cast<double>(rs.back()) * 2.0);
        float curRes = resMult;
        if (i == 0) {
            if (q != 8 && q >= 4) curRes = 1.0f;
        } else if (q != 8) {
            curRes = ress.back() * resMult;
        }
        float curFade = 1.0f;
        if (q == 6) {
            const double d = std::max(static_cast<double>(curR) * aspectPos,
                                      static_cast<double>(curR) * aspectNeg);
            curFade = static_cast<float>(std::min(1.0, d * 0.2));
        } else if (i > 0 && q != 8) {
            const int fadeIdx = std::min(i - 1, 8);
            const FadeEntry& fe = kFadeTable[fadeIdx];
            const float raw = (rOrig - static_cast<float>(fe.start)) / static_cast<float>(fe.len);
            curFade = std::clamp(raw, 0.0f, 1.0f);
        }
        rs.push_back(curR);
        ress.push_back(curRes);
        fades.push_back(curFade);
        if (curFade == 0.0f && q != 6) {
            finalCount = i + 1;
            break;
        }
    }

    if (q == 6 && !fades.empty()) {
        fades.back() = 1.0f;
        rs.back() = std::max(rs.back(), 1.0f);
    }

    std::vector<Nivel> levels;
    levels.reserve(rs.size());
    for (size_t i = 0; i < rs.size(); ++i) {
        const double rx = static_cast<double>(rs[i] * ress[i]);
        const double dx = rx * aspectPos;
        const double dy = rx * aspectNeg;
        const int passosL = std::max(1, static_cast<int>(std::ceil(static_cast<double>(stepsMult) * dx)));
        const int passosA = std::max(1, static_cast<int>(std::ceil(static_cast<double>(stepsMult) * dy)));
        const int larg = std::max(1, static_cast<int>(std::ceil(static_cast<double>(workW) * ress[i])));
        const int alt = std::max(1, static_cast<int>(std::ceil(static_cast<double>(workH) * ress[i])));
        const float sx = static_cast<float>((dx / static_cast<double>(larg)) * (1.0 / static_cast<double>(passosL)));
        const float sy = static_cast<float>((dy / static_cast<double>(alt)) * (1.0 / static_cast<double>(passosA)));
        levels.push_back(Nivel{
            rs[i], ress[i], fades[i], passosL, passosA, larg, alt, sx, sy,
        });
    }
    return levels;
}

void CalcPassadas(const Nivel& n, const Valores& v, float scale, Passada& outH, Passada& outV) {
    if (!v.anguloLigado) {
        outH = {static_cast<float>(n.passosL), n.strideX, 0.0f, n.fade, true};
        outV = {static_cast<float>(n.passosA), 0.0f, n.strideY, 1.0f, false};
        return;
    }
    const float degMod = std::fmod(v.angulo, 360.0f);
    const double rad = static_cast<double>(static_cast<float>(degMod * (kPi / 180.0)));
    float stepsMult = 1.0f;
    float resUnused = 1.0f;
    CalcMultEscala(v, scale, stepsMult, resUnused);
    const double invMult = 1.0 / static_cast<double>(stepsMult);
    const double radV = rad + kHalfPi;
    outH = {
        static_cast<float>(n.passosL),
        static_cast<float>((std::cos(rad) / static_cast<double>(n.largura)) * invMult),
        static_cast<float>((std::sin(rad) / static_cast<double>(n.altura)) * invMult),
        n.fade,
        true,
    };
    outV = {
        static_cast<float>(n.passosA),
        static_cast<float>((std::cos(radV) / static_cast<double>(n.largura)) * invMult),
        static_cast<float>((std::sin(radV) / static_cast<double>(n.altura)) * invMult),
        1.0f,
        false,
    };
}

double CalcTrama(float passos, double stride, double sigmaExtra) {
    const double n = static_cast<double>(std::max(passos, 1.0f));
    const double absS = std::fabs(stride);
    const int minBin = static_cast<int>(std::floor(-n * absS)) - 2;
    const int maxBin = static_cast<int>(std::ceil(n * absS)) + 4;
    const int len = std::max(2, maxBin - minBin + 1);
    std::vector<double> bins(static_cast<size_t>(len), 0.0);

    for (double x = -n; x <= n + 1e-6; x += 1.0) {
        const double u = x / n;
        const double w = std::exp((-0.5 * u * u) / 0.06);
        const double pos = x * absS;
        const double f = std::floor(pos);
        const double frac = pos - f;
        const int idx = static_cast<int>(f) - minBin;
        if (idx >= 0 && idx + 1 < len) {
            bins[static_cast<size_t>(idx)] += (1.0 - frac) * w;
            bins[static_cast<size_t>(idx + 1)] += frac * w;
        }
    }

    if (sigmaExtra > 0.05) {
        const int r = static_cast<int>(std::ceil(4.0 * sigmaExtra));
        const int kLen = r * 2 + 1;
        std::vector<double> kernel(static_cast<size_t>(kLen), 0.0);
        double kSum = 0.0;
        for (int i = 0; i < kLen; ++i) {
            const double d = static_cast<double>(i - r) / sigmaExtra;
            const double g = std::exp(-0.5 * d * d);
            kernel[static_cast<size_t>(i)] = g;
            kSum += g;
        }
        std::vector<double> conv(static_cast<size_t>(len + r * 2), 0.0);
        for (int i = 0; i < len; ++i) {
            const double bv = bins[static_cast<size_t>(i)];
            if (bv == 0.0) continue;
            for (int j = 0; j < kLen; ++j) {
                conv[static_cast<size_t>(i + j)] += (bv * kernel[static_cast<size_t>(j)]) / kSum;
            }
        }
        bins.swap(conv);
    }

    const int boxWidth = static_cast<int>(std::ceil(absS)) * 2 + 1;
    const int halfBox = boxWidth / 2;
    const int blen = static_cast<int>(bins.size());
    std::vector<double> prefix(static_cast<size_t>(blen + 1), 0.0);
    for (int i = 0; i < blen; ++i) {
        prefix[static_cast<size_t>(i + 1)] = prefix[static_cast<size_t>(i)] + bins[static_cast<size_t>(i)];
    }

    double maxAvg = 0.0;
    double maxDiff = 0.0;
    for (int i = 0; i < blen; ++i) {
        const int lo = std::max(0, i - halfBox);
        const int hi = std::min(blen, i + halfBox + 1);
        const double avg = (prefix[static_cast<size_t>(hi)] - prefix[static_cast<size_t>(lo)]) / static_cast<double>(boxWidth);
        maxAvg = std::max(maxAvg, avg);
        maxDiff = std::max(maxDiff, std::fabs(bins[static_cast<size_t>(i)] - avg));
    }
    return maxDiff / std::max(maxAvg, 1e-12);
}

double CalcVarDoDesfoque(float passos, double stride) {
    const double n = static_cast<double>(std::max(passos, 1.0f));
    double wSum = 0.0;
    double wx2Sum = 0.0;
    for (double x = -n; x <= n + 1e-6; x += 1.0) {
        const double u = x / n;
        const double w = std::exp((-0.5 * u * u) / 0.06);
        wx2Sum += w * x * x;
        wSum += w;
    }
    return (stride * stride * wx2Sum) / std::max(wSum, 1e-12);
}

GradeMenor CalcGradeMenor(
    const Passada& pH,
    const Passada& pV,
    const float* multOrNull,
    double varXBase,
    double varYBase,
    int w,
    int h,
    TramaCache* cache) {
    GradeMenor gm{};
    if (pH.strideY != 0.0f || pV.strideX != 0.0f) return gm;

    float stepsX[3];
    float stepsY[3];
    for (int c = 0; c < 3; ++c) {
        stepsX[c] = multOrNull ? std::max(pH.passos * multOrNull[c], 1.0f) : pH.passos;
        stepsY[c] = multOrNull ? std::max(pV.passos * multOrNull[c], 1.0f) : pV.passos;
    }
    const float maxX = std::max({stepsX[0], stepsX[1], stepsX[2]});
    const float maxY = std::max({stepsY[0], stepsY[1], stepsY[2]});
    if (maxX < 6.0f || maxY < 6.0f) return gm;

    const double sigmaPxX = std::sqrt(varXBase) * static_cast<double>(w);
    const double sigmaPxY = std::sqrt(varYBase) * static_cast<double>(h);
    for (int c = 0; c < 3; ++c) {
        if (CachedTrama(cache, stepsX[c], static_cast<double>(pH.strideX) * static_cast<double>(w), sigmaPxX) > 0.02) {
            return gm;
        }
        if (CachedTrama(cache, stepsY[c], static_cast<double>(pV.strideY) * static_cast<double>(h), sigmaPxY) > 0.02) {
            return gm;
        }
    }

    double varTotX[3];
    double varTotY[3];
    for (int c = 0; c < 3; ++c) {
        varTotX[c] = varXBase + CalcVarDoDesfoque(stepsX[c], static_cast<double>(pH.strideX));
        varTotY[c] = varYBase + CalcVarDoDesfoque(stepsY[c], static_cast<double>(pV.strideY));
    }
    const double minVarX = std::min({varTotX[0], varTotX[1], varTotX[2]});
    const double minVarY = std::min({varTotY[0], varTotY[1], varTotY[2]});

    int mip = 0;
    int mw = w;
    int mh = h;
    double mipVarX = 0.0;
    double mipVarY = 0.0;
    while (mip < 8) {
        const int nw = Metade(mw);
        const int nh = Metade(mh);
        const double nextVarX = mipVarX + 1.5 / (static_cast<double>(nw) * static_cast<double>(nw));
        const double nextVarY = mipVarY + 1.5 / (static_cast<double>(nh) * static_cast<double>(nh));
        const bool okX = (minVarX > nextVarX) && (std::sqrt(minVarX - nextVarX) * static_cast<double>(nw) >= 3.0);
        const bool okY = (minVarY > nextVarY) && (std::sqrt(minVarY - nextVarY) * static_cast<double>(nh) >= 3.0);
        if (!okX || !okY) break;
        ++mip;
        mw = nw;
        mh = nh;
        mipVarX = nextVarX;
        mipVarY = nextVarY;
    }
    if (mip == 0) return gm;

    gm.valid = true;
    gm.mip = mip;
    gm.largura = mw;
    gm.altura = mh;
    for (int c = 0; c < 3; ++c) {
        gm.sigmaX[c] = static_cast<float>(std::sqrt(std::max(0.0, varTotX[c] - mipVarX)) * static_cast<double>(mw));
        gm.sigmaY[c] = static_cast<float>(std::sqrt(std::max(0.0, varTotY[c] - mipVarY)) * static_cast<double>(mh));
    }
    return gm;
}

PreParams CalcPre(const Valores& v, int workW, int workH) {
    PreParams p{};
    p.gama = CalcGama(v);
    p.corrigeGama = (p.gama > 1.01f);
    p.limiar = static_cast<float>(static_cast<double>(v.limiar) * 0.01);
    if (p.limiar > 0.0f) {
        p.suave = static_cast<float>(std::min(std::max(static_cast<double>(v.suave) * 0.01, 0.001),
                                              static_cast<double>(p.limiar)));
    } else {
        p.suave = 0.001f;
    }
    p.vies = static_cast<float>(static_cast<double>(v.vies) * 0.01);
    p.exposicao = std::max(v.exposicao, 0.001f);
    p.mistura = v.mistura;
    p.vista = (v.vista == 2) ? 2 : 1;
    p.modoDoLimiar = v.modoDoLimiar;
    const float dist = v.aberracaoDoPixel ? v.distanciaDaAberracao : 0.0f;
    p.modoDaAberracao = (dist == 0.0f) ? 0 : v.canaisDaAberracao;
    p.aberracaoX = (workW > 0) ? (dist / static_cast<float>(workW)) : 0.0f;
    p.aberracaoY = (workH > 0) ? (dist / static_cast<float>(workH)) : 0.0f;
    return p;
}

PosParams CalcPos(const Valores& v) {
    PosParams p{};
    p.gama = CalcGama(v);
    p.corrigeGama = (p.gama > 1.01f);
    p.mistura = v.mistura;
    p.exposicao = std::max(v.exposicao, 0.001f);
    p.modoDoTint = v.misturaDoTint;
    const int t = NormalizeTint(v.tint);
    const float tintStr = static_cast<float>(static_cast<double>(v.forcaDoTint) * 0.01);
    const bool tintActive = (t != 1 && tintStr > 0.001f);
    p.forcaDoTint = tintActive ? tintStr : 0.0f;
    p.duocolor = tintActive && (t == 4);
    for (int i = 0; i < 3; ++i) {
        p.corDoTint[i] = std::min(v.corDoTint[i], 1.0f);
        p.corDeFora[i] = (t == 4) ? std::min(v.corDeFora[i], 1.0f) : 0.0f;
    }
    p.misturaDoTonemap = static_cast<float>(static_cast<double>(v.misturaDoTonemap) * 0.01);
    p.tonemap = (p.misturaDoTonemap > 0.001f) ? v.tonemap : 1;
    return p;
}

int CalcOpacidadeDaFonte(const Valores& v) {
    const int raw = static_cast<int>(std::ceil(static_cast<double>(v.opacidadeDaFonte) * 2.55));
    return std::clamp(raw, 0, 255);
}

} // namespace deepglow2
} // namespace am

#ifdef __ANDROID__
namespace am {
namespace deepglow2 {
namespace {

constexpr const char* kShaderNames[State::kShaderCount] = {
    "subir.frag",
    "pre.frag",
    "desce.frag",
    "desfoque.frag",
    "gauss.frag",
    "sobe.frag",
    "amplia.frag",
    "pos.frag",
    "saida.frag",
};

constexpr const char* kDG2Vert = R"(#version 300 es
out vec2 vTexCoord;
void main() {
    vTexCoord = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
    gl_Position = vec4(vTexCoord * 2.0 - 1.0, 0.0, 1.0);
}
)";

void Set1i(uint32_t prog, const char* name, int v) {
    const GLint loc = glGetUniformLocation(prog, name);
    if (loc >= 0) glUniform1i(loc, v);
}

void Set2i(uint32_t prog, const char* name, int a, int b) {
    const GLint loc = glGetUniformLocation(prog, name);
    if (loc >= 0) glUniform2i(loc, a, b);
}

void Set1f(uint32_t prog, const char* name, float a) {
    const GLint loc = glGetUniformLocation(prog, name);
    if (loc >= 0) glUniform1f(loc, a);
}

void Set2f(uint32_t prog, const char* name, float a, float b) {
    const GLint loc = glGetUniformLocation(prog, name);
    if (loc >= 0) glUniform2f(loc, a, b);
}

void Set3f(uint32_t prog, const char* name, float a, float b, float c) {
    const GLint loc = glGetUniformLocation(prog, name);
    if (loc >= 0) glUniform3f(loc, a, b, c);
}

void BindTex(uint32_t prog, const char* name, int unit, uint32_t tex) {
    glActiveTexture(GL_TEXTURE0 + static_cast<GLenum>(unit));
    glBindTexture(GL_TEXTURE_2D, tex);
    Set1i(prog, name, unit);
}

void UnbindTexs(int count) {
    for (int i = count - 1; i >= 0; --i) {
        glActiveTexture(GL_TEXTURE0 + static_cast<GLenum>(i));
        glBindTexture(GL_TEXTURE_2D, 0);
    }
}

uint32_t GetProg(State& st, const Host& host, int idx) {
    if (idx < 0 || idx >= State::kShaderCount) return 0;
    if (st.progs[idx] != 0) return st.progs[idx];
    if (st.progsAttempted[idx]) return 0;
    st.progsAttempted[idx] = true;
    if (!host.loadAsset || !host.linkProgram) return 0;

    if (!st.comumAttempted) {
        st.comumAttempted = true;
        host.loadAsset("deepglow2/comum.glsl", st.comumGlsl, host.ctx);
    }
    if (st.comumGlsl.empty()) return 0;

    std::string body;
    const std::string path = std::string("deepglow2/") + kShaderNames[idx];
    if (!host.loadAsset(path.c_str(), body, host.ctx) || body.empty()) return 0;

    const std::string fullSrc = std::string("#version 300 es\n") + st.comumGlsl + "\n" + body;
    const std::string label = std::string("deepglow2/") + kShaderNames[idx];
    st.progs[idx] = host.linkProgram(kDG2Vert, fullSrc.c_str(), label.c_str(), host.ctx);
    return st.progs[idx];
}

void DeleteTarget(PooledTarget& t) {
    if (t.fbo != 0) {
        glDeleteFramebuffers(1, &t.fbo);
        t.fbo = 0;
    }
    if (t.tex != 0) {
        glDeleteTextures(1, &t.tex);
        t.tex = 0;
    }
}

bool CreateTarget(int w, int h, bool wantFloat, PooledTarget& out) {
    GLuint tex = 0;
    GLuint fbo = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    const GLenum internalFmt = wantFloat ? GL_RGBA16F : GL_RGBA8;
    const GLenum pixType = wantFloat ? GL_HALF_FLOAT : GL_UNSIGNED_BYTE;
    while (glGetError() != GL_NO_ERROR) {}
    glTexImage2D(GL_TEXTURE_2D, 0, static_cast<GLint>(internalFmt), w, h, 0, GL_RGBA, pixType, nullptr);
    const bool allocOk = (glGetError() == GL_NO_ERROR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_MIRRORED_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_MIRRORED_REPEAT);
    glGenFramebuffers(1, &fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
    const GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glBindTexture(GL_TEXTURE_2D, 0);
    if (!allocOk || status != GL_FRAMEBUFFER_COMPLETE) {
        glDeleteFramebuffers(1, &fbo);
        glDeleteTextures(1, &tex);
        return false;
    }
    out.w = w;
    out.h = h;
    out.tex = tex;
    out.fbo = fbo;
    out.isFloat = wantFloat;
    return true;
}

PooledTarget* AcquireTarget(
    State& st,
    std::vector<PooledTarget*>& usedInRun,
    std::vector<PooledTarget*>& liveHandles,
    int w,
    int h) {
    for (auto it = st.pool.begin(); it != st.pool.end(); ++it) {
        if (it->w == w && it->h == h && (st.forceRgba8 ? !it->isFloat : it->isFloat)) {
            PooledTarget* ptr = new (std::nothrow) PooledTarget(*it);
            st.pool.erase(it);
            if (!ptr) return nullptr;
            ptr->lastUsedFrame = st.frameSeq;
            usedInRun.push_back(ptr);
            liveHandles.push_back(ptr);
            return ptr;
        }
    }
    PooledTarget fresh{};
    if (!st.forceRgba8) {
        if (!CreateTarget(w, h, true, fresh)) {
            st.forceRgba8 = true;
            if (!CreateTarget(w, h, false, fresh)) return nullptr;
        }
    } else {
        if (!CreateTarget(w, h, false, fresh)) return nullptr;
    }
    fresh.lastUsedFrame = st.frameSeq;
    PooledTarget* ptr = new (std::nothrow) PooledTarget(fresh);
    if (!ptr) {
        DeleteTarget(fresh);
        return nullptr;
    }
    usedInRun.push_back(ptr);
    liveHandles.push_back(ptr);
    return ptr;
}

void ReleaseTarget(State& st, std::vector<PooledTarget*>& liveHandles, PooledTarget* t) {
    if (!t) return;
    auto it = std::find(liveHandles.begin(), liveHandles.end(), t);
    if (it != liveHandles.end()) {
        liveHandles.erase(it);
        t->lastUsedFrame = st.frameSeq;
        st.pool.push_back(*t);
    }
}

struct GlStateGuard {
    GLint fbo = 0;
    GLint vp[4] = {0, 0, 0, 0};
    GLboolean blend = GL_FALSE;
    GLboolean scissor = GL_FALSE;
    GLint blendSrcRgb = GL_ONE;
    GLint blendDstRgb = GL_ZERO;
    GLint blendSrcA = GL_ONE;
    GLint blendDstA = GL_ZERO;
    GLint activeTex = GL_TEXTURE0;
    GLint prog = 0;
    GLint vao = 0;

    GlStateGuard() {
        glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &fbo);
        glGetIntegerv(GL_VIEWPORT, vp);
        blend = glIsEnabled(GL_BLEND);
        scissor = glIsEnabled(GL_SCISSOR_TEST);
        glGetIntegerv(GL_BLEND_SRC_RGB, &blendSrcRgb);
        glGetIntegerv(GL_BLEND_DST_RGB, &blendDstRgb);
        glGetIntegerv(GL_BLEND_SRC_ALPHA, &blendSrcA);
        glGetIntegerv(GL_BLEND_DST_ALPHA, &blendDstA);
        glGetIntegerv(GL_ACTIVE_TEXTURE, &activeTex);
        glGetIntegerv(GL_CURRENT_PROGRAM, &prog);
        glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &vao);
    }
    ~GlStateGuard() {
        glDisable(GL_SCISSOR_TEST);
        if (scissor) glEnable(GL_SCISSOR_TEST);
        if (blend) glEnable(GL_BLEND); else glDisable(GL_BLEND);
        glBlendFuncSeparate(static_cast<GLenum>(blendSrcRgb), static_cast<GLenum>(blendDstRgb),
                            static_cast<GLenum>(blendSrcA), static_cast<GLenum>(blendDstA));
        glUseProgram(static_cast<GLuint>(prog));
        glBindVertexArray(static_cast<GLuint>(vao));
        glActiveTexture(static_cast<GLenum>(activeTex));
        glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(fbo));
        glViewport(vp[0], vp[1], vp[2], vp[3]);
    }
};

struct Roi {
    float x0, y0, x1, y1;
};

Roi ExpandRoi(const Roi& r, float dx, float dy) {
    return {r.x0 - dx, r.y0 - dy, r.x1 + dx, r.y1 + dy};
}

void ApplyScissor(int w, int h, const Roi* roi) {
    if (!roi) {
        glDisable(GL_SCISSOR_TEST);
        return;
    }
    const int sx0 = std::max(0, static_cast<int>(std::floor(roi->x0 * static_cast<float>(w))) - 1);
    const int sy0 = std::max(0, static_cast<int>(std::floor(roi->y0 * static_cast<float>(h))) - 1);
    const int sx1 = std::min(w, static_cast<int>(std::ceil(roi->x1 * static_cast<float>(w))) + 1);
    const int sy1 = std::min(h, static_cast<int>(std::ceil(roi->y1 * static_cast<float>(h))) + 1);
    glEnable(GL_SCISSOR_TEST);
    glScissor(sx0, sy0, std::max(1, sx1 - sx0), std::max(1, sy1 - sy0));
}

void EnableGlowBlend(int mistura) {
    glEnable(GL_BLEND);
    if (mistura == 1) {
        glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_COLOR);
    } else {
        glBlendFunc(GL_ONE, GL_ONE);
    }
}

void DrawQuad(const Host& host) {
    glBindVertexArray(host.vao);
    glDrawArrays(GL_TRIANGLES, 0, 3);
}

enum ShaderIdx {
    kSubir = 0,
    kPre = 1,
    kDesce = 2,
    kDesfoque = 3,
    kGauss = 4,
    kSobe = 5,
    kAmplia = 6,
    kPos = 7,
    kSaida = 8,
};

struct DesceChain {
    PooledTarget* base = nullptr;
    std::vector<PooledTarget*> mips;
};

struct RunCtx {
    State& st;
    const Host& host;
    const Valores& v;
    int workW = 1;
    int workH = 1;
    float scale = 1.0f;
    Roi baseRoi{};
    Roi preRoi{};
    std::vector<PooledTarget*> allAlloc;
    std::vector<PooledTarget*> liveHandles;

    PooledTarget* Acq(int w, int h) {
        return AcquireTarget(st, allAlloc, liveHandles, w, h);
    }
    void Rel(PooledTarget* t) {
        ReleaseTarget(st, liveHandles, t);
    }
    void Cleanup() {
        for (PooledTarget* t : liveHandles) {
            t->lastUsedFrame = st.frameSeq;
            st.pool.push_back(*t);
        }
        liveHandles.clear();
        for (PooledTarget* t : allAlloc) {
            delete t;
        }
        allAlloc.clear();
        // Prune targets idle for > 2 frames
        std::vector<PooledTarget> kept;
        kept.reserve(st.pool.size());
        for (auto& pt : st.pool) {
            if (st.frameSeq - pt.lastUsedFrame > 2) {
                DeleteTarget(pt);
            } else {
                kept.push_back(pt);
            }
        }
        st.pool.swap(kept);
    }
};

PooledTarget* RunDesfoquePass(
    RunCtx& rc,
    PooledTarget* src,
    const Passada& pas,
    const float* multOrNull,
    int w,
    int h,
    PooledTarget* accumDst,
    int mistura) {
    const uint32_t p = GetProg(rc.st, rc.host, kDesfoque);
    if (!p || !src) return nullptr;
    PooledTarget* dst = accumDst ? accumDst : rc.Acq(w, h);
    if (!dst) return nullptr;
    glBindFramebuffer(GL_FRAMEBUFFER, dst->fbo);
    glViewport(0, 0, w, h);
    if (accumDst) EnableGlowBlend(mistura);
    else glDisable(GL_BLEND);

    glUseProgram(p);
    BindTex(p, "uEntrada", 0, src->tex);
    Set2i(p, "uTamanho", w, h);
    Set1f(p, "uPassos", pas.passos);
    Set2f(p, "uStride", pas.strideX, pas.strideY);
    Set1f(p, "uFade", pas.fade);
    Set1i(p, "uLargura", pas.largura ? 1 : 0);
    Set1i(p, "uAberracao", multOrNull ? 1 : 0);
    if (multOrNull) Set3f(p, "uMult", multOrNull[0], multOrNull[1], multOrNull[2]);
    else Set3f(p, "uMult", 1.0f, 1.0f, 1.0f);
    DrawQuad(rc.host);
    UnbindTexs(1);
    glDisable(GL_BLEND);
    return dst;
}

PooledTarget* RunGradeMenor(
    RunCtx& rc,
    DesceChain& chain,
    const GradeMenor& gm,
    float fade,
    const Roi& targetRoi,
    bool pairs) {
    while (static_cast<int>(chain.mips.size()) < gm.mip) {
        PooledTarget* prev = chain.mips.empty() ? chain.base : chain.mips.back();
        const int nw = Metade(prev->w);
        const int nh = Metade(prev->h);
        float rx = 3.0f / static_cast<float>(chain.base->w);
        float ry = 3.0f / static_cast<float>(chain.base->h);
        int cw = chain.base->w;
        int ch = chain.base->h;
        for (size_t k = 0; k < chain.mips.size() + 1; ++k) {
            cw = Metade(cw);
            ch = Metade(ch);
            rx += 3.0f / static_cast<float>(cw);
            ry += 3.0f / static_cast<float>(ch);
        }
        PooledTarget* mipBuf = rc.Acq(nw, nh);
        if (!mipBuf) return nullptr;
        glBindFramebuffer(GL_FRAMEBUFFER, mipBuf->fbo);
        glViewport(0, 0, nw, nh);
        glDisable(GL_SCISSOR_TEST);
        glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        const Roi mipRoi = ExpandRoi(rc.preRoi, rx, ry);
        ApplyScissor(nw, nh, &mipRoi);

        const uint32_t pDesce = GetProg(rc.st, rc.host, kDesce);
        if (!pDesce) return nullptr;
        glUseProgram(pDesce);
        BindTex(pDesce, "uEntrada", 0, prev->tex);
        Set2i(pDesce, "uTamanho", nw, nh);
        Set2f(pDesce, "uRes", static_cast<float>(nw), static_cast<float>(nh));
        DrawQuad(rc.host);
        UnbindTexs(1);
        chain.mips.push_back(mipBuf);
    }

    PooledTarget* srcMip = chain.mips[static_cast<size_t>(gm.mip - 1)];
    const uint32_t pGauss = GetProg(rc.st, rc.host, kGauss);
    if (!pGauss || !srcMip) return nullptr;

    const float maxSx = std::max({gm.sigmaX[0], gm.sigmaX[1], gm.sigmaX[2]});
    const float maxSy = std::max({gm.sigmaY[0], gm.sigmaY[1], gm.sigmaY[2]});
    const int radX = static_cast<int>(std::ceil(maxSx * 3.5f));
    const int radY = static_cast<int>(std::ceil(maxSy * 3.5f));

    PooledTarget* tmp = rc.Acq(gm.largura, gm.altura);
    if (!tmp) return nullptr;
    glBindFramebuffer(GL_FRAMEBUFFER, tmp->fbo);
    glViewport(0, 0, gm.largura, gm.altura);
    const Roi r1 = ExpandRoi(targetRoi,
                             1.0f / static_cast<float>(gm.largura),
                             (static_cast<float>(radY) + 2.0f) / static_cast<float>(gm.altura));
    ApplyScissor(gm.largura, gm.altura, &r1);
    glDisable(GL_BLEND);

    glUseProgram(pGauss);
    BindTex(pGauss, "uEntrada", 0, srcMip->tex);
    Set2i(pGauss, "uTamanho", gm.largura, gm.altura);
    Set2f(pGauss, "uDir", 1.0f / static_cast<float>(gm.largura), 0.0f);
    Set3f(pGauss, "uSigma", gm.sigmaX[0], gm.sigmaX[1], gm.sigmaX[2]);
    Set1i(pGauss, "uRaio", radX);
    Set1f(pGauss, "uFade", fade);
    Set1i(pGauss, "uLargura", 1);
    Set1i(pGauss, "uPares", pairs ? 1 : 0);
    DrawQuad(rc.host);
    UnbindTexs(1);

    PooledTarget* out = rc.Acq(gm.largura, gm.altura);
    if (!out) {
        rc.Rel(tmp);
        return nullptr;
    }
    glBindFramebuffer(GL_FRAMEBUFFER, out->fbo);
    glViewport(0, 0, gm.largura, gm.altura);
    const Roi r2 = ExpandRoi(targetRoi,
                             1.0f / static_cast<float>(gm.largura),
                             1.0f / static_cast<float>(gm.altura));
    ApplyScissor(gm.largura, gm.altura, &r2);

    glUseProgram(pGauss);
    BindTex(pGauss, "uEntrada", 0, tmp->tex);
    Set2i(pGauss, "uTamanho", gm.largura, gm.altura);
    Set2f(pGauss, "uDir", 0.0f, 1.0f / static_cast<float>(gm.altura));
    Set3f(pGauss, "uSigma", gm.sigmaY[0], gm.sigmaY[1], gm.sigmaY[2]);
    Set1i(pGauss, "uRaio", radY);
    Set1f(pGauss, "uFade", 1.0f);
    Set1i(pGauss, "uLargura", 0);
    Set1i(pGauss, "uPares", pairs ? 1 : 0);
    DrawQuad(rc.host);
    UnbindTexs(1);
    glDisable(GL_SCISSOR_TEST);
    rc.Rel(tmp);
    return out;
}

PooledTarget* RunCustomPipeline(RunCtx& rc, PooledTarget* preBuf) {
    std::vector<Nivel> levels = CalcNiveis(rc.v, rc.workW, rc.workH, rc.scale);
    if (levels.empty()) return nullptr;
    float multArr[3];
    const bool hasMult = CalcMultiplicadoresDoGlow(rc.v, multArr);
    const float* multPtr = hasMult ? multArr : nullptr;
    const float maxMult = hasMult ? std::max({multArr[0], multArr[1], multArr[2]}) : 1.0f;

    const int w0 = levels[0].largura;
    const int h0 = levels[0].altura;
    const bool resized = (w0 != rc.workW || h0 != rc.workH);

    PooledTarget* src = preBuf;
    if (resized) {
        const uint32_t pDesce = GetProg(rc.st, rc.host, kDesce);
        if (!pDesce) return nullptr;
        PooledTarget* down = rc.Acq(w0, h0);
        if (!down) return nullptr;
        glBindFramebuffer(GL_FRAMEBUFFER, down->fbo);
        glViewport(0, 0, w0, h0);
        glDisable(GL_BLEND);
        glDisable(GL_SCISSOR_TEST);
        glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        glUseProgram(pDesce);
        BindTex(pDesce, "uEntrada", 0, preBuf->tex);
        Set2i(pDesce, "uTamanho", w0, h0);
        Set2f(pDesce, "uRes", static_cast<float>(w0), static_cast<float>(h0));
        DrawQuad(rc.host);
        UnbindTexs(1);
        src = down;
    }

    const double varXBase = resized ? (1.5 / (static_cast<double>(w0) * static_cast<double>(w0))) : 0.0;
    const double varYBase = resized ? (1.5 / (static_cast<double>(h0) * static_cast<double>(h0))) : 0.0;
    const float padX = 2.0f / static_cast<float>(w0);
    const float padY = 2.0f / static_cast<float>(h0);
    const Roi workRoi = ExpandRoi(rc.baseRoi, padX, padY);

    DesceChain chain{};
    chain.base = src;

    PooledTarget* accum = rc.Acq(w0, h0);
    if (!accum) return nullptr;
    glBindFramebuffer(GL_FRAMEBUFFER, accum->fbo);
    glViewport(0, 0, w0, h0);
    glDisable(GL_SCISSOR_TEST);
    glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    const uint32_t pAmplia = GetProg(rc.st, rc.host, kAmplia);
    if (!pAmplia) return nullptr;

    for (const Nivel& lv : levels) {
        Passada pH{}, pV{};
        CalcPassadas(lv, rc.v, rc.scale, pH, pV);
        const GradeMenor gm = CalcGradeMenor(
            pH, pV, multPtr, varXBase, varYBase, w0, h0, &rc.st.tramaCache);
        if (gm.valid) {
            const Roi gmRoi = ExpandRoi(workRoi, padX, padY);
            PooledTarget* gmOut = RunGradeMenor(rc, chain, gm, pH.fade, gmRoi, !hasMult);
            if (!gmOut) return nullptr;
            glBindFramebuffer(GL_FRAMEBUFFER, accum->fbo);
            glViewport(0, 0, w0, h0);
            ApplyScissor(w0, h0, &workRoi);
            EnableGlowBlend(rc.v.mistura);
            glUseProgram(pAmplia);
            BindTex(pAmplia, "uEntrada", 0, gmOut->tex);
            Set2i(pAmplia, "uTamanho", w0, h0);
            DrawQuad(rc.host);
            UnbindTexs(1);
            glDisable(GL_BLEND);
            glDisable(GL_SCISSOR_TEST);
            rc.Rel(gmOut);
        } else {
            const float hPadX = 2.0f / static_cast<float>(w0) + std::fabs(pH.passos * maxMult * pH.strideX);
            const float hPadY = 2.0f / static_cast<float>(h0) + std::fabs(pV.passos * maxMult * pV.strideY);
            const Roi hRoi = ExpandRoi(workRoi, hPadX, hPadY);
            ApplyScissor(w0, h0, &hRoi);
            PooledTarget* hOut = RunDesfoquePass(rc, src, pH, multPtr, w0, h0, nullptr, rc.v.mistura);
            if (!hOut) return nullptr;
            ApplyScissor(w0, h0, &workRoi);
            if (!RunDesfoquePass(rc, hOut, pV, multPtr, w0, h0, accum, rc.v.mistura)) {
                rc.Rel(hOut);
                return nullptr;
            }
            glDisable(GL_SCISSOR_TEST);
            rc.Rel(hOut);
        }
    }

    for (PooledTarget* m : chain.mips) rc.Rel(m);
    if (src != preBuf) rc.Rel(src);

    if (!resized) return accum;

    const uint32_t pSobe = GetProg(rc.st, rc.host, kSobe);
    if (!pSobe) return nullptr;
    PooledTarget* finalBuf = rc.Acq(rc.workW, rc.workH);
    if (!finalBuf) return nullptr;
    glBindFramebuffer(GL_FRAMEBUFFER, finalBuf->fbo);
    glViewport(0, 0, rc.workW, rc.workH);
    ApplyScissor(rc.workW, rc.workH, &rc.baseRoi);
    glDisable(GL_BLEND);
    glUseProgram(pSobe);
    BindTex(pSobe, "uEntrada", 0, accum->tex);
    Set2i(pSobe, "uTamanho", rc.workW, rc.workH);
    Set2f(pSobe, "uEntradaRes", static_cast<float>(w0), static_cast<float>(h0));
    Set2f(pSobe, "uSaida", static_cast<float>(rc.workW), static_cast<float>(rc.workH));
    DrawQuad(rc.host);
    UnbindTexs(1);
    glDisable(GL_SCISSOR_TEST);
    rc.Rel(accum);
    return finalBuf;
}

PooledTarget* RunNormalPipeline(RunCtx& rc, PooledTarget* preBuf) {
    const std::vector<Nivel> levels = CalcNiveis(rc.v, rc.workW, rc.workH, rc.scale);
    const int n = static_cast<int>(levels.size());
    if (n <= 0) return nullptr;

    float multArr[3];
    const bool hasMult = CalcMultiplicadoresDoGlow(rc.v, multArr);
    const float* multPtr = hasMult ? multArr : nullptr;
    const float maxMult = hasMult ? std::max({multArr[0], multArr[1], multArr[2]}) : 1.0f;

    std::vector<Passada> pHs(static_cast<size_t>(n));
    std::vector<Passada> pVs(static_cast<size_t>(n));
    for (int i = 0; i < n; ++i) {
        CalcPassadas(levels[static_cast<size_t>(i)], rc.v, rc.scale,
                     pHs[static_cast<size_t>(i)], pVs[static_cast<size_t>(i)]);
    }

    std::vector<Roi> levelRois(static_cast<size_t>(n));
    levelRois[0] = rc.baseRoi;
    for (int i = 1; i < n; ++i) {
        const Nivel& prevL = levels[static_cast<size_t>(i - 1)];
        const Nivel& curL = levels[static_cast<size_t>(i)];
        const float dx = 1.0f / static_cast<float>(prevL.largura) + 1.0f / static_cast<float>(curL.largura);
        const float dy = 1.0f / static_cast<float>(prevL.altura) + 1.0f / static_cast<float>(curL.altura);
        levelRois[static_cast<size_t>(i)] = ExpandRoi(levelRois[static_cast<size_t>(i - 1)], dx, dy);
    }

    std::vector<double> cumVarX(static_cast<size_t>(n), 0.0);
    std::vector<double> cumVarY(static_cast<size_t>(n), 0.0);
    double vx = 0.0;
    double vy = 0.0;
    for (int i = 0; i < n; ++i) {
        const double lw = static_cast<double>(levels[static_cast<size_t>(i)].largura);
        const double lh = static_cast<double>(levels[static_cast<size_t>(i)].altura);
        vx += 1.5 / (lw * lw);
        vy += 1.5 / (lh * lh);
        cumVarX[static_cast<size_t>(i)] = vx;
        cumVarY[static_cast<size_t>(i)] = vy;
    }

    std::vector<GradeMenor> gms(static_cast<size_t>(n));
    int desfoqueCount = n;
    for (int i = n - 1; i >= 0; --i) {
        const GradeMenor gm = CalcGradeMenor(
            pHs[static_cast<size_t>(i)], pVs[static_cast<size_t>(i)],
            multPtr, cumVarX[static_cast<size_t>(i)], cumVarY[static_cast<size_t>(i)],
            levels[static_cast<size_t>(i)].largura, levels[static_cast<size_t>(i)].altura,
            &rc.st.tramaCache);
        if (!gm.valid) break;
        gms[static_cast<size_t>(i)] = gm;
        desfoqueCount = i;
    }

    std::vector<Roi> desfoqueRois(static_cast<size_t>(n));
    for (int i = desfoqueCount - 1; i >= 0; --i) {
        const Nivel& curL = levels[static_cast<size_t>(i)];
        const Passada& ph = pHs[static_cast<size_t>(i)];
        const Passada& pv = pVs[static_cast<size_t>(i)];
        const float dx = (std::fabs(ph.passos * maxMult * ph.strideX) +
                          std::fabs(pv.passos * maxMult * pv.strideX)) +
                         2.0f / static_cast<float>(curL.largura);
        const float dy = (std::fabs(ph.passos * maxMult * ph.strideY) +
                          std::fabs(pv.passos * maxMult * pv.strideY)) +
                         2.0f / static_cast<float>(curL.altura);
        Roi r = ExpandRoi(levelRois[static_cast<size_t>(i)], dx, dy);
        if (i + 1 < desfoqueCount) {
            const Nivel& upL = levels[static_cast<size_t>(i + 1)];
            const float upDx = 2.0f / static_cast<float>(upL.largura) + 1.0f / static_cast<float>(curL.largura);
            const float upDy = 2.0f / static_cast<float>(upL.altura) + 1.0f / static_cast<float>(curL.altura);
            const Roi ur = ExpandRoi(desfoqueRois[static_cast<size_t>(i + 1)], upDx, upDy);
            r = {std::min(r.x0, ur.x0), std::min(r.y0, ur.y0), std::max(r.x1, ur.x1), std::max(r.y1, ur.y1)};
        }
        desfoqueRois[static_cast<size_t>(i)] = r;
    }

    const uint32_t pDesce = GetProg(rc.st, rc.host, kDesce);
    const uint32_t pSobe = GetProg(rc.st, rc.host, kSobe);
    if (!pDesce || !pSobe) return nullptr;

    std::vector<PooledTarget*> levelTexs(static_cast<size_t>(n), nullptr);
    DesceChain gmChain{};
    gmChain.base = preBuf;

    auto releaseIfNotInLevelTexs = [&](PooledTarget* t) {
        if (!t || t == preBuf) return;
        for (PooledTarget* lt : levelTexs) {
            if (lt == t) return;
        }
        rc.Rel(t);
    };

    PooledTarget* prevDown = preBuf;
    for (int i = 0; i < desfoqueCount; ++i) {
        const Nivel& curL = levels[static_cast<size_t>(i)];
        const Passada& ph = pHs[static_cast<size_t>(i)];
        const Passada& pv = pVs[static_cast<size_t>(i)];

        PooledTarget* down = rc.Acq(curL.largura, curL.altura);
        if (!down) return nullptr;
        glBindFramebuffer(GL_FRAMEBUFFER, down->fbo);
        glViewport(0, 0, curL.largura, curL.altura);
        glDisable(GL_SCISSOR_TEST);
        glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        ApplyScissor(curL.largura, curL.altura, &desfoqueRois[static_cast<size_t>(i)]);
        glDisable(GL_BLEND);
        glUseProgram(pDesce);
        BindTex(pDesce, "uEntrada", 0, prevDown->tex);
        Set2i(pDesce, "uTamanho", curL.largura, curL.altura);
        Set2f(pDesce, "uRes", static_cast<float>(curL.largura), static_cast<float>(curL.altura));
        DrawQuad(rc.host);
        UnbindTexs(1);
        releaseIfNotInLevelTexs(prevDown);
        prevDown = down;

        if (!hasMult && ph.passos == 1.0f && pv.passos == 1.0f &&
            ph.fade == 1.0f && ph.strideY == 0.0f && pv.strideX == 0.0f) {
            levelTexs[static_cast<size_t>(i)] = down;
            continue;
        }

        const Roi hr = ExpandRoi(
            levelRois[static_cast<size_t>(i)],
            std::fabs(pv.passos * maxMult * pv.strideX) + 1.0f / static_cast<float>(curL.largura),
            std::fabs(pv.passos * maxMult * pv.strideY) + 1.0f / static_cast<float>(curL.altura));
        ApplyScissor(curL.largura, curL.altura, &hr);
        PooledTarget* hOut = RunDesfoquePass(rc, down, ph, multPtr, curL.largura, curL.altura, nullptr, rc.v.mistura);
        if (!hOut) return nullptr;

        ApplyScissor(curL.largura, curL.altura, &levelRois[static_cast<size_t>(i)]);
        PooledTarget* vOut = RunDesfoquePass(rc, hOut, pv, multPtr, curL.largura, curL.altura, nullptr, rc.v.mistura);
        rc.Rel(hOut);
        if (!vOut) return nullptr;
        levelTexs[static_cast<size_t>(i)] = vOut;
    }
    releaseIfNotInLevelTexs(prevDown);
    glDisable(GL_SCISSOR_TEST);

    for (int i = desfoqueCount; i < n; ++i) {
        const Nivel& curL = levels[static_cast<size_t>(i)];
        const Roi gmRoi = ExpandRoi(levelRois[static_cast<size_t>(i)],
                                    2.0f / static_cast<float>(curL.largura),
                                    2.0f / static_cast<float>(curL.altura));
        PooledTarget* gmOut = RunGradeMenor(
            rc, gmChain, gms[static_cast<size_t>(i)],
            pHs[static_cast<size_t>(i)].fade, gmRoi, !hasMult);
        if (!gmOut) return nullptr;
        levelTexs[static_cast<size_t>(i)] = gmOut;
    }
    for (PooledTarget* m : gmChain.mips) rc.Rel(m);

    for (int i = n - 1; i > 0; --i) {
        PooledTarget* hi = levelTexs[static_cast<size_t>(i)];
        PooledTarget* lo = levelTexs[static_cast<size_t>(i - 1)];
        const Nivel& hiL = levels[static_cast<size_t>(i)];
        const Nivel& loL = levels[static_cast<size_t>(i - 1)];
        glBindFramebuffer(GL_FRAMEBUFFER, lo->fbo);
        glViewport(0, 0, lo->w, lo->h);
        ApplyScissor(lo->w, lo->h, (i - 1 < desfoqueCount) ? &levelRois[static_cast<size_t>(i - 1)] : nullptr);
        EnableGlowBlend(rc.v.mistura);
        glUseProgram(pSobe);
        BindTex(pSobe, "uEntrada", 0, hi->tex);
        Set2i(pSobe, "uTamanho", lo->w, lo->h);
        Set2f(pSobe, "uEntradaRes", static_cast<float>(hiL.largura), static_cast<float>(hiL.altura));
        Set2f(pSobe, "uSaida", static_cast<float>(loL.largura), static_cast<float>(loL.altura));
        DrawQuad(rc.host);
        UnbindTexs(1);
        glDisable(GL_BLEND);
        rc.Rel(hi);
    }
    glDisable(GL_SCISSOR_TEST);
    return levelTexs[0];
}

} // namespace

void DestroyState(State& state, bool purgePrograms) {
    for (auto& pt : state.pool) {
        DeleteTarget(pt);
    }
    state.pool.clear();
    state.tramaCache.clear();
    if (purgePrograms) {
        for (int i = 0; i < State::kShaderCount; ++i) {
            if (state.progs[i] != 0) {
                glDeleteProgram(state.progs[i]);
                state.progs[i] = 0;
            }
            state.progsAttempted[i] = false;
        }
        state.comumAttempted = false;
        state.comumGlsl.clear();
        state.forceRgba8 = false;
    }
}

bool Render(
    State& state,
    const Host& host,
    uint32_t srcChainTex,
    int baseW,
    int baseH,
    int layerX,
    int layerTopAeY,
    int layerW,
    int layerH,
    uint32_t dstChainFbo,
    float pixelScale,
    const Valores& v) {
    if (!srcChainTex || !dstChainFbo || baseW <= 0 || baseH <= 0 || layerW <= 0 || layerH <= 0) {
        return false;
    }

    GlStateGuard guard;
    glDisable(GL_BLEND);
    glDisable(GL_SCISSOR_TEST);

    // Pre-compile critical programs early
    const uint32_t pSubir = GetProg(state, host, kSubir);
    const uint32_t pPre = GetProg(state, host, kPre);
    const uint32_t pPos = GetProg(state, host, kPos);
    const uint32_t pSaida = GetProg(state, host, kSaida);
    if (!pSubir || !pPre || !pPos || !pSaida) return false;

    const float clampedScale = std::clamp((std::isfinite(pixelScale) && pixelScale > 0.0f) ? pixelScale : 1.0f,
                                          0.01f, 1.0f);
    int margens[4] = {0, 0, 0, 0};
    CalcMargens(v, clampedScale, margens);

    const int workW = std::clamp(layerW + margens[0] + margens[2], 1, 8192);
    const int workH = std::clamp(layerH + margens[1] + margens[3], 1, 8192);
    const int dgOrigX = layerX - margens[0];
    const int dgOrigY = layerTopAeY - margens[1];

    ++state.frameSeq;

    RunCtx rc{state, host, v, workW, workH, clampedScale, {}, {}, {}, {}};
    rc.baseRoi = {
        static_cast<float>(std::max(0, -dgOrigX)) / static_cast<float>(workW),
        static_cast<float>(std::max(0, -dgOrigY)) / static_cast<float>(workH),
        static_cast<float>(std::min(workW, baseW - dgOrigX)) / static_cast<float>(workW),
        static_cast<float>(std::min(workH, baseH - dgOrigY)) / static_cast<float>(workH),
    };

    const PreParams preP = CalcPre(v, workW, workH);
    rc.preRoi = preP.modoDaAberracao != 0
        ? ExpandRoi(rc.baseRoi,
                    2.0f / static_cast<float>(layerW) + std::fabs(preP.aberracaoX),
                    2.0f / static_cast<float>(layerH) + std::fabs(preP.aberracaoY))
        : ExpandRoi(rc.baseRoi,
                    2.0f / static_cast<float>(layerW),
                    2.0f / static_cast<float>(layerH));

    // 1. subir.frag: chain straight RGBA8 -> work box RGBA16F
    PooledTarget* subirBuf = rc.Acq(workW, workH);
    if (!subirBuf) {
        rc.Cleanup();
        return false;
    }
    glBindFramebuffer(GL_FRAMEBUFFER, subirBuf->fbo);
    glViewport(0, 0, workW, workH);
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    ApplyScissor(workW, workH, &rc.baseRoi);
    glUseProgram(pSubir);
    BindTex(pSubir, "uEntrada", 0, srcChainTex);
    Set2i(pSubir, "uTamanho", workW, workH);
    Set2i(pSubir, "uBuffer", baseW, baseH);
    Set2i(pSubir, "uOrigem", dgOrigX, dgOrigY);
    Set1i(pSubir, "uDePe", 1);
    DrawQuad(host);
    UnbindTexs(1);

    // 2. pre.frag
    PooledTarget* preBuf = rc.Acq(workW, workH);
    if (!preBuf) {
        rc.Cleanup();
        return false;
    }
    glBindFramebuffer(GL_FRAMEBUFFER, preBuf->fbo);
    glViewport(0, 0, workW, workH);
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    ApplyScissor(workW, workH, &rc.preRoi);
    glUseProgram(pPre);
    BindTex(pPre, "uEntrada", 0, subirBuf->tex);
    Set2i(pPre, "uTamanho", workW, workH);
    Set1f(pPre, "uLimiar", preP.limiar);
    Set1f(pPre, "uSuave", preP.suave);
    Set1f(pPre, "uVies", preP.vies);
    Set1f(pPre, "uGama", preP.gama);
    Set1i(pPre, "uCorrigeGama", preP.corrigeGama ? 1 : 0);
    Set1i(pPre, "uMistura", preP.mistura);
    Set1i(pPre, "uVista", preP.vista);
    Set1i(pPre, "uModoDoLimiar", preP.modoDoLimiar);
    Set1i(pPre, "uModoDaAberracao", preP.modoDaAberracao);
    Set2f(pPre, "uAberracao", preP.aberracaoX, preP.aberracaoY);
    DrawQuad(host);
    UnbindTexs(1);
    glDisable(GL_SCISSOR_TEST);
    rc.Rel(subirBuf);

    PooledTarget* toSaida = nullptr;
    if (preP.vista == 2) {
        toSaida = preBuf;
    } else {
        PooledTarget* glowBuf = IsCustomQuality(v.qualidade)
            ? RunCustomPipeline(rc, preBuf)
            : RunNormalPipeline(rc, preBuf);
        if (glowBuf != preBuf) rc.Rel(preBuf);
        if (!glowBuf) {
            rc.Cleanup();
            return false;
        }

        // 3. pos.frag
        const PosParams posP = CalcPos(v);
        PooledTarget* posBuf = rc.Acq(workW, workH);
        if (!posBuf) {
            rc.Rel(glowBuf);
            rc.Cleanup();
            return false;
        }
        glBindFramebuffer(GL_FRAMEBUFFER, posBuf->fbo);
        glViewport(0, 0, workW, workH);
        ApplyScissor(workW, workH, &rc.baseRoi);
        glDisable(GL_BLEND);
        glUseProgram(pPos);
        BindTex(pPos, "uEntrada", 0, glowBuf->tex);
        Set2i(pPos, "uTamanho", workW, workH);
        Set1f(pPos, "uExposicao", posP.exposicao);
        Set1i(pPos, "uMistura", posP.mistura);
        Set1i(pPos, "uModoDoTint", posP.modoDoTint);
        Set3f(pPos, "uCorDoTint", posP.corDoTint[0], posP.corDoTint[1], posP.corDoTint[2]);
        Set3f(pPos, "uCorDeFora", posP.corDeFora[0], posP.corDeFora[1], posP.corDeFora[2]);
        Set1f(pPos, "uForcaDoTint", posP.forcaDoTint);
        Set1i(pPos, "uDuocolor", posP.duocolor ? 1 : 0);
        Set1i(pPos, "uTonemap", posP.tonemap);
        Set1f(pPos, "uMisturaDoTonemap", posP.misturaDoTonemap);
        Set1i(pPos, "uCorrigeGama", posP.corrigeGama ? 1 : 0);
        Set1f(pPos, "uGama", posP.gama);
        DrawQuad(host);
        UnbindTexs(1);
        glDisable(GL_SCISSOR_TEST);
        rc.Rel(glowBuf);
        toSaida = posBuf;
    }

    // 4. saida.frag: write into straight RGBA8 dstChainFbo (baseW x baseH)
    glBindFramebuffer(GL_FRAMEBUFFER, dstChainFbo);
    glViewport(0, 0, baseW, baseH);
    glDisable(GL_BLEND);
    glDisable(GL_SCISSOR_TEST);
    glUseProgram(pSaida);
    BindTex(pSaida, "uEntrada", 0, toSaida->tex);
    BindTex(pSaida, "uOriginal", 1, srcChainTex);
    Set2i(pSaida, "uTamanho", workW, workH);
    Set2i(pSaida, "uBuffer", baseW, baseH);
    Set2i(pSaida, "uOrigem", dgOrigX, dgOrigY);
    Set1i(pSaida, "uDePe", 1);
    Set1i(pSaida, "uUnmult", v.unmult ? 1 : 0);
    Set1i(pSaida, "uOpacidade", CalcOpacidadeDaFonte(v));
    Set1i(pSaida, "uMistura", v.mistura);
    Set1i(pSaida, "uVista", preP.vista);
    DrawQuad(host);
    UnbindTexs(2);
    rc.Rel(toSaida);
    rc.Cleanup();
    return true;
}

} // namespace deepglow2
} // namespace am
#endif // __ANDROID__
