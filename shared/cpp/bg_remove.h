#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <list>
#include <mutex>
#include <string>
#include <tuple>
#include <unordered_map>
#include <vector>

namespace bgremove {

using ModelInferFn = bool (*)(const std::string& path, const uint8_t* rgb, int width, int height,
                              int* outW, int* outH, std::vector<float>* outAlpha);

struct MatteParams {
    float solidFill = 0.70f;
    float threshold = 0.42f;
    float edgeShift = 0.5f;
    float edgeFeather = 1.2f;
    float temporalSmooth = 0.55f;
    float edgeClean = 0.45f;
    bool invert = false;
    bool showMask = false;
};

struct ObjectParams {
    int shape = 0;
    float x = 0.50f;
    float y = 0.50f;
    float width = 0.18f;
    float height = 0.18f;
    float rotationDeg = 0.0f;
    float feather = 0.25f;
    int quality = 1;
    bool previewMask = false;
    std::string path;
};

inline std::mutex& PathMutex() {
    static std::mutex m;
    return m;
}

inline std::string& AssetRootStorage() {
    static std::string s;
    return s;
}

inline std::string& OptionalAssetRootStorage() {
    static std::string s;
    return s;
}

inline void SetAssetRoot(const std::string& dir) {
    std::lock_guard<std::mutex> lock(PathMutex());
    AssetRootStorage() = dir;
    while (!AssetRootStorage().empty() && AssetRootStorage().back() == '/') {
        AssetRootStorage().pop_back();
    }
}

inline void SetOptionalAssetRoot(const std::string& dir) {
    std::lock_guard<std::mutex> lock(PathMutex());
    OptionalAssetRootStorage() = dir;
    while (!OptionalAssetRootStorage().empty() && OptionalAssetRootStorage().back() == '/') {
        OptionalAssetRootStorage().pop_back();
    }
}

inline bool FileReadable(const std::string& path) {
    if (path.empty()) return false;
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    std::fclose(f);
    return true;
}

inline std::string ResolveBgModelPath() {
    std::string assetRoot, optRoot;
    {
        std::lock_guard<std::mutex> lock(PathMutex());
        assetRoot = AssetRootStorage();
        optRoot = OptionalAssetRootStorage();
    }
    const std::string candidates[4] = {
        optRoot.empty() ? std::string() : (optRoot + "/../absent_bg.abg"),
        optRoot.empty() ? std::string() : (optRoot + "/absent_bg.abg"),
        assetRoot.empty() ? std::string() : (assetRoot + "/absent_bg.abg"),
        assetRoot.empty() ? std::string() : (assetRoot + "/../absent_bg.abg")
    };
    for (const std::string& c : candidates) {
        if (FileReadable(c)) return c;
    }
    return {};
}

inline ModelInferFn& RegisteredModelInfer() {
    static ModelInferFn fn = nullptr;
    return fn;
}

inline void RegisterModelInfer(ModelInferFn fn) {
    RegisteredModelInfer() = fn;
}

namespace detail {

inline float Smoothstep(float edge0, float edge1, float x) {
    const float span = edge1 - edge0;
    if (std::fabs(span) < 1e-6f) return x >= edge1 ? 1.0f : 0.0f;
    const float t = std::clamp((x - edge0) / span, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

inline float SampleBilinear(const float* src, int w, int h, float sx, float sy) {
    sx = std::clamp(sx, 0.0f, static_cast<float>(w - 1));
    sy = std::clamp(sy, 0.0f, static_cast<float>(h - 1));
    const int x0 = static_cast<int>(sx);
    const int y0 = static_cast<int>(sy);
    const int x1 = std::min(x0 + 1, w - 1);
    const int y1 = std::min(y0 + 1, h - 1);
    const float fx = sx - static_cast<float>(x0);
    const float fy = sy - static_cast<float>(y0);
    const float top = src[static_cast<size_t>(y0) * w + x0] * (1.0f - fx) + src[static_cast<size_t>(y0) * w + x1] * fx;
    const float bot = src[static_cast<size_t>(y1) * w + x0] * (1.0f - fx) + src[static_cast<size_t>(y1) * w + x1] * fx;
    return top * (1.0f - fy) + bot * fy;
}

inline void BoxMean(const float* src, int w, int h, int r, std::vector<float>& out) {
    const size_t n = static_cast<size_t>(w) * h;
    out.resize(n);
    if (r <= 0 || w <= 0 || h <= 0) {
        if (n > 0) std::copy(src, src + n, out.data());
        return;
    }
    std::vector<float> tmp(n);
    const double inv = 1.0 / static_cast<double>(2 * r + 1);
    for (int y = 0; y < h; ++y) {
        const float* row = src + static_cast<size_t>(y) * w;
        float* dst = tmp.data() + static_cast<size_t>(y) * w;
        double sum = 0.0;
        for (int k = -r; k <= r; ++k) sum += row[std::clamp(k, 0, w - 1)];
        for (int x = 0; x < w; ++x) {
            dst[x] = static_cast<float>(sum * inv);
            sum += static_cast<double>(row[std::min(x + r + 1, w - 1)]) - row[std::max(x - r, 0)];
        }
    }
    for (int x = 0; x < w; ++x) {
        double sum = 0.0;
        for (int k = -r; k <= r; ++k) sum += tmp[static_cast<size_t>(std::clamp(k, 0, h - 1)) * w + x];
        for (int y = 0; y < h; ++y) {
            out[static_cast<size_t>(y) * w + x] = static_cast<float>(sum * inv);
            sum += static_cast<double>(tmp[static_cast<size_t>(std::min(y + r + 1, h - 1)) * w + x]) -
                   tmp[static_cast<size_t>(std::max(y - r, 0)) * w + x];
        }
    }
}

inline void Morph1D(const float* src, float* dst, int len, int step, int r, bool dilate, std::deque<int>& dq) {
    dq.clear();
    const int total = len + 2 * r;
    for (int i = 0; i < total; ++i) {
        const int idx = std::clamp(i - r, 0, len - 1);
        const float val = src[static_cast<size_t>(idx) * step];
        while (!dq.empty()) {
            const int backIdx = std::clamp(dq.back() - r, 0, len - 1);
            const float backVal = src[static_cast<size_t>(backIdx) * step];
            if (dilate ? (backVal <= val) : (backVal >= val)) dq.pop_back();
            else break;
        }
        dq.push_back(i);
        const int winMin = i - 2 * r;
        if (dq.front() < winMin) dq.pop_front();
        if (i >= 2 * r) {
            const int outPos = i - 2 * r;
            const int frontIdx = std::clamp(dq.front() - r, 0, len - 1);
            dst[static_cast<size_t>(outPos) * step] = src[static_cast<size_t>(frontIdx) * step];
        }
    }
}

inline void MorphFilter(const std::vector<float>& src, int w, int h, int r, bool dilate, std::vector<float>& out) {
    const size_t n = static_cast<size_t>(w) * h;
    out.resize(n);
    if (r <= 0 || w <= 0 || h <= 0) {
        if (n > 0) std::copy(src.begin(), src.end(), out.begin());
        return;
    }
    std::vector<float> tmp(n);
    std::deque<int> dq;
    for (int y = 0; y < h; ++y) {
        Morph1D(src.data() + static_cast<size_t>(y) * w, tmp.data() + static_cast<size_t>(y) * w, w, 1, r, dilate, dq);
    }
    for (int x = 0; x < w; ++x) {
        Morph1D(tmp.data() + x, out.data() + x, h, w, r, dilate, dq);
    }
}

inline void MorphClose(const std::vector<float>& src, int w, int h, int r, std::vector<float>& out) {
    std::vector<float> dilated;
    MorphFilter(src, w, h, r, true, dilated);
    MorphFilter(dilated, w, h, r, false, out);
}

inline void CleanComponents(std::vector<float>& alpha, int w, int h) {
    const size_t n = static_cast<size_t>(w) * h;
    if (n == 0) return;
    const int reach = std::max(2, static_cast<int>(std::lround(8.0 * std::max(w, h) / 1024.0)));
    const int inner = std::max(1, reach / 2);
    const size_t small = std::max<size_t>(16, static_cast<size_t>(n * 0.0003));
    constexpr float Ceil = 0.12f;
    constexpr float Core = 0.60f;
    constexpr float Faint = 0.30f;
    std::vector<int> label(n, -1);
    std::vector<int> queue(n);
    std::vector<uint8_t> alive(n, 0);
    int found = 0;
    for (size_t seed = 0; seed < n; ++seed) {
        if (alpha[seed] < Ceil || label[seed] >= 0) continue;
        size_t head = 0, tail = 0, area = 0, core = 0;
        float peak = 0.0f;
        queue[tail++] = static_cast<int>(seed);
        label[seed] = 0;
        while (head < tail) {
            const int at = queue[head++];
            ++area;
            if (alpha[at] >= Core) ++core;
            peak = std::max(peak, alpha[at]);
            const int x = at % w;
            const int y = at / w;
            const int next[4] = {
                x > 0 ? at - 1 : -1,
                x + 1 < w ? at + 1 : -1,
                y > 0 ? at - w : -1,
                y + 1 < h ? at + w : -1
            };
            for (int to : next) {
                if (to >= 0 && label[to] < 0 && alpha[to] >= Ceil) {
                    label[to] = 0;
                    queue[tail++] = to;
                }
            }
        }
        const bool keep = core >= small || (peak >= Faint && area >= small * 8);
        if (keep) ++found;
        for (size_t i = 0; i < tail; ++i) alive[queue[i]] = keep ? 1 : 2;
    }
    if (found == 0) return;
    const uint8_t far = static_cast<uint8_t>(std::min(255, reach + 1));
    std::vector<uint8_t> dist(n, far), grown(n, far);
    for (size_t i = 0; i < n; ++i) {
        if (alive[i] == 1) dist[i] = 0;
    }
    for (int y = 0; y < h; ++y) {
        const size_t row = static_cast<size_t>(y) * w;
        for (int x = 0; x < w; ++x) {
            uint8_t best = far;
            const int lo = std::max(0, x - reach), hi = std::min(w - 1, x + reach);
            for (int k = lo; k <= hi; ++k) {
                if (dist[row + k] == 0) best = std::min(best, static_cast<uint8_t>(std::abs(k - x)));
            }
            grown[row + x] = best;
        }
    }
    for (int x = 0; x < w; ++x) {
        for (int y = 0; y < h; ++y) {
            uint8_t best = far;
            const int lo = std::max(0, y - reach), hi = std::min(h - 1, y + reach);
            for (int k = lo; k <= hi; ++k) {
                const uint8_t d = grown[static_cast<size_t>(k) * w + x];
                if (d < far) best = std::min(best, std::max(d, static_cast<uint8_t>(std::abs(k - y))));
            }
            dist[static_cast<size_t>(y) * w + x] = best;
        }
    }
    for (size_t i = 0; i < n; ++i) {
        if (alive[i] == 2) {
            alpha[i] = 0.0f;
        } else if (alpha[i] < Ceil) {
            if (dist[i] >= reach) alpha[i] = 0.0f;
            else if (dist[i] > inner) {
                const float t = static_cast<float>(reach - dist[i]) / static_cast<float>(reach - inner);
                alpha[i] *= t * t * (3.0f - 2.0f * t);
            }
        }
    }
}

inline void FillEnclosedHoles(std::vector<float>& alpha, const std::vector<float>& closed,
                              int w, int h, float threshold, float solidFill) {
    if (solidFill <= 0.01f || w < 3 || h < 3) return;
    const size_t n = static_cast<size_t>(w) * h;
    const float bgCutoff = std::clamp(threshold * 0.68f, 0.08f, 0.34f);
    std::vector<uint8_t> outside(n, 0);
    std::vector<int> queue;
    queue.reserve(n / 4);
    auto seedIfBg = [&](int idx) {
        if (!outside[idx] && alpha[idx] < bgCutoff && closed[idx] < bgCutoff * 1.25f) {
            outside[idx] = 1;
            queue.push_back(idx);
        }
    };
    for (int x = 0; x < w; ++x) {
        seedIfBg(x);
        seedIfBg((h - 1) * w + x);
    }
    for (int y = 1; y < h - 1; ++y) {
        seedIfBg(y * w);
        seedIfBg(y * w + (w - 1));
    }
    size_t head = 0;
    while (head < queue.size()) {
        const int at = queue[head++];
        const int x = at % w;
        const int y = at / w;
        const int next[4] = {
            x > 0 ? at - 1 : -1,
            x + 1 < w ? at + 1 : -1,
            y > 0 ? at - w : -1,
            y + 1 < h ? at + w : -1
        };
        for (int to : next) {
            if (to >= 0 && !outside[to] && alpha[to] < bgCutoff && closed[to] < bgCutoff * 1.25f) {
                outside[to] = 1;
                queue.push_back(to);
            }
        }
    }
    if (queue.empty()) return;
    const float fillTarget = std::clamp(0.75f + 0.25f * solidFill, 0.75f, 1.0f);
    for (size_t i = 0; i < n; ++i) {
        if (!outside[i] && alpha[i] < fillTarget) {
            alpha[i] = alpha[i] + (fillTarget - alpha[i]) * std::clamp(solidFill * 1.15f, 0.0f, 1.0f);
        }
    }
}

inline void ProtectUpperHeadwear(std::vector<float>& alpha, int w, int h, float threshold, float solidFill) {
    if (solidFill <= 0.05f || w < 8 || h < 8) return;
    const float coreCut = std::max(0.55f, threshold);
    int minX = w, minY = h, maxX = -1, maxY = -1;
    int coreCount = 0;
    for (int y = 0; y < h; ++y) {
        const size_t row = static_cast<size_t>(y) * w;
        for (int x = 0; x < w; ++x) {
            if (alpha[row + x] >= coreCut) {
                minX = std::min(minX, x);
                maxX = std::max(maxX, x);
                minY = std::min(minY, y);
                maxY = std::max(maxY, y);
                ++coreCount;
            }
        }
    }
    if (coreCount < 16 || maxX <= minX || maxY <= minY) return;
    const int coreW = maxX - minX + 1;
    const int coreH = maxY - minY + 1;
    const int yTop = std::max(0, minY - static_cast<int>(0.18f * coreH));
    const int yBot = std::min(h - 1, minY + static_cast<int>(0.36f * coreH));
    const int xLeft = std::max(0, minX - static_cast<int>(0.08f * coreW));
    const int xRight = std::min(w - 1, maxX + static_cast<int>(0.08f * coreW));
    const int supportReach = std::clamp(coreH / 8, 4, 28);
    const float minSupportProb = std::max(0.14f, threshold * 0.42f);

    std::vector<uint8_t> supported(static_cast<size_t>(w) * h, 0);
    for (int x = xLeft; x <= xRight; ++x) {
        int lastStrongY = -1;
        for (int y = std::min(h - 1, yBot + supportReach); y >= yTop; --y) {
            const float a = alpha[static_cast<size_t>(y) * w + x];
            if (a >= coreCut) {
                lastStrongY = y;
                supported[static_cast<size_t>(y) * w + x] = 1;
            } else if (lastStrongY >= 0 && (lastStrongY - y) <= supportReach && a >= minSupportProb) {
                supported[static_cast<size_t>(y) * w + x] = 1;
                lastStrongY = y;
            }
        }
    }
    const float boost = std::clamp(0.75f + 0.25f * solidFill, 0.75f, 1.0f);
    for (int y = yTop; y <= yBot; ++y) {
        for (int x = xLeft; x <= xRight; ++x) {
            const size_t idx = static_cast<size_t>(y) * w + x;
            if (alpha[idx] < minSupportProb) continue;
            bool ok = supported[idx] != 0;
            if (!ok) {
                for (int dx = -2; dx <= 2 && !ok; ++dx) {
                    const int nx = std::clamp(x + dx, xLeft, xRight);
                    if (supported[static_cast<size_t>(y) * w + nx]) ok = true;
                }
            }
            if (ok && alpha[idx] < boost) {
                alpha[idx] = alpha[idx] + (boost - alpha[idx]) * (0.70f * solidFill);
            }
        }
    }
}

inline void GuidedFilterBand(const std::vector<float>& guide, std::vector<float>& alpha,
                             const std::vector<uint8_t>& band, int w, int h, float threshold) {
    const size_t n = static_cast<size_t>(w) * h;
    std::vector<float> ip(n), ii(n), mi, mp, mip, mii, aMean, bMean;
    for (size_t i = 0; i < n; ++i) {
        ip[i] = guide[i] * alpha[i];
        ii[i] = guide[i] * guide[i];
    }
    const int r = std::clamp(static_cast<int>(std::lround(3.0 * std::max(w, h) / 320.0)), 2, 5);
    BoxMean(guide.data(), w, h, r, mi);
    BoxMean(alpha.data(), w, h, r, mp);
    BoxMean(ip.data(), w, h, r, mip);
    BoxMean(ii.data(), w, h, r, mii);
    for (size_t i = 0; i < n; ++i) {
        const float varI = mii[i] - mi[i] * mi[i];
        const float covIP = mip[i] - mi[i] * mp[i];
        const float a = covIP / (varI + 0.002f);
        const float b = mp[i] - a * mi[i];
        ip[i] = a;
        ii[i] = b;
    }
    BoxMean(ip.data(), w, h, r, aMean);
    BoxMean(ii.data(), w, h, r, bMean);
    for (size_t i = 0; i < n; ++i) {
        if (band[i]) {
            const float g = std::clamp(aMean[i] * guide[i] + bMean[i], 0.0f, 1.0f);
            alpha[i] = alpha[i] * 0.20f + g * 0.80f;
        } else {
            alpha[i] = alpha[i] >= threshold ? 1.0f : 0.0f;
        }
    }
}

struct TemporalEntry {
    double lastTimeMs = 0.0;
    std::vector<float> prevLuma;
    std::vector<float> prevAlpha;
};

using TemporalKey = std::tuple<int64_t, int, int, int>;

struct TemporalKeyHash {
    size_t operator()(const TemporalKey& k) const noexcept {
        size_t h = static_cast<size_t>(std::get<0>(k));
        h = h * 1315423911u + static_cast<size_t>(std::get<1>(k) + 17);
        h = h * 2654435761u + static_cast<size_t>(std::get<2>(k));
        h = h * 2246822519u + static_cast<size_t>(std::get<3>(k));
        return h;
    }
};

class TemporalMatteCache {
public:
    void stabilize(int64_t layerId, int effectIndex, int w, int h, double timeMs,
                   float temporalSmooth, const std::vector<float>& currLuma,
                   std::vector<float>& currAlpha) {
        if (layerId == 0 || w <= 0 || h <= 0) return;
        const size_t n = static_cast<size_t>(w) * h;
        if (currLuma.size() != n || currAlpha.size() != n) return;
        std::lock_guard<std::mutex> lock(mutex_);
        const TemporalKey key{layerId, effectIndex, w, h};
        auto it = map_.find(key);
        if (it != map_.end()) {
            order_.splice(order_.begin(), order_, it->second.second);
            TemporalEntry& entry = it->second.first;
            if (std::isfinite(timeMs) && std::isfinite(entry.lastTimeMs) &&
                std::fabs(timeMs - entry.lastTimeMs) <= 85.0 &&
                entry.prevLuma.size() == n && entry.prevAlpha.size() == n &&
                temporalSmooth > 0.001f) {
                const float smooth = std::clamp(temporalSmooth, 0.0f, 1.0f);
                for (size_t i = 0; i < n; ++i) {
                    const float diff = std::fabs(currLuma[i] - entry.prevLuma[i]);
                    float motionW = std::clamp((0.14f - diff) / (0.14f - 0.025f), 0.0f, 1.0f);
                    motionW *= motionW;
                    float wBlend = smooth * 0.75f * motionW;
                    if (entry.prevAlpha[i] > 0.85f && currAlpha[i] > 0.25f && diff < 0.09f) {
                        wBlend = std::max(wBlend, smooth * 0.82f);
                    }
                    currAlpha[i] = currAlpha[i] * (1.0f - wBlend) + entry.prevAlpha[i] * wBlend;
                }
            }
            entry.lastTimeMs = timeMs;
            entry.prevLuma = currLuma;
            entry.prevAlpha = currAlpha;
            return;
        }
        if (order_.size() >= kMaxEntries) {
            const TemporalKey victim = order_.back();
            order_.pop_back();
            map_.erase(victim);
        }
        order_.push_front(key);
        map_.emplace(key, std::make_pair(TemporalEntry{timeMs, currLuma, currAlpha}, order_.begin()));
    }

private:
    static constexpr size_t kMaxEntries = 32;
    std::mutex mutex_;
    std::list<TemporalKey> order_;
    std::unordered_map<TemporalKey, std::pair<TemporalEntry, std::list<TemporalKey>::iterator>, TemporalKeyHash> map_;
};

inline TemporalMatteCache& GlobalTemporalCache() {
    static TemporalMatteCache cache;
    return cache;
}

inline void FallbackSaliencyMatte(const uint8_t* rgba, int fullW, int fullH, int strideBytes,
                                  int nw, int nh, std::vector<float>& outAlpha) {
    const size_t n = static_cast<size_t>(nw) * nh;
    outAlpha.assign(n, 0.0f);
    std::vector<float> rImg(n), gImg(n), bImg(n);
    for (int y = 0; y < nh; ++y) {
        const int sy = std::clamp(static_cast<int>((y + 0.5f) * fullH / nh), 0, fullH - 1);
        const uint8_t* row = rgba + static_cast<size_t>(sy) * strideBytes;
        for (int x = 0; x < nw; ++x) {
            const int sx = std::clamp(static_cast<int>((x + 0.5f) * fullW / nw), 0, fullW - 1);
            const size_t idx = static_cast<size_t>(y) * nw + x;
            rImg[idx] = row[sx * 4 + 0] / 255.0f;
            gImg[idx] = row[sx * 4 + 1] / 255.0f;
            bImg[idx] = row[sx * 4 + 2] / 255.0f;
        }
    }
    double mr = 0.0, mg = 0.0, mb = 0.0;
    size_t bCount = 0;
    const int marginX = std::max(2, nw / 14);
    const int marginY = std::max(2, nh / 14);
    for (int y = 0; y < nh; ++y) {
        for (int x = 0; x < nw; ++x) {
            if (x < marginX || x >= nw - marginX || y < marginY || y >= nh - marginY) {
                const size_t idx = static_cast<size_t>(y) * nw + x;
                mr += rImg[idx];
                mg += gImg[idx];
                mb += bImg[idx];
                ++bCount;
            }
        }
    }
    if (bCount == 0) return;
    const float bgR = static_cast<float>(mr / bCount);
    const float bgG = static_cast<float>(mg / bCount);
    const float bgB = static_cast<float>(mb / bCount);
    double varSum = 0.0;
    for (int y = 0; y < nh; ++y) {
        for (int x = 0; x < nw; ++x) {
            if (x < marginX || x >= nw - marginX || y < marginY || y >= nh - marginY) {
                const size_t idx = static_cast<size_t>(y) * nw + x;
                const float dr = rImg[idx] - bgR, dg = gImg[idx] - bgG, db = bImg[idx] - bgB;
                varSum += dr * dr + dg * dg + db * db;
            }
        }
    }
    const float bgStd = std::clamp(std::sqrt(static_cast<float>(varSum / bCount)), 0.04f, 0.30f);
    for (int y = 0; y < nh; ++y) {
        const float cy = (y + 0.5f) / nh - 0.5f;
        for (int x = 0; x < nw; ++x) {
            const float cx = (x + 0.5f) / nw - 0.5f;
            const size_t idx = static_cast<size_t>(y) * nw + x;
            const float dr = rImg[idx] - bgR, dg = gImg[idx] - bgG, db = bImg[idx] - bgB;
            const float d = std::sqrt(dr * dr + dg * dg + db * db) / bgStd;
            const float center = std::exp(-(cx * cx * 3.2f + cy * cy * 2.4f));
            outAlpha[idx] = Smoothstep(0.65f, 2.35f, d * (0.65f + 0.70f * center));
        }
    }
}

inline void DecontaminateEdges(uint8_t* rgba, int w, int h, int strideBytes,
                               const std::vector<float>& fullAlpha, float edgeClean) {
    if (edgeClean <= 0.01f) return;
    std::vector<uint8_t> copy(static_cast<size_t>(w) * h * 4);
    for (int y = 0; y < h; ++y) {
        std::memcpy(copy.data() + static_cast<size_t>(y) * w * 4, rgba + static_cast<size_t>(y) * strideBytes, static_cast<size_t>(w) * 4);
    }
    for (int y = 0; y < h; ++y) {
        uint8_t* row = rgba + static_cast<size_t>(y) * strideBytes;
        for (int x = 0; x < w; ++x) {
            const size_t idx = static_cast<size_t>(y) * w + x;
            const float a = fullAlpha[idx];
            if (a <= 0.02f || a >= 0.96f) continue;
            float sumR = 0.0f, sumG = 0.0f, sumB = 0.0f, sumW = 0.0f;
            for (int dy = -3; dy <= 3; dy += 2) {
                const int ny = std::clamp(y + dy, 0, h - 1);
                for (int dx = -3; dx <= 3; dx += 2) {
                    const int nx = std::clamp(x + dx, 0, w - 1);
                    const size_t nIdx = static_cast<size_t>(ny) * w + nx;
                    const float na = fullAlpha[nIdx];
                    if (na >= 0.94f) {
                        const float distW = 1.0f / static_cast<float>(1 + dx * dx + dy * dy);
                        sumR += copy[nIdx * 4 + 0] * distW;
                        sumG += copy[nIdx * 4 + 1] * distW;
                        sumB += copy[nIdx * 4 + 2] * distW;
                        sumW += distW;
                    }
                }
            }
            if (sumW > 0.0f) {
                const float fgR = sumR / sumW;
                const float fgG = sumG / sumW;
                const float fgB = sumB / sumW;
                const float mix = std::clamp(edgeClean * (1.0f - a) * 1.15f, 0.0f, 0.95f);
                row[x * 4 + 0] = static_cast<uint8_t>(std::clamp(std::lround(row[x * 4 + 0] * (1.0f - mix) + fgR * mix), 0L, 255L));
                row[x * 4 + 1] = static_cast<uint8_t>(std::clamp(std::lround(row[x * 4 + 1] * (1.0f - mix) + fgG * mix), 0L, 255L));
                row[x * 4 + 2] = static_cast<uint8_t>(std::clamp(std::lround(row[x * 4 + 2] * (1.0f - mix) + fgB * mix), 0L, 255L));
            }
        }
    }
}

}

inline void PostProcessLowMatte(std::vector<float>& low, const std::vector<float>& gray,
                                int nw, int nh, const MatteParams& params,
                                int64_t layerId = 0, int effectIndex = 0, double timeMs = 0.0) {
    const size_t n = static_cast<size_t>(nw) * nh;
    if (n == 0 || low.size() != n || gray.size() != n) return;
    detail::CleanComponents(low, nw, nh);
    const int closeR = std::clamp(static_cast<int>(std::lround(1.0f + params.solidFill * 4.5f)), 1, 6);
    std::vector<float> closed;
    detail::MorphClose(low, nw, nh, closeR, closed);
    const float bridgeFloor = params.threshold * 0.55f;
    for (size_t i = 0; i < n; ++i) {
        if (closed[i] > bridgeFloor && closed[i] > low[i]) {
            low[i] = low[i] + params.solidFill * 0.85f * (closed[i] - low[i]);
        }
    }
    detail::FillEnclosedHoles(low, closed, nw, nh, params.threshold, params.solidFill);
    detail::ProtectUpperHeadwear(low, nw, nh, params.threshold, params.solidFill);

    std::vector<uint8_t> contour(n, 0);
    const float contourLow = std::clamp(params.threshold * 0.72f, 0.05f, 0.85f);
    const float contourHigh = std::clamp(params.threshold + 0.14f, contourLow + 0.05f, 0.98f);
    for (int y = 0; y < nh; ++y) {
        const size_t row = static_cast<size_t>(y) * nw;
        for (int x = 0; x < nw; ++x) {
            const float v = low[row + x];
            if (v >= contourLow && v <= contourHigh) {
                contour[row + x] = 1;
                continue;
            }
            const bool fg = v >= params.threshold;
            bool diff = false;
            if (x > 0 && ((low[row + x - 1] >= params.threshold) != fg)) diff = true;
            else if (x + 1 < nw && ((low[row + x + 1] >= params.threshold) != fg)) diff = true;
            else if (y > 0 && ((low[row - nw + x] >= params.threshold) != fg)) diff = true;
            else if (y + 1 < nh && ((low[row + nw + x] >= params.threshold) != fg)) diff = true;
            if (diff) contour[row + x] = 1;
        }
    }
    const int bandR = std::clamp(static_cast<int>(std::lround(2.0 * std::max(nw, nh) / 320.0)), 2, 4);
    std::vector<uint8_t> band(n, 0);
    std::vector<uint8_t> bandTmp(n, 0);
    for (int y = 0; y < nh; ++y) {
        const size_t row = static_cast<size_t>(y) * nw;
        for (int x = 0; x < nw; ++x) {
            uint8_t hit = 0;
            const int lo = std::max(0, x - bandR), hi = std::min(nw - 1, x + bandR);
            for (int k = lo; k <= hi; ++k) {
                if (contour[row + k]) { hit = 1; break; }
            }
            bandTmp[row + x] = hit;
        }
    }
    for (int x = 0; x < nw; ++x) {
        for (int y = 0; y < nh; ++y) {
            uint8_t hit = 0;
            const int lo = std::max(0, y - bandR), hi = std::min(nh - 1, y + bandR);
            for (int k = lo; k <= hi; ++k) {
                if (bandTmp[static_cast<size_t>(k) * nw + x]) { hit = 1; break; }
            }
            band[static_cast<size_t>(y) * nw + x] = hit;
        }
    }

    const float halfCurve = std::max(0.05f, 0.22f * (1.0f - 0.68f * params.solidFill));
    const float loEdge = std::clamp(params.threshold - halfCurve, 0.01f, 0.90f);
    const float hiEdge = std::clamp(params.threshold + halfCurve * (1.0f - 0.35f * params.solidFill), loEdge + 0.03f, 0.99f);
    for (size_t i = 0; i < n; ++i) {
        if (band[i]) {
            low[i] = detail::Smoothstep(loEdge, hiEdge, low[i]);
        } else {
            if (low[i] >= params.threshold) {
                const float pushed = detail::Smoothstep(params.threshold * 0.72f, params.threshold * 1.05f, low[i]);
                low[i] = std::max(pushed, 0.85f + 0.15f * params.solidFill);
                if (low[i] >= 0.92f) low[i] = 1.0f;
            } else if (low[i] <= params.threshold * 0.70f) {
                low[i] = 0.0f;
            } else {
                low[i] = detail::Smoothstep(loEdge, hiEdge, low[i]);
            }
        }
    }
    detail::GuidedFilterBand(gray, low, band, nw, nh, params.threshold);
    if (layerId != 0 && params.temporalSmooth > 0.001f) {
        detail::GlobalTemporalCache().stabilize(layerId, effectIndex, nw, nh, timeMs, params.temporalSmooth, gray, low);
    }
}

inline void ApplyMatteToRgba(uint8_t* rgba, int fullW, int fullH, int strideBytes,
                             const std::vector<float>& lowAlpha, int nw, int nh,
                             const MatteParams& params) {
    const size_t fullN = static_cast<size_t>(fullW) * fullH;
    std::vector<float> fullAlpha(fullN);
    for (int y = 0; y < fullH; ++y) {
        const float sy = (y + 0.5f) * static_cast<float>(nh) / static_cast<float>(fullH) - 0.5f;
        for (int x = 0; x < fullW; ++x) {
            const float sx = (x + 0.5f) * static_cast<float>(nw) / static_cast<float>(fullW) - 0.5f;
            float a = detail::SampleBilinear(lowAlpha.data(), nw, nh, sx, sy);
            if (a <= 0.02f) a = 0.0f;
            else if (a >= 0.985f) a = 1.0f;
            fullAlpha[static_cast<size_t>(y) * fullW + x] = a;
        }
    }
    if (std::fabs(params.edgeShift) > 0.05f) {
        const float absShift = std::clamp(std::fabs(params.edgeShift), 0.0f, 8.0f);
        const int rLo = static_cast<int>(std::floor(absShift));
        const int rHi = static_cast<int>(std::ceil(absShift));
        const float frac = absShift - static_cast<float>(rLo);
        const bool dilate = params.edgeShift > 0.0f;
        std::vector<float> loBuf, hiBuf;
        if (rLo > 0) detail::MorphFilter(fullAlpha, fullW, fullH, rLo, dilate, loBuf);
        else loBuf = fullAlpha;
        if (rHi > rLo) {
            detail::MorphFilter(fullAlpha, fullW, fullH, rHi, dilate, hiBuf);
            for (size_t i = 0; i < fullN; ++i) {
                fullAlpha[i] = loBuf[i] * (1.0f - frac) + hiBuf[i] * frac;
            }
        } else {
            fullAlpha = std::move(loBuf);
        }
    }
    if (params.edgeFeather > 0.05f) {
        const float f = std::clamp(params.edgeFeather, 0.0f, 12.0f);
        const int r = std::clamp(static_cast<int>(std::lround(f * 0.75f)), 1, 10);
        std::vector<float> b1, b2;
        detail::BoxMean(fullAlpha.data(), fullW, fullH, r, b1);
        detail::BoxMean(b1.data(), fullW, fullH, std::max(1, r / 2), b2);
        const float mix = std::clamp(f / std::max(1.0f, static_cast<float>(r)), 0.0f, 1.0f);
        for (size_t i = 0; i < fullN; ++i) {
            fullAlpha[i] = std::clamp(fullAlpha[i] * (1.0f - mix) + b2[i] * mix, 0.0f, 1.0f);
        }
    }
    if (params.edgeClean > 0.01f && !params.invert) {
        detail::DecontaminateEdges(rgba, fullW, fullH, strideBytes, fullAlpha, params.edgeClean);
    }
    for (int y = 0; y < fullH; ++y) {
        uint8_t* row = rgba + static_cast<size_t>(y) * strideBytes;
        for (int x = 0; x < fullW; ++x) {
            float a = fullAlpha[static_cast<size_t>(y) * fullW + x];
            if (params.invert) a = 1.0f - a;
            if (params.showMask) {
                const float bgTint = (1.0f - a) * 0.65f;
                row[x * 4 + 0] = static_cast<uint8_t>(std::clamp(std::lround(row[x * 4 + 0] * (1.0f - bgTint) + 255.0f * bgTint), 0L, 255L));
                row[x * 4 + 1] = static_cast<uint8_t>(std::clamp(std::lround(row[x * 4 + 1] * (1.0f - bgTint) + 59.0f * bgTint), 0L, 255L));
                row[x * 4 + 2] = static_cast<uint8_t>(std::clamp(std::lround(row[x * 4 + 2] * (1.0f - bgTint) + 48.0f * bgTint), 0L, 255L));
            } else {
                const int oldA = row[x * 4 + 3];
                const int newA = static_cast<int>(std::clamp(std::lround(a * 255.0f), 0L, 255L));
                const int combinedA = oldA == 255 ? newA : (oldA * newA + 127) / 255;
                row[x * 4 + 3] = static_cast<uint8_t>(combinedA);
                if (combinedA == 0) {
                    row[x * 4 + 0] = 0;
                    row[x * 4 + 1] = 0;
                    row[x * 4 + 2] = 0;
                }
            }
        }
    }
}

inline void RunBackgroundRemove(uint8_t* rgba, int fullW, int fullH, int strideBytes,
                                const MatteParams& params, int64_t layerId, int effectIndex, double timeMs) {
    if (!rgba || fullW <= 0 || fullH <= 0) return;
    const std::string modelPath = ResolveBgModelPath();
    ModelInferFn infer = RegisteredModelInfer();
    std::vector<float> low;
    int nw = 0, nh = 0;
    bool usedModel = false;
    if (infer && !modelPath.empty()) {
        std::vector<uint8_t> rgb(static_cast<size_t>(fullW) * fullH * 3);
        for (int y = 0; y < fullH; ++y) {
            const uint8_t* src = rgba + static_cast<size_t>(y) * strideBytes;
            uint8_t* dst = rgb.data() + static_cast<size_t>(y) * fullW * 3;
            for (int x = 0; x < fullW; ++x) {
                dst[x * 3 + 0] = src[x * 4 + 0];
                dst[x * 3 + 1] = src[x * 4 + 1];
                dst[x * 3 + 2] = src[x * 4 + 2];
            }
        }
        usedModel = infer(modelPath, rgb.data(), fullW, fullH, &nw, &nh, &low);
    }
    if (!usedModel || nw <= 0 || nh <= 0 || low.size() != static_cast<size_t>(nw) * nh) {
        const float scale = std::min(1.0f, 320.0f / static_cast<float>(std::max(fullW, fullH)));
        nw = std::max(1, static_cast<int>(std::lround(fullW * scale)));
        nh = std::max(1, static_cast<int>(std::lround(fullH * scale)));
        detail::FallbackSaliencyMatte(rgba, fullW, fullH, strideBytes, nw, nh, low);
    }
    std::vector<float> gray(static_cast<size_t>(nw) * nh);
    for (int y = 0; y < nh; ++y) {
        const int sy = std::clamp(static_cast<int>((y + 0.5f) * fullH / nh), 0, fullH - 1);
        const uint8_t* src = rgba + static_cast<size_t>(sy) * strideBytes;
        for (int x = 0; x < nw; ++x) {
            const int sx = std::clamp(static_cast<int>((x + 0.5f) * fullW / nw), 0, fullW - 1);
            gray[static_cast<size_t>(y) * nw + x] =
                (src[sx * 4 + 0] * 0.299f + src[sx * 4 + 1] * 0.587f + src[sx * 4 + 2] * 0.114f) / 255.0f;
        }
    }
    PostProcessLowMatte(low, gray, nw, nh, params, layerId, effectIndex, timeMs);
    ApplyMatteToRgba(rgba, fullW, fullH, strideBytes, low, nw, nh, params);
}

namespace inpaint_detail {

struct Pt2 {
    float x = 0.0f;
    float y = 0.0f;
};

inline void ParseBrushStrokes(const std::string& pathStr, int w, int h,
                              std::vector<std::vector<Pt2>>& strokes) {
    strokes.clear();
    if (pathStr.empty()) return;
    std::vector<Pt2> current;
    size_t i = 0;
    const size_t len = pathStr.size();
    while (i < len) {
        while (i < len && (pathStr[i] == ' ' || pathStr[i] == '\t' || pathStr[i] == ';')) ++i;
        if (i >= len) break;
        if (pathStr[i] == '|') {
            if (!current.empty()) {
                strokes.push_back(std::move(current));
                current.clear();
            }
            ++i;
            continue;
        }
        char* end1 = nullptr;
        const float u = std::strtof(pathStr.c_str() + i, &end1);
        if (!end1 || end1 == pathStr.c_str() + i) {
            ++i;
            continue;
        }
        i = static_cast<size_t>(end1 - pathStr.c_str());
        while (i < len && (pathStr[i] == ',' || pathStr[i] == ' ')) ++i;
        char* end2 = nullptr;
        const float v = std::strtof(pathStr.c_str() + i, &end2);
        if (!end2 || end2 == pathStr.c_str() + i) break;
        i = static_cast<size_t>(end2 - pathStr.c_str());
        if (std::isfinite(u) && std::isfinite(v)) {
            current.push_back({std::clamp(u, 0.0f, 1.0f) * w, std::clamp(v, 0.0f, 1.0f) * h});
        }
    }
    if (!current.empty()) strokes.push_back(std::move(current));
}

inline float SegmentDistSq(float px, float py, float ax, float ay, float bx, float by) {
    const float dx = bx - ax;
    const float dy = by - ay;
    const float lenSq = dx * dx + dy * dy;
    const float t = lenSq > 1e-6f ? std::clamp(((px - ax) * dx + (py - ay) * dy) / lenSq, 0.0f, 1.0f) : 0.0f;
    const float ex = px - (ax + t * dx);
    const float ey = py - (ay + t * dy);
    return ex * ex + ey * ey;
}

inline float RoundedBoxSdf(float px, float py, float hx, float hy, float r) {
    const float qx = std::fabs(px) - std::max(hx - r, 1.0f);
    const float qy = std::fabs(py) - std::max(hy - r, 1.0f);
    const float out = std::sqrt(std::max(qx, 0.0f) * std::max(qx, 0.0f) + std::max(qy, 0.0f) * std::max(qy, 0.0f));
    const float in = std::min(std::max(qx, qy), 0.0f);
    return out + in - r;
}

inline uint32_t SpatialHash(int x, int y) {
    uint32_t h = static_cast<uint32_t>(x) * 374761393u + static_cast<uint32_t>(y) * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}

struct PyrLevel {
    int w = 0;
    int h = 0;
    std::vector<float> r;
    std::vector<float> g;
    std::vector<float> b;
    std::vector<float> valid;
};

inline void DiffuseLevel(PyrLevel& lvl, int iterations) {
    const int w = lvl.w, h = lvl.h;
    const size_t n = static_cast<size_t>(w) * h;
    std::vector<float> nr = lvl.r, ng = lvl.g, nb = lvl.b;
    static constexpr int dx[8] = {-1, 0, 1, -1, 1, -1, 0, 1};
    static constexpr int dy[8] = {-1, -1, -1, 0, 0, 1, 1, 1};
    static constexpr float sw[8] = {0.707f, 1.0f, 0.707f, 1.0f, 1.0f, 0.707f, 1.0f, 0.707f};
    for (int it = 0; it < iterations; ++it) {
        for (int y = 0; y < h; ++y) {
            const size_t row = static_cast<size_t>(y) * w;
            for (int x = 0; x < w; ++x) {
                const size_t idx = row + x;
                if (lvl.valid[idx] >= 0.99f) continue;
                float sr = 0.0f, sg = 0.0f, sb = 0.0f, sumW = 0.0f;
                const float curR = lvl.r[idx], curG = lvl.g[idx], curB = lvl.b[idx];
                const bool hasCur = (curR + curG + curB) > 0.001f || it > 0;
                for (int k = 0; k < 8; ++k) {
                    const int nx = x + dx[k], ny = y + dy[k];
                    if (nx < 0 || nx >= w || ny < 0 || ny >= h) continue;
                    const size_t nIdx = static_cast<size_t>(ny) * w + nx;
                    if (lvl.valid[nIdx] < 0.01f && it == 0 && !hasCur) continue;
                    float wgt = sw[k] * (0.25f + 0.75f * lvl.valid[nIdx]);
                    if (hasCur) {
                        const float dr = lvl.r[nIdx] - curR;
                        const float dg = lvl.g[nIdx] - curG;
                        const float db = lvl.b[nIdx] - curB;
                        const float colorSim = 1.0f / (1.0f + 12.0f * (dr * dr + dg * dg + db * db));
                        wgt *= (0.45f + 0.55f * colorSim);
                    }
                    sr += lvl.r[nIdx] * wgt;
                    sg += lvl.g[nIdx] * wgt;
                    sb += lvl.b[nIdx] * wgt;
                    sumW += wgt;
                }
                if (sumW > 1e-6f) {
                    nr[idx] = sr / sumW;
                    ng[idx] = sg / sumW;
                    nb[idx] = sb / sumW;
                }
            }
        }
        for (size_t i = 0; i < n; ++i) {
            if (lvl.valid[i] < 0.99f) {
                lvl.r[i] = nr[i];
                lvl.g[i] = ng[i];
                lvl.b[i] = nb[i];
                if (lvl.valid[i] < 0.5f && (nr[i] + ng[i] + nb[i]) > 0.0f) {
                    lvl.valid[i] = std::min(0.65f, lvl.valid[i] + 0.12f);
                }
            }
        }
    }
}

}

inline void RunObjectRemove(uint8_t* rgba, int w, int h, int strideBytes, const ObjectParams& params) {
    if (!rgba || w <= 4 || h <= 4) return;
    std::vector<std::vector<inpaint_detail::Pt2>> strokes;
    float cx = std::clamp(params.x, 0.0f, 1.0f) * w;
    float cy = std::clamp(params.y, 0.0f, 1.0f) * h;
    float hx = std::clamp(params.width, 0.01f, 0.95f) * w * 0.5f;
    float hy = std::clamp(params.height, 0.01f, 0.95f) * h * 0.5f;
    const float rad = params.rotationDeg * 0.01745329252f;
    const float cosA = std::cos(rad), sinA = std::sin(rad);
    const float brushR = std::clamp(params.width * 0.18f * static_cast<float>(std::min(w, h)), 4.0f, 160.0f);

    int bx0 = w, by0 = h, bx1 = 0, by1 = 0;
    if (params.shape == 2) {
        inpaint_detail::ParseBrushStrokes(params.path, w, h, strokes);
        if (strokes.empty()) return;
        for (const auto& s : strokes) {
            for (const auto& p : s) {
                bx0 = std::min(bx0, static_cast<int>(std::floor(p.x - brushR)));
                by0 = std::min(by0, static_cast<int>(std::floor(p.y - brushR)));
                bx1 = std::max(bx1, static_cast<int>(std::ceil(p.x + brushR)));
                by1 = std::max(by1, static_cast<int>(std::ceil(p.y + brushR)));
            }
        }
    } else {
        const float reachX = std::fabs(cosA) * hx + std::fabs(sinA) * hy;
        const float reachY = std::fabs(sinA) * hx + std::fabs(cosA) * hy;
        bx0 = static_cast<int>(std::floor(cx - reachX));
        by0 = static_cast<int>(std::floor(cy - reachY));
        bx1 = static_cast<int>(std::ceil(cx + reachX));
        by1 = static_cast<int>(std::ceil(cy + reachY));
    }

    const int maskW = std::max(1, bx1 - bx0);
    const int maskH = std::max(1, by1 - by0);
    const float fPx = std::max(1.5f, std::clamp(params.feather, 0.0f, 1.0f) * std::max(4.0f, std::min(maskW, maskH) * 0.35f));
    const int pad = std::clamp(std::max(static_cast<int>(std::ceil(fPx)) + 12, std::max(maskW, maskH) / 2), 18, 128);
    const int rx0 = std::max(0, bx0 - pad);
    const int ry0 = std::max(0, by0 - pad);
    const int rx1 = std::min(w, bx1 + pad);
    const int ry1 = std::min(h, by1 + pad);
    const int cw = rx1 - rx0;
    const int ch = ry1 - ry0;
    if (cw <= 4 || ch <= 4) return;

    const size_t cn = static_cast<size_t>(cw) * ch;
    std::vector<float> blend(cn, 0.0f);
    std::vector<uint8_t> hole(cn, 0);
    bool anyHole = false;

    for (int y = 0; y < ch; ++y) {
        const float py = static_cast<float>(ry0 + y) + 0.5f;
        for (int x = 0; x < cw; ++x) {
            const float px = static_cast<float>(rx0 + x) + 0.5f;
            float sdf = 1e6f;
            if (params.shape == 2) {
                float minDistSq = 1e12f;
                for (const auto& s : strokes) {
                    if (s.size() == 1) {
                        const float d2 = (px - s[0].x) * (px - s[0].x) + (py - s[0].y) * (py - s[0].y);
                        minDistSq = std::min(minDistSq, d2);
                    } else {
                        for (size_t k = 1; k < s.size(); ++k) {
                            minDistSq = std::min(minDistSq, inpaint_detail::SegmentDistSq(px, py, s[k - 1].x, s[k - 1].y, s[k].x, s[k].y));
                        }
                    }
                }
                sdf = std::sqrt(minDistSq) - brushR;
            } else {
                const float dx = px - cx;
                const float dy = py - cy;
                const float lx = dx * cosA + dy * sinA;
                const float ly = -dx * sinA + dy * cosA;
                if (params.shape == 0) {
                    const float nx = lx / std::max(hx, 1.0f);
                    const float ny = ly / std::max(hy, 1.0f);
                    const float ell = std::sqrt(nx * nx + ny * ny);
                    sdf = (ell - 1.0f) * std::min(hx, hy);
                } else {
                    const float cornerR = std::min(hx, hy) * 0.22f;
                    sdf = inpaint_detail::RoundedBoxSdf(lx, ly, hx, hy, cornerR);
                }
            }
            const size_t idx = static_cast<size_t>(y) * cw + x;
            const float a = detail::Smoothstep(fPx, -std::min(2.0f, fPx * 0.35f), sdf);
            blend[idx] = a;
            if (sdf <= fPx * 0.35f) {
                hole[idx] = 1;
                anyHole = true;
            }
        }
    }
    if (!anyHole) return;

    std::vector<inpaint_detail::PyrLevel> pyr;
    inpaint_detail::PyrLevel base;
    base.w = cw;
    base.h = ch;
    base.r.resize(cn);
    base.g.resize(cn);
    base.b.resize(cn);
    base.valid.resize(cn);
    for (int y = 0; y < ch; ++y) {
        const uint8_t* src = rgba + static_cast<size_t>(ry0 + y) * strideBytes + static_cast<size_t>(rx0) * 4;
        for (int x = 0; x < cw; ++x) {
            const size_t idx = static_cast<size_t>(y) * cw + x;
            if (hole[idx]) {
                base.r[idx] = 0.0f;
                base.g[idx] = 0.0f;
                base.b[idx] = 0.0f;
                base.valid[idx] = 0.0f;
            } else {
                base.r[idx] = src[x * 4 + 0] / 255.0f;
                base.g[idx] = src[x * 4 + 1] / 255.0f;
                base.b[idx] = src[x * 4 + 2] / 255.0f;
                base.valid[idx] = 1.0f;
            }
        }
    }
    pyr.push_back(std::move(base));

    while (pyr.size() < 6) {
        const auto& prev = pyr.back();
        if (prev.w <= 16 || prev.h <= 16) break;
        bool hasEmpty = false;
        for (float v : prev.valid) {
            if (v < 0.01f) { hasEmpty = true; break; }
        }
        if (!hasEmpty) break;
        inpaint_detail::PyrLevel next;
        next.w = std::max(4, (prev.w + 1) / 2);
        next.h = std::max(4, (prev.h + 1) / 2);
        const size_t nn = static_cast<size_t>(next.w) * next.h;
        next.r.assign(nn, 0.0f);
        next.g.assign(nn, 0.0f);
        next.b.assign(nn, 0.0f);
        next.valid.assign(nn, 0.0f);
        for (int y = 0; y < next.h; ++y) {
            for (int x = 0; x < next.w; ++x) {
                float sr = 0.0f, sg = 0.0f, sb = 0.0f, sw = 0.0f;
                for (int dy = 0; dy < 2; ++dy) {
                    const int sy = std::min(y * 2 + dy, prev.h - 1);
                    for (int dx = 0; dx < 2; ++dx) {
                        const int sx = std::min(x * 2 + dx, prev.w - 1);
                        const size_t sIdx = static_cast<size_t>(sy) * prev.w + sx;
                        const float v = prev.valid[sIdx];
                        if (v > 0.0f) {
                            sr += prev.r[sIdx] * v;
                            sg += prev.g[sIdx] * v;
                            sb += prev.b[sIdx] * v;
                            sw += v;
                        }
                    }
                }
                const size_t dIdx = static_cast<size_t>(y) * next.w + x;
                if (sw > 0.0f) {
                    next.r[dIdx] = sr / sw;
                    next.g[dIdx] = sg / sw;
                    next.b[dIdx] = sb / sw;
                    next.valid[dIdx] = 1.0f;
                }
            }
        }
        pyr.push_back(std::move(next));
    }

    inpaint_detail::DiffuseLevel(pyr.back(), 28);
    for (int level = static_cast<int>(pyr.size()) - 2; level >= 0; --level) {
        const auto& coarse = pyr[level + 1];
        auto& fine = pyr[level];
        for (int y = 0; y < fine.h; ++y) {
            const float sy = (y + 0.5f) * static_cast<float>(coarse.h) / static_cast<float>(fine.h) - 0.5f;
            for (int x = 0; x < fine.w; ++x) {
                const size_t idx = static_cast<size_t>(y) * fine.w + x;
                if (fine.valid[idx] >= 0.99f) continue;
                const float sx = (x + 0.5f) * static_cast<float>(coarse.w) / static_cast<float>(fine.w) - 0.5f;
                fine.r[idx] = detail::SampleBilinear(coarse.r.data(), coarse.w, coarse.h, sx, sy);
                fine.g[idx] = detail::SampleBilinear(coarse.g.data(), coarse.w, coarse.h, sx, sy);
                fine.b[idx] = detail::SampleBilinear(coarse.b.data(), coarse.w, coarse.h, sx, sy);
                fine.valid[idx] = 0.50f;
            }
        }
        inpaint_detail::DiffuseLevel(fine, level == 0 ? 10 : 8);
    }

    auto& filled = pyr[0];
    if (params.quality >= 1) {
        std::vector<float> smoothR, smoothG, smoothB;
        detail::BoxMean(filled.r.data(), cw, ch, 2, smoothR);
        detail::BoxMean(filled.g.data(), cw, ch, 2, smoothG);
        detail::BoxMean(filled.b.data(), cw, ch, 2, smoothB);

        constexpr int kFar = 1 << 20;
        std::vector<int> dist(cn, kFar);
        std::vector<int> nearest(cn, -1);
        for (size_t i = 0; i < cn; ++i) {
            if (!hole[i]) {
                dist[i] = 0;
                nearest[i] = static_cast<int>(i);
            }
        }
        for (int y = 0; y < ch; ++y) {
            for (int x = 0; x < cw; ++x) {
                const size_t idx = static_cast<size_t>(y) * cw + x;
                if (dist[idx] == 0) continue;
                if (x > 0 && dist[idx - 1] + 2 < dist[idx]) {
                    dist[idx] = dist[idx - 1] + 2;
                    nearest[idx] = nearest[idx - 1];
                }
                if (y > 0) {
                    if (dist[idx - cw] + 2 < dist[idx]) {
                        dist[idx] = dist[idx - cw] + 2;
                        nearest[idx] = nearest[idx - cw];
                    }
                    if (x > 0 && dist[idx - cw - 1] + 3 < dist[idx]) {
                        dist[idx] = dist[idx - cw - 1] + 3;
                        nearest[idx] = nearest[idx - cw - 1];
                    }
                    if (x + 1 < cw && dist[idx - cw + 1] + 3 < dist[idx]) {
                        dist[idx] = dist[idx - cw + 1] + 3;
                        nearest[idx] = nearest[idx - cw + 1];
                    }
                }
            }
        }
        for (int y = ch - 1; y >= 0; --y) {
            for (int x = cw - 1; x >= 0; --x) {
                const size_t idx = static_cast<size_t>(y) * cw + x;
                if (dist[idx] == 0) continue;
                if (x + 1 < cw && dist[idx + 1] + 2 < dist[idx]) {
                    dist[idx] = dist[idx + 1] + 2;
                    nearest[idx] = nearest[idx + 1];
                }
                if (y + 1 < ch) {
                    if (dist[idx + cw] + 2 < dist[idx]) {
                        dist[idx] = dist[idx + cw] + 2;
                        nearest[idx] = nearest[idx + cw];
                    }
                    if (x + 1 < cw && dist[idx + cw + 1] + 3 < dist[idx]) {
                        dist[idx] = dist[idx + cw + 1] + 3;
                        nearest[idx] = nearest[idx + cw + 1];
                    }
                    if (x > 0 && dist[idx + cw - 1] + 3 < dist[idx]) {
                        dist[idx] = dist[idx + cw - 1] + 3;
                        nearest[idx] = nearest[idx + cw - 1];
                    }
                }
            }
        }

        double resEnergy = 0.0;
        size_t ringCount = 0;
        for (size_t i = 0; i < cn; ++i) {
            if (!hole[i]) {
                const float dr = filled.r[i] - smoothR[i];
                const float dg = filled.g[i] - smoothG[i];
                const float db = filled.b[i] - smoothB[i];
                resEnergy += dr * dr + dg * dg + db * db;
                ++ringCount;
            }
        }
        const float ringSigma = ringCount > 0 ? std::clamp(std::sqrt(static_cast<float>(resEnergy / (3 * ringCount))), 0.004f, 0.08f) : 0.01f;

        for (int y = 0; y < ch; ++y) {
            for (int x = 0; x < cw; ++x) {
                const size_t idx = static_cast<size_t>(y) * cw + x;
                if (!hole[idx] || nearest[idx] < 0) continue;
                const int sx = nearest[idx] % cw;
                const int sy = nearest[idx] / cw;
                const int rx = std::clamp(2 * sx - x, 0, cw - 1);
                const int ry = std::clamp(2 * sy - y, 0, ch - 1);
                size_t sampleIdx = static_cast<size_t>(ry) * cw + rx;
                if (hole[sampleIdx]) sampleIdx = static_cast<size_t>(nearest[idx]);
                const float resR = filled.r[sampleIdx] - smoothR[sampleIdx];
                const float resG = filled.g[sampleIdx] - smoothG[sampleIdx];
                const float resB = filled.b[sampleIdx] - smoothB[sampleIdx];
                const uint32_t hVal = inpaint_detail::SpatialHash(rx0 + x, ry0 + y);
                const float grain = ((static_cast<float>(hVal & 1023u) / 1023.0f) - 0.5f) * ringSigma * 1.4f;
                filled.r[idx] = std::clamp(filled.r[idx] + resR * 0.72f + grain, 0.0f, 1.0f);
                filled.g[idx] = std::clamp(filled.g[idx] + resG * 0.72f + grain, 0.0f, 1.0f);
                filled.b[idx] = std::clamp(filled.b[idx] + resB * 0.72f + grain, 0.0f, 1.0f);
            }
        }
    }

    for (int y = 0; y < ch; ++y) {
        uint8_t* dst = rgba + static_cast<size_t>(ry0 + y) * strideBytes + static_cast<size_t>(rx0) * 4;
        for (int x = 0; x < cw; ++x) {
            const size_t idx = static_cast<size_t>(y) * cw + x;
            const float a = blend[idx];
            if (a <= 0.004f) continue;
            float outR = (dst[x * 4 + 0] / 255.0f) * (1.0f - a) + filled.r[idx] * a;
            float outG = (dst[x * 4 + 1] / 255.0f) * (1.0f - a) + filled.g[idx] * a;
            float outB = (dst[x * 4 + 2] / 255.0f) * (1.0f - a) + filled.b[idx] * a;
            if (params.previewMask) {
                const float tint = a * 0.42f;
                const float edgeRim = (a > 0.12f && a < 0.70f) ? 0.55f : 0.0f;
                const float m = std::max(tint, edgeRim);
                outR = outR * (1.0f - m) + 1.0f * m;
                outG = outG * (1.0f - m) + 0.23f * m;
                outB = outB * (1.0f - m) + 0.19f * m;
            }
            dst[x * 4 + 0] = static_cast<uint8_t>(std::clamp(std::lround(outR * 255.0f), 0L, 255L));
            dst[x * 4 + 1] = static_cast<uint8_t>(std::clamp(std::lround(outG * 255.0f), 0L, 255L));
            dst[x * 4 + 2] = static_cast<uint8_t>(std::clamp(std::lround(outB * 255.0f), 0L, 255L));
        }
    }
}

}
