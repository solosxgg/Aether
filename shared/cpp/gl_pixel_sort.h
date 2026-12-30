#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace nova_fx {
namespace pixelsort {

struct Valores {
    int mode = 0;                 // 0=Linear, 1=Radial, 2=Circular
    float sortAngle = 0.0f;       // deg (mode 0)
    float centerX = 0.5f;         // norm (mode 1)
    float centerY = 0.5f;         // norm (mode 1)
    float startAngle = 0.0f;      // deg (mode 1)
    float degreesSorted = 360.0f; // deg (mode 1)
    float innerRadius = 96.0f;    // px @ 1080p ref (mode 1)
    float rayLength = 768.0f;     // px @ 1080p ref (mode 1)
    float varyRadius = 0.1f;      // 0..1 (mode 1)
    float circleCenterX = 0.5f;   // norm (mode 2)
    float circleCenterY = 0.5f;   // norm (mode 2)
    float circleStart = 0.0f;     // deg (mode 2)
    float circleDegrees = 270.0f; // deg (mode 2)
    float varyStart = 0.15f;      // 0..1 (mode 2)
    float circleInnerRadius = 0.0f;
    float thickness = 1056.0f;    // (mode 2)
    float threshold = 0.3f;       // 0..1
    int sortDirection = 1;        // 0=Below Threshold, 1=Above Threshold
    bool reverse = false;
    int sortType = 0;             // 0..9
    float restart = 100.0f;       // 0..1000
    float softenMask = 24.0f;     // 0..1000
    float sortSeed = 0.273f;      // 0..100
    float mixWithSource = 0.0f;   // 0..1
    int opacity = 1;              // 0=All Opaque, 1=Normal, 2=As Premult
};

struct Plano {
    int efeito = 0;
    int largura = 1;
    int altura = 1;
    bool deitada = true;
    bool espelha = false;
    bool avanca = false;
    bool aoContrario = false;
    float inclina = 0.0f;
    float centro[2] = {0.0f, 0.0f};
    float polar[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    float arco[2] = {0.0f, 0.0f};
    bool valid = true;
};

float CalcCelula(float restart, float baseDim);
uint32_t CalcSeed(float sortSeed);
Plano CalcPlano(const Valores& v, int w, int h, float escala);

struct PixelSortFbo {
    unsigned int fbo = 0;
    unsigned int tex = 0;
    int w = 0;
    int h = 0;
    unsigned int internalFmt = 0;
    uint64_t lastUsedSeq = 0;
    bool inUse = false;
};

struct PixelSortState {
    unsigned int progs[8] = {};
    bool progsAttempted = false;
    bool progsOk = false;
    bool failedIntegerTarget = false;
    unsigned int vao = 0;
    std::vector<PixelSortFbo> pool;
    uint64_t frameSeq = 0;
};

using AssetReader = std::function<bool(const std::string& relPath, std::string& outText)>;

bool RunPixelSortPassChain(
    PixelSortState& st,
    unsigned int srcTex,
    unsigned int outFbo,
    int baseW,
    int baseH,
    int x0,
    int y0,
    int cw,
    int ch,
    bool dePe,
    float escala,
    const Valores& vals,
    const AssetReader& readAsset);

void DestroyPixelSortState(PixelSortState& st, bool purgePrograms = true);

}  // namespace pixelsort
}  // namespace nova_fx
