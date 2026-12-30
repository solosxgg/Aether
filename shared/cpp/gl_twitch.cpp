#include "gl_twitch.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

#ifdef __ANDROID__
#include <GLES3/gl3.h>
#endif

namespace am {
namespace twitch {
namespace {

constexpr double kK = 1.0 / 32767.0;
constexpr double kRaiz2 = 1.41421356237309504880;
constexpr double kTwoPi = 6.28318530717958647692;
constexpr double kHalfPi = 1.57079632679489661923;
constexpr double kPi = 3.14159265358979323846;

double Quantize16(double v) {
    const float f = static_cast<float>(v);
    return std::floor(static_cast<double>(f * 65536.0f + 0.5f)) / 65536.0;
}

double QuantizeColorChannel(double v) {
    const double clamped = std::clamp(v, 0.0, 1.0);
    return static_cast<double>(std::llround(clamped * 255.0)) / 255.0;
}

int CeilAbsHalf(double v) {
    return static_cast<int>(std::ceil(std::fabs(v) * 0.5));
}

double SnapTiny(double v) {
    return (std::fabs(v) < 1e-5) ? 0.0 : v;
}

void F67d90(double t, int rate, int seed, double outPair[2]) {
    const double r = static_cast<double>(rate);
    const int k = static_cast<int>(static_cast<int64_t>(t / r));
    const int kPrev = std::max(k - 1, -4);
    const int kCur = std::max(k, -4);
    const int kNext = std::max(k + 1, -4);

    const double vPrev = (static_cast<double>(Sorteio(seed, kPrev)) * kK + static_cast<double>(k - 1)) * r;
    const double vCur = (static_cast<double>(Sorteio(seed, kCur)) * kK + static_cast<double>(k)) * r;
    const double vNext = (static_cast<double>(Sorteio(seed, kNext)) * kK + static_cast<double>(k + 1)) * r;

    if (vCur <= t) {
        outPair[0] = vCur;
        outPair[1] = vNext;
    } else {
        outPair[0] = vPrev;
        outPair[1] = vCur;
    }
}

double F67f40(double t, int rate, int seed, double extra) {
    const double r = static_cast<double>(rate);
    int k = static_cast<int>(static_cast<int64_t>(t / r));
    if (t < 0.0) --k;
    if (k < -4) k = -4;
    const int rv = Sorteio(seed, k);
    return static_cast<double>(rv) * kK * (1.0 - extra) + extra;
}

double F67fe0(double t, int rate, int seed, double easeOut, double easeIn) {
    double p[2] = {0.0, 0.0};
    F67d90(t, rate, seed, p);
    double dIn = t - p[0];
    if (easeIn != 0.0) dIn /= easeIn;
    double dOut = p[1] - t;
    if (easeOut != 0.0) dOut /= easeOut;
    const double env = std::min(1.0 - dIn, 1.0 - dOut);
    return std::max(0.0, env);
}

double F68090(double t0, double t1, int rate, int seed, double easeOut, double easeIn) {
    double p0[2] = {0.0, 0.0};
    double p1[2] = {0.0, 0.0};
    F67d90(t0, rate, seed, p0);
    F67d90(t1, rate, seed, p1);
    if (p0[0] == p1[0]) {
        const double invIn = 1.0 / easeIn;
        const double invOut = 1.0 / easeOut;
        const double a0 = 1.0 - (t0 - p0[0]) * invIn;
        const double a1 = 1.0 - (t1 - p0[0]) * invIn;
        const double b0 = 1.0 - (p0[1] - t0) * invOut;
        const double b1 = 1.0 - (p0[1] - t1) * invOut;
        if ((b0 >= a0 || a1 >= b1) && (a0 >= b0 || b1 >= a1)) {
            return 0.0;
        }
    }
    return -1.0;
}

double F681b0(double t0, double t1, int rate, int seed) {
    double p0[2] = {0.0, 0.0};
    double p1[2] = {0.0, 0.0};
    F67d90(t0, rate, seed, p0);
    F67d90(t1, rate, seed, p1);
    return (p0[0] == p1[0]) ? -1.0 : 1.0;
}

double F68240(double t, int rate, int seed, double minRand) {
    const double raw = F67f40(t, rate, seed, 0.0) - 0.5;
    const double a = std::fabs(raw) * 2.0;
    double v = ((1.0 - a) * minRand + a) * 0.5;
    if (raw <= 0.0) v = -v;
    v += 0.5;
    return std::clamp(v, 0.0, 1.0);
}

int NDe(double fps, double speed, double twitches) {
    const double prod = speed * twitches;
    const int r = (prod != 0.0) ? static_cast<int>(static_cast<int64_t>(fps / prod)) : 0;
    return std::max(1, r);
}

double CalcSlideAngle(int rate, const double* pd, double t, double baseAngle, int seed) {
    const double r = F67f40(t, rate, seed, 0.0) - 0.5;
    return (r * pd[48] * kTwoPi) + baseAngle;
}

void UpdateMaxEdge(double& envA, double& envB, double samePeak, double changePeak, bool strictLt) {
    const bool aFirst = strictLt ? (envA < envB) : (envA <= envB);
    if (aFirst) {
        if (samePeak >= 0.0 && samePeak < envA) envA = samePeak;
        if (changePeak >= 0.0 && changePeak < envB) envB = changePeak;
    } else {
        if (samePeak >= 0.0 && samePeak < envB) envB = samePeak;
        if (changePeak >= 0.0 && changePeak < envA) envA = changePeak;
    }
}

} // namespace

void Rand::srand(int seed) {
    s = static_cast<uint64_t>(static_cast<int64_t>(seed)) & 0xffffffffULL;
}

void Rand::pular(uint64_t n) {
    uint64_t a = 0x343fdULL;
    uint64_t c = 0x269ec3ULL;
    uint64_t mul = 1ULL;
    uint64_t add = 0ULL;
    while (n != 0ULL) {
        if (n & 1ULL) {
            mul = (mul * a) & 0xffffffffULL;
            add = (add * a + c) & 0xffffffffULL;
        }
        c = (c * a + c) & 0xffffffffULL;
        a = (a * a) & 0xffffffffULL;
        n >>= 1;
    }
    s = (s * mul + add) & 0xffffffffULL;
}

int Rand::rand() {
    s = (s * 0x343fdULL + 0x269ec3ULL) & 0xffffffffULL;
    return static_cast<int>((s >> 16) & 32767ULL);
}

int Sorteio(int seed, int step) {
    Rand rng;
    rng.srand(seed);
    const uint64_t steps = static_cast<uint64_t>(std::llabs(static_cast<int64_t>(step))) + 5ULL;
    rng.pular(steps);
    return rng.rand();
}

Par BuildPar(const Controles& c, int w, int h) {
    Par p{};
    p.d[0] = c.speed;
    p.d[1] = c.slideTwitches;
    p.d[2] = c.blurTwitches;
    p.d[3] = c.scaleTwitches;
    p.d[4] = c.timeTwitches;
    p.d[5] = c.lightTwitches;
    p.d[6] = c.colorTwitches;
    p.d[7] = c.amount;
    p.d[16] = c.amountAntes;
    p.d[8] = c.slideAmount;
    p.d[14] = c.slideAmountAntes;
    p.d[9] = c.blurAmount;
    p.d[10] = c.scaleAmount;
    p.d[15] = c.scaleAmountAntes;
    p.d[11] = c.lightAmount;
    p.d[12] = c.colorAmount;
    p.d[13] = c.timeAmount;
    p.d[20] = c.easeIn;
    p.d[21] = c.easeOut;
    p.d[22] = c.randomizeMinimum * 0.01;
    p.d[23] = c.randomizeMinimumAntes * 0.01;
    p.d[25] = c.slideMotionBlur * 0.01;
    p.d[26] = c.scaleMotionBlur * 0.01;

    p.d[30] = QuantizeColorChannel(c.colorize[0]);
    p.d[31] = QuantizeColorChannel(c.colorize[1]);
    p.d[32] = QuantizeColorChannel(c.colorize[2]);
    p.d[33] = c.colorRandomize;

    p.d[34] = QuantizeColorChannel(c.blurTint[0]);
    p.d[35] = QuantizeColorChannel(c.blurTint[1]);
    p.d[36] = QuantizeColorChannel(c.blurTint[2]);
    p.d[37] = (c.blurAspect + 1.0) * 0.5;
    p.d[38] = c.blurHoldout;
    p.d[39] = c.holdoutSharpness;
    p.d[40] = c.blurOpacity * 0.01;
    p.d[41] = c.blurBoost * 0.01;

    p.d[43] = std::floor(c.scaleOrigin[0] * static_cast<double>(w) * 65536.0) / 65536.0;
    p.d[44] = std::floor(c.scaleOrigin[1] * static_cast<double>(h) * 65536.0) / 65536.0;
    p.d[45] = c.scaleOriginRandomize;

    p.d[47] = Quantize16(c.slideDirection) * -0.017453292519943295;
    p.d[48] = c.slideSpread;
    p.d[49] = c.slideTendency;
    p.d[50] = c.slideRgbSplit * 0.01;

    static constexpr int kTransferMap[7] = {0, 0, 1, 3, 5, 7, 4};
    p.seed = c.seed;
    p.colorSeed = c.colorSeed;
    p.blurSeed = c.blurSeed;
    p.lightSeed = c.lightSeed;
    p.timeSeed = c.timeSeed;
    p.slideSeed = c.slideSeed;
    p.scaleSeed = c.scaleSeed;
    p.borda = c.borda;
    p.blurTransferModeMapped = kTransferMap[std::clamp(c.blurTransferMode, 1, 6)];
    p.lightBehaviour = c.lightBehaviour;
    p.timeDirection = c.timeDirection;
    p.soTwitch = c.soTwitch;
    p.ligaBlur = c.blurOn;
    p.ligaColor = c.colorOn;
    p.ligaLight = c.lightOn;
    p.ligaScale = c.scaleOn;
    p.ligaSlide = c.slideOn;
    p.ligaTime = c.timeOn;
    p.lensBlur = c.lensBlur;
    return p;
}

Estado EvalFrame(const Par& par, double frame, double fps, double w, double h) {
    const double* pd = par.d;
    Estado st{};
    const int baseSeed = par.seed;
    const int seedLight = par.lightSeed + baseSeed;
    const int seedTime = par.timeSeed + baseSeed;
    const int seedColor = par.colorSeed + baseSeed;
    const int seedSlide = par.slideSeed + baseSeed;
    const int seedBlur = par.blurSeed + baseSeed;
    const int seedScale = par.scaleSeed + baseSeed;

    const double easeIn = pd[20] + 1.0;
    const double easeOut = pd[21] + 1.0;
    const double amtNow = pd[7] * 0.01;
    const double amtPrev = pd[16] * 0.01;

    st.d[35] = 1.0;
    st.d[37] = 1.0;
    st.d[36] = 1.0;
    st.d[30] = 1.0;
    st.d[38] = w * 0.5;
    st.d[39] = h * 0.5;

    const double speed = pd[0];
    int tempoDelta = 0;

    if (speed > 0.0) {
        // 1. Slide operator
        if (0.0 < pd[1] && par.ligaSlide) {
            const double slideAmt = pd[8] * amtNow;
            const double slideAmtPrev = pd[14] * amtPrev;
            const int rate = NDe(fps, speed, pd[1]);
            const double tendBias = -1.0 - ((pd[49] - 1.0) * 0.5);
            const double prevT = frame - 1.0;

            double r0 = (F68240(frame, rate, seedSlide + 8000, pd[22]) + tendBias) * 2.0;
            double r1 = (F68240(prevT, rate, seedSlide + 8000, pd[23]) + tendBias) * 2.0;
            const double sR0Raw = F67f40(frame, rate, seedSlide + 23000, pd[22]);
            double sR1 = (F67f40(prevT, rate, seedSlide + 23000, pd[23]) + tendBias) * 2.0;
            double sG0 = (F67f40(frame, rate, seedSlide + 24000, pd[22]) + tendBias) * 2.0;
            const double sG1Raw = F67f40(prevT, rate, seedSlide + 24000, pd[23]);
            const double sB0Raw = F67f40(frame, rate, seedSlide + 25000, pd[22]);
            const double sB1Raw = F67f40(prevT, rate, seedSlide + 25000, pd[23]);

            double envNow = F67fe0(frame, rate, seedSlide, easeIn, easeOut);
            double envPrev = F67fe0(prevT, rate, seedSlide, easeIn, easeOut);
            const double samePeak = F68090(frame, prevT, rate, seedSlide, easeIn, easeOut);
            const double changePeak = F681b0(frame, prevT, rate, seedSlide);
            UpdateMaxEdge(envNow, envPrev, samePeak, changePeak, false);

            r0 = r0 * slideAmt * envNow;
            const double sR0 = (sR0Raw + tendBias) * slideAmt * 2.0 * envNow;
            r1 = r1 * slideAmtPrev * envPrev;
            sR1 = sR1 * slideAmtPrev * envPrev;
            sG0 = sG0 * slideAmt * envNow;
            const double sG1 = (sG1Raw + tendBias) * slideAmtPrev * 2.0 * envPrev;
            const double sB0 = (sB0Raw + tendBias) * slideAmt * 2.0 * envNow;
            const double sB1 = (sB1Raw + tendBias) * slideAmtPrev * 2.0 * envPrev;

            const double baseAng = pd[47];
            const double a0Prev = CalcSlideAngle(rate, pd, prevT, baseAng, seedSlide + 19000);
            const double a1Prev = CalcSlideAngle(rate, pd, prevT, baseAng, seedSlide + 20000);
            const double a2Prev = CalcSlideAngle(rate, pd, prevT, baseAng, seedSlide + 21000);
            const double a3Prev = CalcSlideAngle(rate, pd, prevT, baseAng, seedSlide + 22000);

            const double c0P = -std::cos(a0Prev);
            const double s0P = -std::sin(a0Prev);
            const double c1P = -std::cos(a1Prev);
            const double s1P = -std::sin(a1Prev);
            const double c2P = -std::cos(a2Prev);
            const double s2P = -std::sin(a2Prev);
            const double c3P = -std::cos(a3Prev);
            const double s3P = -std::sin(a3Prev);

            const double rgbX0P = r1 * w * 0.01 * c0P;
            const double rgbY0P = r1 * h * 0.01 * s0P;
            const double rgbX1P = sR1 * w * 0.01 * c1P;
            const double rgbY1P = sR1 * h * 0.01 * s1P;
            const double rgbX2P = sG1 * w * 0.01 * c2P;
            const double rgbY2P = sG1 * h * 0.01 * s2P;
            const double rgbX3P = c3P * sB1 * w * 0.01;
            const double rgbY3P = s3P * sB1 * h * 0.01;

            const double a0Cur = CalcSlideAngle(rate, pd, frame, baseAng, seedSlide + 19000);
            const double a1Cur = CalcSlideAngle(rate, pd, frame, baseAng, seedSlide + 20000);
            const double a2Cur = CalcSlideAngle(rate, pd, frame, baseAng, seedSlide + 21000);
            const double a3Cur = CalcSlideAngle(rate, pd, frame, baseAng, seedSlide + 22000);

            const double curBaseX = r0 * w * 0.01 * (-std::cos(a0Cur));
            const double curBaseY = r0 * h * 0.01 * (-std::sin(a0Cur));

            const double rgb = pd[50];
            const double invRgb = 1.0 - rgb;

            double prevRx = rgbX1P * rgb + invRgb * rgbX0P;
            double prevRy = rgbY1P * rgb + invRgb * rgbY0P;
            double prevGx = rgbX2P * rgb + invRgb * rgbX0P;
            double prevGy = rgbY2P * rgb + invRgb * rgbY0P;
            double prevBx = rgbX3P * rgb + invRgb * rgbX0P;
            double prevBy = rgbY3P * rgb + invRgb * rgbY0P;

            const double curRxRaw = (-std::cos(a1Cur)) * sR0 * w * 0.01;
            const double curRyRaw = (-std::sin(a1Cur)) * sR0 * h * 0.01;
            const double curGxRaw = (-std::cos(a2Cur)) * sG0 * w * 0.01;
            const double curGyRaw = (-std::sin(a2Cur)) * sG0 * h * 0.01;
            const double curBxRaw = (-std::cos(a3Cur)) * sB0 * w * 0.01;
            const double curByRaw = (-std::sin(a3Cur)) * sB0 * h * 0.01;

            const double curRx = curRxRaw * rgb + invRgb * curBaseX;
            const double curRy = curRyRaw * rgb + invRgb * curBaseY;
            const double curGx = curGxRaw * rgb + invRgb * curBaseX;
            const double curGy = curGyRaw * rgb + invRgb * curBaseY;
            const double curBx = curBxRaw * rgb + invRgb * curBaseX;
            const double curBy = curByRaw * rgb + invRgb * curBaseY;

            const double mb = pd[25];
            const double invMb = 1.0 - mb;

            const double pMainX = invMb * curBaseX + mb * rgbX0P;
            const double pMainY = invMb * curBaseY + mb * rgbY0P;
            prevRx = prevRx * mb + invMb * curRx;
            prevRy = prevRy * mb + invMb * curRy;
            prevGx = prevGx * mb + invMb * curGx;
            prevGy = prevGy * mb + invMb * curGy;
            prevBx = prevBx * mb + invMb * curBx;
            prevBy = prevBy * mb + invMb * curBy;

            if (mb <= 0.0) {
                st.d[16] = 0.0;
                st.d[4] = curRx;
                st.d[5] = curRy;
                st.d[6] = curGx;
                st.d[7] = curGy;
                st.d[8] = curBx;
                st.d[9] = curBy;
                st.d[0] = curBaseX;
                st.d[1] = curBaseY;
            } else {
                const double vx = pMainX - curBaseX;
                const double vy = pMainY - curBaseY;
                const double dRx = prevRx - curRx;
                const double dRy = prevRy - curRy;
                const double dGx = prevGx - curGx;
                const double dGy = prevGy - curGy;
                const double dBx = prevBx - curBx;
                const double dBy = prevBy - curBy;

                st.d[2] = vx;
                st.d[3] = vy;
                st.d[10] = dRx;
                st.d[11] = dRy;
                st.d[12] = dGx;
                st.d[13] = dGy;
                st.d[14] = dBx;
                st.d[15] = dBy;

                st.d[4] = (curRx + prevRx) * 0.5;
                st.d[16] = std::hypot(vx, vy) * 0.5;
                st.d[6] = (curGx + prevGx) * 0.5;
                st.d[7] = (curGy + prevGy) * 0.5;
                st.d[17] = std::hypot(dRx, dRy) * 0.5;
                st.d[18] = std::hypot(dGx, dGy) * 0.5;
                st.d[19] = std::hypot(dBx, dBy) * 0.5;

                st.d[0] = (curBaseX + pMainX) * 0.5;
                st.d[1] = (curBaseY + pMainY) * 0.5;
                st.d[5] = (curRy + prevRy) * 0.5;
                st.d[8] = (curBx + prevBx) * 0.5;
                st.d[9] = (curBy + prevBy) * 0.5;

                double blurW = static_cast<double>(CeilAbsHalf(vx));
                double blurH = static_cast<double>(CeilAbsHalf(vy));
                const std::pair<double, double> chans[3] = {
                    {dRx, dRy},
                    {dGx, dGy},
                    {dBx, dBy},
                };
                for (const auto& ch : chans) {
                    const double cw = static_cast<double>(CeilAbsHalf(ch.first) + 1);
                    const double chH = static_cast<double>(CeilAbsHalf(ch.second) + 1);
                    blurW = std::max(blurW, cw);
                    blurH = std::max(blurH, chH);
                }
                st.d[20] = blurW;
                st.d[21] = blurH;
            }
        }

        // 2. Blur operator
        if (0.0 < pd[2] && par.ligaBlur) {
            const int rate = NDe(fps, speed, pd[2]);
            const double env = F67fe0(frame, rate, seedBlur, easeIn, easeOut);
            const double val = F67f40(frame, rate, seedBlur + 9000, pd[22]);
            const double raw = amtNow * pd[9] * env * val;
            double str = raw * 0.1;
            str = std::min(str, 1.0);
            const double invStr = 1.0 - str;
            st.d[24] = (pd[41] - 1.0) * str + 1.0;
            st.d[25] = pd[40] * str;
            st.d[26] = pd[34] * str + invStr;
            st.d[27] = pd[35] * str + invStr;
            st.d[28] = pd[36] * str + invStr;
            const double aspAngle = pd[37] * kHalfPi;
            st.d[22] = std::cos(aspAngle) * kRaiz2 * raw;
            st.d[23] = std::sin(aspAngle) * kRaiz2 * raw;
        }

        // 3. Time operator
        if (0.0 < pd[4] && par.ligaTime) {
            const int rate = NDe(fps, speed, pd[4]);
            const double env = F67fe0(frame, rate, seedTime, easeIn, easeOut);
            const double val = F67f40(frame, rate, seedTime + 10000, pd[22]);
            double shift = amtNow * pd[13] * env * val;
            const double rndDir = F67f40(frame, rate, seedTime + 10001, 0.0);
            if (par.timeDirection == 1) {
                if (rndDir - 0.5 >= 0.0) shift = -shift;
            } else if (par.timeDirection == 3) {
                shift = -shift;
            }
            tempoDelta = static_cast<int>(static_cast<int64_t>(shift * fps * 0.01));
        }

        // 4. Light operator
        if (0.0 < pd[5] && par.ligaLight) {
            const int rate = NDe(fps, speed, pd[5]);
            const double env = F67fe0(frame, rate, seedLight, easeIn, easeOut);
            const double val = F67f40(frame, rate, seedLight + 11000, pd[22]);
            const double delta = amtNow * pd[11] * env * val * 0.03;
            st.d[30] = delta;
            if (par.lightBehaviour == 1) {
                st.d[30] = delta + 1.0;
            } else if (par.lightBehaviour == 2) {
                st.d[30] = 1.0 / (delta + 1.0);
            } else if (par.lightBehaviour == 3) {
                const int parity = static_cast<int>(static_cast<int64_t>(val * 100000.0));
                if ((parity % 2) == 1 || (parity % 2) == -1) {
                    st.d[30] = 1.0 / (delta + 1.0);
                } else {
                    st.d[30] = delta + 1.0;
                }
            }
        }

        // 5. Color operator
        if (0.0 < pd[6] && par.ligaColor) {
            const int rate = NDe(fps, speed, pd[6]);
            const double env = F67fe0(frame, rate, seedColor, easeIn, easeOut);
            const double val = F67f40(frame, rate, seedColor + 12000, pd[22]);
            const double mixVal = amtNow * pd[12] * env * val * 0.01;
            const double cRand = pd[33] * 0.01;
            const double dR = (F67f40(frame, rate, seedColor + 16000, 0.0) * 2.0 - 1.0) * cRand;
            const double dG = (F67f40(frame, rate, seedColor + 17000, 0.0) * 2.0 - 1.0) * cRand;
            const double dB = (F67f40(frame, rate, seedColor + 18000, 0.0) * 2.0 - 1.0) * cRand;
            st.d[31] = mixVal;
            st.d[32] = std::clamp(pd[30] + dR, 0.0, 1.0);
            st.d[33] = std::clamp(pd[31] + dG, 0.0, 1.0);
            st.d[34] = std::clamp(pd[32] + dB, 0.0, 1.0);
        }

        // 6. Scale operator
        if (0.0 < pd[3] && par.ligaScale) {
            const int rate = NDe(fps, speed, pd[3]);
            const double amtSNow = amtNow * pd[10];
            const double amtSPrev = amtPrev * pd[15];
            const double prevT = frame - 1.0;
            const double valNow = F67f40(frame, rate, seedScale + 13000, pd[22]);
            const double valPrev = F67f40(prevT, rate, seedScale + 13000, pd[23]);
            const double effNow = amtSNow * valNow;
            const double effPrev = amtSPrev * valPrev;
            const double oxOff = (F67f40(frame, rate, seedScale + 26000, 0.0) - 0.5) * pd[45] * w * 0.01;
            const double oyOff = (F67f40(frame, rate, seedScale + 27000, 0.0) - 0.5) * pd[45] * h * 0.01;

            double envNow = F67fe0(frame, rate, seedScale, easeIn, easeOut);
            double envPrev = F67fe0(prevT, rate, seedScale, easeIn, easeOut);
            const double samePeak = F68090(frame, prevT, rate, seedScale, easeIn, easeOut);
            const double changePeak = F681b0(frame, prevT, rate, seedScale);
            UpdateMaxEdge(envNow, envPrev, samePeak, changePeak, true);

            double sNow = std::max(0.25, 1.0 / (envNow * effNow * 0.01 + 1.0));
            double sPrev = std::max(0.25, 1.0 / (envPrev * effPrev * 0.01 + 1.0));

            const double smb = pd[26];
            st.d[35] = sNow;
            const double sBlur = (1.0 - smb) * sNow + smb * sPrev;
            if (0.0 <= smb && sNow != sBlur) {
                st.d[37] = (sNow < sBlur) ? sNow : sBlur;
                st.d[36] = (sNow <= sBlur) ? sBlur : sNow;
                st.d[35] = 1.0;
            }
            st.d[38] = oxOff + pd[43];
            st.d[39] = oyOff + pd[44];
        }
    }

    st.tempo = tempoDelta;
    st.borda = par.borda;
    st.modo = (par.borda == 1 || par.borda != 2) ? (par.borda == 1 ? 2 : 3) : 1;
    // Wait: verify DEX lines 0976-0983:
    // v1 = borda; if v1==1 -> modo=2; else if v1==2 -> modo=1; else modo=3!
    if (par.borda == 1) st.modo = 2;
    else if (par.borda == 2) st.modo = 1;
    else st.modo = 3;

    bool hasRgbOff = false;
    if (pd[50] != 0.0) {
        for (int idx = 4; idx <= 9; ++idx) {
            if (st.d[idx] != 0.0) {
                hasRgbOff = true;
                break;
            }
        }
    }
    const bool hasSlide = hasRgbOff || (st.d[0] != 0.0) || (st.d[1] != 0.0);
    const bool hasBlur = (st.d[22] != 0.0) || (st.d[23] != 0.0);
    const bool lightEqualOne = (st.d[30] == 1.0);
    const bool hasScale = (st.d[35] != 1.0) || (st.d[36] != st.d[37]);

    st.rgbSplit = hasRgbOff;
    st.slide = hasSlide;
    st.blur = hasBlur;
    st.scale = hasScale;
    st.light = !lightEqualOne;
    st.color = (st.d[31] != 0.0);
    st.time = (tempoDelta != 0);
    st.algum = hasSlide || hasRgbOff || hasBlur || hasScale || (tempoDelta != 0) || !lightEqualOne || (st.d[31] != 0.0);
    st.slideMotionBlur = (pd[25] > 0.0) && hasSlide && (st.d[16] > 0.0);
    st.scaleMotionBlur = (pd[26] > 0.0) && hasScale;
    return st;
}

RotatedBounds ComputeRotatedBounds(double dx, int w, int h, double dy, double len) {
    const double vx = dx;
    const double vy = dy;
    const double d = 1.0 / std::sqrt(vx * vx + vy * vy);
    const double ux = vx * d;
    const double uy = vy * d;
    const double normScale = std::sqrt(ux * ux + uy * uy) * len;

    double angle = std::asin(uy);
    if (0.0 <= ux) {
        angle = -angle;
    } else {
        angle = angle - kPi;
    }
    const double fwdAng = -angle;
    const double cf = SnapTiny(std::cos(fwdAng));
    const double sf = SnapTiny(std::sin(fwdAng));
    const double cr = SnapTiny(std::cos(angle));
    const double sr = SnapTiny(std::sin(angle));
    const double negCr = -cr;
    const double negSr = -sr;

    const double hw = static_cast<double>(w) * 0.5;
    const double hh = static_cast<double>(h) * 0.5;
    const double nhw = static_cast<double>(-w) * 0.5;
    const double nhh = static_cast<double>(-h) * 0.5;

    const double wxA = nhh * sr + nhw * negCr + hw;
    const double wxB = hh * sr + hw * negCr + hw;
    const double wxC = hh * sr + nhw * negCr + hw;
    const double wxD = nhh * sr + hw * negCr + hw;

    const double wyA = nhh * negCr + nhw * negSr + hh;
    const double wyB = hh * negCr + hw * negSr + hh;
    const double wyC = hh * negCr + nhw * negSr + hh;
    const double wyD = nhh * negCr + hw * negSr + hh;

    const int maxW = static_cast<int>(std::max(std::ceil(std::fabs(wxA - wxB)), std::ceil(std::fabs(wxC - wxD))));
    const int maxH = static_cast<int>(std::max(std::ceil(std::fabs(wyA - wyB)), std::ceil(std::fabs(wyC - wyD))));
    const int outW = maxW + (maxW & 1);
    const int outH = maxH + (maxH & 1);

    return RotatedBounds{normScale, cf, sf, cr, sr, outW, outH};
}

} // namespace twitch
} // namespace am

#ifdef __ANDROID__
namespace am {
namespace twitch {
namespace {

enum ShaderIdx {
    kSubir = 0,
    kTwitch = 1,
    kRaios = 2,
    kVarredura = 3,
    kRaioMedia = 4,
    kZoomVolta = 5,
    kGiro = 6,
    kEstender = 7,
    kCaixa = 8,
    kVolta = 9,
    kTenda = 10,
    kJuntar = 11,
    kSaida = 12,
};

constexpr const char* kShaderNames[State::kShaderCount] = {
    "subir.frag",
    "twitch.frag",
    "raios.frag",
    "varredura.frag",
    "raiomedia.frag",
    "zoomvolta.frag",
    "giro.frag",
    "estender.frag",
    "caixa.frag",
    "volta.frag",
    "tenda.frag",
    "juntar.frag",
    "saida.frag",
};

constexpr const char* kTwitchVert = R"(#version 300 es
void main() {
    vec2 pos = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
    gl_Position = vec4(pos * 2.0 - 1.0, 0.0, 1.0);
}
)";

bool NeedsZoomComum(int idx) {
    return idx == kRaios || idx == kRaioMedia || idx == kZoomVolta;
}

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

void Set4f(uint32_t prog, const char* name, float a, float b, float c, float d) {
    const GLint loc = glGetUniformLocation(prog, name);
    if (loc >= 0) glUniform4f(loc, a, b, c, d);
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
        host.loadAsset("twitch/comum.glsl", st.comumGlsl, host.ctx);
    }
    if (st.comumGlsl.empty()) return 0;

    std::string body;
    const std::string path = std::string("twitch/") + kShaderNames[idx];
    if (!host.loadAsset(path.c_str(), body, host.ctx) || body.empty()) return 0;

    std::string fullSrc = std::string("#version 300 es\n") + st.comumGlsl + "\n";
    if (NeedsZoomComum(idx)) {
        if (!st.zoomComumAttempted) {
            st.zoomComumAttempted = true;
            host.loadAsset("twitch/zoom_comum.glsl", st.zoomComumGlsl, host.ctx);
        }
        if (st.zoomComumGlsl.empty()) return 0;
        fullSrc += st.zoomComumGlsl + "\n";
    }
    fullSrc += body;
    const std::string label = std::string("twitch/") + kShaderNames[idx];
    st.progs[idx] = host.linkProgram(kTwitchVert, fullSrc.c_str(), label.c_str(), host.ctx);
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

bool CreateTarget(int w, int h, int fmtTier, PooledTarget& out) {
    GLuint tex = 0;
    GLuint fbo = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    GLenum internalFmt = GL_RGBA32F;
    GLenum pixType = GL_FLOAT;
    if (fmtTier == 1) {
        internalFmt = GL_RGBA16F;
        pixType = GL_HALF_FLOAT;
    } else if (fmtTier >= 2) {
        internalFmt = GL_RGBA8;
        pixType = GL_UNSIGNED_BYTE;
    }
    while (glGetError() != GL_NO_ERROR) {}
    glTexImage2D(GL_TEXTURE_2D, 0, static_cast<GLint>(internalFmt), w, h, 0, GL_RGBA, pixType, nullptr);
    const bool allocOk = (glGetError() == GL_NO_ERROR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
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
    out.fmtTier = fmtTier;
    return true;
}

struct GlStateGuard {
    GLint fbo = 0;
    GLint vp[4] = {0, 0, 0, 0};
    GLboolean blend = GL_FALSE;
    GLboolean scissor = GL_FALSE;
    GLint activeTex = GL_TEXTURE0;
    GLint prog = 0;
    GLint vao = 0;

    GlStateGuard() {
        glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &fbo);
        glGetIntegerv(GL_VIEWPORT, vp);
        blend = glIsEnabled(GL_BLEND);
        scissor = glIsEnabled(GL_SCISSOR_TEST);
        glGetIntegerv(GL_ACTIVE_TEXTURE, &activeTex);
        glGetIntegerv(GL_CURRENT_PROGRAM, &prog);
        glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &vao);
    }
    ~GlStateGuard() {
        if (scissor) glEnable(GL_SCISSOR_TEST); else glDisable(GL_SCISSOR_TEST);
        if (blend) glEnable(GL_BLEND); else glDisable(GL_BLEND);
        glUseProgram(static_cast<GLuint>(prog));
        glBindVertexArray(static_cast<GLuint>(vao));
        glActiveTexture(static_cast<GLenum>(activeTex));
        glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(fbo));
        glViewport(vp[0], vp[1], vp[2], vp[3]);
    }
};

struct RunCtx {
    State& st;
    const Host& host;
    const Controles& c;
    const Estado& est;
    int lw = 1;
    int lh = 1;
    std::vector<PooledTarget*> allAlloc;
    std::vector<PooledTarget*> liveHandles;

    PooledTarget* Acq(int w, int h) {
        for (auto it = st.pool.begin(); it != st.pool.end(); ++it) {
            if (it->w == w && it->h == h && it->fmtTier == st.maxFmtTier) {
                PooledTarget* ptr = new (std::nothrow) PooledTarget(*it);
                st.pool.erase(it);
                if (!ptr) return nullptr;
                ptr->lastUsedFrame = st.frameSeq;
                allAlloc.push_back(ptr);
                liveHandles.push_back(ptr);
                return ptr;
            }
        }
        PooledTarget fresh{};
        while (st.maxFmtTier <= 2 && !CreateTarget(w, h, st.maxFmtTier, fresh)) {
            ++st.maxFmtTier;
        }
        if (st.maxFmtTier > 2) return nullptr;
        fresh.lastUsedFrame = st.frameSeq;
        PooledTarget* ptr = new (std::nothrow) PooledTarget(fresh);
        if (!ptr) {
            DeleteTarget(fresh);
            return nullptr;
        }
        allAlloc.push_back(ptr);
        liveHandles.push_back(ptr);
        return ptr;
    }

    void Rel(PooledTarget* t) {
        if (!t) return;
        auto it = std::find(liveHandles.begin(), liveHandles.end(), t);
        if (it != liveHandles.end()) {
            liveHandles.erase(it);
            t->lastUsedFrame = st.frameSeq;
            st.pool.push_back(*t);
        }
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
        std::vector<PooledTarget> kept;
        kept.reserve(st.pool.size());
        for (auto& pt : st.pool) {
            if (st.frameSeq - pt.lastUsedFrame > 3) {
                DeleteTarget(pt);
            } else {
                kept.push_back(pt);
            }
        }
        st.pool.swap(kept);
    }
};

void DrawQuad(const Host& host) {
    glBindVertexArray(host.vao);
    glDrawArrays(GL_TRIANGLES, 0, 3);
}

PooledTarget* RunTwitchShaderPass(
    RunCtx& rc,
    PooledTarget* src,
    int outW,
    int outH,
    int modo,
    bool preMul,
    int seg,
    float thr,
    float sharp) {
    const uint32_t p = GetProg(rc.st, rc.host, kTwitch);
    if (!p || !src) return nullptr;
    PooledTarget* dst = rc.Acq(outW, outH);
    if (!dst) return nullptr;

    glBindFramebuffer(GL_FRAMEBUFFER, dst->fbo);
    glViewport(0, 0, outW, outH);
    glUseProgram(p);
    BindTex(p, "uEntrada", 0, src->tex);
    Set2i(p, "uTamanho", outW, outH);
    Set1f(p, "uEscala", static_cast<float>(rc.est.d[35]));
    Set2f(p, "uOrigemS", static_cast<float>(rc.est.d[38]), static_cast<float>(rc.est.d[39]));
    Set2f(p, "uDesl", static_cast<float>(rc.est.d[0]), static_cast<float>(rc.est.d[1]));
    Set1i(p, "uRgb", rc.est.rgbSplit ? 1 : 0);
    Set2f(p, "uDr", static_cast<float>(rc.est.d[4]), static_cast<float>(rc.est.d[5]));
    Set2f(p, "uDg", static_cast<float>(rc.est.d[6]), static_cast<float>(rc.est.d[7]));
    Set2f(p, "uDb", static_cast<float>(rc.est.d[8]), static_cast<float>(rc.est.d[9]));
    Set1i(p, "uRaw", rc.est.borda);
    Set1i(p, "uModo", modo);
    Set1f(p, "uLuz", static_cast<float>(rc.est.d[30]));
    Set1i(p, "uCor", rc.est.color ? 1 : 0);
    Set3f(p, "uCorRgb",
          static_cast<float>(rc.est.d[32]),
          static_cast<float>(rc.est.d[33]),
          static_cast<float>(rc.est.d[34]));
    Set1f(p, "uCorMix", static_cast<float>(rc.est.d[31]));
    Set1i(p, "uPre", preMul ? 1 : 0);
    Set1i(p, "uSeg", seg);
    Set1f(p, "uThr", thr);
    Set1f(p, "uSharp", sharp);
    DrawQuad(rc.host);
    UnbindTexs(1);
    return dst;
}

PooledTarget* RunCrashZoom(
    RunCtx& rc,
    PooledTarget* src,
    int modo,
    bool preSaida,
    int seg,
    float thr,
    float sharp) {
    double s0 = rc.est.d[37];
    double s1 = rc.est.d[36];
    if (s1 < s0) std::swap(s0, s1);

    const double cx = rc.est.d[38];
    const double cy = rc.est.d[39];
    const double dxR = static_cast<double>(rc.lw - 1) - cx;
    const double dyB = static_cast<double>(rc.lh - 1) - cy;
    const double maxCorner = std::max({
        std::hypot(cx, cy),
        std::hypot(dxR, cy),
        std::hypot(cx, dyB),
        std::hypot(dxR, dyB),
    });
    const int ceilMax = static_cast<int>(std::ceil(maxCorner));
    const int r = ceilMax + 1;
    const int rays = (rc.lw + rc.lh) * 2;
    const int lines = std::min(rays, 8192);
    const int blocks = (rays + lines - 1) / lines;
    const int colsPerRay = ceilMax + 2;
    const int texW = blocks * colsPerRay;
    if (texW > 8192) return nullptr;

    const uint32_t pRaios = GetProg(rc.st, rc.host, kRaios);
    const uint32_t pVar = GetProg(rc.st, rc.host, kVarredura);
    const uint32_t pMedia = GetProg(rc.st, rc.host, kRaioMedia);
    const uint32_t pZoomVolta = GetProg(rc.st, rc.host, kZoomVolta);
    if (!pRaios || !pVar || !pMedia || !pZoomVolta) return nullptr;

    PooledTarget* raysBuf = rc.Acq(texW, lines);
    if (!raysBuf) return nullptr;
    glBindFramebuffer(GL_FRAMEBUFFER, raysBuf->fbo);
    glViewport(0, 0, texW, lines);
    glUseProgram(pRaios);
    BindTex(pRaios, "uEntrada", 0, src->tex);
    Set2i(pRaios, "uTamanho", texW, lines);
    Set2i(pRaios, "uFonte", rc.lw, rc.lh);
    Set2f(pRaios, "uCentro", static_cast<float>(cx), static_cast<float>(cy));
    Set1i(pRaios, "uModo", modo);
    Set1i(pRaios, "uRaios", rays);
    Set1i(pRaios, "uR", r);
    Set1i(pRaios, "uLinhas", lines);
    DrawQuad(rc.host);
    UnbindTexs(1);

    PooledTarget* sumBuf = raysBuf;
    for (int step = 1; step < colsPerRay; step *= 2) {
        PooledTarget* next = rc.Acq(texW, lines);
        if (!next) {
            if (sumBuf != raysBuf) rc.Rel(sumBuf);
            rc.Rel(raysBuf);
            return nullptr;
        }
        glBindFramebuffer(GL_FRAMEBUFFER, next->fbo);
        glViewport(0, 0, texW, lines);
        glUseProgram(pVar);
        BindTex(pVar, "uEntrada", 0, sumBuf->tex);
        Set2i(pVar, "uTamanho", texW, lines);
        Set1i(pVar, "uPasso", step);
        Set1i(pVar, "uEixo", 0);
        Set1i(pVar, "uBloco", r + 1);
        DrawQuad(rc.host);
        UnbindTexs(1);
        if (sumBuf != raysBuf) rc.Rel(sumBuf);
        sumBuf = next;
    }

    PooledTarget* avgBuf = rc.Acq(texW, lines);
    if (!avgBuf) {
        if (sumBuf != raysBuf) rc.Rel(sumBuf);
        rc.Rel(raysBuf);
        return nullptr;
    }
    glBindFramebuffer(GL_FRAMEBUFFER, avgBuf->fbo);
    glViewport(0, 0, texW, lines);
    glUseProgram(pMedia);
    BindTex(pMedia, "uEntrada", 0, raysBuf->tex);
    BindTex(pMedia, "uSoma", 1, sumBuf->tex);
    Set2i(pMedia, "uTamanho", texW, lines);
    Set1i(pMedia, "uRaios", rays);
    Set1i(pMedia, "uR", r);
    Set1i(pMedia, "uLinhas", lines);
    Set1f(pMedia, "uMin", static_cast<float>(s0));
    Set1f(pMedia, "uMax", static_cast<float>(s1));
    DrawQuad(rc.host);
    UnbindTexs(2);
    if (sumBuf != raysBuf) rc.Rel(sumBuf);
    rc.Rel(raysBuf);

    PooledTarget* outBuf = rc.Acq(rc.lw, rc.lh);
    if (!outBuf) {
        rc.Rel(avgBuf);
        return nullptr;
    }
    glBindFramebuffer(GL_FRAMEBUFFER, outBuf->fbo);
    glViewport(0, 0, rc.lw, rc.lh);
    glUseProgram(pZoomVolta);
    BindTex(pZoomVolta, "uEntrada", 0, avgBuf->tex);
    Set2i(pZoomVolta, "uTamanho", rc.lw, rc.lh);
    Set1i(pZoomVolta, "uRaios", rays);
    Set1i(pZoomVolta, "uR", r);
    Set1i(pZoomVolta, "uLinhas", lines);
    Set2f(pZoomVolta, "uCentro", static_cast<float>(cx), static_cast<float>(cy));
    Set1i(pZoomVolta, "uPreSaida", preSaida ? 1 : 0);
    Set1i(pZoomVolta, "uSeg", seg);
    Set1f(pZoomVolta, "uThr", thr);
    Set1f(pZoomVolta, "uSharp", sharp);
    DrawQuad(rc.host);
    UnbindTexs(1);
    rc.Rel(avgBuf);
    return outBuf;
}

PooledTarget* RunBoxBlur1D(RunCtx& rc, PooledTarget* src, int w, int h, const float radii[4]) {
    int maxR = 0;
    for (int i = 0; i < 4; ++i) {
        maxR = std::max(maxR, static_cast<int>(radii[i]));
    }

    const uint32_t pCaixa = GetProg(rc.st, rc.host, kCaixa);
    if (!pCaixa || !src) return nullptr;

    PooledTarget* prefixBuf = nullptr;
    if (maxR > 48) {
        const int extW = w + maxR * 2 + 2;
        if (extW > 8192) return nullptr;
        const uint32_t pExt = GetProg(rc.st, rc.host, kEstender);
        const uint32_t pVar = GetProg(rc.st, rc.host, kVarredura);
        if (!pExt || !pVar) return nullptr;

        prefixBuf = rc.Acq(extW, h);
        if (!prefixBuf) return nullptr;
        glBindFramebuffer(GL_FRAMEBUFFER, prefixBuf->fbo);
        glViewport(0, 0, extW, h);
        glUseProgram(pExt);
        BindTex(pExt, "uEntrada", 0, src->tex);
        Set2i(pExt, "uTamanho", extW, h);
        Set1i(pExt, "uNMax", maxR);
        Set1i(pExt, "uLargura", w);
        DrawQuad(rc.host);
        UnbindTexs(1);

        for (int step = 1; step < extW; step *= 2) {
            PooledTarget* next = rc.Acq(extW, h);
            if (!next) {
                rc.Rel(prefixBuf);
                return nullptr;
            }
            glBindFramebuffer(GL_FRAMEBUFFER, next->fbo);
            glViewport(0, 0, extW, h);
            glUseProgram(pVar);
            BindTex(pVar, "uEntrada", 0, prefixBuf->tex);
            Set2i(pVar, "uTamanho", extW, h);
            Set1i(pVar, "uPasso", step);
            Set1i(pVar, "uEixo", 0);
            Set1i(pVar, "uBloco", 0);
            DrawQuad(rc.host);
            UnbindTexs(1);
            rc.Rel(prefixBuf);
            prefixBuf = next;
        }
    }

    PooledTarget* out = rc.Acq(w, h);
    if (!out) {
        if (prefixBuf) rc.Rel(prefixBuf);
        return nullptr;
    }
    glBindFramebuffer(GL_FRAMEBUFFER, out->fbo);
    glViewport(0, 0, w, h);
    glUseProgram(pCaixa);
    BindTex(pCaixa, "uEntrada", 0, src->tex);
    Set2i(pCaixa, "uTamanho", w, h);
    Set4f(pCaixa, "uL", radii[0], radii[1], radii[2], radii[3]);
    Set1i(pCaixa, "uNMax", maxR);
    Set1i(pCaixa, "uComPrefixo", prefixBuf ? 1 : 0);
    BindTex(pCaixa, "uPrefixo", 1, prefixBuf ? prefixBuf->tex : src->tex);
    DrawQuad(rc.host);
    UnbindTexs(2);
    if (prefixBuf) rc.Rel(prefixBuf);
    return out;
}

PooledTarget* RunDirectionalBlurRgb(
    RunCtx& rc,
    PooledTarget* src,
    int modo,
    bool preSaida,
    int seg,
    float thr,
    float sharp) {
    const RotatedBounds bR = ComputeRotatedBounds(rc.est.d[10], rc.lw, rc.lh, rc.est.d[11], rc.est.d[17]);
    const RotatedBounds bG = ComputeRotatedBounds(rc.est.d[12], rc.lw, rc.lh, rc.est.d[13], rc.est.d[18]);
    const RotatedBounds bB = ComputeRotatedBounds(rc.est.d[14], rc.lw, rc.lh, rc.est.d[15], rc.est.d[19]);
    const int rotW = std::max({bR.w, bG.w, bB.w});
    const int rotH = std::max({bR.h, bG.h, bB.h});
    if (rotW > 8192 || rotH > 8192) return nullptr;

    const uint32_t pGiro = GetProg(rc.st, rc.host, kGiro);
    const uint32_t pVolta = GetProg(rc.st, rc.host, kVolta);
    if (!pGiro || !pVolta) return nullptr;

    auto runGiro = [&](int parte) -> PooledTarget* {
        PooledTarget* g = rc.Acq(rotW, rotH);
        if (!g) return nullptr;
        glBindFramebuffer(GL_FRAMEBUFFER, g->fbo);
        glViewport(0, 0, rotW, rotH);
        glUseProgram(pGiro);
        BindTex(pGiro, "uEntrada", 0, src->tex);
        Set2i(pGiro, "uTamanho", rotW, rotH);
        Set2i(pGiro, "uFonte", rc.lw, rc.lh);
        Set1i(pGiro, "uModo", modo);
        Set2f(pGiro, "uGiroR", static_cast<float>(bR.fwdX), static_cast<float>(bR.fwdY));
        Set2f(pGiro, "uGiroG", static_cast<float>(bG.fwdX), static_cast<float>(bG.fwdY));
        Set2f(pGiro, "uGiroB", static_cast<float>(bB.fwdX), static_cast<float>(bB.fwdY));
        Set1i(pGiro, "uParte", parte);
        DrawQuad(rc.host);
        UnbindTexs(1);
        return g;
    };

    PooledTarget* g0 = runGiro(0);
    PooledTarget* g1 = runGiro(1);
    if (!g0 || !g1) {
        if (g0) rc.Rel(g0);
        if (g1) rc.Rel(g1);
        return nullptr;
    }

    const float rad0[4] = {
        static_cast<float>(bR.scale),
        static_cast<float>(bR.scale),
        static_cast<float>(bG.scale),
        static_cast<float>(bB.scale),
    };
    const float rad1[4] = {
        static_cast<float>(bG.scale),
        static_cast<float>(bB.scale),
        0.0f,
        0.0f,
    };
    PooledTarget* box0 = RunBoxBlur1D(rc, g0, rotW, rotH, rad0);
    rc.Rel(g0);
    PooledTarget* box1 = box0 ? RunBoxBlur1D(rc, g1, rotW, rotH, rad1) : nullptr;
    rc.Rel(g1);
    if (!box0 || !box1) {
        if (box0) rc.Rel(box0);
        if (box1) rc.Rel(box1);
        return nullptr;
    }

    PooledTarget* out = rc.Acq(rc.lw, rc.lh);
    if (!out) {
        rc.Rel(box0);
        rc.Rel(box1);
        return nullptr;
    }
    glBindFramebuffer(GL_FRAMEBUFFER, out->fbo);
    glViewport(0, 0, rc.lw, rc.lh);
    glUseProgram(pVolta);
    BindTex(pVolta, "uEntrada", 0, box0->tex);
    BindTex(pVolta, "uParte1", 1, box1->tex);
    Set2i(pVolta, "uTamanho", rc.lw, rc.lh);
    Set2i(pVolta, "uGirada", rotW, rotH);
    Set1i(pVolta, "uModo", modo);
    Set1i(pVolta, "uRgb", 1);
    Set2f(pVolta, "uVoltaR", static_cast<float>(bR.revX), static_cast<float>(bR.revY));
    Set2f(pVolta, "uVoltaG", static_cast<float>(bG.revX), static_cast<float>(bG.revY));
    Set2f(pVolta, "uVoltaB", static_cast<float>(bB.revX), static_cast<float>(bB.revY));
    Set1i(pVolta, "uPreSaida", preSaida ? 1 : 0);
    Set1i(pVolta, "uSeg", seg);
    Set1f(pVolta, "uThr", thr);
    Set1f(pVolta, "uSharp", sharp);
    DrawQuad(rc.host);
    UnbindTexs(2);
    rc.Rel(box0);
    rc.Rel(box1);
    return out;
}

PooledTarget* RunDirectionalBlurMono(RunCtx& rc, PooledTarget* src, int modo) {
    const RotatedBounds rb = ComputeRotatedBounds(rc.est.d[2], rc.lw, rc.lh, rc.est.d[3], rc.est.d[16]);
    if (rb.w > 8192 || rb.h > 8192) return nullptr;
    const uint32_t pGiro = GetProg(rc.st, rc.host, kGiro);
    const uint32_t pVolta = GetProg(rc.st, rc.host, kVolta);
    if (!pGiro || !pVolta) return nullptr;

    PooledTarget* rot = rc.Acq(rb.w, rb.h);
    if (!rot) return nullptr;
    glBindFramebuffer(GL_FRAMEBUFFER, rot->fbo);
    glViewport(0, 0, rb.w, rb.h);
    glUseProgram(pGiro);
    BindTex(pGiro, "uEntrada", 0, src->tex);
    Set2i(pGiro, "uTamanho", rb.w, rb.h);
    Set2i(pGiro, "uFonte", rc.lw, rc.lh);
    Set1i(pGiro, "uModo", modo);
    Set2f(pGiro, "uGiroR", static_cast<float>(rb.fwdX), static_cast<float>(rb.fwdY));
    Set2f(pGiro, "uGiroG", static_cast<float>(rb.fwdX), static_cast<float>(rb.fwdY));
    Set2f(pGiro, "uGiroB", static_cast<float>(rb.fwdX), static_cast<float>(rb.fwdY));
    Set1i(pGiro, "uParte", 0);
    DrawQuad(rc.host);
    UnbindTexs(1);

    const float sc = static_cast<float>(rb.scale);
    const float rad[4] = {sc, sc, sc, sc};
    PooledTarget* box = RunBoxBlur1D(rc, rot, rb.w, rb.h, rad);
    rc.Rel(rot);
    if (!box) return nullptr;

    PooledTarget* out = rc.Acq(rc.lw, rc.lh);
    if (!out) {
        rc.Rel(box);
        return nullptr;
    }
    glBindFramebuffer(GL_FRAMEBUFFER, out->fbo);
    glViewport(0, 0, rc.lw, rc.lh);
    glUseProgram(pVolta);
    BindTex(pVolta, "uEntrada", 0, box->tex);
    BindTex(pVolta, "uParte1", 1, box->tex);
    Set2i(pVolta, "uTamanho", rc.lw, rc.lh);
    Set2i(pVolta, "uGirada", rb.w, rb.h);
    Set1i(pVolta, "uModo", modo);
    Set1i(pVolta, "uRgb", 0);
    Set2f(pVolta, "uVoltaR", static_cast<float>(rb.revX), static_cast<float>(rb.revY));
    Set2f(pVolta, "uVoltaG", 0.0f, 0.0f);
    Set2f(pVolta, "uVoltaB", 0.0f, 0.0f);
    Set1i(pVolta, "uPreSaida", 0);
    Set1i(pVolta, "uSeg", 0);
    Set1f(pVolta, "uThr", 0.0f);
    Set1f(pVolta, "uSharp", 1.0f);
    DrawQuad(rc.host);
    UnbindTexs(2);
    rc.Rel(box);
    return out;
}

PooledTarget* RunEffects(RunCtx& rc, PooledTarget* subirBuf, const Par& par, float pixelScale) {
    const int modo = rc.est.modo;
    const bool doBlur = rc.est.blur;
    const bool doSlideMb = rc.est.slideMotionBlur;
    const bool doScaleMb = rc.est.scaleMotionBlur;
    const float thr = static_cast<float>(rc.c.blurHoldout);
    const float sharp = static_cast<float>(rc.c.holdoutSharpness);

    if (!doBlur && !doSlideMb && !doScaleMb) {
        return RunTwitchShaderPass(rc, subirBuf, rc.lw, rc.lh, modo, false, 0, thr, sharp);
    }

    const bool needHoldoutCopy = doBlur && (!doSlideMb || rc.est.d[16] <= 0.0) && !doScaleMb;
    PooledTarget* holdoutCopy = needHoldoutCopy
        ? RunTwitchShaderPass(rc, subirBuf, rc.lw, rc.lh, modo, true, 2, thr, sharp)
        : nullptr;
    if (needHoldoutCopy && !holdoutCopy) return nullptr;

    PooledTarget* cur = RunTwitchShaderPass(rc, subirBuf, rc.lw, rc.lh, modo, true, needHoldoutCopy ? 1 : 0, thr, sharp);
    if (!cur) return nullptr;

    if (doScaleMb) {
        const int zoomModo = (rc.est.borda == 4) ? 4 : modo;
        const bool wantMidHoldout = doBlur && !doSlideMb;
        if (wantMidHoldout) {
            holdoutCopy = RunCrashZoom(rc, cur, zoomModo, true, 2, thr, sharp);
            if (!holdoutCopy) {
                rc.Rel(cur);
                return nullptr;
            }
        }
        PooledTarget* cz = RunCrashZoom(rc, cur, zoomModo, !(!doBlur && !doSlideMb), wantMidHoldout ? 1 : 0, thr, sharp);
        rc.Rel(cur);
        if (!cz) return nullptr;
        cur = cz;
    }

    if (doSlideMb) {
        PooledTarget* mbOut = nullptr;
        if (doBlur || rc.est.rgbSplit) {
            if (doBlur) {
                holdoutCopy = RunDirectionalBlurRgb(rc, cur, modo, true, 2, thr, sharp);
                if (!holdoutCopy) {
                    rc.Rel(cur);
                    return nullptr;
                }
            }
            mbOut = RunDirectionalBlurRgb(rc, cur, modo, doBlur, doBlur ? 1 : 0, thr, sharp);
        } else {
            mbOut = RunDirectionalBlurMono(rc, cur, modo);
        }
        rc.Rel(cur);
        if (!mbOut) return nullptr;
        cur = mbOut;
    }

    if (!doBlur) return cur;

    const uint32_t pTenda = GetProg(rc.st, rc.host, kTenda);
    const uint32_t pJuntar = GetProg(rc.st, rc.host, kJuntar);
    if (!pTenda || !pJuntar) {
        rc.Rel(cur);
        return nullptr;
    }

    PooledTarget* tendH = rc.Acq(rc.lw, rc.lh);
    if (!tendH) {
        rc.Rel(cur);
        return nullptr;
    }
    glBindFramebuffer(GL_FRAMEBUFFER, tendH->fbo);
    glViewport(0, 0, rc.lw, rc.lh);
    glUseProgram(pTenda);
    BindTex(pTenda, "uEntrada", 0, cur->tex);
    Set2i(pTenda, "uTamanho", rc.lw, rc.lh);
    Set1f(pTenda, "uRaio", static_cast<float>(rc.est.d[22] * static_cast<double>(pixelScale)));
    Set1i(pTenda, "uEixo", 0);
    Set1i(pTenda, "uModo", modo);
    DrawQuad(rc.host);
    UnbindTexs(1);
    rc.Rel(cur);

    PooledTarget* tendV = rc.Acq(rc.lw, rc.lh);
    if (!tendV) {
        rc.Rel(tendH);
        return nullptr;
    }
    glBindFramebuffer(GL_FRAMEBUFFER, tendV->fbo);
    glViewport(0, 0, rc.lw, rc.lh);
    glUseProgram(pTenda);
    BindTex(pTenda, "uEntrada", 0, tendH->tex);
    Set2i(pTenda, "uTamanho", rc.lw, rc.lh);
    Set1f(pTenda, "uRaio", static_cast<float>(rc.est.d[23] * static_cast<double>(pixelScale)));
    Set1i(pTenda, "uEixo", 1);
    Set1i(pTenda, "uModo", modo);
    DrawQuad(rc.host);
    UnbindTexs(1);
    rc.Rel(tendH);

    if (!holdoutCopy) {
        holdoutCopy = rc.Acq(rc.lw, rc.lh);
        if (!holdoutCopy) {
            rc.Rel(tendV);
            return nullptr;
        }
        glBindFramebuffer(GL_FRAMEBUFFER, holdoutCopy->fbo);
        glViewport(0, 0, rc.lw, rc.lh);
        glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
        glClear(GL_COLOR_BUFFER_BIT);
    }

    PooledTarget* joined = rc.Acq(rc.lw, rc.lh);
    if (!joined) {
        rc.Rel(tendV);
        return nullptr;
    }
    glBindFramebuffer(GL_FRAMEBUFFER, joined->fbo);
    glViewport(0, 0, rc.lw, rc.lh);
    glUseProgram(pJuntar);
    BindTex(pJuntar, "uEntrada", 0, tendV->tex);
    BindTex(pJuntar, "uSeguro", 1, holdoutCopy->tex);
    Set2i(pJuntar, "uTamanho", rc.lw, rc.lh);
    Set1f(pJuntar, "uForca", static_cast<float>(rc.est.d[24]));
    Set3f(pJuntar, "uTinta",
          static_cast<float>(rc.est.d[26]),
          static_cast<float>(rc.est.d[27]),
          static_cast<float>(rc.est.d[28]));
    Set1f(pJuntar, "uOpacidade", static_cast<float>(rc.est.d[25]));
    Set1i(pJuntar, "uModoT", par.blurTransferModeMapped);
    Set1i(pJuntar, "uPreSaida", 0);
    DrawQuad(rc.host);
    UnbindTexs(2);
    rc.Rel(tendV);
    return joined;
}

} // namespace

void DestroyState(State& state, bool purgePrograms) {
    for (auto& pt : state.pool) {
        DeleteTarget(pt);
    }
    state.pool.clear();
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
        state.zoomComumAttempted = false;
        state.zoomComumGlsl.clear();
        state.maxFmtTier = 0;
    }
}

bool Render(
    State& state,
    const Host& host,
    uint32_t srcChainTex,
    ResolveTimeTexFn resolveTimeTex,
    void* timeTexCtx,
    int baseW,
    int baseH,
    int layerX,
    int layerTopAeY,
    int layerW,
    int layerH,
    uint32_t dstChainFbo,
    int64_t frameIndex,
    double fps,
    float pixelScale,
    const Controles& cBefore,
    const Controles& cNow,
    bool* outModified) {
    if (outModified) *outModified = false;
    if (!srcChainTex || !dstChainFbo || baseW <= 0 || baseH <= 0 || layerW <= 0 || layerH <= 0) {
        return false;
    }

    Controles effectiveNow = cNow;
    effectiveNow.amountAntes = cBefore.amount;
    effectiveNow.slideAmountAntes = cBefore.slideAmount;
    effectiveNow.scaleAmountAntes = cBefore.scaleAmount;
    effectiveNow.randomizeMinimumAntes = cBefore.randomizeMinimum;

    const Par par = BuildPar(effectiveNow, layerW, layerH);
    const Estado est = EvalFrame(par, static_cast<double>(frameIndex) + 0.5, fps,
                                 static_cast<double>(layerW), static_cast<double>(layerH));

    if (!est.algum && !par.soTwitch) {
        return true; // exact identity passthrough without allocation
    }

    GlStateGuard guard;
    glDisable(GL_BLEND);
    glDisable(GL_SCISSOR_TEST);

    const uint32_t pSubir = GetProg(state, host, kSubir);
    const uint32_t pSaida = GetProg(state, host, kSaida);
    if (!pSubir || !pSaida) return false;

    ++state.frameSeq;
    RunCtx rc{state, host, cNow, est, layerW, layerH, {}, {}};

    PooledTarget* fxOut = nullptr;
    if (est.algum) {
        uint32_t climbTex = srcChainTex;
        if (est.time && resolveTimeTex) {
            const uint32_t tTex = resolveTimeTex(est.tempo, timeTexCtx);
            if (tTex != 0) climbTex = tTex;
        }
        PooledTarget* subirBuf = rc.Acq(layerW, layerH);
        if (!subirBuf) {
            rc.Cleanup();
            return false;
        }
        glBindFramebuffer(GL_FRAMEBUFFER, subirBuf->fbo);
        glViewport(0, 0, layerW, layerH);
        glUseProgram(pSubir);
        BindTex(pSubir, "uEntrada", 0, climbTex);
        Set2i(pSubir, "uTamanho", layerW, layerH);
        Set2i(pSubir, "uBuffer", baseW, baseH);
        Set2i(pSubir, "uOrigem", layerX, layerTopAeY);
        Set1i(pSubir, "uDePe", 1);
        DrawQuad(host);
        UnbindTexs(1);

        const float clampedScale = (std::isfinite(pixelScale) && pixelScale > 0.0f) ? pixelScale : 1.0f;
        fxOut = RunEffects(rc, subirBuf, par, clampedScale);
        rc.Rel(subirBuf);
        if (!fxOut) {
            rc.Cleanup();
            return false;
        }
    }

    glBindFramebuffer(GL_FRAMEBUFFER, dstChainFbo);
    glViewport(0, 0, baseW, baseH);
    glDisable(GL_BLEND);
    glDisable(GL_SCISSOR_TEST);
    glUseProgram(pSaida);
    BindTex(pSaida, "uEntrada", 0, fxOut ? fxOut->tex : srcChainTex);
    BindTex(pSaida, "uOriginal", 1, srcChainTex);
    Set2i(pSaida, "uTamanho", layerW, layerH);
    Set2i(pSaida, "uBuffer", baseW, baseH);
    Set2i(pSaida, "uOrigem", layerX, layerTopAeY);
    Set1i(pSaida, "uDePe", 1);
    Set1i(pSaida, "uLimpar", est.algum ? 0 : 1);
    DrawQuad(host);
    UnbindTexs(2);
    if (fxOut) rc.Rel(fxOut);
    rc.Cleanup();
    if (outModified) *outModified = true;
    return true;
}

} // namespace twitch
} // namespace am
#endif // __ANDROID__
