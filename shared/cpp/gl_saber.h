#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

namespace nova_fx {
namespace saber {

struct Distorcao {
    float quanto = 0.0f;       // 0..200
    int tipo = 1;              // 1=Smoke, 2=Fluid, 3=Energy
    int composicao = 1;        // 1=Distortion, 2=Multiply
    bool inverter = false;
    float vento = 1.5f;
    float direcaoGraus = 0.0f;
    float velocidade = 1.5f;
    float escala = 150.0f;
    float vies = 1.0f;
    int complexidade = 5;
    float aspecto = 1.0f;
    float borrao = 0.0f;
    int semente = 5000;
    bool preso = true;
};

struct Controles {
    bool brilhoLigado = true;
    float r = 0.0f;
    float g = 132.0f / 255.0f;
    float b = 1.0f;
    float intensidade = 50.0f;
    float espalhar = 0.5f;
    float vies = 0.5f;
    float nucleo = 3.0f;
    float tamanhoInicio = 100.0f;
    float tamanhoFim = 100.0f;
    float inicio = 0.0f;
    float fim = 100.0f;
    float redondoInicio = 0.5f;
    float redondoFim = 0.5f;
    bool tamanhoNaPonta = true;
    float haloIntensidade = 100.0f;
    float haloTamanho = 100.0f;
    float suavidade = 0.0f;
    float cintilar = 0.0f;
    float cintilarVelocidade = 15.0f;
    bool sortearMascaras = false;
    int semente = 5000;
    Distorcao distorcaoDoBrilho;
    Distorcao distorcaoDoNucleo;
    bool nucleoPorCima = true;
    float multiplicadorDaIntensidade = 67.64f;
    float multiplicadorDoTamanho = 3.07f;
    float preGama = 1.0f;
    float brilho1 = 2.13f;
    float tamanho1 = 60.0f;
    float brilho2 = 0.86f;
    float tamanho2 = 19.9f;
    float brilho3 = 0.37f;
    float tamanho3 = 8.0f;
    float brilho4 = 0.16f;
    float tamanho4 = 2.9f;
    float gama = 1.0f;
    float luminosidade = 1.0f;
    float saturacao = 1.2f;
    float reforcoDoAlfa = 0.0f;
    int composicao = 2;   // 1=Transparent, 2=Black, 3=Add
    int modoDoAlfa = 4;   // 1=EnableMasks, 2=MaskCore, 3=MaskGlow, 4=Disable
    bool inverterMascaras = false;
    bool useTextAlpha = true;
    int coreType = 1;     // 1=Saber, 2=LayerMasks, 3=TextLayer
    float maskEvolution = 0.0f;
    int motionBlur = 1;   // 1=On, 2=Off, 3=Composition
    float motionBlurMultiplier = 1.0f;
    float motionBlurPhase = 0.0f;
    float motionBlurClamp = 0.0f;
};

struct Segmento {
    float x0 = 0.0f;
    float y0 = 0.0f;
    float x1 = 0.0f;
    float y1 = 0.0f;
};

// Interleaved (x, y, halfWidth, roundness)
struct Traco {
    std::vector<float> pontos;
};

struct Quadro {
    int w = 0;
    int h = 0;
    float ds = 1.0f;          // downsampling/pixel scale denominator (1.0 / pixelScale or reduction)
    float segundos = 0.0f;
    bool fechado = true;      // true in Saber beam mode when motion-blurred segments form closed mesh
    std::vector<Segmento> segmentos;
    std::vector<Traco> tracos;
};

struct Poligono {
    std::vector<float> xy;
    bool porVolta = false;
    float valor = 1.0f;
};

struct Plano {
    int vazio = 0; // 0 = draw, 1 = no core/too small, 2 = zero area outside frame
    std::vector<Poligono> malha;
    float ds = 1.0f;
    float sigmas[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    float ganhos[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    int margens[4][4] = {};
    bool semMiolo = false;
    int regiao[4] = {0, 0, 0, 0};
    float suave = 0.0f;
    bool comBrilho = false;
    Segmento origem;
    bool fechado = false;
};

struct Medidas {
    float escala = 150.0f;
    float vento = 1.5f;
    float quanto = 0.0f;
    bool preso = false;
    float fase = 0.0f;
    float sen = 0.0f;
    float cos = 1.0f;
    float ox = 0.0f;
    float oy = 0.0f;
    float desvio[6] = {};

    int amostras(const Distorcao& d) const;
};

struct Tiras {
    std::vector<float> v; // packed 4 floats per strip: (a, b, row*16 + (weight-1), val)
    int n = 0;
};

struct ContourPolyline {
    std::vector<float> xy; // interleaved (x, y) in crop pixel coords [0..w] x [0..h]
    bool closed = true;
};

// Pure C++20 static lookup tables and math/geometry core
const float* GetVetores();
const int* GetPermutacao();
const float* GetRampa(int idx);

Controles DefaultControles();
void ClampControles(Controles& c);
float Perlin1(float x);
void RampaDaCor(const Controles& c, float outRgba256[1024]);
int GradeDoBrilho(float sigma);
std::vector<float> PesosDoBrilho(float sigma, int grade);
Medidas CalcMedidas(const Distorcao& d, int tipo, float segundos, float quantoEscala,
                    const Segmento& seg, bool fechado, float ds);

std::vector<Segmento> BuildMotionSegments(
    const Controles& c,
    const Segmento& currentSeg,
    const std::function<Segmento(float frameOffset)>& sampleSegAt,
    float ds);

std::vector<Traco> MontarTracos(
    const std::vector<ContourPolyline>& polylines,
    const Controles& c,
    float maskEvolutionDeg,
    float ds);

std::vector<ContourPolyline> ExtractContoursFromAlpha(
    const uint8_t* alphaTopDown,
    int w,
    int h,
    uint8_t threshold = 96,
    float simplifyEps = 0.75f);

Plano Planejar(const Quadro& q, const Controles& c);
Tiras RasterizarTiras(const Plano& plano, int w, int h);

std::string TranslateSaberShader(
    const std::string& fragOrVertSrc,
    const std::string& lerGlsl,
    const std::string& mascaraGlsl,
    const std::string& splineGlsl,
    const std::string& shaderKey,
    bool desktopGl330);

#if (defined(__ANDROID__) && !defined(AM_DESKTOP)) || defined(AM_SABER_HAS_GL)

struct SaberFbo {
    unsigned int fbo = 0;
    unsigned int tex = 0;
    int w = 0;
    int h = 0;
    unsigned int internalFmt = 0;
    int ultimoUso = 0;
};

struct SaberState {
    bool initialized = false;
    unsigned int vao = 0;
    unsigned int uTirasTex = 0;
    int uTirasRows = 0;
    unsigned int uRampaTex = 0;
    unsigned int uTabelaTex = 0;
    unsigned int uTextoTex = 0;
    unsigned int uTextoFbo = 0;
    int uTextoW = 0;
    int uTextoH = 0;
    unsigned int pFlip = 0;
    unsigned int pCopy = 0;
    int quadroSeq = 0;
    unsigned int fmtR = 0;
    unsigned int fmtRG = 0;
    unsigned int fmtRG16 = 0;
    unsigned int fmtRGBA = 0;
    bool formatsProbed = false;
    std::unordered_map<std::string, unsigned int> progs;
    std::unordered_map<float, std::vector<float>> pesoCache;
    std::vector<SaberFbo> livres;
    std::vector<SaberFbo> usadas;
    std::vector<uint8_t> alphaReadBuf;
    std::vector<float> rampaUpload;
};

struct SaberHost {
    using ReadAssetFn = std::string (*)(void* user, const char* relPath);
    void* user = nullptr;
    ReadAssetFn readAsset = nullptr;
    unsigned int layerTex = 0;   // unpremul bottom-left baseW x baseH
    unsigned int textTex = 0;    // optional textLayer bottom-left baseW x baseH (0 if none)
    bool hasTextTex = false;
    unsigned int outFbo = 0;     // target bottom-left baseW x baseH FBO
    int baseW = 0;
    int baseH = 0;
    int x0 = 0;
    int y0 = 0;
    int cw = 0;
    int ch = 0;
    unsigned int sharedVao = 0;
    bool desktopGl330 = false;
};

void DestroySaberState(SaberState& s, bool purgePrograms = true);

bool RunSaberPipeline(
    SaberState& s,
    const SaberHost& host,
    const Controles& controls,
    const std::vector<Segmento>& segments,
    const Segmento& primarySeg,
    float seconds,
    float ds);

#endif // (__ANDROID__ && !AM_DESKTOP) || AM_SABER_HAS_GL

} // namespace saber
} // namespace nova_fx
