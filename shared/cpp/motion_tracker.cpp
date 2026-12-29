#include "motion_tracker.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>

namespace am::track {
namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kMinEigenPerPixel = 1.2f;
constexpr float kMinPatchEnergyPerPixel = 1.5f;
constexpr float kMinZnccForValid = 0.35f;

inline float clampFloat(float v, float lo, float hi) noexcept {
    return v < lo ? lo : (v > hi ? hi : v);
}

inline int clampInt(int v, int lo, int hi) noexcept {
    return v < lo ? lo : (v > hi ? hi : v);
}

struct SampleGrad {
    float val;
    float gx;
    float gy;
};

float sampleBilinear(const std::vector<float>& img, int w, int h, float x, float y) noexcept {
    if (w <= 0 || h <= 0 || img.empty()) return 0.0f;
    const float cx = clampFloat(x, 0.0f, static_cast<float>(w - 1));
    const float cy = clampFloat(y, 0.0f, static_cast<float>(h - 1));
    const int x0 = static_cast<int>(cx);
    const int y0 = static_cast<int>(cy);
    const int x1 = std::min(x0 + 1, w - 1);
    const int y1 = std::min(y0 + 1, h - 1);
    const float fx = cx - static_cast<float>(x0);
    const float fy = cy - static_cast<float>(y0);

    const float* row0 = img.data() + static_cast<std::size_t>(y0) * static_cast<std::size_t>(w);
    const float* row1 = img.data() + static_cast<std::size_t>(y1) * static_cast<std::size_t>(w);
    const float p00 = row0[x0];
    const float p10 = row0[x1];
    const float p01 = row1[x0];
    const float p11 = row1[x1];
    return p00 + fx * (p10 - p00) + fy * (p01 - p00) + fx * fy * (p11 - p10 - p01 + p00);
}

SampleGrad sampleBilinearWithGrad(
    const std::vector<float>& img,
    const std::vector<float>& gxImg,
    const std::vector<float>& gyImg,
    int w,
    int h,
    float x,
    float y) noexcept {
    if (w <= 0 || h <= 0 || img.empty()) return {0.0f, 0.0f, 0.0f};
    const float cx = clampFloat(x, 0.0f, static_cast<float>(w - 1));
    const float cy = clampFloat(y, 0.0f, static_cast<float>(h - 1));
    const int x0 = static_cast<int>(cx);
    const int y0 = static_cast<int>(cy);
    const int x1 = std::min(x0 + 1, w - 1);
    const int y1 = std::min(y0 + 1, h - 1);
    const float fx = cx - static_cast<float>(x0);
    const float fy = cy - static_cast<float>(y0);

    const std::size_t off00 = static_cast<std::size_t>(y0) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x0);
    const std::size_t off10 = static_cast<std::size_t>(y0) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x1);
    const std::size_t off01 = static_cast<std::size_t>(y1) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x0);
    const std::size_t off11 = static_cast<std::size_t>(y1) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x1);

    const float w00 = (1.0f - fx) * (1.0f - fy);
    const float w10 = fx * (1.0f - fy);
    const float w01 = (1.0f - fx) * fy;
    const float w11 = fx * fy;

    return {
        img[off00] * w00 + img[off10] * w10 + img[off01] * w01 + img[off11] * w11,
        gxImg[off00] * w00 + gxImg[off10] * w10 + gxImg[off01] * w01 + gxImg[off11] * w11,
        gyImg[off00] * w00 + gyImg[off10] * w10 + gyImg[off01] * w01 + gyImg[off11] * w11,
    };
}

void computeScharrGradients(const std::vector<float>& src, int w, int h, std::vector<float>& gx, std::vector<float>& gy) noexcept {
    if (w <= 0 || h <= 0) return;
    constexpr float kNorm = 1.0f / 32.0f;
    for (int y = 0; y < h; ++y) {
        const int ym = std::max(0, y - 1);
        const int yp = std::min(h - 1, y + 1);
        const float* rm = src.data() + static_cast<std::size_t>(ym) * static_cast<std::size_t>(w);
        const float* r0 = src.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(w);
        const float* rp = src.data() + static_cast<std::size_t>(yp) * static_cast<std::size_t>(w);
        float* ox = gx.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(w);
        float* oy = gy.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(w);
        for (int x = 0; x < w; ++x) {
            const int xm = std::max(0, x - 1);
            const int xp = std::min(w - 1, x + 1);
            const float dx = 3.0f * (rm[xp] - rm[xm]) + 10.0f * (r0[xp] - r0[xm]) + 3.0f * (rp[xp] - rp[xm]);
            const float dy = 3.0f * (rp[xm] - rm[xm]) + 10.0f * (rp[x] - rm[x]) + 3.0f * (rp[xp] - rm[xp]);
            ox[x] = dx * kNorm;
            oy[x] = dy * kNorm;
        }
    }
}

void downsampleGaussian(
    const std::vector<float>& src,
    int sw,
    int sh,
    std::vector<float>& dst,
    int dw,
    int dh,
    std::vector<float>& rowScratch) noexcept {
    if (sw <= 0 || sh <= 0 || dw <= 0 || dh <= 0) return;
    rowScratch.resize(static_cast<std::size_t>(sh) * static_cast<std::size_t>(dw));

    for (int y = 0; y < sh; ++y) {
        const float* in = src.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(sw);
        float* out = rowScratch.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(dw);
        for (int x = 0; x < dw; ++x) {
            const int cx = 2 * x;
            const float s0 = in[clampInt(cx - 2, 0, sw - 1)];
            const float s1 = in[clampInt(cx - 1, 0, sw - 1)];
            const float s2 = in[clampInt(cx, 0, sw - 1)];
            const float s3 = in[clampInt(cx + 1, 0, sw - 1)];
            const float s4 = in[clampInt(cx + 2, 0, sw - 1)];
            out[x] = (s0 + 4.0f * s1 + 6.0f * s2 + 4.0f * s3 + s4) * 0.0625f;
        }
    }

    for (int y = 0; y < dh; ++y) {
        const int cy = 2 * y;
        const float* r0 = rowScratch.data() + static_cast<std::size_t>(clampInt(cy - 2, 0, sh - 1)) * static_cast<std::size_t>(dw);
        const float* r1 = rowScratch.data() + static_cast<std::size_t>(clampInt(cy - 1, 0, sh - 1)) * static_cast<std::size_t>(dw);
        const float* r2 = rowScratch.data() + static_cast<std::size_t>(clampInt(cy, 0, sh - 1)) * static_cast<std::size_t>(dw);
        const float* r3 = rowScratch.data() + static_cast<std::size_t>(clampInt(cy + 1, 0, sh - 1)) * static_cast<std::size_t>(dw);
        const float* r4 = rowScratch.data() + static_cast<std::size_t>(clampInt(cy + 2, 0, sh - 1)) * static_cast<std::size_t>(dw);
        float* out = dst.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(dw);
        for (int x = 0; x < dw; ++x) {
            out[x] = (r0[x] + 4.0f * r1[x] + 6.0f * r2[x] + 4.0f * r3[x] + r4[x]) * 0.0625f;
        }
    }
}

struct LkResult {
    float x = 0.0f;
    float y = 0.0f;
    bool ok = false;
};

template <typename PyrArray>
LkResult trackPyramidalLk(
    const PyrArray& fromPyr,
    const PyrArray& toPyr,
    float startX,
    float startY,
    float initGuessX,
    float initGuessY,
    int halfW,
    int halfH,
    std::vector<float>& scratchPatch) noexcept {
    constexpr int kLevels = MotionTrackerSession::kPyramidLevels;
    float tx = initGuessX;
    float ty = initGuessY;
    bool baseLevelOk = false;

    for (int level = kLevels - 1; level >= 0; --level) {
        const auto& fromLvl = fromPyr[static_cast<std::size_t>(level)];
        const auto& toLvl = toPyr[static_cast<std::size_t>(level)];
        if (fromLvl.width < 4 || fromLvl.height < 4) continue;

        const float scale = 1.0f / static_cast<float>(1 << level);
        const float sxL = clampFloat(startX * scale, 0.0f, static_cast<float>(fromLvl.width - 1));
        const float syL = clampFloat(startY * scale, 0.0f, static_cast<float>(fromLvl.height - 1));
        float txL = clampFloat(tx * scale, 0.0f, static_cast<float>(toLvl.width - 1));
        float tyL = clampFloat(ty * scale, 0.0f, static_cast<float>(toLvl.height - 1));

        const int rx = std::max(3, halfW >> std::min(level, 2));
        const int ry = std::max(3, halfH >> std::min(level, 2));
        const int sideW = 2 * rx + 1;
        const int sideH = 2 * ry + 1;
        const std::size_t count = static_cast<std::size_t>(sideW) * static_cast<std::size_t>(sideH);
        scratchPatch.resize(count * 3);
        float* fVals = scratchPatch.data();
        float* fGx = fVals + count;
        float* fGy = fGx + count;

        double sumF = 0.0;
        double gxx = 0.0;
        double gxy = 0.0;
        double gyy = 0.0;
        std::size_t idx = 0;
        for (int dy = -ry; dy <= ry; ++dy) {
            for (int dx = -rx; dx <= rx; ++dx) {
                const SampleGrad sg = sampleBilinearWithGrad(
                    fromLvl.pixels, fromLvl.gx, fromLvl.gy,
                    fromLvl.width, fromLvl.height,
                    sxL + static_cast<float>(dx), syL + static_cast<float>(dy));
                fVals[idx] = sg.val;
                fGx[idx] = sg.gx;
                fGy[idx] = sg.gy;
                sumF += sg.val;
                gxx += static_cast<double>(sg.gx) * sg.gx;
                gxy += static_cast<double>(sg.gx) * sg.gy;
                gyy += static_cast<double>(sg.gy) * sg.gy;
                ++idx;
            }
        }
        const float meanF = static_cast<float>(sumF / static_cast<double>(count));

        const double det = gxx * gyy - gxy * gxy;
        const double trace = gxx + gyy;
        const double disc = std::max(0.0, trace * trace - 4.0 * det);
        const double lambdaMin = 0.5 * (trace - std::sqrt(disc));
        if (det <= 1e-4 || lambdaMin / static_cast<double>(count) < kMinEigenPerPixel) {
            if (level == 0) {
                return {tx, ty, false};
            }
            continue;
        }

        const double invDet = 1.0 / det;
        bool levelConverged = true;

        for (int iter = 0; iter < MotionTrackerSession::kMaxLkIterations; ++iter) {
            double sumT = 0.0;
            double sumTGx = 0.0;
            double sumTGy = 0.0;
            double sumFGx = 0.0;
            double sumFGy = 0.0;
            double sumGx = 0.0;
            double sumGy = 0.0;

            idx = 0;
            for (int dy = -ry; dy <= ry; ++dy) {
                for (int dx = -rx; dx <= rx; ++dx) {
                    const float tVal = sampleBilinear(
                        toLvl.pixels, toLvl.width, toLvl.height,
                        txL + static_cast<float>(dx), tyL + static_cast<float>(dy));
                    const float gx = fGx[idx];
                    const float gy = fGy[idx];
                    const float fZero = fVals[idx] - meanF;
                    sumT += tVal;
                    sumTGx += static_cast<double>(tVal) * gx;
                    sumTGy += static_cast<double>(tVal) * gy;
                    sumFGx += static_cast<double>(fZero) * gx;
                    sumFGy += static_cast<double>(fZero) * gy;
                    sumGx += gx;
                    sumGy += gy;
                    ++idx;
                }
            }
            const double meanT = sumT / static_cast<double>(count);
            // Residual: (I_f - meanF) - (I_t - meanT) -> solve G * dp = sum((I_f - meanF - (I_t - meanT)) * grad)
            const double bx = sumFGx - (sumTGx - meanT * sumGx);
            const double by = sumFGy - (sumTGy - meanT * sumGy);

            const float stepX = static_cast<float>((gyy * bx - gxy * by) * invDet);
            const float stepY = static_cast<float>((gxx * by - gxy * bx) * invDet);
            if (!std::isfinite(stepX) || !std::isfinite(stepY)) {
                levelConverged = false;
                break;
            }

            const float stepMag = std::hypot(stepX, stepY);
            const float clampedScale = stepMag > 4.0f ? (4.0f / stepMag) : 1.0f;
            txL = clampFloat(txL + stepX * clampedScale, 0.0f, static_cast<float>(toLvl.width - 1));
            tyL = clampFloat(tyL + stepY * clampedScale, 0.0f, static_cast<float>(toLvl.height - 1));

            if (stepMag < MotionTrackerSession::kLkEpsilon) {
                break;
            }
        }

        if (level == 0) {
            baseLevelOk = levelConverged;
        }
        tx = txL * static_cast<float>(1 << level);
        ty = tyL * static_cast<float>(1 << level);
    }

    return {tx, ty, baseLevelOk};
}

} // namespace

MotionTrackerSession::MotionTrackerSession(
    int width,
    int height,
    TrackerMode mode,
    const TrackerPointConfig& pointA,
    const TrackerPointConfig& pointB) noexcept
    : srcW_(width), srcH_(height), mode_(mode) {
    if (width < 16 || height < 16 || width > 16384 || height > 16384) {
        valid_ = false;
        return;
    }

    const int maxDim = std::max(width, height);
    if (maxDim > kMaxWorkDim) {
        const float scale = static_cast<float>(kMaxWorkDim) / static_cast<float>(maxDim);
        workW_ = std::max(16, static_cast<int>(std::lround(static_cast<float>(width) * scale)));
        workH_ = std::max(16, static_cast<int>(std::lround(static_cast<float>(height) * scale)));
    } else {
        workW_ = width;
        workH_ = height;
    }

    allocatePyramid(prevPyr_);
    allocatePyramid(currPyr_);

    const auto configurePoint = [this](PointState& st, const TrackerPointConfig& cfg) {
        st.initNormX = clampFloat(cfg.x, 0.0f, 1.0f);
        st.initNormY = clampFloat(cfg.y, 0.0f, 1.0f);
        st.currX = clampFloat(st.initNormX * static_cast<float>(workW_) - 0.5f, 0.0f, static_cast<float>(workW_ - 1));
        st.currY = clampFloat(st.initNormY * static_cast<float>(workH_) - 0.5f, 0.0f, static_cast<float>(workH_ - 1));
        st.velX = 0.0f;
        st.velY = 0.0f;
        st.boxHalfW = clampInt(static_cast<int>(std::lround(cfg.boxW * static_cast<float>(workW_) * 0.5f)), 5, 20);
        st.boxHalfH = clampInt(static_cast<int>(std::lround(cfg.boxH * static_cast<float>(workH_) * 0.5f)), 5, 20);
        st.searchHalfW = clampInt(static_cast<int>(std::lround(cfg.searchW * static_cast<float>(workW_) * 0.5f)), st.boxHalfW + 8, 160);
        st.searchHalfH = clampInt(static_cast<int>(std::lround(cfg.searchH * static_cast<float>(workH_) * 0.5f)), st.boxHalfH + 8, 160);
        st.confidence = 0.0f;
        st.initialPatch.halfW = st.boxHalfW;
        st.initialPatch.halfH = st.boxHalfH;
        st.softPatch.halfW = st.boxHalfW;
        st.softPatch.halfH = st.boxHalfH;
        const std::size_t patchCount = static_cast<std::size_t>(2 * st.boxHalfW + 1) * static_cast<std::size_t>(2 * st.boxHalfH + 1);
        st.initialPatch.zeroMean.assign(patchCount, 0.0f);
        st.softPatch.zeroMean.assign(patchCount, 0.0f);
        st.initialPatch.valid = false;
        st.softPatch.valid = false;
    };

    configurePoint(points_[0], pointA);
    configurePoint(points_[1], pointB);
    refreshInitialAnchorTransform();

    valid_ = true;
}

void MotionTrackerSession::allocatePyramid(Pyramid& pyr) noexcept {
    int w = workW_;
    int h = workH_;
    for (int level = 0; level < kPyramidLevels; ++level) {
        auto& lvl = pyr[static_cast<std::size_t>(level)];
        lvl.width = w;
        lvl.height = h;
        const std::size_t n = static_cast<std::size_t>(w) * static_cast<std::size_t>(h);
        lvl.pixels.assign(n, 0.0f);
        lvl.gx.assign(n, 0.0f);
        lvl.gy.assign(n, 0.0f);
        w = std::max(1, (w + 1) / 2);
        h = std::max(1, (h + 1) / 2);
    }
}

bool MotionTrackerSession::buildPyramid(const std::uint8_t* luma, int stride, Pyramid& pyr) noexcept {
    if (!valid_ || !luma || stride < srcW_) {
        return false;
    }

    auto& base = pyr[0];
    if (workW_ == srcW_ && workH_ == srcH_) {
        for (int y = 0; y < workH_; ++y) {
            const std::uint8_t* srcRow = luma + static_cast<std::size_t>(y) * static_cast<std::size_t>(stride);
            float* dstRow = base.pixels.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(workW_);
            for (int x = 0; x < workW_; ++x) {
                dstRow[x] = static_cast<float>(srcRow[x]);
            }
        }
    } else {
        const float rx = static_cast<float>(srcW_) / static_cast<float>(workW_);
        const float ry = static_cast<float>(srcH_) / static_cast<float>(workH_);
        for (int y = 0; y < workH_; ++y) {
            const int sy0 = clampInt(static_cast<int>(std::floor(static_cast<float>(y) * ry)), 0, srcH_ - 1);
            const int sy1 = clampInt(static_cast<int>(std::ceil(static_cast<float>(y + 1) * ry)), sy0 + 1, srcH_);
            float* dstRow = base.pixels.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(workW_);
            for (int x = 0; x < workW_; ++x) {
                const int sx0 = clampInt(static_cast<int>(std::floor(static_cast<float>(x) * rx)), 0, srcW_ - 1);
                const int sx1 = clampInt(static_cast<int>(std::ceil(static_cast<float>(x + 1) * rx)), sx0 + 1, srcW_);
                int sum = 0;
                int cnt = 0;
                for (int sy = sy0; sy < sy1; ++sy) {
                    const std::uint8_t* sRow = luma + static_cast<std::size_t>(sy) * static_cast<std::size_t>(stride);
                    for (int sx = sx0; sx < sx1; ++sx) {
                        sum += static_cast<int>(sRow[sx]);
                        ++cnt;
                    }
                }
                dstRow[x] = cnt > 0 ? (static_cast<float>(sum) / static_cast<float>(cnt)) : 0.0f;
            }
        }
    }

    computeScharrGradients(base.pixels, base.width, base.height, base.gx, base.gy);
    for (int level = 1; level < kPyramidLevels; ++level) {
        const auto& prev = pyr[static_cast<std::size_t>(level - 1)];
        auto& curr = pyr[static_cast<std::size_t>(level)];
        downsampleGaussian(prev.pixels, prev.width, prev.height, curr.pixels, curr.width, curr.height, scratchRow_);
        computeScharrGradients(curr.pixels, curr.width, curr.height, curr.gx, curr.gy);
    }
    return true;
}

void MotionTrackerSession::refreshInitialAnchorTransform() noexcept {
    if (mode_ != TrackerMode::TwoPoint) {
        initVecX_ = 1.0f;
        initVecY_ = 0.0f;
        initDistPx_ = 1.0f;
        initAngleRad_ = 0.0f;
        return;
    }
    const float axPx = points_[0].initNormX * static_cast<float>(srcW_);
    const float ayPx = points_[0].initNormY * static_cast<float>(srcH_);
    const float bxPx = points_[1].initNormX * static_cast<float>(srcW_);
    const float byPx = points_[1].initNormY * static_cast<float>(srcH_);
    initVecX_ = bxPx - axPx;
    initVecY_ = byPx - ayPx;
    initDistPx_ = std::max(std::hypot(initVecX_, initVecY_), 1e-4f);
    initAngleRad_ = std::atan2(initVecY_, initVecX_);
}

namespace {

void extractReferencePatch(
    const std::vector<float>& img,
    int w,
    int h,
    float cx,
    float cy,
    int halfW,
    int halfH,
    std::vector<float>& zeroMean,
    float& outEnergy,
    float& outTexture,
    bool& outValid) noexcept {
    const int sideW = 2 * halfW + 1;
    const int sideH = 2 * halfH + 1;
    const std::size_t count = static_cast<std::size_t>(sideW) * static_cast<std::size_t>(sideH);
    zeroMean.resize(count);

    double sum = 0.0;
    std::size_t idx = 0;
    for (int dy = -halfH; dy <= halfH; ++dy) {
        for (int dx = -halfW; dx <= halfW; ++dx) {
            const float val = sampleBilinear(img, w, h, cx + static_cast<float>(dx), cy + static_cast<float>(dy));
            zeroMean[idx++] = val;
            sum += val;
        }
    }

    const float mean = static_cast<float>(sum / static_cast<double>(count));
    double energy = 0.0;
    for (float& v : zeroMean) {
        v -= mean;
        energy += static_cast<double>(v) * v;
    }

    double gxx = 0.0;
    double gxy = 0.0;
    double gyy = 0.0;
    for (int y = 1; y < sideH - 1; ++y) {
        for (int x = 1; x < sideW - 1; ++x) {
            const std::size_t o = static_cast<std::size_t>(y) * static_cast<std::size_t>(sideW) + static_cast<std::size_t>(x);
            const double gx = 0.5 * (zeroMean[o + 1] - zeroMean[o - 1]);
            const double gy = 0.5 * (zeroMean[o + static_cast<std::size_t>(sideW)] - zeroMean[o - static_cast<std::size_t>(sideW)]);
            gxx += gx * gx;
            gxy += gx * gy;
            gyy += gy * gy;
        }
    }
    const double trace = gxx + gyy;
    const double det = gxx * gyy - gxy * gxy;
    const double eig = 0.5 * (trace - std::sqrt(std::max(0.0, trace * trace - 4.0 * det)));
    const double interior = static_cast<double>(std::max(1, (sideW - 2) * (sideH - 2)));
    const float eigScore = static_cast<float>(std::min(1.0, (eig / interior) / 6.0));
    const float varScore = static_cast<float>(std::min(1.0, (energy / static_cast<double>(count)) / 40.0));

    outEnergy = static_cast<float>(energy);
    outTexture = std::min(eigScore, varScore);
    outValid = energy > kMinPatchEnergyPerPixel * static_cast<float>(count) && outTexture > 0.05f;
}

float evalWarpedZncc(
    const std::vector<float>& zeroMeanRef,
    float refEnergy,
    bool refValid,
    int halfW,
    int halfH,
    const std::vector<float>& img,
    int w,
    int h,
    float cx,
    float cy,
    float m00,
    float m01,
    float m10,
    float m11,
    float& outCurrEnergy) noexcept {
    outCurrEnergy = 0.0f;
    if (!refValid || refEnergy <= 1e-5f || zeroMeanRef.empty()) return -1.0f;
    const std::size_t count = zeroMeanRef.size();
    double sum = 0.0;
    double sumSq = 0.0;
    double dot = 0.0;
    std::size_t idx = 0;
    for (int dy = -halfH; dy <= halfH; ++dy) {
        for (int dx = -halfW; dx <= halfW; ++dx) {
            const float sx = cx + m00 * static_cast<float>(dx) + m01 * static_cast<float>(dy);
            const float sy = cy + m10 * static_cast<float>(dx) + m11 * static_cast<float>(dy);
            const float val = sampleBilinear(img, w, h, sx, sy);
            sum += val;
            sumSq += static_cast<double>(val) * val;
            dot += static_cast<double>(val) * zeroMeanRef[idx++];
        }
    }
    const double energy = sumSq - (sum * sum) / static_cast<double>(count);
    outCurrEnergy = static_cast<float>(energy);
    if (energy < static_cast<double>(count) * kMinPatchEnergyPerPixel) {
        return -1.0f;
    }
    const double denom = std::sqrt(static_cast<double>(refEnergy) * energy);
    if (denom <= 1e-6) return -1.0f;
    return clampFloat(static_cast<float>(dot / denom), -1.0f, 1.0f);
}

void refineAgainstReference(
    const std::vector<float>& zeroMeanRef,
    float refEnergy,
    bool refValid,
    int halfW,
    int halfH,
    const std::vector<float>& img,
    const std::vector<float>& gxImg,
    const std::vector<float>& gyImg,
    int w,
    int h,
    float& ioX,
    float& ioY,
    float m00,
    float m01,
    float m10,
    float m11,
    float& ioZncc) noexcept {
    if (!refValid || refEnergy <= 1e-5f) return;
    const float anchorX = ioX;
    const float anchorY = ioY;
    const std::size_t count = zeroMeanRef.size();
    float curX = ioX;
    float curY = ioY;
    float curEnergy = 0.0f;
    float bestZncc = evalWarpedZncc(zeroMeanRef, refEnergy, refValid, halfW, halfH, img, w, h, curX, curY, m00, m01, m10, m11, curEnergy);
    if (bestZncc < 0.45f) return;

    for (int iter = 0; iter < 5; ++iter) {
        double sumC = 0.0;
        double sumSqC = 0.0;
        double gxx = 0.0, gxy = 0.0, gyy = 0.0;
        double sumCGx = 0.0, sumCGy = 0.0;
        double sumRGx = 0.0, sumRGy = 0.0;
        double sumGx = 0.0, sumGy = 0.0;

        // First accumulate moments
        std::size_t idx = 0;
        for (int dy = -halfH; dy <= halfH; ++dy) {
            for (int dx = -halfW; dx <= halfW; ++dx) {
                const float sx = curX + m00 * static_cast<float>(dx) + m01 * static_cast<float>(dy);
                const float sy = curY + m10 * static_cast<float>(dx) + m11 * static_cast<float>(dy);
                const SampleGrad sg = sampleBilinearWithGrad(img, gxImg, gyImg, w, h, sx, sy);
                sumC += sg.val;
                sumSqC += static_cast<double>(sg.val) * sg.val;
                gxx += static_cast<double>(sg.gx) * sg.gx;
                gxy += static_cast<double>(sg.gx) * sg.gy;
                gyy += static_cast<double>(sg.gy) * sg.gy;
                sumCGx += static_cast<double>(sg.val) * sg.gx;
                sumCGy += static_cast<double>(sg.val) * sg.gy;
                sumRGx += static_cast<double>(zeroMeanRef[idx]) * sg.gx;
                sumRGy += static_cast<double>(zeroMeanRef[idx]) * sg.gy;
                sumGx += sg.gx;
                sumGy += sg.gy;
                ++idx;
            }
        }

        const double meanC = sumC / static_cast<double>(count);
        const double energyC = sumSqC - sumC * meanC;
        if (energyC < static_cast<double>(count) * kMinPatchEnergyPerPixel) break;
        const double gain = std::sqrt(energyC / static_cast<double>(refEnergy));
        const double det = gxx * gyy - gxy * gxy;
        if (det <= 1e-4) break;

        // Residual = (I_c - meanC) - gain * refZeroMean -> move cur by dp = G^-1 * sum(grad_c * (-residual))
        const double bx = gain * sumRGx - (sumCGx - meanC * sumGx);
        const double by = gain * sumRGy - (sumCGy - meanC * sumGy);
        const double invDet = 1.0 / det;
        const float stepX = static_cast<float>((gyy * bx - gxy * by) * invDet);
        const float stepY = static_cast<float>((gxx * by - gxy * bx) * invDet);
        if (!std::isfinite(stepX) || !std::isfinite(stepY)) break;

        const float mag = std::hypot(stepX, stepY);
        if (mag < 0.005f) break;
        const float clamped = mag > 1.5f ? (1.5f / mag) : 1.0f;
        const float candX = clampFloat(curX + stepX * clamped, 0.0f, static_cast<float>(w - 1));
        const float candY = clampFloat(curY + stepY * clamped, 0.0f, static_cast<float>(h - 1));
        if (std::hypot(candX - anchorX, candY - anchorY) > 2.5f) break;

        float candEnergy = 0.0f;
        const float candZncc = evalWarpedZncc(zeroMeanRef, refEnergy, refValid, halfW, halfH, img, w, h, candX, candY, m00, m01, m10, m11, candEnergy);
        if (candZncc > bestZncc + 1e-5f) {
            curX = candX;
            curY = candY;
            bestZncc = candZncc;
        } else {
            break;
        }
    }

    ioX = curX;
    ioY = curY;
    ioZncc = bestZncc;
}

} // namespace

bool MotionTrackerSession::setReferenceFrame(const std::uint8_t* luma, int stride) noexcept {
    if (!buildPyramid(luma, stride, prevPyr_)) {
        return false;
    }

    const auto& base = prevPyr_[0];
    const int count = (mode_ == TrackerMode::TwoPoint) ? 2 : 1;
    for (int i = 0; i < count; ++i) {
        auto& pt = points_[static_cast<std::size_t>(i)];
        pt.currX = clampFloat(pt.initNormX * static_cast<float>(workW_) - 0.5f, 0.0f, static_cast<float>(workW_ - 1));
        pt.currY = clampFloat(pt.initNormY * static_cast<float>(workH_) - 0.5f, 0.0f, static_cast<float>(workH_ - 1));
        pt.velX = 0.0f;
        pt.velY = 0.0f;
        extractReferencePatch(
            base.pixels, base.width, base.height,
            pt.currX, pt.currY, pt.boxHalfW, pt.boxHalfH,
            pt.initialPatch.zeroMean, pt.initialPatch.energy, pt.initialPatch.texture, pt.initialPatch.valid);
        pt.softPatch.zeroMean = pt.initialPatch.zeroMean;
        pt.softPatch.energy = pt.initialPatch.energy;
        pt.softPatch.texture = pt.initialPatch.texture;
        pt.softPatch.valid = pt.initialPatch.valid;
        pt.confidence = pt.initialPatch.valid ? 1.0f : 0.0f;
    }

    refreshInitialAnchorTransform();
    lastScale_ = 1.0f;
    lastRotDeg_ = 0.0f;
    hasReference_ = true;
    return true;
}

bool MotionTrackerSession::resetPoint(int pointIndex, float normX, float normY, const std::uint8_t* luma, int stride) noexcept {
    if (!valid_ || pointIndex < 0 || pointIndex > 1) return false;
    if (pointIndex == 1 && mode_ != TrackerMode::TwoPoint) return false;

    if (luma != nullptr) {
        if (!buildPyramid(luma, stride, prevPyr_)) {
            return false;
        }
        hasReference_ = true;
    } else if (!hasReference_) {
        return false;
    }

    auto& pt = points_[static_cast<std::size_t>(pointIndex)];
    pt.initNormX = clampFloat(normX, 0.0f, 1.0f);
    pt.initNormY = clampFloat(normY, 0.0f, 1.0f);
    pt.currX = clampFloat(pt.initNormX * static_cast<float>(workW_) - 0.5f, 0.0f, static_cast<float>(workW_ - 1));
    pt.currY = clampFloat(pt.initNormY * static_cast<float>(workH_) - 0.5f, 0.0f, static_cast<float>(workH_ - 1));
    pt.velX = 0.0f;
    pt.velY = 0.0f;

    const auto& base = prevPyr_[0];
    extractReferencePatch(
        base.pixels, base.width, base.height,
        pt.currX, pt.currY, pt.boxHalfW, pt.boxHalfH,
        pt.initialPatch.zeroMean, pt.initialPatch.energy, pt.initialPatch.texture, pt.initialPatch.valid);
    pt.softPatch.zeroMean = pt.initialPatch.zeroMean;
    pt.softPatch.energy = pt.initialPatch.energy;
    pt.softPatch.texture = pt.initialPatch.texture;
    pt.softPatch.valid = pt.initialPatch.valid;
    pt.confidence = pt.initialPatch.valid ? 1.0f : 0.0f;

    if (mode_ == TrackerMode::TwoPoint) {
        // Re-anchor 2-point baseline using current live positions so scale/rotation continues smoothly.
        const auto& a = points_[0];
        const auto& b = points_[1];
        const float axPx = ((a.currX + 0.5f) / static_cast<float>(workW_)) * static_cast<float>(srcW_);
        const float ayPx = ((a.currY + 0.5f) / static_cast<float>(workH_)) * static_cast<float>(srcH_);
        const float bxPx = ((b.currX + 0.5f) / static_cast<float>(workW_)) * static_cast<float>(srcW_);
        const float byPx = ((b.currY + 0.5f) / static_cast<float>(workH_)) * static_cast<float>(srcH_);
        initVecX_ = bxPx - axPx;
        initVecY_ = byPx - ayPx;
        initDistPx_ = std::max(std::hypot(initVecX_, initVecY_), 1e-4f);
        initAngleRad_ = std::atan2(initVecY_, initVecX_);
    }

    return true;
}

bool MotionTrackerSession::trackSinglePoint(PointState& pt, float predScale, float predCos, float predSin) noexcept {
    const float prevX = pt.currX;
    const float prevY = pt.currY;

    if (!pt.initialPatch.valid) {
        pt.confidence = 0.0f;
        return false;
    }

    const float guessX = clampFloat(prevX + clampFloat(pt.velX, -static_cast<float>(pt.searchHalfW), static_cast<float>(pt.searchHalfW)), 0.0f, static_cast<float>(workW_ - 1));
    const float guessY = clampFloat(prevY + clampFloat(pt.velY, -static_cast<float>(pt.searchHalfH), static_cast<float>(pt.searchHalfH)), 0.0f, static_cast<float>(workH_ - 1));

    const LkResult fwd = trackPyramidalLk(prevPyr_, currPyr_, prevX, prevY, guessX, guessY, pt.boxHalfW, pt.boxHalfH, scratchPatch_);
    LkResult bwd{prevX, prevY, false};
    if (fwd.ok) {
        bwd = trackPyramidalLk(currPyr_, prevPyr_, fwd.x, fwd.y, prevX, prevY, pt.boxHalfW, pt.boxHalfH, scratchPatch_);
    }

    const float fbErr = (fwd.ok && bwd.ok) ? std::hypot(bwd.x - prevX, bwd.y - prevY) : 999.0f;
    float bestX = fwd.x;
    float bestY = fwd.y;

    const auto& base = currPyr_[0];
    const float m00 = predScale * predCos;
    const float m01 = -predScale * predSin;
    const float m10 = predScale * predSin;
    const float m11 = predScale * predCos;

    float curEnergyInit = 0.0f;
    float znccInit = evalWarpedZncc(
        pt.initialPatch.zeroMean, pt.initialPatch.energy, pt.initialPatch.valid,
        pt.boxHalfW, pt.boxHalfH, base.pixels, base.width, base.height,
        bestX, bestY, m00, m01, m10, m11, curEnergyInit);

    // Bounded ZNCC recovery search if LK drifted, lost lock, or FB error was high.
    if (!fwd.ok || fbErr > 2.5f || znccInit < 0.65f) {
        const int searchLvl = (pt.searchHalfW >= 24 && pt.searchHalfH >= 24) ? 2 : 1;
        const auto& sLvl = currPyr_[static_cast<std::size_t>(searchLvl)];
        const float div = static_cast<float>(1 << searchLvl);
        const int srx = std::max(2, static_cast<int>(std::ceil(static_cast<float>(pt.searchHalfW) / div)));
        const int sry = std::max(2, static_cast<int>(std::ceil(static_cast<float>(pt.searchHalfH) / div)));
        const int prx = std::max(2, static_cast<int>(std::ceil(static_cast<float>(pt.boxHalfW) / div)));
        const int pry = std::max(2, static_cast<int>(std::ceil(static_cast<float>(pt.boxHalfH) / div)));

        // Sample coarse template from initialPatch
        const int refW = 2 * pt.boxHalfW + 1;
        const int coarseSideW = 2 * prx + 1;
        const int coarseSideH = 2 * pry + 1;
        const std::size_t cCount = static_cast<std::size_t>(coarseSideW) * static_cast<std::size_t>(coarseSideH);
        scratchPatch_.resize(cCount);
        double cSum = 0.0;
        std::size_t ci = 0;
        for (int dy = -pry; dy <= pry; ++dy) {
            const int iy = clampInt(pt.boxHalfH + static_cast<int>(std::lround(static_cast<float>(dy) * div)), 0, 2 * pt.boxHalfH);
            for (int dx = -prx; dx <= prx; ++dx) {
                const int ix = clampInt(pt.boxHalfW + static_cast<int>(std::lround(static_cast<float>(dx) * div)), 0, 2 * pt.boxHalfW);
                const float v = pt.initialPatch.zeroMean[static_cast<std::size_t>(iy) * static_cast<std::size_t>(refW) + static_cast<std::size_t>(ix)];
                scratchPatch_[ci++] = v;
                cSum += v;
            }
        }
        const double cMean = cSum / static_cast<double>(cCount);
        double cEnergy = 0.0;
        for (float& v : scratchPatch_) {
            v -= static_cast<float>(cMean);
            cEnergy += static_cast<double>(v) * v;
        }

        if (cEnergy > 1e-3 && sLvl.width > 4 && sLvl.height > 4) {
            const float cPrevX = prevX / div;
            const float cPrevY = prevY / div;
            float bestCoarseScore = -1.0f;
            float bestCoarseX = cPrevX;
            float bestCoarseY = cPrevY;

            for (int oy = -sry; oy <= sry; ++oy) {
                for (int ox = -srx; ox <= srx; ++ox) {
                    const float cx = cPrevX + static_cast<float>(ox);
                    const float cy = cPrevY + static_cast<float>(oy);
                    if (cx < 0.0f || cy < 0.0f || cx > static_cast<float>(sLvl.width - 1) || cy > static_cast<float>(sLvl.height - 1)) continue;
                    double tSum = 0.0;
                    double tSumSq = 0.0;
                    double tDot = 0.0;
                    std::size_t ti = 0;
                    for (int dy = -pry; dy <= pry; ++dy) {
                        for (int dx = -prx; dx <= prx; ++dx) {
                            const float rxp = m00 * static_cast<float>(dx) + m01 * static_cast<float>(dy);
                            const float ryp = m10 * static_cast<float>(dx) + m11 * static_cast<float>(dy);
                            const float val = sampleBilinear(sLvl.pixels, sLvl.width, sLvl.height, cx + rxp, cy + ryp);
                            tSum += val;
                            tSumSq += static_cast<double>(val) * val;
                            tDot += static_cast<double>(val) * scratchPatch_[ti++];
                        }
                    }
                    const double tEnergy = tSumSq - (tSum * tSum) / static_cast<double>(cCount);
                    if (tEnergy < static_cast<double>(cCount) * kMinPatchEnergyPerPixel) continue;
                    const float score = static_cast<float>(tDot / std::sqrt(cEnergy * tEnergy));
                    if (score > bestCoarseScore) {
                        bestCoarseScore = score;
                        bestCoarseX = cx;
                        bestCoarseY = cy;
                    }
                }
            }

            if (bestCoarseScore > 0.45f) {
                const float recGuessX = clampFloat(bestCoarseX * div, 0.0f, static_cast<float>(workW_ - 1));
                const float recGuessY = clampFloat(bestCoarseY * div, 0.0f, static_cast<float>(workH_ - 1));
                const LkResult recFwd = trackPyramidalLk(prevPyr_, currPyr_, prevX, prevY, recGuessX, recGuessY, pt.boxHalfW, pt.boxHalfH, scratchPatch_);
                const float candX = recFwd.ok ? recFwd.x : recGuessX;
                const float candY = recFwd.ok ? recFwd.y : recGuessY;
                float candEnergy = 0.0f;
                const float candZncc = evalWarpedZncc(
                    pt.initialPatch.zeroMean, pt.initialPatch.energy, pt.initialPatch.valid,
                    pt.boxHalfW, pt.boxHalfH, base.pixels, base.width, base.height,
                    candX, candY, m00, m01, m10, m11, candEnergy);
                if (candZncc > znccInit) {
                    bestX = candX;
                    bestY = candY;
                    znccInit = candZncc;
                    curEnergyInit = candEnergy;
                }
            }
        }
    }

    // Refine sub-pixel alignment directly against stored initial reference patch to eliminate drift.
    if (znccInit >= 0.45f) {
        refineAgainstReference(
            pt.initialPatch.zeroMean, pt.initialPatch.energy, pt.initialPatch.valid,
            pt.boxHalfW, pt.boxHalfH, base.pixels, base.gx, base.gy, base.width, base.height,
            bestX, bestY, m00, m01, m10, m11, znccInit);
    }

    // Also evaluate ZNCC against softPatch (unwarped local texture adaptation).
    float curEnergySoft = 0.0f;
    const float znccSoft = evalWarpedZncc(
        pt.softPatch.zeroMean, pt.softPatch.energy, pt.softPatch.valid,
        pt.boxHalfW, pt.boxHalfH, base.pixels, base.width, base.height,
        bestX, bestY, 1.0f, 0.0f, 0.0f, 1.0f, curEnergySoft);

    const float bestZncc = std::max(znccInit, znccSoft);
    const bool inSearchBounds =
        std::abs(bestX - prevX) <= static_cast<float>(pt.searchHalfW) + 1.0f &&
        std::abs(bestY - prevY) <= static_cast<float>(pt.searchHalfH) + 1.0f;

    float conf = 0.0f;
    if (inSearchBounds && bestZncc > kMinZnccForValid) {
        const float znccConf = clampFloat((bestZncc - kMinZnccForValid) / (1.0f - kMinZnccForValid), 0.0f, 1.0f);
        float fbConf = 0.0f;
        if (fwd.ok && bwd.ok) {
            fbConf = clampFloat(1.0f - fbErr / 3.0f, 0.0f, 1.0f);
        } else if (znccInit > 0.85f) {
            // Recovery search re-locked cleanly onto the stored reference template.
            fbConf = 0.75f;
        }
        const float texBoost = clampFloat(pt.initialPatch.texture * 3.0f, 0.0f, 1.0f);
        conf = texBoost * znccConf * (0.35f + 0.65f * fbConf);
    }

    if (!std::isfinite(bestX) || !std::isfinite(bestY) || !std::isfinite(conf)) {
        pt.confidence = 0.0f;
        pt.velX = 0.0f;
        pt.velY = 0.0f;
        return false;
    }

    pt.confidence = clampFloat(conf, 0.0f, 1.0f);
    if (pt.confidence >= 0.45f) {
        pt.velX = bestX - prevX;
        pt.velY = bestY - prevY;
        pt.currX = bestX;
        pt.currY = bestY;

        // Softly adapt reference template ONLY when high confidence (>= 0.88).
        if (pt.confidence >= kAdaptConfidence) {
            constexpr float kAlpha = 0.12f;
            const std::size_t count = pt.softPatch.zeroMean.size();
            double sum = 0.0;
            scratchPatch_.resize(count);
            std::size_t idx = 0;
            for (int dy = -pt.boxHalfH; dy <= pt.boxHalfH; ++dy) {
                for (int dx = -pt.boxHalfW; dx <= pt.boxHalfW; ++dx) {
                    const float val = sampleBilinear(base.pixels, base.width, base.height, bestX + static_cast<float>(dx), bestY + static_cast<float>(dy));
                    scratchPatch_[idx++] = val;
                    sum += val;
                }
            }
            const float mean = static_cast<float>(sum / static_cast<double>(count));
            double energy = 0.0;
            for (std::size_t i = 0; i < count; ++i) {
                const float blended = (1.0f - kAlpha) * pt.softPatch.zeroMean[i] + kAlpha * (scratchPatch_[i] - mean);
                pt.softPatch.zeroMean[i] = blended;
                energy += static_cast<double>(blended) * blended;
            }
            pt.softPatch.energy = static_cast<float>(energy);
        }
        return true;
    }

    pt.velX = 0.0f;
    pt.velY = 0.0f;
    return false;
}

TrackerStepOutput MotionTrackerSession::stepFrame(const std::uint8_t* luma, int stride) noexcept {
    TrackerStepOutput out{};
    if (!valid_ || !hasReference_) {
        return out;
    }

    if (!buildPyramid(luma, stride, currPyr_)) {
        return out;
    }

    const float predAngleRad = lastRotDeg_ * (kPi / 180.0f);
    const float predCos = (mode_ == TrackerMode::TwoPoint) ? std::cos(predAngleRad) : 1.0f;
    const float predSin = (mode_ == TrackerMode::TwoPoint) ? std::sin(predAngleRad) : 0.0f;
    const float predScale = (mode_ == TrackerMode::TwoPoint) ? lastScale_ : 1.0f;

    const bool okA = trackSinglePoint(points_[0], predScale, predCos, predSin);
    bool okB = true;
    if (mode_ == TrackerMode::TwoPoint) {
        okB = trackSinglePoint(points_[1], predScale, predCos, predSin);
    }

    const auto toNormX = [this](float wx) noexcept {
        return clampFloat((wx + 0.5f) / static_cast<float>(workW_), 0.0f, 1.0f);
    };
    const auto toNormY = [this](float wy) noexcept {
        return clampFloat((wy + 0.5f) / static_cast<float>(workH_), 0.0f, 1.0f);
    };

    out.ax = toNormX(points_[0].currX);
    out.ay = toNormY(points_[0].currY);
    out.confA = points_[0].confidence;

    if (mode_ == TrackerMode::TwoPoint) {
        out.bx = toNormX(points_[1].currX);
        out.by = toNormY(points_[1].currY);
        out.confB = points_[1].confidence;

        // Aspect-ratio corrected scale & unwrapped rotation in source pixel coordinates.
        const float dxPx = (out.bx - out.ax) * static_cast<float>(srcW_);
        const float dyPx = (out.by - out.ay) * static_cast<float>(srcH_);
        const float distPx = std::hypot(dxPx, dyPx);
        const float newScale = (initDistPx_ > 1e-4f) ? (distPx / initDistPx_) : 1.0f;

        const float angleRad = std::atan2(dyPx, dxPx);
        const float rawDeltaDeg = (angleRad - initAngleRad_) * (180.0f / kPi);
        const float wrappedDiff = std::remainder(rawDeltaDeg - lastRotDeg_, 360.0f);
        const float unwrappedDeg = lastRotDeg_ + wrappedDiff;

        if (okA && okB && std::isfinite(newScale) && std::isfinite(unwrappedDeg)) {
            // Re-refine once with updated scale/rotation if rotation or scale shifted noticeably.
            if (std::abs(newScale - predScale) > 0.008f || std::abs(unwrappedDeg - lastRotDeg_) > 0.4f) {
                const float rRad = unwrappedDeg * (kPi / 180.0f);
                const float cR = std::cos(rRad);
                const float sR = std::sin(rRad);
                const float m00 = newScale * cR;
                const float m01 = -newScale * sR;
                const float m10 = newScale * sR;
                const float m11 = newScale * cR;
                const auto& base = currPyr_[0];
                float zA = out.confA;
                float zB = out.confB;
                refineAgainstReference(
                    points_[0].initialPatch.zeroMean, points_[0].initialPatch.energy, points_[0].initialPatch.valid,
                    points_[0].boxHalfW, points_[0].boxHalfH, base.pixels, base.gx, base.gy, base.width, base.height,
                    points_[0].currX, points_[0].currY, m00, m01, m10, m11, zA);
                refineAgainstReference(
                    points_[1].initialPatch.zeroMean, points_[1].initialPatch.energy, points_[1].initialPatch.valid,
                    points_[1].boxHalfW, points_[1].boxHalfH, base.pixels, base.gx, base.gy, base.width, base.height,
                    points_[1].currX, points_[1].currY, m00, m01, m10, m11, zB);
                out.ax = toNormX(points_[0].currX);
                out.ay = toNormY(points_[0].currY);
                out.bx = toNormX(points_[1].currX);
                out.by = toNormY(points_[1].currY);

                const float rdx = (out.bx - out.ax) * static_cast<float>(srcW_);
                const float rdy = (out.by - out.ay) * static_cast<float>(srcH_);
                lastScale_ = std::hypot(rdx, rdy) / initDistPx_;
                const float rRaw = (std::atan2(rdy, rdx) - initAngleRad_) * (180.0f / kPi);
                lastRotDeg_ = lastRotDeg_ + std::remainder(rRaw - lastRotDeg_, 360.0f);
            } else {
                lastScale_ = newScale;
                lastRotDeg_ = unwrappedDeg;
            }
        }
        out.scale = lastScale_;
        out.rotDeg = lastRotDeg_;
        out.valid = okA && okB;
    } else {
        out.bx = out.ax;
        out.by = out.ay;
        out.confB = out.confA;
        out.scale = 1.0f;
        out.rotDeg = 0.0f;
        out.valid = okA;
    }

    // Only swap prevPyr_ when current frame has valid texture; preserve last valid frame across blackout/occlusion.
    bool anyTexture = false;
    const auto& cBase = currPyr_[0];
    double mean = 0.0;
    const std::size_t step = std::max<std::size_t>(1, cBase.pixels.size() / 1024);
    std::size_t sampled = 0;
    for (std::size_t i = 0; i < cBase.pixels.size(); i += step) {
        mean += cBase.pixels[i];
        ++sampled;
    }
    if (sampled > 0) {
        mean /= static_cast<double>(sampled);
        double var = 0.0;
        for (std::size_t i = 0; i < cBase.pixels.size(); i += step) {
            const double d = cBase.pixels[i] - mean;
            var += d * d;
        }
        anyTexture = (var / static_cast<double>(sampled)) > 2.0;
    }
    if (anyTexture) {
        std::swap(prevPyr_, currPyr_);
    }

    return out;
}

void interpolateOcclusionGaps(std::vector<TrackSample>& samples, float minConfidence) noexcept {
    const std::size_t n = samples.size();
    if (n < 2) return;

    const auto isOk = [minConfidence](const TrackSample& s) noexcept {
        return s.valid && s.confA >= minConfidence && s.confB >= minConfidence;
    };

    std::size_t firstValid = n;
    for (std::size_t i = 0; i < n; ++i) {
        if (isOk(samples[i])) {
            firstValid = i;
            break;
        }
    }
    if (firstValid == n) return;

    for (std::size_t i = 0; i < firstValid; ++i) {
        samples[i].ax = samples[firstValid].ax;
        samples[i].ay = samples[firstValid].ay;
        samples[i].bx = samples[firstValid].bx;
        samples[i].by = samples[firstValid].by;
        samples[i].scale = samples[firstValid].scale;
        samples[i].rotDeg = samples[firstValid].rotDeg;
    }

    std::size_t prev = firstValid;
    for (std::size_t i = firstValid + 1; i < n; ++i) {
        if (!isOk(samples[i])) continue;
        if (i > prev + 1) {
            const float span = static_cast<float>(i - prev);
            for (std::size_t j = prev + 1; j < i; ++j) {
                const float t = static_cast<float>(j - prev) / span;
                samples[j].ax = samples[prev].ax + (samples[i].ax - samples[prev].ax) * t;
                samples[j].ay = samples[prev].ay + (samples[i].ay - samples[prev].ay) * t;
                samples[j].bx = samples[prev].bx + (samples[i].bx - samples[prev].bx) * t;
                samples[j].by = samples[prev].by + (samples[i].by - samples[prev].by) * t;
                samples[j].scale = samples[prev].scale + (samples[i].scale - samples[prev].scale) * t;
                samples[j].rotDeg = samples[prev].rotDeg + (samples[i].rotDeg - samples[prev].rotDeg) * t;
            }
        }
        prev = i;
    }

    for (std::size_t i = prev + 1; i < n; ++i) {
        samples[i].ax = samples[prev].ax;
        samples[i].ay = samples[prev].ay;
        samples[i].bx = samples[prev].bx;
        samples[i].by = samples[prev].by;
        samples[i].scale = samples[prev].scale;
        samples[i].rotDeg = samples[prev].rotDeg;
    }
}

void smoothTrackSamples(std::vector<TrackSample>& samples, int taps) noexcept {
    const std::size_t n = samples.size();
    if (n < 3) return;
    std::vector<TrackSample> copy = samples;

    if (taps >= 5 && n >= 5) {
        // 5-tap Savitzky-Golay quadratic/cubic filter: [-3, 12, 17, 12, -3] / 35
        constexpr float w[5] = {-3.0f / 35.0f, 12.0f / 35.0f, 17.0f / 35.0f, 12.0f / 35.0f, -3.0f / 35.0f};
        for (std::size_t i = 1; i < n - 1; ++i) {
            if (i == 1 || i == n - 2) {
                samples[i].ax = 0.25f * copy[i - 1].ax + 0.5f * copy[i].ax + 0.25f * copy[i + 1].ax;
                samples[i].ay = 0.25f * copy[i - 1].ay + 0.5f * copy[i].ay + 0.25f * copy[i + 1].ay;
                samples[i].bx = 0.25f * copy[i - 1].bx + 0.5f * copy[i].bx + 0.25f * copy[i + 1].bx;
                samples[i].by = 0.25f * copy[i - 1].by + 0.5f * copy[i].by + 0.25f * copy[i + 1].by;
                samples[i].scale = 0.25f * copy[i - 1].scale + 0.5f * copy[i].scale + 0.25f * copy[i + 1].scale;
                samples[i].rotDeg = 0.25f * copy[i - 1].rotDeg + 0.5f * copy[i].rotDeg + 0.25f * copy[i + 1].rotDeg;
                continue;
            }
            float ax = 0.0f, ay = 0.0f, bx = 0.0f, by = 0.0f, sc = 0.0f, rt = 0.0f;
            for (int k = -2; k <= 2; ++k) {
                const auto& s = copy[i + static_cast<std::size_t>(k)];
                const float wk = w[k + 2];
                ax += wk * s.ax;
                ay += wk * s.ay;
                bx += wk * s.bx;
                by += wk * s.by;
                sc += wk * s.scale;
                rt += wk * s.rotDeg;
            }
            samples[i].ax = ax;
            samples[i].ay = ay;
            samples[i].bx = bx;
            samples[i].by = by;
            samples[i].scale = sc;
            samples[i].rotDeg = rt;
        }
    } else {
        for (std::size_t i = 1; i < n - 1; ++i) {
            samples[i].ax = 0.25f * copy[i - 1].ax + 0.5f * copy[i].ax + 0.25f * copy[i + 1].ax;
            samples[i].ay = 0.25f * copy[i - 1].ay + 0.5f * copy[i].ay + 0.25f * copy[i + 1].ay;
            samples[i].bx = 0.25f * copy[i - 1].bx + 0.5f * copy[i].bx + 0.25f * copy[i + 1].bx;
            samples[i].by = 0.25f * copy[i - 1].by + 0.5f * copy[i].by + 0.25f * copy[i + 1].by;
            samples[i].scale = 0.25f * copy[i - 1].scale + 0.5f * copy[i].scale + 0.25f * copy[i + 1].scale;
            samples[i].rotDeg = 0.25f * copy[i - 1].rotDeg + 0.5f * copy[i].rotDeg + 0.25f * copy[i + 1].rotDeg;
        }
    }
}

} // namespace am::track
