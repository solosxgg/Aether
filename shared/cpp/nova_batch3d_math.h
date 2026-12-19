#pragma once

// Pure C++20 (-fno-exceptions -fno-rtti) math helpers for Batch 3D.
// Currently implements Nova's TextEvo (`assets/textevo/animador.json` /
// `nova.effect.aetextevo`) per-unit expression-selector timing, PRNG,
// skew/rotation matrix math, and unit mapping.

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace nova_fx::textevo {

inline constexpr float kDegToRad = 0.017453292519943295f;

// Matches `sens = parseInt(fx(3))` in `shared/assets/textevo/animador.json`.
enum Direction : int {
    kLeftToRight = 1,
    kRightToLeft = 2,
    kFromCenter = 3,
    kFromEdges = 4,
    kRandom = 5,
    kFromIndex = 6,
};

// Matches `ae-textevo.xml` param #49 (`basedOn`).
enum BasedOn : int {
    kAsInAnimator = 0,
    kCharacters = 1,
    kCharactersExcludingSpaces = 2,
    kWords = 3,
    kLines = 4,
};

// SplitMix64 hash -> uniform float in [0, 1).
// Used for AE's `seedRandom(textIndex + fx(5), true); random(delay * textTotal);`
// in `animador.json` direction mode 5 (Random).
inline float Random01(int64_t seed) noexcept {
    uint64_t z = static_cast<uint64_t>(seed) + 0x9E3779B97F4A7C15ULL;
    z = (z ^ (z >> 30U)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27U)) * 0x94D049BB133111EBULL;
    z = z ^ (z >> 31U);
    return static_cast<float>(z >> 40U) * (1.0f / 16777216.0f);
}

// Computes the frame offset for unit `textIndex1Based` (1..textTotal) matching
// the exact `switch (sens)` expression in `shared/assets/textevo/animador.json`.
// Multiply the returned frame count by `frameDuration` (1.0 / fps) to get seconds.
inline float OffsetFrames(int textIndex1Based,
                          int textTotal,
                          int directionSens,
                          float delayFrames,
                          int fromIndex1Based,
                          int64_t randomSeed) noexcept {
    if (textTotal <= 0) return 0.0f;
    const int idx = std::clamp(textIndex1Based, 1, textTotal);
    const int demi = (textTotal + 1) / 2;  // Math.ceil(textTotal / 2)
    switch (directionSens) {
        case kLeftToRight:
            return static_cast<float>(idx - 1) * delayFrames;
        case kRightToLeft:
            return static_cast<float>(textTotal - idx) * delayFrames;
        case kFromCenter:
            if ((textTotal & 1) != 0) {
                if (idx == demi) return 0.0f;
                if (idx < demi) return static_cast<float>(textTotal - idx - demi + 1) * delayFrames;
                return static_cast<float>(idx - demi) * delayFrames;
            }
            if (idx == demi || idx == demi + 1) return 0.0f;
            if (idx < demi) return static_cast<float>(textTotal - idx - demi) * delayFrames;
            return static_cast<float>(idx - demi - 1) * delayFrames;
        case kFromEdges:
            if (idx <= textTotal / 2) return static_cast<float>(idx - 1) * delayFrames;
            return static_cast<float>(textTotal - idx) * delayFrames;
        case kRandom:
            return Random01(static_cast<int64_t>(idx) + randomSeed) *
                   (delayFrames * static_cast<float>(textTotal));
        case kFromIndex: {
            const int fi = std::clamp(fromIndex1Based, 0, textTotal);
            if (idx == fi) return 0.0f;
            if (idx < fi) return static_cast<float>(fi - idx) * delayFrames;
            return static_cast<float>(idx - fi) * delayFrames;
        }
        default:
            return static_cast<float>(idx - 1) * delayFrames;
    }
}

// Converts an offset in frames into normalized layer time `tChar = tNorm - offsetNorm`.
inline float OffsetTimeNorm(float tNorm, double durationSec, double fps, float offsetFrames) noexcept {
    if (!(durationSec > 1e-6) || !(fps > 1e-3)) return tNorm;
    const double offsetSec = static_cast<double>(offsetFrames) / fps;
    const double tChar = static_cast<double>(tNorm) - offsetSec / durationSec;
    return static_cast<float>(std::clamp(tChar, 0.0, 1.0));
}

// Converts `strength` percentage (0..100, default 100) to animator weight.
inline float StrengthWeight(float strengthPercent) noexcept {
    if (!std::isfinite(strengthPercent)) return 0.0f;
    return std::clamp(strengthPercent * 0.01f, -10.0f, 10.0f);
}

// Maps `ae-textevo.xml` param `basedOn` (0..4) to Aether's `Units()` kind and
// `excludeSpaces` flag (0=chars, 1=words, 2=lines).
inline void ResolveBasedOn(int basedOn, int* outUnitKind, bool* outExcludeSpaces) noexcept {
    switch (basedOn) {
        case kCharactersExcludingSpaces:
            if (outUnitKind) *outUnitKind = 0;
            if (outExcludeSpaces) *outExcludeSpaces = true;
            return;
        case kWords:
            if (outUnitKind) *outUnitKind = 1;
            if (outExcludeSpaces) *outExcludeSpaces = false;
            return;
        case kLines:
            if (outUnitKind) *outUnitKind = 2;
            if (outExcludeSpaces) *outExcludeSpaces = false;
            return;
        case kAsInAnimator:
        case kCharacters:
        default:
            if (outUnitKind) *outUnitKind = 0;
            if (outExcludeSpaces) *outExcludeSpaces = false;
            return;
    }
}

struct Mat2 {
    float m00 = 1.0f, m01 = 0.0f;
    float m10 = 0.0f, m11 = 1.0f;
};

inline Mat2 SkewScaleMatrix(float sx, float sy, float skewDeg, float skewAxisDeg) noexcept {
    const float sk = std::clamp(skewDeg, -85.0f, 85.0f) * kDegToRad;
    if (std::fabs(sk) <= 1e-4f) return {sx, 0.0f, 0.0f, sy};
    const float sa = skewAxisDeg * kDegToRad;
    const float ca = std::cos(sa);
    const float s_a = std::sin(sa);
    const float tsk = std::tan(sk);
    const float k00 = 1.0f - tsk * ca * s_a;
    const float k01 = tsk * ca * ca;
    const float k10 = -tsk * s_a * s_a;
    const float k11 = 1.0f + tsk * ca * s_a;
    return {k00 * sx, k01 * sy, k10 * sx, k11 * sy};
}

struct Mat3 {
    float r00 = 1.0f, r01 = 0.0f, r02 = 0.0f;
    float r10 = 0.0f, r11 = 1.0f, r12 = 0.0f;
    float r20 = 0.0f, r21 = 0.0f, r22 = 1.0f;
};

inline Mat3 EulerXYZ(float rxDeg, float ryDeg, float rzDeg) noexcept {
    const float rx = rxDeg * kDegToRad;
    const float ry = ryDeg * kDegToRad;
    const float rz = rzDeg * kDegToRad;
    const float cx = std::cos(rx), sx = std::sin(rx);
    const float cy = std::cos(ry), sy = std::sin(ry);
    const float cz = std::cos(rz), sz = std::sin(rz);
    return {
        cz * cy - sz * sx * sy, -sz * cx, cz * sy + sz * sx * cy,
        sz * cy + cz * sx * sy,  cz * cx, sz * sy - cz * sx * cy,
        -cx * sy,                sx,      cx * cy,
    };
}

}  // namespace nova_fx::textevo
