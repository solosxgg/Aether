#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace am {
namespace twitch {

struct Controles {
    double speed = 5.0;
    double amount = 100.0;
    double amountAntes = 100.0;
    bool blurOn = false;
    bool colorOn = false;
    bool lightOn = false;
    bool scaleOn = false;
    bool slideOn = false;
    bool timeOn = false;
    double easeIn = 1.0;
    double easeOut = 1.0;
    int borda = 1;                   // 1 Clamp, 2 Mirror, 3 Tile, 4 None
    bool soTwitch = false;
    int seed = 0;
    double randomizeMinimum = 0.0;
    double randomizeMinimumAntes = 0.0;

    double blurAmount = 50.0;
    double blurTwitches = 1.0;
    double blurTint[3] = {1.0, 1.0, 1.0};
    double blurHoldout = 0.0;
    double holdoutSharpness = 1.0;
    double blurBoost = 100.0;
    double blurOpacity = 0.0;
    int blurTransferMode = 2;        // 1 None, 2 Normal, 3 Screen, 4 Add, 5 Multiply, 6 Overlay
    double blurAspect = 0.0;
    bool lensBlur = false;
    int blurSeed = 0;

    double colorAmount = 50.0;
    double colorTwitches = 1.0;
    double colorize[3] = {1.0, 162.0 / 255.0, 0.0}; // #ffffa200
    double colorRandomize = 0.0;
    int colorSeed = 0;

    double lightAmount = 50.0;
    double lightTwitches = 1.0;
    int lightBehaviour = 1;          // 1 Brighten, 2 Darken, 3 Random
    int lightSeed = 0;

    double scaleAmount = 50.0;
    double scaleAmountAntes = 50.0;
    double scaleTwitches = 1.0;
    double scaleOrigin[2] = {0.5, 0.5};
    double scaleOriginRandomize = 0.0;
    double scaleMotionBlur = 0.0;
    int scaleSeed = 0;

    double slideAmount = 50.0;
    double slideAmountAntes = 50.0;
    double slideTwitches = 1.0;
    double slideDirection = 0.0;
    double slideSpread = 1.0;
    double slideTendency = 0.0;
    double slideRgbSplit = 0.0;
    double slideMotionBlur = 100.0;
    int slideSeed = 0;

    double timeAmount = 50.0;
    double timeTwitches = 1.0;
    int timeDirection = 1;           // 1 Random, 2 Forward, 3 Backward
    int timeSeed = 0;
};

struct Par {
    double d[51] = {};
    int seed = 0;
    int colorSeed = 0;
    int blurSeed = 0;
    int lightSeed = 0;
    int timeSeed = 0;
    int slideSeed = 0;
    int scaleSeed = 0;
    int borda = 1;
    int blurTransferModeMapped = 0;  // 0, 1, 3, 5, 7, 4
    int lightBehaviour = 1;
    int timeDirection = 1;
    bool soTwitch = false;
    bool ligaBlur = false;
    bool ligaColor = false;
    bool ligaLight = false;
    bool ligaScale = false;
    bool ligaSlide = false;
    bool ligaTime = false;
    bool lensBlur = false;
};

struct Estado {
    double d[47] = {};
    int tempo = 0;
    int borda = 1;
    int modo = 1;
    bool algum = false;
    bool slide = false;
    bool rgbSplit = false;
    bool blur = false;
    bool scale = false;
    bool time = false;
    bool light = false;
    bool color = false;
    bool slideMotionBlur = false;
    bool scaleMotionBlur = false;
};

struct Rand {
    uint64_t s = 0;
    void srand(int seed);
    void pular(uint64_t n);
    int rand();
};

struct RotatedBounds {
    double scale = 1.0;
    double fwdX = 0.0;
    double fwdY = 0.0;
    double revX = 0.0;
    double revY = 0.0;
    int w = 1;
    int h = 1;
};

Par BuildPar(const Controles& c, int w, int h);
int Sorteio(int seed, int step);
Estado EvalFrame(const Par& par, double frame, double fps, double w, double h);
RotatedBounds ComputeRotatedBounds(double dx, int w, int h, double dy, double len);

#ifdef __ANDROID__

struct Host {
    bool (*loadAsset)(const char* relPath, std::string& out, void* ctx) = nullptr;
    uint32_t (*linkProgram)(const char* vertSrc, const char* fragSrc, const char* label, void* ctx) = nullptr;
    uint32_t vao = 0;
    void* ctx = nullptr;
};

struct PooledTarget {
    int w = 0;
    int h = 0;
    int lastUsedFrame = 0;
    uint32_t tex = 0;
    uint32_t fbo = 0;
    int fmtTier = 0; // 0 = RGBA32F, 1 = RGBA16F, 2 = RGBA8
};

struct State {
    static constexpr int kShaderCount = 13;
    bool progsAttempted[kShaderCount] = {};
    uint32_t progs[kShaderCount] = {};
    bool comumAttempted = false;
    std::string comumGlsl;
    bool zoomComumAttempted = false;
    std::string zoomComumGlsl;
    std::vector<PooledTarget> pool;
    int frameSeq = 0;
    int maxFmtTier = 0; // monotonically degrades 0->1->2 if FBO incomplete
};

void DestroyState(State& state, bool purgePrograms);

// Resolves a time-offset source texture (for the Time operator) given a relative frame offset.
using ResolveTimeTexFn = uint32_t (*)(int frameDelta, void* ctx);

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
    bool* outModified);

#endif // __ANDROID__

} // namespace twitch
} // namespace am
