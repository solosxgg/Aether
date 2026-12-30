#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace am {
namespace modulation2 {

struct Parametros {
    double omega = 0.95;          // 0.0 .. 1.0
    double phase = 0.15;          // 0.0 .. 1.0
    double distortion = 50.0;     // 0.0 .. 1000.0
    bool lowpass1 = true;
    bool lowpass2 = false;
    bool lowpass3 = false;
    double lowpass4 = 0.05;       // 0.0001 .. 0.05 (< 0.05 enables stage 4)
    int direction = 1;            // 1 Forward, 2 Backward
    int orientation = 1;          // 1 Horizontal, 2 Vertical
    bool invert = false;
    double opacity = 255.0;       // -255.0 .. 255.0
    bool ignoreAlpha = true;
    bool hideWhiteLine = true;
    int colorScheme = 1;          // 1 Grayscale, 2 Grayscale Transparent, 3 RGB, 4 CMY, 5 CMYK, 6 HSV
    bool ch1 = true;
    bool ch2 = true;
    bool ch3 = true;
    bool ch4 = true;

    bool operator==(const Parametros& o) const = default;
};

struct ContasDaModulacao {
    static constexpr int kFatias = 4096;
    static constexpr int kFims = 1002;
    static constexpr int kFimDasFatias = kFatias + 1;
    static constexpr int kPassosOffset = kFimDasFatias + 2 * kFims;
    static constexpr uint64_t kMask54 = (1ULL << 54) - 1ULL;
    static constexpr uint64_t kMaskResto = 0x3FFFFFULL;
    static constexpr uint64_t kMeiaVolta = 1ULL << 53;

    Parametros p{};
    int n = 1;
    double c0 = 0.0;
    double wc = 0.0;
    double m = 0.0;
    double mwc = 0.0;
    double neg = 0.0;
    double d = 0.0;
    bool avesso = false;
    double arco = 0.0;
    double filtros[4] = {};
    uint64_t base = 0;
    double sinalDaCor = 1.0;
    int maxStep = -1;
    std::array<int, kFatias + 1> fatias{};
    std::vector<uint64_t> fimDoDegrau;

    // Precomputed per-level phase increments for CPU & uniform upload
    uint64_t passoZero = 0;
    uint64_t passosPorNivel[3] = {0, 0, 0};
    std::vector<uint64_t> passosCmy;   // 256 (for scheme 4) or 256 (K) for scheme 5
    std::vector<uint64_t> passosCmyk;  // 256 * 256 (for scheme 5)

    static double Coef(double freqParam);
    static uint64_t Fixo(double radians);
    static uint32_t Alto(uint64_t f) { return static_cast<uint32_t>(f >> 22); }
    static uint32_t Baixo(uint64_t f) { return static_cast<uint32_t>(f & kMaskResto); }

    void Init(const Parametros& params, int lineLength);
    double Passo(double val0to255) const;
    uint64_t PassoPorNivel(int canal) const;
    std::vector<uint32_t> BuildGpuTable() const;
};

// Pure C++20 double-precision CPU engine matching MotorDoModulation2 1:1.
// srcRgba & dstRgba are tightly packed RGBA8 buffers of size srcW * srcH * 4.
// Processes region [x0, x0 + cw) x [y0, y0 + ch). Outside the region, srcRgba is copied to dstRgba.
// If bottomUpRows is true, row 0 in memory is visual bottom (matches glReadPixels / kBottomLeft).
bool RenderCpu(
    const uint8_t* srcRgba,
    int srcW,
    int srcH,
    int x0,
    int y0,
    int cw,
    int ch,
    const Parametros& rawParams,
    bool bottomUpRows,
    std::vector<uint8_t>& dstRgba);

// HSV helpers (8-bit integer plugin parity) exposed for verification tests.
void RgbToHsv8(uint8_t r, uint8_t g, uint8_t b, uint8_t& outH, uint8_t& outS, uint8_t& outV);
void HsvToRgb8(uint8_t h, uint8_t s, uint8_t v, uint8_t& outR, uint8_t& outG, uint8_t& outB);

#if defined(__ANDROID__) || defined(AM_GL_TEST)

struct Host {
    bool (*loadAsset)(const char* relPath, std::string& out, void* ctx) = nullptr;
    void* ctx = nullptr;
};

struct State {
    bool computeProbed = false;
    bool computeSupported = false;
    void* fnDispatchCompute = nullptr;
    void* fnBindImageTexture = nullptr;
    void* fnMemoryBarrier = nullptr;
    void* fnBindBufferBase = nullptr;

    bool compSourceAttempted = false;
    std::string compSource;
    uint32_t computeProgs[6] = {};
    bool computeFailed[6] = {};

    uint32_t ssbo = 0;
    bool hasCachedContas = false;
    ContasDaModulacao cachedContas;
    Parametros cachedParams{};
    int cachedN = 0;

    uint32_t computeOutTex = 0;
    int computeOutW = 0;
    int computeOutH = 0;

    uint32_t cpuTex = 0;
    int cpuTexW = 0;
    int cpuTexH = 0;
    uint32_t helperFbo = 0;

    std::vector<uint8_t> cpuInBuf;
    std::vector<uint8_t> cpuOutBuf;
};

// Executes Modulation 2 on srcTex (srcW x srcH, kBottomLeft unpremul) into dstTex (with dstFbo, same size).
// Uses GLES 3.1 compute shader path (linha.comp) if available at runtime, otherwise runs exact
// double-precision RenderCpu fallback automatically so GLES 3.0 / Desktop GL 3.3 always succeed.
bool RenderGl(
    State& st,
    const Host& host,
    uint32_t srcTex,
    uint32_t srcFbo,
    uint32_t dstTex,
    uint32_t dstFbo,
    int baseW,
    int baseH,
    int x0,
    int y0,
    int cw,
    int ch,
    const Parametros& params);

void DestroyState(State& st, bool purgePrograms);

#endif // defined(__ANDROID__) || defined(AM_GL_TEST)

} // namespace modulation2
} // namespace am
