#pragma once

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace am {
namespace deepglow2 {

struct Valores {
    int mistura = 1;                 // 1 Screen, 2 Add
    float raio = 1000.0f;            // 0..10000
    float exposicao = 1.0f;          // 0..10
    int modoDoLimiar = 1;            // 1 Chrominance, 2 Luminance
    float limiar = 0.0f;             // 0..100
    float suave = 0.0f;              // 0..100
    float vies = 0.0f;               // -100..100
    bool gamaAuto = true;
    float gama = 100.0f;             // 0..300
    float aspecto = 1.0f;            // 0..2
    bool anguloLigado = false;
    float angulo = 0.0f;             // degrees
    bool aberracaoDoPixel = false;
    int canaisDaAberracao = 2;       // 1 R&G, 2 R&B, 3 G&B
    float distanciaDaAberracao = 1.0f;
    bool aberracaoDoGlow = false;
    float multiplicadores[3] = {80.0f, 100.0f, 120.0f};
    int tint = 1;                    // 1 None, 3 Solid, 4 Duocolor
    int misturaDoTint = 1;           // 1 Multiply, 2 Overlay, 3 Soft Light
    float corDoTint[3] = {1.0f, 1.0f, 1.0f};
    float corDeFora[3] = {1.0f, 1.0f, 1.0f};
    float forcaDoTint = 100.0f;      // 0..100
    int tonemap = 1;                 // 1 None, 3 ACES, 4 Filmic, 5 Hable, 6 Reinhard, 7 Reinhard2, 9 Clamp Chroma
    float misturaDoTonemap = 100.0f; // 0..100
    int qualidade = 3;               // 1..6 presets, 8 Custom (7 maps to 6)
    float resolucao = 75.0f;         // 1..100
    float passos = 0.5f;             // 0.1..5
    int vista = 1;                   // 1 Final Result, 2 Glow Input
    float opacidadeDaFonte = 100.0f; // 0..100
    bool unmult = true;
};

struct Nivel {
    float r = 1.0f;
    float resolucao = 1.0f;
    float fade = 1.0f;
    int passosL = 1;
    int passosA = 1;
    int largura = 1;
    int altura = 1;
    float strideX = 0.0f;
    float strideY = 0.0f;
};

struct Passada {
    float passos = 1.0f;
    float strideX = 0.0f;
    float strideY = 0.0f;
    float fade = 1.0f;
    bool largura = false;
};

struct GradeMenor {
    bool valid = false;
    int mip = 0;
    int largura = 0;
    int altura = 0;
    float sigmaX[3] = {0.0f, 0.0f, 0.0f};
    float sigmaY[3] = {0.0f, 0.0f, 0.0f};
};

struct PreParams {
    float limiar = 0.0f;
    float suave = 0.001f;
    float vies = 0.0f;
    float exposicao = 1.0f;
    float gama = 2.4f;
    bool corrigeGama = true;
    int mistura = 1;
    int vista = 1;
    int modoDoLimiar = 1;
    int modoDaAberracao = 0;
    float aberracaoX = 0.0f;
    float aberracaoY = 0.0f;
};

struct PosParams {
    bool corrigeGama = true;
    float gama = 2.4f;
    int mistura = 1;
    float exposicao = 1.0f;
    int modoDoTint = 1;
    float corDoTint[3] = {1.0f, 1.0f, 1.0f};
    float corDeFora[3] = {0.0f, 0.0f, 0.0f};
    float forcaDoTint = 0.0f;
    bool duocolor = false;
    int tonemap = 1;
    float misturaDoTonemap = 1.0f;
};

using TramaCache = std::unordered_map<uint64_t, double>;

int NormalizeQuality(int rawQual);
int NormalizeTint(int rawTint);
bool IsCustomQuality(int qualidade);
float CalcGama(const Valores& v);
float CalcMaiorMultiplicador(const Valores& v);
bool CalcMultiplicadoresDoGlow(const Valores& v, float outMult[3]);
void CalcMultEscala(const Valores& v, float scale, float& outSteps, float& outRes);
void CalcMargens(const Valores& v, float scale, int outMargens[4]);
std::vector<Nivel> CalcNiveis(const Valores& v, int workW, int workH, float scale);
void CalcPassadas(const Nivel& n, const Valores& v, float scale, Passada& outH, Passada& outV);
double CalcTrama(float passos, double stride, double sigmaExtra);
double CalcVarDoDesfoque(float passos, double stride);
GradeMenor CalcGradeMenor(
    const Passada& pH,
    const Passada& pV,
    const float* multOrNull,
    double varXBase,
    double varYBase,
    int w,
    int h,
    TramaCache* cache);
PreParams CalcPre(const Valores& v, int workW, int workH);
PosParams CalcPos(const Valores& v);
int CalcOpacidadeDaFonte(const Valores& v);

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
    bool isFloat = false;
};

struct State {
    static constexpr int kShaderCount = 9;
    bool progsAttempted[kShaderCount] = {};
    uint32_t progs[kShaderCount] = {};
    bool comumAttempted = false;
    std::string comumGlsl;
    std::vector<PooledTarget> pool;
    TramaCache tramaCache;
    int frameSeq = 0;
    bool forceRgba8 = false;
};

void DestroyState(State& state, bool purgePrograms);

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
    const Valores& v);

#endif // __ANDROID__

} // namespace deepglow2
} // namespace am
