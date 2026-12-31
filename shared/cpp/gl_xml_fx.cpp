#include "gl_pixel_sort.h"
#include "gl_saber.h"
#include "gl_xml_fx.h"
#include "interpolation.h"
#include "mblooks_math.h"
#include "nova_element3d_math.h"
#include "nova_fx_math.h"
#include "text.h"
#include "xml.h"

#include "include/codec/SkCodec.h"
#include "include/core/SkAlphaType.h"
#include "include/core/SkBlendMode.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkColor.h"
#include "include/core/SkColorSpace.h"
#include "include/core/SkColorType.h"
#include "include/core/SkData.h"
#include "include/core/SkImage.h"
#include "include/core/SkPaint.h"
#include "include/core/SkRect.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkSurface.h"
#include "include/effects/SkGradient.h"
#include "include/gpu/ganesh/GrBackendSurface.h"
#include "include/gpu/ganesh/GrDirectContext.h"
#include "include/gpu/ganesh/SkImageGanesh.h"
#include "include/gpu/ganesh/SkSurfaceGanesh.h"
#include "include/gpu/ganesh/gl/GrGLBackendSurface.h"
#include "include/gpu/ganesh/gl/GrGLTypes.h"

#include <GLES3/gl3.h>
#include <EGL/egl.h>
#include <android/log.h>
#include <zlib.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <fstream>
#include <mutex>
#include <string_view>
#include <sys/stat.h>
#include <unordered_map>
#include <unordered_set>

#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "AMGlXmlFx", __VA_ARGS__)

namespace am {
namespace {

std::string TrimStr(const char* s, size_t len) {
    size_t start = 0;
    while (start < len && std::isspace(static_cast<unsigned char>(s[start]))) ++start;
    while (len > start && std::isspace(static_cast<unsigned char>(s[len - 1]))) --len;
    return std::string(s + start, len - start);
}

std::vector<std::string> SplitDelim(const char* s, char delim) {
    std::vector<std::string> out;
    if (!s || !*s) return out;
    const char* cur = s;
    while (*cur) {
        const char* next = std::strchr(cur, delim);
        size_t len = next ? static_cast<size_t>(next - cur) : std::strlen(cur);
        std::string item = TrimStr(cur, len);
        if (!item.empty()) out.push_back(std::move(item));
        if (!next) break;
        cur = next + 1;
    }
    return out;
}

bool ParseHexColor(const char* s, float out[4]) {
    if (!s || !*s) return false;
    if (s[0] != '#') {
        if (std::strchr(s, ',') != nullptr) {
            float rgba[4] = {1.0f, 1.0f, 1.0f, 1.0f};
            const char* cur = s;
            int parsed = 0;
            while (parsed < 4 && *cur) {
                char* end = nullptr;
                float v = std::strtof(cur, &end);
                if (end == cur || !std::isfinite(v)) break;
                rgba[parsed++] = v;
                cur = end;
                while (*cur == ',' || std::isspace(static_cast<unsigned char>(*cur))) ++cur;
            }
            if (parsed >= 3) {
                out[0] = rgba[0];
                out[1] = rgba[1];
                out[2] = rgba[2];
                out[3] = (parsed >= 4) ? rgba[3] : 1.0f;
                return true;
            }
        }
        return false;
    }
    size_t len = std::strlen(s + 1);
    auto hexVal = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
        if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
        return -1;
    };
    auto byteAt = [&](size_t idx) -> int {
        int hi = hexVal(s[1 + idx]);
        int lo = hexVal(s[2 + idx]);
        return (hi < 0 || lo < 0) ? -1 : (hi * 16 + lo);
    };
    if (len == 6) {
        int r = byteAt(0), g = byteAt(2), b = byteAt(4);
        if (r < 0 || g < 0 || b < 0) return false;
        out[0] = r / 255.0f;
        out[1] = g / 255.0f;
        out[2] = b / 255.0f;
        out[3] = 1.0f;
        return true;
    }
    if (len == 8) {
        int a = byteAt(0), r = byteAt(2), g = byteAt(4), b = byteAt(6);
        if (a < 0 || r < 0 || g < 0 || b < 0) return false;
        out[0] = r / 255.0f;
        out[1] = g / 255.0f;
        out[2] = b / 255.0f;
        out[3] = a / 255.0f;
        return true;
    }
    return false;
}

float ParseFloatAttr(const char* s, float fallback) {
    if (!s || !*s) return fallback;
    char* end = nullptr;
    float v = std::strtof(s, &end);
    return (end != s && std::isfinite(v)) ? v : fallback;
}

int ParseIntAttr(const char* s, int fallback) {
    if (!s || !*s) return fallback;
    char* end = nullptr;
    long v = std::strtol(s, &end, 10);
    return (end != s) ? static_cast<int>(v) : fallback;
}

bool ParseBoolAttr(const char* s, bool fallback) {
    if (!s || !*s) return fallback;
    if (std::strcmp(s, "true") == 0 || std::strcmp(s, "1") == 0) return true;
    if (std::strcmp(s, "false") == 0 || std::strcmp(s, "0") == 0) return false;
    return fallback;
}

void ParseFloatList(const char* s, float* out, int count) {
    if (!s || !*s) return;
    const char* cur = s;
    for (int i = 0; i < count && *cur; ++i) {
        char* end = nullptr;
        float v = std::strtof(cur, &end);
        if (end != cur && std::isfinite(v)) {
            out[i] = v;
        }
        cur = end;
        while (*cur == ',' || std::isspace(static_cast<unsigned char>(*cur))) ++cur;
    }
}

const XmlNode* FindChild(const XmlNode& parent, const char* name) {
    for (const auto& c : parent.children) {
        if (c->name == name) return c.get();
    }
    return nullptr;
}

// --- GLSL ES 3.00 Runner State ---

struct TexBuffer {
    GLuint tex = 0;
    GLuint fbo = 0;
    int w = 0;
    int h = 0;
    GLenum filter = GL_NEAREST;
    GLenum wrap = GL_CLAMP_TO_EDGE;
    GLenum internalFormat = GL_RGBA8;
    size_t byteSize = 0;
    uint64_t lastUsedSeq = 0;
    bool inUse = false;
};

struct CachedProgram {
    GLuint program = 0;
    GLint locAcPass = -1;
    GLint locAcZero = -1;
    GLint locAcResolution = -1;
    GLint locAcTexelSize = -1;
    GLint locAcEscalaDePixel = -1;
    GLint locAcTime = -1;
    GLint locAcAspect = -1;
    GLint locAcScreenSize = -1;
    GLint locAcTamanhoDaTela = -1;
    GLint locAcTamanhoDaCamada = -1;
    GLint locAcFrameDuration = -1;
    GLint locAcProgress = -1;
    GLint locAcDuracaoDaCamada = -1;
    GLint locAcRascunho = -1;
    GLint locAcCentroDaCamadaPx = -1;
    GLint locAcCentroDaCamadaNorm = -1;
    GLint locAcCentroDaCamada = -1;
    GLint locAcIteration = -1;
    GLint locAcIterationCount = -1;
    GLint locAcProporcaoDoNode = -1;
    GLint locAcEntradaDePe = -1;
    GLint locAcCamada = -1;
    GLint locAcCamadaOrigem = -1;
    GLint locAcCamadaParaTela = -1;
    GLint locAcParaTela = -1;
    GLint locAcCamadaPropria = -1;
    GLint locAcFolgaDaCamada = -1;
    GLint locAcAlemDaTela = -1;
    GLint locAcEntradaAlemDaTela = -1;
    GLint locAcVelocidadeDoAm = -1;
    GLint locAcGiroPorQuadroDoAm = -1;
    GLint locAcEscalaPorQuadroDoAm = -1;
    GLint locAcPivoDoAm = -1;
    GLint locAcStateFresh = -1;
    GLint locAcAmostras = -1;
    GLint locAcMapaDeOutraCamada = -1;
    GLint locAcCaixaDoTexto = -1;
    GLint locAcTamanhoDoTexto = -1;
    GLint locAcGlyphCount = -1;
    GLint locAcGlyphBoxes = -1;
    GLint locAcCamera3D = -1;
    GLint locAcCameraInvVP = -1;
    GLint locAcCameraOlho = -1;
    GLint locAcCameraOlhoNova = -1;
    GLint locGradacaoPosExposicao = -1;
    GLint locAcMtAtivo = -1;
    GLint locAcMtCentro = -1;
    GLint locAcMtTam = -1;
    GLint locAcMtSaida = -1;
    GLint locAcMtEspelhar = -1;
    GLint locAcMtFase = -1;
    GLint locAcMtFaseH = -1;
    GLint locMtAtivo = -1;
    GLint locMtCentro = -1;
    GLint locMtTam = -1;
    GLint locMtSaida = -1;
    GLint locMtEspelhar = -1;
    GLint locMtFase = -1;
    GLint locMtFaseH = -1;
    struct CaminhoLocs {
        GLint count = -1;
        GLint proporcao = -1;
        GLint p0 = -1;
        GLint p1 = -1;
    };
    std::vector<CaminhoLocs> caminhoLocs;
    std::vector<GLint> lutLocs;
    GLint locRpOnda = -1;
    GLint locRpLuz = -1;
    GLint locRpFase = -1;
    GLint locRpAltura = -1;
    GLint locRpPerp = -1;
    GLint locRpMeia = -1;
    GLint locRpNivel = -1;
    GLint locRpAmb = -1;
    GLint locRpLuzAtiva = -1;
    GLint locRpEf = -1;
    GLint locRpEt = -1;
    GLint locRpM = -1;
    GLint locRpAspecto = -1;
    GLint locRpAngEst = -1;
    GLint locRpPinoX = -1;
    GLint locRpPinoY = -1;
    GLint locRdAltura = -1;
    GLint locRdMeia = -1;
    GLint locRdPerp = -1;
    GLint locRdInterno = -1;
    GLint locRdRaio = -1;
    GLint locRdQueda = -1;
    GLint locRdFase = -1;
    GLint locRdNivel = -1;
    GLint locRdK8 = -1;
    GLint locRdLuzAtiva = -1;
    GLint locRdElev = -1;
    GLint locRdEf = -1;
    GLint locRdEt = -1;
    GLint locRdM = -1;
    GLint locRdLobo = -1;
    GLint locRdFoco = -1;
    GLint locDsDx = -1;
    GLint locDsDy = -1;
    GLint locDsRaio = -1;
    GLint locDsN = -1;
    GLint locDsOpacidade = -1;
    std::vector<GLint> texLocs;
    std::vector<GLint> paramLocs;
    std::vector<GLint> paramFimLocs;
    uint64_t lastUsedSeq = 0;
    bool failed = false;
};

struct CachedTex {
    GLuint tex = 0;
    int w = 0;
    int h = 0;
    GLenum internalFormat = GL_RGBA8;
    size_t byteSize = 0;
};

struct TrackedBlobState {
    int id = 0;
    float cx = 0.0f;
    float cy = 0.0f;
    int missingFrames = 0;
    std::deque<std::pair<float, float>> trail;
};

struct LayerFxCacheEntry {
    std::string key;
    std::string effectId;
    int w = 0;
    int h = 0;
    float lastTimeMs = -1e9f;
    uint64_t lastUsedSeq = 0;
    std::deque<CachedTex> historyRing;
    std::unordered_map<std::string, CachedTex> stateTextures;
    int nextBlobId = 1;
    std::vector<TrackedBlobState> trackedBlobs;
};

constexpr size_t kMaxPoolBytes = 192u * 1024u * 1024u;
constexpr size_t kMaxIdlePoolEntries = 24;
constexpr size_t kMaxMbLooksPoolBytes = 160u * 1024u * 1024u;
constexpr size_t kMaxIdleMbLooksPoolEntries = 16;
constexpr size_t kMaxFxCacheBytes = 32u * 1024u * 1024u;
constexpr size_t kMaxFxCacheEntries = 8;
constexpr size_t kMaxHistoryFramesPerEntry = 16;
constexpr size_t kMaxCachedPrograms = 160;
constexpr size_t kMaxTotalProgramEntries = 320;
constexpr size_t kMaxStaticChainCacheBytes = 48u * 1024u * 1024u;
constexpr size_t kMaxStaticChainCacheEntries = 4;
constexpr size_t kMaxLut3DCacheBytes = 8u * 1024u * 1024u;
constexpr size_t kMaxLut3DCacheEntries = 16;
constexpr size_t kMaxAssetTexCacheBytes = 128u * 1024u * 1024u;
constexpr size_t kMaxAssetTexCacheEntries = 64;

#ifndef GL_R32F
#define GL_R32F 0x822E
#endif
#ifndef GL_RGBA16F
#define GL_RGBA16F 0x881A
#endif
#ifndef GL_RGBA32F
#define GL_RGBA32F 0x8814
#endif
#ifndef GL_RGB32F
#define GL_RGB32F 0x8815
#endif
#ifndef GL_COMPUTE_SHADER
#define GL_COMPUTE_SHADER 0x91B9
#endif
#ifndef GL_WRITE_ONLY
#define GL_WRITE_ONLY 0x88B9
#endif
#ifndef GL_READ_ONLY
#define GL_READ_ONLY 0x88B8
#endif
#ifndef GL_READ_WRITE
#define GL_READ_WRITE 0x88BA
#endif
#ifndef GL_SHADER_IMAGE_ACCESS_BARRIER_BIT
#define GL_SHADER_IMAGE_ACCESS_BARRIER_BIT 0x00000020u
#endif
#ifndef GL_TEXTURE_FETCH_BARRIER_BIT
#define GL_TEXTURE_FETCH_BARRIER_BIT 0x00000008u
#endif
#ifndef GL_FRAMEBUFFER_BARRIER_BIT
#define GL_FRAMEBUFFER_BARRIER_BIT 0x00000400u
#endif

using PfnGlDispatchCompute = void (GL_APIENTRY *)(GLuint numGroupsX, GLuint numGroupsY, GLuint numGroupsZ);
using PfnGlBindImageTexture = void (GL_APIENTRY *)(GLuint unit, GLuint texture, GLint level, GLboolean layered, GLint layer, GLenum access, GLenum format);
using PfnGlMemoryBarrier = void (GL_APIENTRY *)(GLbitfield barriers);

struct MbLooksTex {
    GLuint tex = 0;
    GLuint fbo = 0;
    int w = 0;
    int h = 0;
    GLenum fmt = 0;
    bool inUse = false;
    uint64_t lastUsedSeq = 0;
    size_t byteSize = 0;
};

struct MbLooksTex2DSlot {
    GLuint tex = 0;
    int w = 0;
    int h = 0;
    std::vector<float> data;
};

struct MbLooksLut3DEntry {
    GLuint tex = 0;
    int size = 0;
};

struct MbLooksState {
    bool computeProbed = false;
    bool computeSupported = false;
    PfnGlDispatchCompute dispatchCompute = nullptr;
    PfnGlBindImageTexture bindImageTexture = nullptr;
    PfnGlMemoryBarrier memoryBarrier = nullptr;

    bool glslLoaded = false;
    std::string meiaGlsl;
    std::string comumGlsl;
    std::unordered_map<std::string, GLuint> fragProgs;
    std::unordered_set<std::string> failedShaders;
    GLuint gaussSepFrag = 0;
    GLuint potenciaTex = 0;

    MbLooksTex2DSlot crv2Tex;
    MbLooksTex2DSlot rhslTex;
    MbLooksTex2DSlot cstaHslTex;
    MbLooksTex2DSlot cstaCurvaCTex;
    MbLooksTex2DSlot cstaCurvasTex;
    MbLooksTex2DSlot cstaSatEqTex;
    MbLooksTex2DSlot mjo2CurvasTex;
    MbLooksTex2DSlot fwayFaixasTex;
    float cached4WayMid = -1.0f;
    float cached4WayWidth = -1.0f;

    std::unordered_map<std::string, MbLooksLut3DEntry> lut3D;
    uint64_t poolSeq = 0;
    size_t poolBytes = 0;
    // Heap-owned entries keep MbLooksTex* pointers valid across push_back/erase.
    std::vector<std::unique_ptr<MbLooksTex>> pool;
};

constexpr GLbitfield kComputeBarrierBits =
    GL_SHADER_IMAGE_ACCESS_BARRIER_BIT | GL_TEXTURE_FETCH_BARRIER_BIT | GL_FRAMEBUFFER_BARRIER_BIT;

void ResetComputeBindings(const MbLooksState& mb) {
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    if (mb.memoryBarrier != nullptr) {
        mb.memoryBarrier(kComputeBarrierBits);
    }
    if (mb.bindImageTexture != nullptr) {
        for (GLuint unit = 0; unit < 4u; ++unit) {
            mb.bindImageTexture(unit, 0, 0, GL_FALSE, 0, GL_READ_ONLY, GL_RGBA8);
        }
    }
    glUseProgram(0);
}

class ComputeBindingGuard {
public:
    explicit ComputeBindingGuard(const MbLooksState& mb) : mb_(mb) {}
    ~ComputeBindingGuard() { ResetComputeBindings(mb_); }

    ComputeBindingGuard(const ComputeBindingGuard&) = delete;
    ComputeBindingGuard& operator=(const ComputeBindingGuard&) = delete;

private:
    const MbLooksState& mb_;
};

struct Lut3DCacheEntry {
    GLuint tex = 0;
    int size = 0;
    size_t byteSize = 0;
    uint64_t lastUsedSeq = 0;
};

struct AssetTexCacheEntry {
    GLuint tex = 0;
    size_t byteSize = 0;
    uint64_t lastUsedSeq = 0;
};

struct NovaFxState {
    std::unordered_map<std::string, GLuint> progs;
    std::unordered_set<std::string> failedProgs;

    std::string meiaGlsl;
    std::string uchromabComumGlsl;
    std::string warpComumGlsl;
    std::string jpegComumGlsl;
    bool loadedMeia = false;
    bool loadedUchromabComum = false;
    bool loadedWarpComum = false;
    bool loadedJpegComum = false;

    GLuint vhsLuts[5]{};
    bool vhsLutsAttempted = false;
    bool vhsLutsOk = false;

    GLuint hashRuidoTex = 0;
    bool hashRuidoTexAttempted = false;
    uint32_t hashRuidoCpu[256]{};
    bool hashRuidoCpuAttempted = false;
    bool hashRuidoCpuOk = false;

    GLuint termosTex = 0;
    int termosW = 0;
    int termosH = 0;
    int termosWrapX = -1;
    int termosWrapY = -1;
    int termosMaxNivelX = 0;
    int termosMaxNivelY = 0;

    GLuint posXTex = 0;
    int posXW = 0;
    GLuint posYTex = 0;
    int posYH = 0;

    GLuint jpegErrosLumaTex = 0;
    GLuint jpegErrosCromaTex = 0;
    int jpegErrosW = 0;
    int jpegErrosH = 0;
    GLuint jpegDummyLumaTex = 0;
    GLuint jpegDummyCromaTex = 0;
    bool hasJpegChave = false;
    nova_fx::jpegdamage::ChaveDosErros jpegLastChave{};

    struct RsmbImgTex {
        GLuint tex = 0;
        GLenum fmt = 0;
        int w = 0;
        int h = 0;
    };

    struct RsmbState {
        bool progsAttempted = false;
        bool progsOk = false;
        std::string comumGlsl;
        GLuint pCinza = 0;
        GLuint pBinomial = 0;
        GLuint pBinomialDec = 0;
        GLuint pReamostrar = 0;
        GLuint pReamostrarVetor = 0;
        GLuint pGama = 0;
        GLuint pMatriz = 0;
        GLuint pGauss = 0;
        GLuint pCalcB = 0;
        GLuint pNovaDisp = 0;
        GLuint pBlockMatch = 0;
        GLuint pCasar = 0;
        GLuint pMetade = 0;
        GLuint pEscalar = 0;
        GLuint pBorrao = 0;

        int allocCw = 0;
        int allocCh = 0;
        std::vector<nova_fx::rsmb::LevelSize> levels;
        RsmbImgTex texG;
        RsmbImgTex texH;
        RsmbImgTex texI;
        RsmbImgTex texJ;
        RsmbImgTex texK;
        RsmbImgTex texL;
        RsmbImgTex texP;
        RsmbImgTex texQ;
        RsmbImgTex texR;
        RsmbImgTex texS;
        RsmbImgTex texT;
        RsmbImgTex texU;
        std::vector<RsmbImgTex> pyrCurr;
        std::vector<RsmbImgTex> pyrPrev;

        bool pyrValid = false;
        std::string lastKey;
        float lastTimeMs = -1e9f;
        int lastBaseW = 0;
        int lastBaseH = 0;
        int lastX0 = 0;
        int lastY0 = 0;
        int lastCw = 0;
        int lastCh = 0;
        bool lastDelinearize = false;
    } rsmb;

    struct GlowAeState {
        GLuint pLimiar = 0;
        GLuint pDeriche = 0;
        GLuint pMistura = 0;
        bool progsAttempted = false;
        bool progsOk = false;
        GLuint tex[2]{};
        int w = 0;
        int h = 0;
    } glowAe;

    struct SUltraGlowState {
        GLuint pLimiar = 0;
        GLuint pCaixa = 0;
        GLuint pAfim = 0;
        GLuint pMistura = 0;
        bool progsAttempted = false;
        bool progsOk = false;
        GLuint tex[3]{};
        int w = 0;
        int h = 0;
    } sultraglow;

    struct SGlowState {
        GLuint pThresh = 0;
        GLuint pDown = 0;
        GLuint pBox = 0;
        GLuint pCombine = 0;
        bool progsAttempted = false;
        bool progsOk = false;
    } sglow;

    struct TraceryState {
        std::unordered_map<std::string, GLuint> progs;
        std::unordered_set<std::string> failedProgs;
        std::string comumGlsl;
        bool loadedComum = false;
        bool r32uiUnsupported = false;
        GLuint fontTex = 0;
        bool fontAttempted = false;
        GLuint texLinhas = 0;
        GLuint fboLinhas = 0;
        int linW = 0;
        int linH = 0;
        GLuint texGrade = 0;
        GLuint fboGrade = 0;
        int grW = 0;
        int grH = 0;
        GLuint texCaixas = 0;
        GLuint texLigacoes = 0;
        int ligH = 0;
        GLuint texBlocos = 0;
        int blkW = 0;
        int blkH = 0;
        GLuint texIndices = 0;
        int idxH = 0;
        std::vector<uint8_t> gradeReadBuf;
    } tracery;

    struct CurveTracerState {
        GLuint pCinza = 0;
        GLuint pLinha = 0;
        GLuint pFinal = 0;
        bool progsAttempted = false;
        bool progsOk = false;
        GLuint texCinza = 0;
        GLuint fboCinza = 0;
        int czW = 0;
        int czH = 0;
        GLuint vao = 0;
        GLuint vbo = 0;
        GLuint ebo = 0;
        GLsizeiptr vboCap = 0;
        GLsizeiptr eboCap = 0;
        GLuint msaaFbo = 0;
        GLuint msaaColorRbo = 0;
        GLuint msaaDepthRbo = 0;
        int msaaW = 0;
        int msaaH = 0;
        bool msaaOk = false;
        std::vector<uint8_t> readBuf;
        std::vector<uint8_t> grayBuf;
        std::vector<int32_t> elemIdxBuf;
    } curvetracer;

    struct FilmConvertState {
        std::unordered_map<int, GLuint> lutTexs;
        std::unordered_set<int> failedLuts;
        std::unordered_map<std::string, nova_fx::filmconvert::GrainSig> grainSigs;
        std::unordered_set<std::string> failedGrainSigs;
        struct GrainTexEntry {
            GLuint tex = 0;
            uint64_t lastUsedSeq = 0;
        };
        std::unordered_map<std::string, GrainTexEntry> grainTexs;
        uint64_t grainTexSeq = 0;
        std::vector<double> grainWindow;
    } filmconvert;

    struct Element3dState {
        bool progsAttempted = false;
        bool progsOk = false;
        GLuint pFisico = 0;
        GLuint pStandard = 0;
        GLuint pDeform = 0;
        GLuint pSombra = 0;
        GLuint pNormalPass = 0;
        GLuint pSsao = 0;
        GLuint pSsaoBlur = 0;
        GLuint pIblCubo = 0;
        GLuint pIblFiltro = 0;
        GLuint pEnvCopySwizzle = 0;
        GLuint pBloomExtract = 0;
        GLuint pBloomBlur = 0;
        GLuint pBloomComp = 0;
        GLuint pDownsample = 0;
        bool deformOk = false;
        bool sombraOk = false;
        bool ssaoOk = false;
        bool iblOk = false;

        bool assetsAttempted = false;
        bool assetsOk = false;
        std::vector<nova_fx::element3d::LightPreset> lightPresets;
        nova_fx::element3d::EmsDefaults emsDefaults{};
        std::vector<nova_fx::element3d::ParamDefault> paramDefaults;

        GLuint quadVao = 0;
        GLuint quadVbo = 0;
        GLuint srcVao = 0;
        GLuint srcVbo = 0;
        GLuint deformVao = 0;
        GLuint deformVbo = 0;
        GLuint renderVao = 0;
        GLuint shadowVao = 0;
        GLuint normalVao = 0;
        GLsizeiptr srcVboCap = 0;
        GLsizeiptr deformVboCap = 0;

        GLuint uboShaderState = 0;
        GLuint uboTransform = 0;
        GLuint uboModel = 0;
        GLuint uboMaterial = 0;
        GLuint uboRender = 0;
        GLuint uboLights = 0;

        GLuint whiteTex = 0;
        GLuint blackTex = 0;
        GLuint flatNormalTex = 0;
        GLuint zeroAoTex = 0;
        GLuint shadowFallbackTex = 0;
        GLuint blackCubeTex = 0;

        GLuint shadowFbo = 0;
        GLuint shadowTexArray = 0;
        GLuint shadowDepthRbo = 0;
        bool shadowFboOk = false;

        GLuint normalFbo = 0;
        GLuint normalTex = 0;
        GLuint normalDepthRbo = 0;
        int normalW = 0;
        int normalH = 0;

        GLuint ssaoFbo = 0;
        GLuint ssaoTex = 0;
        GLuint ssaoBlurHFbo = 0;
        GLuint ssaoBlurHTex = 0;
        GLuint ssaoBlurVFbo = 0;
        GLuint ssaoBlurVTex = 0;
        int ssaoW = 0;
        int ssaoH = 0;

        GLuint mainFbo = 0;
        GLuint mainDepthRbo = 0;
        GLuint mainLastColorTex = 0;
        bool mainLastCheckedOk = false;
        int mainW = 0;
        int mainH = 0;
        GLuint mainMsaaFbo = 0;
        GLuint mainMsaaColorRbo = 0;
        GLuint mainMsaaDepthRbo = 0;
        int mainMsaaW = 0;
        int mainMsaaH = 0;
        bool mainMsaaOk = false;

        GLuint iblFbo = 0;
        GLuint iblCopyReadFbo = 0;
        GLuint iblRawCubeTex = 0;
        GLuint iblCubeTex = 0;
        GLuint iblSamplesTex = 0;
        GLuint iblEnvTex = 0;
        int iblEnvW = 0;
        int iblEnvH = 0;
        bool iblEnvIsCustom = false;
        bool iblCustomActive = false;
        uint64_t iblCustomKey = 0;
        int iblCachedPreset = -1;
        bool iblReady = false;
        bool iblForceRgba8 = false;

        struct VaoAttribCache {
            GLuint prog = 0;
            GLuint vbo = 0;
            GLsizei stride = 0;
        };
        VaoAttribCache renderVaoCache;
        VaoAttribCache shadowVaoCache;
        VaoAttribCache normalVaoCache;

        struct MeshCacheEntry {
            std::string key;
            nova_fx::element3d::MeshData mesh;
            GLuint vbo = 0;
            GLsizeiptr vboCap = 0;
            uint64_t lastSeq = 0;
        };
        static constexpr size_t kMaxMeshCacheEntries = 8u;
        std::vector<MeshCacheEntry> meshCache;
        uint64_t meshCacheSeq = 0;
        std::vector<nova_fx::element3d::Vertex> cpuDeformVerts;
    } element3d;

    nova_fx::saber::SaberState saber;

    struct SSharpenState {
        bool progsAttempted = false;
        bool progsOk = false;
        GLuint pJunto = 0;
        GLuint pSep = 0;
        GLuint pSum = 0;
    } ssharpen;

    struct UnsharpMaskState {
        bool progsAttempted = false;
        bool progsOk = false;
        GLuint pDown = 0;
        GLuint pBlur = 0;
        GLuint pCombine = 0;
    } unsharpmask;

    nova_fx::pixelsort::PixelSortState pixelsort;

    GLuint tileContinueProg = 0;
    bool tileContinueAttempted = false;
    GLint locTcEntrada = -1;
    GLint locTcCamada = -1;
    GLint locTcMtAtivo = -1;
    GLint locTcMtCentro = -1;
    GLint locTcMtTam = -1;
    GLint locTcMtSaida = -1;
    GLint locTcMtEspelhar = -1;
    GLint locTcMtFase = -1;
    GLint locTcMtFaseH = -1;
};

struct GlRunnerState {
    std::mutex mutex;
    GLuint vao = 0;
    GLuint mrtFbo = 0;
    bool mrtRgba8Verified = false;
    GLuint unpremulProg = 0;
    GLint unpremulTexLoc = -1;
    GLuint premulProg = 0;
    GLint premulTexLoc = -1;
    GLuint copyProg = 0;
    GLint copyTexLoc = -1;
    GLuint looksBlendProg = 0;
    GLint looksBlendEntryLoc = -1;
    GLint looksBlendCurLoc = -1;
    GLint looksBlendStrengthLoc = -1;
    GLuint whiteFallbackTex = 0;
    GLuint transparentFallbackTex = 0;
    GLuint blueKeyFallbackTex = 0;
    GLuint blackFallbackTex = 0;
    GLuint noiseFallbackTex = 0;
    GLuint simplexFallbackTex = 0;
    GLuint lutFallback3DTex = 0;
    GLuint nodeGrading3DTex = 0;
    std::string nodeGrading3DKey;
    std::unordered_map<std::string, Lut3DCacheEntry> lut3DCache;
    size_t lut3DCacheBytes = 0;
    uint64_t lut3DCacheSeq = 0;
    std::unordered_map<std::string, AssetTexCacheEntry> assetTexCache;
    std::unordered_set<std::string> failedAssetTexKeys;
    size_t assetTexCacheBytes = 0;
    uint64_t assetTexCacheSeq = 0;
    std::unordered_map<int, GLuint> procTexs;
    std::unordered_map<std::string, std::unique_ptr<CachedProgram>> programs;
    uint64_t programSeq = 0;
    std::vector<std::unique_ptr<TexBuffer>> pool;
    size_t poolBytes = 0;
    uint64_t poolSeq = 0;
    std::unordered_map<std::string, LayerFxCacheEntry> fxCache;
    size_t fxCacheBytes = 0;
    uint64_t fxCacheSeq = 0;
    struct StaticChainCacheEntry {
        GLuint tex = 0;
        GLuint fbo = 0;
        int w = 0;
        int h = 0;
        size_t byteSize = 0;
        uint64_t lastUsedSeq = 0;
    };
    std::unordered_map<uint64_t, StaticChainCacheEntry> staticChainCache;
    size_t staticChainCacheBytes = 0;
    uint64_t staticChainCacheSeq = 0;
    MbLooksState mblooks;
    NovaFxState novafx;
};

std::mutex& StateMapMutex() {
    static std::mutex m;
    return m;
}

std::unordered_map<EGLContext, std::unique_ptr<GlRunnerState>>& StateMap() {
    static std::unordered_map<EGLContext, std::unique_ptr<GlRunnerState>> states;
    return states;
}

GlRunnerState& GetState() {
    EGLContext ctx = eglGetCurrentContext();
    std::lock_guard<std::mutex> lock(StateMapMutex());
    auto& ptr = StateMap()[ctx];
    if (!ptr) ptr = std::make_unique<GlRunnerState>();
    return *ptr;
}

GlRunnerState* FindStateIfPresent() {
    EGLContext ctx = eglGetCurrentContext();
    std::lock_guard<std::mutex> lock(StateMapMutex());
    auto& states = StateMap();
    auto it = states.find(ctx);
    return (it != states.end()) ? it->second.get() : nullptr;
}

std::mutex& ErrorMutex() {
    static std::mutex m;
    return m;
}

std::string& LastError() {
    static std::string e;
    return e;
}

std::unordered_set<std::string>& ReportedErrors() {
    static std::unordered_set<std::string> s;
    return s;
}

bool& TestErrorMode() {
    static bool active = false;
    return active;
}

struct TestErrorGuard {
    TestErrorGuard() {
        std::lock_guard<std::mutex> lock(ErrorMutex());
        TestErrorMode() = true;
        LastError().clear();
    }
    ~TestErrorGuard() {
        std::lock_guard<std::mutex> lock(ErrorMutex());
        TestErrorMode() = false;
        LastError().clear();
    }
};

void DeleteCachedTex(GlRunnerState& st, CachedTex& ct) {
    if (ct.tex != 0) {
        glDeleteTextures(1, &ct.tex);
        ct.tex = 0;
    }
    if (st.fxCacheBytes >= ct.byteSize) {
        st.fxCacheBytes -= ct.byteSize;
    } else {
        st.fxCacheBytes = 0;
    }
    ct.byteSize = 0;
    ct.w = 0;
    ct.h = 0;
}

void ClearEntryHistory(GlRunnerState& st, LayerFxCacheEntry& entry) {
    for (auto& ct : entry.historyRing) {
        DeleteCachedTex(st, ct);
    }
    entry.historyRing.clear();
}

void ClearEntryState(GlRunnerState& st, LayerFxCacheEntry& entry, const GlXmlEffectDef* def, bool includeMemoryCache) {
    for (auto it = entry.stateTextures.begin(); it != entry.stateTextures.end();) {
        bool isMemCache = false;
        if (!includeMemoryCache && def) {
            for (const auto& t : def->textures) {
                if (t.srcKind == GlXmlTexSrc::State && t.id == it->first && t.stateMemoryCache) {
                    isMemCache = true;
                    break;
                }
            }
        }
        if (isMemCache) {
            ++it;
        } else {
            DeleteCachedTex(st, it->second);
            it = entry.stateTextures.erase(it);
        }
    }
}

void EvictFxCacheIfNeeded(GlRunnerState& st, const std::string& keepKey) {
    while (st.fxCache.size() > kMaxFxCacheEntries || st.fxCacheBytes > kMaxFxCacheBytes) {
        auto victimIt = st.fxCache.end();
        uint64_t bestSeq = UINT64_MAX;
        for (auto it = st.fxCache.begin(); it != st.fxCache.end(); ++it) {
            if (it->first == keepKey) continue;
            if (it->second.lastUsedSeq < bestSeq) {
                bestSeq = it->second.lastUsedSeq;
                victimIt = it;
            }
        }
        if (victimIt != st.fxCache.end()) {
            ClearEntryHistory(st, victimIt->second);
            ClearEntryState(st, victimIt->second, nullptr, true);
            st.fxCache.erase(victimIt);
            continue;
        }
        auto keepIt = st.fxCache.find(keepKey);
        if (keepIt != st.fxCache.end() && !keepIt->second.historyRing.empty()) {
            DeleteCachedTex(st, keepIt->second.historyRing.back());
            keepIt->second.historyRing.pop_back();
            continue;
        }
        break;
    }
}

size_t BufferByteSize(int w, int h, GLenum internalFormat) {
    size_t bpp = 4u;
    switch (internalFormat) {
        case GL_RGBA32F:
        case GL_RGBA32UI: bpp = 16u; break;
        case GL_RGBA16F:
        case GL_RG32UI:
        case GL_RG32I: bpp = 8u; break;
        case GL_R32F:
        case GL_R32UI:
        case GL_R32I: bpp = 4u; break;
        case GL_RG8UI: bpp = 2u; break;
        case GL_R8UI: bpp = 1u; break;
        default: bpp = 4u; break;
    }
    return static_cast<size_t>(std::max(0, w)) * static_cast<size_t>(std::max(0, h)) * bpp;
}

void DeleteTexBuffer(GlRunnerState& st, TexBuffer& b) {
    if (b.fbo != 0) {
        glDeleteFramebuffers(1, &b.fbo);
        b.fbo = 0;
    }
    if (b.tex != 0) {
        glDeleteTextures(1, &b.tex);
        b.tex = 0;
    }
    if (st.poolBytes >= b.byteSize) {
        st.poolBytes -= b.byteSize;
    } else {
        st.poolBytes = 0;
    }
    b.byteSize = 0;
}

void EvictIdlePoolToBudget(GlRunnerState& st, size_t maxBytes, size_t maxIdleCount) {
    while (true) {
        size_t idleCount = 0;
        size_t victimIdx = SIZE_MAX;
        uint64_t bestSeq = UINT64_MAX;
        for (size_t i = 0; i < st.pool.size(); ++i) {
            const TexBuffer& b = *st.pool[i];
            if (b.inUse) continue;
            ++idleCount;
            if (b.lastUsedSeq < bestSeq) {
                bestSeq = b.lastUsedSeq;
                victimIdx = i;
            }
        }
        if (victimIdx == SIZE_MAX) break;
        const bool overBytes = st.poolBytes > maxBytes;
        const bool overCount = idleCount > maxIdleCount;
        if (!overBytes && !overCount) break;
        DeleteTexBuffer(st, *st.pool[victimIdx]);
        st.pool.erase(st.pool.begin() + static_cast<ptrdiff_t>(victimIdx));
    }
}

void ReleaseMbLooksPool(MbLooksState& mb) {
    for (auto& t : mb.pool) {
        if (!t) continue;
        if (t->fbo != 0) glDeleteFramebuffers(1, &t->fbo);
        if (t->tex != 0) glDeleteTextures(1, &t->tex);
    }
    mb.pool.clear();
    mb.poolBytes = 0;
}

void DestroyMbLooksState(MbLooksState& mb, bool purgePrograms) {
    ResetComputeBindings(mb);
    ReleaseMbLooksPool(mb);
    if (!purgePrograms) return;
    for (auto& kv : mb.fragProgs) {
        if (kv.second != 0) glDeleteProgram(kv.second);
    }
    mb.fragProgs.clear();
    mb.failedShaders.clear();
    mb.glslLoaded = false;
    mb.meiaGlsl.clear();
    mb.comumGlsl.clear();
    if (mb.gaussSepFrag != 0) { glDeleteProgram(mb.gaussSepFrag); mb.gaussSepFrag = 0; }
    if (mb.potenciaTex != 0) { glDeleteTextures(1, &mb.potenciaTex); mb.potenciaTex = 0; }
    auto delSlot = [](MbLooksTex2DSlot& s) {
        if (s.tex != 0) { glDeleteTextures(1, &s.tex); s.tex = 0; }
        s.w = 0;
        s.h = 0;
        s.data.clear();
    };
    delSlot(mb.crv2Tex);
    delSlot(mb.rhslTex);
    delSlot(mb.cstaHslTex);
    delSlot(mb.cstaCurvaCTex);
    delSlot(mb.cstaCurvasTex);
    delSlot(mb.cstaSatEqTex);
    delSlot(mb.mjo2CurvasTex);
    delSlot(mb.fwayFaixasTex);
    mb.cached4WayMid = -1.0f;
    mb.cached4WayWidth = -1.0f;
    for (auto& kv : mb.lut3D) {
        if (kv.second.tex != 0) glDeleteTextures(1, &kv.second.tex);
    }
    mb.lut3D.clear();
}

void ReleaseRsmbBuffers(NovaFxState::RsmbState& r) {
    auto delImg = [](NovaFxState::RsmbImgTex& t) {
        if (t.tex != 0) {
            glDeleteTextures(1, &t.tex);
            t.tex = 0;
        }
        t.fmt = 0;
        t.w = 0;
        t.h = 0;
    };
    delImg(r.texG);
    delImg(r.texH);
    delImg(r.texI);
    delImg(r.texJ);
    delImg(r.texK);
    delImg(r.texL);
    delImg(r.texP);
    delImg(r.texQ);
    delImg(r.texR);
    delImg(r.texS);
    delImg(r.texT);
    delImg(r.texU);
    for (auto& t : r.pyrCurr) delImg(t);
    for (auto& t : r.pyrPrev) delImg(t);
    r.pyrCurr.clear();
    r.pyrPrev.clear();
    r.levels.clear();
    r.allocCw = 0;
    r.allocCh = 0;
    r.pyrValid = false;
    r.lastKey.clear();
    r.lastTimeMs = -1e9f;
}

void DestroyRsmbState(NovaFxState::RsmbState& r, bool purgePrograms) {
    ReleaseRsmbBuffers(r);
    if (!purgePrograms) return;
    GLuint* progs[] = {
        &r.pCinza, &r.pBinomial, &r.pBinomialDec, &r.pReamostrar, &r.pReamostrarVetor,
        &r.pGama, &r.pMatriz, &r.pGauss, &r.pCalcB, &r.pNovaDisp,
        &r.pBlockMatch, &r.pCasar, &r.pMetade, &r.pEscalar, &r.pBorrao,
    };
    for (GLuint* p : progs) {
        if (*p != 0) {
            glDeleteProgram(*p);
            *p = 0;
        }
    }
    r.progsAttempted = false;
    r.progsOk = false;
    r.comumGlsl.clear();
}

void DestroyGlowAeState(NovaFxState::GlowAeState& g, bool purgePrograms) {
    for (GLuint& t : g.tex) {
        if (t != 0) {
            glDeleteTextures(1, &t);
            t = 0;
        }
    }
    g.w = 0;
    g.h = 0;
    if (!purgePrograms) return;
    for (GLuint* p : {&g.pLimiar, &g.pDeriche, &g.pMistura}) {
        if (*p != 0) {
            glDeleteProgram(*p);
            *p = 0;
        }
    }
    g.progsAttempted = false;
    g.progsOk = false;
}

void DestroySUltraGlowState(NovaFxState::SUltraGlowState& s, bool purgePrograms) {
    for (GLuint& t : s.tex) {
        if (t != 0) {
            glDeleteTextures(1, &t);
            t = 0;
        }
    }
    s.w = 0;
    s.h = 0;
    if (!purgePrograms) return;
    for (GLuint* p : {&s.pLimiar, &s.pCaixa, &s.pAfim, &s.pMistura}) {
        if (*p != 0) {
            glDeleteProgram(*p);
            *p = 0;
        }
    }
    s.progsAttempted = false;
    s.progsOk = false;
}

void DestroySGlowState(NovaFxState::SGlowState& g, bool purgePrograms) {
    if (!purgePrograms) return;
    for (GLuint* p : {&g.pThresh, &g.pDown, &g.pBox, &g.pCombine}) {
        if (*p != 0) {
            glDeleteProgram(*p);
            *p = 0;
        }
    }
    g.progsAttempted = false;
    g.progsOk = false;
}

void DestroySSharpenState(NovaFxState::SSharpenState& s, bool purgePrograms) {
    if (!purgePrograms) return;
    for (GLuint* p : {&s.pJunto, &s.pSep, &s.pSum}) {
        if (*p != 0) {
            glDeleteProgram(*p);
            *p = 0;
        }
    }
    s.progsAttempted = false;
    s.progsOk = false;
}

void DestroyUnsharpMaskState(NovaFxState::UnsharpMaskState& u, bool purgePrograms) {
    if (!purgePrograms) return;
    for (GLuint* p : {&u.pDown, &u.pBlur, &u.pCombine}) {
        if (*p != 0) {
            glDeleteProgram(*p);
            *p = 0;
        }
    }
    u.progsAttempted = false;
    u.progsOk = false;
}

void ClearStaticChainCache(GlRunnerState& st) {
    for (auto& kv : st.staticChainCache) {
        if (kv.second.fbo != 0) glDeleteFramebuffers(1, &kv.second.fbo);
        if (kv.second.tex != 0) glDeleteTextures(1, &kv.second.tex);
    }
    st.staticChainCache.clear();
    st.staticChainCacheBytes = 0;
}

void EvictStaticChainCacheIfNeeded(GlRunnerState& st, size_t extraBytes) {
    while (!st.staticChainCache.empty() &&
           (st.staticChainCache.size() >= kMaxStaticChainCacheEntries ||
            st.staticChainCacheBytes + extraBytes > kMaxStaticChainCacheBytes)) {
        auto victimIt = st.staticChainCache.end();
        uint64_t bestSeq = UINT64_MAX;
        for (auto it = st.staticChainCache.begin(); it != st.staticChainCache.end(); ++it) {
            if (it->second.lastUsedSeq < bestSeq) {
                bestSeq = it->second.lastUsedSeq;
                victimIt = it;
            }
        }
        if (victimIt == st.staticChainCache.end()) break;
        if (victimIt->second.fbo != 0) glDeleteFramebuffers(1, &victimIt->second.fbo);
        if (victimIt->second.tex != 0) glDeleteTextures(1, &victimIt->second.tex);
        if (st.staticChainCacheBytes >= victimIt->second.byteSize) {
            st.staticChainCacheBytes -= victimIt->second.byteSize;
        } else {
            st.staticChainCacheBytes = 0;
        }
        st.staticChainCache.erase(victimIt);
    }
}

void ReleaseTraceryDynamicTargets(NovaFxState::TraceryState& tr) {
    auto delFbo = [](GLuint& f) {
        if (f != 0) {
            glDeleteFramebuffers(1, &f);
            f = 0;
        }
    };
    auto delTex = [](GLuint& t) {
        if (t != 0) {
            glDeleteTextures(1, &t);
            t = 0;
        }
    };
    delFbo(tr.fboLinhas);
    delTex(tr.texLinhas);
    tr.linW = 0;
    tr.linH = 0;
    delFbo(tr.fboGrade);
    delTex(tr.texGrade);
    tr.grW = 0;
    tr.grH = 0;
    delTex(tr.texCaixas);
    delTex(tr.texLigacoes);
    tr.ligH = 0;
    delTex(tr.texBlocos);
    tr.blkW = 0;
    tr.blkH = 0;
    delTex(tr.texIndices);
    tr.idxH = 0;
    std::vector<uint8_t>().swap(tr.gradeReadBuf);
}

void DestroyTraceryState(NovaFxState::TraceryState& tr, bool purgePrograms) {
    ReleaseTraceryDynamicTargets(tr);
    if (!purgePrograms) return;
    for (auto& kv : tr.progs) {
        if (kv.second != 0) glDeleteProgram(kv.second);
    }
    tr.progs.clear();
    tr.failedProgs.clear();
    tr.comumGlsl.clear();
    tr.loadedComum = false;
    tr.r32uiUnsupported = false;
    if (tr.fontTex != 0) {
        glDeleteTextures(1, &tr.fontTex);
        tr.fontTex = 0;
    }
    tr.fontAttempted = false;
}

void ReleaseCurveTracerMsaa(NovaFxState::CurveTracerState& ct) {
    ct.msaaOk = false;
    if (ct.msaaFbo != 0) {
        glDeleteFramebuffers(1, &ct.msaaFbo);
        ct.msaaFbo = 0;
    }
    if (ct.msaaColorRbo != 0) {
        glDeleteRenderbuffers(1, &ct.msaaColorRbo);
        ct.msaaColorRbo = 0;
    }
    if (ct.msaaDepthRbo != 0) {
        glDeleteRenderbuffers(1, &ct.msaaDepthRbo);
        ct.msaaDepthRbo = 0;
    }
    ct.msaaW = 0;
    ct.msaaH = 0;
}

void DestroyCurveTracerState(NovaFxState::CurveTracerState& ct, bool purgePrograms) {
    if (ct.fboCinza != 0) {
        glDeleteFramebuffers(1, &ct.fboCinza);
        ct.fboCinza = 0;
    }
    if (ct.texCinza != 0) {
        glDeleteTextures(1, &ct.texCinza);
        ct.texCinza = 0;
    }
    ct.czW = 0;
    ct.czH = 0;
    ReleaseCurveTracerMsaa(ct);
    std::vector<uint8_t>().swap(ct.readBuf);
    std::vector<uint8_t>().swap(ct.grayBuf);
    std::vector<int32_t>().swap(ct.elemIdxBuf);
    if (!purgePrograms) return;
    if (ct.vao != 0) {
        glDeleteVertexArrays(1, &ct.vao);
        ct.vao = 0;
    }
    for (GLuint* b : {&ct.vbo, &ct.ebo}) {
        if (*b != 0) {
            glDeleteBuffers(1, b);
            *b = 0;
        }
    }
    ct.vboCap = 0;
    ct.eboCap = 0;
    for (GLuint* p : {&ct.pCinza, &ct.pLinha, &ct.pFinal}) {
        if (*p != 0) {
            glDeleteProgram(*p);
            *p = 0;
        }
    }
    ct.progsAttempted = false;
    ct.progsOk = false;
}

void DestroyFilmConvertState(NovaFxState::FilmConvertState& fc, bool purgePrograms) {
    if (!purgePrograms) return;
    for (auto& kv : fc.lutTexs) {
        if (kv.second != 0) glDeleteTextures(1, &kv.second);
    }
    fc.lutTexs.clear();
    fc.failedLuts.clear();
    for (auto& kv : fc.grainTexs) {
        if (kv.second.tex != 0) glDeleteTextures(1, &kv.second.tex);
    }
    fc.grainTexs.clear();
    fc.grainTexSeq = 0;
    fc.grainSigs.clear();
    fc.failedGrainSigs.clear();
    fc.grainWindow.clear();
}

void DestroyElement3dState(NovaFxState::Element3dState& e, bool purgePrograms) {
    auto delTex = [](GLuint& id) {
        if (id != 0) {
            glDeleteTextures(1, &id);
            id = 0;
        }
    };
    auto delRbo = [](GLuint& id) {
        if (id != 0) {
            glDeleteRenderbuffers(1, &id);
            id = 0;
        }
    };
    auto delFbo = [](GLuint& id) {
        if (id != 0) {
            glDeleteFramebuffers(1, &id);
            id = 0;
        }
    };
    auto delBuf = [](GLuint& id) {
        if (id != 0) {
            glDeleteBuffers(1, &id);
            id = 0;
        }
    };
    auto delVao = [](GLuint& id) {
        if (id != 0) {
            glDeleteVertexArrays(1, &id);
            id = 0;
        }
    };
    auto delProg = [](GLuint& id) {
        if (id != 0) {
            glDeleteProgram(id);
            id = 0;
        }
    };

    delFbo(e.shadowFbo);
    delTex(e.shadowTexArray);
    delRbo(e.shadowDepthRbo);
    e.shadowFboOk = false;

    delFbo(e.normalFbo);
    delTex(e.normalTex);
    delRbo(e.normalDepthRbo);
    e.normalW = 0;
    e.normalH = 0;

    delFbo(e.ssaoFbo);
    delTex(e.ssaoTex);
    delFbo(e.ssaoBlurHFbo);
    delTex(e.ssaoBlurHTex);
    delFbo(e.ssaoBlurVFbo);
    delTex(e.ssaoBlurVTex);
    e.ssaoW = 0;
    e.ssaoH = 0;

    delFbo(e.mainFbo);
    delRbo(e.mainDepthRbo);
    e.mainLastColorTex = 0;
    e.mainLastCheckedOk = false;
    e.mainW = 0;
    e.mainH = 0;
    delFbo(e.mainMsaaFbo);
    delRbo(e.mainMsaaColorRbo);
    delRbo(e.mainMsaaDepthRbo);
    e.mainMsaaW = 0;
    e.mainMsaaH = 0;
    e.mainMsaaOk = false;

    delFbo(e.iblFbo);
    delFbo(e.iblCopyReadFbo);
    delTex(e.iblRawCubeTex);
    delTex(e.iblCubeTex);
    delTex(e.iblSamplesTex);
    delTex(e.iblEnvTex);
    e.iblEnvW = 0;
    e.iblEnvH = 0;
    e.iblEnvIsCustom = false;
    e.iblCustomActive = false;
    e.iblCustomKey = 0;
    e.iblCachedPreset = -1;
    e.iblReady = false;

    if (!purgePrograms) return;

    delTex(e.whiteTex);
    delTex(e.blackTex);
    delTex(e.flatNormalTex);
    delTex(e.zeroAoTex);
    delTex(e.shadowFallbackTex);
    delTex(e.blackCubeTex);

    delVao(e.quadVao);
    delBuf(e.quadVbo);
    delVao(e.srcVao);
    delBuf(e.srcVbo);
    delVao(e.deformVao);
    delBuf(e.deformVbo);
    delVao(e.renderVao);
    delVao(e.shadowVao);
    delVao(e.normalVao);
    e.renderVaoCache = {};
    e.shadowVaoCache = {};
    e.normalVaoCache = {};
    e.srcVboCap = 0;
    e.deformVboCap = 0;

    delBuf(e.uboShaderState);
    delBuf(e.uboTransform);
    delBuf(e.uboModel);
    delBuf(e.uboMaterial);
    delBuf(e.uboRender);
    delBuf(e.uboLights);

    delProg(e.pFisico);
    delProg(e.pStandard);
    delProg(e.pDeform);
    delProg(e.pSombra);
    delProg(e.pNormalPass);
    delProg(e.pSsao);
    delProg(e.pSsaoBlur);
    delProg(e.pIblCubo);
    delProg(e.pIblFiltro);
    delProg(e.pEnvCopySwizzle);
    delProg(e.pBloomExtract);
    delProg(e.pBloomBlur);
    delProg(e.pBloomComp);
    delProg(e.pDownsample);
    e.progsAttempted = false;
    e.progsOk = false;
    e.deformOk = false;
    e.sombraOk = false;
    e.ssaoOk = false;
    e.iblOk = false;

    e.assetsAttempted = false;
    e.assetsOk = false;
    e.lightPresets.clear();
    e.paramDefaults.clear();
    e.emsDefaults = nova_fx::element3d::EmsDefaults{};
    for (auto& mc : e.meshCache) {
        delBuf(mc.vbo);
    }
    e.meshCache.clear();
    e.meshCacheSeq = 0;
    e.cpuDeformVerts.clear();
}

void TrimStateResources(GlRunnerState& st, bool purgePrograms) {
    std::lock_guard<std::mutex> lock(st.mutex);
    ResetComputeBindings(st.mblooks);
    for (auto it = st.pool.begin(); it != st.pool.end();) {
        if (!(*it)->inUse) {
            DeleteTexBuffer(st, **it);
            it = st.pool.erase(it);
        } else {
            ++it;
        }
    }
    for (auto it = st.fxCache.begin(); it != st.fxCache.end();) {
        ClearEntryHistory(st, it->second);
        ClearEntryState(st, it->second, nullptr, true);
        it = st.fxCache.erase(it);
    }
    st.fxCacheBytes = 0;
    ClearStaticChainCache(st);
    if (purgePrograms) {
        for (auto& kv : st.programs) {
            if (kv.second && kv.second->program != 0) {
                glDeleteProgram(kv.second->program);
            }
        }
        st.programs.clear();
        for (auto& kv : st.procTexs) {
            if (kv.second != 0) glDeleteTextures(1, &kv.second);
        }
        st.procTexs.clear();
        if (st.nodeGrading3DTex != 0) {
            glDeleteTextures(1, &st.nodeGrading3DTex);
            st.nodeGrading3DTex = 0;
            st.nodeGrading3DKey.clear();
        }
        for (auto& kv : st.lut3DCache) {
            if (kv.second.tex != 0) glDeleteTextures(1, &kv.second.tex);
        }
        st.lut3DCache.clear();
        st.lut3DCacheBytes = 0;
        for (auto& kv : st.assetTexCache) {
            if (kv.second.tex != 0) glDeleteTextures(1, &kv.second.tex);
        }
        st.assetTexCache.clear();
        st.assetTexCacheBytes = 0;
        st.failedAssetTexKeys.clear();
    }
    DestroyMbLooksState(st.mblooks, purgePrograms);
    NovaFxState& nf = st.novafx;
    auto delTex = [](GLuint& id) {
        if (id != 0) {
            glDeleteTextures(1, &id);
            id = 0;
        }
    };
    delTex(nf.termosTex);
    nf.termosW = 0;
    nf.termosH = 0;
    nf.termosWrapX = -1;
    nf.termosWrapY = -1;
    delTex(nf.posXTex);
    nf.posXW = 0;
    delTex(nf.posYTex);
    nf.posYH = 0;
    delTex(nf.jpegErrosLumaTex);
    delTex(nf.jpegErrosCromaTex);
    nf.jpegErrosW = 0;
    nf.jpegErrosH = 0;
    nf.hasJpegChave = false;
    if (purgePrograms) {
        for (auto& kv : nf.progs) {
            if (kv.second != 0) glDeleteProgram(kv.second);
        }
        nf.progs.clear();
        nf.failedProgs.clear();
        nf.meiaGlsl.clear(); nf.loadedMeia = false;
        nf.uchromabComumGlsl.clear(); nf.loadedUchromabComum = false;
        nf.warpComumGlsl.clear(); nf.loadedWarpComum = false;
        nf.jpegComumGlsl.clear(); nf.loadedJpegComum = false;
        for (GLuint& lut : nf.vhsLuts) delTex(lut);
        nf.vhsLutsAttempted = false;
        nf.vhsLutsOk = false;
        delTex(nf.hashRuidoTex);
        nf.hashRuidoTexAttempted = false;
        nf.hashRuidoCpuAttempted = false;
        nf.hashRuidoCpuOk = false;
        delTex(nf.jpegDummyLumaTex);
        delTex(nf.jpegDummyCromaTex);
    }
    DestroyRsmbState(nf.rsmb, purgePrograms);
    DestroyGlowAeState(nf.glowAe, purgePrograms);
    DestroySUltraGlowState(nf.sultraglow, purgePrograms);
    DestroySGlowState(nf.sglow, purgePrograms);
    DestroySSharpenState(nf.ssharpen, purgePrograms);
    DestroyUnsharpMaskState(nf.unsharpmask, purgePrograms);
    DestroyTraceryState(nf.tracery, purgePrograms);
    DestroyCurveTracerState(nf.curvetracer, purgePrograms);
    DestroyFilmConvertState(nf.filmconvert, purgePrograms);
    DestroyElement3dState(nf.element3d, purgePrograms);
    nova_fx::saber::DestroySaberState(nf.saber, purgePrograms);
    nova_fx::pixelsort::DestroyPixelSortState(nf.pixelsort, purgePrograms);
    if (purgePrograms && nf.tileContinueProg != 0) {
        glDeleteProgram(nf.tileContinueProg);
        nf.tileContinueProg = 0;
        nf.tileContinueAttempted = false;
    }
    glReleaseShaderCompiler();
}

void DestroyStateResources(GlRunnerState& st) {
    std::lock_guard<std::mutex> lock(st.mutex);
    ResetComputeBindings(st.mblooks);
    for (auto& ptr : st.pool) {
        if (ptr) DeleteTexBuffer(st, *ptr);
    }
    st.pool.clear();
    st.poolBytes = 0;
    for (auto& kv : st.fxCache) {
        ClearEntryHistory(st, kv.second);
        ClearEntryState(st, kv.second, nullptr, true);
    }
    st.fxCache.clear();
    st.fxCacheBytes = 0;
    ClearStaticChainCache(st);
    for (auto& kv : st.programs) {
        if (kv.second && kv.second->program != 0) {
            glDeleteProgram(kv.second->program);
        }
    }
    st.programs.clear();
    for (auto& kv : st.procTexs) {
        if (kv.second != 0) glDeleteTextures(1, &kv.second);
    }
    st.procTexs.clear();
    if (st.nodeGrading3DTex != 0) {
        glDeleteTextures(1, &st.nodeGrading3DTex);
        st.nodeGrading3DTex = 0;
        st.nodeGrading3DKey.clear();
    }
    for (auto& kv : st.lut3DCache) {
        if (kv.second.tex != 0) glDeleteTextures(1, &kv.second.tex);
    }
    st.lut3DCache.clear();
    st.lut3DCacheBytes = 0;
    for (auto& kv : st.assetTexCache) {
        if (kv.second.tex != 0) glDeleteTextures(1, &kv.second.tex);
    }
    st.assetTexCache.clear();
    st.assetTexCacheBytes = 0;
    st.failedAssetTexKeys.clear();
    if (st.unpremulProg != 0) { glDeleteProgram(st.unpremulProg); st.unpremulProg = 0; }
    if (st.premulProg != 0) { glDeleteProgram(st.premulProg); st.premulProg = 0; }
    if (st.copyProg != 0) { glDeleteProgram(st.copyProg); st.copyProg = 0; }
    if (st.looksBlendProg != 0) { glDeleteProgram(st.looksBlendProg); st.looksBlendProg = 0; }
    if (st.whiteFallbackTex != 0) { glDeleteTextures(1, &st.whiteFallbackTex); st.whiteFallbackTex = 0; }
    if (st.transparentFallbackTex != 0) { glDeleteTextures(1, &st.transparentFallbackTex); st.transparentFallbackTex = 0; }
    if (st.blueKeyFallbackTex != 0) { glDeleteTextures(1, &st.blueKeyFallbackTex); st.blueKeyFallbackTex = 0; }
    if (st.blackFallbackTex != 0) { glDeleteTextures(1, &st.blackFallbackTex); st.blackFallbackTex = 0; }
    if (st.noiseFallbackTex != 0) { glDeleteTextures(1, &st.noiseFallbackTex); st.noiseFallbackTex = 0; }
    if (st.simplexFallbackTex != 0) { glDeleteTextures(1, &st.simplexFallbackTex); st.simplexFallbackTex = 0; }
    if (st.lutFallback3DTex != 0) { glDeleteTextures(1, &st.lutFallback3DTex); st.lutFallback3DTex = 0; }
    if (st.mrtFbo != 0) { glDeleteFramebuffers(1, &st.mrtFbo); st.mrtFbo = 0; st.mrtRgba8Verified = false; }
    if (st.vao != 0) { glDeleteVertexArrays(1, &st.vao); st.vao = 0; }
    DestroyMbLooksState(st.mblooks, true);
    {
        NovaFxState& nf = st.novafx;
        auto delTex = [](GLuint& id) {
            if (id != 0) {
                glDeleteTextures(1, &id);
                id = 0;
            }
        };
        for (auto& kv : nf.progs) {
            if (kv.second != 0) glDeleteProgram(kv.second);
        }
        nf.progs.clear();
        nf.failedProgs.clear();
        nf.meiaGlsl.clear(); nf.loadedMeia = false;
        nf.uchromabComumGlsl.clear(); nf.loadedUchromabComum = false;
        nf.warpComumGlsl.clear(); nf.loadedWarpComum = false;
        nf.jpegComumGlsl.clear(); nf.loadedJpegComum = false;
        for (GLuint& lut : nf.vhsLuts) delTex(lut);
        nf.vhsLutsAttempted = false;
        nf.vhsLutsOk = false;
        delTex(nf.hashRuidoTex);
        nf.hashRuidoTexAttempted = false;
        nf.hashRuidoCpuAttempted = false;
        nf.hashRuidoCpuOk = false;
        delTex(nf.termosTex);
        nf.termosW = 0; nf.termosH = 0; nf.termosWrapX = -1; nf.termosWrapY = -1;
        delTex(nf.posXTex); nf.posXW = 0;
        delTex(nf.posYTex); nf.posYH = 0;
        delTex(nf.jpegErrosLumaTex);
        delTex(nf.jpegErrosCromaTex);
        nf.jpegErrosW = 0; nf.jpegErrosH = 0;
        nf.hasJpegChave = false;
        delTex(nf.jpegDummyLumaTex);
        delTex(nf.jpegDummyCromaTex);
        DestroyRsmbState(nf.rsmb, true);
        DestroyGlowAeState(nf.glowAe, true);
        DestroySUltraGlowState(nf.sultraglow, true);
        DestroySGlowState(nf.sglow, true);
        DestroySSharpenState(nf.ssharpen, true);
        DestroyUnsharpMaskState(nf.unsharpmask, true);
        DestroyTraceryState(nf.tracery, true);
        DestroyCurveTracerState(nf.curvetracer, true);
        DestroyFilmConvertState(nf.filmconvert, true);
        DestroyElement3dState(nf.element3d, true);
        nova_fx::saber::DestroySaberState(nf.saber, true);
        nova_fx::pixelsort::DestroyPixelSortState(nf.pixelsort, true);
        if (nf.tileContinueProg != 0) {
            glDeleteProgram(nf.tileContinueProg);
            nf.tileContinueProg = 0;
            nf.tileContinueAttempted = false;
        }
    }
    glReleaseShaderCompiler();
}

void PurgeGlXmlEffectResources(const std::string& defId) {
    GlRunnerState& st = GetState();
    std::lock_guard<std::mutex> lock(st.mutex);
    ResetComputeBindings(st.mblooks);
    const std::string prefix = defId + "#p";
    for (auto it = st.programs.begin(); it != st.programs.end();) {
        if (it->first == defId || it->first.compare(0, prefix.size(), prefix) == 0) {
            if (it->second && it->second->program != 0) {
                glDeleteProgram(it->second->program);
            }
            it = st.programs.erase(it);
        } else {
            ++it;
        }
    }
    for (auto it = st.fxCache.begin(); it != st.fxCache.end();) {
        if (it->second.effectId == defId) {
            ClearEntryHistory(st, it->second);
            ClearEntryState(st, it->second, nullptr, true);
            it = st.fxCache.erase(it);
        } else {
            ++it;
        }
    }
    for (auto it = st.pool.begin(); it != st.pool.end();) {
        if (!(*it)->inUse) {
            DeleteTexBuffer(st, **it);
            it = st.pool.erase(it);
        } else {
            ++it;
        }
    }
    if (st.nodeGrading3DTex != 0) {
        glDeleteTextures(1, &st.nodeGrading3DTex);
        st.nodeGrading3DTex = 0;
        st.nodeGrading3DKey.clear();
    }
    glReleaseShaderCompiler();
}

const char* kFullscreenVert = R"(#version 300 es
out vec2 acScreenNorm;
void main() {
    vec2 pos = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
    acScreenNorm = pos;
    gl_Position = vec4(pos * 2.0 - 1.0, 0.0, 1.0);
}
)";

const char* kUnpremulFrag = R"(#version 300 es
precision highp float;
in vec2 acScreenNorm;
out vec4 fragColor;
uniform sampler2D uTex;
void main() {
    ivec2 sz = textureSize(uTex, 0);
    ivec2 p = clamp(ivec2(gl_FragCoord.xy), ivec2(0), max(sz - 1, ivec2(0)));
    vec4 c = texelFetch(uTex, p, 0);
    if (c.a > 1e-5) {
        fragColor = vec4(c.rgb / c.a, c.a);
    } else {
        fragColor = vec4(0.0);
    }
}
)";

const char* kPremulFrag = R"(#version 300 es
precision highp float;
in vec2 acScreenNorm;
out vec4 fragColor;
uniform sampler2D uTex;
void main() {
    ivec2 sz = textureSize(uTex, 0);
    ivec2 p = clamp(ivec2(gl_FragCoord.xy), ivec2(0), max(sz - 1, ivec2(0)));
    vec4 c = texelFetch(uTex, p, 0);
    c = mix(c, vec4(0.0), isnan(c));
    c = mix(c, vec4(0.0), isinf(c));
    c = clamp(c, 0.0, 1.0);
    fragColor = vec4(c.rgb * c.a, c.a);
}
)";

const char* kCopyFrag = R"(#version 300 es
precision highp float;
in vec2 acScreenNorm;
out vec4 fragColor;
uniform sampler2D uTex;
void main() {
    fragColor = texture(uTex, acScreenNorm);
}
)";

const char* kLooksBlendFrag = R"(#version 300 es
precision highp float;
in vec2 acScreenNorm;
out vec4 fragColor;
uniform sampler2D uEntry;
uniform sampler2D uCur;
uniform float uStrength;
vec3 toLin(vec3 c) {
    c = max(c, vec3(0.0));
    return mix(c / 12.92, pow(max((c + 0.055) / 1.055, vec3(1e-6)), vec3(2.4)), step(vec3(0.04045), c));
}
vec3 toSrgb(vec3 c) {
    c = max(c, vec3(0.0));
    return clamp(mix(c * 12.92, 1.055 * pow(max(c, vec3(1e-6)), vec3(1.0 / 2.4)) - 0.055, step(vec3(0.0031308), c)), 0.0, 1.0);
}
void main() {
    vec4 a = texture(uEntry, acScreenNorm);
    vec4 b = texture(uCur, acScreenNorm);
    a = mix(a, vec4(0.0), isnan(a));
    a = mix(a, vec4(0.0), isinf(a));
    b = mix(b, vec4(0.0), isnan(b));
    b = mix(b, vec4(0.0), isinf(b));
    float s = clamp(uStrength, 0.0, 1.0);
    vec3 outLin = mix(toLin(a.rgb), toLin(b.rgb), s);
    fragColor = vec4(toSrgb(outLin), clamp(mix(a.a, b.a, s), 0.0, 1.0));
}
)";

std::string TrimAndTruncateLog(const std::string& raw, size_t maxLen = 180) {
    size_t end = raw.size();
    while (end > 0 && (raw[end - 1] == '\0' || raw[end - 1] == '\n' || raw[end - 1] == '\r' || raw[end - 1] == ' ')) {
        --end;
    }
    std::string clean = raw.substr(0, end);
    if (clean.size() > maxLen) {
        clean.resize(maxLen);
    }
    return clean;
}

GLuint CompileShader(GLenum type, const char* src, const char* label) {
    GLuint shader = glCreateShader(type);
    if (!shader) {
        SetXmlFxError(std::string("glCreateShader failed (") + label + ")");
        return 0;
    }
    glShaderSource(shader, 1, &src, nullptr);
    glCompileShader(shader);
    GLint ok = 0;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        GLint len = 0;
        glGetShaderiv(shader, GL_INFO_LOG_LENGTH, &len);
        std::string log(len > 0 ? len : 1, '\0');
        if (len > 0) glGetShaderInfoLog(shader, len, nullptr, &log[0]);
        std::string shortLog = TrimAndTruncateLog(log, 180);
        LOGE("Shader compile failed (%s): %s", label, shortLog.c_str());
        SetXmlFxError(std::string("Shader compile failed (") + label + "): " + shortLog);
        glDeleteShader(shader);
        return 0;
    }
    return shader;
}

GLuint LinkProgram(const char* vertSrc, const char* fragSrc, const char* label) {
    GLuint vs = CompileShader(GL_VERTEX_SHADER, vertSrc, label);
    if (!vs) return 0;
    GLuint fs = CompileShader(GL_FRAGMENT_SHADER, fragSrc, label);
    if (!fs) {
        glDeleteShader(vs);
        return 0;
    }
    GLuint prog = glCreateProgram();
    if (!prog) {
        glDeleteShader(vs);
        glDeleteShader(fs);
        SetXmlFxError(std::string("glCreateProgram failed (") + label + ")");
        return 0;
    }
    glAttachShader(prog, vs);
    glAttachShader(prog, fs);
    glLinkProgram(prog);
    glDetachShader(prog, vs);
    glDetachShader(prog, fs);
    glDeleteShader(vs);
    glDeleteShader(fs);
    GLint ok = 0;
    glGetProgramiv(prog, GL_LINK_STATUS, &ok);
    if (!ok) {
        GLint len = 0;
        glGetProgramiv(prog, GL_INFO_LOG_LENGTH, &len);
        std::string log(len > 0 ? len : 1, '\0');
        if (len > 0) glGetProgramInfoLog(prog, len, nullptr, &log[0]);
        std::string shortLog = TrimAndTruncateLog(log, 180);
        LOGE("Program link failed (%s): %s", label, shortLog.c_str());
        SetXmlFxError(std::string("Program link failed (") + label + "): " + shortLog);
        glDeleteProgram(prog);
        return 0;
    }
    return prog;
}

bool EnsureCommonResources(GlRunnerState& st) {
    if (!st.vao) {
        glGenVertexArrays(1, &st.vao);
        if (!st.vao) {
            SetXmlFxError("glGenVertexArrays failed");
            return false;
        }
    }
    if (!st.mrtFbo) {
        glGenFramebuffers(1, &st.mrtFbo);
    }
    if (!st.unpremulProg) {
        st.unpremulProg = LinkProgram(kFullscreenVert, kUnpremulFrag, "unpremul");
        if (!st.unpremulProg) return false;
        st.unpremulTexLoc = glGetUniformLocation(st.unpremulProg, "uTex");
    }
    if (!st.premulProg) {
        st.premulProg = LinkProgram(kFullscreenVert, kPremulFrag, "premul");
        if (!st.premulProg) return false;
        st.premulTexLoc = glGetUniformLocation(st.premulProg, "uTex");
    }
    if (!st.copyProg) {
        st.copyProg = LinkProgram(kFullscreenVert, kCopyFrag, "copy");
        if (!st.copyProg) return false;
        st.copyTexLoc = glGetUniformLocation(st.copyProg, "uTex");
    }
    if (!st.looksBlendProg) {
        st.looksBlendProg = LinkProgram(kFullscreenVert, kLooksBlendFrag, "looksBlend");
        if (!st.looksBlendProg) return false;
        st.looksBlendEntryLoc = glGetUniformLocation(st.looksBlendProg, "uEntry");
        st.looksBlendCurLoc = glGetUniformLocation(st.looksBlendProg, "uCur");
        st.looksBlendStrengthLoc = glGetUniformLocation(st.looksBlendProg, "uStrength");
    }
    if (!st.whiteFallbackTex) {
        const uint8_t whitePx[4] = {255, 255, 255, 255};
        glGenTextures(1, &st.whiteFallbackTex);
        glBindTexture(GL_TEXTURE_2D, st.whiteFallbackTex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, whitePx);
    }
    if (!st.transparentFallbackTex) {
        const uint8_t zeroPx[4] = {0, 0, 0, 0};
        glGenTextures(1, &st.transparentFallbackTex);
        glBindTexture(GL_TEXTURE_2D, st.transparentFallbackTex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, zeroPx);
    }
    if (!st.blueKeyFallbackTex) {
        // VHS camcorder OSD chromakey background (25, 49, 229) so missing plates key out cleanly.
        const uint8_t bluePx[4] = {25, 49, 229, 255};
        glGenTextures(1, &st.blueKeyFallbackTex);
        glBindTexture(GL_TEXTURE_2D, st.blueKeyFallbackTex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, bluePx);
    }
    if (!st.blackFallbackTex) {
        const uint8_t blackPx[4] = {0, 0, 0, 255};
        glGenTextures(1, &st.blackFallbackTex);
        glBindTexture(GL_TEXTURE_2D, st.blackFallbackTex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, blackPx);
    }
    if (!st.noiseFallbackTex) {
        constexpr int kNoiseSize = 256;
        std::vector<uint8_t> noiseData(static_cast<size_t>(kNoiseSize) * kNoiseSize * 4);
        uint32_t rng = 0x9E3779B9u;
        for (size_t i = 0; i < noiseData.size(); ++i) {
            rng ^= rng << 13;
            rng ^= rng >> 17;
            rng ^= rng << 5;
            noiseData[i] = static_cast<uint8_t>(rng >> 24);
        }
        glGenTextures(1, &st.noiseFallbackTex);
        glBindTexture(GL_TEXTURE_2D, st.noiseFallbackTex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, kNoiseSize, kNoiseSize, 0, GL_RGBA, GL_UNSIGNED_BYTE, noiseData.data());
    }
    if (!st.simplexFallbackTex) {
        constexpr int kSize = 256;
        constexpr int kRows = 4;
        std::vector<uint8_t> simData(static_cast<size_t>(kSize) * kRows * 4, 0);
        // Row 0 & 1: 256 valid IEEE-754 float simplex gradients in [-1, 1] (bytes 0..2 in row 0 RGB, byte 3 in row 1 R)
        // Row 2: 256-entry permutation table (0..255) in R
        uint32_t rng = 0x517CC1B7u;
        std::vector<uint8_t> perm(kSize);
        for (int i = 0; i < kSize; ++i) perm[i] = static_cast<uint8_t>(i);
        for (int i = kSize - 1; i > 0; --i) {
            rng ^= rng << 13;
            rng ^= rng >> 17;
            rng ^= rng << 5;
            int j = static_cast<int>(rng % static_cast<uint32_t>(i + 1));
            std::swap(perm[i], perm[j]);
        }
        for (int i = 0; i < kSize; ++i) {
            rng ^= rng << 13;
            rng ^= rng >> 17;
            rng ^= rng << 5;
            float g = (static_cast<float>(rng & 0xFFFFu) / 32767.5f) - 1.0f;
            uint32_t bits = 0;
            std::memcpy(&bits, &g, sizeof(bits));
            const size_t r0 = static_cast<size_t>(i) * 4;
            const size_t r1 = (static_cast<size_t>(kSize) + i) * 4;
            const size_t r2 = (static_cast<size_t>(2 * kSize) + i) * 4;
            simData[r0 + 0] = static_cast<uint8_t>(bits & 0xFFu);
            simData[r0 + 1] = static_cast<uint8_t>((bits >> 8) & 0xFFu);
            simData[r0 + 2] = static_cast<uint8_t>((bits >> 16) & 0xFFu);
            simData[r0 + 3] = 255;
            simData[r1 + 0] = static_cast<uint8_t>((bits >> 24) & 0xFFu);
            simData[r1 + 3] = 255;
            simData[r2 + 0] = perm[i];
            simData[r2 + 3] = 255;
        }
        glGenTextures(1, &st.simplexFallbackTex);
        glBindTexture(GL_TEXTURE_2D, st.simplexFallbackTex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, kSize, kRows, 0, GL_RGBA, GL_UNSIGNED_BYTE, simData.data());
    }
    if (!st.lutFallback3DTex) {
        const uint8_t neutralPx[4] = {0, 0, 0, 255};
        glGenTextures(1, &st.lutFallback3DTex);
        glBindTexture(GL_TEXTURE_3D, st.lutFallback3DTex);
        glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);
        glTexImage3D(GL_TEXTURE_3D, 0, GL_RGBA8, 1, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, neutralPx);
        glBindTexture(GL_TEXTURE_3D, 0);
    }
    glBindTexture(GL_TEXTURE_2D, 0);
    return true;
}

GLuint UploadRgba8Tex(int w, int h, GLenum filter, GLenum wrap, const uint8_t* data) {
    GLuint tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, static_cast<GLint>(filter));
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, static_cast<GLint>(filter));
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, static_cast<GLint>(wrap));
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, static_cast<GLint>(wrap));
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, data);
    glBindTexture(GL_TEXTURE_2D, 0);
    return tex;
}

float SmoothValueNoise1D(uint32_t seed, float u) {
    auto hashF = [&](int i) -> float {
        uint32_t x = static_cast<uint32_t>(i) * 0x9E3779B1u ^ seed * 0x85EBCA77u;
        x ^= x >> 15;
        x *= 0x2C1B3C6Du;
        x ^= x >> 12;
        return static_cast<float>(x & 0xFFFFu) / 32767.5f - 1.0f;
    };
    float sum = 0.0f;
    float amp = 0.55f;
    float freq = 1.6f;
    for (int oct = 0; oct < 4; ++oct) {
        const float x = u * freq;
        const int i0 = static_cast<int>(std::floor(x));
        const float f = x - static_cast<float>(i0);
        const float s = f * f * (3.0f - 2.0f * f);
        sum += amp * (hashF(i0) + (hashF(i0 + 1) - hashF(i0)) * s);
        freq *= 2.03f;
        amp *= 0.45f;
    }
    return std::clamp(sum, -1.0f, 1.0f);
}

void Write16BitNoiseSegment(
    std::vector<uint8_t>& buf,
    int stride,
    int startRow,
    int count,
    float rangeLimit,
    uint32_t seed) {
    for (int i = 0; i < count; ++i) {
        const float u = static_cast<float>(i) / 16.0f;
        const float v = SmoothValueNoise1D(seed, u) * (rangeLimit * 0.96f);
        const float norm = std::clamp((v / rangeLimit + 1.0f) * 0.5f, 0.0f, 1.0f);
        const uint32_t q = static_cast<uint32_t>(std::lround(norm * 65535.0f));
        const int x = i % stride;
        const int y = startRow + i / stride;
        const size_t idx = (static_cast<size_t>(y) * stride + x) * 4;
        buf[idx + 0] = static_cast<uint8_t>((q >> 8) & 0xFFu);
        buf[idx + 1] = static_cast<uint8_t>(q & 0xFFu);
        buf[idx + 2] = 0;
        buf[idx + 3] = 255;
    }
}

GLuint GetOrCreateProcTex(GlRunnerState& st, GlXmlProcTexKind kind) {
    if (kind == GlXmlProcTexKind::None) return st.noiseFallbackTex;
    if (kind == GlXmlProcTexKind::SimplexTable) return st.simplexFallbackTex;
    const int key = static_cast<int>(kind);
    if (auto it = st.procTexs.find(key); it != st.procTexs.end() && it->second != 0) {
        return it->second;
    }

    GLuint tex = 0;
    constexpr float kPi = 3.14159265358979323846f;
    switch (kind) {
        case GlXmlProcTexKind::FilmDamageTabelas: {
            constexpr int W = 256, H = 8;
            std::vector<uint8_t> data(static_cast<size_t>(W) * H * 4, 255);
            uint32_t rng = 0x6D2B79F5u;
            auto nextU32 = [&]() -> uint32_t {
                rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5;
                return rng;
            };
            auto put32 = [&](int x, int row, uint32_t val) {
                const size_t r0 = (static_cast<size_t>(row) * W + x) * 4;
                const size_t r1 = (static_cast<size_t>(row + 1) * W + x) * 4;
                data[r0 + 0] = static_cast<uint8_t>(val & 0xFFu);
                data[r0 + 1] = static_cast<uint8_t>((val >> 8) & 0xFFu);
                data[r0 + 2] = static_cast<uint8_t>((val >> 16) & 0xFFu);
                data[r1 + 0] = static_cast<uint8_t>((val >> 24) & 0xFFu);
            };
            for (int x = 0; x < W; ++x) {
                put32(x, 0, nextU32());
                float ini = static_cast<float>(nextU32() & 0xFFFFu) / 6553.5f;
                float comp = 0.05f + static_cast<float>(nextU32() & 0xFFFFu) / 65535.0f * 0.45f;
                uint32_t iniBits = 0, compBits = 0;
                std::memcpy(&iniBits, &ini, 4);
                std::memcpy(&compBits, &comp, 4);
                put32(x, 2, iniBits);
                put32(x, 4, compBits);
                put32(x, 6, nextU32());
            }
            tex = UploadRgba8Tex(W, H, GL_NEAREST, GL_REPEAT, data.data());
            break;
        }
        case GlXmlProcTexKind::FilmDamageStain:
        case GlXmlProcTexKind::FilmDamageDust:
        case GlXmlProcTexKind::FilmDamageHair:
        case GlXmlProcTexKind::FilmDamageScratch: {
            constexpr int W = 256, H = 256, Cell = 32;
            std::vector<uint8_t> data(static_cast<size_t>(W) * H * 4, 0);
            uint32_t rng = 0x12345678u + static_cast<uint32_t>(key) * 0x9E3779B9u;
            auto nextF = [&]() -> float {
                rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5;
                return static_cast<float>(rng & 0xFFFFu) / 65535.0f;
            };
            for (int cy = 0; cy < 8; ++cy) {
                for (int cx = 0; cx < 8; ++cx) {
                    const float p0x = 0.25f + 0.5f * nextF();
                    const float p0y = 0.25f + 0.5f * nextF();
                    const float rx = 0.14f + 0.22f * nextF();
                    const float ry = 0.14f + 0.22f * nextF();
                    const float ang = nextF() * kPi;
                    const float ca = std::cos(ang), sa = std::sin(ang);
                    for (int py = 0; py < Cell; ++py) {
                        for (int px = 0; px < Cell; ++px) {
                            const float u = (px + 0.5f) / Cell;
                            const float v = (py + 0.5f) / Cell;
                            const float dx = u - p0x;
                            const float dy = v - p0y;
                            float alpha = 0.0f;
                            if (kind == GlXmlProcTexKind::FilmDamageStain) {
                                const float lx = (dx * ca + dy * sa) / rx;
                                const float ly = (-dx * sa + dy * ca) / ry;
                                const float r = std::sqrt(lx * lx + ly * ly);
                                const float edge = 1.0f - std::clamp((r - 0.55f) / 0.45f, 0.0f, 1.0f);
                                alpha = edge * edge * (0.45f + 0.45f * std::max(0.0f, r));
                            } else if (kind == GlXmlProcTexKind::FilmDamageDust) {
                                const float r = std::sqrt(dx * dx + dy * dy);
                                alpha = std::exp(-r * r * 140.0f);
                                const float d2 = std::hypot(u - (0.3f + 0.4f * ry), v - (0.3f + 0.4f * rx));
                                alpha = std::max(alpha, std::exp(-d2 * d2 * 220.0f) * 0.85f);
                            } else if (kind == GlXmlProcTexKind::FilmDamageHair) {
                                const float lx = dx * ca + dy * sa;
                                const float ly = -dx * sa + dy * ca;
                                const float curve = ly - 0.18f * std::sin(lx * 7.5f + ang);
                                const float d = std::fabs(curve);
                                const float endFade = std::clamp(1.0f - std::fabs(lx) / 0.42f, 0.0f, 1.0f);
                                alpha = std::exp(-d * d * 2400.0f) * endFade;
                            } else {
                                const float tilt = (rx - 0.25f) * 0.18f;
                                const float d = std::fabs((u - p0x) - (v - 0.5f) * tilt);
                                const float endFade = std::clamp(1.0f - std::fabs(v - 0.5f) / 0.48f, 0.0f, 1.0f);
                                alpha = std::exp(-d * d * 2600.0f) * endFade;
                            }
                            const uint8_t b = static_cast<uint8_t>(std::lround(std::clamp(alpha, 0.0f, 1.0f) * 255.0f));
                            const size_t idx = (static_cast<size_t>(cy * Cell + py) * W + (cx * Cell + px)) * 4;
                            data[idx + 0] = b;
                            data[idx + 1] = b;
                            data[idx + 2] = b;
                            data[idx + 3] = 255;
                        }
                    }
                }
            }
            tex = UploadRgba8Tex(W, H, GL_LINEAR, GL_CLAMP_TO_EDGE, data.data());
            break;
        }
        case GlXmlProcTexKind::SShake: {
            constexpr int W = 1024, H = 62;
            static const int kStartRow[20] = {0, 17, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 49, 54, 55, 56, 58, 60, 61};
            static const int kCount[20] = {16385, 16385, 513, 513, 513, 513, 513, 513, 513, 513, 513, 513, 4097, 4097, 513, 513, 1025, 1025, 513, 513};
            std::vector<uint8_t> data(static_cast<size_t>(W) * H * 4, 0);
            for (int t = 0; t < 20; ++t) {
                Write16BitNoiseSegment(data, W, kStartRow[t], kCount[t], 0.91f, 0xA1B2C3D4u + static_cast<uint32_t>(t) * 19937u);
            }
            tex = UploadRgba8Tex(W, H, GL_NEAREST, GL_CLAMP_TO_EDGE, data.data());
            break;
        }
        case GlXmlProcTexKind::SFlicker: {
            constexpr int W = 1024, H = 132, kCount = 32769;
            std::vector<uint8_t> data(static_cast<size_t>(W) * H * 4, 0);
            for (int t = 0; t < 4; ++t) {
                Write16BitNoiseSegment(data, W, t * 33, kCount, 0.94f, 0x5EED1234u + static_cast<uint32_t>(t) * 7919u);
            }
            tex = UploadRgba8Tex(W, H, GL_NEAREST, GL_CLAMP_TO_EDGE, data.data());
            break;
        }
        case GlXmlProcTexKind::BccGlint: {
            constexpr int W = 768, H = 512;
            std::vector<uint8_t> data(static_cast<size_t>(W) * H * 4, 0);
            for (int t = 0; t < 3; ++t) {
                const int baseH = (t == 2) ? 256 : 512;
                for (int l = 0; l < 8; ++l) {
                    const int ox = 256 * t + 256 - (256 >> l);
                    const int mw = std::max(1, 256 >> l);
                    const int mh = std::max(1, baseH >> l);
                    for (int y = 0; y < mh; ++y) {
                        const float v = (y + 0.5f) / static_cast<float>(mh);
                        for (int x = 0; x < mw; ++x) {
                            const float u = (x + 0.5f) / static_cast<float>(mw);
                            float val = 0.0f;
                            if (t == 0) {
                                const float dx = (u - 0.5f) * 2.0f;
                                const float dy = (v - 0.5f) * 2.0f;
                                val = std::exp(-dx * dx * 5.0f) * std::max(0.0f, 1.0f - std::fabs(dy));
                                val = std::pow(val, 1.15f);
                            } else if (t == 1) {
                                const float halfW = std::max(0.03f, 0.5f * (1.0f - v));
                                const float dx = (u - 0.5f) / halfW;
                                val = std::exp(-dx * dx * 2.6f) * std::sin(std::clamp(v, 0.0f, 1.0f) * kPi);
                            } else {
                                const float dx = (u - 0.5f) * 2.0f;
                                const float dy = (v - 0.5f) * 2.0f;
                                const float r2 = dx * dx + dy * dy;
                                val = std::exp(-r2 * 4.5f) * std::max(0.0f, 1.0f - std::sqrt(r2));
                            }
                            const uint8_t b = static_cast<uint8_t>(std::lround(std::clamp(val, 0.0f, 1.0f) * 255.0f));
                            const size_t idx = (static_cast<size_t>(y) * W + (ox + x)) * 4;
                            data[idx + 0] = b;
                            data[idx + 1] = b;
                            data[idx + 2] = b;
                            data[idx + 3] = 255;
                        }
                    }
                }
            }
            tex = UploadRgba8Tex(W, H, GL_LINEAR, GL_CLAMP_TO_EDGE, data.data());
            break;
        }
        case GlXmlProcTexKind::BccDbGraus: {
            constexpr int W = 5, H = 1081;
            std::vector<uint8_t> data(static_cast<size_t>(W) * H * 4, 255);
            for (int deg = -360; deg <= 720; ++deg) {
                const int row = deg + 360;
                const float rad = static_cast<float>(deg) * 0.017453294f;
                const float vals[3] = {std::cos(rad), std::sin(rad), std::tan(rad)};
                uint8_t bytes[12] = {};
                std::memcpy(bytes, vals, 12);
                for (int tx = 0; tx < 4; ++tx) {
                    const size_t idx = (static_cast<size_t>(row) * W + tx) * 4;
                    data[idx + 0] = bytes[tx * 3 + 0];
                    data[idx + 1] = bytes[tx * 3 + 1];
                    data[idx + 2] = bytes[tx * 3 + 2];
                }
            }
            tex = UploadRgba8Tex(W, H, GL_NEAREST, GL_CLAMP_TO_EDGE, data.data());
            break;
        }
        case GlXmlProcTexKind::AeWaveWarp: {
            constexpr int W = 512, H = 15;
            std::vector<uint8_t> data(static_cast<size_t>(W) * H * 4, 255);
            auto putTres = [&](int x, int y, int32_t v) {
                const uint32_t u = static_cast<uint32_t>(v + 65536);
                const size_t idx = (static_cast<size_t>(y) * W + x) * 4;
                data[idx + 0] = static_cast<uint8_t>(u & 0xFFu);
                data[idx + 1] = static_cast<uint8_t>((u >> 8) & 0xFFu);
                data[idx + 2] = static_cast<uint8_t>((u >> 16) & 0xFFu);
            };
            double noiseWave[256] = {};
            uint64_t pm = 17245;
            for (int i = 0; i < 256; ++i) {
                pm = (pm * 16807ULL) % 2147483647ULL;
                noiseWave[i] = (static_cast<double>(pm) / 2147483647.0) * 2.0 - 1.0;
            }
            double smoothWave[256];
            std::memcpy(smoothWave, noiseWave, sizeof(smoothWave));
            for (int pass = 0; pass < 10; ++pass) {
                double next[256];
                for (int i = 0; i < 256; ++i) {
                    next[i] = (smoothWave[(i + 255) & 255] + smoothWave[i] + smoothWave[(i + 1) & 255]) / 3.0;
                }
                std::memcpy(smoothWave, next, sizeof(smoothWave));
            }
            for (int i = 0; i < 256; ++i) {
                const double t = static_cast<double>(i) / 256.0;
                const double tri = t < 0.25 ? 4.0 * t : (t < 0.75 ? 2.0 - 4.0 * t : 4.0 * t - 4.0);
                const double uc = 2.0 * t - 1.0;
                const double cir = (t < 0.5)
                    ? std::sqrt(std::max(0.0, 1.0 - (4.0 * t - 1.0) * (4.0 * t - 1.0)))
                    : -std::sqrt(std::max(0.0, 1.0 - (4.0 * (t - 0.5) - 1.0) * (4.0 * (t - 0.5) - 1.0)));
                const double semi = std::sqrt(std::max(0.0, 1.0 - uc * uc));
                const double uncirc = 1.0 - semi;
                const double w[9] = {
                    std::sin(2.0 * kPi * t),
                    t < 0.5 ? 1.0 : -1.0,
                    tri,
                    1.0 - 2.0 * t,
                    cir,
                    semi,
                    uncirc,
                    noiseWave[i],
                    smoothWave[i],
                };
                for (int wt = 0; wt < 9; ++wt) {
                    putTres(i, wt, static_cast<int32_t>(std::llround(w[wt] * 65536.0)));
                }
            }
            auto putDupla = [&](int x, int y, double val) {
                const bool neg = val < 0.0;
                const uint64_t m = static_cast<uint64_t>(std::llround(std::fabs(val) * static_cast<double>(1ULL << 53)));
                const size_t idx0 = (static_cast<size_t>(y) * W + x) * 4;
                const size_t idx1 = (static_cast<size_t>(y) * W + x + 1) * 4;
                const size_t idx2 = (static_cast<size_t>(y) * W + x + 2) * 4;
                data[idx0 + 0] = static_cast<uint8_t>(m & 0xFFu);
                data[idx0 + 1] = static_cast<uint8_t>((m >> 8) & 0xFFu);
                data[idx0 + 2] = static_cast<uint8_t>((m >> 16) & 0xFFu);
                data[idx1 + 0] = static_cast<uint8_t>((m >> 24) & 0xFFu);
                data[idx1 + 1] = static_cast<uint8_t>((m >> 32) & 0xFFu);
                data[idx1 + 2] = static_cast<uint8_t>((m >> 40) & 0xFFu);
                data[idx2 + 0] = static_cast<uint8_t>((m >> 48) & 0xFFu);
                data[idx2 + 1] = neg ? 1u : 0u;
                data[idx2 + 2] = 0;
            };
            for (int g = 0; g < 360; ++g) {
                const int y = 9 + g / 64;
                const int x0 = (g % 64) * 8;
                const double rad = static_cast<double>(g - 90) * (3.14159265358979323846 / 180.0);
                const double s = std::sin(rad);
                const double c = std::cos(rad);
                putTres(x0 + 0, y, static_cast<int32_t>(std::llround(s * 65536.0)));
                putTres(x0 + 1, y, static_cast<int32_t>(std::llround(c * 65536.0)));
                putDupla(x0 + 2, y, s);
                putDupla(x0 + 5, y, c);
            }
            tex = UploadRgba8Tex(W, H, GL_NEAREST, GL_CLAMP_TO_EDGE, data.data());
            break;
        }
        case GlXmlProcTexKind::AeBrightnessContrast: {
            constexpr int W = 256, H = 47;
            std::vector<uint8_t> data(static_cast<size_t>(W) * H * 4, 255);
            for (int row = 0; row < 31; ++row) {
                const float br = -150.0f + static_cast<float>(row) * 10.0f;
                const float p = std::pow(2.0f, std::fabs(br) / 75.0f);
                for (int i = 0; i < W; ++i) {
                    const float v = static_cast<float>(i) / 255.0f;
                    float o = v;
                    if (br > 0.0f) {
                        o = 1.0f - std::pow(std::max(0.0f, 1.0f - v), p);
                    } else if (br < 0.0f) {
                        o = std::pow(v, p);
                    }
                    const uint8_t b = static_cast<uint8_t>(std::lround(std::clamp(o, 0.0f, 1.0f) * 255.0f));
                    const size_t idx = (static_cast<size_t>(row) * W + i) * 4;
                    data[idx + 0] = b; data[idx + 1] = b; data[idx + 2] = b;
                }
            }
            for (int row = 0; row < 16; ++row) {
                const float ct = -50.0f + static_cast<float>(row) * 10.0f;
                for (int i = 0; i < W; ++i) {
                    const float v = static_cast<float>(i) / 255.0f;
                    float o = v;
                    if (ct > 0.0f) {
                        const float p = 1.0f + (ct / 100.0f) * 1.6f;
                        o = (v < 0.5f)
                            ? 0.5f * std::pow(2.0f * v, p)
                            : 1.0f - 0.5f * std::pow(2.0f * (1.0f - v), p);
                    } else if (ct < 0.0f) {
                        o = 0.5f + (v - 0.5f) * (1.0f + ct / 100.0f);
                    }
                    const uint8_t b = static_cast<uint8_t>(std::lround(std::clamp(o, 0.0f, 1.0f) * 255.0f));
                    const size_t idx = (static_cast<size_t>(31 + row) * W + i) * 4;
                    data[idx + 0] = b; data[idx + 1] = b; data[idx + 2] = b;
                }
            }
            tex = UploadRgba8Tex(W, H, GL_NEAREST, GL_CLAMP_TO_EDGE, data.data());
            break;
        }
        default:
            return st.noiseFallbackTex;
    }

    if (tex != 0) {
        st.procTexs[key] = tex;
        return tex;
    }
    return st.noiseFallbackTex;
}

std::mutex& OptionalAssetRootMutex() {
    static std::mutex m;
    return m;
}

std::string& OptionalAssetRootPath() {
    static std::string p;
    return p;
}

bool FileExistsRegular(const std::string& fullPath) {
    struct stat sb{};
    return stat(fullPath.c_str(), &sb) == 0 && S_ISREG(sb.st_mode);
}

GLuint GetOrLoadFilmConvertLutTex(NovaFxState::FilmConvertState& fc, int rawStock) {
    const int stock = nova_fx::ClampI(rawStock, 0, nova_fx::filmconvert::kNumStocks - 1);
    if (auto it = fc.lutTexs.find(stock); it != fc.lutTexs.end()) {
        return it->second;
    }
    if (fc.failedLuts.find(stock) != fc.failedLuts.end()) {
        return 0;
    }
    char pathBuf[64];
    std::snprintf(pathBuf, sizeof(pathBuf), "filmconvert/lut/%02d.bin", stock + 1);
    std::vector<uint8_t> bytes;
    if (!ReadAssetBytes(pathBuf, bytes)) {
        fc.failedLuts.insert(stock);
        return 0;
    }
    int dim = 0;
    size_t compLen = 0;
    if (!nova_fx::filmconvert::ParseLutHeader(bytes.data(), bytes.size(), dim, compLen)) {
        fc.failedLuts.insert(stock);
        return 0;
    }
    const size_t rawLen = static_cast<size_t>(dim) * static_cast<size_t>(dim) * static_cast<size_t>(dim) * 6u;
    std::vector<uint8_t> raw(rawLen);
    z_stream zs{};
    zs.next_in = const_cast<Bytef*>(bytes.data() + 16u);
    zs.avail_in = static_cast<uInt>(compLen);
    if (inflateInit(&zs) != Z_OK) {
        fc.failedLuts.insert(stock);
        return 0;
    }
    zs.next_out = raw.data();
    zs.avail_out = static_cast<uInt>(rawLen);
    const int zRet = inflate(&zs, Z_FINISH);
    const uLong totalOut = zs.total_out;
    inflateEnd(&zs);
    if ((zRet != Z_STREAM_END && zRet != Z_OK) || static_cast<size_t>(totalOut) < rawLen) {
        fc.failedLuts.insert(stock);
        return 0;
    }
    std::vector<uint8_t> rgba;
    if (!nova_fx::filmconvert::DecodeLutFromInflated(raw.data(), rawLen, dim, rgba)) {
        fc.failedLuts.insert(stock);
        return 0;
    }
    const GLuint tex = UploadRgba8Tex(
        nova_fx::filmconvert::kLutTexW,
        nova_fx::filmconvert::kLutTexH,
        GL_NEAREST,
        GL_CLAMP_TO_EDGE,
        rgba.data());
    if (tex == 0) {
        fc.failedLuts.insert(stock);
        return 0;
    }
    fc.lutTexs[stock] = tex;
    return tex;
}

GLuint GetOrCreateFilmConvertGrainTex(
    NovaFxState::FilmConvertState& fc,
    float grainSize,
    int rawStock,
    int layerWidth) {
    const int stock = nova_fx::ClampI(rawStock, 0, nova_fx::filmconvert::kNumStocks - 1);
    const char* plate = nova_fx::filmconvert::PlateNameForStock(stock);
    const int tileT = nova_fx::filmconvert::ComputeGrainTileT(grainSize, std::max(1, layerWidth));
    const std::string key = std::string(plate) + "/" + std::to_string(tileT);
    if (auto it = fc.grainTexs.find(key); it != fc.grainTexs.end()) {
        it->second.lastUsedSeq = ++fc.grainTexSeq;
        return it->second.tex;
    }
    auto sigIt = fc.grainSigs.find(plate);
    if (sigIt == fc.grainSigs.end()) {
        if (fc.failedGrainSigs.find(plate) != fc.failedGrainSigs.end()) {
            return 0;
        }
        const std::string relPath = std::string("filmconvert/grao/") + plate + ".bin";
        std::vector<uint8_t> bytes;
        nova_fx::filmconvert::GrainSig parsed;
        if (!ReadAssetBytes(relPath, bytes) ||
            !nova_fx::filmconvert::ParseGrainSig(bytes.data(), bytes.size(), parsed)) {
            fc.failedGrainSigs.insert(plate);
            return 0;
        }
        sigIt = fc.grainSigs.emplace(plate, std::move(parsed)).first;
    }
    if (fc.grainWindow.empty()) {
        fc.grainWindow = nova_fx::filmconvert::BuildGrainWindow();
    }
    int outW = 0;
    int outH = 0;
    std::vector<uint8_t> rgba;
    if (!nova_fx::filmconvert::SynthesizeGrain(
            sigIt->second,
            tileT,
            nova_fx::filmconvert::PlateSeedForStock(stock),
            fc.grainWindow,
            outW,
            outH,
            rgba)) {
        return 0;
    }
    constexpr size_t kMaxGrainTexs = 4u;
    while (fc.grainTexs.size() >= kMaxGrainTexs) {
        auto victim = fc.grainTexs.end();
        uint64_t bestSeq = UINT64_MAX;
        for (auto it = fc.grainTexs.begin(); it != fc.grainTexs.end(); ++it) {
            if (it->second.lastUsedSeq < bestSeq) {
                bestSeq = it->second.lastUsedSeq;
                victim = it;
            }
        }
        if (victim == fc.grainTexs.end()) break;
        if (victim->second.tex != 0) glDeleteTextures(1, &victim->second.tex);
        fc.grainTexs.erase(victim);
    }
    const GLuint tex = UploadRgba8Tex(outW, outH, GL_NEAREST, GL_REPEAT, rgba.data());
    if (tex == 0) return 0;
    fc.grainTexs[key] = NovaFxState::FilmConvertState::GrainTexEntry{tex, ++fc.grainTexSeq};
    return tex;
}

bool IsOsdBlueKeyVideoTex(const GlXmlTexture& t) {
    if (t.id == "osdImg") return true;
    for (const std::string& f : t.imageFiles) {
        if (f.find("overlay_") != std::string::npos) return true;
    }
    return false;
}

bool IsSafeAssetRelPath(const std::string& relPath) {
    if (relPath.empty() || relPath[0] == '/') return false;
    if (relPath.find('\\') != std::string::npos) return false;
    if (relPath.size() >= 2 && relPath[1] == ':') return false;
    size_t pos = 0;
    while (pos <= relPath.size()) {
        const size_t slash = relPath.find('/', pos);
        const size_t end = (slash == std::string::npos) ? relPath.size() : slash;
        const size_t segLen = end - pos;
        if (segLen == 0) return false;
        if (segLen == 1 && relPath[pos] == '.') return false;
        if (segLen == 2 && relPath[pos] == '.' && relPath[pos + 1] == '.') return false;
        if (slash == std::string::npos) break;
        pos = slash + 1;
    }
    return true;
}

bool LooksLikeAssetImagePath(const char* s) {
    if (!s || !*s) return false;
    if (std::strchr(s, '/') != nullptr) return true;
    const size_t len = std::strlen(s);
    auto endsWithCi = [&](const char* ext) -> bool {
        const size_t elen = std::strlen(ext);
        if (len < elen) return false;
        for (size_t i = 0; i < elen; ++i) {
            if (std::tolower(static_cast<unsigned char>(s[len - elen + i])) !=
                std::tolower(static_cast<unsigned char>(ext[i]))) {
                return false;
            }
        }
        return true;
    };
    return endsWithCi(".png") || endsWithCi(".webp") || endsWithCi(".jpg") || endsWithCi(".jpeg");
}

void EvictAssetTexCacheIfNeeded(GlRunnerState& st, size_t incomingBytes, uint64_t minKeepSeq) {
    while (st.assetTexCache.size() >= kMaxAssetTexCacheEntries ||
           (!st.assetTexCache.empty() && st.assetTexCacheBytes + incomingBytes > kMaxAssetTexCacheBytes)) {
        auto victim = st.assetTexCache.end();
        uint64_t bestSeq = UINT64_MAX;
        for (auto it = st.assetTexCache.begin(); it != st.assetTexCache.end(); ++it) {
            if (it->second.lastUsedSeq >= minKeepSeq) continue;
            if (it->second.lastUsedSeq < bestSeq) {
                bestSeq = it->second.lastUsedSeq;
                victim = it;
            }
        }
        if (victim == st.assetTexCache.end()) break;
        if (victim->second.tex != 0) glDeleteTextures(1, &victim->second.tex);
        st.assetTexCacheBytes -= std::min(st.assetTexCacheBytes, victim->second.byteSize);
        st.assetTexCache.erase(victim);
    }
}

GLuint GetOrLoadAssetTex(
    GlRunnerState& st,
    const std::string& relPath,
    unsigned int filter,
    unsigned int wrap,
    uint64_t minKeepSeq) {
    if (!IsSafeAssetRelPath(relPath)) return 0;

    const std::string cacheKey = relPath + "#" + std::to_string(filter) + "#" + std::to_string(wrap);
    if (auto it = st.assetTexCache.find(cacheKey); it != st.assetTexCache.end()) {
        it->second.lastUsedSeq = ++st.assetTexCacheSeq;
        return it->second.tex;
    }
    if (st.failedAssetTexKeys.find(cacheKey) != st.failedAssetTexKeys.end()) {
        return 0;
    }

    std::vector<uint8_t> bytes;
    if (!ReadAssetBytes(relPath, bytes) || bytes.empty()) {
        st.failedAssetTexKeys.insert(cacheKey);
        return 0;
    }

    sk_sp<SkData> encoded = SkData::MakeWithCopy(bytes.data(), bytes.size());
    std::unique_ptr<SkCodec> codec = encoded ? SkCodec::MakeFromData(std::move(encoded)) : nullptr;
    if (!codec) {
        st.failedAssetTexKeys.insert(cacheKey);
        return 0;
    }

    const SkImageInfo srcInfo = codec->getInfo();
    const int w = srcInfo.width();
    const int h = srcInfo.height();
    if (w <= 0 || h <= 0 || w > 8192 || h > 8192) {
        st.failedAssetTexKeys.insert(cacheKey);
        return 0;
    }

    const size_t rowBytes = static_cast<size_t>(w) * 4u;
    const size_t totalBytes = rowBytes * static_cast<size_t>(h);
    std::vector<uint8_t> rgba(totalBytes);
    const SkImageInfo dstInfo = SkImageInfo::Make(w, h, kRGBA_8888_SkColorType, kUnpremul_SkAlphaType, nullptr);
    if (codec->getPixels(dstInfo, rgba.data(), rowBytes) != SkCodec::kSuccess) {
        st.failedAssetTexKeys.insert(cacheKey);
        return 0;
    }

    EvictAssetTexCacheIfNeeded(st, totalBytes, minKeepSeq);
    const GLuint tex = UploadRgba8Tex(w, h, static_cast<GLenum>(filter), static_cast<GLenum>(wrap), rgba.data());
    if (tex == 0) {
        st.failedAssetTexKeys.insert(cacheKey);
        return 0;
    }

    AssetTexCacheEntry entry;
    entry.tex = tex;
    entry.byteSize = totalBytes;
    entry.lastUsedSeq = ++st.assetTexCacheSeq;
    st.assetTexCacheBytes += totalBytes;
    st.assetTexCache[cacheKey] = entry;
    return tex;
}

bool IsIdentChar(char c) {
    return std::isalnum(static_cast<unsigned char>(c)) || c == '_';
}

bool IsIdentStart(char c) {
    return std::isalpha(static_cast<unsigned char>(c)) || c == '_';
}

size_t SkipWsAndComments(const std::string& s, size_t i) {
    const size_t n = s.size();
    while (i < n) {
        if (std::isspace(static_cast<unsigned char>(s[i]))) {
            ++i;
        } else if (i + 1 < n && s[i] == '/' && s[i + 1] == '/') {
            i += 2;
            while (i < n && s[i] != '\n') ++i;
        } else if (i + 1 < n && s[i] == '/' && s[i + 1] == '*') {
            i += 2;
            while (i + 1 < n && !(s[i] == '*' && s[i + 1] == '/')) ++i;
            i = (i + 1 < n) ? i + 2 : n;
        } else {
            break;
        }
    }
    return i;
}

size_t FindMatchingParen(const std::string& s, size_t openPos) {
    const size_t n = s.size();
    int depth = 1;
    size_t i = openPos + 1;
    while (i < n && depth > 0) {
        if (i + 1 < n && s[i] == '/' && s[i + 1] == '/') {
            i += 2;
            while (i < n && s[i] != '\n') ++i;
            continue;
        }
        if (i + 1 < n && s[i] == '/' && s[i + 1] == '*') {
            i += 2;
            while (i + 1 < n && !(s[i] == '*' && s[i + 1] == '/')) ++i;
            i = (i + 1 < n) ? i + 2 : n;
            continue;
        }
        if (s[i] == '(') ++depth;
        else if (s[i] == ')') --depth;
        ++i;
    }
    return depth == 0 ? (i - 1) : std::string::npos;
}

std::string StripCommentsAndTrim(const std::string& s) {
    std::string clean;
    clean.reserve(s.size());
    const size_t n = s.size();
    for (size_t i = 0; i < n;) {
        if (i + 1 < n && s[i] == '/' && s[i + 1] == '/') {
            i += 2;
            while (i < n && s[i] != '\n') ++i;
        } else if (i + 1 < n && s[i] == '/' && s[i + 1] == '*') {
            i += 2;
            while (i + 1 < n && !(s[i] == '*' && s[i + 1] == '/')) ++i;
            i = (i + 1 < n) ? i + 2 : n;
        } else {
            clean.push_back(s[i++]);
        }
    }
    return TrimStr(clean.data(), clean.size());
}

bool ContainsLoopKeyword(const std::string& s, size_t start, size_t end) {
    const size_t limit = std::min(end, s.size());
    for (size_t i = start; i < limit;) {
        if (i + 1 < limit && s[i] == '/' && s[i + 1] == '/') {
            i += 2;
            while (i < limit && s[i] != '\n') ++i;
            continue;
        }
        if (i + 1 < limit && s[i] == '/' && s[i + 1] == '*') {
            i += 2;
            while (i + 1 < limit && !(s[i] == '*' && s[i + 1] == '/')) ++i;
            i = (i + 1 < limit) ? i + 2 : limit;
            continue;
        }
        if (s[i] == '#') {
            while (i < limit && s[i] != '\n') {
                if (s[i] == '\\' && i + 1 < limit && s[i + 1] == '\n') i += 2;
                else ++i;
            }
            continue;
        }
        if (IsIdentStart(s[i])) {
            size_t j = i + 1;
            while (j < limit && IsIdentChar(s[j])) ++j;
            const size_t len = j - i;
            if ((len == 3 && s.compare(i, 3, "for") == 0) ||
                (len == 5 && s.compare(i, 5, "while") == 0)) {
                size_t after = SkipWsAndComments(s, j);
                if (after < limit && s[after] == '(') return true;
            }
            i = j;
        } else {
            ++i;
        }
    }
    return false;
}

size_t FindLoopBodyEnd(const std::string& s, size_t afterParen) {
    const size_t n = s.size();
    size_t i = SkipWsAndComments(s, afterParen);
    if (i >= n) return n;
    if (s[i] == '{') {
        int depth = 1;
        ++i;
        while (i < n && depth > 0) {
            if (i + 1 < n && s[i] == '/' && s[i + 1] == '/') {
                i += 2;
                while (i < n && s[i] != '\n') ++i;
                continue;
            }
            if (i + 1 < n && s[i] == '/' && s[i + 1] == '*') {
                i += 2;
                while (i + 1 < n && !(s[i] == '*' && s[i + 1] == '/')) ++i;
                i = (i + 1 < n) ? i + 2 : n;
                continue;
            }
            if (s[i] == '{') ++depth;
            else if (s[i] == '}') --depth;
            ++i;
        }
        return i;
    }
    int parenDepth = 0;
    while (i < n) {
        if (i + 1 < n && s[i] == '/' && s[i + 1] == '/') {
            i += 2;
            while (i < n && s[i] != '\n') ++i;
            continue;
        }
        if (i + 1 < n && s[i] == '/' && s[i + 1] == '*') {
            i += 2;
            while (i + 1 < n && !(s[i] == '*' && s[i + 1] == '/')) ++i;
            i = (i + 1 < n) ? i + 2 : n;
            continue;
        }
        if (s[i] == '(') ++parenDepth;
        else if (s[i] == ')') parenDepth = std::max(0, parenDepth - 1);
        else if (s[i] == '{') return FindLoopBodyEnd(s, i);
        else if (s[i] == ';' && parenDepth == 0) return i + 1;
        ++i;
    }
    return n;
}

bool ParseIntLiteralStrict(const std::string& tok, long long* out) {
    if (tok.empty()) return false;
    size_t i = 0;
    if (tok[i] == '+' || tok[i] == '-') ++i;
    if (i >= tok.size() || !std::isdigit(static_cast<unsigned char>(tok[i]))) return false;
    for (size_t k = i; k < tok.size(); ++k) {
        if (!std::isdigit(static_cast<unsigned char>(tok[k]))) return false;
    }
    char* end = nullptr;
    long long val = std::strtoll(tok.c_str(), &end, 10);
    if (end != tok.c_str() + tok.size()) return false;
    *out = val;
    return true;
}

bool IsTinyLeafForLoop(
    const std::string& initClean,
    const std::string& condClean,
    const std::string& bodySrc,
    size_t bodyStart,
    size_t bodyEnd) {
    if (ContainsLoopKeyword(bodySrc, bodyStart, bodyEnd)) return false;

    std::string rem = initClean;
    if (rem.rfind("int", 0) == 0 && rem.size() > 3 && std::isspace(static_cast<unsigned char>(rem[3]))) {
        rem = TrimStr(rem.data() + 3, rem.size() - 3);
    } else if (rem.rfind("uint", 0) == 0 && rem.size() > 4 && std::isspace(static_cast<unsigned char>(rem[4]))) {
        rem = TrimStr(rem.data() + 4, rem.size() - 4);
    } else {
        return false;
    }
    size_t eqPos = rem.find('=');
    if (eqPos == std::string::npos) return false;
    std::string var = TrimStr(rem.data(), eqPos);
    std::string startStr = TrimStr(rem.data() + eqPos + 1, rem.size() - eqPos - 1);
    if (var.empty() || !IsIdentStart(var[0])) return false;
    for (char c : var) if (!IsIdentChar(c)) return false;
    long long startVal = 0;
    if (!ParseIntLiteralStrict(startStr, &startVal)) return false;

    if (condClean.rfind(var, 0) != 0) return false;
    std::string afterVar = TrimStr(condClean.data() + var.size(), condClean.size() - var.size());
    size_t opLen = 0;
    if (afterVar.rfind("<=", 0) == 0 || afterVar.rfind(">=", 0) == 0) opLen = 2;
    else if (afterVar.rfind("<", 0) == 0 || afterVar.rfind(">", 0) == 0) opLen = 1;
    else return false;
    std::string endStr = TrimStr(afterVar.data() + opLen, afterVar.size() - opLen);
    long long endVal = 0;
    if (!ParseIntLiteralStrict(endStr, &endVal)) return false;

    const long long diff = endVal >= startVal ? (endVal - startVal) : (startVal - endVal);
    return diff <= 5;
}

enum class LoopVarKind { Int, Float, Uint };

bool HasFloatLiteral(const std::string& s) {
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '.') {
            bool prevDigit = (i > 0 && std::isdigit(static_cast<unsigned char>(s[i - 1])));
            bool nextDigit = (i + 1 < s.size() && std::isdigit(static_cast<unsigned char>(s[i + 1])));
            if (prevDigit || nextDigit) return true;
        }
    }
    return false;
}

bool HasUintLiteral(const std::string& s) {
    for (size_t i = 1; i < s.size(); ++i) {
        if ((s[i] == 'u' || s[i] == 'U') && std::isdigit(static_cast<unsigned char>(s[i - 1]))) {
            if (i + 1 >= s.size() || !IsIdentChar(s[i + 1])) return true;
        }
    }
    return false;
}

LoopVarKind InferLoopVarKind(const std::string& initClean, const std::string& condClean, const std::string& stepClean) {
    auto startsWithType = [&](const char* kw, size_t kwLen) {
        return initClean.size() > kwLen &&
               initClean.compare(0, kwLen, kw) == 0 &&
               std::isspace(static_cast<unsigned char>(initClean[kwLen]));
    };
    if (startsWithType("float", 5)) return LoopVarKind::Float;
    if (startsWithType("uint", 4)) return LoopVarKind::Uint;
    if (startsWithType("int", 3)) return LoopVarKind::Int;
    if (HasFloatLiteral(stepClean) || HasFloatLiteral(initClean)) return LoopVarKind::Float;
    if (HasUintLiteral(stepClean) || HasUintLiteral(condClean) || HasUintLiteral(initClean)) return LoopVarKind::Uint;
    return LoopVarKind::Int;
}

bool IsSimpleIdent(const std::string& s) {
    if (s.empty() || !IsIdentStart(s[0])) return false;
    for (char c : s) if (!IsIdentChar(c)) return false;
    return true;
}

bool HasTopLevelComma(const std::string& s) {
    int depth = 0;
    for (char c : s) {
        if (c == '(') ++depth;
        else if (c == ')') depth = std::max(0, depth - 1);
        else if (c == ',' && depth == 0) return true;
    }
    return false;
}

bool GuardForStep(const std::string& stepClean, LoopVarKind kind, std::string* outStep) {
    if (stepClean.empty() || HasTopLevelComma(stepClean)) return false;
    const char* zeroExpr = (kind == LoopVarKind::Float) ? "float(acZero)" :
                           (kind == LoopVarKind::Uint) ? "uint(acZero)" : "acZero";
    const char* oneExpr = (kind == LoopVarKind::Float) ? "1.0" :
                          (kind == LoopVarKind::Uint) ? "1u" : "1";

    if (stepClean.size() > 2 && (stepClean.compare(stepClean.size() - 2, 2, "++") == 0 ||
                                 stepClean.compare(stepClean.size() - 2, 2, "--") == 0)) {
        const bool inc = (stepClean[stepClean.size() - 1] == '+');
        std::string var = TrimStr(stepClean.data(), stepClean.size() - 2);
        if (IsSimpleIdent(var)) {
            *outStep = var + (inc ? " += (" : " -= (") + oneExpr + " + " + zeroExpr + ")";
            return true;
        }
    }
    if (stepClean.size() > 2 && (stepClean.compare(0, 2, "++") == 0 ||
                                 stepClean.compare(0, 2, "--") == 0)) {
        const bool inc = (stepClean[0] == '+');
        std::string var = TrimStr(stepClean.data() + 2, stepClean.size() - 2);
        if (IsSimpleIdent(var)) {
            *outStep = var + (inc ? " += (" : " -= (") + oneExpr + " + " + zeroExpr + ")";
            return true;
        }
    }

    for (const char* op : {"+=", "-=", ">>=", "<<="}) {
        const size_t opLen = std::strlen(op);
        size_t pos = stepClean.find(op);
        if (pos != std::string::npos) {
            std::string var = TrimStr(stepClean.data(), pos);
            std::string rhs = TrimStr(stepClean.data() + pos + opLen, stepClean.size() - pos - opLen);
            if (IsSimpleIdent(var) && !rhs.empty()) {
                const char* z = (op[0] == '>' || op[0] == '<') ? "acZero" : zeroExpr;
                *outStep = var + " " + op + " ((" + rhs + ") + " + z + ")";
                return true;
            }
        }
    }
    return false;
}

std::string GuardWhileCond(const std::string& cond) {
    // Guard `while(true)` and integer upper-bound comparisons like `k < 30` inside `while (...)` against Mali loop_unroll.
    if (TrimStr(cond.c_str(), cond.size()) == "true") {
        return "acZero == 0";
    }
    std::string out;
    out.reserve(cond.size() + 32);
    const size_t n = cond.size();
    bool changed = false;
    for (size_t i = 0; i < n;) {
        if ((cond[i] == '<' || cond[i] == '>') && i + 1 < n) {
            size_t opLen = (cond[i + 1] == '=') ? 2 : 1;
            if (cond[i] == '<' && cond[i + 1] == '<') {
                out.append(cond, i, 2);
                i += 2;
                continue;
            }
            if (cond[i] == '>' && cond[i + 1] == '>') {
                out.append(cond, i, 2);
                i += 2;
                continue;
            }
            size_t j = i + opLen;
            while (j < n && std::isspace(static_cast<unsigned char>(cond[j]))) ++j;
            if (j < n && std::isdigit(static_cast<unsigned char>(cond[j]))) {
                size_t k = j;
                while (k < n && std::isdigit(static_cast<unsigned char>(cond[k]))) ++k;
                bool isPlainInt = (k == n || (cond[k] != '.' && cond[k] != 'u' && cond[k] != 'U' && !IsIdentChar(cond[k])));
                if (isPlainInt) {
                    long long val = 0;
                    if (ParseIntLiteralStrict(cond.substr(j, k - j), &val) && val >= 6) {
                        out.append(cond, i, opLen);
                        out += " (";
                        out.append(cond, j, k - j);
                        out += " + acZero)";
                        i = k;
                        changed = true;
                        continue;
                    }
                }
            }
        }
        out.push_back(cond[i++]);
    }
    return changed ? out : cond;
}

std::string GuardLoopsForMali(const std::string& src) {
    std::string out;
    out.reserve(src.size() + 256);
    const size_t n = src.size();
    size_t i = 0;
    while (i < n) {
        if (i + 1 < n && src[i] == '/' && src[i + 1] == '/') {
            size_t start = i;
            i += 2;
            while (i < n && src[i] != '\n') ++i;
            out.append(src, start, i - start);
            continue;
        }
        if (i + 1 < n && src[i] == '/' && src[i + 1] == '*') {
            size_t start = i;
            i += 2;
            while (i + 1 < n && !(src[i] == '*' && src[i + 1] == '/')) ++i;
            i = (i + 1 < n) ? i + 2 : n;
            out.append(src, start, i - start);
            continue;
        }
        if (src[i] == '#') {
            size_t start = i;
            while (i < n && src[i] != '\n') {
                if (src[i] == '\\' && i + 1 < n && src[i + 1] == '\n') i += 2;
                else ++i;
            }
            out.append(src, start, i - start);
            continue;
        }
        if (IsIdentStart(src[i])) {
            size_t idEnd = i + 1;
            while (idEnd < n && IsIdentChar(src[idEnd])) ++idEnd;
            const size_t idLen = idEnd - i;
            if (idLen == 3 && src.compare(i, 3, "for") == 0) {
                size_t openParen = SkipWsAndComments(src, idEnd);
                if (openParen < n && src[openParen] == '(') {
                    size_t closeParen = FindMatchingParen(src, openParen);
                    if (closeParen != std::string::npos) {
                        std::string header = src.substr(openParen + 1, closeParen - openParen - 1);
                        std::vector<size_t> semis;
                        int pDepth = 0;
                        for (size_t k = 0; k < header.size(); ++k) {
                            if (k + 1 < header.size() && header[k] == '/' && header[k + 1] == '/') {
                                k += 2;
                                while (k < header.size() && header[k] != '\n') ++k;
                                continue;
                            }
                            if (k + 1 < header.size() && header[k] == '/' && header[k + 1] == '*') {
                                k += 2;
                                while (k + 1 < header.size() && !(header[k] == '*' && header[k + 1] == '/')) ++k;
                                ++k;
                                continue;
                            }
                            if (header[k] == '(') ++pDepth;
                            else if (header[k] == ')') pDepth = std::max(0, pDepth - 1);
                            else if (header[k] == ';' && pDepth == 0) semis.push_back(k);
                        }
                        if (semis.size() == 2) {
                            std::string initRaw = header.substr(0, semis[0]);
                            std::string condRaw = header.substr(semis[0] + 1, semis[1] - semis[0] - 1);
                            std::string stepRaw = header.substr(semis[1] + 1);
                            std::string initClean = StripCommentsAndTrim(initRaw);
                            std::string condClean = StripCommentsAndTrim(condRaw);
                            std::string stepClean = StripCommentsAndTrim(stepRaw);
                            size_t bodyEnd = FindLoopBodyEnd(src, closeParen + 1);
                            if (!IsTinyLeafForLoop(initClean, condClean, src, closeParen + 1, bodyEnd)) {
                                LoopVarKind kind = InferLoopVarKind(initClean, condClean, stepClean);
                                std::string guardedStep;
                                if (GuardForStep(stepClean, kind, &guardedStep)) {
                                    out.append(src, i, openParen + 1 - i);
                                    out += initRaw;
                                    out.push_back(';');
                                    out += condRaw;
                                    out += "; ";
                                    out += guardedStep;
                                    out.push_back(')');
                                    i = closeParen + 1;
                                    continue;
                                } else {
                                    std::string guardedCond = condClean.empty()
                                        ? std::string("acZero == 0")
                                        : ("((" + condClean + ") && acZero == 0)");
                                    out.append(src, i, openParen + 1 - i);
                                    out += initRaw;
                                    out += "; ";
                                    out += guardedCond;
                                    out.push_back(';');
                                    out += stepRaw;
                                    out.push_back(')');
                                    i = closeParen + 1;
                                    continue;
                                }
                            }
                        }
                    }
                }
            } else if (idLen == 5 && src.compare(i, 5, "while") == 0) {
                size_t openParen = SkipWsAndComments(src, idEnd);
                if (openParen < n && src[openParen] == '(') {
                    size_t closeParen = FindMatchingParen(src, openParen);
                    if (closeParen != std::string::npos) {
                        std::string condRaw = src.substr(openParen + 1, closeParen - openParen - 1);
                        std::string guardedCond = GuardWhileCond(condRaw);
                        if (guardedCond != condRaw) {
                            out.append(src, i, openParen + 1 - i);
                            out += guardedCond;
                            out.push_back(')');
                            i = closeParen + 1;
                            continue;
                        }
                    }
                }
            }
            out.append(src, i, idEnd - i);
            i = idEnd;
        } else {
            out.push_back(src[i++]);
        }
    }
    return out;
}

bool ContainsIdentifier(const std::string& src, const std::string& ident) {
    if (ident.empty()) return false;
    const size_t n = src.size();
    const size_t m = ident.size();
    for (size_t i = 0; i < n;) {
        if (i + 1 < n && src[i] == '/' && src[i + 1] == '/') {
            i += 2;
            while (i < n && src[i] != '\n') ++i;
            continue;
        }
        if (i + 1 < n && src[i] == '/' && src[i + 1] == '*') {
            i += 2;
            while (i + 1 < n && !(src[i] == '*' && src[i + 1] == '/')) ++i;
            i = (i + 1 < n) ? i + 2 : n;
            continue;
        }
        if (IsIdentStart(src[i])) {
            size_t j = i + 1;
            while (j < n && IsIdentChar(src[j])) ++j;
            if (j - i == m && src.compare(i, m, ident) == 0) {
                return true;
            }
            i = j;
        } else {
            ++i;
        }
    }
    return false;
}

std::string ReplaceNonCallIdentifier(const std::string& src, const std::string& ident, const std::string& repl) {
    if (ident.empty() || !ContainsIdentifier(src, ident)) return src;
    std::string out;
    out.reserve(src.size() + 32);
    const size_t n = src.size();
    const size_t m = ident.size();
    for (size_t i = 0; i < n;) {
        if (i + 1 < n && src[i] == '/' && src[i + 1] == '/') {
            size_t start = i;
            i += 2;
            while (i < n && src[i] != '\n') ++i;
            out.append(src, start, i - start);
            continue;
        }
        if (i + 1 < n && src[i] == '/' && src[i + 1] == '*') {
            size_t start = i;
            i += 2;
            while (i + 1 < n && !(src[i] == '*' && src[i + 1] == '/')) ++i;
            i = (i + 1 < n) ? i + 2 : n;
            out.append(src, start, i - start);
            continue;
        }
        if (src[i] == '#') {
            size_t start = i;
            while (i < n && src[i] != '\n') {
                if (src[i] == '\\' && i + 1 < n && src[i + 1] == '\n') i += 2;
                else ++i;
            }
            out.append(src, start, i - start);
            continue;
        }
        if (IsIdentStart(src[i])) {
            size_t j = i + 1;
            while (j < n && IsIdentChar(src[j])) ++j;
            const bool isField = (i > 0 && src[i - 1] == '.');
            const size_t after = SkipWsAndComments(src, j);
            const bool isCall = (after < n && src[after] == '(');
            if (!isField && !isCall && j - i == m && src.compare(i, m, ident) == 0) {
                out += repl;
            } else {
                out.append(src, i, j - i);
            }
            i = j;
        } else {
            out.push_back(src[i++]);
        }
    }
    return out;
}

std::string GlslUniformNameForParam(const std::string& id) {
    if (id == "length" || id == "active" || id == "flat" || id == "common" ||
        id == "partition" || id == "sample" || id == "filter") {
        return "acParam_" + id;
    }
    return id;
}

const char* kBlendHelperGlsl = R"(
const vec3 _amBlendLumaW = vec3(0.2126, 0.7152, 0.0722);
vec3 _amBlendHsvParaRgb(vec3 c) {
    vec4 K = vec4(1.0, 2.0 / 3.0, 1.0 / 3.0, 3.0);
    vec3 p = abs(fract(c.xxx + K.xyz) * 6.0 - K.www);
    return c.z * mix(K.xxx, clamp(p - K.xxx, 0.0, 1.0), c.y);
}
vec3 _amBlendRgbParaHsv(vec3 c) {
    vec4 K = vec4(0.0, -1.0 / 3.0, 2.0 / 3.0, -1.0);
    vec4 p = mix(vec4(c.bg, K.wz), vec4(c.gb, K.xy), step(c.b, c.g));
    vec4 q = mix(vec4(p.xyw, c.r), vec4(c.r, p.yzx), step(p.x, c.r));
    float d = q.x - min(q.w, q.y);
    float e = 1.0e-10;
    return vec3(abs(q.z + (q.w - q.y) / (6.0 * d + e)), d / (q.x + e), q.x);
}
vec3 _amBlendDoAm(int modo, vec3 bot, vec3 top) {
    if (modo == 19) return length(_amBlendLumaW * top) > length(_amBlendLumaW * bot) ? top : bot;
    if (modo == 20) return length(_amBlendLumaW * top) > length(_amBlendLumaW * bot) ? bot : top;
    if (modo == 21) {
        vec3 t = vec3(greaterThan(bot, vec3(0.5)));
        return t * (1.0 - (1.0 - bot) * (1.0 - (top - 0.5))) + (1.0 - t) * (bot * (top + 0.5));
    }
    if (modo == 22) return _amBlendHsvParaRgb(vec3(_amBlendRgbParaHsv(top).r, _amBlendRgbParaHsv(bot).gb));
    if (modo == 23) {
        vec3 bh = _amBlendRgbParaHsv(bot);
        return _amBlendHsvParaRgb(vec3(bh.r, _amBlendRgbParaHsv(top).g, bh.b));
    }
    highp mat3 rgb2yuv = mat3(
         0.299,     0.587,    0.114,
        -0.14713,  -0.28886,  0.436,
         0.615,    -0.51499, -0.10001
    );
    highp mat3 yuv2rgb = mat3(
        1.0,  0.0,      1.13983,
        1.0, -0.39465, -0.58060,
        1.0,  2.03211,  0.0
    );
    if (modo == 24) return vec3((bot * rgb2yuv).r, (top * rgb2yuv).gb) * yuv2rgb;
    return vec3((top * rgb2yuv).r, (bot * rgb2yuv).gb) * yuv2rgb;
}
vec3 mesclarComoACamada(int modo, vec3 cb, vec3 cs) {
    if (modo == 0) return cs;
    if (modo == 1) return min(cb, cs);
    if (modo == 2) return cb * cs;
    if (modo == 3) return mix(vec3(1.0) - min(vec3(1.0), (vec3(1.0) - cb) / max(cs, vec3(1e-6))), vec3(0.0), vec3(lessThanEqual(cs, vec3(0.0))));
    if (modo == 4) return max(vec3(0.0), cb + cs - 1.0);
    if (modo == 5) return max(cb, cs);
    if (modo == 6) return cb + cs - cb * cs;
    if (modo == 7) return mix(min(vec3(1.0), cb / max(vec3(1.0) - cs, vec3(1e-6))), vec3(1.0), vec3(greaterThanEqual(cs, vec3(1.0))));
    if (modo == 8) return min(vec3(1.0), cb + cs);
    if (modo == 9) return mix(1.0 - 2.0 * (1.0 - cb) * (1.0 - cs), 2.0 * cb * cs, vec3(lessThanEqual(cb, vec3(0.5))));
    if (modo == 10) {
        vec3 d = mix(sqrt(cb), ((16.0 * cb - 12.0) * cb + 4.0) * cb, vec3(lessThanEqual(cb, vec3(0.25))));
        return mix(cb + (2.0 * cs - 1.0) * (d - cb), cb - (1.0 - 2.0 * cs) * cb * (1.0 - cb), vec3(lessThanEqual(cs, vec3(0.5))));
    }
    if (modo == 11) return mix(1.0 - 2.0 * (1.0 - cs) * (1.0 - cb), 2.0 * cs * cb, vec3(lessThanEqual(cs, vec3(0.5))));
    if (modo == 12) {
        vec3 queima = mix(vec3(1.0) - min(vec3(1.0), (vec3(1.0) - cb) / max(2.0 * cs, vec3(1e-6))), vec3(0.0), vec3(lessThanEqual(cs, vec3(0.0))));
        vec3 esquiva = mix(min(vec3(1.0), cb / max(2.0 * (vec3(1.0) - cs), vec3(1e-6))), vec3(1.0), vec3(greaterThanEqual(cs, vec3(1.0))));
        return mix(esquiva, queima, vec3(lessThanEqual(cs, vec3(0.5))));
    }
    if (modo == 13) return clamp(cb + 2.0 * cs - 1.0, 0.0, 1.0);
    if (modo == 14) return mix(max(cb, 2.0 * cs - 1.0), min(cb, 2.0 * cs), vec3(lessThanEqual(cs, vec3(0.5))));
    if (modo == 15) return abs(cb - cs);
    if (modo == 16) return cb + cs - 2.0 * cb * cs;
    if (modo == 17) return max(vec3(0.0), cb - cs);
    if (modo == 18) return mix(min(vec3(1.0), cb / max(cs, vec3(1e-6))), vec3(1.0), vec3(lessThanEqual(cs, vec3(0.0))));
    if (modo >= 19 && modo <= 25) return clamp(_amBlendDoAm(modo, cb, cs), 0.0, 1.0);
    return cs;
}
)";

std::string BuildFragmentShader(const GlXmlEffectDef& def, const std::string& bodySrc, int fixedPassIdx) {
    std::string hdr;
    hdr.reserve(2600 + bodySrc.size());
    hdr += "#version 300 es\n";
    hdr += "precision highp float;\n";
    hdr += "precision highp sampler3D;\n";
    hdr += "precision highp int;\n";
    hdr += "in vec2 acScreenNorm;\n";
    if (def.maxOutputs <= 1) {
        hdr += "out vec4 fragColor;\n";
    } else {
        hdr += "layout(location = 0) out vec4 fragColor;\n";
        for (int i = 1; i < def.maxOutputs && i < 4; ++i) {
            hdr += "layout(location = " + std::to_string(i) + ") out vec4 fragColor" + std::to_string(i) + ";\n";
        }
    }
    if (fixedPassIdx >= 0) {
        hdr += "const int acPass = " + std::to_string(fixedPassIdx) + ";\n";
    } else {
        hdr += "uniform int acPass;\n";
    }
    if (bodySrc.find("acZero") == std::string::npos) {
        hdr += "uniform int acZero;\n";
    }
    hdr +=
        "uniform vec2 acResolution;\n"
        "uniform vec2 acTexelSize;\n"
        "uniform float acEscalaDePixel;\n"
        "uniform float acTime;\n"
        "uniform float acAspect;\n"
        "uniform vec2 acScreenSize;\n"
        "uniform vec2 acTamanhoDaTela;\n"
        "uniform vec2 acTamanhoDaCamada;\n"
        "uniform float acFrameDuration;\n"
        "uniform float acProgress;\n"
        "uniform float acDuracaoDaCamada;\n"
        "uniform int acRascunho;\n"
        "uniform vec2 acCentroDaCamadaPx;\n"
        "uniform vec2 acCentroDaCamadaNorm;\n"
        "uniform vec2 acCentroDaCamada;\n"
        "uniform int acIteration;\n"
        "uniform int acIterationCount;\n"
        "uniform vec2 acProporcaoDoNode;\n"
        "uniform int acEntradaDePe;\n"
        "uniform vec2 acCamada;\n"
        "uniform vec2 acCamadaOrigem;\n"
        "uniform mat3 acCamadaParaTela;\n"
        "uniform mat3 acParaTela;\n"
        "uniform int acCamadaPropria;\n"
        "uniform vec2 acFolgaDaCamada;\n"
        "uniform vec2 acAlemDaTela;\n"
        "uniform vec2 acEntradaAlemDaTela;\n"
        "uniform vec2 acVelocidadeDoAm;\n"
        "uniform float acGiroPorQuadroDoAm;\n"
        "uniform float acEscalaPorQuadroDoAm;\n"
        "uniform vec2 acPivoDoAm;\n"
        "uniform int acStateFresh;\n"
        "uniform int acAmostras;\n"
        "uniform int acMapaDeOutraCamada;\n"
        "uniform vec4 acCaixaDoTexto;\n"
        "uniform float acTamanhoDoTexto;\n"
        "uniform int acCamera3D;\n"
        "uniform mat4 acCameraInvVP;\n"
        "uniform vec3 acCameraOlho;\n"
        "uniform vec3 acCameraOlhoNova;\n";
    if (bodySrc.find("acGlyphBoxes") != std::string::npos || bodySrc.find("acGlyphCount") != std::string::npos) {
        hdr += "uniform int acGlyphCount;\n"
               "uniform vec4 acGlyphBoxes[24];\n";
    }
    if (ContainsIdentifier(bodySrc, "acContinuarLadrilho") ||
        ContainsIdentifier(bodySrc, "acContinuarLadrilhoUv") ||
        ContainsIdentifier(bodySrc, "acMtAtivo")) {
        hdr +=
            "uniform int   acMtAtivo;\n"
            "uniform vec2  acMtCentro;\n"
            "uniform vec2  acMtTam;\n"
            "uniform vec2  acMtSaida;\n"
            "uniform int   acMtEspelhar;\n"
            "uniform float acMtFase;\n"
            "uniform int   acMtFaseH;\n"
            "bool acMtImpar(float k) { return mod(k, 2.0) == 1.0; }\n"
            "float acMtNoLadrilho(float f, float k) { return (acMtEspelhar == 1 && acMtImpar(k)) ? 1.0 - f : f; }\n"
            "float acMtDobrar(float x, float org, float t, float n, out float kDe, out float kPara) {\n"
            "    float u = (x - org) / t;\n"
            "    kDe = floor(u);\n"
            "    float f = acMtNoLadrilho(u - kDe, kDe);\n"
            "    float k0 = floor(-org / t);\n"
            "    for (int i = 0; i < 3; i++) {\n"
            "        float k = k0 + float(i);\n"
            "        float y = org + (k + acMtNoLadrilho(f, k)) * t;\n"
            "        if (y >= 0.0 && y < n) { kPara = k; return y; }\n"
            "    }\n"
            "    kPara = kDe;\n"
            "    return clamp(x, 0.0, n - 0.5);\n"
            "}\n"
            "float acMtFaseDe(float k, float t) { return acMtImpar(k) ? acMtFase * t : 0.0; }\n"
            "vec2 acMtPonto(vec2 p, vec2 T) {\n"
            "    bool noBuffer = p.x >= 0.0 && p.y >= 0.0 && p.x < T.x && p.y < T.y;\n"
            "    if (acMtAtivo != 1) return noBuffer ? p : vec2(-1.0);\n"
            "    vec2 n = clamp(floor(max(acCamada, vec2(0.001)) * T + 0.5), vec2(1.0), T);\n"
            "    vec2 inicio = floor((T - n) * 0.5);\n"
            "    vec2 x = p - inicio;\n"
            "    if (x.x >= 0.0 && x.y >= 0.0 && x.x < n.x && x.y < n.y) return p;\n"
            "    if (any(greaterThan(abs(x / n - 0.5), acMtSaida * 0.5))) return vec2(-1.0);\n"
            "    vec2 t = max(acMtTam * n, vec2(1e-3));\n"
            "    vec2 org = acMtCentro * n - t * 0.5;\n"
            "    vec2 y = x;\n"
            "    float kDe = 0.0;\n"
            "    float kPara = 0.0;\n"
            "    if (acMtFaseH == 0) {\n"
            "        if (x.x < 0.0 || x.x >= n.x) {\n"
            "            y.x = acMtDobrar(x.x, org.x, t.x, n.x, kDe, kPara);\n"
            "            y.y += acMtFaseDe(kPara, t.y) - acMtFaseDe(kDe, t.y);\n"
            "        }\n"
            "        if (y.y < 0.0 || y.y >= n.y) y.y = acMtDobrar(y.y, org.y, t.y, n.y, kDe, kPara);\n"
            "    } else {\n"
            "        if (x.y < 0.0 || x.y >= n.y) {\n"
            "            y.y = acMtDobrar(x.y, org.y, t.y, n.y, kDe, kPara);\n"
            "            y.x += acMtFaseDe(kPara, t.x) - acMtFaseDe(kDe, t.x);\n"
            "        }\n"
            "        if (y.x < 0.0 || y.x >= n.x) y.x = acMtDobrar(y.x, org.x, t.x, n.x, kDe, kPara);\n"
            "    }\n"
            "    return clamp(y + inicio, vec2(0.0), T - 0.001);\n"
            "}\n"
            "ivec2 acContinuarLadrilho(ivec2 c, ivec2 tam) {\n"
            "    vec2 y = acMtPonto(vec2(c) + 0.5, vec2(tam));\n"
            "    return y.x < 0.0 ? ivec2(-1) : ivec2(floor(y));\n"
            "}\n"
            "vec2 acContinuarLadrilhoUv(vec2 uv, ivec2 tam) {\n"
            "    vec2 T = vec2(tam);\n"
            "    vec2 y = acMtPonto(uv * T, T);\n"
            "    return y.x < 0.0 ? vec2(-1.0) : y / T;\n"
            "}\n";
    }
    hdr +=
        "vec2 acTela(vec2 uv) {\n"
        "    vec3 c = acParaTela * vec3(uv, 1.0);\n"
        "    return c.xy / c.z;\n"
        "}\n"
        "vec2 acCamadaNaTela(vec2 uv) {\n"
        "    vec3 c = acCamadaParaTela * vec3(uv, 1.0);\n"
        "    return c.xy / c.z;\n"
        "}\n"
        "vec2 acPontoNoBuffer(vec2 p) {\n"
        "    float py = acEntradaDePe == 1 ? (1.0 - p.y) : p.y;\n"
        "    return acCamadaOrigem + vec2(p.x, py) * acCamada;\n"
        "}\n"
        "vec2 acBufferNoPonto(vec2 uv) {\n"
        "    vec2 q = (uv - acCamadaOrigem) / max(acCamada, vec2(1e-6));\n"
        "    return vec2(q.x, acEntradaDePe == 1 ? (1.0 - q.y) : q.y);\n"
        "}\n";
    for (const auto& t : def.textures) {
        if (t.is3D) {
            hdr += "uniform highp sampler3D ";
        } else if (t.isHighp) {
            hdr += "uniform highp sampler2D ";
        } else {
            hdr += "uniform sampler2D ";
        }
        hdr += t.id;
        hdr += ";\n";
    }
    if (!def.lutIds.empty()) {
        bool emittedLutCanto = false;
        for (const auto& lutId : def.lutIds) {
            hdr += "const int " + lutId + "Tipo = 0;\n";
            hdr += "const int " + lutId + "Tamanho = 0;\n";
            hdr += "uniform highp sampler3D " + lutId + ";\n";
            hdr += "vec3 " + lutId + "Aplicar(vec3 c, bool t) { return c; }\n";
            if (!emittedLutCanto) {
                hdr += "vec3 acLutCanto(sampler3D s, ivec3 i) { return vec3(0.0); }\n";
                emittedLutCanto = true;
            }
        }
    }
    for (const auto& p : def.params) {
        const std::string glslName = GlslUniformNameForParam(p.id);
        if (p.kind == GlXmlParam::Kind::Caminho) {
            hdr += "uniform int " + glslName + ";\n";
            hdr += "uniform vec2 " + glslName + "Proporcao;\n";
            hdr += "uniform vec4 " + glslName + "P0[99];\n";
            hdr += "uniform vec4 " + glslName + "P1[99];\n";
            continue;
        }
        const char* typeStr = "float ";
        switch (p.kind) {
            case GlXmlParam::Kind::Slider: typeStr = "float "; break;
            case GlXmlParam::Kind::Switch: typeStr = "bool "; break;
            case GlXmlParam::Kind::Selector: typeStr = "int "; break;
            case GlXmlParam::Kind::Color: typeStr = "vec4 "; break;
            case GlXmlParam::Kind::Point: typeStr = "vec2 "; break;
            case GlXmlParam::Kind::Xyz: typeStr = "vec3 "; break;
            case GlXmlParam::Kind::Orient: typeStr = "mat4 "; break;
            case GlXmlParam::Kind::Caminho: typeStr = "int "; break;
        }
        hdr += "uniform ";
        hdr += typeStr;
        hdr += glslName;
        hdr += ";\n";
        const std::string fimId = p.id + "Fim";
        if (ContainsIdentifier(bodySrc, fimId) &&
            bodySrc.find(" " + fimId + ";") == std::string::npos) {
            hdr += "uniform ";
            hdr += typeStr;
            hdr += fimId;
            hdr += ";\n";
        }
    }
    if (ContainsIdentifier(bodySrc, "mesclarComoACamada") &&
        bodySrc.find("vec3 mesclarComoACamada") == std::string::npos) {
        hdr += kBlendHelperGlsl;
    }
    if (bodySrc.find("gl_FragColor") != std::string::npos) {
        hdr += "#define gl_FragColor fragColor\n";
    }
    if (bodySrc.find("texture2DProj") != std::string::npos) {
        hdr += "#define texture2DProj textureProj\n";
    }
    if (bodySrc.find("texture2DLod") != std::string::npos) {
        hdr += "#define texture2DLod textureLod\n";
    }
    if (bodySrc.find("texture2DCv") != std::string::npos) {
        hdr += "#define texture2DCv texture\n";
    }
    if (bodySrc.find("texture2D(") != std::string::npos || bodySrc.find("texture2D ") != std::string::npos) {
        hdr += "#define texture2D texture\n";
    }
    if (bodySrc.find("gmLum") != std::string::npos &&
        bodySrc.find("float gmLum") == std::string::npos) {
        hdr += "float gmLum(vec3 c) { return dot(c, vec3(0.299, 0.587, 0.114)); }\n";
    }
    if (bodySrc.find("_Time") != std::string::npos &&
        bodySrc.find("#define _Time") == std::string::npos &&
        bodySrc.find("uniform vec4 _Time") == std::string::npos) {
        hdr += "#define _Time vec4(acTime * 0.05, acTime, acTime * 2.0, acTime * 3.0)\n";
    }
    if (bodySrc.find("_ProjectionParams") != std::string::npos &&
        bodySrc.find("#define _ProjectionParams") == std::string::npos &&
        bodySrc.find("uniform vec4 _ProjectionParams") == std::string::npos) {
        hdr += "#define _ProjectionParams vec4(1.0, 0.3, 1000.0, 0.001)\n";
    }
    if (bodySrc.find("_WorldSpaceCameraPos") != std::string::npos &&
        bodySrc.find("#define _WorldSpaceCameraPos") == std::string::npos &&
        bodySrc.find("uniform vec3 _WorldSpaceCameraPos") == std::string::npos) {
        hdr += "#define _WorldSpaceCameraPos vec3(0.0, 0.0, -1.0)\n";
    }
    std::string body = bodySrc;
    for (const auto& p : def.params) {
        const std::string glslName = GlslUniformNameForParam(p.id);
        if (glslName != p.id) {
            body = ReplaceNonCallIdentifier(body, p.id, glslName);
        }
    }
    if (body.find(".texture") != std::string::npos) {
        for (const auto& t : def.textures) {
            const std::string needle = t.id + ".texture";
            size_t pos = 0;
            while ((pos = body.find(needle, pos)) != std::string::npos) {
                body.replace(pos, needle.size(), t.id);
                pos += t.id.size();
            }
        }
    }
    hdr += GuardLoopsForMali(body);
    return hdr;
}

CachedProgram* GetOrCompileProgram(
    GlRunnerState& st,
    const GlXmlEffectDef& def,
    const std::string& cacheKey,
    const std::string& bodySrc,
    int fixedPassIdx,
    GLuint protectedProgram = 0) {
    auto it = st.programs.find(cacheKey);
    if (it != st.programs.end() && it->second) {
        it->second->lastUsedSeq = ++st.programSeq;
        return it->second->failed ? nullptr : it->second.get();
    }

    auto evictProgramsIfNeeded = [&]() {
        size_t liveCount = 0;
        for (const auto& kv : st.programs) {
            if (kv.second && kv.second->program != 0) ++liveCount;
        }
        bool deletedAny = false;
        while (liveCount >= kMaxCachedPrograms) {
            auto victimIt = st.programs.end();
            uint64_t bestSeq = UINT64_MAX;
            for (auto pit = st.programs.begin(); pit != st.programs.end(); ++pit) {
                if (!pit->second || pit->second->program == 0 || pit->second->program == protectedProgram) continue;
                if (pit->second->lastUsedSeq < bestSeq) {
                    bestSeq = pit->second->lastUsedSeq;
                    victimIt = pit;
                }
            }
            if (victimIt == st.programs.end()) break;
            glDeleteProgram(victimIt->second->program);
            st.programs.erase(victimIt);
            --liveCount;
            deletedAny = true;
        }
        while (st.programs.size() >= kMaxTotalProgramEntries) {
            auto victimIt = st.programs.end();
            uint64_t bestSeq = UINT64_MAX;
            for (auto pit = st.programs.begin(); pit != st.programs.end(); ++pit) {
                if (!pit->second || pit->second->program == protectedProgram) continue;
                if (pit->second->program == 0 && pit->second->lastUsedSeq < bestSeq) {
                    bestSeq = pit->second->lastUsedSeq;
                    victimIt = pit;
                }
            }
            if (victimIt == st.programs.end()) break;
            st.programs.erase(victimIt);
        }
        if (deletedAny) {
            glReleaseShaderCompiler();
        }
    };

    evictProgramsIfNeeded();

    auto cp = std::make_unique<CachedProgram>();
    cp->lastUsedSeq = ++st.programSeq;
    std::string fragSrc = BuildFragmentShader(def, bodySrc, fixedPassIdx);
    cp->program = LinkProgram(kFullscreenVert, fragSrc.c_str(), cacheKey.c_str());
    if (!cp->program) {
        cp->failed = true;
        st.programs[cacheKey] = std::move(cp);
        return nullptr;
    }
    cp->locAcPass = glGetUniformLocation(cp->program, "acPass");
    cp->locAcZero = glGetUniformLocation(cp->program, "acZero");
    cp->locAcResolution = glGetUniformLocation(cp->program, "acResolution");
    cp->locAcTexelSize = glGetUniformLocation(cp->program, "acTexelSize");
    cp->locAcEscalaDePixel = glGetUniformLocation(cp->program, "acEscalaDePixel");
    cp->locAcTime = glGetUniformLocation(cp->program, "acTime");
    cp->locAcAspect = glGetUniformLocation(cp->program, "acAspect");
    cp->locAcScreenSize = glGetUniformLocation(cp->program, "acScreenSize");
    cp->locAcTamanhoDaTela = glGetUniformLocation(cp->program, "acTamanhoDaTela");
    cp->locAcTamanhoDaCamada = glGetUniformLocation(cp->program, "acTamanhoDaCamada");
    cp->locAcFrameDuration = glGetUniformLocation(cp->program, "acFrameDuration");
    cp->locAcProgress = glGetUniformLocation(cp->program, "acProgress");
    cp->locAcDuracaoDaCamada = glGetUniformLocation(cp->program, "acDuracaoDaCamada");
    cp->locAcRascunho = glGetUniformLocation(cp->program, "acRascunho");
    cp->locAcCentroDaCamadaPx = glGetUniformLocation(cp->program, "acCentroDaCamadaPx");
    cp->locAcCentroDaCamadaNorm = glGetUniformLocation(cp->program, "acCentroDaCamadaNorm");
    cp->locAcCentroDaCamada = glGetUniformLocation(cp->program, "acCentroDaCamada");
    cp->locAcIteration = glGetUniformLocation(cp->program, "acIteration");
    cp->locAcIterationCount = glGetUniformLocation(cp->program, "acIterationCount");
    cp->locAcProporcaoDoNode = glGetUniformLocation(cp->program, "acProporcaoDoNode");
    cp->locAcEntradaDePe = glGetUniformLocation(cp->program, "acEntradaDePe");
    cp->locAcCamada = glGetUniformLocation(cp->program, "acCamada");
    cp->locAcCamadaOrigem = glGetUniformLocation(cp->program, "acCamadaOrigem");
    cp->locAcCamadaParaTela = glGetUniformLocation(cp->program, "acCamadaParaTela");
    cp->locAcParaTela = glGetUniformLocation(cp->program, "acParaTela");
    cp->locAcCamadaPropria = glGetUniformLocation(cp->program, "acCamadaPropria");
    cp->locAcFolgaDaCamada = glGetUniformLocation(cp->program, "acFolgaDaCamada");
    cp->locAcAlemDaTela = glGetUniformLocation(cp->program, "acAlemDaTela");
    cp->locAcEntradaAlemDaTela = glGetUniformLocation(cp->program, "acEntradaAlemDaTela");
    cp->locAcVelocidadeDoAm = glGetUniformLocation(cp->program, "acVelocidadeDoAm");
    cp->locAcGiroPorQuadroDoAm = glGetUniformLocation(cp->program, "acGiroPorQuadroDoAm");
    cp->locAcEscalaPorQuadroDoAm = glGetUniformLocation(cp->program, "acEscalaPorQuadroDoAm");
    cp->locAcPivoDoAm = glGetUniformLocation(cp->program, "acPivoDoAm");
    cp->locAcStateFresh = glGetUniformLocation(cp->program, "acStateFresh");
    cp->locAcAmostras = glGetUniformLocation(cp->program, "acAmostras");
    cp->locAcMapaDeOutraCamada = glGetUniformLocation(cp->program, "acMapaDeOutraCamada");
    cp->locAcCaixaDoTexto = glGetUniformLocation(cp->program, "acCaixaDoTexto");
    cp->locAcTamanhoDoTexto = glGetUniformLocation(cp->program, "acTamanhoDoTexto");
    cp->locAcGlyphCount = glGetUniformLocation(cp->program, "acGlyphCount");
    cp->locAcGlyphBoxes = glGetUniformLocation(cp->program, "acGlyphBoxes");
    cp->locAcCamera3D = glGetUniformLocation(cp->program, "acCamera3D");
    cp->locAcCameraInvVP = glGetUniformLocation(cp->program, "acCameraInvVP");
    cp->locAcCameraOlho = glGetUniformLocation(cp->program, "acCameraOlho");
    cp->locAcCameraOlhoNova = glGetUniformLocation(cp->program, "acCameraOlhoNova");
    cp->locGradacaoPosExposicao = glGetUniformLocation(cp->program, "gradacaoPosExposicao");
    cp->locAcMtAtivo = glGetUniformLocation(cp->program, "acMtAtivo");
    cp->locAcMtCentro = glGetUniformLocation(cp->program, "acMtCentro");
    cp->locAcMtTam = glGetUniformLocation(cp->program, "acMtTam");
    cp->locAcMtSaida = glGetUniformLocation(cp->program, "acMtSaida");
    cp->locAcMtEspelhar = glGetUniformLocation(cp->program, "acMtEspelhar");
    cp->locAcMtFase = glGetUniformLocation(cp->program, "acMtFase");
    cp->locAcMtFaseH = glGetUniformLocation(cp->program, "acMtFaseH");
    cp->locMtAtivo = glGetUniformLocation(cp->program, "mtAtivo");
    cp->locMtCentro = glGetUniformLocation(cp->program, "mtCentro");
    cp->locMtTam = glGetUniformLocation(cp->program, "mtTam");
    cp->locMtSaida = glGetUniformLocation(cp->program, "mtSaida");
    cp->locMtEspelhar = glGetUniformLocation(cp->program, "mtEspelhar");
    cp->locMtFase = glGetUniformLocation(cp->program, "mtFase");
    cp->locMtFaseH = glGetUniformLocation(cp->program, "mtFaseH");
    cp->texLocs.reserve(def.textures.size());
    for (const auto& t : def.textures) {
        cp->texLocs.push_back(glGetUniformLocation(cp->program, t.id.c_str()));
    }
    cp->lutLocs.reserve(def.lutIds.size());
    for (const auto& lutId : def.lutIds) {
        cp->lutLocs.push_back(glGetUniformLocation(cp->program, lutId.c_str()));
    }
    cp->paramLocs.reserve(def.params.size());
    cp->paramFimLocs.reserve(def.params.size());
    cp->caminhoLocs.resize(def.params.size());
    for (size_t i = 0; i < def.params.size(); ++i) {
        const auto& p = def.params[i];
        const std::string glslName = GlslUniformNameForParam(p.id);
        cp->paramLocs.push_back(glGetUniformLocation(cp->program, glslName.c_str()));
        cp->paramFimLocs.push_back(glGetUniformLocation(cp->program, (p.id + "Fim").c_str()));
        if (p.kind == GlXmlParam::Kind::Caminho) {
            cp->caminhoLocs[i].count = cp->paramLocs.back();
            cp->caminhoLocs[i].proporcao = glGetUniformLocation(cp->program, (glslName + "Proporcao").c_str());
            cp->caminhoLocs[i].p0 = glGetUniformLocation(cp->program, (glslName + "P0").c_str());
            cp->caminhoLocs[i].p1 = glGetUniformLocation(cp->program, (glslName + "P1").c_str());
        }
    }
    if (def.id == "nova.effect.bccripple") {
        cp->locRpOnda = glGetUniformLocation(cp->program, "rpOnda");
        cp->locRpLuz = glGetUniformLocation(cp->program, "rpLuz");
        cp->locRpFase = glGetUniformLocation(cp->program, "rpFase");
        cp->locRpAltura = glGetUniformLocation(cp->program, "rpAltura");
        cp->locRpPerp = glGetUniformLocation(cp->program, "rpPerp");
        cp->locRpMeia = glGetUniformLocation(cp->program, "rpMeia");
        cp->locRpNivel = glGetUniformLocation(cp->program, "rpNivel");
        cp->locRpAmb = glGetUniformLocation(cp->program, "rpAmb");
        cp->locRpLuzAtiva = glGetUniformLocation(cp->program, "rpLuzAtiva");
        cp->locRpEf = glGetUniformLocation(cp->program, "rpEf");
        cp->locRpEt = glGetUniformLocation(cp->program, "rpEt");
        cp->locRpM = glGetUniformLocation(cp->program, "rpM");
        cp->locRpAspecto = glGetUniformLocation(cp->program, "rpAspecto");
        cp->locRpAngEst = glGetUniformLocation(cp->program, "rpAngEst");
        cp->locRpPinoX = glGetUniformLocation(cp->program, "rpPinoX");
        cp->locRpPinoY = glGetUniformLocation(cp->program, "rpPinoY");
    } else if (def.id == "nova.effect.bccrippledissolve") {
        cp->locRdAltura = glGetUniformLocation(cp->program, "rdAltura");
        cp->locRdMeia = glGetUniformLocation(cp->program, "rdMeia");
        cp->locRdPerp = glGetUniformLocation(cp->program, "rdPerp");
        cp->locRdInterno = glGetUniformLocation(cp->program, "rdInterno");
        cp->locRdRaio = glGetUniformLocation(cp->program, "rdRaio");
        cp->locRdQueda = glGetUniformLocation(cp->program, "rdQueda");
        cp->locRdFase = glGetUniformLocation(cp->program, "rdFase");
        cp->locRdNivel = glGetUniformLocation(cp->program, "rdNivel");
        cp->locRdK8 = glGetUniformLocation(cp->program, "rdK8");
        cp->locRdLuzAtiva = glGetUniformLocation(cp->program, "rdLuzAtiva");
        cp->locRdElev = glGetUniformLocation(cp->program, "rdElev");
        cp->locRdEf = glGetUniformLocation(cp->program, "rdEf");
        cp->locRdEt = glGetUniformLocation(cp->program, "rdEt");
        cp->locRdM = glGetUniformLocation(cp->program, "rdM");
        cp->locRdLobo = glGetUniformLocation(cp->program, "rdLobo");
        cp->locRdFoco = glGetUniformLocation(cp->program, "rdFoco");
    } else if (def.id == "nova.effect.aedropshadow") {
        cp->locDsDx = glGetUniformLocation(cp->program, "dsDx");
        cp->locDsDy = glGetUniformLocation(cp->program, "dsDy");
        cp->locDsRaio = glGetUniformLocation(cp->program, "dsRaio");
        cp->locDsN = glGetUniformLocation(cp->program, "dsN");
        cp->locDsOpacidade = glGetUniformLocation(cp->program, "dsOpacidade");
    }
    CachedProgram* outPtr = cp.get();
    st.programs[cacheKey] = std::move(cp);
    return outPtr;
}

TexBuffer* AcquireBuffer(GlRunnerState& st, int w, int h, GLenum filter, GLenum wrap, GLenum internalFormat, bool allowFallback = true) {
    for (auto& ptr : st.pool) {
        TexBuffer& b = *ptr;
        if (!b.inUse && b.w == w && b.h == h && b.internalFormat == internalFormat) {
            b.inUse = true;
            b.lastUsedSeq = ++st.poolSeq;
            if (b.filter != filter || b.wrap != wrap) {
                glBindTexture(GL_TEXTURE_2D, b.tex);
                if (b.filter != filter) {
                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, static_cast<GLint>(filter));
                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, static_cast<GLint>(filter));
                    b.filter = filter;
                }
                if (b.wrap != wrap) {
                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, static_cast<GLint>(wrap));
                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, static_cast<GLint>(wrap));
                    b.wrap = wrap;
                }
                glBindTexture(GL_TEXTURE_2D, 0);
            }
            return &b;
        }
    }

    const size_t wantedBytes = BufferByteSize(w, h, internalFormat);
    const size_t targetCap = (kMaxPoolBytes > wantedBytes) ? (kMaxPoolBytes - wantedBytes) : 0;
    EvictIdlePoolToBudget(st, targetCap, kMaxIdlePoolEntries > 0 ? kMaxIdlePoolEntries - 1 : 0);

    auto nb = std::make_unique<TexBuffer>();
    nb->w = w;
    nb->h = h;
    nb->filter = filter;
    nb->wrap = wrap;
    nb->internalFormat = internalFormat;
    nb->inUse = true;
    nb->lastUsedSeq = ++st.poolSeq;

    glGenTextures(1, &nb->tex);
    glBindTexture(GL_TEXTURE_2D, nb->tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, static_cast<GLint>(filter));
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, static_cast<GLint>(filter));
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, static_cast<GLint>(wrap));
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, static_cast<GLint>(wrap));
    while (glGetError() != GL_NO_ERROR) {}
    GLenum pixFmt = GL_RGBA;
    GLenum pixType = GL_UNSIGNED_BYTE;
    int unpackAlign = 4;
    switch (internalFormat) {
        case GL_RGBA16F: pixFmt = GL_RGBA; pixType = GL_HALF_FLOAT; break;
        case GL_RGBA32F: pixFmt = GL_RGBA; pixType = GL_FLOAT; break;
        case GL_R32F: pixFmt = GL_RED; pixType = GL_FLOAT; break;
        case GL_RGBA32UI: pixFmt = GL_RGBA_INTEGER; pixType = GL_UNSIGNED_INT; break;
        case GL_RG32UI: pixFmt = GL_RG_INTEGER; pixType = GL_UNSIGNED_INT; break;
        case GL_R32UI: pixFmt = GL_RED_INTEGER; pixType = GL_UNSIGNED_INT; break;
        case GL_RG32I: pixFmt = GL_RG_INTEGER; pixType = GL_INT; break;
        case GL_R32I: pixFmt = GL_RED_INTEGER; pixType = GL_INT; break;
        case GL_RG8UI: pixFmt = GL_RG_INTEGER; pixType = GL_UNSIGNED_BYTE; unpackAlign = 1; break;
        case GL_R8UI: pixFmt = GL_RED_INTEGER; pixType = GL_UNSIGNED_BYTE; unpackAlign = 1; break;
        default: pixFmt = GL_RGBA; pixType = GL_UNSIGNED_BYTE; break;
    }
    if (unpackAlign != 4) glPixelStorei(GL_UNPACK_ALIGNMENT, unpackAlign);
    glTexImage2D(GL_TEXTURE_2D, 0, static_cast<GLint>(internalFormat), w, h, 0, pixFmt, pixType, nullptr);
    if (unpackAlign != 4) glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    const bool texAllocErr = (glGetError() != GL_NO_ERROR);

    glGenFramebuffers(1, &nb->fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, nb->fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, nb->tex, 0);
    GLenum status = texAllocErr ? GL_FRAMEBUFFER_UNSUPPORTED : glCheckFramebufferStatus(GL_FRAMEBUFFER);
    if (status != GL_FRAMEBUFFER_COMPLETE && allowFallback && internalFormat != GL_RGBA8) {
        nb->internalFormat = GL_RGBA8;
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, nb->tex, 0);
        status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    }
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glBindTexture(GL_TEXTURE_2D, 0);
    if (status != GL_FRAMEBUFFER_COMPLETE) {
        LOGE("AcquireBuffer FBO incomplete: 0x%x (%dx%d)", status, w, h);
        SetXmlFxError("FBO incomplete in AcquireBuffer");
        glDeleteFramebuffers(1, &nb->fbo);
        glDeleteTextures(1, &nb->tex);
        return nullptr;
    }

    nb->byteSize = BufferByteSize(nb->w, nb->h, nb->internalFormat);
    st.poolBytes += nb->byteSize;
    TexBuffer* outPtr = nb.get();
    st.pool.push_back(std::move(nb));
    return outPtr;
}

void ClearBuffer(const TexBuffer* buf) {
    if (!buf) return;
    glBindFramebuffer(GL_FRAMEBUFFER, buf->fbo);
    glViewport(0, 0, buf->w, buf->h);
    glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
    glClear(GL_COLOR_BUFFER_BIT);
}

void ReleaseAllBuffers(GlRunnerState& st) {
    for (auto& b : st.pool) {
        b->inUse = false;
    }
    EvictIdlePoolToBudget(st, kMaxPoolBytes, kMaxIdlePoolEntries);
}

void ReleaseUnusedChainBuffers(GlRunnerState& st, const TexBuffer* keepA, const TexBuffer* keepB, const TexBuffer* keepC = nullptr) {
    for (auto& b : st.pool) {
        if (b->inUse && b.get() != keepA && b.get() != keepB && b.get() != keepC) {
            b->inUse = false;
        }
    }
}

void DrawFullscreen(GLuint fbo, int w, int h, GLuint vao) {
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glViewport(0, 0, w, h);
    glBindVertexArray(vao);
    glDrawArrays(GL_TRIANGLES, 0, 3);
}

void CopyBuffer(const GlRunnerState& st, const TexBuffer* src, const TexBuffer* dst) {
    if (!src || !dst || src == dst) return;
    if (src->internalFormat == dst->internalFormat && src->w == dst->w && src->h == dst->h) {
        glBindFramebuffer(GL_READ_FRAMEBUFFER, src->fbo);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, dst->fbo);
        glBlitFramebuffer(0, 0, src->w, src->h, 0, 0, dst->w, dst->h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
        return;
    }
    glUseProgram(st.copyProg);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, src->tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glUniform1i(st.copyTexLoc, 0);
    DrawFullscreen(dst->fbo, dst->w, dst->h, st.vao);
    glBindTexture(GL_TEXTURE_2D, 0);
    glUseProgram(0);
}

} // namespace

std::shared_ptr<GlXmlEffectDef> ParseGlXmlEffect(const XmlNode& root, std::string* error) {
    const XmlNode* passesNode = FindChild(root, "passes");
    const char* id = root.attr("id");
    std::vector<const XmlNode*> shaderNodes;
    for (const auto& c : root.children) {
        if (c->name == "shader") shaderNodes.push_back(c.get());
    }
    const bool isKnownXmlPrefix = id && (
        std::strncmp(id, "nova.effect.", 12) == 0 ||
        std::strncmp(id, "nv.effect.", 10) == 0 ||
        std::strncmp(id, "gm.custom.", 10) == 0);
    if (shaderNodes.empty() && !passesNode && !isKnownXmlPrefix) {
        return nullptr;
    }
    if (!id || !*id) {
        if (error) *error = "xml effect missing id";
        return nullptr;
    }
    if (shaderNodes.empty()) {
        if (error) *error = "xml effect missing <shader>";
        return nullptr;
    }

    auto hasNonSpace = [](const std::string& s) {
        return s.find_first_not_of(" \t\r\n") != std::string::npos;
    };
    std::unordered_map<std::string, std::string> shadersByKey;
    std::vector<std::string> orderedShaders;
    for (const XmlNode* sn : shaderNodes) {
        if (!hasNonSpace(sn->text)) continue;
        orderedShaders.push_back(sn->text);
        if (const char* sid = sn->attr("id"); sid && *sid) {
            shadersByKey[sid] = sn->text;
        }
        if (const char* sname = sn->attr("name"); sname && *sname) {
            shadersByKey[sname] = sn->text;
        }
    }
    if (orderedShaders.empty()) {
        if (error) *error = "xml effect <shader> is empty";
        return nullptr;
    }

    auto def = std::make_shared<GlXmlEffectDef>();
    def->id = id;
    if (const char* stg = root.attr("stage"); stg && *stg) def->stage = stg;
    if (const char* lk = root.attr("looks"); lk && *lk) def->looksCode = lk;
    def->shaderBody = orderedShaders[0];
    def->hasPerPassShaders = (orderedShaders.size() > 1);
    if (const XmlNode* iterNode = FindChild(root, "iterations")) {
        if (const char* p = iterNode->attr("param"); p && *p) {
            def->iterationsParam = p;
        }
    }
    if (const XmlNode* shutterNode = FindChild(root, "shutter")) {
        def->hasShutter = true;
        def->shutterFrames = ParseBoolAttr(shutterNode->attr("frames"), false);
        if (const char* a = shutterNode->attr("angle"); a && *a) {
            def->shutterAngleParam = a;
        }
        if (const char* s = shutterNode->attr("shift"); s && *s) {
            def->shutterShiftParam = s;
        }
        if (const char* comp = shutterNode->attr("composition"); comp && *comp) {
            def->shutterCompParam = comp;
        }
    }

    if (const XmlNode* paramsNode = FindChild(root, "params")) {
        for (const auto& c : paramsNode->children) {
            if (c->name == "section" || c->name == "tip" || c->name == "preset" || c->name == "preview") {
                continue;
            }
            const char* pid = c->attr("id");
            if (!pid || !*pid) continue;
            if (c->name == "texture") {
                GlXmlTexture tex;
                tex.id = pid;
                const char* src = c->attr("src");
                const char* srcType = c->attr("srcType");
                if (!src || !*src) src = srcType;
                const bool isImageByType = (srcType && std::strcmp(srcType, "image") == 0);
                const char* emptyAttr = c->attr("empty");
                tex.emptyTransparent = (emptyAttr && std::strcmp(emptyAttr, "transparent") == 0);
                if (!src || !*src || std::strcmp(src, "buffer") == 0) {
                    tex.srcKind = GlXmlTexSrc::Buffer;
                } else if (std::strcmp(src, "content") == 0) {
                    tex.srcKind = GlXmlTexSrc::Content;
                    tex.isContent = true;
                } else if (std::strcmp(src, "backdrop") == 0 || std::strcmp(src, "comp") == 0) {
                    tex.srcKind = GlXmlTexSrc::Backdrop;
                    tex.isBackdrop = true;
                    def->needsBackdrop = true;
                } else if (std::strcmp(src, "original") == 0) {
                    tex.srcKind = GlXmlTexSrc::Original;
                    def->needsSrcRaw = true;
                } else if (std::strcmp(src, "layer") == 0 || std::strcmp(src, "camada") == 0) {
                    tex.srcKind = GlXmlTexSrc::Layer;
                    if (!tex.emptyTransparent) {
                        def->needsSrcRaw = true;
                        def->hasLayerSelfFallback = true;
                    }
                } else if (std::strcmp(src, "mask") == 0) {
                    tex.srcKind = GlXmlTexSrc::Mask;
                } else if (std::strcmp(src, "image") == 0 || isImageByType || LooksLikeAssetImagePath(src)) {
                    tex.srcKind = GlXmlTexSrc::Image;
                    const char* filesAttr = c->attr("files");
                    if (filesAttr && *filesAttr) {
                        for (const std::string& tok : SplitDelim(filesAttr, '|')) {
                            const std::string trimmed = TrimStr(tok.c_str(), tok.size());
                            if (!trimmed.empty()) tex.imageFiles.push_back(trimmed);
                        }
                    } else if (std::strcmp(src, "image") != 0) {
                        const std::string trimmed = TrimStr(src, std::strlen(src));
                        if (!trimmed.empty()) tex.imageFiles.push_back(trimmed);
                    }
                    if (const char* fromAttr = c->attr("from"); fromAttr && *fromAttr) {
                        tex.selectorParam = fromAttr;
                    }
                    const char* hint = (filesAttr && *filesAttr) ? filesAttr : src;
                    tex.isSimplexTable = (hint && std::strstr(hint, "ssimplex") != nullptr) ||
                                         (std::strcmp(pid, "tabSimplex") == 0);
                    if (tex.isSimplexTable) {
                        tex.procTexKind = GlXmlProcTexKind::SimplexTable;
                    } else if (hint) {
                        if (std::strstr(hint, "filmdamage/tabelas") != nullptr) tex.procTexKind = GlXmlProcTexKind::FilmDamageTabelas;
                        else if (std::strstr(hint, "stamps_stains") != nullptr) tex.procTexKind = GlXmlProcTexKind::FilmDamageStain;
                        else if (std::strstr(hint, "stamps_dust") != nullptr) tex.procTexKind = GlXmlProcTexKind::FilmDamageDust;
                        else if (std::strstr(hint, "stamps_hairs") != nullptr) tex.procTexKind = GlXmlProcTexKind::FilmDamageHair;
                        else if (std::strstr(hint, "stamps_scratches") != nullptr) tex.procTexKind = GlXmlProcTexKind::FilmDamageScratch;
                        else if (std::strstr(hint, "sshake") != nullptr) tex.procTexKind = GlXmlProcTexKind::SShake;
                        else if (std::strstr(hint, "sflicker") != nullptr) tex.procTexKind = GlXmlProcTexKind::SFlicker;
                        else if (std::strstr(hint, "bccglint") != nullptr) tex.procTexKind = GlXmlProcTexKind::BccGlint;
                        else if (std::strstr(hint, "bccdb/graus") != nullptr) tex.procTexKind = GlXmlProcTexKind::BccDbGraus;
                        else if (std::strstr(hint, "wavewarp/tabelas") != nullptr) tex.procTexKind = GlXmlProcTexKind::AeWaveWarp;
                        else if (std::strstr(hint, "curvas_ae") != nullptr) tex.procTexKind = GlXmlProcTexKind::AeBrightnessContrast;
                    }
                } else if (std::strcmp(src, "history") == 0) {
                    tex.srcKind = GlXmlTexSrc::History;
                    tex.historyOffset = std::max(1, ParseIntAttr(c->attr("offset"), 1));
                    if (const char* sp = c->attr("spacing"); sp && *sp) tex.historySpacingParam = sp;
                    if (const char* aw = c->attr("activeWhen"); aw && *aw) tex.activeWhenParam = aw;
                    def->needsHistory = true;
                    def->needsSrcRaw = true;
                    def->maxHistoryOffset = std::max(def->maxHistoryOffset, tex.historyOffset);
                } else if (std::strcmp(src, "quadro") == 0) {
                    tex.srcKind = GlXmlTexSrc::Quadro;
                    tex.historyOffset = std::max(0, ParseIntAttr(c->attr("offset"), 0));
                    def->needsHistory = true;
                    def->needsSrcRaw = true;
                    def->maxHistoryOffset = std::max(def->maxHistoryOffset, 8);
                } else if (std::strcmp(src, "state") == 0) {
                    tex.srcKind = GlXmlTexSrc::State;
                    const char* mem = c->attr("memory");
                    tex.stateMemoryCache = (mem && std::strcmp(mem, "cache") == 0);
                    def->needsState = true;
                } else if (std::strcmp(src, "audio") == 0) {
                    tex.srcKind = GlXmlTexSrc::Audio;
                } else if (std::strcmp(src, "spectrum") == 0) {
                    tex.srcKind = GlXmlTexSrc::Spectrum;
                } else if (std::strcmp(src, "waveform") == 0) {
                    tex.srcKind = GlXmlTexSrc::Waveform;
                } else if (std::strcmp(src, "colorista-curves") == 0) {
                    tex.srcKind = GlXmlTexSrc::ColoristaCurves;
                } else if (std::strcmp(src, "colorista-regions") == 0) {
                    tex.srcKind = GlXmlTexSrc::ColoristaRegions;
                    def->needsSrcRaw = true;
                } else if (std::strcmp(src, "colorista-key") == 0) {
                    tex.srcKind = GlXmlTexSrc::ColoristaKey;
                } else if (std::strcmp(src, "filmconvert-lut") == 0) {
                    tex.srcKind = GlXmlTexSrc::FilmConvertLut;
                } else if (std::strcmp(src, "filmconvert-grain") == 0) {
                    tex.srcKind = GlXmlTexSrc::FilmConvertGrain;
                } else if (std::strcmp(src, "video") == 0) {
                    tex.srcKind = GlXmlTexSrc::Video;
                    const char* filesAttr = c->attr("files");
                    if (filesAttr && *filesAttr) {
                        for (const std::string& tok : SplitDelim(filesAttr, '|')) {
                            const std::string trimmed = TrimStr(tok.c_str(), tok.size());
                            if (!trimmed.empty()) tex.imageFiles.push_back(trimmed);
                        }
                    }
                    if (const char* fromAttr = c->attr("from"); fromAttr && *fromAttr) {
                        tex.selectorParam = fromAttr;
                    }
                } else {
                    tex.srcKind = GlXmlTexSrc::Custom;
                    def->needsSrcRaw = true;
                }
                tex.pack = std::max(1, ParseIntAttr(c->attr("pack"), 1));
                tex.scale = std::max(0.001f, ParseFloatAttr(c->attr("scale"), 1.0f));
                tex.width = std::max(0, ParseIntAttr(c->attr("width"), 0));
                tex.height = std::max(0, ParseIntAttr(c->attr("height"), 0));
                tex.margin = std::max(0, ParseIntAttr(c->attr("margin"), 0));
                const char* filter = c->attr("filter");
                tex.filter = (filter && std::strcmp(filter, "nearest") == 0) ? GL_NEAREST : GL_LINEAR;
                const char* wrap = c->attr("wrap");
                if (wrap && std::strcmp(wrap, "repeat") == 0) {
                    tex.wrap = GL_REPEAT;
                } else if (wrap && (std::strcmp(wrap, "mirror") == 0 || std::strcmp(wrap, "mirrored_repeat") == 0)) {
                    tex.wrap = GL_MIRRORED_REPEAT;
                } else {
                    tex.wrap = GL_CLAMP_TO_EDGE;
                }
                const char* fmt = c->attr("format");
                const char* prec = c->attr("precision");
                tex.isSrgb = (fmt && std::strcmp(fmt, "srgb") == 0);
                tex.isHalf = (prec && std::strcmp(prec, "half") == 0) ||
                             (fmt && (std::strcmp(fmt, "rgba16f") == 0 || std::strcmp(fmt, "float") == 0));
                tex.isHighp = (prec && std::strcmp(prec, "highp") == 0);
                def->textures.push_back(std::move(tex));
            } else if (c->name == "slider" || c->name == "spinner") {
                const char* opts = c->attr("options");
                if (opts && *opts) {
                    GlXmlParam p;
                    p.id = pid;
                    p.kind = GlXmlParam::Kind::Selector;
                    p.defaultInt = ParseIntAttr(c->attr("default"), 0);
                    p.defaultAnim.value = {static_cast<float>(p.defaultInt)};
                    def->defaults[p.id] = p.defaultAnim;
                    def->params.push_back(std::move(p));
                } else {
                    GlXmlParam p;
                    p.id = pid;
                    p.kind = GlXmlParam::Kind::Slider;
                    p.defaultFloat = ParseFloatAttr(c->attr("default"), 0.0f);
                    p.defaultAnim.value = {p.defaultFloat};
                    def->defaults[p.id] = p.defaultAnim;
                    def->params.push_back(std::move(p));
                }
            } else if (c->name == "switch") {
                GlXmlParam p;
                p.id = pid;
                p.kind = GlXmlParam::Kind::Switch;
                p.defaultBool = ParseBoolAttr(c->attr("default"), false);
                p.defaultAnim.value = {p.defaultBool ? 1.0f : 0.0f};
                def->defaults[p.id] = p.defaultAnim;
                def->params.push_back(std::move(p));
            } else if (c->name == "selector") {
                GlXmlParam p;
                p.id = pid;
                p.kind = GlXmlParam::Kind::Selector;
                const char* valsAttr = c->attr("values");
                if (valsAttr && *valsAttr) {
                    for (const auto& tok : SplitDelim(valsAttr, '|')) {
                        p.selectorValues.push_back(ParseIntAttr(tok.c_str(), 0));
                    }
                } else {
                    for (const auto& sub : c->children) {
                        if (sub->name == "choice" || sub->name == "option") {
                            if (const char* v = sub->attr("value")) {
                                p.selectorValues.push_back(ParseIntAttr(v, static_cast<int>(p.selectorValues.size())));
                            }
                        }
                    }
                }
                int rawDef = ParseIntAttr(c->attr("default"), 0);
                int idx = rawDef;
                if (!p.selectorValues.empty()) {
                    auto found = std::find(p.selectorValues.begin(), p.selectorValues.end(), rawDef);
                    if (found != p.selectorValues.end()) {
                        idx = static_cast<int>(found - p.selectorValues.begin());
                    } else {
                        idx = std::clamp(rawDef, 0, static_cast<int>(p.selectorValues.size()) - 1);
                    }
                }
                p.defaultInt = idx;
                p.defaultAnim.value = {static_cast<float>(idx)};
                def->defaults[p.id] = p.defaultAnim;
                def->params.push_back(std::move(p));
            } else if (c->name == "color") {
                GlXmlParam p;
                p.id = pid;
                p.kind = GlXmlParam::Kind::Color;
                if (!ParseHexColor(c->attr("default"), p.defaultVec)) {
                    p.defaultVec[0] = 1.0f;
                    p.defaultVec[1] = 1.0f;
                    p.defaultVec[2] = 1.0f;
                    p.defaultVec[3] = 1.0f;
                }
                p.defaultAnim.value = {p.defaultVec[3], p.defaultVec[0], p.defaultVec[1], p.defaultVec[2]};
                def->defaults[p.id] = p.defaultAnim;
                def->params.push_back(std::move(p));
            } else if (c->name == "point") {
                GlXmlParam p;
                p.id = pid;
                p.kind = GlXmlParam::Kind::Point;
                float dx = 0.5f;
                float dy = 0.5f;
                if (const char* d = c->attr("default")) {
                    float xy[2] = {0.5f, 0.5f};
                    ParseFloatList(d, xy, 2);
                    dx = xy[0];
                    dy = xy[1];
                }
                const char* attrX = c->attr("defaultX");
                if (!attrX || !*attrX) attrX = c->attr("default-x");
                const char* attrY = c->attr("defaultY");
                if (!attrY || !*attrY) attrY = c->attr("default-y");
                dx = ParseFloatAttr(attrX, dx);
                dy = ParseFloatAttr(attrY, dy);
                p.defaultVec[0] = dx;
                p.defaultVec[1] = dy;
                p.defaultAnim.value = {dx, dy};
                def->defaults[p.id] = p.defaultAnim;
                def->params.push_back(std::move(p));
            } else if (c->name == "xyz" || c->name == "hue-disc") {
                GlXmlParam p;
                p.id = pid;
                p.kind = GlXmlParam::Kind::Xyz;
                float xyz[3] = {0.0f, 0.0f, 0.0f};
                if (const char* d = c->attr("default")) {
                    ParseFloatList(d, xyz, 3);
                }
                xyz[0] = ParseFloatAttr(c->attr("defaultX"), xyz[0]);
                xyz[1] = ParseFloatAttr(c->attr("defaultY"), xyz[1]);
                xyz[2] = ParseFloatAttr(c->attr("defaultZ"), xyz[2]);
                p.defaultVec[0] = xyz[0];
                p.defaultVec[1] = xyz[1];
                p.defaultVec[2] = xyz[2];
                p.defaultAnim.value = {xyz[0], xyz[1], xyz[2]};
                def->defaults[p.id] = p.defaultAnim;
                def->params.push_back(std::move(p));
            } else if (c->name == "orient") {
                GlXmlParam p;
                p.id = pid;
                p.kind = GlXmlParam::Kind::Orient;
                float xyz[3] = {0.0f, 0.0f, 0.0f};
                if (const char* d = c->attr("default")) {
                    ParseFloatList(d, xyz, 3);
                }
                p.defaultVec[0] = xyz[0];
                p.defaultVec[1] = xyz[1];
                p.defaultVec[2] = xyz[2];
                p.defaultAnim.value = {xyz[0], xyz[1], xyz[2]};
                def->defaults[p.id] = p.defaultAnim;
                def->params.push_back(std::move(p));
            } else if (c->name == "flare") {
                GlXmlParam p;
                p.id = pid;
                p.kind = GlXmlParam::Kind::Selector;
                p.defaultInt = 0;
                p.defaultAnim.value = {0.0f};
                def->defaults[p.id] = p.defaultAnim;
                def->params.push_back(std::move(p));
            } else if (c->name == "caminho") {
                GlXmlParam p;
                p.id = pid;
                p.kind = GlXmlParam::Kind::Caminho;
                p.defaultInt = 0;
                p.defaultAnim.value = {0.0f};
                def->defaults[p.id] = p.defaultAnim;
                def->params.push_back(std::move(p));
            } else if (c->name == "cycle") {
                GlXmlTexture tex;
                tex.id = pid;
                tex.srcKind = GlXmlTexSrc::Cycle;
                tex.cyclePresetParam = std::string(pid) + "Preset";
                tex.filter = GL_LINEAR;
                tex.wrap = GL_CLAMP_TO_EDGE;
                def->textures.push_back(std::move(tex));
                Anim defPreset;
                defPreset.value = {0.0f};
                def->defaults[std::string(pid) + "Preset"] = defPreset;
            } else if (c->name == "curve") {
                GlXmlTexture tex;
                tex.id = pid;
                tex.srcKind = GlXmlTexSrc::Curve;
                tex.filter = GL_LINEAR;
                tex.wrap = GL_CLAMP_TO_EDGE;
                def->textures.push_back(std::move(tex));
                for (const char* k : {"curveContrast", "curveShadows", "curveMidtones", "curveHighlights", "curveRed", "curveGreen", "curveBlue"}) {
                    Anim a;
                    a.value = {0.0f};
                    def->defaults[k] = a;
                }
            } else if (c->name == "node-grading") {
                GlXmlTexture tex;
                tex.id = pid;
                tex.srcKind = GlXmlTexSrc::NodeGrading3D;
                tex.is3D = true;
                tex.isHalf = true;
                tex.filter = GL_LINEAR;
                tex.wrap = GL_CLAMP_TO_EDGE;
                def->textures.push_back(std::move(tex));
            } else if (c->name == "lut") {
                def->lutIds.push_back(pid);
            }
        }
    }

    if (passesNode) {
        for (const auto& c : passesNode->children) {
            if (c->name != "pass") continue;
            GlXmlPass pass;
            if (const char* tgt = c->attr("target")) {
                pass.targets = SplitDelim(tgt, ',');
                if (static_cast<int>(pass.targets.size()) > def->maxOutputs) {
                    def->maxOutputs = std::min<int>(4, static_cast<int>(pass.targets.size()));
                }
            }
            if (const char* sZero = c->attr("skipIfZero")) {
                pass.skipIfZero = SplitDelim(sZero, ',');
            }
            if (const char* sDiff = c->attr("skipIfDifferent")) {
                auto pair = SplitDelim(sDiff, ',');
                if (pair.size() >= 2) pass.skipIfDifferent = {pair[0], pair[1]};
            }
            if (const char* sEq = c->attr("skipIfEqual")) {
                auto pair = SplitDelim(sEq, ',');
                if (pair.size() >= 2) pass.skipIfEqual = {pair[0], pair[1]};
            }
            if (const char* blend = c->attr("blend")) {
                pass.additive = (std::strcmp(blend, "additive") == 0);
            }
            if (const char* aSrc = c->attr("analysisSource"); aSrc && *aSrc) {
                pass.analysisSource = aSrc;
                for (auto& tex : def->textures) {
                    if (tex.id == pass.analysisSource) tex.isAnalysisTarget = true;
                }
                for (const auto& tName : pass.targets) {
                    for (auto& tex : def->textures) {
                        if (tex.id == tName) tex.isAnalysisTarget = true;
                    }
                }
            }
            if (const char* aParams = c->attr("analysisParams"); aParams && *aParams) {
                pass.analysisParams = SplitDelim(aParams, ',');
            }
            if (const char* sh = c->attr("shader"); sh && *sh) {
                pass.shaderId = sh;
                def->hasPerPassShaders = true;
                auto sit = shadersByKey.find(pass.shaderId);
                if (sit != shadersByKey.end()) {
                    pass.shaderBody = sit->second;
                } else {
                    char* end = nullptr;
                    long idx = std::strtol(sh, &end, 10);
                    if (end != sh && idx >= 0 && static_cast<size_t>(idx) < orderedShaders.size()) {
                        pass.shaderBody = orderedShaders[static_cast<size_t>(idx)];
                    }
                }
            } else if (orderedShaders.size() > 1) {
                const size_t pIdx = def->passes.size();
                if (pIdx < orderedShaders.size()) {
                    pass.shaderBody = orderedShaders[pIdx];
                }
            }
            def->passes.push_back(std::move(pass));
        }
    }

    auto scanMaxOutputs = [&](const std::string& s) {
        if (s.find("fragColor3") != std::string::npos) {
            def->maxOutputs = std::max(def->maxOutputs, 4);
        } else if (s.find("fragColor2") != std::string::npos) {
            def->maxOutputs = std::max(def->maxOutputs, 3);
        } else if (s.find("fragColor1") != std::string::npos) {
            def->maxOutputs = std::max(def->maxOutputs, 2);
        }
    };
    auto scanUsesTime = [&](const std::string& s) {
        if (ContainsIdentifier(s, "acTime") ||
            ContainsIdentifier(s, "acProgress") ||
            ContainsIdentifier(s, "_Time")) {
            def->usesTime = true;
        }
    };
    scanMaxOutputs(def->shaderBody);
    scanUsesTime(def->shaderBody);
    for (const auto& p : def->passes) {
        if (!p.shaderBody.empty()) {
            scanMaxOutputs(p.shaderBody);
            scanUsesTime(p.shaderBody);
        }
    }

    if (def->passes.empty()) {
        // Single-pass XML effects omit <passes>; synthesize a default pass targeting final output (acPass = 0).
        GlXmlPass defaultPass;
        def->passes.push_back(std::move(defaultPass));
    }

    return def;
}

void ResetMrtAttachments(GLuint mrtFbo, GLuint color0Tex = 0) {
    glBindFramebuffer(GL_FRAMEBUFFER, mrtFbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, color0Tex, 0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_TEXTURE_2D, 0, 0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT2, GL_TEXTURE_2D, 0, 0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT3, GL_TEXTURE_2D, 0, 0);
    const GLenum singleBuf = GL_COLOR_ATTACHMENT0;
    glDrawBuffers(1, &singleBuf);
    glReadBuffer(GL_COLOR_ATTACHMENT0);
}

bool CopyTexBufferToCachedTex(GlRunnerState& st, const TexBuffer* src, CachedTex& dst) {
    if (!src || src->w <= 0 || src->h <= 0) return false;
    const GLenum fmt = src->internalFormat;
    const size_t bpp = (fmt == GL_RGBA16F) ? 8u : 4u;
    const size_t neededBytes = static_cast<size_t>(src->w) * static_cast<size_t>(src->h) * bpp;
    bool allocated = false;
    if (dst.tex == 0 || dst.w != src->w || dst.h != src->h || dst.internalFormat != fmt) {
        DeleteCachedTex(st, dst);
        glGenTextures(1, &dst.tex);
        glBindTexture(GL_TEXTURE_2D, dst.tex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, static_cast<GLint>(src->filter));
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, static_cast<GLint>(src->filter));
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, static_cast<GLint>(src->wrap));
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, static_cast<GLint>(src->wrap));
        const GLenum pixType = (fmt == GL_RGBA16F) ? GL_HALF_FLOAT : GL_UNSIGNED_BYTE;
        glTexImage2D(GL_TEXTURE_2D, 0, static_cast<GLint>(fmt), src->w, src->h, 0, GL_RGBA, pixType, nullptr);
        glBindTexture(GL_TEXTURE_2D, 0);
        dst.w = src->w;
        dst.h = src->h;
        dst.internalFormat = fmt;
        dst.byteSize = neededBytes;
        st.fxCacheBytes += neededBytes;
        allocated = true;
    } else {
        glBindTexture(GL_TEXTURE_2D, dst.tex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, static_cast<GLint>(src->filter));
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, static_cast<GLint>(src->filter));
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, static_cast<GLint>(src->wrap));
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, static_cast<GLint>(src->wrap));
        glBindTexture(GL_TEXTURE_2D, 0);
    }

    ResetMrtAttachments(st.mrtFbo, dst.tex);
    const bool ok = !allocated || (glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE);
    if (ok) {
        glBindFramebuffer(GL_READ_FRAMEBUFFER, src->fbo);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, st.mrtFbo);
        glBlitFramebuffer(0, 0, src->w, src->h, 0, 0, dst.w, dst.h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    }
    ResetMrtAttachments(st.mrtFbo, 0);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    if (!ok) DeleteCachedTex(st, dst);
    return ok;
}

void BlitCachedTexToBuffer(GlRunnerState& st, const CachedTex& src, const TexBuffer* dst) {
    if (!dst || src.tex == 0 || src.w <= 0 || src.h <= 0) return;
    ResetMrtAttachments(st.mrtFbo, src.tex);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, st.mrtFbo);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, dst->fbo);
    glBlitFramebuffer(0, 0, src.w, src.h, 0, 0, dst->w, dst->h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    ResetMrtAttachments(st.mrtFbo, 0);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

void RunBlobAnalysisPass(
    GlRunnerState& st,
    LayerFxCacheEntry* cacheEntry,
    const TexBuffer* srcBuf,
    const TexBuffer* dstBuf,
    float cut,
    float minArea,
    float maxArea) {
    if (!srcBuf || !dstBuf || dstBuf->w <= 0 || dstBuf->h <= 0) return;
    const int aw = std::clamp(srcBuf->w, 1, 160);
    const int ah = std::clamp(srcBuf->h, 1, 96);
    TexBuffer* downBuf = AcquireBuffer(st, aw, ah, GL_LINEAR, GL_CLAMP_TO_EDGE, GL_RGBA8);
    if (!downBuf) return;

    glBindFramebuffer(GL_READ_FRAMEBUFFER, srcBuf->fbo);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, downBuf->fbo);
    glBlitFramebuffer(0, 0, srcBuf->w, srcBuf->h, 0, 0, aw, ah, GL_COLOR_BUFFER_BIT, GL_LINEAR);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, downBuf->fbo);
    std::vector<uint8_t> rgba(static_cast<size_t>(aw) * ah * 4);
    glReadPixels(0, 0, aw, ah, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
    glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);

    const uint8_t thrByte = static_cast<uint8_t>(std::clamp(std::lround(cut * 255.0f), 0L, 254L));
    const int totalPx = aw * ah;
    std::vector<uint8_t> visited(static_cast<size_t>(totalPx), 0);
    struct DetectedBlob {
        float cx, cy, hw, hh, area;
        int matchedIdx = -1;
        int id = 0;
        bool born = false;
        std::deque<std::pair<float, float>> trail;
    };
    std::vector<DetectedBlob> blobs;
    std::vector<int> queue;
    queue.reserve(512);

    for (int y = 0; y < ah; ++y) {
        for (int x = 0; x < aw; ++x) {
            const int idx0 = y * aw + x;
            if (visited[idx0] || rgba[static_cast<size_t>(idx0) * 4] <= thrByte) continue;
            visited[idx0] = 1;
            queue.clear();
            queue.push_back(idx0);
            int minX = x, maxX = x, minY = y, maxY = y;
            double sumX = 0.0, sumY = 0.0;
            size_t head = 0;
            while (head < queue.size()) {
                const int cur = queue[head++];
                const int cx = cur % aw;
                const int cy = cur / aw;
                minX = std::min(minX, cx); maxX = std::max(maxX, cx);
                minY = std::min(minY, cy); maxY = std::max(maxY, cy);
                sumX += cx + 0.5;
                sumY += cy + 0.5;
                const int nx[4] = {cx - 1, cx + 1, cx, cx};
                const int ny[4] = {cy, cy, cy - 1, cy + 1};
                for (int d = 0; d < 4; ++d) {
                    if (nx[d] < 0 || nx[d] >= aw || ny[d] < 0 || ny[d] >= ah) continue;
                    const int ni = ny[d] * aw + nx[d];
                    if (!visited[ni] && rgba[static_cast<size_t>(ni) * 4] > thrByte) {
                        visited[ni] = 1;
                        queue.push_back(ni);
                    }
                }
            }
            const float area = static_cast<float>(queue.size()) / static_cast<float>(totalPx);
            if (area >= minArea && area <= maxArea) {
                DetectedBlob b;
                b.cx = std::clamp(static_cast<float>(sumX / (queue.size() * aw)), 0.0f, 1.0f);
                b.cy = std::clamp(static_cast<float>(sumY / (queue.size() * ah)), 0.0f, 1.0f);
                b.hw = std::clamp(0.5f * static_cast<float>(maxX - minX + 1) / static_cast<float>(aw), 0.004f, 1.0f);
                b.hh = std::clamp(0.5f * static_cast<float>(maxY - minY + 1) / static_cast<float>(ah), 0.004f, 1.0f);
                b.area = area;
                blobs.push_back(std::move(b));
            }
        }
    }

    std::sort(blobs.begin(), blobs.end(), [](const DetectedBlob& a, const DetectedBlob& b) {
        return a.area > b.area;
    });
    const int maxBlobs = std::min<int>(24, std::max(0, (dstBuf->w - 8) / 9));
    if (static_cast<int>(blobs.size()) > maxBlobs) {
        blobs.resize(static_cast<size_t>(maxBlobs));
    }

    if (cacheEntry) {
        std::vector<bool> prevUsed(cacheEntry->trackedBlobs.size(), false);
        for (auto& b : blobs) {
            float bestDist = 0.18f * 0.18f;
            int bestIdx = -1;
            for (size_t i = 0; i < cacheEntry->trackedBlobs.size(); ++i) {
                if (prevUsed[i]) continue;
                const float dx = b.cx - cacheEntry->trackedBlobs[i].cx;
                const float dy = b.cy - cacheEntry->trackedBlobs[i].cy;
                const float d2 = dx * dx + dy * dy;
                if (d2 < bestDist) {
                    bestDist = d2;
                    bestIdx = static_cast<int>(i);
                }
            }
            if (bestIdx >= 0) {
                prevUsed[static_cast<size_t>(bestIdx)] = true;
                b.id = cacheEntry->trackedBlobs[static_cast<size_t>(bestIdx)].id;
                b.trail = cacheEntry->trackedBlobs[static_cast<size_t>(bestIdx)].trail;
                b.born = false;
            } else {
                b.id = std::max(1, cacheEntry->nextBlobId++);
                b.born = true;
            }
            b.trail.push_back({b.cx, b.cy});
            while (b.trail.size() > 5) b.trail.pop_front();
        }
        cacheEntry->trackedBlobs.clear();
        for (const auto& b : blobs) {
            TrackedBlobState ts;
            ts.id = b.id;
            ts.cx = b.cx;
            ts.cy = b.cy;
            ts.trail = b.trail;
            cacheEntry->trackedBlobs.push_back(std::move(ts));
        }
    } else {
        for (size_t i = 0; i < blobs.size(); ++i) {
            blobs[i].id = static_cast<int>(i + 1);
            blobs[i].born = true;
            blobs[i].trail.push_back({blobs[i].cx, blobs[i].cy});
        }
    }

    constexpr int kTrailPts = 5;
    constexpr int kTexelsPerBlob = 3 + kTrailPts;
    std::vector<uint8_t> row(static_cast<size_t>(dstBuf->w) * 4, 0);
    auto putPx = [&](int x, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
        if (x < 0 || x >= dstBuf->w) return;
        const size_t idx = static_cast<size_t>(x) * 4;
        row[idx + 0] = r;
        row[idx + 1] = g;
        row[idx + 2] = b;
        row[idx + 3] = a;
    };

    const int nBlobs = static_cast<int>(blobs.size());
    for (int i = 0; i < nBlobs; ++i) {
        const DetectedBlob& b = blobs[static_cast<size_t>(i)];
        const int base = i * kTexelsPerBlob;
        const uint16_t id16 = static_cast<uint16_t>(std::clamp(b.id, 1, 65535));
        const uint16_t x16 = static_cast<uint16_t>(std::lround(b.cx * 65535.0f));
        const uint16_t y16 = static_cast<uint16_t>(std::lround(b.cy * 65535.0f));
        const uint8_t hw8 = static_cast<uint8_t>(std::clamp(std::lround(b.hw * 255.0f), 1L, 255L));
        const uint8_t hh8 = static_cast<uint8_t>(std::clamp(std::lround(b.hh * 255.0f), 1L, 255L));
        const uint8_t fc = static_cast<uint8_t>((b.born ? 128 : 0) | 127);
        putPx(base + 0, id16 >> 8, id16 & 0xFF, x16 >> 8, x16 & 0xFF);
        putPx(base + 1, y16 >> 8, y16 & 0xFF, hw8, hh8);
        putPx(base + 2, fc, 0, 0, 255);
        for (int p = 0; p < kTrailPts; ++p) {
            const int tpIdx = std::max(0, static_cast<int>(b.trail.size()) - kTrailPts + p);
            const auto pt = b.trail.empty() ? std::make_pair(b.cx, b.cy) : b.trail[static_cast<size_t>(tpIdx)];
            const uint16_t tx16 = static_cast<uint16_t>(std::lround(pt.first * 65535.0f));
            const uint16_t ty16 = static_cast<uint16_t>(std::lround(pt.second * 65535.0f));
            putPx(base + 3 + p, tx16 >> 8, tx16 & 0xFF, ty16 >> 8, ty16 & 0xFF);
        }
    }

    const int edgeBase = (nBlobs + 1) * kTexelsPerBlob;
    if (nBlobs >= 2 && edgeBase < dstBuf->w) {
        std::vector<bool> inTree(static_cast<size_t>(nBlobs), false);
        std::vector<float> minDist(static_cast<size_t>(nBlobs), 1e9f);
        std::vector<int> parent(static_cast<size_t>(nBlobs), -1);
        inTree[0] = true;
        for (int j = 1; j < nBlobs; ++j) {
            const float dx = blobs[j].cx - blobs[0].cx;
            const float dy = blobs[j].cy - blobs[0].cy;
            minDist[j] = dx * dx + dy * dy;
            parent[j] = 0;
        }
        int eOut = 0;
        for (int step = 1; step < nBlobs; ++step) {
            int best = -1;
            float bestD = 1e9f;
            for (int j = 0; j < nBlobs; ++j) {
                if (!inTree[j] && minDist[j] < bestD) {
                    bestD = minDist[j];
                    best = j;
                }
            }
            if (best < 0) break;
            inTree[best] = true;
            if (edgeBase + eOut < dstBuf->w) {
                putPx(edgeBase + eOut, static_cast<uint8_t>(parent[best]), static_cast<uint8_t>(best), 0, 255);
                ++eOut;
            }
            for (int j = 0; j < nBlobs; ++j) {
                if (!inTree[j]) {
                    const float dx = blobs[j].cx - blobs[best].cx;
                    const float dy = blobs[j].cy - blobs[best].cy;
                    const float d2 = dx * dx + dy * dy;
                    if (d2 < minDist[j]) {
                        minDist[j] = d2;
                        parent[j] = best;
                    }
                }
            }
        }
        if (edgeBase + eOut < dstBuf->w) {
            putPx(edgeBase + eOut, 255, 255, 0, 255);
        }
    } else if (edgeBase < dstBuf->w) {
        putPx(edgeBase, 255, 255, 0, 255);
    }

    glBindTexture(GL_TEXTURE_2D, dstBuf->tex);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, dstBuf->w, 1, GL_RGBA, GL_UNSIGNED_BYTE, row.data());
    glBindTexture(GL_TEXTURE_2D, 0);
}

void BuildOrientMat4(float rxDeg, float ryDeg, float rzDeg, float out[16]) {
    constexpr float kDeg2Rad = 3.14159265358979323846f / 180.0f;
    const float rx = rxDeg * kDeg2Rad;
    const float ry = ryDeg * kDeg2Rad;
    const float rz = rzDeg * kDeg2Rad;
    const float cx = std::cos(rx), sx = std::sin(rx);
    const float cy = std::cos(ry), sy = std::sin(ry);
    const float cz = std::cos(rz), sz = std::sin(rz);

    // Rz * Rx * Ry (column-major)
    const float rxx = cz * cy - sz * sx * sy;
    const float rxy = sz * cy + cz * sx * sy;
    const float rxz = -cx * sy;

    const float ryx = -sz * cx;
    const float ryy = cz * cx;
    const float ryz = sx;

    const float rzx = cz * sy + sz * sx * cy;
    const float rzy = sz * sy - cz * sx * cy;
    const float rzz = cx * cy;

    out[0] = rxx;  out[1] = rxy;  out[2] = rxz;  out[3] = 0.0f;
    out[4] = ryx;  out[5] = ryy;  out[6] = ryz;  out[7] = 0.0f;
    out[8] = rzx;  out[9] = rzy;  out[10] = rzz; out[11] = 0.0f;
    out[12] = 0.0f; out[13] = 0.0f; out[14] = 0.0f; out[15] = 1.0f;
}

void BuildDefaultCameraInvVP(float screenW, float screenH, float outInvVP[16], float outOlho[3]) {
    const float sw = std::max(1.0f, screenW);
    const float sh = std::max(1.0f, screenH);
    const float focal = std::max(sw, sh) / (2.0f * std::tan(30.0f * 3.14159265f / 180.0f));
    const float eyeX = sw * 0.5f;
    const float eyeY = sh * 0.5f;
    const float eyeZ = -focal;
    outOlho[0] = eyeX;
    outOlho[1] = eyeY;
    outOlho[2] = eyeZ;
    // Maps NDC (x in [-1,1], y in [-1,1], z=1) to a world point at z = focal ahead of eye
    outInvVP[0] = sw * 0.5f; outInvVP[1] = 0.0f;      outInvVP[2] = 0.0f; outInvVP[3] = 0.0f;
    outInvVP[4] = 0.0f;      outInvVP[5] = -sh * 0.5f; outInvVP[6] = 0.0f; outInvVP[7] = 0.0f;
    outInvVP[8] = eyeX;      outInvVP[9] = eyeY;      outInvVP[10] = 0.0f; outInvVP[11] = 1.0f;
    outInvVP[12] = 0.0f;     outInvVP[13] = 0.0f;     outInvVP[14] = focal; outInvVP[15] = 0.0f;
}

int BuildCaminhoSegments(int shapeIdx, float outP0[99 * 4], float outP1[99 * 4]) {
    std::memset(outP0, 0, sizeof(float) * 99 * 4);
    std::memset(outP1, 0, sizeof(float) * 99 * 4);
    auto setCubic = [&](int idx, float x0, float y0, float cx0, float cy0, float x1, float y1, float cx1, float cy1) {
        if (idx < 0 || idx >= 99) return;
        outP0[idx * 4 + 0] = x0;  outP0[idx * 4 + 1] = y0;
        outP0[idx * 4 + 2] = cx0; outP0[idx * 4 + 3] = cy0;
        outP1[idx * 4 + 0] = x1;  outP1[idx * 4 + 1] = y1;
        outP1[idx * 4 + 2] = cx1; outP1[idx * 4 + 3] = cy1;
    };
    auto setLine = [&](int idx, float x0, float y0, float x1, float y1) {
        setCubic(idx, x0, y0, x0 + (x1 - x0) / 3.0f, y0 + (y1 - y0) / 3.0f,
                 x1, y1, x0 + 2.0f * (x1 - x0) / 3.0f, y0 + 2.0f * (y1 - y0) / 3.0f);
    };
    switch (shapeIdx) {
        case 0: { // Circle
            constexpr float r = 0.30f;
            constexpr float k = 0.55228475f * r;
            setCubic(0,  r,  0.0f,  r,  k,     0.0f,  r,  k,  r);
            setCubic(1,  0.0f,  r, -k,  r,    -r,  0.0f, -r,  k);
            setCubic(2, -r,  0.0f, -r, -k,     0.0f, -r, -k, -r);
            setCubic(3,  0.0f, -r,  k, -r,     r,  0.0f,  r, -k);
            return 4;
        }
        case 1: { // Rectangle
            constexpr float s = 0.28f;
            setLine(0, -s, -s,  s, -s);
            setLine(1,  s, -s,  s,  s);
            setLine(2,  s,  s, -s,  s);
            setLine(3, -s,  s, -s, -s);
            return 4;
        }
        case 2: { // Diamond
            constexpr float r = 0.34f;
            setLine(0,  0.0f, -r,  r,  0.0f);
            setLine(1,  r,  0.0f,  0.0f,  r);
            setLine(2,  0.0f,  r, -r,  0.0f);
            setLine(3, -r,  0.0f,  0.0f, -r);
            return 4;
        }
        case 3: { // Star (5 points -> 10 segments)
            constexpr float rOut = 0.35f;
            constexpr float rIn = 0.15f;
            constexpr float kPi = 3.14159265358979323846f;
            for (int i = 0; i < 10; ++i) {
                const float a0 = -kPi * 0.5f + static_cast<float>(i) * (kPi / 5.0f);
                const float a1 = -kPi * 0.5f + static_cast<float>(i + 1) * (kPi / 5.0f);
                const float rad0 = (i % 2 == 0) ? rOut : rIn;
                const float rad1 = ((i + 1) % 2 == 0) ? rOut : rIn;
                setLine(i, std::cos(a0) * rad0, std::sin(a0) * rad0, std::cos(a1) * rad1, std::sin(a1) * rad1);
            }
            return 10;
        }
        case 4: { // Line
            setLine(0, -0.35f, 0.0f, 0.35f, 0.0f);
            return 1;
        }
        default: // None
            return 0;
    }
}

void HsvToRgbHelper(float hDeg, float s, float v, float out[3]) {
    float h = std::fmod(hDeg, 360.0f);
    if (h < 0.0f) h += 360.0f;
    const float c = v * s;
    const float x = c * (1.0f - std::fabs(std::fmod(h / 60.0f, 2.0f) - 1.0f));
    const float m = v - c;
    float r = 0.0f, g = 0.0f, b = 0.0f;
    if (h < 60.0f) { r = c; g = x; }
    else if (h < 120.0f) { r = x; g = c; }
    else if (h < 180.0f) { g = c; b = x; }
    else if (h < 240.0f) { g = x; b = c; }
    else if (h < 300.0f) { r = x; b = c; }
    else { r = c; b = x; }
    out[0] = r + m; out[1] = g + m; out[2] = b + m;
}

void RgbToHsvHelper(float r, float g, float b, float out[3]) {
    const float mx = std::max({r, g, b});
    const float mn = std::min({r, g, b});
    const float d = mx - mn;
    float h = 0.0f;
    if (d > 1e-6f) {
        if (mx == r) h = 60.0f * std::fmod((g - b) / d + 6.0f, 6.0f);
        else if (mx == g) h = 60.0f * ((b - r) / d + 2.0f);
        else h = 60.0f * ((r - g) / d + 4.0f);
    }
    const float s = (mx > 1e-6f) ? (d / mx) : 0.0f;
    out[0] = h; out[1] = s; out[2] = mx;
}

float EvalProceduralAudioLevel(float u, float timeSec) {
    constexpr float kPi = 3.14159265358979323846f;
    const float beat = std::pow(0.5f + 0.5f * std::sin(timeSec * 2.1333f * kPi), 3.0f);
    const float bassEnv = std::exp(-u * 3.8f) * (0.40f + 0.52f * beat);
    const float midEnv = std::exp(-std::pow((u - 0.36f) / 0.24f, 2.0f)) *
                         (0.32f + 0.38f * (0.5f + 0.5f * std::sin(timeSec * 4.7f + u * 8.5f)));
    const float hiEnv = (0.14f + 0.22f * (0.5f + 0.5f * std::sin(timeSec * 9.3f + u * 19.0f))) *
                        (0.35f + 0.65f * u);
    const float ripple = 0.08f * std::sin(u * 31.0f - timeSec * 6.5f) + 0.05f * std::cos(u * 53.0f + timeSec * 11.0f);
    return std::clamp(0.06f + bassEnv + midEnv + hiEnv + ripple, 0.03f, 0.95f);
}

TexBuffer* UploadProceduralRgba8(GlRunnerState& st, int w, int h, GLenum filter, const std::vector<uint8_t>& data) {
    TexBuffer* buf = AcquireBuffer(st, w, h, filter, GL_CLAMP_TO_EDGE, GL_RGBA8);
    if (!buf) return nullptr;
    glBindTexture(GL_TEXTURE_2D, buf->tex);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, data.data());
    glBindTexture(GL_TEXTURE_2D, 0);
    return buf;
}

TexBuffer* GenerateAudioTex(GlRunnerState& st, float timeSec) {
    constexpr int W = 32;
    std::vector<uint8_t> data(static_cast<size_t>(W) * 4, 255);
    for (int i = 0; i < W; ++i) {
        const float u = static_cast<float>(i) / static_cast<float>(W - 1);
        const uint8_t v = static_cast<uint8_t>(std::lround(EvalProceduralAudioLevel(u, timeSec) * 255.0f));
        data[i * 4 + 0] = v;
        data[i * 4 + 1] = v;
        data[i * 4 + 2] = v;
        data[i * 4 + 3] = 255;
    }
    return UploadProceduralRgba8(st, W, 1, GL_LINEAR, data);
}

TexBuffer* GenerateSpectrumTex(
    GlRunnerState& st,
    int bands,
    const float inCol[4],
    const float outCol[4],
    float hueDeg,
    bool dynamicHue,
    bool colorSymmetry,
    float timeSec) {
    constexpr int W = 256;
    const int quantas = std::clamp(bands, 1, 4096);
    const int totalTexels = 1 + 3 * quantas;
    const int H = std::max(1, (totalTexels + W - 1) / W);
    std::vector<uint8_t> data(static_cast<size_t>(W) * H * 4, 0);

    data[0] = static_cast<uint8_t>((quantas >> 8) & 0xFF);
    data[1] = static_cast<uint8_t>(quantas & 0xFF);
    data[2] = 0;
    data[3] = 255;

    float inHsv[3], outHsv[3];
    RgbToHsvHelper(inCol[0], inCol[1], inCol[2], inHsv);
    RgbToHsvHelper(outCol[0], outCol[1], outCol[2], outHsv);
    const float dynShift = dynamicHue ? (timeSec * 45.0f) : 0.0f;

    for (int b = 0; b < quantas; ++b) {
        const float u = (quantas > 1) ? static_cast<float>(b) / static_cast<float>(quantas - 1) : 0.0f;
        // Taper mid/high frequencies so sigmoid-compressed node visualizers (e.g. Vertical Line)
        // stay in an active non-saturated range [0.5, 0.7] while bass peaks remain strong.
        const float falloff = std::exp(-u * 12.0f);
        const float mag = EvalProceduralAudioLevel(u, timeSec) * (0.004f + 0.35f * falloff);
        const uint32_t v24 = static_cast<uint32_t>(std::lround(std::clamp(mag, 0.0f, 1.0f) * 16777215.0f));

        const size_t t1 = static_cast<size_t>(1 + 3 * b) * 4;
        data[t1 + 0] = static_cast<uint8_t>((v24 >> 16) & 0xFFu);
        data[t1 + 1] = static_cast<uint8_t>((v24 >> 8) & 0xFFu);
        data[t1 + 2] = static_cast<uint8_t>(v24 & 0xFFu);
        data[t1 + 3] = 255;

        const float symU = colorSymmetry ? (1.0f - std::fabs(2.0f * u - 1.0f)) : u;
        const float shift = hueDeg * symU + dynShift;
        float cIn[3], cOut[3];
        if (std::fabs(shift) > 1e-3f) {
            HsvToRgbHelper(inHsv[0] + shift, std::max(inHsv[1], 0.0f), inHsv[2], cIn);
            HsvToRgbHelper(outHsv[0] + shift, std::max(outHsv[1], 0.0f), outHsv[2], cOut);
        } else {
            cIn[0] = inCol[0]; cIn[1] = inCol[1]; cIn[2] = inCol[2];
            cOut[0] = outCol[0]; cOut[1] = outCol[1]; cOut[2] = outCol[2];
        }

        const size_t t2 = static_cast<size_t>(2 + 3 * b) * 4;
        data[t2 + 0] = static_cast<uint8_t>(std::lround(std::clamp(cIn[0], 0.0f, 1.0f) * 255.0f));
        data[t2 + 1] = static_cast<uint8_t>(std::lround(std::clamp(cIn[1], 0.0f, 1.0f) * 255.0f));
        data[t2 + 2] = static_cast<uint8_t>(std::lround(std::clamp(cIn[2], 0.0f, 1.0f) * 255.0f));
        data[t2 + 3] = 255;

        const size_t t3 = static_cast<size_t>(3 + 3 * b) * 4;
        data[t3 + 0] = static_cast<uint8_t>(std::lround(std::clamp(cOut[0], 0.0f, 1.0f) * 255.0f));
        data[t3 + 1] = static_cast<uint8_t>(std::lround(std::clamp(cOut[1], 0.0f, 1.0f) * 255.0f));
        data[t3 + 2] = static_cast<uint8_t>(std::lround(std::clamp(cOut[2], 0.0f, 1.0f) * 255.0f));
        data[t3 + 3] = 255;
    }
    return UploadProceduralRgba8(st, W, H, GL_NEAREST, data);
}

TexBuffer* GenerateWaveformTex(GlRunnerState& st, int samples, int displayMode, float timeSec) {
    constexpr int W = 256;
    constexpr float kPi = 3.14159265358979323846f;
    const int quantos = std::clamp(samples, 1, 4096);
    const int divisor = (quantos > 1) ? (quantos - 1) : 1;
    const int totalTexels = 2 + quantos;
    const int H = std::max(1, (totalTexels + W - 1) / W);
    std::vector<uint8_t> data(static_cast<size_t>(W) * H * 4, 0);

    data[0] = static_cast<uint8_t>((quantos >> 8) & 0xFF);
    data[1] = static_cast<uint8_t>(quantos & 0xFF);
    data[2] = static_cast<uint8_t>((divisor >> 8) & 0xFF);
    data[3] = static_cast<uint8_t>(divisor & 0xFF);

    const float beat = 0.60f + 0.40f * std::sin(timeSec * 4.5f);
    for (int k = 0; k <= quantos; ++k) {
        const float u = static_cast<float>(k) / static_cast<float>(std::max(1, quantos - 1));
        const float env = 0.22f + 0.78f * std::sin(std::clamp(u, 0.0f, 1.0f) * kPi);
        const float wave = env * beat * (
            0.52f * std::sin(u * 26.0f - timeSec * 8.5f) +
            0.30f * std::sin(u * 61.0f + timeSec * 13.5f) +
            0.18f * std::cos(u * 117.0f - timeSec * 19.0f));
        uint16_t vx = 32768u;
        uint16_t vy = 32768u;
        if (displayMode == 0) {
            const float amp = std::clamp(std::fabs(wave) * 0.90f + 0.06f, 0.0f, 0.98f);
            const int delta = static_cast<int>(std::lround(amp * 31000.0f));
            vx = static_cast<uint16_t>(std::clamp(32768 - delta, 0, 65535));
            vy = static_cast<uint16_t>(std::clamp(32768 + delta, 0, 65535));
        } else {
            const int delta = static_cast<int>(std::lround(wave * 29000.0f));
            vx = static_cast<uint16_t>(std::clamp(32768 + delta, 0, 65535));
            vy = static_cast<uint16_t>(std::clamp(32768 - delta, 0, 65535));
        }
        const size_t idx = static_cast<size_t>(k + 1) * 4;
        data[idx + 0] = static_cast<uint8_t>((vx >> 8) & 0xFFu);
        data[idx + 1] = static_cast<uint8_t>(vx & 0xFFu);
        data[idx + 2] = static_cast<uint8_t>((vy >> 8) & 0xFFu);
        data[idx + 3] = static_cast<uint8_t>(vy & 0xFFu);
    }
    return UploadProceduralRgba8(st, W, H, GL_NEAREST, data);
}

TexBuffer* GenerateCycleTex(GlRunnerState& st, int preset) {
    constexpr int W = 257;
    std::vector<uint8_t> data(static_cast<size_t>(W) * 4, 255);
    struct Stop { float t; float r, g, b; };
    static const Stop kSolar[] = {{0.0f,0,0,0},{0.25f,0.45f,0.05f,0.0f},{0.55f,0.95f,0.35f,0.02f},{0.82f,1.0f,0.85f,0.20f},{1.0f,1,1,1}};
    static const Stop kFire[] = {{0.0f,0,0,0},{0.3f,0.75f,0.05f,0.02f},{0.65f,1.0f,0.52f,0.04f},{0.9f,1.0f,0.94f,0.45f},{1.0f,1,1,1}};
    static const Stop kThermal[] = {{0.0f,0.05f,0.03f,0.35f},{0.25f,0.45f,0.05f,0.65f},{0.5f,0.88f,0.12f,0.25f},{0.75f,1.0f,0.62f,0.05f},{1.0f,1.0f,0.98f,0.75f}};
    static const Stop kNeon[] = {{0.0f,0.12f,0.02f,0.38f},{0.3f,0.05f,0.65f,1.0f},{0.55f,0.10f,1.0f,0.82f},{0.8f,1.0f,0.15f,0.78f},{1.0f,1.0f,0.85f,1.0f}};
    static const Stop kOcean[] = {{0.0f,0.02f,0.08f,0.28f},{0.3f,0.02f,0.38f,0.65f},{0.6f,0.08f,0.78f,0.82f},{0.85f,0.52f,0.95f,0.98f},{1.0f,0.95f,1.0f,1.0f}};
    static const Stop kSunset[] = {{0.0f,0.14f,0.04f,0.32f},{0.3f,0.62f,0.08f,0.38f},{0.6f,0.96f,0.36f,0.20f},{0.85f,1.0f,0.74f,0.28f},{1.0f,1.0f,0.96f,0.82f}};

    auto sampleStops = [](const Stop* stops, int count, float t, float out[3]) {
        for (int s = 0; s + 1 < count; ++s) {
            if (t <= stops[s + 1].t) {
                const float span = std::max(1e-5f, stops[s + 1].t - stops[s].t);
                const float f = std::clamp((t - stops[s].t) / span, 0.0f, 1.0f);
                out[0] = stops[s].r + (stops[s + 1].r - stops[s].r) * f;
                out[1] = stops[s].g + (stops[s + 1].g - stops[s].g) * f;
                out[2] = stops[s].b + (stops[s + 1].b - stops[s].b) * f;
                return;
            }
        }
        out[0] = stops[count - 1].r; out[1] = stops[count - 1].g; out[2] = stops[count - 1].b;
    };

    for (int i = 0; i < W; ++i) {
        const float t = static_cast<float>(i) / 256.0f;
        float rgb[3] = {t, t, t};
        switch (preset) {
            case 0: HsvToRgbHelper(t * 360.0f, 1.0f, 1.0f, rgb); break;
            case 1: sampleStops(kSolar, 5, t, rgb); break;
            case 2: sampleStops(kFire, 5, t, rgb); break;
            case 3: sampleStops(kThermal, 5, t, rgb); break;
            case 4: sampleStops(kNeon, 5, t, rgb); break;
            case 5: sampleStops(kOcean, 5, t, rgb); break;
            case 6: sampleStops(kSunset, 5, t, rgb); break;
            default: rgb[0] = rgb[1] = rgb[2] = t; break;
        }
        data[i * 4 + 0] = static_cast<uint8_t>(std::lround(std::clamp(rgb[0], 0.0f, 1.0f) * 255.0f));
        data[i * 4 + 1] = static_cast<uint8_t>(std::lround(std::clamp(rgb[1], 0.0f, 1.0f) * 255.0f));
        data[i * 4 + 2] = static_cast<uint8_t>(std::lround(std::clamp(rgb[2], 0.0f, 1.0f) * 255.0f));
        data[i * 4 + 3] = 255;
    }
    return UploadProceduralRgba8(st, W, 1, GL_LINEAR, data);
}

struct CurvePt {
    float x;
    float y;
};

std::vector<CurvePt> ParseNovaCurvePoints(const std::string& text) {
    std::vector<CurvePt> pts;
    const char* cur = text.c_str();
    while (*cur) {
        while (*cur && (std::isspace(static_cast<unsigned char>(*cur)) || *cur == ';')) ++cur;
        if (!*cur) break;
        char* endX = nullptr;
        const float x = std::strtof(cur, &endX);
        if (endX == cur) break;
        cur = endX;
        while (*cur && (std::isspace(static_cast<unsigned char>(*cur)) || *cur == ',')) ++cur;
        char* endY = nullptr;
        const float y = std::strtof(cur, &endY);
        if (endY == cur) break;
        cur = endY;
        if (std::isfinite(x) && std::isfinite(y)) {
            pts.push_back({std::clamp(x, 0.0f, 1.0f), std::clamp(y, 0.0f, 1.0f)});
        }
    }
    if (pts.size() < 2) return {};
    std::stable_sort(pts.begin(), pts.end(), [](const CurvePt& a, const CurvePt& b) { return a.x < b.x; });
    std::vector<CurvePt> clean;
    clean.reserve(pts.size());
    for (const CurvePt& p : pts) {
        if (!clean.empty() && p.x <= clean.back().x + 1e-5f) {
            clean.back().y = p.y;
        } else {
            clean.push_back(p);
        }
    }
    return clean.size() >= 2 ? clean : std::vector<CurvePt>{};
}

float EvalMonotoneCubicCurve(const std::vector<CurvePt>& pts, float x) {
    const float xc = std::clamp(x, 0.0f, 1.0f);
    const size_t n = pts.size();
    if (n < 2) return xc;
    if (xc <= pts.front().x) return pts.front().y;
    if (xc >= pts.back().x) return pts.back().y;
    if (n == 2) {
        const float span = std::max(1e-6f, pts[1].x - pts[0].x);
        const float t = std::clamp((xc - pts[0].x) / span, 0.0f, 1.0f);
        return std::clamp(pts[0].y + (pts[1].y - pts[0].y) * t, 0.0f, 1.0f);
    }
    std::vector<float> h(n - 1);
    std::vector<float> d(n - 1);
    for (size_t k = 0; k + 1 < n; ++k) {
        h[k] = std::max(1e-6f, pts[k + 1].x - pts[k].x);
        d[k] = (pts[k + 1].y - pts[k].y) / h[k];
    }
    std::vector<float> m(n, 0.0f);
    m[0] = d[0];
    m[n - 1] = d[n - 2];
    for (size_t k = 1; k + 1 < n; ++k) {
        if (d[k - 1] * d[k] <= 0.0f) {
            m[k] = 0.0f;
        } else {
            const float w1 = 2.0f * h[k] + h[k - 1];
            const float w2 = h[k] + 2.0f * h[k - 1];
            m[k] = (w1 + w2) / (w1 / d[k - 1] + w2 / d[k]);
        }
    }
    for (size_t k = 0; k + 1 < n; ++k) {
        if (std::fabs(d[k]) < 1e-6f) {
            m[k] = 0.0f;
            m[k + 1] = 0.0f;
        } else {
            const float a = m[k] / d[k];
            const float b = m[k + 1] / d[k];
            const float r2 = a * a + b * b;
            if (r2 > 9.0f) {
                const float tau = 3.0f / std::sqrt(r2);
                m[k] = tau * a * d[k];
                m[k + 1] = tau * b * d[k];
            }
        }
    }
    size_t seg = n - 2;
    for (size_t k = 0; k + 1 < n; ++k) {
        if (xc <= pts[k + 1].x) {
            seg = k;
            break;
        }
    }
    const float t = std::clamp((xc - pts[seg].x) / h[seg], 0.0f, 1.0f);
    const float u = 1.0f - t;
    const float h00 = (1.0f + 2.0f * t) * u * u;
    const float h10 = t * u * u;
    const float h01 = t * t * (3.0f - 2.0f * t);
    const float h11 = t * t * (t - 1.0f);
    const float y = h00 * pts[seg].y + h10 * h[seg] * m[seg] + h01 * pts[seg + 1].y + h11 * h[seg] * m[seg + 1];
    return std::clamp(y, 0.0f, 1.0f);
}

TexBuffer* GenerateCurveTexFromPoints(
    GlRunnerState& st,
    const std::vector<CurvePt>& master,
    const std::vector<CurvePt>& red,
    const std::vector<CurvePt>& green,
    const std::vector<CurvePt>& blue) {
    constexpr int W = 256;
    std::vector<uint8_t> data(static_cast<size_t>(W) * 4, 255);
    for (int i = 0; i < W; ++i) {
        const float x0 = static_cast<float>(i) / 255.0f;
        const float r = EvalMonotoneCubicCurve(master, EvalMonotoneCubicCurve(red, x0));
        const float g = EvalMonotoneCubicCurve(master, EvalMonotoneCubicCurve(green, x0));
        const float b = EvalMonotoneCubicCurve(master, EvalMonotoneCubicCurve(blue, x0));
        data[i * 4 + 0] = static_cast<uint8_t>(std::lround(r * 255.0f));
        data[i * 4 + 1] = static_cast<uint8_t>(std::lround(g * 255.0f));
        data[i * 4 + 2] = static_cast<uint8_t>(std::lround(b * 255.0f));
        data[i * 4 + 3] = 255;
    }
    return UploadProceduralRgba8(st, W, 1, GL_LINEAR, data);
}

TexBuffer* GenerateCurveTex(
    GlRunnerState& st,
    float contrast,
    float shadows,
    float midtones,
    float highlights,
    float red,
    float green,
    float blue) {
    constexpr int W = 256;
    std::vector<uint8_t> data(static_cast<size_t>(W) * 4, 255);
    const float sh = std::clamp(shadows, -1.0f, 1.0f) * 0.25f;
    const float md = std::clamp(midtones, -1.0f, 1.0f);
    const float hi = std::clamp(highlights, -1.0f, 1.0f) * 0.25f;
    const float ct = std::clamp(contrast, -1.0f, 1.0f);
    const float ch[3] = {
        std::clamp(red, -1.0f, 1.0f),
        std::clamp(green, -1.0f, 1.0f),
        std::clamp(blue, -1.0f, 1.0f),
    };
    for (int i = 0; i < W; ++i) {
        const float x0 = static_cast<float>(i) / 255.0f;
        float v = x0;
        if (std::fabs(md) > 1e-4f) {
            v = std::pow(std::clamp(v, 0.0f, 1.0f), std::pow(2.0f, -md * 1.3f));
        }
        if (std::fabs(sh) > 1e-4f) {
            const float wSh = std::pow(1.0f - x0, 2.2f) * (x0 * 3.0f);
            v += sh * wSh;
        }
        if (std::fabs(hi) > 1e-4f) {
            const float wHi = std::pow(x0, 2.2f) * ((1.0f - x0) * 3.0f);
            v += hi * wHi;
        }
        if (std::fabs(ct) > 1e-4f) {
            const float sCurve = v * v * (3.0f - 2.0f * v);
            v = std::clamp(v + ct * (sCurve - v) * 1.4f, 0.0f, 1.0f);
        }
        for (int c = 0; c < 3; ++c) {
            float cv = v;
            if (std::fabs(ch[c]) > 1e-4f) {
                cv = std::pow(std::clamp(cv, 0.0f, 1.0f), std::pow(2.0f, -ch[c] * 1.2f));
            }
            data[i * 4 + c] = static_cast<uint8_t>(std::lround(std::clamp(cv, 0.0f, 1.0f) * 255.0f));
        }
    }
    return UploadProceduralRgba8(st, W, 1, GL_LINEAR, data);
}

TexBuffer* GenerateColoristaCurvesTex(GlRunnerState& st, float contrast) {
    constexpr int W = 4096;
    constexpr int H = 6;
    std::vector<uint8_t> data(static_cast<size_t>(W) * H * 4, 255);
    const float k = std::clamp(contrast, -10.0f, 10.0f) * 0.25f;
    for (int i = 0; i < W; ++i) {
        const float x = static_cast<float>(i) / 4095.0f;
        const float s = x * x * (3.0f - 2.0f * x);
        const float cVal = std::clamp(x + k * (s - x), 0.0f, 1.0f);
        const uint8_t cByte = static_cast<uint8_t>(std::lround(cVal * 255.0f));
        const uint8_t idByte = static_cast<uint8_t>(std::lround(x * 255.0f));
        const size_t r0 = static_cast<size_t>(i) * 4;
        data[r0 + 0] = cByte; data[r0 + 1] = cByte; data[r0 + 2] = cByte;
        const size_t r1 = (static_cast<size_t>(W) + i) * 4;
        data[r1 + 0] = idByte; data[r1 + 1] = idByte; data[r1 + 2] = idByte;
    }
    // Row 2: [0] contrast slope, [1] tone end (1), [2] tone slope (1)
    // Rows 3..5 default neutral (0 / 255)
    for (int i = 0; i < W; ++i) {
        const size_t r3 = (static_cast<size_t>(3 * W) + i) * 4;
        const uint8_t hByte = static_cast<uint8_t>(std::lround((static_cast<float>(i) / 1024.0f) * 255.0f));
        data[r3 + 0] = hByte; data[r3 + 1] = 0; data[r3 + 2] = 0;
        const size_t r4 = (static_cast<size_t>(4 * W) + i) * 4;
        data[r4 + 0] = 255; data[r4 + 1] = 255; data[r4 + 2] = 255;
    }
    return UploadProceduralRgba8(st, W, H, GL_NEAREST, data);
}

GLuint GetOrBakeNodeGrading3D(
    GlRunnerState& st,
    int toneMapping,
    const float lift[4],
    const float gamma[4],
    const float gain[4],
    float temperature,
    float tint,
    float exposure,
    const float colorFilter[4],
    float hueShift,
    float saturation,
    float contrast,
    const float chMix[9]) {
    char keyBuf[512];
    std::snprintf(
        keyBuf, sizeof(keyBuf),
        "%d|%.3f,%.3f,%.3f,%.3f|%.3f,%.3f,%.3f,%.3f|%.3f,%.3f,%.3f,%.3f|%.2f,%.2f,%.3f|%.3f,%.3f,%.3f|%.2f,%.2f,%.2f|%.1f,%.1f,%.1f,%.1f,%.1f,%.1f,%.1f,%.1f,%.1f",
        toneMapping,
        lift[0], lift[1], lift[2], lift[3],
        gamma[0], gamma[1], gamma[2], gamma[3],
        gain[0], gain[1], gain[2], gain[3],
        temperature, tint, exposure,
        colorFilter[0], colorFilter[1], colorFilter[2],
        hueShift, saturation, contrast,
        chMix[0], chMix[1], chMix[2], chMix[3], chMix[4], chMix[5], chMix[6], chMix[7], chMix[8]);
    const std::string key(keyBuf);
    if (st.nodeGrading3DTex != 0 && st.nodeGrading3DKey == key) {
        return st.nodeGrading3DTex;
    }

    constexpr int N = 33;
    std::vector<uint8_t> lut(static_cast<size_t>(N) * N * N * 4, 255);
    const float expoMult = std::pow(2.0f, exposure);
    const float wbR = 1.0f + temperature * 0.004f + tint * 0.0015f;
    const float wbG = 1.0f - tint * 0.003f;
    const float wbB = 1.0f - temperature * 0.004f + tint * 0.0015f;
    const float satMult = std::clamp(1.0f + saturation * 0.01f, 0.0f, 2.0f);
    const float ctMult = std::clamp(1.0f + contrast * 0.01f, 0.05f, 2.5f);
    const float liftBias = (lift[3] - 0.5f) * 0.5f;
    const float gammaBias = (gamma[3] - 0.5f) * 0.8f;
    const float gainMult = std::max(0.05f, 1.0f + (gain[3] - 0.5f) * 1.5f);

    auto lgg = [&](float c, int ch) -> float {
        const float lf = (lift[ch] - 1.0f) * 0.5f + liftBias;
        const float gn = std::max(0.01f, gain[ch] * gainMult);
        const float gm = std::max(0.1f, gamma[ch] + gammaBias);
        float v = c * gn + lf;
        v = std::max(0.0f, v);
        return std::pow(v, 1.0f / gm);
    };

    for (int bz = 0; bz < N; ++bz) {
        const float logB = static_cast<float>(bz) / static_cast<float>(N - 1);
        const float linB0 = std::max(0.0f, (std::exp2((logB - 0.386036009f) / 0.0734997839f) - 0.0479959995f) / 5.55555582f);
        for (int gy = 0; gy < N; ++gy) {
            const float logG = static_cast<float>(gy) / static_cast<float>(N - 1);
            const float linG0 = std::max(0.0f, (std::exp2((logG - 0.386036009f) / 0.0734997839f) - 0.0479959995f) / 5.55555582f);
            for (int rx = 0; rx < N; ++rx) {
                const float logR = static_cast<float>(rx) / static_cast<float>(N - 1);
                const float linR0 = std::max(0.0f, (std::exp2((logR - 0.386036009f) / 0.0734997839f) - 0.0479959995f) / 5.55555582f);

                float r = linR0 * expoMult * colorFilter[0] * wbR;
                float g = linG0 * expoMult * colorFilter[1] * wbG;
                float b = linB0 * expoMult * colorFilter[2] * wbB;

                r = lgg(r, 0);
                g = lgg(g, 1);
                b = lgg(b, 2);

                const float mr = (r * chMix[0] + g * chMix[1] + b * chMix[2]) * 0.01f;
                const float mg = (r * chMix[3] + g * chMix[4] + b * chMix[5]) * 0.01f;
                const float mb = (r * chMix[6] + g * chMix[7] + b * chMix[8]) * 0.01f;
                r = std::max(0.0f, mr);
                g = std::max(0.0f, mg);
                b = std::max(0.0f, mb);

                if (std::fabs(hueShift) > 1e-3f) {
                    float hsv[3];
                    RgbToHsvHelper(r, g, b, hsv);
                    float rgbTmp[3];
                    HsvToRgbHelper(hsv[0] + hueShift, hsv[1], hsv[2], rgbTmp);
                    r = rgbTmp[0]; g = rgbTmp[1]; b = rgbTmp[2];
                }

                const float luma = 0.2126f * r + 0.7152f * g + 0.0722f * b;
                r = luma + (r - luma) * satMult;
                g = luma + (g - luma) * satMult;
                b = luma + (b - luma) * satMult;

                constexpr float kMid = 0.18f;
                r = std::max(0.0f, kMid + (r - kMid) * ctMult);
                g = std::max(0.0f, kMid + (g - kMid) * ctMult);
                b = std::max(0.0f, kMid + (b - kMid) * ctMult);

                if (toneMapping == 1) {
                    r = r / (1.0f + r);
                    g = g / (1.0f + g);
                    b = b / (1.0f + b);
                } else if (toneMapping == 2) {
                    auto aces = [](float x) {
                        return std::clamp((x * (2.51f * x + 0.03f)) / (x * (2.43f * x + 0.59f) + 0.14f), 0.0f, 1.0f);
                    };
                    r = aces(r); g = aces(g); b = aces(b);
                }

                const size_t idx = (static_cast<size_t>(bz * N + gy) * N + rx) * 4;
                lut[idx + 0] = static_cast<uint8_t>(std::lround(std::clamp(r, 0.0f, 1.0f) * 255.0f));
                lut[idx + 1] = static_cast<uint8_t>(std::lround(std::clamp(g, 0.0f, 1.0f) * 255.0f));
                lut[idx + 2] = static_cast<uint8_t>(std::lround(std::clamp(b, 0.0f, 1.0f) * 255.0f));
                lut[idx + 3] = 255;
            }
        }
    }

    if (st.nodeGrading3DTex == 0) {
        glGenTextures(1, &st.nodeGrading3DTex);
    }
    glBindTexture(GL_TEXTURE_3D, st.nodeGrading3DTex);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);
    glTexImage3D(GL_TEXTURE_3D, 0, GL_RGBA8, N, N, N, 0, GL_RGBA, GL_UNSIGNED_BYTE, lut.data());
    glBindTexture(GL_TEXTURE_3D, 0);
    st.nodeGrading3DKey = key;
    return st.nodeGrading3DTex;
}

uint32_t ReadU32LE(const uint8_t* p) {
    uint32_t v = 0;
    std::memcpy(&v, p, sizeof(v));
    return v;
}

float ReadF32LE(const uint8_t* p) {
    float v = 0.0f;
    std::memcpy(&v, p, sizeof(v));
    return v;
}

void EvictLut3DCacheIfNeeded(GlRunnerState& st) {
    while (st.lut3DCache.size() >= kMaxLut3DCacheEntries || st.lut3DCacheBytes > kMaxLut3DCacheBytes) {
        auto victim = st.lut3DCache.end();
        uint64_t bestSeq = UINT64_MAX;
        for (auto it = st.lut3DCache.begin(); it != st.lut3DCache.end(); ++it) {
            if (it->second.lastUsedSeq < bestSeq) {
                bestSeq = it->second.lastUsedSeq;
                victim = it;
            }
        }
        if (victim == st.lut3DCache.end()) break;
        if (victim->second.tex != 0) glDeleteTextures(1, &victim->second.tex);
        st.lut3DCacheBytes -= std::min(st.lut3DCacheBytes, victim->second.byteSize);
        st.lut3DCache.erase(victim);
    }
}

bool ParseNlutBytesFloat(const std::vector<uint8_t>& bytes, int& outSize, std::vector<float>& outRgb) {
    if (bytes.size() < 44 || std::memcmp(bytes.data(), "NLUT", 4) != 0) return false;
    const uint32_t dims = ReadU32LE(bytes.data() + 8);
    const uint32_t size = ReadU32LE(bytes.data() + 12);
    if (dims != 3 || size < 2 || size > 128) return false;
    const size_t totalEntries = static_cast<size_t>(size) * size * size;
    const size_t needed = 44 + totalEntries * 3 * sizeof(float);
    if (bytes.size() < needed) return false;
    float domMin[3] = {ReadF32LE(bytes.data() + 20), ReadF32LE(bytes.data() + 24), ReadF32LE(bytes.data() + 28)};
    float domMax[3] = {ReadF32LE(bytes.data() + 32), ReadF32LE(bytes.data() + 36), ReadF32LE(bytes.data() + 40)};
    for (int c = 0; c < 3; ++c) {
        if (!std::isfinite(domMin[c])) domMin[c] = 0.0f;
        if (!std::isfinite(domMax[c]) || domMax[c] <= domMin[c]) domMax[c] = domMin[c] + 1.0f;
    }
    outRgb.resize(totalEntries * 3);
    const uint8_t* ptr = bytes.data() + 44;
    for (size_t i = 0; i < totalEntries; ++i) {
        for (int c = 0; c < 3; ++c) {
            float v = ReadF32LE(ptr + (i * 3 + static_cast<size_t>(c)) * 4);
            if (!std::isfinite(v)) v = 0.0f;
            outRgb[i * 3 + static_cast<size_t>(c)] = (v - domMin[c]) / (domMax[c] - domMin[c]);
        }
    }
    outSize = static_cast<int>(size);
    return true;
}

bool ParseCubeBytesFloat(const std::vector<uint8_t>& bytes, int& outSize, std::vector<float>& outRgb) {
    std::string text(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    int lutSize = 0;
    float domMin[3] = {0.0f, 0.0f, 0.0f};
    float domMax[3] = {1.0f, 1.0f, 1.0f};
    std::vector<float> values;
    size_t pos = 0;
    while (pos < text.size()) {
        size_t nl = text.find('\n', pos);
        if (nl == std::string::npos) nl = text.size();
        std::string line = TrimStr(text.data() + pos, nl - pos);
        pos = nl + 1;
        if (line.empty() || line[0] == '#') continue;
        if (line.rfind("LUT_3D_SIZE", 0) == 0) {
            lutSize = static_cast<int>(std::strtol(line.c_str() + 11, nullptr, 10));
            if (lutSize < 2 || lutSize > 128) return false;
            values.reserve(static_cast<size_t>(lutSize) * lutSize * lutSize * 3);
            continue;
        }
        if (line.rfind("DOMAIN_MIN", 0) == 0) {
            const char* p = line.c_str() + 10;
            for (int c = 0; c < 3; ++c) {
                char* end = nullptr;
                float v = std::strtof(p, &end);
                if (end != p && std::isfinite(v)) domMin[c] = v;
                p = end;
            }
            continue;
        }
        if (line.rfind("DOMAIN_MAX", 0) == 0) {
            const char* p = line.c_str() + 10;
            for (int c = 0; c < 3; ++c) {
                char* end = nullptr;
                float v = std::strtof(p, &end);
                if (end != p && std::isfinite(v)) domMax[c] = v;
                p = end;
            }
            continue;
        }
        if (std::isalpha(static_cast<unsigned char>(line[0]))) continue;
        const char* p = line.c_str();
        float rgb[3] = {0.0f, 0.0f, 0.0f};
        int parsed = 0;
        while (parsed < 3 && *p) {
            char* end = nullptr;
            float v = std::strtof(p, &end);
            if (end == p || !std::isfinite(v)) break;
            rgb[parsed++] = v;
            p = end;
        }
        if (parsed == 3) {
            values.push_back(rgb[0]);
            values.push_back(rgb[1]);
            values.push_back(rgb[2]);
        }
    }
    if (lutSize < 2) return false;
    const size_t totalEntries = static_cast<size_t>(lutSize) * lutSize * lutSize;
    if (values.size() < totalEntries * 3) return false;
    for (int c = 0; c < 3; ++c) {
        if (domMax[c] <= domMin[c]) domMax[c] = domMin[c] + 1.0f;
    }
    outRgb.resize(totalEntries * 3);
    for (size_t i = 0; i < totalEntries; ++i) {
        for (int c = 0; c < 3; ++c) {
            outRgb[i * 3 + static_cast<size_t>(c)] = (values[i * 3 + static_cast<size_t>(c)] - domMin[c]) / (domMax[c] - domMin[c]);
        }
    }
    outSize = lutSize;
    return true;
}

void RgbFloatToRgba8(const std::vector<float>& rgb, std::vector<uint8_t>& outRgba) {
    const size_t totalEntries = rgb.size() / 3;
    outRgba.resize(totalEntries * 4);
    for (size_t i = 0; i < totalEntries; ++i) {
        for (int c = 0; c < 3; ++c) {
            const float norm = std::clamp(rgb[i * 3 + static_cast<size_t>(c)], 0.0f, 1.0f);
            outRgba[i * 4 + static_cast<size_t>(c)] = static_cast<uint8_t>(std::lround(norm * 255.0f));
        }
        outRgba[i * 4 + 3] = 255;
    }
}

bool ParseNlutBytes(const std::vector<uint8_t>& bytes, int& outSize, std::vector<uint8_t>& outRgba) {
    std::vector<float> rgb;
    if (!ParseNlutBytesFloat(bytes, outSize, rgb)) return false;
    RgbFloatToRgba8(rgb, outRgba);
    return true;
}

bool ParseCubeBytes(const std::vector<uint8_t>& bytes, int& outSize, std::vector<uint8_t>& outRgba) {
    std::vector<float> rgb;
    if (!ParseCubeBytesFloat(bytes, outSize, rgb)) return false;
    RgbFloatToRgba8(rgb, outRgba);
    return true;
}

GLuint GetOrLoadLut3D(GlRunnerState& st, const std::string& rawPath) {
    if (rawPath.empty()) return 0;
    std::string path = rawPath;
    if (path.rfind("file://", 0) == 0) {
        path = path.substr(7);
    }
    if (path.empty()) return 0;

    auto cachedIt = st.lut3DCache.find(path);
    if (cachedIt != st.lut3DCache.end()) {
        cachedIt->second.lastUsedSeq = ++st.lut3DCacheSeq;
        return cachedIt->second.tex;
    }

    struct stat sb{};
    if (stat(path.c_str(), &sb) != 0 || !S_ISREG(sb.st_mode) || sb.st_size < 16 || sb.st_size > 16 * 1024 * 1024) {
        return 0;
    }
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs.is_open()) return 0;
    std::vector<uint8_t> bytes(static_cast<size_t>(sb.st_size));
    if (!ifs.read(reinterpret_cast<char*>(bytes.data()), sb.st_size)) return 0;

    int lutSize = 0;
    std::vector<uint8_t> rgba;
    if (!ParseNlutBytes(bytes, lutSize, rgba) && !ParseCubeBytes(bytes, lutSize, rgba)) {
        return 0;
    }

    EvictLut3DCacheIfNeeded(st);

    GLuint tex = 0;
    glGenTextures(1, &tex);
    if (!tex) return 0;
    glBindTexture(GL_TEXTURE_3D, tex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);
    glTexImage3D(GL_TEXTURE_3D, 0, GL_RGBA8, lutSize, lutSize, lutSize, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glBindTexture(GL_TEXTURE_3D, 0);

    Lut3DCacheEntry entry;
    entry.tex = tex;
    entry.size = lutSize;
    entry.byteSize = rgba.size();
    entry.lastUsedSeq = ++st.lut3DCacheSeq;
    st.lut3DCacheBytes += entry.byteSize;
    st.lut3DCache[path] = entry;
    return tex;
}

static const char* const kMbLooksSepGaussBody = R"(
uniform ivec2 uEixo;
uniform float uSigma;
uniform int uCanais;
out vec4 fragColor;

float mbFinite(float v) {
    uint b = floatBitsToUint(v);
    if ((b & 0x7F800000u) == 0x7F800000u) {
        return (b & 0x007FFFFFu) != 0u ? 0.0 : ((b & 0x80000000u) != 0u ? -65504.0 : 65504.0);
    }
    return clamp(v, -65504.0, 65504.0);
}

vec4 mbFinite4(vec4 v) {
    return vec4(mbFinite(v.x), mbFinite(v.y), mbFinite(v.z), mbFinite(v.w));
}

void main() {
    ivec2 p = pxMemoria();
    float s = max(uSigma, 0.1);
    int r = min(48, max(1, int(ceil(s * 3.0))));
    float invTwoS2 = -0.5 / (s * s);
    vec4 acc = vec4(0.0);
    float wsum = 0.0;
    for (int k = -r; k <= r; ++k) {
        ivec2 q = clamp(p + uEixo * k, ivec2(0), uTamanho - 1);
        vec4 v = mbFinite4(texelFetch(uEntrada, q, 0));
        float w = exp(float(k * k) * invTwoS2);
        acc += v * w;
        wsum += w;
    }
    vec4 res = mbFinite4(acc / max(wsum, 1e-6));
    if (uCanais == 1) {
        float lum = meiaPerto(res.r);
        fragColor = vec4(lum, lum, lum, 1.0);
    } else {
        fragColor = vec4(meiaPerto(res.r), meiaPerto(res.g), meiaPerto(res.b), meiaPerto(res.a));
    }
}
)";

void ProbeMbLooksCompute(MbLooksState& mb) {
    if (mb.computeProbed) return;
    mb.computeProbed = true;
    GLint maj = 0;
    GLint minv = 0;
    glGetIntegerv(GL_MAJOR_VERSION, &maj);
    glGetIntegerv(GL_MINOR_VERSION, &minv);
    if (maj > 3 || (maj == 3 && minv >= 1)) {
        mb.dispatchCompute = reinterpret_cast<PfnGlDispatchCompute>(eglGetProcAddress("glDispatchCompute"));
        mb.bindImageTexture = reinterpret_cast<PfnGlBindImageTexture>(eglGetProcAddress("glBindImageTexture"));
        mb.memoryBarrier = reinterpret_cast<PfnGlMemoryBarrier>(eglGetProcAddress("glMemoryBarrier"));
        mb.computeSupported = (mb.dispatchCompute != nullptr && mb.bindImageTexture != nullptr && mb.memoryBarrier != nullptr);
    }
}

bool EnsureMbLooksHeaders(MbLooksState& mb) {
    if (mb.glslLoaded) return true;
    if (!ReadAssetText("mblooks/meia.glsl", mb.meiaGlsl)) return false;
    if (!ReadAssetText("mblooks/comum.glsl", mb.comumGlsl)) return false;
    mb.glslLoaded = true;
    return true;
}

GLuint GetMbLooksFragProg(MbLooksState& mb, const std::string& filename) {
    auto it = mb.fragProgs.find(filename);
    if (it != mb.fragProgs.end()) return it->second;
    if (mb.failedShaders.count(filename)) return 0;
    if (!EnsureMbLooksHeaders(mb)) return 0;
    std::string fragBody;
    if (!ReadAssetText("mblooks/" + filename, fragBody)) {
        mb.failedShaders.insert(filename);
        return 0;
    }
    const std::string fullSrc = "#version 300 es\n" + mb.meiaGlsl + "\n" + mb.comumGlsl + "\n" + fragBody;
    const std::string label = "mblooks/" + filename;
    GLuint prog = LinkProgram(kFullscreenVert, fullSrc.c_str(), label.c_str());
    if (prog == 0) {
        mb.failedShaders.insert(filename);
        return 0;
    }
    mb.fragProgs[filename] = prog;
    return prog;
}

GLuint GetMbLooksSepGaussProg(MbLooksState& mb) {
    if (mb.gaussSepFrag != 0) return mb.gaussSepFrag;
    if (mb.failedShaders.count("gauss_sep_frag")) return 0;
    if (!EnsureMbLooksHeaders(mb)) return 0;
    const std::string fullSrc = "#version 300 es\n" + mb.meiaGlsl + "\n" + mb.comumGlsl + "\n" + kMbLooksSepGaussBody;
    GLuint prog = LinkProgram(kFullscreenVert, fullSrc.c_str(), "mblooks/gauss_sep");
    if (prog == 0) {
        mb.failedShaders.insert("gauss_sep_frag");
        return 0;
    }
    mb.gaussSepFrag = prog;
    return prog;
}

void EvictIdleMbLooksPool(MbLooksState& mb, size_t maxBytes, size_t maxIdleCount) {
    while (true) {
        size_t idleCount = 0;
        size_t victimIdx = SIZE_MAX;
        uint64_t bestSeq = UINT64_MAX;
        for (size_t i = 0; i < mb.pool.size(); ++i) {
            const MbLooksTex* t = mb.pool[i].get();
            if (!t || t->inUse) continue;
            ++idleCount;
            if (t->lastUsedSeq < bestSeq) {
                bestSeq = t->lastUsedSeq;
                victimIdx = i;
            }
        }
        if (victimIdx == SIZE_MAX) break;
        const bool overBytes = mb.poolBytes > maxBytes;
        const bool overCount = idleCount > maxIdleCount;
        if (!overBytes && !overCount) break;
        MbLooksTex* victim = mb.pool[victimIdx].get();
        if (victim->fbo != 0) glDeleteFramebuffers(1, &victim->fbo);
        if (victim->tex != 0) glDeleteTextures(1, &victim->tex);
        if (mb.poolBytes >= victim->byteSize) {
            mb.poolBytes -= victim->byteSize;
        } else {
            mb.poolBytes = 0;
        }
        mb.pool.erase(mb.pool.begin() + static_cast<std::ptrdiff_t>(victimIdx));
    }
}

MbLooksTex* AcquireMbLooksTex(MbLooksState& mb, int w, int h, GLenum fmt) {
    for (auto& ptr : mb.pool) {
        if (ptr && !ptr->inUse && ptr->w == w && ptr->h == h && ptr->fmt == fmt) {
            ptr->inUse = true;
            ptr->lastUsedSeq = ++mb.poolSeq;
            return ptr.get();
        }
    }
    const size_t wantedBytes = BufferByteSize(w, h, fmt);
    const size_t targetCap = (kMaxMbLooksPoolBytes > wantedBytes) ? (kMaxMbLooksPoolBytes - wantedBytes) : 0;
    const size_t maxIdle = (kMaxIdleMbLooksPoolEntries > 0) ? (kMaxIdleMbLooksPoolEntries - 1) : 0;
    EvictIdleMbLooksPool(mb, targetCap, maxIdle);

    auto item = std::make_unique<MbLooksTex>();
    item->w = w;
    item->h = h;
    item->fmt = fmt;
    item->inUse = true;
    item->lastUsedSeq = ++mb.poolSeq;
    item->byteSize = wantedBytes;
    glGenTextures(1, &item->tex);
    if (item->tex == 0) return nullptr;
    glBindTexture(GL_TEXTURE_2D, item->tex);
    while (glGetError() != GL_NO_ERROR) {}
    glTexStorage2D(GL_TEXTURE_2D, 1, fmt, w, h);
    if (glGetError() != GL_NO_ERROR) {
        glBindTexture(GL_TEXTURE_2D, 0);
        glDeleteTextures(1, &item->tex);
        if (fmt == GL_RGBA16F) {
            return AcquireMbLooksTex(mb, w, h, GL_RGBA8);
        }
        return nullptr;
    }
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    if (fmt != GL_R32F) {
        glGenFramebuffers(1, &item->fbo);
        glBindFramebuffer(GL_FRAMEBUFFER, item->fbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, item->tex, 0);
        const GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        if (status != GL_FRAMEBUFFER_COMPLETE) {
            glBindTexture(GL_TEXTURE_2D, 0);
            glDeleteFramebuffers(1, &item->fbo);
            glDeleteTextures(1, &item->tex);
            if (fmt == GL_RGBA16F) {
                return AcquireMbLooksTex(mb, w, h, GL_RGBA8);
            }
            return nullptr;
        }
    }
    glBindTexture(GL_TEXTURE_2D, 0);
    mb.poolBytes += item->byteSize;
    MbLooksTex* outPtr = item.get();
    mb.pool.push_back(std::move(item));
    return outPtr;
}

void ReleaseMbLooksTex(MbLooksTex* t) {
    if (t) t->inUse = false;
}

GLuint UpdateMbLooks2DTex(MbLooksTex2DSlot& slot, int w, int h, const std::vector<float>& data) {
    if (w <= 0 || h <= 0 || data.size() < static_cast<size_t>(w) * static_cast<size_t>(h) * 4u) {
        return 0;
    }
    const bool sameContent = (slot.tex != 0 && slot.w == w && slot.h == h && slot.data == data);
    if (sameContent) return slot.tex;

    if (slot.tex == 0) {
        glGenTextures(1, &slot.tex);
        if (slot.tex == 0) return 0;
    }
    glBindTexture(GL_TEXTURE_2D, slot.tex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA32F, w, h, 0, GL_RGBA, GL_FLOAT, data.data());
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glBindTexture(GL_TEXTURE_2D, 0);
    slot.w = w;
    slot.h = h;
    slot.data = data;
    return slot.tex;
}

GLuint GetMbLooksPotenciaTex(MbLooksState& mb) {
    if (mb.potenciaTex != 0) return mb.potenciaTex;
    const std::vector<float> table = mblooks::BuildPotenciaTable();
    glGenTextures(1, &mb.potenciaTex);
    if (mb.potenciaTex == 0) return 0;
    glBindTexture(GL_TEXTURE_2D, mb.potenciaTex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA32F, 128, 248, 0, GL_RGBA, GL_FLOAT, table.data());
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glBindTexture(GL_TEXTURE_2D, 0);
    return mb.potenciaTex;
}

bool LoadMbLooksBinaryLut(const std::string& relPath, bool isSignedInt16, std::vector<float>& outRgb, int& outSize) {
    std::vector<uint8_t> bytes;
    if (!ReadAssetBytes(relPath, bytes)) return false;
    constexpr size_t kN = 32;
    constexpr size_t kCount = kN * kN * kN * 3;
    if (bytes.size() < kCount * 2) return false;
    outRgb.resize(kCount);
    for (size_t i = 0; i < kCount; ++i) {
        const uint16_t raw = static_cast<uint16_t>(
            static_cast<uint16_t>(bytes[i * 2]) |
            static_cast<uint16_t>(static_cast<uint16_t>(bytes[i * 2 + 1]) << 8));
        if (isSignedInt16) {
            const int16_t s = static_cast<int16_t>(raw);
            outRgb[i] = static_cast<float>(static_cast<double>(s) / 10000.0);
        } else {
            outRgb[i] = static_cast<float>(static_cast<double>(raw) / 10000.0);
        }
    }
    outSize = static_cast<int>(kN);
    return true;
}

MbLooksLut3DEntry GetOrLoadMbLooksLut3D(MbLooksState& mb, const std::string& key) {
    if (key.empty()) return {};
    auto it = mb.lut3D.find(key);
    if (it != mb.lut3D.end()) return it->second;

    int lutSize = 0;
    std::vector<float> rgb;
    if (key.rfind("filn:", 0) == 0) {
        if (!LoadMbLooksBinaryLut("mblooks/filn/" + key.substr(5) + ".lut", false, rgb, lutSize)) {
            return {};
        }
    } else if (key.rfind("filp:", 0) == 0) {
        if (!LoadMbLooksBinaryLut("mblooks/filp/" + key.substr(5) + ".lut", true, rgb, lutSize)) {
            return {};
        }
    } else {
        std::string path = key;
        if (path.rfind("file://", 0) == 0) path = path.substr(7);
        std::vector<uint8_t> bytes;
        struct stat sb{};
        if (stat(path.c_str(), &sb) == 0 && S_ISREG(sb.st_mode) && sb.st_size >= 16 && sb.st_size <= 16 * 1024 * 1024) {
            std::ifstream ifs(path, std::ios::binary);
            if (ifs.is_open()) {
                bytes.resize(static_cast<size_t>(sb.st_size));
                if (!ifs.read(reinterpret_cast<char*>(bytes.data()), sb.st_size)) bytes.clear();
            }
        }
        if (bytes.empty()) {
            ReadAssetBytes(path, bytes);
        }
        if (bytes.empty() || (!ParseNlutBytesFloat(bytes, lutSize, rgb) && !ParseCubeBytesFloat(bytes, lutSize, rgb))) {
            return {};
        }
    }

    GLuint tex = 0;
    glGenTextures(1, &tex);
    if (tex == 0) return {};
    glBindTexture(GL_TEXTURE_3D, tex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);
    glTexImage3D(GL_TEXTURE_3D, 0, GL_RGB32F, lutSize, lutSize, lutSize, 0, GL_RGB, GL_FLOAT, rgb.data());
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glBindTexture(GL_TEXTURE_3D, 0);

    MbLooksLut3DEntry entry{tex, lutSize};
    mb.lut3D[key] = entry;
    return entry;
}

void BindTexUnit2D(int unit, GLuint tex) {
    glActiveTexture(GL_TEXTURE0 + static_cast<GLenum>(unit));
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
}

void UnbindTexUnits(int maxUnit) {
    for (int u = maxUnit; u >= 0; --u) {
        glActiveTexture(GL_TEXTURE0 + static_cast<GLenum>(u));
        glBindTexture(GL_TEXTURE_2D, 0);
        glBindTexture(GL_TEXTURE_3D, 0);
    }
}

void BeginComputePass(const MbLooksState& mb) {
    ResetComputeBindings(mb);
    UnbindTexUnits(7);
}

void DispatchComputeSafe(const MbLooksState& mb, GLuint groupsX, GLuint groupsY, GLuint groupsZ) {
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    mb.memoryBarrier(kComputeBarrierBits);
    mb.dispatchCompute(groupsX, groupsY, groupsZ);
    mb.memoryBarrier(kComputeBarrierBits);
}

void SetUniform1i(GLuint prog, const char* name, int v) {
    const GLint loc = glGetUniformLocation(prog, name);
    if (loc >= 0) glUniform1i(loc, v);
}

void SetUniform2i(GLuint prog, const char* name, int a, int b) {
    const GLint loc = glGetUniformLocation(prog, name);
    if (loc >= 0) glUniform2i(loc, a, b);
}

void SetUniform1f(GLuint prog, const char* name, float a) {
    const GLint loc = glGetUniformLocation(prog, name);
    if (loc >= 0) glUniform1f(loc, a);
}

void SetUniform2f(GLuint prog, const char* name, float a, float b) {
    const GLint loc = glGetUniformLocation(prog, name);
    if (loc >= 0) glUniform2f(loc, a, b);
}

void SetUniform3f(GLuint prog, const char* name, float a, float b, float c) {
    const GLint loc = glGetUniformLocation(prog, name);
    if (loc >= 0) glUniform3f(loc, a, b, c);
}

void SetUniform4f(GLuint prog, const char* name, float a, float b, float c, float d) {
    const GLint loc = glGetUniformLocation(prog, name);
    if (loc >= 0) glUniform4f(loc, a, b, c, d);
}

template <typename Fn>
bool RunMbLooksPassToFbo(
    GlRunnerState& st,
    GLuint prog,
    GLuint dstFbo,
    int w,
    int h,
    const std::vector<std::pair<const char*, GLuint>>& tex2Ds,
    Fn&& setUniforms) {
    if (prog == 0 || dstFbo == 0) return false;
    glUseProgram(prog);
    int unit = 0;
    for (const auto& kv : tex2Ds) {
        BindTexUnit2D(unit, kv.second);
        SetUniform1i(prog, kv.first, unit);
        ++unit;
    }
    SetUniform2i(prog, "uTamanho", w, h);
    SetUniform1i(prog, "uDePe", 1);
    setUniforms(prog, unit);
    glDisable(GL_BLEND);
    DrawFullscreen(dstFbo, w, h, st.vao);
    glUseProgram(0);
    UnbindTexUnits(unit + 4);
    return true;
}

template <typename Fn>
MbLooksTex* RunMbLooksFragPass(
    GlRunnerState& st,
    const std::string& fragFile,
    int w,
    int h,
    const std::vector<std::pair<const char*, GLuint>>& tex2Ds,
    Fn&& setUniforms) {
    GLuint prog = GetMbLooksFragProg(st.mblooks, fragFile);
    if (prog == 0) return nullptr;
    MbLooksTex* out = AcquireMbLooksTex(st.mblooks, w, h, GL_RGBA16F);
    if (!out) return nullptr;
    if (!RunMbLooksPassToFbo(st, prog, out->fbo, w, h, tex2Ds, std::forward<Fn>(setUniforms))) {
        ReleaseMbLooksTex(out);
        return nullptr;
    }
    return out;
}

MbLooksTex* RunMbLooksGaussBlur(
    GlRunnerState& st,
    GLuint inputTex,
    int w,
    int h,
    float sigma,
    int canais,
    bool soLinhas) {
    MbLooksState& mb = st.mblooks;
    if (!std::isfinite(sigma) || sigma < 0.0f) sigma = 0.0f;
    // Keep mblooks blur on the GLES 3.0 RGBA16F fragment path. Its pool textures
    // are FBO-backed, so exposing them as images forces Mali AFBC materialization.
    GLuint sepProg = GetMbLooksSepGaussProg(mb);
    if (sepProg == 0) return nullptr;

    int factor = 1;
    for (int f : {8, 4, 2}) {
        const int rw = (w + f - 1) / f;
        const int rh = soLinhas ? h : ((h + f - 1) / f);
        if (sigma / static_cast<float>(f) >= 2.0f && rw >= 16 && rh >= 16) {
            factor = f;
            break;
        }
    }

    const int fx = factor;
    const int fy = soLinhas ? 1 : factor;
    const int rw = (factor > 1) ? std::max(1, (w + fx - 1) / fx) : w;
    const int rh = (factor > 1) ? std::max(1, (h + fy - 1) / fy) : h;
    const float effSigma = sigma / static_cast<float>(factor);

    MbLooksTex* reduced = nullptr;
    GLuint srcTex = inputTex;
    if (factor > 1) {
        reduced = RunMbLooksFragPass(st, "blurreduz.frag", rw, rh, {{"uEntrada", inputTex}},
                                     [&](GLuint p, int&) {
                                         SetUniform2i(p, "uFator", fx, fy);
                                         SetUniform2i(p, "uTamanhoCheio", w, h);
                                     });
        if (!reduced) return nullptr;
        srcTex = reduced->tex;
    }

    MbLooksTex* hor = AcquireMbLooksTex(mb, rw, rh, GL_RGBA16F);
    if (!hor) {
        ReleaseMbLooksTex(reduced);
        return nullptr;
    }
    if (!RunMbLooksPassToFbo(st, sepProg, hor->fbo, rw, rh, {{"uEntrada", srcTex}},
                             [&](GLuint p, int&) {
                                 SetUniform2i(p, "uEixo", 1, 0);
                                 SetUniform1f(p, "uSigma", effSigma);
                                 SetUniform1i(p, "uCanais", canais);
                             })) {
        ReleaseMbLooksTex(reduced);
        ReleaseMbLooksTex(hor);
        return nullptr;
    }
    ReleaseMbLooksTex(reduced);

    MbLooksTex* blurSmall = hor;
    if (!soLinhas) {
        MbLooksTex* ver = AcquireMbLooksTex(mb, rw, rh, GL_RGBA16F);
        if (!ver) {
            ReleaseMbLooksTex(hor);
            return nullptr;
        }
        if (!RunMbLooksPassToFbo(st, sepProg, ver->fbo, rw, rh, {{"uEntrada", hor->tex}},
                                 [&](GLuint p, int&) {
                                     SetUniform2i(p, "uEixo", 0, 1);
                                     SetUniform1f(p, "uSigma", effSigma);
                                     SetUniform1i(p, "uCanais", canais);
                                 })) {
            ReleaseMbLooksTex(hor);
            ReleaseMbLooksTex(ver);
            return nullptr;
        }
        ReleaseMbLooksTex(hor);
        blurSmall = ver;
    }

    if (factor > 1) {
        MbLooksTex* up = RunMbLooksFragPass(st, "bluramplia.frag", w, h, {{"uEntrada", blurSmall->tex}},
                                            [&](GLuint p, int&) {
                                                SetUniform2i(p, "uFator", fx, fy);
                                                SetUniform2i(p, "uTamanhoReduzido", rw, rh);
                                            });
        ReleaseMbLooksTex(blurSmall);
        return up;
    }
    return blurSmall;
}

MbLooksTex* RunMbLooksPerChannelBlur(
    GlRunnerState& st,
    GLuint inputTex,
    int w,
    int h,
    const float sigmaV[3],
    const float sigmaH[3],
    bool soAlfa) {
    const float maxH = std::max(sigmaH[0], std::max(sigmaH[1], sigmaH[2]));
    const float maxV = std::max(sigmaV[0], std::max(sigmaV[1], sigmaV[2]));

    int fx = 1;
    while ((maxH / static_cast<float>(fx)) * 3.0f > 20.0f && (w / (fx * 2)) >= 16) {
        fx *= 2;
    }
    int fy = 1;
    while ((maxV / static_cast<float>(fy)) * 3.0f > 20.0f && (h / (fy * 2)) >= 16) {
        fy *= 2;
    }

    const int rw = (w + fx - 1) / fx;
    const int rh = (h + fy - 1) / fy;

    MbLooksTex* cur = nullptr;
    GLuint curTex = inputTex;
    if (fx > 1 || fy > 1) {
        cur = RunMbLooksFragPass(st, "blurreduz.frag", rw, rh, {{"uEntrada", inputTex}},
                                 [&](GLuint p, int&) {
                                     SetUniform2i(p, "uFator", fx, fy);
                                     SetUniform2i(p, "uTamanhoCheio", w, h);
                                 });
        if (!cur) return nullptr;
        curTex = cur->tex;
    }

    for (int pass = 0; pass < 2; ++pass) {
        const bool hor = (pass == 0);
        const int f = hor ? fx : fy;
        const float* sigIn = hor ? sigmaH : sigmaV;
        const float fSqMinus1Div12 = static_cast<float>(f * f - 1) / 12.0f;
        float sigEff[3]{};
        for (int c = 0; c < 3; ++c) {
            const float v = std::max(sigIn[c] * sigIn[c] - fSqMinus1Div12, 0.04f);
            sigEff[c] = std::max(0.01f, std::sqrt(v) / static_cast<float>(f));
        }
        const float maxEff = std::max(sigEff[0], std::max(sigEff[1], sigEff[2]));
        const int raio = std::clamp(static_cast<int>(std::ceil(maxEff * 3.0f)), 1, 40);

        MbLooksTex* next = RunMbLooksFragPass(
            st, "gausscanal.frag", rw, rh, {{"uEntrada", curTex}},
            [&](GLuint p, int&) {
                SetUniform2i(p, "uDirecao", hor ? 1 : 0, hor ? 0 : 1);
                SetUniform3f(p, "uSigma", sigEff[0], sigEff[1], sigEff[2]);
                SetUniform1i(p, "uRaio", raio);
                SetUniform1i(p, "uSoAlfa", (soAlfa && hor) ? 1 : 0);
            });
        ReleaseMbLooksTex(cur);
        if (!next) return nullptr;
        cur = next;
        curTex = cur->tex;
    }

    if (fx == 1 && fy == 1) {
        return cur;
    }
    MbLooksTex* up = RunMbLooksFragPass(st, "bluramplia.frag", w, h, {{"uEntrada", curTex}},
                                        [&](GLuint p, int&) {
                                            SetUniform2i(p, "uFator", fx, fy);
                                            SetUniform2i(p, "uTamanhoReduzido", rw, rh);
                                        });
    ReleaseMbLooksTex(cur);
    return up;
}

std::vector<float> EvaluateEffectFloatParams(const GlXmlEffectDef& def, const LayerEffect& layerEffect, float localTimeMs) {
    std::vector<float> out;
    out.reserve(def.params.size());
    auto findVal = [&](const std::string& id, float fallback) -> float {
        float defV = fallback;
        if (auto dit = def.defaults.find(id); dit != def.defaults.end()) {
            defV = dit->second.get(0, localTimeMs, fallback);
        }
        for (const Property& prop : layerEffect.props) {
            if (prop.name == id) {
                const float v = prop.anim.get(0, localTimeMs, defV);
                return std::isfinite(v) ? v : defV;
            }
        }
        return defV;
    };
    for (const GlXmlParam& p : def.params) {
        switch (p.kind) {
            case GlXmlParam::Kind::Slider:
                out.push_back(findVal(p.id, p.defaultFloat));
                break;
            case GlXmlParam::Kind::Switch: {
                const float v = findVal(p.id, p.defaultBool ? 1.0f : 0.0f);
                out.push_back((v > 0.5f) ? 1.0f : 0.0f);
                break;
            }
            case GlXmlParam::Kind::Selector: {
                const float v = findVal(p.id, static_cast<float>(p.defaultInt));
                int idx = static_cast<int>(std::lround(v));
                int sel = idx;
                if (!p.selectorValues.empty()) {
                    const int clamped = std::clamp(idx, 0, static_cast<int>(p.selectorValues.size()) - 1);
                    sel = p.selectorValues[static_cast<size_t>(clamped)];
                }
                out.push_back(static_cast<float>(sel));
                break;
            }
            default:
                out.push_back(findVal(p.id, p.defaultFloat));
                break;
        }
    }
    return out;
}

std::string FindMbLooksLutPath(const GlXmlEffectDef& def, const LayerEffect& layerEffect) {
    if (def.lutIds.empty()) return {};
    const std::string& lutId = def.lutIds[0];
    const std::string fileKey = lutId + "File";
    for (const Property& prop : layerEffect.props) {
        if ((prop.name == fileKey || prop.name == lutId || prop.name == "lutFile") && !prop.text.empty()) {
            return prop.text;
        }
    }
    return {};
}

bool IsMbLooksToolNoOp(const GlXmlEffectDef& def, const LayerEffect& layerEffect, const std::vector<float>& params) {
    const std::string& code = def.looksCode;
    auto pAt = [&](size_t idx, float defVal = 0.0f) -> float {
        return (idx < params.size()) ? params[idx] : defVal;
    };
    if (code == "expo") {
        return std::fabs(pAt(0, 0.0f)) <= 1e-6f;
    }
    if (code == "wmcl") {
        return std::fabs(pAt(0, 0.0f)) <= 1e-6f &&
               std::fabs(pAt(1, 0.0f)) <= 1e-6f &&
               std::fabs(pAt(2, 0.0f)) <= 1e-6f;
    }
    if (code == "fltr") {
        return std::fabs(pAt(0, 1.0f) - 1.0f) <= 1e-6f &&
               std::fabs(pAt(1, 1.0f) - 1.0f) <= 1e-6f &&
               std::fabs(pAt(2, 1.0f) - 1.0f) <= 1e-6f &&
               std::fabs(pAt(3, 0.0f)) <= 1e-6f;
    }
    if (code == "cont") {
        return std::fabs(pAt(0, mblooks::kPadroesContrast[0])) <= 1e-6f &&
               std::fabs(pAt(2, mblooks::kPadroesContrast[2])) <= 1e-6f;
    }
    if (code == "cmix") {
        const auto cm = mblooks::CalcChannelMixer(params);
        if (cm.mono) return false;
        if (std::fabs(cm.k) <= 1e-6f) return true;
        return std::fabs(cm.r[0] - 1.0f) <= 1e-6f && std::fabs(cm.r[1]) <= 1e-6f && std::fabs(cm.r[2]) <= 1e-6f &&
               std::fabs(cm.g[0]) <= 1e-6f && std::fabs(cm.g[1] - 1.0f) <= 1e-6f && std::fabs(cm.g[2]) <= 1e-6f &&
               std::fabs(cm.b[0]) <= 1e-6f && std::fabs(cm.b[1]) <= 1e-6f && std::fabs(cm.b[2] - 1.0f) <= 1e-6f;
    }
    if (code == "husa") {
        return static_cast<double>(pAt(0, 0.0f)) == 0.0 &&
               static_cast<double>(pAt(1, 100.0f)) == 100.0;
    }
    if (code == "satu") {
        return static_cast<double>(pAt(0, mblooks::kPadroesSaturation[0])) == 100.0 &&
               static_cast<double>(pAt(1, mblooks::kPadroesSaturation[1])) == 0.0;
    }
    if (code == "rhsl") {
        return mblooks::CalcHslColors(params).vazia();
    }
    if (code == "hala") {
        return pAt(0, mblooks::kPadroesHalation[0]) == 0.0f ||
               pAt(1, mblooks::kPadroesHalation[1]) == 0.0f;
    }
    if (code == "lutc") {
        return FindMbLooksLutPath(def, layerEffect).empty();
    }
    return false;
}

MbLooksTex* RunMbLooksTool(
    GlRunnerState& st,
    const GlXmlChainItem& item,
    const std::vector<float>& params,
    MbLooksTex* inBuf,
    int w,
    int h,
    int frameIndex,
    bool& outOk) {
    outOk = false;
    if (!item.def || !item.layerEffect || !inBuf) return nullptr;
    const std::string& code = item.def->looksCode;

    auto pAt = [&](size_t idx, float defVal = 0.0f) -> float {
        return (idx < params.size()) ? params[idx] : defVal;
    };

    if (code == "expo") {
        const float gain = static_cast<float>(std::pow(2.0, static_cast<double>(pAt(0, 0.0f))));
        MbLooksTex* r = RunMbLooksFragPass(st, "expo.frag", w, h, {{"uEntrada", inBuf->tex}},
                                           [&](GLuint p, int&) { SetUniform1f(p, "uGanho", gain); });
        outOk = (r != nullptr);
        return r;
    }
    if (code == "wmcl") {
        const double wc = static_cast<double>(pAt(0, 0.0f));
        const double ti = static_cast<double>(pAt(1, 0.0f));
        const double ex = static_cast<double>(pAt(2, 0.0f));
        const double e = std::pow(2.0, ex);
        const float g0 = static_cast<float>(std::pow(2.0, -wc) * std::pow(2.0, -ti) * e);
        const float g1 = static_cast<float>(std::pow(2.0, ti) * e);
        const float g2 = static_cast<float>(std::pow(2.0, wc) * e);
        MbLooksTex* r = RunMbLooksFragPass(st, "wmcl.frag", w, h, {{"uEntrada", inBuf->tex}},
                                           [&](GLuint p, int&) { SetUniform3f(p, "uGanho", g0, g1, g2); });
        outOk = (r != nullptr);
        return r;
    }
    if (code == "fltr") {
        const double e = std::pow(2.0, static_cast<double>(pAt(3, 0.0f)));
        const float g0 = static_cast<float>(static_cast<double>(pAt(0, 1.0f)) * e);
        const float g1 = static_cast<float>(static_cast<double>(pAt(1, 1.0f)) * e);
        const float g2 = static_cast<float>(static_cast<double>(pAt(2, 1.0f)) * e);
        MbLooksTex* r = RunMbLooksFragPass(st, "wmcl.frag", w, h, {{"uEntrada", inBuf->tex}},
                                           [&](GLuint p, int&) { SetUniform3f(p, "uGanho", g0, g1, g2); });
        outOk = (r != nullptr);
        return r;
    }
    if (code == "flex") {
        const double b = std::pow(2.0, static_cast<double>(pAt(0, -7.0f)));
        const float e = static_cast<float>(std::pow(2.0, static_cast<double>(pAt(1, 0.0f))));
        const float s0 = static_cast<float>(static_cast<double>(pAt(2, 0.999f)) * b);
        const float s1 = static_cast<float>(static_cast<double>(pAt(3, 0.999f)) * b);
        const float s2 = static_cast<float>(static_cast<double>(pAt(4, 0.999f)) * b);
        MbLooksTex* r = RunMbLooksFragPass(st, "flex.frag", w, h, {{"uEntrada", inBuf->tex}},
                                           [&](GLuint p, int&) {
                                               SetUniform3f(p, "uSoma", s0, s1, s2);
                                               SetUniform1f(p, "uGanho", e);
                                           });
        outOk = (r != nullptr);
        return r;
    }
    if (code == "nbby" || code == "blby") {
        const bool isNeg = (code == "nbby");
        const float defRet = isNeg ? mblooks::kPadroesNegBleach[0] : mblooks::kPadroesPrintBleach[0];
        const float defExp = isNeg ? mblooks::kPadroesNegBleach[1] : mblooks::kPadroesPrintBleach[1];
        const float uK = static_cast<float>(1.0 - static_cast<double>(pAt(0, defRet)) * 0.01);
        const float uE = static_cast<float>(std::pow(2.0, static_cast<double>(pAt(1, defExp))));
        MbLooksTex* r = RunMbLooksFragPass(st, "nbby.frag", w, h, {{"uEntrada", inBuf->tex}},
                                           [&](GLuint p, int&) {
                                               SetUniform1f(p, "uK", uK);
                                               SetUniform1i(p, "uNeg", isNeg ? 1 : 0);
                                               SetUniform1f(p, "uE", uE);
                                           });
        outOk = (r != nullptr);
        return r;
    }
    if (code == "2stp") {
        const double s = static_cast<double>(pAt(0, mblooks::kPadroesTwoStrip[0])) * 0.01;
        const double e = std::pow(2.0, static_cast<double>(pAt(1, mblooks::kPadroesTwoStrip[1])));
        MbLooksTex* r = RunMbLooksFragPass(st, "stp2.frag", w, h, {{"uEntrada", inBuf->tex}},
                                           [&](GLuint p, int&) {
                                               SetUniform3f(p, "uR", static_cast<float>(e), 0.0f, 0.0f);
                                               SetUniform3f(p, "uGB", 0.0f, static_cast<float>(e * s), static_cast<float>((1.0 - s) * e));
                                           });
        outOk = (r != nullptr);
        return r;
    }
    if (code == "cont") {
        const double cVal = static_cast<double>(pAt(0, mblooks::kPadroesContrast[0]));
        const float pv = std::max(0.001f, pAt(1, mblooks::kPadroesContrast[1]));
        const double exVal = static_cast<double>(pAt(2, mblooks::kPadroesContrast[2]));
        const float g = static_cast<float>((0.0 > cVal) ? (1.0 / (1.0 - cVal)) : (1.0 + cVal));
        const float a = static_cast<float>(std::pow(2.0, exVal)) * pv;
        const float b = 1.0f / pv;
        MbLooksTex* r = RunMbLooksFragPass(st, "cont.frag", w, h, {{"uEntrada", inBuf->tex}},
                                           [&](GLuint p, int&) {
                                               SetUniform1f(p, "uA", a);
                                               SetUniform1f(p, "uB", b);
                                               SetUniform1f(p, "uG", g);
                                           });
        outOk = (r != nullptr);
        return r;
    }
    if (code == "ashl") {
        const float uK = pAt(0, 100.0f) * 0.01f;
        MbLooksTex* r = RunMbLooksFragPass(st, "ashl.frag", w, h, {{"uEntrada", inBuf->tex}},
                                           [&](GLuint p, int&) { SetUniform1f(p, "uK", uK); });
        outOk = (r != nullptr);
        return r;
    }
    if (code == "mono") {
        const float p0 = pAt(0, mblooks::kPadroesBlackWhite[0]);
        const float p1 = pAt(1, mblooks::kPadroesBlackWhite[1]);
        const float p2 = pAt(2, mblooks::kPadroesBlackWhite[2]);
        MbLooksTex* r = RunMbLooksFragPass(st, "mono.frag", w, h, {{"uEntrada", inBuf->tex}},
                                           [&](GLuint p, int&) {
                                               SetUniform3f(p, "uPesos", p0, p1, p2);
                                               SetUniform1f(p, "uS", 0.001f);
                                           });
        outOk = (r != nullptr);
        return r;
    }
    if (code == "cmix") {
        const auto cm = mblooks::CalcChannelMixer(params);
        MbLooksTex* r = RunMbLooksFragPass(st, "cmix.frag", w, h, {{"uEntrada", inBuf->tex}},
                                           [&](GLuint p, int&) {
                                               SetUniform3f(p, "uR", cm.r[0], cm.r[1], cm.r[2]);
                                               SetUniform3f(p, "uG", cm.g[0], cm.g[1], cm.g[2]);
                                               SetUniform3f(p, "uB", cm.b[0], cm.b[1], cm.b[2]);
                                               SetUniform1i(p, "uMono", cm.mono ? 1 : 0);
                                               SetUniform1f(p, "uK", cm.k);
                                           });
        outOk = (r != nullptr);
        return r;
    }
    if (code == "husa") {
        const float hue = pAt(0, 0.0f);
        const float sat = pAt(1, 100.0f);
        const bool uRot = (static_cast<double>(hue) != 0.0);
        const float uRotV = hue / 360.0f;
        const bool uSat = (static_cast<double>(sat) != 100.0);
        const float uSatV = static_cast<float>(std::max(0.001, static_cast<double>(sat) * 0.01));
        if (!uRot && !uSat) {
            outOk = true;
            return nullptr;
        }
        MbLooksTex* r = RunMbLooksFragPass(st, "husa.frag", w, h, {{"uEntrada", inBuf->tex}},
                                           [&](GLuint p, int&) {
                                               SetUniform1i(p, "uRot", uRot ? 1 : 0);
                                               SetUniform1f(p, "uRotV", uRotV);
                                               SetUniform1i(p, "uSat", uSat ? 1 : 0);
                                               SetUniform1f(p, "uSatV", uSatV);
                                               SetUniform3f(p, "uPesos", pAt(2, 0.2126f), pAt(3, 0.7152f), pAt(4, 0.0722f));
                                           });
        outOk = (r != nullptr);
        return r;
    }
    if (code == "satu") {
        const float sat = pAt(0, mblooks::kPadroesSaturation[0]);
        const float expV = pAt(1, mblooks::kPadroesSaturation[1]);
        const bool uSat = (static_cast<double>(sat) != 100.0);
        const bool uExp = (static_cast<double>(expV) != 0.0);
        if (!uSat && !uExp) {
            outOk = true;
            return nullptr;
        }
        const float uSatV = static_cast<float>(std::max(0.001, static_cast<double>(sat) * 0.01));
        const float uGanho = static_cast<float>(std::pow(2.0, static_cast<double>(expV)));
        MbLooksTex* r = RunMbLooksFragPass(st, "satu.frag", w, h, {{"uEntrada", inBuf->tex}},
                                           [&](GLuint p, int&) {
                                               SetUniform1i(p, "uSat", uSat ? 1 : 0);
                                               SetUniform1f(p, "uSatV", uSatV);
                                               SetUniform3f(p, "uPesos", pAt(2, mblooks::kPadroesSaturation[2]), pAt(3, mblooks::kPadroesSaturation[3]), pAt(4, mblooks::kPadroesSaturation[4]));
                                               SetUniform1i(p, "uExp", uExp ? 1 : 0);
                                               SetUniform1f(p, "uGanho", uGanho);
                                           });
        outOk = (r != nullptr);
        return r;
    }
    if (code == "dsat") {
        const auto d = mblooks::CalcRangedSaturation(params);
        MbLooksTex* r = RunMbLooksFragPass(st, "dsat.frag", w, h, {{"uEntrada", inBuf->tex}},
                                           [&](GLuint p, int&) {
                                               SetUniform3f(p, "uLimiar", d.limiar[0], d.limiar[1], d.limiar[2]);
                                               SetUniform1f(p, "uInvRealce", d.invRealce);
                                               SetUniform2f(p, "uInvMeio", d.invMeio[0], d.invMeio[1]);
                                               SetUniform1f(p, "uInvSombra", d.invSombra);
                                               SetUniform3f(p, "uSombraR", d.sombra[0][0], d.sombra[0][1], d.sombra[0][2]);
                                               SetUniform3f(p, "uSombraG", d.sombra[1][0], d.sombra[1][1], d.sombra[1][2]);
                                               SetUniform3f(p, "uSombraB", d.sombra[2][0], d.sombra[2][1], d.sombra[2][2]);
                                               SetUniform3f(p, "uMeioR", d.meio[0][0], d.meio[0][1], d.meio[0][2]);
                                               SetUniform3f(p, "uMeioG", d.meio[1][0], d.meio[1][1], d.meio[1][2]);
                                               SetUniform3f(p, "uMeioB", d.meio[2][0], d.meio[2][1], d.meio[2][2]);
                                               SetUniform3f(p, "uRealceR", d.realce[0][0], d.realce[0][1], d.realce[0][2]);
                                               SetUniform3f(p, "uRealceG", d.realce[1][0], d.realce[1][1], d.realce[1][2]);
                                               SetUniform3f(p, "uRealceB", d.realce[2][0], d.realce[2][1], d.realce[2][2]);
                                               SetUniform1f(p, "uGanho", d.ganho);
                                           });
        outOk = (r != nullptr);
        return r;
    }
    if (code == "chab") {
        const auto c = mblooks::CalcChromaticAberration(params);
        MbLooksTex* r = RunMbLooksFragPass(st, "chab.frag", w, h, {{"uEntrada", inBuf->tex}},
                                           [&](GLuint p, int&) { SetUniform3f(p, "uEscala", c.escala[0], c.escala[1], c.escala[2]); });
        outOk = (r != nullptr);
        return r;
    }
    if (code == "duto") {
        const auto d = mblooks::CalcDuotone(params);
        MbLooksTex* r = RunMbLooksFragPass(st, "duto.frag", w, h, {{"uEntrada", inBuf->tex}},
                                           [&](GLuint p, int&) {
                                               SetUniform3f(p, "uCorA", d.corA[0], d.corA[1], d.corA[2]);
                                               SetUniform1f(p, "uForcaA", d.forcaA);
                                               SetUniform3f(p, "uCorB", d.corB[0], d.corB[1], d.corB[2]);
                                               SetUniform1f(p, "uForcaB", d.forcaB);
                                               SetUniform1f(p, "uLo", d.lo);
                                               SetUniform1f(p, "uHi", d.hi);
                                           });
        outOk = (r != nullptr);
        return r;
    }
    if (code == "lggn") {
        const auto l = mblooks::CalcLiftGammaGain(params);
        MbLooksTex* r = RunMbLooksFragPass(st, "lggn.frag", w, h, {{"uEntrada", inBuf->tex}},
                                           [&](GLuint p, int&) {
                                               SetUniform4f(p, "uF", l.f[0], l.f[1], l.f[2], l.f[3]);
                                               SetUniform3f(p, "uA", l.a[0], l.a[1], l.a[2]);
                                               SetUniform3f(p, "uInvG", l.invG[0], l.invG[1], l.invG[2]);
                                               SetUniform3f(p, "uGain", l.gain[0], l.gain[1], l.gain[2]);
                                               SetUniform3f(p, "uM1", l.m1[0], l.m1[1], l.m1[2]);
                                           });
        outOk = (r != nullptr);
        return r;
    }
    if (code == "lnsd") {
        const auto d = mblooks::CalcLensDistortion(params, w, h, 1.0);
        MbLooksTex* r = RunMbLooksFragPass(st, "lnsd.frag", w, h, {{"uEntrada", inBuf->tex}},
                                           [&](GLuint p, int&) {
                                               SetUniform1f(p, "uK", d.k);
                                               SetUniform2f(p, "uCentro", d.centro[0], d.centro[1]);
                                               SetUniform2f(p, "uS", d.s[0], d.s[1]);
                                               SetUniform2f(p, "uInvS", d.invS[0], d.invS[1]);
                                               SetUniform1f(p, "uEscala", d.escala);
                                               SetUniform1f(p, "uFlatten", d.flatten);
                                               SetUniform1f(p, "uInv", d.inv);
                                               SetUniform1i(p, "uNeg", d.neg ? 1 : 0);
                                           });
        outOk = (r != nullptr);
        return r;
    }
    if (code == "lenv") {
        const auto v = mblooks::CalcLensVignette(params, w, h, 1.0);
        MbLooksTex* r = RunMbLooksFragPass(st, "lenv.frag", w, h, {{"uEntrada", inBuf->tex}},
                                           [&](GLuint p, int&) {
                                               SetUniform2f(p, "uCentro", v.centro[0], v.centro[1]);
                                               SetUniform1f(p, "uAspecto", v.aspecto);
                                               SetUniform1f(p, "uInvRaio", v.invRaio);
                                               SetUniform1f(p, "uExpoente", v.expoente);
                                               SetUniform1f(p, "uAltas", v.altas);
                                               SetUniform1f(p, "uQuantidade", v.quantidade);
                                           });
        outOk = (r != nullptr);
        return r;
    }
    if (code == "vign") {
        const auto v = mblooks::CalcVignette(params, w, h, 1.0);
        MbLooksTex* r = RunMbLooksFragPass(st, "vign.frag", w, h, {{"uEntrada", inBuf->tex}},
                                           [&](GLuint p, int&) {
                                               SetUniform2f(p, "uCentro", v.centro[0], v.centro[1]);
                                               SetUniform1f(p, "uAspecto", v.aspecto);
                                               SetUniform1f(p, "uInvRaio", v.invRaio);
                                               SetUniform1f(p, "uInvSpread", v.invSpread);
                                               SetUniform4f(p, "uCurva", v.curva[0], v.curva[1], v.curva[2], v.curva[3]);
                                               SetUniform1f(p, "uK", v.k);
                                               SetUniform3f(p, "uCor", v.cor[0], v.cor[1], v.cor[2]);
                                               SetUniform1f(p, "uForca", v.forca);
                                               SetUniform1f(p, "uE", v.e);
                                           });
        outOk = (r != nullptr);
        return r;
    }
    if (code == "grad" || code == "grex") {
        const auto g = (code == "grad") ? mblooks::CalcGradient(params, w, h, 1.0)
                                        : mblooks::CalcGradExposure(params, w, h, 1.0);
        const std::string shader = (code == "grad") ? "grad.frag" : "grex.frag";
        MbLooksTex* r = RunMbLooksFragPass(st, shader, w, h, {{"uEntrada", inBuf->tex}},
                                           [&](GLuint p, int&) {
                                               SetUniform2f(p, "uInicio", g.sx, g.sy);
                                               SetUniform2f(p, "uDirecao", g.dx, g.dy);
                                               SetUniform1f(p, "uPar", g.par);
                                               SetUniform1f(p, "uInvL", g.invL);
                                               SetUniform4f(p, "uCurva", g.curva[0], g.curva[1], g.curva[2], g.curva[3]);
                                               SetUniform1f(p, "uK", g.k);
                                               SetUniform3f(p, "uCor", g.cor[0], g.cor[1], g.cor[2]);
                                               SetUniform1f(p, "uForca", g.forca);
                                               if (code == "grad") SetUniform1f(p, "uE", g.e);
                                           });
        outOk = (r != nullptr);
        return r;
    }
    if (code == "spex") {
        const auto s = mblooks::CalcSpotExposure(params, w, h, 1.0);
        MbLooksTex* r = RunMbLooksFragPass(st, "spex.frag", w, h, {{"uEntrada", inBuf->tex}},
                                           [&](GLuint p, int&) {
                                               SetUniform2f(p, "uCentro", s.cx, s.cy);
                                               SetUniform1f(p, "uAspecto", s.aspecto);
                                               SetUniform1f(p, "uInvRaio", s.invRaio);
                                               SetUniform1f(p, "uInvSpread", s.invSpread);
                                               SetUniform4f(p, "uCurva", s.curva[0], s.curva[1], s.curva[2], s.curva[3]);
                                               SetUniform1f(p, "uK", s.k);
                                               SetUniform3f(p, "uTint", s.tint[0], s.tint[1], s.tint[2]);
                                               SetUniform1i(p, "uInverte", s.inverte ? 1 : 0);
                                           });
        outOk = (r != nullptr);
        return r;
    }
    if (code == "logc") {
        const auto s = mblooks::CalcSCurve(params);
        MbLooksTex* r = RunMbLooksFragPass(st, "logc.frag", w, h, {{"uEntrada", inBuf->tex}},
                                           [&](GLuint p, int&) {
                                               SetUniform1f(p, "uE", s.e);
                                               SetUniform1f(p, "uS", s.s);
                                               SetUniform1f(p, "uLo", s.lo);
                                               SetUniform1f(p, "uK", s.k);
                                               SetUniform1f(p, "uG", s.g);
                                               SetUniform1f(p, "uInvS", s.invS);
                                               SetUniform1f(p, "uInvUmMenosS", s.invUmMenosS);
                                               SetUniform1f(p, "uMistura", s.mistura);
                                               SetUniform1i(p, "uLog", s.logMode ? 1 : 0);
                                           });
        outOk = (r != nullptr);
        return r;
    }
    if (code == "rhsl") {
        const auto hRes = mblooks::CalcHslColors(params);
        if (hRes.vazia()) {
            outOk = true;
            return nullptr;
        }
        const GLuint hslTex = UpdateMbLooks2DTex(st.mblooks.rhslTex, 1024, 1, hRes.tabela);
        if (hslTex == 0) return nullptr;
        MbLooksTex* r = RunMbLooksFragPass(st, "rhsl.frag", w, h, {{"uEntrada", inBuf->tex}, {"uHsl", hslTex}},
                                           [&](GLuint p, int&) {
                                               SetUniform1i(p, "uMatiz", hRes.matiz ? 1 : 0);
                                               SetUniform1i(p, "uSaturacao", hRes.saturacao ? 1 : 0);
                                               SetUniform1i(p, "uLuminancia", hRes.luminancia ? 1 : 0);
                                           });
        outOk = (r != nullptr);
        return r;
    }
    if (code == "crv2") {
        const auto cRes = mblooks::CalcCurves(params);
        const GLuint crvTex = UpdateMbLooks2DTex(st.mblooks.crv2Tex, 1024, 1, cRes.tabela);
        if (crvTex == 0) return nullptr;
        MbLooksTex* r = RunMbLooksFragPass(st, "crv2.frag", w, h, {{"uEntrada", inBuf->tex}, {"uCurva", crvTex}},
                                           [&](GLuint p, int&) {
                                               SetUniform3f(p, "uFim", cRes.fim[0], cRes.fim[1], cRes.fim[2]);
                                               SetUniform3f(p, "uIncl", cRes.incl[0], cRes.incl[1], cRes.incl[2]);
                                           });
        outOk = (r != nullptr);
        return r;
    }
    if (code == "4way") {
        const auto fw = mblooks::CalcFourWay(params);
        if (st.mblooks.fwayFaixasTex.tex == 0 ||
            st.mblooks.cached4WayMid != fw.midpoint ||
            st.mblooks.cached4WayWidth != fw.width) {
            const auto faixas = mblooks::BuildFourWayFaixas(fw.midpoint, fw.width);
            if (UpdateMbLooks2DTex(st.mblooks.fwayFaixasTex, 1024, 4, faixas) == 0) return nullptr;
            st.mblooks.cached4WayMid = fw.midpoint;
            st.mblooks.cached4WayWidth = fw.width;
        }
        MbLooksTex* r = RunMbLooksFragPass(st, "fway.frag", w, h,
                                           {{"uEntrada", inBuf->tex}, {"uFaixas", st.mblooks.fwayFaixasTex.tex}},
                                           [&](GLuint p, int&) {
                                               SetUniform3f(p, "uAlta", fw.alta[0], fw.alta[1], fw.alta[2]);
                                               SetUniform3f(p, "uMeio", fw.meio[0], fw.meio[1], fw.meio[2]);
                                               SetUniform3f(p, "uSombra", fw.sombra[0], fw.sombra[1], fw.sombra[2]);
                                               SetUniform3f(p, "uSats", fw.sats[0], fw.sats[1], fw.sats[2]);
                                               SetUniform1f(p, "uExposicao", fw.exposicao);
                                               SetUniform1f(p, "uContraste", fw.contraste);
                                               SetUniform1f(p, "uForca", fw.forca);
                                           });
        outOk = (r != nullptr);
        return r;
    }
    if (code == "csta") {
        const auto cs = mblooks::CalcColorista(params);
        const GLuint hslTex = UpdateMbLooks2DTex(st.mblooks.cstaHslTex, 1024, 1, cs.hsl.tabela);
        const GLuint curvaCTex = UpdateMbLooks2DTex(st.mblooks.cstaCurvaCTex, 1024, 1, cs.curvaC);
        const GLuint curvasTex = UpdateMbLooks2DTex(st.mblooks.cstaCurvasTex, 1024, 1, cs.curvas);
        const int nSatEq = std::max(1, static_cast<int>(cs.satEqT.size() / 4));
        const GLuint satEqTex = UpdateMbLooks2DTex(st.mblooks.cstaSatEqTex, nSatEq, 1, cs.satEqT);
        const GLuint potTex = GetMbLooksPotenciaTex(st.mblooks);
        if (!hslTex || !curvaCTex || !curvasTex || !satEqTex || !potTex) return nullptr;
        MbLooksTex* r = RunMbLooksFragPass(
            st, "csta.frag", w, h,
            {{"uEntrada", inBuf->tex},
             {"uHsl", hslTex},
             {"uCurvaC", curvaCTex},
             {"uCurvas", curvasTex},
             {"uSatEqT", satEqTex},
             {"uPotencia", potTex}},
            [&](GLuint p, int&) {
                SetUniform1i(p, "uRodas", cs.rodas ? 1 : 0);
                SetUniform1f(p, "uLggForca", cs.lggForca);
                SetUniform1f(p, "uLggGanho", cs.lggGanho);
                SetUniform3f(p, "uLggA", cs.lggA[0], cs.lggA[1], cs.lggA[2]);
                SetUniform3f(p, "uLggGain", cs.lggGain[0], cs.lggGain[1], cs.lggGain[2]);
                SetUniform3f(p, "uLggGama", cs.lggGama[0], cs.lggGama[1], cs.lggGama[2]);
                SetUniform3f(p, "uLggM1", cs.lggM1[0], cs.lggM1[1], cs.lggM1[2]);
                SetUniform3f(p, "uLggInvG", cs.lggInvG[0], cs.lggInvG[1], cs.lggInvG[2]);
                SetUniform3f(p, "uLggK", cs.lggK[0], cs.lggK[1], cs.lggK[2]);
                SetUniform3f(p, "uLggR8", cs.lggR8[0], cs.lggR8[1], cs.lggR8[2]);
                SetUniform3f(p, "uLggR9", cs.lggR9[0], cs.lggR9[1], cs.lggR9[2]);
                SetUniform1i(p, "uExpo", cs.expo ? 1 : 0);
                SetUniform1f(p, "uExpoGanho", cs.expoGanho);
                SetUniform1i(p, "uTT", cs.tt ? 1 : 0);
                SetUniform4f(p, "uTT0", cs.tt0[0], cs.tt0[1], cs.tt0[2], cs.tt0[3]);
                SetUniform4f(p, "uTT1", cs.tt1[0], cs.tt1[1], cs.tt1[2], cs.tt1[3]);
                SetUniform4f(p, "uTT2", cs.tt2[0], cs.tt2[1], cs.tt2[2], cs.tt2[3]);
                SetUniform1i(p, "uMatiz", cs.hsl.matiz ? 1 : 0);
                SetUniform1i(p, "uSaturacao", cs.hsl.saturacao ? 1 : 0);
                SetUniform1i(p, "uLuminancia", cs.hsl.luminancia ? 1 : 0);
                SetUniform1i(p, "uRot", cs.rot ? 1 : 0);
                SetUniform1f(p, "uRotV", cs.rotV);
                SetUniform1i(p, "uSat", cs.sat ? 1 : 0);
                SetUniform1f(p, "uSatV", cs.satV);
                SetUniform1i(p, "uCont", cs.cont ? 1 : 0);
                SetUniform3f(p, "uContFim", cs.contFim[0], cs.contFim[1], cs.contFim[2]);
                SetUniform3f(p, "uContIncl", cs.contIncl[0], cs.contIncl[1], cs.contIncl[2]);
                SetUniform1i(p, "uCurvasOn", cs.curvasOn ? 1 : 0);
                SetUniform3f(p, "uCurvasFim", cs.curvasFim[0], cs.curvasFim[1], cs.curvasFim[2]);
                SetUniform1f(p, "uCurvasIncl", cs.curvasIncl);
                SetUniform1i(p, "uSatEq", cs.satEq ? 1 : 0);
                SetUniform1i(p, "uMistura", cs.mistura ? 1 : 0);
                SetUniform1f(p, "uMisturaS", cs.misturaS);
            });
        outOk = (r != nullptr);
        return r;
    }
    if (code == "mjo2") {
        const auto m = mblooks::CalcMojo2(params, w, h);
        const GLuint curvasTex = UpdateMbLooks2DTex(st.mblooks.mjo2CurvasTex, 1024, 5, m.curvas);
        if (!curvasTex) return nullptr;
        MbLooksTex* r = RunMbLooksFragPass(
            st, "mjo2.frag", w, h, {{"uEntrada", inBuf->tex}, {"uCurvas", curvasTex}},
            [&](GLuint p, int&) {
                SetUniform3f(p, "uExpoFim", m.expoFim[0], m.expoFim[1], m.expoFim[2]);
                SetUniform3f(p, "uExpoIncl", m.expoIncl[0], m.expoIncl[1], m.expoIncl[2]);
                SetUniform3f(p, "uVinheta", m.vinheta[0], m.vinheta[1], m.vinheta[2]);
                SetUniform1f(p, "uP8", m.p8);
                SetUniform1f(p, "uP9", m.p9);
                SetUniform3f(p, "uTomSombra", m.tomSombra[0], m.tomSombra[1], m.tomSombra[2]);
                SetUniform3f(p, "uTomLuz", m.tomLuz[0], m.tomLuz[1], m.tomLuz[2]);
                SetUniform1f(p, "uSaturacao", m.saturacao);
                SetUniform3f(p, "uAzul", m.azul[0], m.azul[1], m.azul[2]);
                SetUniform4f(p, "uPele", m.pele[0], m.pele[1], m.pele[2], m.pele[3]);
                SetUniform3f(p, "uContFim", m.contFim[0], m.contFim[1], m.contFim[2]);
                SetUniform3f(p, "uContIncl", m.contIncl[0], m.contIncl[1], m.contIncl[2]);
                SetUniform1f(p, "uCor", m.cor);
                SetUniform2f(p, "uSaida", m.saida[0], m.saida[1]);
                SetUniform1f(p, "uForca", m.forca);
            });
        outOk = (r != nullptr);
        return r;
    }
    if (code == "filn") {
        const auto fn = mblooks::CalcFilmNegative(params, frameIndex);
        const std::string lutKey = std::string("filn:") + mblooks::kEmulsoes[fn.emulsao].arquivo;
        const auto lut = GetOrLoadMbLooksLut3D(st.mblooks, lutKey);
        if (lut.tex == 0) return nullptr;
        MbLooksTex* r = RunMbLooksFragPass(
            st, "filn.frag", w, h, {{"uEntrada", inBuf->tex}},
            [&](GLuint p, int& unit) {
                glActiveTexture(GL_TEXTURE0 + static_cast<GLenum>(unit));
                glBindTexture(GL_TEXTURE_3D, lut.tex);
                SetUniform1i(p, "uLut", unit);
                ++unit;
                SetUniform1f(p, "uE", fn.e);
                SetUniform1f(p, "uK", fn.k);
                SetUniform1f(p, "uS", fn.s);
                SetUniform3f(p, "uLo", fn.lo[0], fn.lo[1], fn.lo[2]);
                SetUniform3f(p, "uHi", fn.hi[0], fn.hi[1], fn.hi[2]);
                SetUniform3f(p, "uGama", fn.gama[0], fn.gama[1], fn.gama[2]);
                SetUniform3f(p, "uGrao", fn.grao[0], fn.grao[1], fn.grao[2]);
                SetUniform1i(p, "uModo", fn.modo);
                SetUniform1i(p, "uSemente", fn.semente);
                SetUniform1f(p, "uForca", fn.forca);
            });
        outOk = (r != nullptr);
        return r;
    }
    if (code == "filp") {
        const auto fp = mblooks::CalcFilmPrint(params, frameIndex);
        const GLuint lutTex = (fp.emulsao >= 0)
            ? GetOrLoadMbLooksLut3D(st.mblooks, std::string("filp:") + mblooks::kEmulsoesDeCopia[fp.emulsao].arquivo).tex
            : st.lutFallback3DTex;
        if (lutTex == 0) return nullptr;
        MbLooksTex* r = RunMbLooksFragPass(
            st, "filp.frag", w, h, {{"uEntrada", inBuf->tex}},
            [&](GLuint p, int& unit) {
                glActiveTexture(GL_TEXTURE0 + static_cast<GLenum>(unit));
                glBindTexture(GL_TEXTURE_3D, lutTex);
                SetUniform1i(p, "uLut", unit);
                ++unit;
                SetUniform1i(p, "uComLut", fp.comLut ? 1 : 0);
                SetUniform1i(p, "uPele", fp.pele);
                SetUniform1f(p, "uC0", fp.c0);
                SetUniform1f(p, "uC1", fp.c1);
                SetUniform1f(p, "uE", fp.e);
                SetUniform1f(p, "uK", fp.k);
                SetUniform1f(p, "uS", fp.s);
                SetUniform1f(p, "uV", fp.v);
                SetUniform3f(p, "uLo", fp.lo[0], fp.lo[1], fp.lo[2]);
                SetUniform3f(p, "uHi", fp.hi[0], fp.hi[1], fp.hi[2]);
                SetUniform3f(p, "uM", fp.m[0], fp.m[1], fp.m[2]);
                SetUniform3f(p, "uO", fp.o[0], fp.o[1], fp.o[2]);
                SetUniform3f(p, "uGama", fp.gama[0], fp.gama[1], fp.gama[2]);
                SetUniform3f(p, "uGrao", fp.grao[0], fp.grao[1], fp.grao[2]);
                SetUniform1i(p, "uModo", fp.modo);
                SetUniform1i(p, "uSemente", fp.semente);
                SetUniform1f(p, "uForca", fp.forca);
            });
        outOk = (r != nullptr);
        return r;
    }
    if (code == "lutc") {
        const std::string lutPath = FindMbLooksLutPath(*item.def, *item.layerEffect);
        if (lutPath.empty()) {
            outOk = true;
            return nullptr;
        }
        const auto lut = GetOrLoadMbLooksLut3D(st.mblooks, lutPath);
        if (lut.tex == 0 || lut.size < 2) {
            outOk = true;
            return nullptr;
        }
        const float nF = static_cast<float>(lut.size);
        const float escala = (nF - 1.0f) / nF;
        const float desloc = 1.0f / (2.0f * nF);
        const float s = pAt(1, 100.0f) * 0.01f;
        MbLooksTex* r = RunMbLooksFragPass(
            st, "lutc.frag", w, h, {{"uEntrada", inBuf->tex}},
            [&](GLuint p, int& unit) {
                glActiveTexture(GL_TEXTURE0 + static_cast<GLenum>(unit));
                glBindTexture(GL_TEXTURE_3D, lut.tex);
                SetUniform1i(p, "uLut", unit);
                ++unit;
                SetUniform1i(p, "uN", lut.size);
                SetUniform1f(p, "uEscala", escala);
                SetUniform1f(p, "uDesloc", desloc);
                SetUniform1f(p, "uS", s);
            });
        outOk = (r != nullptr);
        return r;
    }
    if (code == "tele") {
        const float sig = mblooks::TamanhoDoBlur(pAt(0, mblooks::kPadroesTelecine[0]) * 0.01f) * static_cast<float>(w);
        const float uK = static_cast<float>(1.0 - static_cast<double>(pAt(1, mblooks::kPadroesTelecine[1])) * 0.01);
        const float uE = static_cast<float>(std::pow(2.0, static_cast<double>(pAt(2, mblooks::kPadroesTelecine[2]))));
        MbLooksTex* blur = RunMbLooksGaussBlur(st, inBuf->tex, w, h, sig, 4, false);
        if (!blur) return nullptr;
        MbLooksTex* r = RunMbLooksFragPass(st, "tele.frag", w, h,
                                           {{"uEntrada", inBuf->tex}, {"uBorrado", blur->tex}},
                                           [&](GLuint p, int&) {
                                               SetUniform1f(p, "uK", uK);
                                               SetUniform1f(p, "uE", uE);
                                           });
        ReleaseMbLooksTex(blur);
        outOk = (r != nullptr);
        return r;
    }
    if (code == "shad") {
        const float sh = static_cast<float>(std::pow(2.0, static_cast<double>(pAt(0, 0.0f))));
        const float hl = static_cast<float>(std::pow(2.0, static_cast<double>(pAt(1, 0.0f))));
        MbLooksTex* bordas = RunMbLooksFragPass(st, "shadbordas.frag", w, h, {{"uEntrada", inBuf->tex}}, [](GLuint, int&) {});
        if (!bordas) return nullptr;
        MbLooksTex* borrao = RunMbLooksFragPass(st, "shadborrao.frag", w, h, {{"uEntrada", bordas->tex}}, [](GLuint, int&) {});
        ReleaseMbLooksTex(bordas);
        if (!borrao) return nullptr;
        MbLooksTex* bil = RunMbLooksFragPass(st, "shadbilateral.frag", w, h,
                                             {{"uEntrada", inBuf->tex}, {"uBordas", borrao->tex}}, [](GLuint, int&) {});
        if (!bil) {
            ReleaseMbLooksTex(borrao);
            return nullptr;
        }
        MbLooksTex* r = RunMbLooksFragPass(st, "shad.frag", w, h,
                                           {{"uEntrada", inBuf->tex}, {"uBil", bil->tex}, {"uBordas", borrao->tex}},
                                           [&](GLuint p, int&) {
                                               SetUniform1f(p, "uSombras", sh);
                                               SetUniform1f(p, "uRealces", hl);
                                           });
        ReleaseMbLooksTex(bil);
        ReleaseMbLooksTex(borrao);
        outOk = (r != nullptr);
        return r;
    }
    if (code == "diff") {
        const auto d = mblooks::CalcDiffusion(params, w);
        MbLooksTex* potSrc = nullptr;
        if (d.hasPow) {
            potSrc = RunMbLooksFragPass(st, "diffpot.frag", w, h, {{"uEntrada", inBuf->tex}},
                                        [&](GLuint p, int&) { SetUniform1f(p, "uK", d.biasPow); });
            if (!potSrc) return nullptr;
        }
        MbLooksTex* blur = RunMbLooksGaussBlur(st, potSrc ? potSrc->tex : inBuf->tex, w, h, d.sigma, 4, false);
        if (!blur) {
            ReleaseMbLooksTex(potSrc);
            return nullptr;
        }
        MbLooksTex* r = RunMbLooksFragPass(st, "diff.frag", w, h,
                                           {{"uEntrada", inBuf->tex}, {"uBorrado", blur->tex}},
                                           [&](GLuint p, int&) {
                                               SetUniform1f(p, "uA", d.a);
                                               SetUniform1f(p, "uHl", d.hl);
                                               SetUniform1f(p, "uC", d.c);
                                               SetUniform1f(p, "uD", d.d);
                                               SetUniform1f(p, "uE", d.invBiasPow);
                                               SetUniform3f(p, "uTint", d.tint[0], d.tint[1], d.tint[2]);
                                           });
        ReleaseMbLooksTex(blur);
        ReleaseMbLooksTex(potSrc);
        outOk = (r != nullptr);
        return r;
    }
    if (code == "odif") {
        const auto od = mblooks::CalcOpticalDiffusion(params, w);
        MbLooksTex* hl = RunMbLooksFragPass(st, "realces.frag", w, h, {{"uEntrada", inBuf->tex}},
                                            [&](GLuint p, int&) {
                                                SetUniform1f(p, "uLo", od.lo);
                                                SetUniform1f(p, "uHi", od.hi);
                                                SetUniform1f(p, "uC", od.c);
                                            });
        if (!hl) return nullptr;
        MbLooksTex* acc = nullptr;
        for (size_t i = 0; i < od.sigmas.size(); ++i) {
            const float sig = od.sigmas[i];
            MbLooksTex* blur = (sig > 0.0f) ? RunMbLooksGaussBlur(st, hl->tex, w, h, sig, 4, false) : nullptr;
            if (sig > 0.0f && !blur) {
                ReleaseMbLooksTex(acc);
                ReleaseMbLooksTex(hl);
                return nullptr;
            }
            const GLuint layerTex = blur ? blur->tex : hl->tex;
            const bool isFirst = (acc == nullptr);
            MbLooksTex* baseTex = acc ? acc : hl;
            MbLooksTex* nextAcc = RunMbLooksFragPass(st, "camada.frag", w, h,
                                                     {{"uEntrada", baseTex->tex}, {"uCamada", layerTex}},
                                                     [&](GLuint p, int&) {
                                                         SetUniform1f(p, "uPeso", od.pesos[i]);
                                                         SetUniform1i(p, "uPrimeira", isFirst ? 1 : 0);
                                                     });
            ReleaseMbLooksTex(blur);
            ReleaseMbLooksTex(acc);
            if (!nextAcc) {
                ReleaseMbLooksTex(hl);
                return nullptr;
            }
            acc = nextAcc;
        }
        ReleaseMbLooksTex(hl);
        if (!acc) return nullptr;
        MbLooksTex* r = RunMbLooksFragPass(st, "difusao.frag", w, h,
                                           {{"uEntrada", inBuf->tex}, {"uAcumulador", acc->tex}},
                                           [&](GLuint p, int&) { SetUniform1f(p, "uGanho", od.ganho); });
        ReleaseMbLooksTex(acc);
        outOk = (r != nullptr);
        return r;
    }
    if (code == "hala") {
        const auto hala = mblooks::CalcHalation(params, w);
        if (!hala.active) {
            outOk = true;
            return nullptr;
        }
        MbLooksTex* hl = RunMbLooksFragPass(st, "realces.frag", w, h, {{"uEntrada", inBuf->tex}},
                                            [&](GLuint p, int&) {
                                                SetUniform1f(p, "uLo", hala.lo);
                                                SetUniform1f(p, "uHi", hala.hi);
                                                SetUniform1f(p, "uC", hala.c);
                                            });
        if (!hl) return nullptr;

        MbLooksTex* accCor = nullptr;
        MbLooksTex* accAlfa = nullptr;
        for (const auto& layer : hala.camadas) {
            MbLooksTex* blurCor = layer.hasBlur
                ? RunMbLooksPerChannelBlur(st, hl->tex, w, h, layer.sigmaV, layer.sigmaH, false)
                : hl;
            MbLooksTex* blurAlfa = layer.hasBlur
                ? RunMbLooksPerChannelBlur(st, hl->tex, w, h, layer.sigmaV, layer.sigmaH, true)
                : hl;
            if (!blurCor || !blurAlfa) {
                if (layer.hasBlur) {
                    ReleaseMbLooksTex(blurCor);
                    ReleaseMbLooksTex(blurAlfa);
                }
                ReleaseMbLooksTex(accCor);
                ReleaseMbLooksTex(accAlfa);
                ReleaseMbLooksTex(hl);
                return nullptr;
            }

            const bool isFirstCor = (accCor == nullptr);
            MbLooksTex* baseCor = accCor ? accCor : inBuf;
            MbLooksTex* nextCor = RunMbLooksFragPass(
                st, "halacamada.frag", w, h,
                {{"uEntrada", baseCor->tex}, {"uCamada", blurCor->tex}, {"uAlfa", blurAlfa->tex}},
                [&](GLuint p, int&) {
                    SetUniform1i(p, "uSemBlur", layer.hasBlur ? 0 : 1);
                    SetUniform1i(p, "uSoAlfa", 0);
                    SetUniform1i(p, "uPrimeira", isFirstCor ? 1 : 0);
                    SetUniform1f(p, "uPeso", layer.peso);
                    SetUniform3f(p, "uEscalaX", layer.escalaX[0], layer.escalaX[1], layer.escalaX[2]);
                    SetUniform3f(p, "uEscalaY", layer.escalaY[0], layer.escalaY[1], layer.escalaY[2]);
                });

            const bool isFirstAlfa = (accAlfa == nullptr);
            MbLooksTex* baseAlfa = accAlfa ? accAlfa : inBuf;
            MbLooksTex* nextAlfa = nextCor ? RunMbLooksFragPass(
                st, "halacamada.frag", w, h,
                {{"uEntrada", baseAlfa->tex}, {"uCamada", blurCor->tex}, {"uAlfa", blurAlfa->tex}},
                [&](GLuint p, int&) {
                    SetUniform1i(p, "uSemBlur", layer.hasBlur ? 0 : 1);
                    SetUniform1i(p, "uSoAlfa", 1);
                    SetUniform1i(p, "uPrimeira", isFirstAlfa ? 1 : 0);
                    SetUniform1f(p, "uPeso", layer.peso);
                    SetUniform3f(p, "uEscalaX", layer.escalaX[0], layer.escalaX[1], layer.escalaX[2]);
                    SetUniform3f(p, "uEscalaY", layer.escalaY[0], layer.escalaY[1], layer.escalaY[2]);
                }) : nullptr;

            if (layer.hasBlur) {
                ReleaseMbLooksTex(blurCor);
                ReleaseMbLooksTex(blurAlfa);
            }
            ReleaseMbLooksTex(accCor);
            ReleaseMbLooksTex(accAlfa);
            if (!nextCor || !nextAlfa) {
                ReleaseMbLooksTex(nextCor);
                ReleaseMbLooksTex(nextAlfa);
                ReleaseMbLooksTex(hl);
                return nullptr;
            }
            accCor = nextCor;
            accAlfa = nextAlfa;
        }
        ReleaseMbLooksTex(hl);
        if (!accCor || !accAlfa) {
            ReleaseMbLooksTex(accCor);
            ReleaseMbLooksTex(accAlfa);
            return nullptr;
        }
        MbLooksTex* r = RunMbLooksFragPass(
            st, "hala.frag", w, h,
            {{"uEntrada", inBuf->tex}, {"uHalo", accCor->tex}, {"uAlfa", accAlfa->tex}},
            [&](GLuint p, int&) {
                SetUniform3f(p, "uT", hala.t[0], hala.t[1], hala.t[2]);
            });
        ReleaseMbLooksTex(accCor);
        ReleaseMbLooksTex(accAlfa);
        outOk = (r != nullptr);
        return r;
    }
    if (code == "edgs") {
        const auto steps = mblooks::CalcEdgeSoftness(params, w, h, 1.0);
        if (steps.empty()) {
            outOk = true;
            return nullptr;
        }
        MbLooksTex* acc = nullptr;
        for (const auto& ep : steps) {
            MbLooksTex* blur = RunMbLooksGaussBlur(st, inBuf->tex, w, h, ep.blurSigma, 4, false);
            if (!blur) {
                ReleaseMbLooksTex(acc);
                return nullptr;
            }
            MbLooksTex* curAcc = acc ? acc : inBuf;
            GLuint u0Tex = ep.inverte ? curAcc->tex : blur->tex;
            GLuint u1Tex = ep.inverte ? blur->tex : curAcc->tex;
            MbLooksTex* next = RunMbLooksFragPass(st, "elipse.frag", w, h,
                                                  {{"uU0", u0Tex}, {"uU1", u1Tex}},
                                                  [&](GLuint p, int&) {
                                                      SetUniform3f(p, "uColunaU", ep.colU[0], ep.colU[1], ep.colU[2]);
                                                      SetUniform3f(p, "uColunaV", ep.colV[0], ep.colV[1], ep.colV[2]);
                                                      SetUniform1f(p, "uInternoX", ep.interno[0]);
                                                      SetUniform1f(p, "uInternoY", ep.interno[1]);
                                                      SetUniform1i(p, "uInverte", ep.inverte ? 1 : 0);
                                                  });
            ReleaseMbLooksTex(blur);
            ReleaseMbLooksTex(acc);
            if (!next) return nullptr;
            acc = next;
        }
        outOk = true;
        return acc;
    }
    if (code == "haze") {
        const auto hz = mblooks::CalcHaze(params, w, h, 1.0);
        MbLooksTex* lado = RunMbLooksFragPass(st, "hazelado.frag", w, h, {{"uEntrada", inBuf->tex}},
                                              [&](GLuint p, int&) {
                                                  SetUniform1f(p, "uFim", hz.fim);
                                                  SetUniform1f(p, "uInvB", hz.invB);
                                                  SetUniform1f(p, "uB", hz.b);
                                                  SetUniform1f(p, "uK", hz.k);
                                              });
        if (!lado) return nullptr;
        MbLooksTex* suave = RunMbLooksGaussBlur(st, lado->tex, w, h, hz.sigmaSuave, 4, false);
        ReleaseMbLooksTex(lado);
        if (!suave) return nullptr;
        MbLooksTex* alc = RunMbLooksGaussBlur(st, suave->tex, w, h, hz.sigmaAlcance, 4, true);
        ReleaseMbLooksTex(suave);
        if (!alc) return nullptr;
        MbLooksTex* caixa = RunMbLooksFragPass(st, "hazecaixa.frag", w, h, {{"uEntrada", alc->tex}},
                                               [&](GLuint p, int&) {
                                                   SetUniform3f(p, "uColunaU", hz.colU[0], hz.colU[1], hz.colU[2]);
                                                   SetUniform3f(p, "uColunaV", hz.colV[0], hz.colV[1], hz.colV[2]);
                                                   SetUniform2f(p, "uInterno", hz.interno[0], hz.interno[1]);
                                                   SetUniform2f(p, "uEscala", hz.escala[0], hz.escala[1]);
                                               });
        ReleaseMbLooksTex(alc);
        if (!caixa) return nullptr;
        MbLooksTex* r = RunMbLooksFragPass(st, "hazeflare.frag", w, h,
                                           {{"uEntrada", inBuf->tex}, {"uHaze", caixa->tex}},
                                           [&](GLuint p, int&) {
                                               SetUniform1f(p, "uShade", hz.shade);
                                               SetUniform1f(p, "uExpo", hz.expo);
                                               SetUniform1i(p, "uRefl", hz.refl ? 1 : 0);
                                               SetUniform1f(p, "uReflExpo", hz.reflExpo);
                                               SetUniform3f(p, "uTint", hz.tint[0], hz.tint[1], hz.tint[2]);
                                           });
        ReleaseMbLooksTex(caixa);
        outOk = (r != nullptr);
        return r;
    }
    if (code == "pop2") {
        const auto pop = mblooks::CalcPop(params, w);
        if (!pop.active) {
            outOk = true;
            return nullptr;
        }
        if (pop.positivo) {
            MbLooksTex* luz = RunMbLooksFragPass(st, "pop2luz.frag", w, h, {{"uEntrada", inBuf->tex}}, [](GLuint, int&) {});
            if (!luz) return nullptr;
            MbLooksTex* blur = RunMbLooksGaussBlur(st, luz->tex, w, h, pop.sigma, 1, false);
            ReleaseMbLooksTex(luz);
            if (!blur) return nullptr;
            MbLooksTex* r = RunMbLooksFragPass(st, "pop2pos.frag", w, h,
                                               {{"uEntrada", inBuf->tex}, {"uBorrado", blur->tex}},
                                               [&](GLuint p, int&) { SetUniform1f(p, "uK", pop.k); });
            ReleaseMbLooksTex(blur);
            outOk = (r != nullptr);
            return r;
        }
        MbLooksTex* red = RunMbLooksFragPass(st, "pop2reduz.frag", w, h, {{"uEntrada", inBuf->tex}}, [](GLuint, int&) {});
        if (!red) return nullptr;
        GLuint bilProg = GetMbLooksFragProg(st.mblooks, "pop2bilateral.frag");
        MbLooksTex* bil = (bilProg != 0) ? AcquireMbLooksTex(st.mblooks, w, h, GL_RGBA16F) : nullptr;
        if (!bil) {
            ReleaseMbLooksTex(red);
            return nullptr;
        }
        glUseProgram(bilProg);
        BindTexUnit2D(0, red->tex);
        SetUniform1i(bilProg, "uEntrada", 0);
        BindTexUnit2D(1, inBuf->tex);
        SetUniform1i(bilProg, "uOriginal", 1);
        SetUniform2i(bilProg, "uTamanho", w, h);
        SetUniform1i(bilProg, "uDePe", 1);
        SetUniform1i(bilProg, "uRaio", pop.raio);
        SetUniform1f(bilProg, "uKs", pop.ks);
        SetUniform1f(bilProg, "uKr", pop.kr);
        glDisable(GL_BLEND);

        const int64_t side = static_cast<int64_t>(pop.raio) * 2 + 1;
        const int64_t totalWork = static_cast<int64_t>((w + 1) / 2) * static_cast<int64_t>((h + 1) / 2) * side * side;
        const int strips = static_cast<int>(std::clamp<int64_t>((totalWork + 99999999LL) / 100000000LL, 1, std::max(1, h)));
        if (strips == 1) {
            DrawFullscreen(bil->fbo, w, h, st.vao);
        } else {
            const int stepH = (h + strips - 1) / strips;
            glBindFramebuffer(GL_FRAMEBUFFER, bil->fbo);
            glViewport(0, 0, w, h);
            glBindVertexArray(st.vao);
            glEnable(GL_SCISSOR_TEST);
            for (int y = 0; y < h; y += stepH) {
                glScissor(0, y, w, std::min(stepH, h - y));
                glDrawArrays(GL_TRIANGLES, 0, 3);
                glFlush();
            }
            glDisable(GL_SCISSOR_TEST);
        }
        glUseProgram(0);
        UnbindTexUnits(1);
        ReleaseMbLooksTex(red);

        MbLooksTex* amp = RunMbLooksFragPass(st, "pop2amplia.frag", w, h, {{"uEntrada", bil->tex}}, [](GLuint, int&) {});
        ReleaseMbLooksTex(bil);
        if (!amp) return nullptr;
        MbLooksTex* r = RunMbLooksFragPass(st, "pop2neg.frag", w, h,
                                           {{"uEntrada", inBuf->tex}, {"uBil", amp->tex}},
                                           [&](GLuint p, int&) {
                                               SetUniform1f(p, "uK", pop.k);
                                               SetUniform1f(p, "uInclinacao", pop.inclinacao);
                                           });
        ReleaseMbLooksTex(amp);
        outOk = (r != nullptr);
        return r;
    }

    return nullptr;
}

TexBuffer* RunMbLooksBlock(
    GlRunnerState& st,
    const std::vector<const GlXmlChainItem*>& blockItems,
    float strength,
    TexBuffer* entry8Buf,
    int w,
    int h,
    const GlXmlFrameInfo& frame) {
    if (blockItems.empty() || !entry8Buf || w <= 0 || h <= 0) return nullptr;
    const float clampedStrength = std::clamp(strength, 0.0f, 1.0f);
    if (clampedStrength <= 0.0001f) return entry8Buf;

    struct ActiveMbTool {
        const GlXmlChainItem* item = nullptr;
        std::vector<float> params;
    };
    std::vector<ActiveMbTool> activeTools;
    activeTools.reserve(blockItems.size());
    for (const GlXmlChainItem* itemPtr : blockItems) {
        if (!itemPtr || !itemPtr->def || !itemPtr->layerEffect) continue;
        std::vector<float> params = EvaluateEffectFloatParams(*itemPtr->def, *itemPtr->layerEffect, frame.localTimeMs);
        if (IsMbLooksToolNoOp(*itemPtr->def, *itemPtr->layerEffect, params)) continue;
        activeTools.push_back({itemPtr, std::move(params)});
    }
    if (activeTools.empty()) return entry8Buf;

    GLuint entradaProg = GetMbLooksFragProg(st.mblooks, "entrada.frag");
    GLuint converterProg = GetMbLooksFragProg(st.mblooks, "converter.frag");
    GLuint forcaProg = (clampedStrength < 0.9999f) ? GetMbLooksFragProg(st.mblooks, "forca.frag") : 0;
    GLuint saidaProg = GetMbLooksFragProg(st.mblooks, "saida.frag");
    if (!entradaProg || !converterProg || !saidaProg || (clampedStrength < 0.9999f && !forcaProg)) {
        return nullptr;
    }

    MbLooksTex* linearEntry = AcquireMbLooksTex(st.mblooks, w, h, GL_RGBA16F);
    if (!linearEntry) return nullptr;
    if (!RunMbLooksPassToFbo(st, entradaProg, linearEntry->fbo, w, h, {{"uEntrada", entry8Buf->tex}},
                             [&](GLuint p, int&) { SetUniform2i(p, "uOrigem", 0, 0); })) {
        ReleaseMbLooksTex(linearEntry);
        return nullptr;
    }

    MbLooksTex* cur = linearEntry;
    bool inVideo = false;
    const int frameIdx = static_cast<int>(std::lround(frame.localTimeMs * frame.fps / 1000.0f));

    for (const ActiveMbTool& tool : activeTools) {
        const GlXmlChainItem* itemPtr = tool.item;
        const bool wantsVideo = mblooks::IsMbLooksVideoTool(itemPtr->def->looksCode);
        if (inVideo != wantsVideo) {
            MbLooksTex* conv = AcquireMbLooksTex(st.mblooks, w, h, GL_RGBA16F);
            if (!conv || !RunMbLooksPassToFbo(st, converterProg, conv->fbo, w, h, {{"uEntrada", cur->tex}},
                                              [&](GLuint p, int&) { SetUniform1i(p, "uParaVideo", wantsVideo ? 1 : 0); })) {
                ReleaseMbLooksTex(conv);
                if (cur != linearEntry) ReleaseMbLooksTex(cur);
                ReleaseMbLooksTex(linearEntry);
                return nullptr;
            }
            if (cur != linearEntry) ReleaseMbLooksTex(cur);
            cur = conv;
            inVideo = wantsVideo;
        }

        bool toolOk = false;
        MbLooksTex* next = RunMbLooksTool(st, *itemPtr, tool.params, cur, w, h, frameIdx, toolOk);
        if (!toolOk) {
            if (cur != linearEntry) ReleaseMbLooksTex(cur);
            ReleaseMbLooksTex(linearEntry);
            return nullptr;
        }
        if (next != nullptr) {
            if (cur != linearEntry) ReleaseMbLooksTex(cur);
            cur = next;
        }
    }

    if (inVideo) {
        MbLooksTex* conv = AcquireMbLooksTex(st.mblooks, w, h, GL_RGBA16F);
        if (!conv || !RunMbLooksPassToFbo(st, converterProg, conv->fbo, w, h, {{"uEntrada", cur->tex}},
                                          [](GLuint p, int&) { SetUniform1i(p, "uParaVideo", 0); })) {
            ReleaseMbLooksTex(conv);
            if (cur != linearEntry) ReleaseMbLooksTex(cur);
            ReleaseMbLooksTex(linearEntry);
            return nullptr;
        }
        if (cur != linearEntry) ReleaseMbLooksTex(cur);
        cur = conv;
    }

    if (clampedStrength < 0.9999f && cur != linearEntry) {
        MbLooksTex* mixed = AcquireMbLooksTex(st.mblooks, w, h, GL_RGBA16F);
        if (!mixed || !RunMbLooksPassToFbo(st, forcaProg, mixed->fbo, w, h,
                                           {{"uEntrada", cur->tex}, {"uOriginal", linearEntry->tex}},
                                           [&](GLuint p, int&) { SetUniform1f(p, "uForca", clampedStrength); })) {
            ReleaseMbLooksTex(mixed);
            if (cur != linearEntry) ReleaseMbLooksTex(cur);
            ReleaseMbLooksTex(linearEntry);
            return nullptr;
        }
        ReleaseMbLooksTex(cur);
        cur = mixed;
    }

    TexBuffer* outBuf = AcquireBuffer(st, w, h, GL_NEAREST, GL_CLAMP_TO_EDGE, GL_RGBA8);
    if (!outBuf || !RunMbLooksPassToFbo(st, saidaProg, outBuf->fbo, w, h,
                                        {{"uEntrada", cur->tex}, {"uOriginal8", entry8Buf->tex}},
                                        [&](GLuint p, int&) { SetUniform2i(p, "uOrigem", 0, 0); })) {
        if (cur != linearEntry) ReleaseMbLooksTex(cur);
        ReleaseMbLooksTex(linearEntry);
        return nullptr;
    }

    if (cur != linearEntry) ReleaseMbLooksTex(cur);
    ReleaseMbLooksTex(linearEntry);
    return outBuf;
}

// ============================================================================
// Pure GLES 3.0 multi-pass engines ported from Nova (5 stages)
// ============================================================================

inline void ReleasePoolBuffer(TexBuffer*& buf) {
    if (buf) {
        buf->inUse = false;
        buf = nullptr;
    }
}

void BindTexUnit3D(int unit, GLuint tex) {
    glActiveTexture(GL_TEXTURE0 + static_cast<GLenum>(unit));
    glBindTexture(GL_TEXTURE_3D, tex);
}

void SetUniform3i(GLuint prog, const char* name, int a, int b, int c) {
    const GLint loc = glGetUniformLocation(prog, name);
    if (loc >= 0) glUniform3i(loc, a, b, c);
}

void SetUniform4i(GLuint prog, const char* name, int a, int b, int c, int d) {
    const GLint loc = glGetUniformLocation(prog, name);
    if (loc >= 0) glUniform4i(loc, a, b, c, d);
}

void SetUniform1iv(GLuint prog, const char* name, GLsizei count, const int32_t* v) {
    const GLint loc = glGetUniformLocation(prog, name);
    if (loc >= 0) glUniform1iv(loc, count, v);
}

void SetUniform1fv(GLuint prog, const char* name, GLsizei count, const float* v) {
    const GLint loc = glGetUniformLocation(prog, name);
    if (loc >= 0) glUniform1fv(loc, count, v);
}

void SetUniform3fv(GLuint prog, const char* name, GLsizei count, const float* v) {
    const GLint loc = glGetUniformLocation(prog, name);
    if (loc >= 0) glUniform3fv(loc, count, v);
}

void SetUniform4fv(GLuint prog, const char* name, GLsizei count, const float* v) {
    const GLint loc = glGetUniformLocation(prog, name);
    if (loc >= 0) glUniform4fv(loc, count, v);
}

void SetUniformMatrix3fv(GLuint prog, const char* name, const float* m) {
    const GLint loc = glGetUniformLocation(prog, name);
    if (loc >= 0) glUniformMatrix3fv(loc, 1, GL_FALSE, m);
}

bool EnsureNovaHeaders(NovaFxState& nf, bool needMeiaUchromab, bool needWarp, bool needJpeg) {
    if (needMeiaUchromab) {
        if (!nf.loadedMeia) {
            nf.loadedMeia = true;
            ReadAssetText("mblooks/meia.glsl", nf.meiaGlsl);
        }
        if (!nf.loadedUchromabComum) {
            nf.loadedUchromabComum = true;
            ReadAssetText("unichromab/comum.glsl", nf.uchromabComumGlsl);
        }
        if (nf.meiaGlsl.empty() || nf.uchromabComumGlsl.empty()) return false;
    }
    if (needWarp) {
        if (!nf.loadedWarpComum) {
            nf.loadedWarpComum = true;
            ReadAssetText("swarpbubble/comum.glsl", nf.warpComumGlsl);
        }
        if (nf.warpComumGlsl.empty()) return false;
    }
    if (needJpeg) {
        if (!nf.loadedJpegComum) {
            nf.loadedJpegComum = true;
            ReadAssetText("sjpegdamage/comum.glsl", nf.jpegComumGlsl);
        }
        if (nf.jpegComumGlsl.empty()) return false;
    }
    return true;
}

GLuint GetNovaProg(GlRunnerState& st, const std::string& cacheKey, const std::string& assetRelPath) {
    NovaFxState& nf = st.novafx;
    if (auto it = nf.progs.find(cacheKey); it != nf.progs.end()) {
        return it->second;
    }
    if (nf.failedProgs.count(cacheKey)) {
        return 0;
    }
    const bool isCroma = (cacheKey.size() > 2 && cacheKey.compare(cacheKey.size() - 2, 2, "#c") == 0);
    const bool isUchromab = (cacheKey.rfind("univhs/", 0) == 0 || cacheKey.rfind("unichromab/", 0) == 0);
    const bool isWarp = (cacheKey.rfind("sdistortrgb/", 0) == 0 || cacheKey.rfind("swarpbubble/", 0) == 0);
    const bool isJpeg = (cacheKey.rfind("sjpegdamage/", 0) == 0);
    if (!EnsureNovaHeaders(nf, isUchromab, isWarp, isJpeg)) {
        nf.failedProgs.insert(cacheKey);
        return 0;
    }
    std::string body;
    if (!ReadAssetText(assetRelPath, body)) {
        nf.failedProgs.insert(cacheKey);
        return 0;
    }
    std::string fullSrc = "#version 300 es\n";
    if (isJpeg && isCroma) {
        fullSrc += "#define CROMA\n";
    }
    if (isUchromab) {
        fullSrc += nf.meiaGlsl;
        fullSrc += "\n";
        fullSrc += nf.uchromabComumGlsl;
        fullSrc += "\n";
    } else if (isWarp) {
        fullSrc += nf.warpComumGlsl;
        fullSrc += "\n";
    } else if (isJpeg) {
        fullSrc += nf.jpegComumGlsl;
        fullSrc += "\n";
    }
    fullSrc += body;

    GLuint prog = LinkProgram(kFullscreenVert, fullSrc.c_str(), cacheKey.c_str());
    if (prog == 0) {
        nf.failedProgs.insert(cacheKey);
        return 0;
    }
    nf.progs[cacheKey] = prog;
    return prog;
}

template <typename Fn>
bool RunNovaPassToFbo(
    GlRunnerState& st,
    GLuint prog,
    GLuint dstFbo,
    int vpW,
    int vpH,
    int uW,
    int uH,
    const std::vector<std::pair<const char*, GLuint>>& tex2Ds,
    Fn&& setUniforms) {
    if (prog == 0 || dstFbo == 0) return false;
    glUseProgram(prog);
    int unit = 0;
    for (const auto& kv : tex2Ds) {
        BindTexUnit2D(unit, kv.second);
        SetUniform1i(prog, kv.first, unit);
        ++unit;
    }
    SetUniform2i(prog, "uTamanho", uW, uH);
    SetUniform1i(prog, "uDePe", 1);
    setUniforms(prog, unit);
    glDisable(GL_BLEND);
    glDisable(GL_SCISSOR_TEST);
    DrawFullscreen(dstFbo, vpW, vpH, st.vao);
    glUseProgram(0);
    UnbindTexUnits(unit + 4);
    return true;
}

bool EnsureNovaVhsLuts(GlRunnerState& st) {
    NovaFxState& nf = st.novafx;
    if (nf.vhsLutsAttempted) return nf.vhsLutsOk;
    nf.vhsLutsAttempted = true;
    std::vector<uint8_t> bytes;
    constexpr size_t kLutFloatsPerLut = 729u * 3u;
    constexpr size_t kExpectedBytes = 5u * kLutFloatsPerLut * 4u;
    if (!ReadAssetBytes("univhs/luts.bin", bytes) || bytes.size() != kExpectedBytes) {
        return false;
    }
    std::vector<float> rgba(729u * 4u, 1.0f);
    for (size_t i = 0; i < 5u; ++i) {
        glGenTextures(1, &nf.vhsLuts[i]);
        if (nf.vhsLuts[i] == 0) {
            return false;
        }
        const float* src = reinterpret_cast<const float*>(bytes.data() + i * kLutFloatsPerLut * 4u);
        for (size_t k = 0; k < 729u; ++k) {
            rgba[k * 4u + 0u] = src[k * 3u + 0u];
            rgba[k * 4u + 1u] = src[k * 3u + 1u];
            rgba[k * 4u + 2u] = src[k * 3u + 2u];
            rgba[k * 4u + 3u] = 1.0f;
        }
        glBindTexture(GL_TEXTURE_3D, nf.vhsLuts[i]);
        glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);
        glTexImage3D(GL_TEXTURE_3D, 0, GL_RGBA16F, 9, 9, 9, 0, GL_RGBA, GL_FLOAT, rgba.data());
        glBindTexture(GL_TEXTURE_3D, 0);
    }
    nf.vhsLutsOk = true;
    return true;
}

bool EnsureNovaHashRuidoCpu(GlRunnerState& st) {
    NovaFxState& nf = st.novafx;
    if (nf.hashRuidoCpuAttempted) return nf.hashRuidoCpuOk;
    nf.hashRuidoCpuAttempted = true;
    std::vector<uint8_t> bytes;
    if (!ReadAssetBytes("swarpbubble/hash_ruido.bin", bytes) || bytes.size() != 1024u) {
        return false;
    }
    std::memcpy(nf.hashRuidoCpu, bytes.data(), 1024u);
    nf.hashRuidoCpuOk = true;
    return true;
}

GLuint EnsureNovaHashRuidoTex(GlRunnerState& st) {
    NovaFxState& nf = st.novafx;
    if (nf.hashRuidoTex != 0) return nf.hashRuidoTex;
    if (nf.hashRuidoTexAttempted) return 0;
    nf.hashRuidoTexAttempted = true;
    if (!EnsureNovaHashRuidoCpu(st)) return 0;
    glGenTextures(1, &nf.hashRuidoTex);
    if (nf.hashRuidoTex == 0) return 0;
    glBindTexture(GL_TEXTURE_2D, nf.hashRuidoTex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_R32UI, 256, 1, 0, GL_RED_INTEGER, GL_UNSIGNED_INT, nf.hashRuidoCpu);
    glBindTexture(GL_TEXTURE_2D, 0);
    return nf.hashRuidoTex;
}

bool EnsureNovaTermosTex(GlRunnerState& st, int cw, int ch, int wrapX, int wrapY) {
    NovaFxState& nf = st.novafx;
    if (nf.termosTex != 0 && nf.termosW == cw && nf.termosH == ch &&
        nf.termosWrapX == wrapX && nf.termosWrapY == wrapY) {
        return true;
    }
    const nova_fx::warpbubble::TabelaResult tab = nova_fx::warpbubble::TabelaDosTermos(cw, ch, wrapX, wrapY);
    if (!tab.valid) return false;
    if (nf.termosTex == 0) {
        glGenTextures(1, &nf.termosTex);
        if (nf.termosTex == 0) return false;
        glBindTexture(GL_TEXTURE_2D, nf.termosTex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA32F, 33, 32, 0, GL_RGBA, GL_FLOAT, tab.data.data());
    } else {
        glBindTexture(GL_TEXTURE_2D, nf.termosTex);
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 33, 32, GL_RGBA, GL_FLOAT, tab.data.data());
    }
    glBindTexture(GL_TEXTURE_2D, 0);
    nf.termosW = cw;
    nf.termosH = ch;
    nf.termosWrapX = wrapX;
    nf.termosWrapY = wrapY;
    nf.termosMaxNivelX = tab.maxNivelX;
    nf.termosMaxNivelY = tab.maxNivelY;
    return true;
}

GLuint UploadNova1DFloatTex(GLuint& texId, int& cachedN, const std::vector<float>& vals) {
    if (vals.empty()) return 0;
    const int n = static_cast<int>(vals.size());
    if (texId == 0) {
        glGenTextures(1, &texId);
        if (texId == 0) return 0;
        glBindTexture(GL_TEXTURE_2D, texId);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_R32F, n, 1, 0, GL_RED, GL_FLOAT, vals.data());
        cachedN = n;
    } else {
        glBindTexture(GL_TEXTURE_2D, texId);
        if (cachedN != n) {
            glTexImage2D(GL_TEXTURE_2D, 0, GL_R32F, n, 1, 0, GL_RED, GL_FLOAT, vals.data());
            cachedN = n;
        } else {
            glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, n, 1, GL_RED, GL_FLOAT, vals.data());
        }
    }
    glBindTexture(GL_TEXTURE_2D, 0);
    return texId;
}

GLuint EnsureNovaJpegDummyTex(GlRunnerState& st, bool croma) {
    NovaFxState& nf = st.novafx;
    GLuint& slot = croma ? nf.jpegDummyCromaTex : nf.jpegDummyLumaTex;
    if (slot != 0) return slot;
    glGenTextures(1, &slot);
    if (slot == 0) return 0;
    glBindTexture(GL_TEXTURE_2D, slot);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    const int32_t zeros[2] = {0, 0};
    if (croma) {
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RG32I, 1, 1, 0, GL_RG_INTEGER, GL_INT, zeros);
    } else {
        glTexImage2D(GL_TEXTURE_2D, 0, GL_R32I, 1, 1, 0, GL_RED_INTEGER, GL_INT, zeros);
    }
    glBindTexture(GL_TEXTURE_2D, 0);
    return slot;
}

TexBuffer* RunNovaPiramide(
    GlRunnerState& st,
    GLuint srcTex,
    int cw,
    int ch,
    float raioPct,
    bool escalaX,
    bool escalaY,
    const char* assetKeyPrefix) {
    const nova_fx::PiramidePlano plano = nova_fx::CalcPiramide(cw, ch, raioPct, escalaX, escalaY);
    if (plano.passos.empty()) {
        return nullptr;
    }
    const std::string key = std::string(assetKeyPrefix) + "nivel.frag";
    const GLuint prog = GetNovaProg(st, key, "unichromab/nivel.frag");
    if (prog == 0) return nullptr;

    TexBuffer* curBuf = nullptr;
    TexBuffer* salvoBuf = nullptr;
    int downIdx = 0;
    for (const nova_fx::PiramidePasso& step : plano.passos) {
        if (step.desce) {
            if (plano.salvo >= 0 && downIdx == plano.salvo) {
                salvoBuf = curBuf;
            }
            ++downIdx;
        }
        const GLuint uEntrada = curBuf ? curBuf->tex : srcTex;
        GLuint uOutra1 = uEntrada;
        if (step.temPeso1 && plano.salvo >= 0) {
            uOutra1 = salvoBuf ? salvoBuf->tex : srcTex;
        }
        const GLuint uOutra2 = step.temPeso2 ? srcTex : uEntrada;
        TexBuffer* dstBuf = AcquireBuffer(st, cw, ch, GL_NEAREST, GL_CLAMP_TO_EDGE, GL_RGBA16F, false);
        if (!dstBuf) {
            if (salvoBuf && salvoBuf != curBuf) ReleasePoolBuffer(salvoBuf);
            ReleasePoolBuffer(curBuf);
            return nullptr;
        }
        const bool ok = RunNovaPassToFbo(
            st, prog, dstBuf->fbo, cw, ch, cw, ch,
            {{"uEntrada", uEntrada}, {"uOutra1", uOutra1}, {"uOutra2", uOutra2}},
            [&](GLuint p, int&) {
                SetUniform4f(p, "uS", step.s[0], step.s[1], step.s[2], step.s[3]);
                SetUniform4f(p, "uD", step.d[0], step.d[1], step.d[2], step.d[3]);
                SetUniform1f(p, "uDR1", step.dR1);
                SetUniform1f(p, "uPad", 5.0f);
                SetUniform4i(p, "uTesoura", step.tesoura[0], step.tesoura[1], step.tesoura[2], step.tesoura[3]);
                SetUniform1i(p, "uH", step.h ? 1 : 0);
                SetUniform1i(p, "uV", step.v ? 1 : 0);
                SetUniform1f(p, "uPeso1", step.temPeso1 ? step.peso1 : -1.0f);
                SetUniform1f(p, "uPeso2", step.temPeso2 ? step.peso2 : -1.0f);
            });
        if (!ok) {
            ReleasePoolBuffer(dstBuf);
            if (salvoBuf && salvoBuf != curBuf) ReleasePoolBuffer(salvoBuf);
            ReleasePoolBuffer(curBuf);
            return nullptr;
        }
        if (curBuf && curBuf != salvoBuf) {
            ReleasePoolBuffer(curBuf);
        }
        if (step.temPeso1 && salvoBuf) {
            ReleasePoolBuffer(salvoBuf);
        }
        curBuf = dstBuf;
    }
    if (salvoBuf && salvoBuf != curBuf) {
        ReleasePoolBuffer(salvoBuf);
    }
    return curBuf;
}

bool BuildNovaSat(
    GlRunnerState& st,
    GLuint srcTex,
    int x0,
    int y0,
    int cw,
    int ch,
    TexBuffer*& outSatL,
    TexBuffer*& outSatY) {
    outSatL = nullptr;
    outSatY = nullptr;
    const GLuint pSegX = GetNovaProg(st, "swarpbubble/sat_segx.frag", "swarpbubble/sat_segx.frag");
    const GLuint pAcumX = GetNovaProg(st, "swarpbubble/sat_acumx.frag", "swarpbubble/sat_acumx.frag");
    const GLuint pLocal = GetNovaProg(st, "swarpbubble/sat_local.frag", "swarpbubble/sat_local.frag");
    const GLuint pAcumY = GetNovaProg(st, "swarpbubble/sat_acumy.frag", "swarpbubble/sat_acumy.frag");
    if (!pSegX || !pAcumX || !pLocal || !pAcumY) return false;

    const int sxW = std::max(1, (cw + 7) / 8);
    const int syH = std::max(1, (ch + 7) / 8);
    TexBuffer* segX = AcquireBuffer(st, sxW, ch, GL_NEAREST, GL_CLAMP_TO_EDGE, GL_RGBA32UI, false);
    TexBuffer* acumX = AcquireBuffer(st, sxW, ch, GL_NEAREST, GL_CLAMP_TO_EDGE, GL_RGBA32UI, false);
    TexBuffer* satL = AcquireBuffer(st, cw, ch, GL_NEAREST, GL_CLAMP_TO_EDGE, GL_RGBA32UI, false);
    TexBuffer* satY = AcquireBuffer(st, cw, syH, GL_NEAREST, GL_CLAMP_TO_EDGE, GL_RGBA32UI, false);
    if (!segX || !acumX || !satL || !satY) {
        ReleasePoolBuffer(segX);
        ReleasePoolBuffer(acumX);
        ReleasePoolBuffer(satL);
        ReleasePoolBuffer(satY);
        return false;
    }

    auto setBase = [&](GLuint p, int&) {
        SetUniform2i(p, "uOrigem", x0, y0);
    };
    if (!RunNovaPassToFbo(st, pSegX, segX->fbo, sxW, ch, cw, ch, {{"uEntrada", srcTex}}, setBase) ||
        !RunNovaPassToFbo(st, pAcumX, acumX->fbo, sxW, ch, cw, ch, {{"uTrechos", segX->tex}}, setBase) ||
        !RunNovaPassToFbo(st, pLocal, satL->fbo, cw, ch, cw, ch,
                          {{"uEntrada", srcTex}, {"uAcumX", acumX->tex}}, setBase) ||
        !RunNovaPassToFbo(st, pAcumY, satY->fbo, cw, syH, cw, ch, {{"uLocal", satL->tex}}, setBase)) {
        ReleasePoolBuffer(segX);
        ReleasePoolBuffer(acumX);
        ReleasePoolBuffer(satL);
        ReleasePoolBuffer(satY);
        return false;
    }
    ReleasePoolBuffer(segX);
    ReleasePoolBuffer(acumX);
    outSatL = satL;
    outSatY = satY;
    return true;
}

template <typename EvalFn>
TexBuffer* RunNovaVhs(
    GlRunnerState& st,
    TexBuffer* chainInBuf,
    int baseW,
    int baseH,
    int x0,
    int y0,
    int cw,
    int ch,
    const GlXmlFrameInfo& frame,
    EvalFn&& evalParam) {
    if (!EnsureNovaVhsLuts(st)) return nullptr;
    const GLuint pEnt = GetNovaProg(st, "univhs/entrada.frag", "univhs/entrada.frag");
    const GLuint pCanal = GetNovaProg(st, "univhs/canal.frag", "univhs/canal.frag");
    const GLuint pTrans = GetNovaProg(st, "univhs/transformar.frag", "univhs/transformar.frag");
    const GLuint pSoma = GetNovaProg(st, "univhs/soma.frag", "univhs/soma.frag");
    const GLuint pLum = GetNovaProg(st, "univhs/luminosidade.frag", "univhs/luminosidade.frag");
    const GLuint pCor = GetNovaProg(st, "univhs/cor.frag", "univhs/cor.frag");
    const GLuint pDobra = GetNovaProg(st, "univhs/dobra.frag", "univhs/dobra.frag");
    const GLuint pFrente = GetNovaProg(st, "univhs/frente.frag", "univhs/frente.frag");
    const GLuint pFita = GetNovaProg(st, "univhs/fita.frag", "univhs/fita.frag");
    const GLuint pCompor = GetNovaProg(st, "univhs/compor.frag", "univhs/compor.frag");
    const GLuint pSaida = GetNovaProg(st, "univhs/saida.frag", "univhs/saida.frag");
    if (!pEnt || !pCanal || !pTrans || !pSoma || !pLum || !pCor ||
        !pDobra || !pFrente || !pFita || !pCompor || !pSaida) {
        return nullptr;
    }

    nova_fx::vhs::Values v{};
    v.tapeStyle = static_cast<int>(std::lround(evalParam("tapeStyle", 0, 0.0f)));
    v.frameStyle = static_cast<int>(std::lround(evalParam("frameStyle", 0, 1.0f)));
    v.imageOffset = evalParam("imageOffset", 0, 0.0f);
    v.colorControls = evalParam("colorControls", 0, 1.0f) > 0.5f;
    v.blackLevel = evalParam("blackLevel", 0, 10.0f);
    v.saturation = evalParam("saturation", 0, 100.0f);
    v.lumaBlur = evalParam("lumaBlur", 0, 2.0f);
    v.chromaBlur = evalParam("chromaBlur", 0, 5.0f);
    v.sharpenRadius = evalParam("sharpenRadius", 0, 5.0f);
    v.sharpenMix = evalParam("sharpenMix", 0, 0.0f);
    v.chromaOffsetX = evalParam("chromaOffsetX", 0, 10.0f);
    v.chromaOffsetY = evalParam("chromaOffsetY", 0, 0.0f);
    v.chromaWeaveX = evalParam("chromaWeaveX", 0, 0.0f);
    v.chromaWeaveY = evalParam("chromaWeaveY", 0, 0.0f);
    v.speedX = evalParam("speedX", 0, 1.0f);
    v.speedY = evalParam("speedY", 0, 1.0f);
    v.colorMix = evalParam("colorMix", 0, 100.0f);
    v.redOffset = evalParam("redOffset", 0, 10.0f);
    v.greenOffset = evalParam("greenOffset", 0, 0.0f);
    v.blueOffset = evalParam("blueOffset", 0, -10.0f);
    v.redBlur = evalParam("redBlur", 0, 25.0f);
    v.greenBlur = evalParam("greenBlur", 0, 55.0f);
    v.blueBlur = evalParam("blueBlur", 0, 45.0f);
    v.tapeDamage = evalParam("tapeDamage", 0, 1.0f) > 0.5f;
    v.popLines = evalParam("popLines", 0, 25.0f);
    v.popLinesOnly = evalParam("popLinesOnly", 0, 0.0f) > 0.5f;
    v.frameJitter = evalParam("frameJitter", 0, 2.0f);
    v.interlace = evalParam("interlace", 0, 0.0f);
    v.interlaceScale = evalParam("interlaceScale", 0, 4.0f);
    for (int i = 0; i < 4; ++i) {
        v.interlaceColor1[i] = evalParam("interlaceColor1", i, v.interlaceColor1[i]);
        v.interlaceColor2[i] = evalParam("interlaceColor2", i, v.interlaceColor2[i]);
    }
    v.tapeNoiseType = static_cast<int>(std::lround(evalParam("tapeNoiseType", 0, 2.0f)));
    v.tapeOffset = static_cast<int>(std::lround(evalParam("tapeOffset", 0, 0.0f)));
    v.tapeNoise = evalParam("tapeNoise", 0, 100.0f);
    v.distortion = evalParam("distortion", 0, 3.0f);
    v.noiseScale = evalParam("noiseScale", 0, 1.0f);
    v.wrinkle = evalParam("wrinkle", 0, 1.0f) > 0.5f;
    v.scrollSpeed = evalParam("scrollSpeed", 0, 5.0f);
    v.percentChance = evalParam("percentChance", 0, 40.0f);
    v.wrinkleRadius = evalParam("wrinkleRadius", 0, 5.0f);
    v.randomSeed = static_cast<int>(std::lround(evalParam("randomSeed", 0, 9300.0f)));
    v.blend = evalParam("blend", 0, 0.0f);
    v.postNoise = evalParam("postNoise", 0, 0.0f);
    v.renderAlpha = evalParam("renderAlpha", 0, 1.0f) > 0.5f;

    const float escala = (std::isfinite(frame.pixelScale) && frame.pixelScale > 0.0f) ? frame.pixelScale : 1.0f;
    const double fps = (frame.fps > 1.0f) ? static_cast<double>(frame.fps) : 30.0;
    const int64_t framePeriodUs = static_cast<int64_t>(std::llround(1000000.0 / fps));
    const int64_t timeUs = static_cast<int64_t>(std::llround(static_cast<double>(frame.localTimeMs) * 1000.0));
    const int64_t quadro = nova_fx::vhs::Quadro(timeUs, framePeriodUs);
    const double stepSec = static_cast<double>(framePeriodUs) / 1000000.0;
    const double timeSec = static_cast<double>(quadro) * stepSec;

    TexBuffer* origBuf = AcquireBuffer(st, cw, ch, GL_NEAREST, GL_CLAMP_TO_EDGE, GL_RGBA16F, false);
    if (!origBuf) return nullptr;
    const float entDesloc = v.quatroPorTres() ? (v.imageOffset * escala) : 0.0f;
    if (!RunNovaPassToFbo(st, pEnt, origBuf->fbo, cw, ch, cw, ch, {{"uEntrada", chainInBuf->tex}},
                          [&](GLuint p, int&) {
                              SetUniform2i(p, "uOrigem", x0, y0);
                              SetUniform1f(p, "uDesloc", entDesloc);
                          })) {
        ReleasePoolBuffer(origBuf);
        return nullptr;
    }

    TexBuffer* curBuf = origBuf;
    const float chBlurs[3] = {v.redBlur, v.greenBlur, v.blueBlur};
    const float chOffs[3] = {v.redOffset, v.greenOffset, v.blueOffset};
    if (v.colorControls) {
        TexBuffer* chBufs[3]{nullptr, nullptr, nullptr};
        for (int c = 0; c < 3; ++c) {
            TexBuffer* ext = AcquireBuffer(st, cw, ch, GL_NEAREST, GL_CLAMP_TO_EDGE, GL_RGBA16F, false);
            if (!ext || !RunNovaPassToFbo(st, pCanal, ext->fbo, cw, ch, cw, ch, {{"uEntrada", origBuf->tex}},
                                          [&](GLuint p, int&) { SetUniform1i(p, "uCanal", c); })) {
                ReleasePoolBuffer(ext);
                for (TexBuffer*& cb : chBufs) ReleasePoolBuffer(cb);
                ReleasePoolBuffer(origBuf);
                return nullptr;
            }
            TexBuffer* blurred = (chBlurs[c] > 0.0f)
                ? RunNovaPiramide(st, ext->tex, cw, ch, chBlurs[c] / 10.0f, true, false, "univhs/")
                : nullptr;
            if (blurred) {
                ReleasePoolBuffer(ext);
                ext = blurred;
            }
            const float dx = chOffs[c] * escala;
            if (std::abs(dx) > 1e-5f) {
                TexBuffer* tr = AcquireBuffer(st, cw, ch, GL_NEAREST, GL_CLAMP_TO_EDGE, GL_RGBA16F, false);
                if (!tr || !RunNovaPassToFbo(st, pTrans, tr->fbo, cw, ch, cw, ch, {{"uEntrada", ext->tex}},
                                             [&](GLuint p, int&) {
                                                 SetUniform2f(p, "uInv", 1.0f, 1.0f);
                                                 SetUniform2f(p, "uDesloc", dx, 0.0f);
                                                 SetUniform1i(p, "uEspelho", 0);
                                             })) {
                    ReleasePoolBuffer(tr);
                    ReleasePoolBuffer(ext);
                    for (TexBuffer*& cb : chBufs) ReleasePoolBuffer(cb);
                    ReleasePoolBuffer(origBuf);
                    return nullptr;
                }
                ReleasePoolBuffer(ext);
                ext = tr;
            }
            chBufs[c] = ext;
        }

        TexBuffer* somaBuf = AcquireBuffer(st, cw, ch, GL_NEAREST, GL_CLAMP_TO_EDGE, GL_RGBA16F, false);
        if (!somaBuf || !RunNovaPassToFbo(st, pSoma, somaBuf->fbo, cw, ch, cw, ch,
                                          {{"uVermelho", chBufs[0]->tex},
                                           {"uVerde", chBufs[1]->tex},
                                           {"uEntrada", chBufs[2]->tex}},
                                          [](GLuint, int&) {})) {
            ReleasePoolBuffer(somaBuf);
            for (TexBuffer*& cb : chBufs) ReleasePoolBuffer(cb);
            ReleasePoolBuffer(origBuf);
            return nullptr;
        }
        for (TexBuffer*& cb : chBufs) ReleasePoolBuffer(cb);

        TexBuffer* cromaBuf = somaBuf;
        if (v.chromaBlur > 0.0f) {
            if (TexBuffer* chH = RunNovaPiramide(st, cromaBuf->tex, cw, ch, v.chromaBlur / 3.0f, true, false, "univhs/")) {
                ReleasePoolBuffer(cromaBuf);
                cromaBuf = chH;
            }
            if (TexBuffer* chV = RunNovaPiramide(st, cromaBuf->tex, cw, ch, v.chromaBlur / 6.0f, false, true, "univhs/")) {
                ReleasePoolBuffer(cromaBuf);
                cromaBuf = chV;
            }
        }

        float weave[2]{};
        nova_fx::vhs::DeslocamentoDaCroma(v, quadro, weave);
        const float wx = weave[0] * escala;
        const float wy = weave[1] * escala;
        if (std::abs(wx) > 1e-5f || std::abs(wy) > 1e-5f) {
            TexBuffer* cromaShift = AcquireBuffer(st, cw, ch, GL_NEAREST, GL_CLAMP_TO_EDGE, GL_RGBA16F, false);
            if (!cromaShift || !RunNovaPassToFbo(st, pTrans, cromaShift->fbo, cw, ch, cw, ch,
                                                 {{"uEntrada", cromaBuf->tex}},
                                                 [&](GLuint p, int&) {
                                                     SetUniform2f(p, "uInv", 1.0f, 1.0f);
                                                     SetUniform2f(p, "uDesloc", wx, wy);
                                                     SetUniform1i(p, "uEspelho", 1);
                                                 })) {
                ReleasePoolBuffer(cromaShift);
                ReleasePoolBuffer(cromaBuf);
                ReleasePoolBuffer(origBuf);
                return nullptr;
            }
            ReleasePoolBuffer(cromaBuf);
            cromaBuf = cromaShift;
        }

        TexBuffer* lumBase = AcquireBuffer(st, cw, ch, GL_NEAREST, GL_CLAMP_TO_EDGE, GL_RGBA16F, false);
        if (!lumBase || !RunNovaPassToFbo(st, pLum, lumBase->fbo, cw, ch, cw, ch,
                                          {{"uEntrada", origBuf->tex}}, [](GLuint, int&) {})) {
            ReleasePoolBuffer(lumBase);
            ReleasePoolBuffer(cromaBuf);
            ReleasePoolBuffer(origBuf);
            return nullptr;
        }
        TexBuffer* lumBlur = lumBase;
        if (v.lumaBlur > 0.0f) {
            if (TexBuffer* b = RunNovaPiramide(st, lumBase->tex, cw, ch, v.lumaBlur / 10.0f, true, true, "univhs/")) {
                ReleasePoolBuffer(lumBase);
                lumBlur = b;
            }
        }
        TexBuffer* lumSharp = nullptr;
        if (v.sharpenMix > 0.0f && v.sharpenRadius > 0.0f) {
            lumSharp = RunNovaPiramide(st, lumBlur->tex, cw, ch, v.sharpenRadius / 10.0f, true, true, "univhs/");
        }

        const bool comLut = (v.tapeStyle >= 1 && v.tapeStyle <= 5);
        const int lutIdx = comLut ? (v.tapeStyle - 1) : 0;
        TexBuffer* corOut = AcquireBuffer(st, cw, ch, GL_NEAREST, GL_CLAMP_TO_EDGE, GL_RGBA16F, false);
        if (!corOut || !RunNovaPassToFbo(
                st, pCor, corOut->fbo, cw, ch, cw, ch,
                {{"uEntrada", cromaBuf->tex},
                 {"uLuma", lumBlur->tex},
                 {"uLumaBorrada", lumSharp ? lumSharp->tex : lumBlur->tex},
                 {"uOriginal", origBuf->tex}},
                [&](GLuint p, int& unit) {
                    BindTexUnit3D(unit, st.novafx.vhsLuts[lutIdx]);
                    SetUniform1i(p, "uLut", unit++);
                    SetUniform1f(p, "uNitidez", v.sharpenMix / 100.0f);
                    SetUniform1i(p, "uComLut", comLut ? 1 : 0);
                    SetUniform1i(p, "uControles", 1);
                    SetUniform1f(p, "uSat", v.saturation / 100.0f);
                    SetUniform1f(p, "uPreto", v.blackLevel / 100.0f);
                    SetUniform1f(p, "uMixCor", v.colorMix / 100.0f);
                    SetUniform1f(p, "uInterlace", v.interlace / 100.0f);
                    SetUniform1f(p, "uEscalaI", 2.0f * v.interlaceScale);
                    SetUniform3f(p, "uCor1", v.interlaceColor1[0], v.interlaceColor1[1], v.interlaceColor1[2]);
                    SetUniform3f(p, "uCor2", v.interlaceColor2[0], v.interlaceColor2[1], v.interlaceColor2[2]);
                })) {
            ReleasePoolBuffer(corOut);
            ReleasePoolBuffer(lumSharp);
            ReleasePoolBuffer(lumBlur);
            ReleasePoolBuffer(cromaBuf);
            ReleasePoolBuffer(origBuf);
            return nullptr;
        }
        ReleasePoolBuffer(lumSharp);
        ReleasePoolBuffer(lumBlur);
        ReleasePoolBuffer(cromaBuf);
        curBuf = corOut;
    } else if ((v.tapeStyle >= 1 && v.tapeStyle <= 5) || v.interlace != 0.0f) {
        const bool comLut = (v.tapeStyle >= 1 && v.tapeStyle <= 5);
        const int lutIdx = comLut ? (v.tapeStyle - 1) : 0;
        TexBuffer* corOut = AcquireBuffer(st, cw, ch, GL_NEAREST, GL_CLAMP_TO_EDGE, GL_RGBA16F, false);
        if (!corOut || !RunNovaPassToFbo(
                st, pCor, corOut->fbo, cw, ch, cw, ch,
                {{"uEntrada", origBuf->tex},
                 {"uLuma", origBuf->tex},
                 {"uLumaBorrada", origBuf->tex},
                 {"uOriginal", origBuf->tex}},
                [&](GLuint p, int& unit) {
                    BindTexUnit3D(unit, st.novafx.vhsLuts[lutIdx]);
                    SetUniform1i(p, "uLut", unit++);
                    SetUniform1f(p, "uNitidez", 0.0f);
                    SetUniform1i(p, "uComLut", comLut ? 1 : 0);
                    SetUniform1i(p, "uControles", 0);
                    SetUniform1f(p, "uSat", 1.0f);
                    SetUniform1f(p, "uPreto", 0.0f);
                    SetUniform1f(p, "uMixCor", v.colorMix / 100.0f);
                    SetUniform1f(p, "uInterlace", v.interlace / 100.0f);
                    SetUniform1f(p, "uEscalaI", 2.0f * v.interlaceScale);
                    SetUniform3f(p, "uCor1", v.interlaceColor1[0], v.interlaceColor1[1], v.interlaceColor1[2]);
                    SetUniform3f(p, "uCor2", v.interlaceColor2[0], v.interlaceColor2[1], v.interlaceColor2[2]);
                })) {
            ReleasePoolBuffer(corOut);
            ReleasePoolBuffer(origBuf);
            return nullptr;
        }
        curBuf = corOut;
    }

    if (v.tapeDamage) {
        double rolagem = 0.0;
        if (nova_fx::vhs::RolagemDaDobra(v, quadro, stepSec, rolagem)) {
            float faixa[3]{};
            nova_fx::vhs::FaixaDaDobra(rolagem, v.wrinkleRadius, ch, faixa);
            if (faixa[1] > faixa[0] && faixa[2] < static_cast<float>(ch)) {
                TexBuffer* dBuf = AcquireBuffer(st, cw, ch, GL_NEAREST, GL_CLAMP_TO_EDGE, GL_RGBA16F, false);
                if (!dBuf || !RunNovaPassToFbo(st, pDobra, dBuf->fbo, cw, ch, cw, ch,
                                               {{"uEntrada", curBuf->tex}},
                                               [&](GLuint p, int&) {
                                                   SetUniform1f(p, "uY0", faixa[0]);
                                                   SetUniform1f(p, "uY1", faixa[1]);
                                                   SetUniform1f(p, "uRoll", faixa[2]);
                                               })) {
                    ReleasePoolBuffer(dBuf);
                    if (curBuf != origBuf) ReleasePoolBuffer(curBuf);
                    ReleasePoolBuffer(origBuf);
                    return nullptr;
                }
                if (TexBuffer* dBlur = RunNovaPiramide(st, dBuf->tex, cw, ch, 1.0f / 10.0f, false, true, "univhs/")) {
                    ReleasePoolBuffer(dBuf);
                    dBuf = dBlur;
                }
                TexBuffer* frOut = AcquireBuffer(st, cw, ch, GL_NEAREST, GL_CLAMP_TO_EDGE, GL_RGBA16F, false);
                if (!frOut || !RunNovaPassToFbo(st, pFrente, frOut->fbo, cw, ch, cw, ch,
                                                {{"uEntrada", dBuf->tex}, {"uFundo", curBuf->tex}},
                                                [](GLuint, int&) {})) {
                    ReleasePoolBuffer(frOut);
                    ReleasePoolBuffer(dBuf);
                    if (curBuf != origBuf) ReleasePoolBuffer(curBuf);
                    ReleasePoolBuffer(origBuf);
                    return nullptr;
                }
                ReleasePoolBuffer(dBuf);
                if (curBuf != origBuf) ReleasePoolBuffer(curBuf);
                curBuf = frOut;
            }
        }

        const bool temFita = (v.tapeNoiseType != 0) && (!v.popLinesOnly || v.popLines > 0.0f);
        if (temFita) {
            int fTipo = 0;
            float fCroma = 0.0f;
            nova_fx::vhs::TipoDaFita(v, quadro, fTipo, fCroma);
            const int fIndice = nova_fx::vhs::IndiceDaFita(v, quadro);
            const nova_fx::vhs::LinhaPop pop = nova_fx::vhs::CalcLinhaPop(v, quadro);
            const float fAperto = v.quatroPorTres() ? nova_fx::vhs::Aperto(cw, ch) : 1.0f;
            TexBuffer* fitaBuf = AcquireBuffer(st, cw, ch, GL_NEAREST, GL_CLAMP_TO_EDGE, GL_RGBA16F, false);
            if (!fitaBuf || !RunNovaPassToFbo(
                    st, pFita, fitaBuf->fbo, cw, ch, cw, ch,
                    {{"uEntrada", curBuf->tex}},
                    [&](GLuint p, int&) {
                        SetUniform1i(p, "uTipo", fTipo);
                        SetUniform1f(p, "uCromaExtra", fCroma);
                        SetUniform1i(p, "uIndice", fIndice);
                        SetUniform1i(p, "uSemente", v.randomSeed);
                        SetUniform1f(p, "uEscala", v.noiseScale);
                        SetUniform1f(p, "uAperto", fAperto);
                        SetUniform1i(p, "uPop", pop.active ? 1 : 0);
                        SetUniform1f(p, "uPopY", pop.centro);
                        SetUniform1i(p, "uPopEstilo", pop.estilo);
                        SetUniform1i(p, "uSoPop", v.popLinesOnly ? 1 : 0);
                    })) {
                ReleasePoolBuffer(fitaBuf);
                if (curBuf != origBuf) ReleasePoolBuffer(curBuf);
                ReleasePoolBuffer(origBuf);
                return nullptr;
            }

            TexBuffer* compBuf = AcquireBuffer(st, cw, ch, GL_NEAREST, GL_CLAMP_TO_EDGE, GL_RGBA16F, false);
            const float distNorm = v.distortion / 100.0f;
            const float mixRuido = v.tapeNoise / 100.0f;
            const float mixFrente = (100.0f - v.blend) / 100.0f;
            if (!compBuf || !RunNovaPassToFbo(
                    st, pCompor, compBuf->fbo, cw, ch, cw, ch,
                    {{"uEntrada", curBuf->tex}, {"uMapa", fitaBuf->tex}, {"uOriginal", origBuf->tex}},
                    [&](GLuint p, int&) {
                        SetUniform2f(p, "uDist", distNorm, 0.0f);
                        SetUniform1f(p, "uMixRuido", mixRuido);
                        SetUniform1f(p, "uMixFrente", mixFrente);
                        SetUniform1i(p, "uSoPop", v.popLinesOnly ? 1 : 0);
                    })) {
                ReleasePoolBuffer(compBuf);
                ReleasePoolBuffer(fitaBuf);
                if (curBuf != origBuf) ReleasePoolBuffer(curBuf);
                ReleasePoolBuffer(origBuf);
                return nullptr;
            }
            ReleasePoolBuffer(fitaBuf);
            if (curBuf != origBuf) ReleasePoolBuffer(curBuf);
            curBuf = compBuf;
        }
    }

    const float tremorPx = v.tapeDamage ? (nova_fx::vhs::Tremor(v, timeSec) * escala) : 0.0f;
    float corte0 = 0.0f, corte1 = 1.0f;
    if (v.quatroPorTres()) {
        const float c = nova_fx::ClampF(nova_fx::vhs::Corte(cw, ch), 0.0f, 0.5f);
        corte0 = c;
        corte1 = 1.0f - c;
    }
    const int frameSeed = static_cast<int>(nova_fx::vhs::FloorMod(
        static_cast<int64_t>(v.randomSeed) + quadro * 10007LL, 2147483647LL));
    TexBuffer* outBuf = AcquireBuffer(st, baseW, baseH, GL_LINEAR, GL_CLAMP_TO_EDGE, GL_RGBA8);
    if (!outBuf || !RunNovaPassToFbo(
            st, pSaida, outBuf->fbo, baseW, baseH, cw, ch,
            {{"uEntrada", curBuf->tex}, {"uOriginal8", chainInBuf->tex}},
            [&](GLuint p, int&) {
                SetUniform2i(p, "uOrigem", x0, y0);
                SetUniform1f(p, "uTremor", tremorPx);
                SetUniform2f(p, "uCorte", corte0, corte1);
                SetUniform1f(p, "uPosRuido", v.postNoise / 100.0f);
                SetUniform1i(p, "uSementeQuadro", frameSeed);
                SetUniform1i(p, "uAlfa", v.renderAlpha ? 1 : 0);
            })) {
        ReleasePoolBuffer(outBuf);
        if (curBuf != origBuf) ReleasePoolBuffer(curBuf);
        ReleasePoolBuffer(origBuf);
        return nullptr;
    }
    if (curBuf != origBuf) ReleasePoolBuffer(curBuf);
    ReleasePoolBuffer(origBuf);
    return outBuf;
}

template <typename EvalFn, typename HasFn>
TexBuffer* RunNovaDistortRgb(
    GlRunnerState& st,
    TexBuffer* chainInBuf,
    int baseW,
    int baseH,
    int x0,
    int y0,
    int cw,
    int ch,
    const GlXmlFrameInfo& frame,
    EvalFn&& evalParam,
    HasFn&& hasParam) {
    const GLuint pBrilho = GetNovaProg(st, "sdistortrgb/brilho.frag", "sdistortrgb/brilho.frag");
    const GLuint pCaixa = GetNovaProg(st, "sdistortrgb/caixa.frag", "sdistortrgb/caixa.frag");
    const GLuint pCampo = GetNovaProg(st, "sdistortrgb/campo.frag", "sdistortrgb/campo.frag");
    const GLuint pWarp = GetNovaProg(st, "sdistortrgb/warp.frag", "sdistortrgb/warp.frag");
    const GLuint pBorrao = GetNovaProg(st, "sdistortrgb/borrao.frag", "sdistortrgb/borrao.frag");
    const GLuint pVidro = GetNovaProg(st, "sdistortrgb/vidro.frag", "sdistortrgb/vidro.frag");
    if (!pBrilho || !pCaixa || !pCampo || !pWarp || !pBorrao || !pVidro) return nullptr;

    nova_fx::distort::Values v{};
    v.hasBlurAmount = hasParam("blurAmount");
    v.blurAmount = evalParam("blurAmount", 0, 1.0f);
    v.warpAmount = evalParam("warpAmount", 0, 0.0f);
    v.subpixel = evalParam("subpixel", 0, 1.0f) > 0.5f;
    v.hasFine = hasParam("fine");
    v.fine = v.hasFine && (evalParam("fine", 0, 0.0f) > 0.5f);
    v.isEmbossGlass = hasParam("bumpsScale");
    v.amount = v.hasBlurAmount ? 1.0f : (v.isEmbossGlass ? evalParam("bumpsScale", 0, 1.0f) : evalParam("amount", 0, 1.0f));
    v.blurLens = v.isEmbossGlass ? evalParam("bumpsSmooth", 0, 24.0f) : evalParam("blurLens", 0, 96.0f);
    v.bumpsThreshold = v.isEmbossGlass ? evalParam("bumpsThreshold", 0, 0.0f) : 0.0f;
    v.distortAmount = evalParam("distortAmount", 0, 1.0f);
    v.steps = nova_fx::ClampI(static_cast<int>(std::lround(evalParam("steps", 0, 5.0f))), 3, 100);
    v.brightness = evalParam("brightness", 0, 1.0f);
    v.hilightBrightness = evalParam("hilightBrightness", 0, 0.5f);
    v.hilightSize = evalParam("hilightSize", 0, 0.5f);
    v.lightDirX = hasParam("lightDir") ? evalParam("lightDir", 0, 0.25f) : 0.25f;
    v.lightDirY = hasParam("lightDir") ? evalParam("lightDir", 1, 0.25f) : 0.25f;
    if (hasParam("lightColor")) {
        v.lightColor[0] = evalParam("lightColor", 1, 1.0f);
        v.lightColor[1] = evalParam("lightColor", 2, 1.0f);
        v.lightColor[2] = evalParam("lightColor", 3, 1.0f);
    }
    v.rotate = v.hasBlurAmount ? evalParam("rotateBlurDir", 0, 0.0f) : evalParam("rotateWarpDir", 0, 0.0f);
    v.warpRed = v.hasFine ? 1.0f : evalParam("warpRed", 0, 0.5f);
    v.warpGreen = v.hasFine ? 1.0f : evalParam("warpGreen", 0, 0.75f);
    v.warpBlue = v.hasFine ? 1.0f : evalParam("warpBlue", 0, 1.0f);
    v.colorFlag = v.hasFine ? 1.0f : 0.0f;
    v.relX = evalParam("amountRelX", 0, 1.0f);
    v.relY = evalParam("amountRelY", 0, 1.0f);
    v.wrapX = nova_fx::ClampI(static_cast<int>(std::lround(evalParam("wrapX", 0, 2.0f))), 0, 2) + 1;
    v.wrapY = nova_fx::ClampI(static_cast<int>(std::lround(evalParam("wrapY", 0, 2.0f))), 0, 2) + 1;
    v.useFilter = evalParam("useFilter", 0, 1.0f) > 0.5f;

    if (!EnsureNovaTermosTex(st, cw, ch, v.wrapX, v.wrapY)) return nullptr;

    TexBuffer* lumA = AcquireBuffer(st, cw, ch, GL_NEAREST, GL_CLAMP_TO_EDGE, GL_RG32UI, false);
    TexBuffer* lumB = AcquireBuffer(st, cw, ch, GL_NEAREST, GL_CLAMP_TO_EDGE, GL_RG32UI, false);
    TexBuffer* campoBuf = AcquireBuffer(st, cw, ch, GL_NEAREST, GL_CLAMP_TO_EDGE, GL_RG32UI, false);
    if (!lumA || !lumB || !campoBuf) {
        ReleasePoolBuffer(lumA);
        ReleasePoolBuffer(lumB);
        ReleasePoolBuffer(campoBuf);
        return nullptr;
    }

    if (!RunNovaPassToFbo(st, pBrilho, lumA->fbo, cw, ch, cw, ch, {{"uEntrada", chainInBuf->tex}},
                          [&](GLuint p, int&) {
                              SetUniform2i(p, "uOrigem", x0, y0);
                              SetUniform1f(p, "uLimiar", v.bumpsThreshold);
                          })) {
        ReleasePoolBuffer(lumA);
        ReleasePoolBuffer(lumB);
        ReleasePoolBuffer(campoBuf);
        return nullptr;
    }

    const float escala = (std::isfinite(frame.pixelScale) && frame.pixelScale > 0.0f) ? frame.pixelScale : 1.0f;
    const float blurPx = std::max(v.blurLens * escala, 0.0f);
    TexBuffer* curLum = lumA;
    TexBuffer* altLum = lumB;
    if (blurPx > 0.0f) {
        for (int pass = 0; pass < 6; ++pass) {
            const bool vert = (pass >= 3);
            const int qual = pass % 3;
            if (!RunNovaPassToFbo(st, pCaixa, altLum->fbo, cw, ch, cw, ch, {},
                                  [&](GLuint p, int& unit) {
                                      BindTexUnit2D(unit, curLum->tex);
                                      SetUniform1i(p, "uEntradaF", unit++);
                                      SetUniform1i(p, "uVertical", vert ? 1 : 0);
                                      SetUniform1i(p, "uQual", qual);
                                      SetUniform1f(p, "uLargura", blurPx);
                                  })) {
                ReleasePoolBuffer(lumA);
                ReleasePoolBuffer(lumB);
                ReleasePoolBuffer(campoBuf);
                return nullptr;
            }
            std::swap(curLum, altLum);
        }
    }

    const float fineScale = v.fine ? 0.1f : 1.0f;
    const float ganho = 0.4f * static_cast<float>(cw) * (blurPx + static_cast<float>(cw) / 80.0f) * v.amount * fineScale;
    const double rotRad = static_cast<double>(v.rotate) * (3.141592653589793 / 180.0);
    if (!RunNovaPassToFbo(st, pCampo, campoBuf->fbo, cw, ch, cw, ch, {},
                          [&](GLuint p, int& unit) {
                              BindTexUnit2D(unit, curLum->tex);
                              SetUniform1i(p, "uBorrado", unit++);
                              SetUniform1f(p, "uGanho", ganho);
                              SetUniform2f(p, "uRel", v.relX, v.relY);
                              SetUniform2f(p, "uGiro", static_cast<float>(std::cos(rotRad)),
                                           static_cast<float>(std::sin(rotRad)));
                          })) {
        ReleasePoolBuffer(lumA);
        ReleasePoolBuffer(lumB);
        ReleasePoolBuffer(campoBuf);
        return nullptr;
    }
    ReleasePoolBuffer(lumA);
    ReleasePoolBuffer(lumB);

    TexBuffer* satL = nullptr;
    TexBuffer* satY = nullptr;
    if (!BuildNovaSat(st, chainInBuf->tex, x0, y0, cw, ch, satL, satY)) {
        ReleasePoolBuffer(campoBuf);
        return nullptr;
    }

    TexBuffer* outBuf = AcquireBuffer(st, baseW, baseH, GL_LINEAR, GL_CLAMP_TO_EDGE, GL_RGBA8);
    if (!outBuf) {
        ReleasePoolBuffer(campoBuf);
        ReleasePoolBuffer(satL);
        ReleasePoolBuffer(satY);
        return nullptr;
    }

    const float razao = static_cast<float>(ch) / static_cast<float>(std::max(1, cw));
    const float maxNx = static_cast<float>(st.novafx.termosMaxNivelX) - 1.01f;
    const float maxNy = static_cast<float>(st.novafx.termosMaxNivelY) - 1.01f;
    bool ok = false;
    if (v.hasBlurAmount) {
        ok = RunNovaPassToFbo(
            st, pBorrao, outBuf->fbo, baseW, baseH, cw, ch,
            {{"uEntrada", chainInBuf->tex}, {"uCampo", campoBuf->tex}},
            [&](GLuint p, int& unit) {
                SetUniform2i(p, "uOrigem", x0, y0);
                BindTexUnit2D(unit, satL->tex);
                SetUniform1i(p, "uSatL", unit++);
                BindTexUnit2D(unit, satY->tex);
                SetUniform1i(p, "uSatY", unit++);
                BindTexUnit2D(unit, st.novafx.termosTex);
                SetUniform1i(p, "uTermos", unit++);
                SetUniform2f(p, "uPontas", v.warpAmount - 0.5f * v.blurAmount, v.warpAmount + 0.5f * v.blurAmount);
                SetUniform1f(p, "uRazao", razao);
                SetUniform2i(p, "uModo", v.wrapX, v.wrapY);
                SetUniform1i(p, "uSubpixel", v.subpixel ? 1 : 0);
                SetUniform1i(p, "uMaxPassos", 512);
                SetUniform1i(p, "uFiltro", v.useFilter ? 1 : 0);
                SetUniform2f(p, "uMaxNivel", maxNx, maxNy);
            });
    } else if (v.isEmbossGlass) {
        const nova_fx::distort::EmbossGlassUniforms eg = nova_fx::distort::CalcEmbossGlassUniforms(v, cw, ch, escala);
        const int strips = std::clamp((eg.passos + 11) / 12, 1, std::max(1, baseH));
        glUseProgram(pVidro);
        int unit = 0;
        BindTexUnit2D(unit, chainInBuf->tex);
        SetUniform1i(pVidro, "uEntrada", unit++);
        BindTexUnit2D(unit, campoBuf->tex);
        SetUniform1i(pVidro, "uCampo", unit++);
        BindTexUnit2D(unit, satL->tex);
        SetUniform1i(pVidro, "uSatL", unit++);
        BindTexUnit2D(unit, satY->tex);
        SetUniform1i(pVidro, "uSatY", unit++);
        BindTexUnit2D(unit, st.novafx.termosTex);
        SetUniform1i(pVidro, "uTermos", unit++);
        SetUniform2i(pVidro, "uTamanho", cw, ch);
        SetUniform1i(pVidro, "uDePe", 1);
        SetUniform2i(pVidro, "uOrigem", x0, y0);
        SetUniform1f(pVidro, "uRazao", eg.razao);
        SetUniform2i(pVidro, "uModo", v.wrapX, v.wrapY);
        SetUniform1i(pVidro, "uFiltro", v.useFilter ? 1 : 0);
        SetUniform2f(pVidro, "uMaxNivel", maxNx, maxNy);
        SetUniform2f(pVidro, "uPontasT", eg.pontasT[0], eg.pontasT[1]);
        SetUniform1i(pVidro, "uPassos", eg.passos);
        SetUniform3f(pVidro, "uLuz", eg.luz[0], eg.luz[1], eg.luz[2]);
        SetUniform3f(pVidro, "uCorDaLuz", eg.corDaLuz[0], eg.corDaLuz[1], eg.corDaLuz[2]);
        SetUniform2f(pVidro, "uHilight", eg.hilight[0], eg.hilight[1]);
        glDisable(GL_BLEND);
        if (strips <= 1) {
            glDisable(GL_SCISSOR_TEST);
            DrawFullscreen(outBuf->fbo, baseW, baseH, st.vao);
        } else {
            glBindFramebuffer(GL_FRAMEBUFFER, outBuf->fbo);
            glViewport(0, 0, baseW, baseH);
            glBindVertexArray(st.vao);
            glEnable(GL_SCISSOR_TEST);
            for (int s = 0; s < strips; ++s) {
                const int sy0 = (baseH * s) / strips;
                const int sy1 = (baseH * (s + 1)) / strips;
                glScissor(0, sy0, baseW, std::max(0, sy1 - sy0));
                glDrawArrays(GL_TRIANGLES, 0, 3);
                glFlush();
            }
            glDisable(GL_SCISSOR_TEST);
        }
        glUseProgram(0);
        UnbindTexUnits(unit + 4);
        ok = true;
    } else {
        ok = RunNovaPassToFbo(
            st, pWarp, outBuf->fbo, baseW, baseH, cw, ch,
            {{"uEntrada", chainInBuf->tex}, {"uCampo", campoBuf->tex}},
            [&](GLuint p, int& unit) {
                SetUniform2i(p, "uOrigem", x0, y0);
                BindTexUnit2D(unit, satL->tex);
                SetUniform1i(p, "uSatL", unit++);
                BindTexUnit2D(unit, satY->tex);
                SetUniform1i(p, "uSatY", unit++);
                BindTexUnit2D(unit, st.novafx.termosTex);
                SetUniform1i(p, "uTermos", unit++);
                SetUniform4f(p, "uWarp", v.warpRed, v.warpGreen, v.warpBlue, v.colorFlag);
                SetUniform1f(p, "uRazao", razao);
                SetUniform2i(p, "uModo", v.wrapX, v.wrapY);
                SetUniform1i(p, "uFiltro", v.useFilter ? 1 : 0);
                SetUniform2f(p, "uMaxNivel", maxNx, maxNy);
            });
    }
    ReleasePoolBuffer(campoBuf);
    ReleasePoolBuffer(satL);
    ReleasePoolBuffer(satY);
    if (!ok) {
        ReleasePoolBuffer(outBuf);
        return nullptr;
    }
    return outBuf;
}

template <typename EvalFn>
TexBuffer* RunNovaChromab(
    GlRunnerState& st,
    const GlXmlChainItem& item,
    TexBuffer* chainInBuf,
    int baseW,
    int baseH,
    int x0,
    int y0,
    int cw,
    int ch,
    const GlXmlFrameInfo& frame,
    EvalFn&& evalParam) {
    const GLuint pCanais = GetNovaProg(st, "unichromab/canais.frag", "unichromab/canais.frag");
    const GLuint pPolar = GetNovaProg(st, "unichromab/polar_ida.frag", "unichromab/polar_ida.frag");
    const GLuint pCompor = GetNovaProg(st, "unichromab/compor.frag", "unichromab/compor.frag");
    const GLuint pComposto = GetNovaProg(st, "unichromab/composto.frag", "unichromab/composto.frag");
    const GLuint pLente = GetNovaProg(st, "unichromab/lente.frag", "unichromab/lente.frag");
    const GLuint pSaida = GetNovaProg(st, "unichromab/saida.frag", "unichromab/saida.frag");
    if (!pCanais || !pPolar || !pCompor || !pComposto || !pLente || !pSaida) return nullptr;

    nova_fx::chromab::Values v{};
    v.masterDistortion = evalParam("masterDistortion", 0, 1.0f);
    v.masterScale = evalParam("masterScale", 0, 1.0f);
    v.redDistortion = evalParam("redDistortion", 0, 30.0f);
    v.redScale = evalParam("redScale", 0, 1.01f);
    v.greenDistortion = evalParam("greenDistortion", 0, 25.0f);
    v.greenScale = evalParam("greenScale", 0, 1.0f);
    v.blueDistortion = evalParam("blueDistortion", 0, 20.0f);
    v.blueScale = evalParam("blueScale", 0, 0.99f);
    v.lensDistortion = evalParam("lensDistortion", 0, 0.0f);
    v.flatten = evalParam("flatten", 0, 0.0f);
    v.edgeBlur = evalParam("edgeBlur", 0, 1.0f);
    v.radialBlur = evalParam("radialBlur", 0, 3.0f);
    v.edgeRadius = evalParam("edgeRadius", 0, 800.0f);
    v.edgeFalloff = evalParam("edgeFalloff", 0, 800.0f);
    v.aspect = evalParam("aspect", 0, 1.0f);
    v.lensTexture = static_cast<int>(std::lround(evalParam("lensTexture", 0, 1.0f)));
    v.textureAmount = evalParam("textureAmount", 0, 20.0f);
    v.maskRadius = evalParam("maskRadius", 0, 800.0f);
    v.maskFalloff = evalParam("maskFalloff", 0, 800.0f);
    v.textureMask = evalParam("textureMask", 0, 1.0f) > 0.5f;
    v.linkAspect = evalParam("linkAspect", 0, 1.0f) > 0.5f;
    v.maskAspect = evalParam("maskAspect", 0, 1.0f);
    v.stretchMap = evalParam("stretchMap", 0, 1.0f) > 0.5f;

    const float escala = (std::isfinite(frame.pixelScale) && frame.pixelScale > 0.0f) ? frame.pixelScale : 1.0f;
    const nova_fx::chromab::Canais canais = nova_fx::chromab::CalcCanais(v, cw, ch);
    const nova_fx::chromab::Mascaras masc = nova_fx::chromab::CalcMascaras(v, cw, ch, static_cast<double>(escala));

    TexBuffer* canaisBuf = AcquireBuffer(st, cw, ch, GL_NEAREST, GL_CLAMP_TO_EDGE, GL_RGBA8, false);
    if (!canaisBuf) return nullptr;

    float lenteA[12]{};
    float lenteB[9]{};
    for (int i = 0; i < 3; ++i) {
        std::memcpy(lenteA + i * 4, canais.lentes[i].a, sizeof(float) * 4);
        std::memcpy(lenteB + i * 3, canais.lentes[i].b, sizeof(float) * 3);
    }
    if (!RunNovaPassToFbo(
            st, pCanais, canaisBuf->fbo, cw, ch, cw, ch,
            {{"uEntrada", chainInBuf->tex}},
            [&](GLuint p, int&) {
                SetUniform2i(p, "uOrigem", x0, y0);
                SetUniform3i(p, "uAtivo", canais.ligado[0] ? 1 : 0, canais.ligado[1] ? 1 : 0, canais.ligado[2] ? 1 : 0);
                SetUniform3f(p, "uInvEscala", canais.invEscala[0], canais.invEscala[1], canais.invEscala[2]);
                SetUniform4fv(p, "uLenteA[0]", 3, lenteA);
                SetUniform3fv(p, "uLenteB[0]", 3, lenteB);
            })) {
        ReleasePoolBuffer(canaisBuf);
        return nullptr;
    }

    TexBuffer* polarBlur = nullptr;
    if (std::abs(v.radialBlur) > 0.0f) {
        TexBuffer* polarIda = AcquireBuffer(st, cw, ch, GL_NEAREST, GL_CLAMP_TO_EDGE, GL_RGBA16F, false);
        if (!polarIda || !RunNovaPassToFbo(
                st, pPolar, polarIda->fbo, cw, ch, cw, ch,
                {{"uEntrada", canaisBuf->tex}},
                [&](GLuint p, int&) {
                    SetUniform4fv(p, "uMascA", 1, masc.borda.a);
                    SetUniform4fv(p, "uMascB", 1, masc.borda.b);
                    SetUniform4fv(p, "uMascC", 1, masc.borda.c);
                })) {
            ReleasePoolBuffer(polarIda);
            ReleasePoolBuffer(canaisBuf);
            return nullptr;
        }
        polarBlur = RunNovaPiramide(st, polarIda->tex, cw, ch, v.radialBlur, false, true, "unichromab/");
        if (!polarBlur) {
            polarBlur = polarIda;
        } else {
            ReleasePoolBuffer(polarIda);
        }
    }

    TexBuffer* layerTexBuf = nullptr;
    GLuint texLayerId = st.transparentFallbackTex;
    int texLayerW = 1, texLayerH = 1;
    bool hasTextureLayer = false;
    if (v.lensTexture == 2 && std::abs(v.textureAmount) > 1e-5f) {
        auto ltIt = item.layerTextures.find("textureLayer");
        if (ltIt != item.layerTextures.end() && ltIt->second) {
            GrBackendTexture layerBackendTex;
            GrGLTextureInfo layerGlInfo{};
            if (SkImages::GetBackendTextureFromImage(ltIt->second, &layerBackendTex, false) &&
                GrBackendTextures::GetGLTextureInfo(layerBackendTex, &layerGlInfo) &&
                layerGlInfo.fID != 0) {
                texLayerW = std::max(1, ltIt->second->width());
                texLayerH = std::max(1, ltIt->second->height());
                layerTexBuf = AcquireBuffer(st, texLayerW, texLayerH, GL_LINEAR, GL_CLAMP_TO_EDGE, GL_RGBA8);
                if (layerTexBuf) {
                    glUseProgram(st.unpremulProg);
                    glActiveTexture(GL_TEXTURE0);
                    glBindTexture(GL_TEXTURE_2D, layerGlInfo.fID);
                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
                    glUniform1i(st.unpremulTexLoc, 0);
                    DrawFullscreen(layerTexBuf->fbo, texLayerW, texLayerH, st.vao);
                    glBindTexture(GL_TEXTURE_2D, 0);
                    glUseProgram(0);
                    texLayerId = layerTexBuf->tex;
                    hasTextureLayer = true;
                }
            }
        }
    }

    const bool comEdgeBlur = (v.edgeBlur > 0.0f);
    TexBuffer* comporBuf = AcquireBuffer(st, cw, ch, GL_NEAREST, GL_CLAMP_TO_EDGE, GL_RGBA16F, false);
    if (!comporBuf || !RunNovaPassToFbo(
            st, pCompor, comporBuf->fbo, cw, ch, cw, ch,
            {{"uEntrada", canaisBuf->tex},
             {"uPolar", polarBlur ? polarBlur->tex : canaisBuf->tex},
             {"uTextura", texLayerId}},
            [&](GLuint p, int&) {
                SetUniform1i(p, "uRadial", polarBlur ? 1 : 0);
                SetUniform2i(p, "uOrigemTextura", 0, 0);
                SetUniform2f(p, "uTamanhoBuffer", static_cast<float>(texLayerW), static_cast<float>(texLayerH));
                SetUniform1i(p, "uComTextura", hasTextureLayer ? 1 : 0);
                SetUniform1i(p, "uMascaraDaTextura", v.textureMask ? 1 : 0);
                SetUniform1f(p, "uQuantidade", v.textureAmount * 0.01f);
                SetUniform1i(p, "uPreparaComposto", comEdgeBlur ? 1 : 0);
                SetUniform4fv(p, "uMascA", 1, masc.borda.a);
                SetUniform4fv(p, "uMascB", 1, masc.borda.b);
                SetUniform4fv(p, "uMascC", 1, masc.borda.c);
                SetUniform4fv(p, "uTexA", 1, masc.textura.a);
                SetUniform4fv(p, "uTexB", 1, masc.textura.b);
                SetUniform4fv(p, "uTexC", 1, masc.textura.c);
            })) {
        ReleasePoolBuffer(comporBuf);
        ReleasePoolBuffer(layerTexBuf);
        ReleasePoolBuffer(polarBlur);
        ReleasePoolBuffer(canaisBuf);
        return nullptr;
    }
    ReleasePoolBuffer(layerTexBuf);
    ReleasePoolBuffer(polarBlur);
    ReleasePoolBuffer(canaisBuf);

    TexBuffer* curBuf = comporBuf;
    if (comEdgeBlur) {
        std::vector<float> raios;
        nova_fx::chromab::RaiosDoComposto(v.edgeBlur * 0.5f, 5, 1.0f, raios);
        std::vector<TexBuffer*> levels{curBuf};
        for (float r : raios) {
            if (r > 0.0f) {
                TexBuffer* next = RunNovaPiramide(st, levels.back()->tex, cw, ch, r, true, true, "unichromab/");
                levels.push_back(next ? next : levels.back());
            }
        }
        while (levels.size() < 5) {
            levels.push_back(levels.back());
        }
        TexBuffer* compostoBuf = AcquireBuffer(st, cw, ch, GL_NEAREST, GL_CLAMP_TO_EDGE, GL_RGBA16F, false);
        if (!compostoBuf || !RunNovaPassToFbo(
                st, pComposto, compostoBuf->fbo, cw, ch, cw, ch,
                {{"uEntrada", levels[0]->tex},
                 {"uN1", levels[1]->tex},
                 {"uN2", levels[2]->tex},
                 {"uN3", levels[3]->tex},
                 {"uN4", levels[4]->tex}},
                [&](GLuint p, int&) {
                    SetUniform4fv(p, "uMascA", 1, masc.borda.a);
                    SetUniform4fv(p, "uMascB", 1, masc.borda.b);
                    SetUniform4fv(p, "uMascC", 1, masc.borda.c);
                })) {
            ReleasePoolBuffer(compostoBuf);
            for (TexBuffer* lb : levels) {
                if (lb && lb->inUse) {
                    TexBuffer* tmp = lb;
                    ReleasePoolBuffer(tmp);
                }
            }
            return nullptr;
        }
        for (TexBuffer* lb : levels) {
            if (lb && lb->inUse) {
                TexBuffer* tmp = lb;
                ReleasePoolBuffer(tmp);
            }
        }
        curBuf = compostoBuf;
    }

    if (v.lensDistortion != 0.0f || v.flatten != 0.0f) {
        const nova_fx::chromab::Lente lens = nova_fx::chromab::CalcLente(v.lensDistortion, v.flatten, cw, ch, 1.0);
        TexBuffer* lenteBuf = AcquireBuffer(st, cw, ch, GL_NEAREST, GL_CLAMP_TO_EDGE, GL_RGBA16F, false);
        if (!lenteBuf || !RunNovaPassToFbo(
                st, pLente, lenteBuf->fbo, cw, ch, cw, ch,
                {{"uEntrada", curBuf->tex}},
                [&](GLuint p, int&) {
                    SetUniform4fv(p, "uLenteA", 1, lens.a);
                    SetUniform3fv(p, "uLenteB", 1, lens.b);
                })) {
            ReleasePoolBuffer(lenteBuf);
            ReleasePoolBuffer(curBuf);
            return nullptr;
        }
        ReleasePoolBuffer(curBuf);
        curBuf = lenteBuf;
    }

    TexBuffer* outBuf = AcquireBuffer(st, baseW, baseH, GL_LINEAR, GL_CLAMP_TO_EDGE, GL_RGBA8);
    if (!outBuf || !RunNovaPassToFbo(
            st, pSaida, outBuf->fbo, baseW, baseH, cw, ch,
            {{"uEntrada", curBuf->tex}, {"uOriginal8", chainInBuf->tex}},
            [&](GLuint p, int&) { SetUniform2i(p, "uOrigem", x0, y0); })) {
        ReleasePoolBuffer(outBuf);
        ReleasePoolBuffer(curBuf);
        return nullptr;
    }
    ReleasePoolBuffer(curBuf);
    return outBuf;
}

template <typename EvalFn, typename HasFn>
TexBuffer* RunNovaWarpBubble(
    GlRunnerState& st,
    const GlXmlEffectDef& def,
    TexBuffer* chainInBuf,
    int baseW,
    int baseH,
    int x0,
    int y0,
    int cw,
    int ch,
    const GlXmlFrameInfo& frame,
    EvalFn&& evalParam,
    HasFn&& hasParam) {
    const GLuint hashTex = EnsureNovaHashRuidoTex(st);
    const GLuint pGrade = GetNovaProg(st, "swarpbubble/grade.frag", "swarpbubble/grade.frag");
    const GLuint pAmplia = GetNovaProg(st, "swarpbubble/amplia.frag", "swarpbubble/amplia.frag");
    const GLuint pFinalX = GetNovaProg(st, "swarpbubble/finalx.frag", "swarpbubble/finalx.frag");
    const GLuint pWarp = GetNovaProg(st, "swarpbubble/warp.frag", "swarpbubble/warp.frag");
    if (!hashTex || !pGrade || !pAmplia || !pFinalX || !pWarp) return nullptr;

    int fonte = 0;  // 0=bubble, 1=waves, 2=corner-pin, 3=puddle, 4=transform, 5=vortex, 6=fisheye, 7=polar, 8=magnify
    if (def.id == "nova.effect.swarpwaves") fonte = 1;
    else if (def.id == "nova.effect.swarpcornerpin") fonte = 2;
    else if (def.id == "nova.effect.swarppuddle") fonte = 3;
    else if (def.id == "nova.effect.swarptransform") fonte = 4;
    else if (def.id == "nova.effect.swarpvortex") fonte = 5;
    else if (def.id == "nova.effect.swarpfisheye") fonte = 6;
    else if (def.id == "nova.effect.swarppolar") fonte = 7;
    else if (def.id == "nova.effect.swarpmagnify") fonte = 8;

    const int defWrapX = (fonte == 7) ? 1 : ((fonte == 2 || fonte == 4) ? 0 : 2);
    const int defWrapY = (fonte == 7 || fonte == 2 || fonte == 4) ? 0 : 2;
    const int wrapX = nova_fx::ClampI(static_cast<int>(std::lround(evalParam("wrapX", 0, static_cast<float>(defWrapX)))), 0, 2) + 1;
    const int wrapY = nova_fx::ClampI(static_cast<int>(std::lround(evalParam("wrapY", 0, static_cast<float>(defWrapY)))), 0, 2) + 1;
    const bool useFilter = evalParam("useFilter", 0, 1.0f) > 0.5f;
    if (!EnsureNovaTermosTex(st, cw, ch, wrapX, wrapY)) return nullptr;

    const double escala = (std::isfinite(frame.pixelScale) && frame.pixelScale > 0.0) ? static_cast<double>(frame.pixelScale) : 1.0;
    const double timeSec = static_cast<double>(frame.localTimeMs) * 0.001;
    const float razao = static_cast<float>(ch) / static_cast<float>(std::max(1, cw));
    const float maxNx = static_cast<float>(st.novafx.termosMaxNivelX) - 1.01f;
    const float maxNy = static_cast<float>(st.novafx.termosMaxNivelY) - 1.01f;

    TexBuffer* finalXBuf = nullptr;
    float zDist = 1.0f;
    float cosRot = 1.0f, sinRot = 0.0f;
    nova_fx::warpbubble::Onda onda{};
    nova_fx::warpbubble::Pino pino{};
    nova_fx::warpbubble::Poca poca{};
    nova_fx::warpbubble::RadialRes radial{};
    float trArr[20]{};
    GLuint posYTex = 0;

    if (fonte == 0) {
        nova_fx::warpbubble::BubbleValues bv{};
        bv.amplitude = evalParam("amplitude", 0, 0.25f);
        bv.frequency = evalParam("frequency", 0, 16.0f);
        bv.frequencyRelX = evalParam("frequencyRelX", 0, 1.0f);
        bv.octaves = evalParam("octaves", 0, 1.0f);
        bv.seed = evalParam("seed", 0, 0.23f);
        bv.rotateWarpDir = evalParam("rotateWarpDir", 0, 0.0f);
        bv.shiftStartX = evalParam("shiftStartX", 0, 0.0f);
        bv.shiftStartY = evalParam("shiftStartY", 0, 0.0f);
        bv.shiftSpeedX = evalParam("shiftSpeedX", 0, 96.0f);
        bv.shiftSpeedY = evalParam("shiftSpeedY", 0, 0.0f);
        bv.zDist = evalParam("zDist", 0, 1.0f);

        const nova_fx::warpbubble::Piramide pir = nova_fx::warpbubble::CalcPiramide(bv, cw, ch, timeSec, escala);
        const GLuint posXTex = UploadNova1DFloatTex(st.novafx.posXTex, st.novafx.posXW, pir.posX);
        posYTex = UploadNova1DFloatTex(st.novafx.posYTex, st.novafx.posYH, pir.posY);
        if (!posXTex || !posYTex) return nullptr;

        TexBuffer* gradeBuf = AcquireBuffer(st, pir.nx, pir.ny, GL_NEAREST, GL_CLAMP_TO_EDGE, GL_RG32UI, false);
        if (!gradeBuf || !RunNovaPassToFbo(
                st, pGrade, gradeBuf->fbo, pir.nx, pir.ny, cw, ch, {},
                [&](GLuint p, int& unit) {
                    BindTexUnit2D(unit, hashTex);
                    SetUniform1i(p, "uHash", unit++);
                    SetUniform2i(p, "uOrigemGrade", pir.ix, pir.iy);
                    SetUniform1i(p, "uSemente", pir.seedInt);
                })) {
            ReleasePoolBuffer(gradeBuf);
            return nullptr;
        }

        int curW = pir.nx;
        int curH = pir.ny;
        for (const nova_fx::warpbubble::Passo& step : pir.passos) {
            const int prevW = curW;
            TexBuffer* next = AcquireBuffer(st, step.w, step.h, GL_NEAREST, GL_CLAMP_TO_EDGE, GL_RG32UI, false);
            const float octPeso = (step.octave >= 0) ? std::ldexp(1.0f, -step.octave) : 1.0f;
            if (!next || !RunNovaPassToFbo(
                    st, pAmplia, next->fbo, step.w, step.h, cw, ch, {},
                    [&](GLuint p, int& unit) {
                        BindTexUnit2D(unit, hashTex);
                        SetUniform1i(p, "uHash", unit++);
                        BindTexUnit2D(unit, gradeBuf->tex);
                        SetUniform1i(p, "uGrade", unit++);
                        SetUniform2i(p, "uAmplia", step.w > prevW ? 1 : 0, step.h > curH ? 1 : 0);
                        SetUniform2i(p, "uDesl", step.parX, step.parY);
                        SetUniform2i(p, "uOrigemGrade", step.iniX, step.iniY);
                        SetUniform1i(p, "uSemente", pir.seedInt);
                        SetUniform1i(p, "uOitava", step.octave);
                        SetUniform1f(p, "uPesoOitava", octPeso);
                    })) {
                ReleasePoolBuffer(next);
                ReleasePoolBuffer(gradeBuf);
                return nullptr;
            }
            ReleasePoolBuffer(gradeBuf);
            gradeBuf = next;
            curW = step.w;
            curH = step.h;
        }

        finalXBuf = AcquireBuffer(st, cw, curH, GL_NEAREST, GL_CLAMP_TO_EDGE, GL_RG32UI, false);
        if (!finalXBuf || !RunNovaPassToFbo(
                st, pFinalX, finalXBuf->fbo, cw, curH, cw, ch, {},
                [&](GLuint p, int& unit) {
                    BindTexUnit2D(unit, gradeBuf->tex);
                    SetUniform1i(p, "uGrade", unit++);
                    BindTexUnit2D(unit, posXTex);
                    SetUniform1i(p, "uPos", unit++);
                    SetUniform1f(p, "uEscala", pir.ampNivel);
                })) {
            ReleasePoolBuffer(finalXBuf);
            ReleasePoolBuffer(gradeBuf);
            return nullptr;
        }
        ReleasePoolBuffer(gradeBuf);
        zDist = pir.zDist;
        cosRot = pir.cosRot;
        sinRot = pir.sinRot;
    } else if (fonte == 1) {
        zDist = evalParam("zDist", 0, 1.0f);
        onda = nova_fx::warpbubble::CalcOnda(
            zDist,
            evalParam("angle", 0, -45.0f),
            evalParam("displaceAngle", 0, -90.0f),
            evalParam("amplitude", 0, 0.09999084f),
            evalParam("frequency", 0, 8.0f),
            evalParam("phaseStart", 0, 0.0f),
            evalParam("phaseSpeed", 0, 0.0f),
            timeSec);
    } else if (fonte == 2) {
        static constexpr double kDefCorners[4][2] = {
            {0.09, 0.41}, {0.69, 0.11}, {0.22, 0.79}, {0.80, 0.82}
        };
        const char* names[4] = {"corner1", "corner2", "corner3", "corner4"};
        double dst[4][2]{};
        for (int i = 0; i < 4; ++i) {
            if (hasParam(names[i])) {
                dst[i][0] = static_cast<double>(evalParam(names[i], 0, static_cast<float>(kDefCorners[i][0])));
                dst[i][1] = static_cast<double>(evalParam(names[i], 1, static_cast<float>(kDefCorners[i][1])));
            } else {
                dst[i][0] = kDefCorners[i][0];
                dst[i][1] = kDefCorners[i][1];
            }
        }
        pino = nova_fx::warpbubble::CalcPino(cw, ch, dst, evalParam("bulgeX", 0, 0.0f), evalParam("bulgeY", 0, 0.0f));
        if (!pino.valid) return nullptr;
    } else if (fonte == 3) {
        const float cx = hasParam("center") ? evalParam("center", 0, 0.5f) : 0.5f;
        const float cy = hasParam("center") ? evalParam("center", 1, 0.5f) : 0.5f;
        zDist = evalParam("zDist", 0, 1.0f);
        poca = nova_fx::warpbubble::CalcPoca(
            cw, ch, cx, cy,
            evalParam("relHeight", 0, 0.75f),
            evalParam("rotatePuddle", 0, 0.0f),
            zDist,
            evalParam("frequency", 0, 8.0f),
            evalParam("phaseStart", 0, 0.0f),
            evalParam("phaseSpeed", 0, 1.0f),
            evalParam("innerRadius", 0, 0.0f),
            evalParam("innerSoftness", 0, 96.0f),
            evalParam("outerRadius", 0, 1344.0f),
            evalParam("outerSoftness", 0, 403.2f),
            evalParam("amplitude", 0, 0.09999084f),
            timeSec, escala);
    } else if (fonte == 4) {
        const float sx = hasParam("shift") ? evalParam("shift", 0, 0.5f) : 0.5f;
        const float sy = hasParam("shift") ? evalParam("shift", 1, 0.5f) : 0.5f;
        nova_fx::warpbubble::CalcTransformacao(
            cw, ch,
            evalParam("scaleX", 0, 1.0f),
            evalParam("scaleY", 0, 1.0f),
            sx, sy,
            evalParam("zDist", 0, 1.0f),
            evalParam("rotate", 0, 0.0f),
            evalParam("swivel", 0, 0.0f),
            evalParam("tilt", 0, 0.0f),
            evalParam("perspectiveAmount", 0, 1.0f),
            evalParam("shearX", 0, 0.0f),
            evalParam("shearY", 0, 0.0f),
            nova_fx::ClampI(static_cast<int>(std::lround(evalParam("wrapX", 0, 0.0f))), 0, 2),
            nova_fx::ClampI(static_cast<int>(std::lround(evalParam("wrapY", 0, 0.0f))), 0, 2),
            trArr);
    } else {
        nova_fx::warpbubble::RadialParams rp{};
        rp.centerX = hasParam("center") ? evalParam("center", 0, 0.5f) : 0.5f;
        rp.centerY = hasParam("center") ? evalParam("center", 1, 0.5f) : 0.5f;
        if (fonte == 5) {
            rp.vortexStart = evalParam("vortexStart", 0, -36.0f);
            rp.vortexSpeed = evalParam("vortexSpeed", 0, 0.0f);
            rp.angleOffset = evalParam("angleOffset", 0, 0.0f);
            rp.zDist = evalParam("zDist", 0, 1.0f);
            rp.innerRadius = evalParam("innerRadius", 0, 40.32f);
        } else if (fonte == 6) {
            rp.amount = evalParam("amount", 0, 1.0f);
            rp.zDist = evalParam("zDist", 0, 1.0f);
            rp.rotate = evalParam("rotate", 0, 0.0f);
            rp.shiftOrigX = evalParam("shiftOrigX", 0, 0.0f);
            rp.shiftOrigY = evalParam("shiftOrigY", 0, 0.0f);
        } else if (fonte == 7) {
            rp.angle = evalParam("angle", 0, 0.0f);
            rp.angleRepeats = evalParam("angleRepeats", 0, 1.0f);
            rp.stretchX = evalParam("stretchX", 0, 1.0f);
            rp.stretchY = evalParam("stretchY", 0, 1.0f);
            rp.innerRadius = evalParam("innerRadius", 0, 26.88f);
            rp.outerRadius = evalParam("outerRadius", 0, 806.4f);
        } else {
            rp.amount = evalParam("amount", 0, 2.0f);
            rp.magnifyRelX = evalParam("magnifyRelX", 0, 1.0f);
            rp.magnifyRelY = evalParam("magnifyRelY", 0, 1.0f);
            rp.lensRadius = evalParam("lensRadius", 0, 384.0f);
            rp.edgeWidth = evalParam("edgeWidth", 0, 0.5f);
            rp.relHeight = evalParam("relHeight", 0, 1.0f);
            rp.relWidth = evalParam("relWidth", 0, 1.0f);
            rp.rotate = evalParam("rotate", 0, 0.0f);
            rp.edgeShape = evalParam("edgeShape", 0, 1.0f);
        }
        radial = nova_fx::warpbubble::CalcRadial(fonte, rp, cw, ch, timeSec, escala);
    }

    TexBuffer* satL = nullptr;
    TexBuffer* satY = nullptr;
    if (!BuildNovaSat(st, chainInBuf->tex, x0, y0, cw, ch, satL, satY)) {
        ReleasePoolBuffer(finalXBuf);
        return nullptr;
    }

    TexBuffer* outBuf = AcquireBuffer(st, baseW, baseH, GL_LINEAR, GL_CLAMP_TO_EDGE, GL_RGBA8);
    if (!outBuf || !RunNovaPassToFbo(
            st, pWarp, outBuf->fbo, baseW, baseH, cw, ch,
            {{"uEntrada", chainInBuf->tex}},
            [&](GLuint p, int& unit) {
                SetUniform2i(p, "uOrigem", x0, y0);
                BindTexUnit2D(unit, satL->tex);
                SetUniform1i(p, "uSatL", unit++);
                BindTexUnit2D(unit, satY->tex);
                SetUniform1i(p, "uSatY", unit++);
                BindTexUnit2D(unit, st.novafx.termosTex);
                SetUniform1i(p, "uTermos", unit++);
                if (finalXBuf) {
                    BindTexUnit2D(unit, finalXBuf->tex);
                    SetUniform1i(p, "uFinalX", unit++);
                    BindTexUnit2D(unit, posYTex);
                    SetUniform1i(p, "uPosY", unit++);
                }
                SetUniform2f(p, "uGiro", cosRot, sinRot);
                SetUniform1f(p, "uZ", zDist);
                SetUniform1f(p, "uRazao", razao);
                SetUniform2i(p, "uModo", wrapX, wrapY);
                SetUniform1i(p, "uFiltro", useFilter ? 1 : 0);
                SetUniform2f(p, "uMaxNivel", maxNx, maxNy);
                SetUniform1i(p, "uFonte", fonte);
                SetUniform4f(p, "uOnda", onda.dirX, onda.dirY, onda.dispX, onda.dispY);
                SetUniform2f(p, "uOndaF", onda.freq, onda.phase);
                SetUniformMatrix3fv(p, "uPino", pino.hom);
                SetUniform2f(p, "uBulge", pino.bulgeX, pino.bulgeY);
                SetUniform4f(p, "uPoca", poca.cx, poca.cy, poca.cosRot, poca.sinRot);
                SetUniform4f(p, "uPoca2", poca.zDist, poca.zY, poca.freq, poca.phase);
                SetUniform4f(p, "uPoca3", poca.ini, poca.kIni, poca.fim, poca.kFim);
                SetUniform1f(p, "uPocaAmp", poca.amp);
                SetUniform4f(p, "uRad", radial.rad[0], radial.rad[1], radial.rad[2], radial.rad[3]);
                SetUniform4f(p, "uRad2", radial.rad2[0], radial.rad2[1], radial.rad2[2], radial.rad2[3]);
                SetUniform4f(p, "uRad3", radial.rad3[0], radial.rad3[1], radial.rad3[2], radial.rad3[3]);
                SetUniform1fv(p, "uTr[0]", 20, trArr);
            })) {
        ReleasePoolBuffer(outBuf);
        ReleasePoolBuffer(finalXBuf);
        ReleasePoolBuffer(satL);
        ReleasePoolBuffer(satY);
        return nullptr;
    }
    ReleasePoolBuffer(finalXBuf);
    ReleasePoolBuffer(satL);
    ReleasePoolBuffer(satY);
    return outBuf;
}

template <typename EvalFn>
TexBuffer* RunNovaJpegDamage(
    GlRunnerState& st,
    TexBuffer* chainInBuf,
    int baseW,
    int baseH,
    int x0,
    int y0,
    int cw,
    int ch,
    const GlXmlFrameInfo& frame,
    EvalFn&& evalParam) {
    const char* names[2] = {"plano.frag", "fdct_lin.frag"};
    (void)names;
    const GLuint pPlano[2] = {
        GetNovaProg(st, "sjpegdamage/plano.frag", "sjpegdamage/plano.frag"),
        GetNovaProg(st, "sjpegdamage/plano.frag#c", "sjpegdamage/plano.frag")
    };
    const GLuint pFdctLin[2] = {
        GetNovaProg(st, "sjpegdamage/fdct_lin.frag", "sjpegdamage/fdct_lin.frag"),
        GetNovaProg(st, "sjpegdamage/fdct_lin.frag#c", "sjpegdamage/fdct_lin.frag")
    };
    const GLuint pFdctCol[2] = {
        GetNovaProg(st, "sjpegdamage/fdct_col.frag", "sjpegdamage/fdct_col.frag"),
        GetNovaProg(st, "sjpegdamage/fdct_col.frag#c", "sjpegdamage/fdct_col.frag")
    };
    const GLuint pIdctCol[2] = {
        GetNovaProg(st, "sjpegdamage/idct_col.frag", "sjpegdamage/idct_col.frag"),
        GetNovaProg(st, "sjpegdamage/idct_col.frag#c", "sjpegdamage/idct_col.frag")
    };
    const GLuint pIdctLin[2] = {
        GetNovaProg(st, "sjpegdamage/idct_lin.frag", "sjpegdamage/idct_lin.frag"),
        GetNovaProg(st, "sjpegdamage/idct_lin.frag#c", "sjpegdamage/idct_lin.frag")
    };
    const GLuint pSaida = GetNovaProg(st, "sjpegdamage/saida.frag", "sjpegdamage/saida.frag");
    if (!pPlano[0] || !pPlano[1] || !pFdctLin[0] || !pFdctLin[1] ||
        !pFdctCol[0] || !pFdctCol[1] || !pIdctCol[0] || !pIdctCol[1] ||
        !pIdctLin[0] || !pIdctLin[1] || !pSaida) {
        return nullptr;
    }

    nova_fx::jpegdamage::Values v{};
    v.quality = evalParam("quality", 0, 0.1f);
    v.resFactor = nova_fx::ClampI(static_cast<int>(std::floor(evalParam("resFactor", 0, 1.0f) + 0.5f)), 1, 4096);
    v.resRelX = evalParam("resRelX", 0, 1.0f);
    v.allFreqScale = evalParam("allFreqScale", 0, 1.0f);
    v.xFreqScale = evalParam("xFreqScale", 0, 1.0f);
    v.yFreqScale = evalParam("yFreqScale", 0, 1.0f);
    v.lowFreqScale = evalParam("lowFreqScale", 0, 1.0f);
    v.midFreqScale = evalParam("midFreqScale", 0, 1.0f);
    v.highFreqScale = evalParam("highFreqScale", 0, 1.0f);
    v.affectLuma = evalParam("affectLuma", 0, 1.0f);
    v.affectChroma = evalParam("affectChroma", 0, 0.5f);
    v.errorRate = evalParam("errorRate", 0, 0.0f);
    v.errBlockDensity = evalParam("errBlockDensity", 0, 0.75f);
    v.errorAmp = evalParam("errorAmp", 0, 1.0f);
    v.errorCoherence = evalParam("errorCoherence", 0, 1.0f);
    v.jitterFrames = static_cast<int>(evalParam("jitterFrames", 0, 1.0f));
    v.randSeed = evalParam("randSeed", 0, 0.123f);
    v.scaleLights = evalParam("scaleLights", 0, 1.0f);
    v.offsetDarks = evalParam("offsetDarks", 0, 0.0f);
    v.saturation = evalParam("saturation", 0, 1.0f);

    const double fps = (frame.fps > 1.0f) ? static_cast<double>(frame.fps) : 30.0;
    const int64_t framePeriodUs = static_cast<int64_t>(std::llround(1000000.0 / fps));
    const int64_t timeUs = static_cast<int64_t>(std::llround(static_cast<double>(frame.localTimeMs) * 1000.0));
    const int64_t quadro = nova_fx::jpegdamage::Quadro(timeUs, framePeriodUs);
    const nova_fx::jpegdamage::Plano plano = nova_fx::jpegdamage::CalcPlano(v, cw, ch);

    GLuint erroTex[2]{};
    if (plano.comErros) {
        if (!EnsureNovaHashRuidoCpu(st)) return nullptr;
        const nova_fx::jpegdamage::ChaveDosErros chave = nova_fx::jpegdamage::CalcChaveDosErros(v, plano, quadro);
        NovaFxState& nf = st.novafx;
        const bool sameKey = nf.hasJpegChave && (chave == nf.jpegLastChave) &&
                             nf.jpegErrosLumaTex && nf.jpegErrosCromaTex &&
                             nf.jpegErrosW == plano.larguraY && nf.jpegErrosH == plano.alturaY;
        if (!sameKey) {
            std::vector<int32_t> lumaErrs, cromaErrs;
            nova_fx::jpegdamage::GerarErros(v, plano, quadro, nf.hashRuidoCpu, lumaErrs, cromaErrs);
            const int lW = plano.larguraY;
            const int lH = plano.alturaY;
            const int cW = lW / 2;
            const int cH = lH / 2;
            auto uploadErr = [&](GLuint& tid, bool isCroma, int w, int h, const int32_t* data) -> bool {
                const bool needRealloc = (tid == 0 || nf.jpegErrosW != lW || nf.jpegErrosH != lH);
                if (tid == 0) {
                    glGenTextures(1, &tid);
                    if (tid == 0) return false;
                    glBindTexture(GL_TEXTURE_2D, tid);
                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
                } else {
                    glBindTexture(GL_TEXTURE_2D, tid);
                }
                const GLint intFmt = isCroma ? GL_RG32I : GL_R32I;
                const GLenum pixFmt = isCroma ? GL_RG_INTEGER : GL_RED_INTEGER;
                if (needRealloc) {
                    glTexImage2D(GL_TEXTURE_2D, 0, intFmt, w, h, 0, pixFmt, GL_INT, data);
                } else {
                    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, h, pixFmt, GL_INT, data);
                }
                glBindTexture(GL_TEXTURE_2D, 0);
                return true;
            };
            if (!uploadErr(nf.jpegErrosLumaTex, false, lW, lH, lumaErrs.data()) ||
                !uploadErr(nf.jpegErrosCromaTex, true, cW, cH, cromaErrs.data())) {
                return nullptr;
            }
            nf.jpegErrosW = lW;
            nf.jpegErrosH = lH;
            nf.jpegLastChave = chave;
            nf.hasJpegChave = true;
        }
        erroTex[0] = nf.jpegErrosLumaTex;
        erroTex[1] = nf.jpegErrosCromaTex;
    } else {
        erroTex[0] = EnsureNovaJpegDummyTex(st, false);
        erroTex[1] = EnsureNovaJpegDummyTex(st, true);
        if (!erroTex[0] || !erroTex[1]) return nullptr;
    }

    auto setCommon = [&](GLuint p) {
        SetUniform2i(p, "uTamanho", cw, ch);
        SetUniform2i(p, "uOrigem", x0, y0);
        SetUniform1i(p, "uDePe", 1);
        SetUniform2i(p, "uPasso", plano.passoX, plano.passoY);
        SetUniform2i(p, "uReduzida", plano.larguraReduzida, plano.alturaReduzida);
        SetUniform4i(p, "uFaixaY0", plano.faixaY0[0], plano.faixaY0[1], plano.faixaY0[2], plano.faixaY0[3]);
        SetUniform4i(p, "uFaixaH", plano.faixaH[0], plano.faixaH[1], plano.faixaH[2], plano.faixaH[3]);
        SetUniform4i(p, "uFaixaT", plano.faixaT[0], plano.faixaT[1], plano.faixaT[2], plano.faixaT[3]);
    };

    TexBuffer* sampOut[2]{nullptr, nullptr};
    for (int chIdx = 0; chIdx < 2; ++chIdx) {
        const bool isCroma = (chIdx == 1);
        const int pw = isCroma ? (plano.larguraY / 2) : plano.larguraY;
        const int ph = isCroma ? (plano.alturaY / 2) : plano.alturaY;
        const GLenum byteFmt = isCroma ? GL_RG8UI : GL_R8UI;
        const GLenum intFmt = isCroma ? GL_RG32I : GL_R32I;

        TexBuffer* pBuf = AcquireBuffer(st, pw, ph, GL_NEAREST, GL_CLAMP_TO_EDGE, byteFmt, false);
        TexBuffer* linBuf = AcquireBuffer(st, pw, ph, GL_NEAREST, GL_CLAMP_TO_EDGE, intFmt, false);
        TexBuffer* colBuf = AcquireBuffer(st, pw, ph, GL_NEAREST, GL_CLAMP_TO_EDGE, intFmt, false);
        TexBuffer* iColBuf = AcquireBuffer(st, pw, ph, GL_NEAREST, GL_CLAMP_TO_EDGE, intFmt, false);
        TexBuffer* iLinBuf = AcquireBuffer(st, pw, ph, GL_NEAREST, GL_CLAMP_TO_EDGE, byteFmt, false);
        if (!pBuf || !linBuf || !colBuf || !iColBuf || !iLinBuf) {
            ReleasePoolBuffer(pBuf);
            ReleasePoolBuffer(linBuf);
            ReleasePoolBuffer(colBuf);
            ReleasePoolBuffer(iColBuf);
            ReleasePoolBuffer(iLinBuf);
            ReleasePoolBuffer(sampOut[0]);
            return nullptr;
        }

        const bool okP =
            RunNovaPassToFbo(st, pPlano[chIdx], pBuf->fbo, pw, ph, cw, ch, {{"uEntrada", chainInBuf->tex}},
                             [&](GLuint p, int&) { setCommon(p); }) &&
            RunNovaPassToFbo(st, pFdctLin[chIdx], linBuf->fbo, pw, ph, cw, ch, {},
                             [&](GLuint p, int& unit) {
                                 BindTexUnit2D(unit, pBuf->tex);
                                 SetUniform1i(p, "uPlano", unit++);
                                 setCommon(p);
                             }) &&
            RunNovaPassToFbo(st, pFdctCol[chIdx], colBuf->fbo, pw, ph, cw, ch, {},
                             [&](GLuint p, int& unit) {
                                 BindTexUnit2D(unit, linBuf->tex);
                                 SetUniform1i(p, "uLinhas", unit++);
                                 BindTexUnit2D(unit, erroTex[chIdx]);
                                 SetUniform1i(p, "uErros", unit++);
                                 setCommon(p);
                                 SetUniform1i(p, "uComErros", plano.comErros ? 1 : 0);
                                 SetUniform1iv(p, "uDiv", 64, isCroma ? plano.divCroma : plano.divLuma);
                                 SetUniform1iv(p, "uQ", 64, isCroma ? plano.qCroma : plano.qLuma);
                             }) &&
            RunNovaPassToFbo(st, pIdctCol[chIdx], iColBuf->fbo, pw, ph, cw, ch, {},
                             [&](GLuint p, int& unit) {
                                 BindTexUnit2D(unit, colBuf->tex);
                                 SetUniform1i(p, "uCoef", unit++);
                                 setCommon(p);
                             }) &&
            RunNovaPassToFbo(st, pIdctLin[chIdx], iLinBuf->fbo, pw, ph, cw, ch, {},
                             [&](GLuint p, int& unit) {
                                 BindTexUnit2D(unit, iColBuf->tex);
                                 SetUniform1i(p, "uColunas", unit++);
                                 setCommon(p);
                             });
        ReleasePoolBuffer(pBuf);
        ReleasePoolBuffer(linBuf);
        ReleasePoolBuffer(colBuf);
        ReleasePoolBuffer(iColBuf);
        if (!okP) {
            ReleasePoolBuffer(iLinBuf);
            ReleasePoolBuffer(sampOut[0]);
            return nullptr;
        }
        sampOut[chIdx] = iLinBuf;
    }

    TexBuffer* outBuf = AcquireBuffer(st, baseW, baseH, GL_LINEAR, GL_CLAMP_TO_EDGE, GL_RGBA8);
    if (!outBuf || !RunNovaPassToFbo(
            st, pSaida, outBuf->fbo, baseW, baseH, cw, ch,
            {{"uEntrada", chainInBuf->tex}},
            [&](GLuint p, int& unit) {
                BindTexUnit2D(unit, sampOut[0]->tex);
                SetUniform1i(p, "uY", unit++);
                BindTexUnit2D(unit, sampOut[1]->tex);
                SetUniform1i(p, "uC", unit++);
                setCommon(p);
                SetUniform1f(p, "uSat", plano.saturacao);
                SetUniform1f(p, "uLuzes", plano.luzes);
                SetUniform1f(p, "uEscuros", plano.escuros);
            })) {
        ReleasePoolBuffer(outBuf);
        ReleasePoolBuffer(sampOut[0]);
        ReleasePoolBuffer(sampOut[1]);
        return nullptr;
    }
    ReleasePoolBuffer(sampOut[0]);
    ReleasePoolBuffer(sampOut[1]);
    return outBuf;
}

const char* kRsmbVert = R"(#version 300 es
out vec2 vTexCoord;
void main() {
    vec2 pos = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
    vTexCoord = pos;
    gl_Position = vec4(pos * 2.0 - 1.0, 0.0, 1.0);
}
)";

GLuint CompileRsmbCompute(const std::string& comumGlsl, const std::string& filename, const char* prefixDefine) {
    std::string body;
    if (!ReadAssetText("rsmb/" + filename, body)) {
        return 0;
    }
    std::string fullSrc = "#version 310 es\n";
    if (prefixDefine && *prefixDefine) {
        fullSrc += prefixDefine;
    }
    fullSrc += comumGlsl;
    fullSrc += "\n";
    fullSrc += body;

    const std::string label = std::string("rsmb/") + filename;
    GLuint cs = CompileShader(GL_COMPUTE_SHADER, fullSrc.c_str(), label.c_str());
    if (cs == 0) return 0;
    GLuint prog = glCreateProgram();
    if (prog == 0) {
        glDeleteShader(cs);
        return 0;
    }
    glAttachShader(prog, cs);
    glLinkProgram(prog);
    glDetachShader(prog, cs);
    glDeleteShader(cs);
    GLint ok = 0;
    glGetProgramiv(prog, GL_LINK_STATUS, &ok);
    if (!ok) {
        GLint len = 0;
        glGetProgramiv(prog, GL_INFO_LOG_LENGTH, &len);
        std::string log(len > 0 ? static_cast<size_t>(len) : 1u, '\0');
        if (len > 0) glGetProgramInfoLog(prog, len, nullptr, &log[0]);
        const std::string shortLog = TrimAndTruncateLog(log, 180);
        LOGE("RSMB compute link failed (%s): %s", label.c_str(), shortLog.c_str());
        SetXmlFxError(std::string("Program link failed (") + label + "): " + shortLog);
        glDeleteProgram(prog);
        return 0;
    }
    return prog;
}

bool EnsureNovaRsmbReady(GlRunnerState& st) {
    ProbeMbLooksCompute(st.mblooks);
    if (!st.mblooks.computeSupported) return false;
    NovaFxState::RsmbState& r = st.novafx.rsmb;
    if (r.progsAttempted) return r.progsOk;
    r.progsAttempted = true;
    r.progsOk = false;

    if (!ReadAssetText("rsmb/comum.glsl", r.comumGlsl) || r.comumGlsl.empty()) {
        DestroyRsmbState(r, true);
        r.progsAttempted = true;
        return false;
    }

    struct CompSpec {
        GLuint* dst;
        const char* file;
        const char* def;
    };
    const CompSpec specs[] = {
        {&r.pCinza, "cinza.comp", ""},
        {&r.pBinomial, "binomial.comp", ""},
        {&r.pBinomialDec, "binomial.comp", "#define DECREMENTO\n"},
        {&r.pReamostrar, "reamostrar.comp", ""},
        {&r.pReamostrarVetor, "reamostrar.comp", "#define VETOR\n"},
        {&r.pGama, "gama.comp", ""},
        {&r.pMatriz, "matriz.comp", ""},
        {&r.pGauss, "gauss.comp", ""},
        {&r.pCalcB, "calcb.comp", ""},
        {&r.pNovaDisp, "novadisp.comp", ""},
        {&r.pBlockMatch, "blockmatch.comp", ""},
        {&r.pCasar, "casar.comp", ""},
        {&r.pMetade, "metade.comp", ""},
        {&r.pEscalar, "escalar.comp", ""},
    };
    for (const CompSpec& s : specs) {
        *s.dst = CompileRsmbCompute(r.comumGlsl, s.file, s.def);
        if (*s.dst == 0) {
            DestroyRsmbState(r, true);
            r.progsAttempted = true;
            return false;
        }
    }

    std::string fragBody;
    if (!ReadAssetText("rsmb/borrao.frag", fragBody) || fragBody.empty()) {
        DestroyRsmbState(r, true);
        r.progsAttempted = true;
        return false;
    }
    const std::string fragSrc = std::string("#version 300 es\n") + fragBody;
    r.pBorrao = LinkProgram(kRsmbVert, fragSrc.c_str(), "rsmb/borrao.frag");
    if (r.pBorrao == 0) {
        DestroyRsmbState(r, true);
        r.progsAttempted = true;
        return false;
    }
    r.progsOk = true;
    return true;
}

bool AllocRsmbImgTex(NovaFxState::RsmbImgTex& slot, int w, int h, GLenum fmt) {
    if (w <= 0 || h <= 0) return false;
    glGenTextures(1, &slot.tex);
    if (slot.tex == 0) return false;
    glBindTexture(GL_TEXTURE_2D, slot.tex);
    while (glGetError() != GL_NO_ERROR) {}
    glTexStorage2D(GL_TEXTURE_2D, 1, fmt, w, h);
    if (glGetError() != GL_NO_ERROR) {
        glBindTexture(GL_TEXTURE_2D, 0);
        glDeleteTextures(1, &slot.tex);
        slot.tex = 0;
        return false;
    }
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindTexture(GL_TEXTURE_2D, 0);
    slot.fmt = fmt;
    slot.w = w;
    slot.h = h;
    return true;
}

bool EnsureRsmbBuffers(NovaFxState::RsmbState& r, int cw, int ch) {
    if (r.allocCw == cw && r.allocCh == ch && !r.levels.empty() &&
        r.texG.tex != 0 && r.pyrCurr.size() == r.levels.size() && r.pyrPrev.size() == r.levels.size()) {
        return true;
    }
    ReleaseRsmbBuffers(r);
    std::vector<nova_fx::rsmb::LevelSize> levels = nova_fx::rsmb::Tamanhos(cw, ch, 1);
    if (levels.empty() || levels[0].w < 3 || levels[0].h < 3) {
        return false;
    }
    const int d = levels[0].w;
    const int e = levels[0].h;

    if (!AllocRsmbImgTex(r.texG, cw, ch, GL_R32F) ||
        !AllocRsmbImgTex(r.texH, cw, ch, GL_R32F) ||
        !AllocRsmbImgTex(r.texI, d, e, GL_R32F) ||
        !AllocRsmbImgTex(r.texJ, d, e, GL_R32F) ||
        !AllocRsmbImgTex(r.texK, d, e, GL_R32F) ||
        !AllocRsmbImgTex(r.texL, d, e, GL_R32F) ||
        !AllocRsmbImgTex(r.texP, d, e, GL_R32F) ||
        !AllocRsmbImgTex(r.texQ, d, e, GL_RGBA32F) ||
        !AllocRsmbImgTex(r.texR, d, e, GL_RGBA32F) ||
        !AllocRsmbImgTex(r.texS, d, e, GL_RGBA32F) ||
        !AllocRsmbImgTex(r.texT, d, e, GL_RGBA32F) ||
        !AllocRsmbImgTex(r.texU, d, e, GL_RGBA32F)) {
        ReleaseRsmbBuffers(r);
        return false;
    }
    r.pyrCurr.resize(levels.size());
    r.pyrPrev.resize(levels.size());
    for (size_t lv = 0; lv < levels.size(); ++lv) {
        if (!AllocRsmbImgTex(r.pyrCurr[lv], levels[lv].w, levels[lv].h, GL_R32F) ||
            !AllocRsmbImgTex(r.pyrPrev[lv], levels[lv].w, levels[lv].h, GL_R32F)) {
            ReleaseRsmbBuffers(r);
            return false;
        }
    }
    r.levels = std::move(levels);
    r.allocCw = cw;
    r.allocCh = ch;
    return true;
}

inline void DispatchRsmb2D(const MbLooksState& mb, int w, int h) {
    const GLuint gx = static_cast<GLuint>(std::max(1, (w + 15) / 16));
    const GLuint gy = static_cast<GLuint>(std::max(1, (h + 7) / 8));
    DispatchComputeSafe(mb, gx, gy, 1u);
}

void RunRsmbBinomial(
    const MbLooksState& mb,
    const NovaFxState::RsmbState& r,
    GLuint srcTex,
    GLuint dstImgTex,
    int w,
    int h,
    bool vertical) {
    glUseProgram(r.pBinomial);
    SetUniform2i(r.pBinomial, "uTam", w, h);
    BindTexUnit2D(0, srcTex);
    SetUniform1i(r.pBinomial, "uEntrada", 0);
    SetUniform1i(r.pBinomial, "uVertical", vertical ? 1 : 0);
    mb.bindImageTexture(0, dstImgTex, 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_R32F);
    DispatchRsmb2D(mb, w, h);
}

void RunRsmbReamostrar(
    const MbLooksState& mb,
    GLuint prog,
    GLuint srcTex,
    int srcW,
    int srcH,
    GLuint dstImgTex,
    GLenum dstFmt,
    int dstW,
    int dstH,
    float scaleX,
    float scaleY) {
    glUseProgram(prog);
    SetUniform2i(prog, "uTam", dstW, dstH);
    BindTexUnit2D(0, srcTex);
    SetUniform1i(prog, "uEntrada", 0);
    SetUniform2i(prog, "uTamEntrada", srcW, srcH);
    SetUniform2f(prog, "uEscala", scaleX, scaleY);
    mb.bindImageTexture(0, dstImgTex, 0, GL_FALSE, 0, GL_WRITE_ONLY, dstFmt);
    DispatchRsmb2D(mb, dstW, dstH);
}

void RunRsmbGauss(
    const MbLooksState& mb,
    const NovaFxState::RsmbState& r,
    GLuint srcTex,
    GLuint tmpTex,
    GLuint dstTex,
    int w,
    int h,
    int radius) {
    const std::array<float, 8> pesos = nova_fx::rsmb::PesosGauss(radius);
    UnbindTexUnits(4);
    glUseProgram(r.pGauss);
    SetUniform2i(r.pGauss, "uTam", w, h);
    SetUniform1i(r.pGauss, "uRaio", radius);
    SetUniform1fv(r.pGauss, "uPesos", 8, pesos.data());

    SetUniform1i(r.pGauss, "uVertical", 0);
    BindTexUnit2D(0, srcTex);
    SetUniform1i(r.pGauss, "uEntrada", 0);
    mb.bindImageTexture(0, tmpTex, 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_RGBA32F);
    DispatchRsmb2D(mb, w, h);

    SetUniform1i(r.pGauss, "uVertical", 1);
    BindTexUnit2D(0, tmpTex);
    SetUniform1i(r.pGauss, "uEntrada", 0);
    mb.bindImageTexture(0, dstTex, 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_RGBA32F);
    DispatchRsmb2D(mb, w, h);
}

void BuildRsmbPyramid(
    const MbLooksState& mb,
    const NovaFxState::RsmbState& r,
    GLuint corTex,
    int x0,
    int y0,
    int cw,
    int ch,
    bool delinearize,
    std::vector<NovaFxState::RsmbImgTex>& outPyr) {
    const int d = r.levels[0].w;
    const int e = r.levels[0].h;

    // 1. Grayscale conversion in AE coordinates (y = 0 at top)
    glUseProgram(r.pCinza);
    SetUniform2i(r.pCinza, "uTam", cw, ch);
    BindTexUnit2D(0, corTex);
    SetUniform1i(r.pCinza, "uCor", 0);
    SetUniform4i(r.pCinza, "uRet", x0, y0, cw, ch);
    SetUniform1i(r.pCinza, "uDePe", 1);
    mb.bindImageTexture(0, r.texG.tex, 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_R32F);
    DispatchRsmb2D(mb, cw, ch);

    // 2. Separable 1-4-6-4-1 binomial filter at full res + resample to level 0 (half res)
    RunRsmbBinomial(mb, r, r.texG.tex, r.texH.tex, cw, ch, false);
    RunRsmbBinomial(mb, r, r.texH.tex, r.texG.tex, cw, ch, true);
    RunRsmbReamostrar(mb, r.pReamostrar, r.texG.tex, cw, ch, r.texI.tex, GL_R32F, d, e, 1.0f, 1.0f);

    const NovaFxState::RsmbImgTex* cur = &r.texI;
    if (delinearize) {
        glUseProgram(r.pGama);
        SetUniform2i(r.pGama, "uTam", d, e);
        BindTexUnit2D(0, r.texI.tex);
        SetUniform1i(r.pGama, "uEntrada", 0);
        mb.bindImageTexture(0, r.texJ.tex, 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_R32F);
        DispatchRsmb2D(mb, d, e);
        cur = &r.texJ;
    }

    // 3. Laplacian pyramid levels (binomial H -> binomial V + decrement -> resample down)
    const size_t nLevels = r.levels.size();
    for (size_t lv = 0; lv < nLevels; ++lv) {
        const int lw = r.levels[lv].w;
        const int lh = r.levels[lv].h;
        RunRsmbBinomial(mb, r, cur->tex, r.texK.tex, lw, lh, false);

        glUseProgram(r.pBinomialDec);
        SetUniform2i(r.pBinomialDec, "uTam", lw, lh);
        BindTexUnit2D(0, r.texK.tex);
        SetUniform1i(r.pBinomialDec, "uEntrada", 0);
        BindTexUnit2D(1, cur->tex);
        SetUniform1i(r.pBinomialDec, "uOriginal", 1);
        SetUniform1i(r.pBinomialDec, "uVertical", 1);
        mb.bindImageTexture(0, r.texL.tex, 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_R32F);
        mb.bindImageTexture(1, outPyr[lv].tex, 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_R32F);
        DispatchRsmb2D(mb, lw, lh);
        mb.bindImageTexture(1, 0, 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_R32F);

        if (lv + 1 < nLevels) {
            const int nw = r.levels[lv + 1].w;
            const int nh = r.levels[lv + 1].h;
            const NovaFxState::RsmbImgTex* nextCur = (cur == &r.texI) ? &r.texJ : &r.texI;
            RunRsmbReamostrar(mb, r.pReamostrar, r.texL.tex, lw, lh, nextCur->tex, GL_R32F, nw, nh, 1.0f, 1.0f);
            cur = nextCur;
        }
    }
}

const NovaFxState::RsmbImgTex* RunRsmbBlockMatch(
    const MbLooksState& mb,
    const NovaFxState::RsmbState& r,
    const NovaFxState::RsmbImgTex* dispIn,
    const NovaFxState::RsmbImgTex* dispScratch,
    GLuint i1Tex,
    GLuint i0Tex,
    int lw,
    int lh) {
    if (lw < 3 || lh < 3) return dispIn;
    const NovaFxState::RsmbImgTex* cur = dispIn;
    const NovaFxState::RsmbImgTex* alt = dispScratch;
    for (int modo = 0; modo < 4; ++modo) {
        glUseProgram(r.pCasar);
        SetUniform2i(r.pCasar, "uTam", lw, lh);
        BindTexUnit2D(0, i1Tex);
        SetUniform1i(r.pCasar, "uI1", 0);
        BindTexUnit2D(1, i0Tex);
        SetUniform1i(r.pCasar, "uI0", 1);
        BindTexUnit2D(2, cur->tex);
        SetUniform1i(r.pCasar, "uDisp", 2);
        mb.bindImageTexture(0, r.texP.tex, 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_R32F);
        DispatchRsmb2D(mb, lw, lh);

        glUseProgram(r.pBlockMatch);
        SetUniform2i(r.pBlockMatch, "uTam", lw, lh);
        BindTexUnit2D(0, i1Tex);
        SetUniform1i(r.pBlockMatch, "uI1", 0);
        BindTexUnit2D(1, i0Tex);
        SetUniform1i(r.pBlockMatch, "uI0", 1);
        BindTexUnit2D(2, cur->tex);
        SetUniform1i(r.pBlockMatch, "uDisp", 2);
        BindTexUnit2D(3, r.texP.tex);
        SetUniform1i(r.pBlockMatch, "uM1", 3);
        SetUniform1i(r.pBlockMatch, "uModo", modo);
        mb.bindImageTexture(0, alt->tex, 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_RGBA32F);
        const int nFilas = (modo < 2) ? lh : lw;
        const GLuint groups1D = static_cast<GLuint>(std::max(1, (nFilas + 31) / 32));
        DispatchComputeSafe(mb, groups1D, 1u, 1u);

        std::swap(cur, alt);
    }
    return cur;
}

const NovaFxState::RsmbImgTex* RunRsmbFlow(
    const MbLooksState& mb,
    const NovaFxState::RsmbState& r,
    float sensitivity) {
    const int nLevels = static_cast<int>(r.levels.size());
    const nova_fx::rsmb::NivelInicial ini = nova_fx::rsmb::CalcNivelInicial(nLevels, sensitivity);
    const int startLevel = ini.nivel;
    const float startFrac = ini.fator;

    int lw = r.levels[static_cast<size_t>(startLevel)].w;
    int lh = r.levels[static_cast<size_t>(startLevel)].h;

    // Zero initial displacement at startLevel
    glUseProgram(r.pEscalar);
    SetUniform2i(r.pEscalar, "uTam", lw, lh);
    SetUniform1i(r.pEscalar, "uZerar", 1);
    SetUniform1f(r.pEscalar, "uFator", 0.0f);
    BindTexUnit2D(0, r.texU.tex);
    SetUniform1i(r.pEscalar, "uDisp", 0);
    mb.bindImageTexture(0, r.texT.tex, 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_RGBA32F);
    DispatchRsmb2D(mb, lw, lh);

    const NovaFxState::RsmbImgTex* dCur = &r.texT;
    const NovaFxState::RsmbImgTex* dAlt = &r.texU;
    const NovaFxState::RsmbImgTex* flowOut = dCur;

    for (int lv = startLevel; lv >= 0; --lv) {
        const size_t lvIdx = static_cast<size_t>(lv);
        const GLuint i1Tex = r.pyrCurr[lvIdx].tex;
        const GLuint i0Tex = r.pyrPrev[lvIdx].tex;

        // Structure tensor A = (gx^2, gx*gy, gy^2), Gaussian smoothed with radius 7
        glUseProgram(r.pMatriz);
        SetUniform2i(r.pMatriz, "uTam", lw, lh);
        BindTexUnit2D(0, i1Tex);
        SetUniform1i(r.pMatriz, "uI1", 0);
        mb.bindImageTexture(0, r.texR.tex, 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_RGBA32F);
        DispatchRsmb2D(mb, lw, lh);
        RunRsmbGauss(mb, r, r.texR.tex, r.texS.tex, r.texQ.tex, lw, lh, 7);

        // 3 Lucas-Kanade iterations
        for (int iter = 0; iter < 3; ++iter) {
            glUseProgram(r.pCalcB);
            SetUniform2i(r.pCalcB, "uTam", lw, lh);
            BindTexUnit2D(0, i1Tex);
            SetUniform1i(r.pCalcB, "uI1", 0);
            BindTexUnit2D(1, i0Tex);
            SetUniform1i(r.pCalcB, "uI0", 1);
            BindTexUnit2D(2, dCur->tex);
            SetUniform1i(r.pCalcB, "uDisp", 2);
            mb.bindImageTexture(0, r.texR.tex, 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_RGBA32F);
            DispatchRsmb2D(mb, lw, lh);
            RunRsmbGauss(mb, r, r.texR.tex, r.texS.tex, r.texR.tex, lw, lh, 7);

            glUseProgram(r.pNovaDisp);
            SetUniform2i(r.pNovaDisp, "uTam", lw, lh);
            BindTexUnit2D(0, dCur->tex);
            SetUniform1i(r.pNovaDisp, "uDisp", 0);
            BindTexUnit2D(1, r.texQ.tex);
            SetUniform1i(r.pNovaDisp, "uA", 1);
            BindTexUnit2D(2, r.texR.tex);
            SetUniform1i(r.pNovaDisp, "uB", 2);
            mb.bindImageTexture(0, dAlt->tex, 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_RGBA32F);
            DispatchRsmb2D(mb, lw, lh);
            RunRsmbGauss(mb, r, dAlt->tex, r.texS.tex, dAlt->tex, lw, lh, 5);

            if (iter == 1 && lv == 0) {
                const NovaFxState::RsmbImgTex* bmRes = RunRsmbBlockMatch(mb, r, dAlt, dCur, i1Tex, i0Tex, lw, lh);
                dAlt = (bmRes == &r.texT) ? &r.texU : &r.texT;
                dCur = bmRes;
            } else {
                std::swap(dCur, dAlt);
            }
        }

        const NovaFxState::RsmbImgTex* levelFlow = dCur;
        const NovaFxState::RsmbImgTex* levelScratch = dAlt;
        if (lv != 0) {
            levelFlow = RunRsmbBlockMatch(mb, r, dCur, dAlt, i1Tex, i0Tex, lw, lh);
            levelScratch = (levelFlow == &r.texT) ? &r.texU : &r.texT;
        }

        if (lv == startLevel) {
            glUseProgram(r.pEscalar);
            SetUniform2i(r.pEscalar, "uTam", lw, lh);
            SetUniform1i(r.pEscalar, "uZerar", 0);
            SetUniform1f(r.pEscalar, "uFator", startFrac);
            BindTexUnit2D(0, levelFlow->tex);
            SetUniform1i(r.pEscalar, "uDisp", 0);
            mb.bindImageTexture(0, levelScratch->tex, 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_RGBA32F);
            DispatchRsmb2D(mb, lw, lh);
            std::swap(levelFlow, levelScratch);
        }

        flowOut = levelFlow;
        if (lv > 0) {
            const int nw = r.levels[lvIdx - 1u].w;
            const int nh = r.levels[lvIdx - 1u].h;
            RunRsmbReamostrar(
                mb, r.pReamostrarVetor, levelFlow->tex, lw, lh,
                levelScratch->tex, GL_RGBA32F, nw, nh,
                static_cast<float>(nw) / static_cast<float>(lw),
                static_cast<float>(nh) / static_cast<float>(lh));
            dCur = levelScratch;
            dAlt = levelFlow;
            lw = nw;
            lh = nh;
        }
    }

    return flowOut;
}

TexBuffer* RunNovaRsmb(
    GlRunnerState& st,
    const std::string& cacheKey,
    TexBuffer* chainInBuf,
    GLuint prevTex,
    int baseW,
    int baseH,
    int x0,
    int y0,
    int cw,
    int ch,
    const GlXmlFrameInfo& frame,
    float blurAmount,
    float motionSensitivity,
    bool delinearize) {
    NovaFxState::RsmbState& r = st.novafx.rsmb;
    if (!EnsureRsmbBuffers(r, cw, ch)) {
        DestroyRsmbState(r, true);
        r.progsAttempted = true;
        r.progsOk = false;
        return nullptr;
    }

    TexBuffer* outBuf = AcquireBuffer(st, baseW, baseH, GL_LINEAR, GL_CLAMP_TO_EDGE, GL_RGBA8, false);
    if (!outBuf) return nullptr;

    const MbLooksState& mb = st.mblooks;
    glDisable(GL_BLEND);
    glDisable(GL_SCISSOR_TEST);

    const float frameMs = frame.fps > 0.0f ? (1000.0f / frame.fps) : (1000.0f / 30.0f);
    const float dtMs = frame.localTimeMs - r.lastTimeMs;
    const bool canSwapPrev = r.pyrValid &&
                             r.lastKey == cacheKey &&
                             r.lastBaseW == baseW && r.lastBaseH == baseH &&
                             r.lastX0 == x0 && r.lastY0 == y0 &&
                             r.lastCw == cw && r.lastCh == ch &&
                             r.lastDelinearize == delinearize &&
                             dtMs > 0.0f && dtMs <= frameMs * 2.5f;

    const NovaFxState::RsmbImgTex* flowTex = nullptr;
    {
        ComputeBindingGuard guard(mb);
        BeginComputePass(mb);
        if (canSwapPrev) {
            std::swap(r.pyrPrev, r.pyrCurr);
        } else {
            BuildRsmbPyramid(mb, r, prevTex, x0, y0, cw, ch, delinearize, r.pyrPrev);
        }
        BuildRsmbPyramid(mb, r, chainInBuf->tex, x0, y0, cw, ch, delinearize, r.pyrCurr);
        chainInBuf->filter = GL_NEAREST;
        chainInBuf->wrap = GL_CLAMP_TO_EDGE;

        r.pyrValid = true;
        r.lastKey = cacheKey;
        r.lastTimeMs = frame.localTimeMs;
        r.lastBaseW = baseW;
        r.lastBaseH = baseH;
        r.lastX0 = x0;
        r.lastY0 = y0;
        r.lastCw = cw;
        r.lastCh = ch;
        r.lastDelinearize = delinearize;

        flowTex = RunRsmbFlow(mb, r, motionSensitivity);
    }
    UnbindTexUnits(4);

    glUseProgram(r.pBorrao);
    BindTexUnit2D(0, chainInBuf->tex);
    SetUniform1i(r.pBorrao, "uCor", 0);
    BindTexUnit2D(1, flowTex->tex);
    SetUniform1i(r.pBorrao, "uFluxo", 1);
    SetUniform2i(r.pBorrao, "uTamFluxo", r.levels[0].w, r.levels[0].h);
    SetUniform4i(r.pBorrao, "uRet", x0, y0, cw, ch);
    SetUniform1i(r.pBorrao, "uDePe", 1);
    SetUniform1f(r.pBorrao, "uQuantidade", -blurAmount);
    SetUniform1i(r.pBorrao, "uMaxAmostras", 1024);
    DrawFullscreen(outBuf->fbo, baseW, baseH, st.vao);
    glUseProgram(0);
    UnbindTexUnits(4);

    return outBuf;
}

GLuint CompileNovaComputeProg(const std::string& assetRelPath, const char* header, const char* label) {
    std::string body;
    if (!ReadAssetText(assetRelPath, body) || body.empty()) {
        return 0;
    }
    std::string fullSrc = (header && *header) ? std::string(header) : std::string("#version 310 es\n");
    fullSrc += body;
    GLuint cs = CompileShader(GL_COMPUTE_SHADER, fullSrc.c_str(), label);
    if (cs == 0) return 0;
    GLuint prog = glCreateProgram();
    if (prog == 0) {
        glDeleteShader(cs);
        return 0;
    }
    glAttachShader(prog, cs);
    glLinkProgram(prog);
    glDetachShader(prog, cs);
    glDeleteShader(cs);
    GLint ok = 0;
    glGetProgramiv(prog, GL_LINK_STATUS, &ok);
    if (!ok) {
        GLint len = 0;
        glGetProgramiv(prog, GL_INFO_LOG_LENGTH, &len);
        std::string log(len > 0 ? static_cast<size_t>(len) : 1u, '\0');
        if (len > 0) glGetProgramInfoLog(prog, len, nullptr, &log[0]);
        const std::string shortLog = TrimAndTruncateLog(log, 180);
        LOGE("Nova compute link failed (%s): %s", label, shortLog.c_str());
        SetXmlFxError(std::string("Program link failed (") + label + "): " + shortLog);
        glDeleteProgram(prog);
        return 0;
    }
    return prog;
}

bool AllocImmutableTex(GLuint& tid, int w, int h, GLenum fmt, GLint filter) {
    if (w <= 0 || h <= 0) return false;
    if (tid != 0) {
        glDeleteTextures(1, &tid);
        tid = 0;
    }
    glGenTextures(1, &tid);
    if (tid == 0) return false;
    glBindTexture(GL_TEXTURE_2D, tid);
    while (glGetError() != GL_NO_ERROR) {}
    glTexStorage2D(GL_TEXTURE_2D, 1, fmt, w, h);
    if (glGetError() != GL_NO_ERROR) {
        glBindTexture(GL_TEXTURE_2D, 0);
        glDeleteTextures(1, &tid);
        tid = 0;
        return false;
    }
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindTexture(GL_TEXTURE_2D, 0);
    return true;
}

bool AllocImmutableFbo(GLuint& tid, GLuint& fbo, int w, int h, GLenum fmt) {
    if (fbo != 0) {
        glDeleteFramebuffers(1, &fbo);
        fbo = 0;
    }
    if (!AllocImmutableTex(tid, w, h, fmt, GL_NEAREST)) return false;
    glGenFramebuffers(1, &fbo);
    if (fbo == 0) {
        glDeleteTextures(1, &tid);
        tid = 0;
        return false;
    }
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tid, 0);
    const GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    if (status != GL_FRAMEBUFFER_COMPLETE) {
        glDeleteFramebuffers(1, &fbo);
        fbo = 0;
        glDeleteTextures(1, &tid);
        tid = 0;
        return false;
    }
    return true;
}

TexBuffer* PremulChainIntoBuf(GlRunnerState& st, TexBuffer* srcBuf, int w, int h) {
    if (!srcBuf || st.premulProg == 0) return nullptr;
    TexBuffer* dst = AcquireBuffer(st, w, h, GL_NEAREST, GL_CLAMP_TO_EDGE, GL_RGBA8);
    if (!dst) return nullptr;
    glUseProgram(st.premulProg);
    BindTexUnit2D(0, srcBuf->tex);
    glUniform1i(st.premulTexLoc, 0);
    glDisable(GL_BLEND);
    glDisable(GL_SCISSOR_TEST);
    DrawFullscreen(dst->fbo, dst->w, dst->h, st.vao);
    glUseProgram(0);
    UnbindTexUnits(1);
    return dst;
}

TexBuffer* UnpremulChainToOut(GlRunnerState& st, TexBuffer* premulSrc, int w, int h) {
    if (!premulSrc || st.unpremulProg == 0) return nullptr;
    TexBuffer* outBuf = AcquireBuffer(st, w, h, GL_LINEAR, GL_CLAMP_TO_EDGE, GL_RGBA8);
    if (!outBuf) return nullptr;
    glUseProgram(st.unpremulProg);
    BindTexUnit2D(0, premulSrc->tex);
    glUniform1i(st.unpremulTexLoc, 0);
    glDisable(GL_BLEND);
    glDisable(GL_SCISSOR_TEST);
    DrawFullscreen(outBuf->fbo, outBuf->w, outBuf->h, st.vao);
    glUseProgram(0);
    UnbindTexUnits(1);
    return outBuf;
}

inline void ComputeWorkPadFractions(const GlXmlFrameInfo& frame, float& padL, float& padR, float& padB, float& padT) {
    if (frame.workW <= 0.0f || frame.workH <= 0.0f || frame.areaW <= 0.0f || frame.areaH <= 0.0f) {
        padL = padR = padB = padT = 0.0f;
        return;
    }
    const float camX = std::clamp(frame.areaW / frame.workW, 0.001f, 1.0f);
    const float camY = std::clamp(frame.areaH / frame.workH, 0.001f, 1.0f);
    const float origX = (frame.areaLeft - frame.workLeft) / frame.workW;
    const float origY = ((frame.workTop + frame.workH) - (frame.areaTop + frame.areaH)) / frame.workH;
    padL = std::max(0.0f, origX);
    padR = std::max(0.0f, 1.0f - origX - camX);
    padB = std::max(0.0f, origY);
    padT = std::max(0.0f, 1.0f - origY - camY);
}

// ============================================================================
// glowae (Glow AE 2nd-order Deriche compute Gaussian on ES 3.1+)
// Mirrors Passe / Lpf5 / Lh54; returns nullptr to fall back to XML ES 3.0.
// ============================================================================
const char* kGlowAeCompFrag = R"(#version 300 es
precision highp float;
precision highp sampler2D;

in vec2 acScreenNorm;
uniform sampler2D uOrig;
uniform highp sampler2D uBrilho;
uniform int basedOn;
uniform float intensity;
uniform int composite;
uniform int operation;
uniform vec4 uPadFade;
out vec4 fragColor;

void main() {
    vec4 o = texture(uOrig, acScreenNorm);
    ivec2 tam = textureSize(uBrilho, 0);
    if (tam.x <= 1) {
        fragColor = (o.a > 1e-5) ? vec4(clamp(o.rgb / o.a, 0.0, 1.0), o.a) : vec4(0.0);
        return;
    }
    ivec2 p = clamp(
        ivec2(floor(acScreenNorm * vec2(float(tam.x / 4), float(tam.y)))),
        ivec2(0),
        ivec2(tam.x / 4 - 1, tam.y - 1));
    ivec2 q = ivec2(p.x * 4, p.y);
    vec4 g = vec4(
        texelFetch(uBrilho, q, 0).r,
        texelFetch(uBrilho, q + ivec2(1, 0), 0).r,
        texelFetch(uBrilho, q + ivec2(2, 0), 0).r,
        texelFetch(uBrilho, q + ivec2(3, 0), 0).r) / 255.0;

    g.rgb *= intensity;
    if (basedOn == 0) g.a = min(g.a * intensity, 1.0);
    g = clamp(g, 0.0, 1.0);
    g.rgb = min(g.rgb, vec3(g.a));
    float padFade = 1.0;
    if (uPadFade.x > 0.005) padFade *= smoothstep(0.0, uPadFade.x * 0.40, acScreenNorm.x);
    if (uPadFade.y > 0.005) padFade *= smoothstep(0.0, uPadFade.y * 0.40, 1.0 - acScreenNorm.x);
    if (uPadFade.z > 0.005) padFade *= smoothstep(0.0, uPadFade.z * 0.40, acScreenNorm.y);
    if (uPadFade.w > 0.005) padFade *= smoothstep(0.0, uPadFade.w * 0.40, 1.0 - acScreenNorm.y);
    g *= padFade;
    float gPeak = max(g.a, max(g.r, max(g.g, g.b)));
    g *= smoothstep(0.002, 0.008, gPeak);

    vec4 r;
    if (operation == 0) {
        r = g;
    } else if (operation == 1) {
        r = o + g * (1.0 - o.a);
    } else if (operation == 2) {
        float uniao = o.a + g.a - o.a * g.a;
        r = vec4(min(o.rgb + g.rgb, vec3(1.0)), uniao);
    } else {
        r = o + g - o * g;
    }
    if (composite == 0) {
        r = o + r * (1.0 - o.a);
    } else if (composite == 1) {
        r = r + o * (1.0 - r.a);
    }
    r = clamp(r, 0.0, 1.0);
    r.rgb = min(r.rgb, vec3(r.a));
    fragColor = (r.a > 1e-5) ? vec4(clamp(r.rgb / r.a, 0.0, 1.0), r.a) : vec4(0.0);
}
)";

template <typename EvalFn>
TexBuffer* RunNovaGlowAe(
    GlRunnerState& st,
    TexBuffer* chainInBuf,
    int baseW,
    int baseH,
    int x0,
    int y0,
    int cw,
    int ch,
    const GlXmlFrameInfo& frame,
    EvalFn&& evalParam) {
    ProbeMbLooksCompute(st.mblooks);
    if (!st.mblooks.computeSupported) return nullptr;

    NovaFxState::GlowAeState& g = st.novafx.glowAe;
    if (!g.progsAttempted) {
        g.progsAttempted = true;
        g.pLimiar = CompileNovaComputeProg("glowae/limiar.comp", "#version 310 es\n", "glowae/limiar.comp");
        g.pDeriche = CompileNovaComputeProg("glowae/deriche.comp", "#version 310 es\n", "glowae/deriche.comp");
        g.pMistura = LinkProgram(kFullscreenVert, kGlowAeCompFrag, "glowae/mistura");
        g.progsOk = (g.pLimiar != 0 && g.pDeriche != 0 && g.pMistura != 0);
        if (!g.progsOk) {
            DestroyGlowAeState(g, true);
            g.progsAttempted = true;
        }
    }
    if (!g.progsOk) return nullptr;

    if (g.tex[0] == 0 || g.tex[1] == 0 || g.w != baseW || g.h != baseH) {
        if (!AllocImmutableTex(g.tex[0], baseW * 4, baseH, GL_R32F, GL_NEAREST) ||
            !AllocImmutableTex(g.tex[1], baseW * 4, baseH, GL_R32F, GL_NEAREST)) {
            DestroyGlowAeState(g, true);
            g.progsAttempted = true;
            return nullptr;
        }
        g.w = baseW;
        g.h = baseH;
    }

    TexBuffer* premulBuf = PremulChainIntoBuf(st, chainInBuf, baseW, baseH);
    if (!premulBuf) return nullptr;

    const float threshPct = evalParam("threshold", 0, 60.0f);
    const double t255 = static_cast<double>(threshPct) * 2.55;
    const float uLo = static_cast<float>(t255 >= 16.0 ? (t255 - 16.0) : 0.0);
    const float uHi = static_cast<float>(t255 <= 239.0 ? (t255 + 16.0) : 255.0);
    const float pixelScale = (std::isfinite(frame.pixelScale) && frame.pixelScale > 0.0f) ? frame.pixelScale : 1.0f;
    const float rScaled = evalParam("radius", 0, 10.0f) * pixelScale;
    const int basedOn = (static_cast<int>(std::lround(evalParam("basedOn", 0, 1.0f))) == 0) ? 1 : 0;
    const int dimensions = static_cast<int>(std::lround(evalParam("dimensions", 0, 0.0f)));
    const float intensity = evalParam("intensity", 0, 1.0f);
    const int composite = static_cast<int>(std::lround(evalParam("composite", 0, 1.0f)));
    const int operation = static_cast<int>(std::lround(evalParam("operation", 0, 2.0f)));

    const bool horiz = (dimensions != 2);
    const bool vert = (dimensions != 1);
    const int pad = nova_fx::glowae::CalcPad(rScaled);
    const int padX = horiz ? pad : 0;
    const int padY = vert ? pad : 0;
    const int rx0 = std::max(0, x0 - padX);
    const int rx1 = std::min(baseW, x0 + cw + padX);
    const int ry0 = std::max(0, y0 - padY);
    const int ry1 = std::min(baseH, y0 + ch + padY);
    const int rw = rx1 - rx0;
    const int rh = ry1 - ry0;

    const MbLooksState& mb = st.mblooks;
    glDisable(GL_BLEND);
    glDisable(GL_SCISSOR_TEST);

    int readIdx = 0;
    int writeIdx = 1;
    {
        ComputeBindingGuard guard(mb);
        BeginComputePass(mb);

        glUseProgram(g.pLimiar);
        BindTexUnit2D(0, premulBuf->tex);
        SetUniform1i(g.pLimiar, "uEntrada", 0);
        SetUniform2i(g.pLimiar, "uTam", baseW, baseH);
        SetUniform1f(g.pLimiar, "uLo", uLo);
        SetUniform1f(g.pLimiar, "uHi", uHi);
        SetUniform1i(g.pLimiar, "uBaseAlfa", basedOn);
        mb.bindImageTexture(0, g.tex[0], 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_R32F);
        mb.bindImageTexture(2, g.tex[1], 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_R32F);
        DispatchComputeSafe(
            mb, static_cast<GLuint>((baseW + 15) / 16), static_cast<GLuint>((baseH + 7) / 8), 1u);
        mb.bindImageTexture(2, 0, 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_R32F);

        const float sigma = static_cast<float>(static_cast<double>(rScaled) / 2.5);
        if (sigma > 0.0f && rw > 0 && rh > 0) {
            const nova_fx::glowae::DericheCoefs c = nova_fx::glowae::CalcDericheCoefs(sigma);
            glUseProgram(g.pDeriche);
            SetUniform1f(g.pDeriche, "uA0", c.a0);
            SetUniform1f(g.pDeriche, "uA1", c.a1);
            SetUniform1f(g.pDeriche, "uA2", c.a2);
            SetUniform1f(g.pDeriche, "uA3", c.a3);
            SetUniform1f(g.pDeriche, "uB1", c.b1);
            SetUniform1f(g.pDeriche, "uB2", c.b2);
            SetUniform2i(g.pDeriche, "uOrigem", rx0, ry0);
            SetUniform2i(g.pDeriche, "uTam", rw, rh);
            SetUniform1i(g.pDeriche, "uDePe", 1);

            const bool dirs[2] = {false, true};
            for (bool isVert : dirs) {
                if (isVert && !vert) continue;
                if (!isVert && !horiz) continue;
                SetUniform1i(g.pDeriche, "uVertical", isVert ? 1 : 0);
                mb.bindImageTexture(1, g.tex[readIdx], 0, GL_FALSE, 0, GL_READ_ONLY, GL_R32F);
                mb.bindImageTexture(0, g.tex[writeIdx], 0, GL_FALSE, 0, GL_READ_WRITE, GL_R32F);
                const int lines = isVert ? rw : rh;
                DispatchComputeSafe(mb, static_cast<GLuint>((lines * 4 + 31) / 32), 1u, 1u);
                std::swap(readIdx, writeIdx);
            }
        }
    }
    UnbindTexUnits(4);

    TexBuffer* outBuf = AcquireBuffer(st, baseW, baseH, GL_LINEAR, GL_CLAMP_TO_EDGE, GL_RGBA8);
    if (!outBuf) {
        ReleasePoolBuffer(premulBuf);
        UnbindTexUnits(4);
        return nullptr;
    }

    float padL = 0.0f, padR = 0.0f, padB = 0.0f, padT = 0.0f;
    ComputeWorkPadFractions(frame, padL, padR, padB, padT);

    glUseProgram(g.pMistura);
    BindTexUnit2D(0, premulBuf->tex);
    SetUniform1i(g.pMistura, "uOrig", 0);
    BindTexUnit2D(1, g.tex[readIdx]);
    SetUniform1i(g.pMistura, "uBrilho", 1);
    SetUniform1i(g.pMistura, "basedOn", basedOn == 1 ? 0 : 1);
    SetUniform1f(g.pMistura, "intensity", intensity);
    SetUniform1i(g.pMistura, "composite", composite);
    SetUniform1i(g.pMistura, "operation", operation);
    SetUniform4f(g.pMistura, "uPadFade", padL, padR, padB, padT);
    DrawFullscreen(outBuf->fbo, baseW, baseH, st.vao);
    glUseProgram(0);
    UnbindTexUnits(4);
    ReleasePoolBuffer(premulBuf);
    return outBuf;
}

// ============================================================================
// sultraglow (Sapphire S_UltraGlow compute + frag passes on ES 3.1+)
// Mirrors PasseDoSUltraGlow (Lq09); returns nullptr to fall back to XML.
// ============================================================================
template <typename EvalFn>
TexBuffer* RunNovaSUltraGlow(
    GlRunnerState& st,
    TexBuffer* chainInBuf,
    int baseW,
    int baseH,
    const GlXmlFrameInfo& frame,
    EvalFn&& evalParam) {
    ProbeMbLooksCompute(st.mblooks);
    if (!st.mblooks.computeSupported) return nullptr;

    NovaFxState::SUltraGlowState& s = st.novafx.sultraglow;
    if (!s.progsAttempted) {
        s.progsAttempted = true;
        s.pLimiar = CompileNovaComputeProg("sultraglow/limiar.comp", "#version 310 es\n", "sultraglow/limiar.comp");
        s.pCaixa = CompileNovaComputeProg("sultraglow/caixa.comp", "#version 310 es\n", "sultraglow/caixa.comp");
        s.pAfim = CompileNovaComputeProg("sultraglow/afim.comp", "#version 310 es\n", "sultraglow/afim.comp");
        std::string mixBody;
        if (ReadAssetText("sultraglow/mistura.frag", mixBody) && !mixBody.empty()) {
            const std::string mixSrc = std::string("#version 300 es\n") + mixBody;
            s.pMistura = LinkProgram(kRsmbVert, mixSrc.c_str(), "sultraglow/mistura.frag");
        }
        s.progsOk = (s.pLimiar != 0 && s.pCaixa != 0 && s.pAfim != 0 && s.pMistura != 0);
        if (!s.progsOk) {
            DestroySUltraGlowState(s, true);
            s.progsAttempted = true;
        }
    }
    if (!s.progsOk) return nullptr;

    if (s.tex[0] == 0 || s.tex[1] == 0 || s.tex[2] == 0 || s.w != baseW || s.h != baseH) {
        if (!AllocImmutableTex(s.tex[0], baseW, baseH, GL_RGBA32F, GL_NEAREST) ||
            !AllocImmutableTex(s.tex[1], baseW, baseH, GL_RGBA32F, GL_NEAREST) ||
            !AllocImmutableTex(s.tex[2], baseW, baseH, GL_RGBA32F, GL_NEAREST)) {
            DestroySUltraGlowState(s, true);
            s.progsAttempted = true;
            return nullptr;
        }
        s.w = baseW;
        s.h = baseH;
    }

    const float pixelScale = (std::isfinite(frame.pixelScale) && frame.pixelScale > 0.0f) ? frame.pixelScale : 1.0f;
    // Anim.value for #AARRGGBB color properties is {A, R, G, B} (indices 0,1,2,3).
    const double colorRgb[3] = {
        static_cast<double>(evalParam("color", 1, 1.0f)),
        static_cast<double>(evalParam("color", 2, 1.0f)),
        static_cast<double>(evalParam("color", 3, 1.0f)),
    };
    const double addRgb[3] = {
        static_cast<double>(evalParam("thresholdAddColor", 1, 0.0f)),
        static_cast<double>(evalParam("thresholdAddColor", 2, 0.0f)),
        static_cast<double>(evalParam("thresholdAddColor", 3, 0.0f)),
    };
    const double widthRgb[3] = {
        static_cast<double>(evalParam("widthRed", 0, 1.0f)),
        static_cast<double>(evalParam("widthGreen", 0, 1.0f)),
        static_cast<double>(evalParam("widthBlue", 0, 1.0f)),
    };
    const double agRgb[3] = {
        static_cast<double>(evalParam("afterGlowColor", 1, 1.0f)),
        static_cast<double>(evalParam("afterGlowColor", 2, 1.0f)),
        static_cast<double>(evalParam("afterGlowColor", 3, 1.0f)),
    };

    const nova_fx::sultraglow::Plan plan = nova_fx::sultraglow::CalcPlan(
        baseW,
        static_cast<double>(pixelScale),
        static_cast<double>(evalParam("brightness", 0, 1.8f)),
        colorRgb,
        static_cast<double>(evalParam("threshold", 0, 0.4f)),
        addRgb,
        static_cast<double>(evalParam("glowWidth", 0, 89.0f)),
        static_cast<double>(evalParam("glowFalloff", 0, 0.35f)),
        static_cast<double>(evalParam("glowBias", 0, 0.0f)),
        static_cast<double>(evalParam("widthX", 0, 1.0f)),
        static_cast<double>(evalParam("widthY", 0, 1.0f)),
        widthRgb,
        static_cast<double>(evalParam("afterGlowWidth", 0, 194.0f)),
        agRgb,
        static_cast<double>(evalParam("afterGlowStretchX", 0, 0.3f)),
        static_cast<double>(evalParam("afterGlowStretchY", 0, 0.1f)),
        static_cast<double>(evalParam("horizontalStreaks", 0, 0.25f)),
        static_cast<double>(evalParam("verticalStreaks", 0, 0.25f)));

    const float glowFromAlpha = evalParam("glowFromAlpha", 0, 0.0f);
    const bool subpixel = evalParam("subpixel", 0, 1.0f) > 0.5f;
    const int show = static_cast<int>(std::lround(evalParam("show", 0, 0.0f)));
    const int edgeMode = static_cast<int>(std::lround(evalParam("edgeMode", 0, 1.0f)));
    const float affectAlpha = evalParam("affectAlpha", 0, 1.0f);
    const float sourceOpacity = evalParam("sourceOpacity", 0, 1.0f);
    const int combine = static_cast<int>(std::lround(evalParam("combine", 0, 2.0f)));
    const float glowUnderSource = evalParam("glowUnderSource", 0, 0.0f);

    float padL = 0.0f, padR = 0.0f, padB = 0.0f, padT = 0.0f;
    ComputeWorkPadFractions(frame, padL, padR, padB, padT);
    const bool isPaddedWorkRect = (padL > 0.005f || padR > 0.005f || padB > 0.005f || padT > 0.005f);
    const int effectiveEdgeMode = isPaddedWorkRect ? 0 : edgeMode;

    const MbLooksState& mb = st.mblooks;

    auto runLimiar = [&](GLuint srcTex, bool daFonte, GLuint dstTex) {
        glUseProgram(s.pLimiar);
        BindTexUnit2D(0, srcTex);
        SetUniform1i(s.pLimiar, "inputImg", 0);
        SetUniform2i(s.pLimiar, "uTam", baseW, baseH);
        SetUniform1i(s.pLimiar, "uDaFonte", daFonte ? 1 : 0);
        SetUniform1f(s.pLimiar, "glowFromAlpha", glowFromAlpha);
        SetUniform3f(s.pLimiar, "uLimiar", plan.limiar[0], plan.limiar[1], plan.limiar[2]);
        mb.bindImageTexture(0, dstTex, 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_RGBA32F);
        DispatchComputeSafe(
            mb, static_cast<GLuint>((baseW + 15) / 16), static_cast<GLuint>((baseH + 7) / 8), 1u);
    };

    auto runAfim = [&](GLuint texA, GLuint texB, int modo, const float a[3], const float b[3], GLuint dstTex) {
        glUseProgram(s.pAfim);
        BindTexUnit2D(0, texA);
        SetUniform1i(s.pAfim, "uEntrada", 0);
        BindTexUnit2D(1, texB ? texB : texA);
        SetUniform1i(s.pAfim, "uOutra", 1);
        SetUniform2i(s.pAfim, "uTam", baseW, baseH);
        SetUniform1i(s.pAfim, "uModo", modo);
        SetUniform3f(s.pAfim, "uA", a[0], a[1], a[2]);
        SetUniform3f(s.pAfim, "uB", b[0], b[1], b[2]);
        mb.bindImageTexture(0, dstTex, 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_RGBA32F);
        DispatchComputeSafe(
            mb, static_cast<GLuint>((baseW + 15) / 16), static_cast<GLuint>((baseH + 7) / 8), 1u);
        UnbindTexUnits(2);
    };

    auto runCaixas = [&](int srcSlot, int dstSlot, const float lx[3], const float ly[3], bool subpx, bool cortar) {
        glUseProgram(s.pCaixa);
        SetUniform2i(s.pCaixa, "uTam", baseW, baseH);
        SetUniform1i(s.pCaixa, "uSubpixel", subpx ? 1 : 0);
        SetUniform1i(s.pCaixa, "uEdgeMode", effectiveEdgeMode);
        SetUniform1i(s.pCaixa, "uCortar", cortar ? 1 : 0);
        int curIn = srcSlot;
        int curOut = dstSlot;
        for (int pass = 0; pass < 6; ++pass) {
            const bool vert = (pass >= 3);
            const float* lr = vert ? ly : lx;
            SetUniform1i(s.pCaixa, "uVertical", vert ? 1 : 0);
            SetUniform1i(s.pCaixa, "uQual", pass % 3);
            SetUniform3f(s.pCaixa, "uLarguraRgb", lr[0], lr[1], lr[2]);
            BindTexUnit2D(0, s.tex[curIn]);
            SetUniform1i(s.pCaixa, "uEntrada", 0);
            mb.bindImageTexture(0, s.tex[curOut], 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_RGBA32F);
            const int lines = vert ? baseW : baseH;
            DispatchComputeSafe(mb, static_cast<GLuint>((lines + 31) / 32), 1u, 1u);
            std::swap(curIn, curOut);
        }
    };

    glDisable(GL_BLEND);
    glDisable(GL_SCISSOR_TEST);

    int curLightSlot = 0;
    {
        ComputeBindingGuard guard(mb);
        BeginComputePass(mb);

        runLimiar(chainInBuf->tex, true, s.tex[0]);

        if (plan.hasBias) {
            const float ones[3] = {1.0f, 1.0f, 1.0f};
            const float shift[3] = {plan.negBias ? -1.0f : 0.0f, plan.negBias ? -1.0f : 0.0f, plan.negBias ? -1.0f : 0.0f};
            runAfim(s.tex[0], 0, 0, ones, shift, s.tex[1]);
            const float bWidths[3] = {plan.biasWidth, plan.biasWidth, plan.biasWidth};
            runCaixas(1, 2, bWidths, bWidths, true, true);
            const float sc[3] = {plan.biasScale, plan.biasScale, plan.biasScale};
            const float off[3] = {plan.biasOffset, plan.biasOffset, plan.biasOffset};
            runAfim(s.tex[1], 0, 0, sc, off, s.tex[0]);
        }

        if (show != 1) {
            runCaixas(0, 1, plan.primaryX, plan.primaryY, subpixel, false);
            const float zeros[3] = {0.0f, 0.0f, 0.0f};
            runAfim(s.tex[0], 0, 0, plan.mulMain, zeros, s.tex[2]);
            curLightSlot = 2;
        }

        for (const nova_fx::sultraglow::AfterGlowPass& ag : plan.afterGlows) {
            const int workA = (curLightSlot + 1) % 3;
            const int workB = (curLightSlot + 2) % 3;
            runLimiar(s.tex[curLightSlot], false, s.tex[workA]);
            if (show == 1) {
                curLightSlot = workA;
                continue;
            }
            runCaixas(workA, workB, ag.wx, ag.wy, subpixel, false);
            const float zeros[3] = {0.0f, 0.0f, 0.0f};
            runAfim(s.tex[workA], s.tex[curLightSlot], 1, ag.mul, zeros, s.tex[workB]);
            curLightSlot = workB;
        }
    }
    UnbindTexUnits(4);

    TexBuffer* outBuf = AcquireBuffer(st, baseW, baseH, GL_LINEAR, GL_CLAMP_TO_EDGE, GL_RGBA8);
    if (!outBuf) {
        UnbindTexUnits(4);
        return nullptr;
    }

    glUseProgram(s.pMistura);
    BindTexUnit2D(0, chainInBuf->tex);
    SetUniform1i(s.pMistura, "inputImg", 0);
    BindTexUnit2D(1, s.tex[curLightSlot]);
    SetUniform1i(s.pMistura, "uLuz", 1);
    SetUniform1i(s.pMistura, "show", show);
    SetUniform1f(s.pMistura, "affectAlpha", affectAlpha);
    SetUniform1f(s.pMistura, "sourceOpacity", sourceOpacity);
    SetUniform1i(s.pMistura, "combine", combine);
    SetUniform1f(s.pMistura, "glowUnderSource", glowUnderSource);
    SetUniform4f(s.pMistura, "uPadFade", padL, padR, padB, padT);
    DrawFullscreen(outBuf->fbo, baseW, baseH, st.vao);
    glUseProgram(0);
    UnbindTexUnits(4);
    return outBuf;
}

// ============================================================================
// sglow (Sapphire S_Glow pure GLES 3.00 RGBA16F fragment fast path)
// Uses exact threshold + independent X/Y pyramid downsampling + bilinear-paired
// triple-box blur in RGBA16F (no mantissa/exp encode/decode, no compute images).
// Returns nullptr to fall back to the XML shader.
// ============================================================================
static const char* const kSGlowThreshFrag = R"(#version 300 es
precision highp float;
precision highp int;
in vec2 acScreenNorm;
out vec4 fragColor;
uniform sampler2D uInput;
uniform float uThreshold;
uniform vec3 uThresholdAddColor;
uniform float uGlowFromAlpha;
uniform int uShow;
float sgFinite(float v) {
    uint b = floatBitsToUint(v);
    if ((b & 0x7F800000u) == 0x7F800000u) return 0.0;
    return clamp(v, 0.0, 65504.0);
}
void main() {
    ivec2 T = textureSize(uInput, 0);
    ivec2 p = clamp(ivec2(gl_FragCoord.xy), ivec2(0), max(T - 1, ivec2(0)));
    vec4 t = texelFetch(uInput, p, 0);
    vec3 c = max(t.rgb * t.a, vec3(0.0));
    c = mix(c, vec3(t.a), clamp(uGlowFromAlpha, 0.0, 1.0));
    float soma = c.r + c.g + c.b;
    float fator = 0.0;
    if (soma >= 1e-6) {
        vec3 passa = max(c - (uThreshold + floor(uThresholdAddColor * 255.0 + 0.5) / 255.0), vec3(0.0));
        fator = (passa.r + passa.g + passa.b) / soma / max(1.0 - uThreshold, 1e-6);
    }
    vec3 res = c * fator;
    res = vec3(sgFinite(res.r), sgFinite(res.g), sgFinite(res.b));
    if (uShow == 1) {
        fragColor = vec4(min(res, vec3(1.0)), 1.0);
    } else {
        fragColor = vec4(res, 1.0);
    }
}
)";

static const char* const kSGlowDownFrag = R"(#version 300 es
precision highp float;
precision highp int;
in vec2 acScreenNorm;
out vec4 fragColor;
uniform sampler2D uInput;
uniform ivec2 uFactor;
uniform ivec2 uSrcSize;
float sgFinite(float v) {
    uint b = floatBitsToUint(v);
    if ((b & 0x7F800000u) == 0x7F800000u) return 0.0;
    return clamp(v, 0.0, 65504.0);
}
void main() {
    ivec2 dst = ivec2(gl_FragCoord.xy);
    ivec2 base = dst * uFactor;
    ivec2 fim = min(base + uFactor, uSrcSize);
    vec3 acc = vec3(0.0);
    if (uFactor.x == 4 && uFactor.y == 4 && fim.x - base.x == 4 && fim.y - base.y == 4) {
        vec2 invSrc = 1.0 / vec2(uSrcSize);
        vec2 b = vec2(base);
        acc += texture(uInput, (b + vec2(1.0, 1.0)) * invSrc).rgb;
        acc += texture(uInput, (b + vec2(3.0, 1.0)) * invSrc).rgb;
        acc += texture(uInput, (b + vec2(1.0, 3.0)) * invSrc).rgb;
        acc += texture(uInput, (b + vec2(3.0, 3.0)) * invSrc).rgb;
        acc *= 0.25;
    } else if (uFactor.x == 2 && uFactor.y == 2 && fim.x - base.x == 2 && fim.y - base.y == 2) {
        vec2 invSrc = 1.0 / vec2(uSrcSize);
        acc = texture(uInput, (vec2(base) + vec2(1.0, 1.0)) * invSrc).rgb;
    } else {
        float cnt = 0.0;
        for (int y = base.y; y < fim.y; ++y) {
            for (int x = base.x; x < fim.x; ++x) {
                acc += texelFetch(uInput, ivec2(x, y), 0).rgb;
                cnt += 1.0;
            }
        }
        acc /= max(cnt, 1.0);
    }
    fragColor = vec4(sgFinite(acc.r), sgFinite(acc.g), sgFinite(acc.b), 1.0);
}
)";

static const char* const kSGlowBoxFrag = R"(#version 300 es
precision highp float;
precision highp int;
in vec2 acScreenNorm;
out vec4 fragColor;
uniform sampler2D uInput;
uniform ivec2 uSize;
uniform vec2 uInvSize;
uniform vec3 uWidth;
uniform int uSubpixel;
uniform int uEdgeMode;
uniform int uVertical;
uniform int uQual;
float sgFinite(float v) {
    uint b = floatBitsToUint(v);
    if ((b & 0x7F800000u) == 0x7F800000u) return 0.0;
    return clamp(v, 0.0, 65504.0);
}
int sgMirror(int i, int n) {
    int period = 2 * n;
    i = i - (i / period) * period;
    if (i < 0) i += period;
    return i < n ? i : period - 1 - i;
}
vec3 sgFetch(ivec2 q) {
    bool outside = q.x < 0 || q.y < 0 || q.x >= uSize.x || q.y >= uSize.y;
    if (outside) {
        if (uEdgeMode == 1) {
            q = ivec2(sgMirror(q.x, uSize.x), sgMirror(q.y, uSize.y));
        } else {
            return vec3(0.0);
        }
    }
    return texelFetch(uInput, q, 0).rgb;
}
void main() {
    ivec2 p = clamp(ivec2(gl_FragCoord.xy), ivec2(0), max(uSize - 1, ivec2(0)));
    vec3 w = max(uWidth, vec3(0.0));
    vec3 a = uSubpixel == 1 ? floor(w) : floor(w + 0.5);
    vec3 f = uSubpixel == 1 ? w - a : vec3(0.0);
    vec3 r = floor((a + float(2 - uQual)) / 3.0 + 1e-4);
    vec3 cresce = vec3(equal(a - 3.0 * floor(a / 3.0 + 1e-4), vec3(float(uQual))));
    f *= cresce;
    vec3 dentro = (1.0 - f) / (2.0 * r + 1.0) + f / (2.0 * r + 3.0);
    vec3 ponta = f / (2.0 * r + 3.0);
    int alcance = int(max(r.r, max(r.g, r.b))) + 1;
    int miolo = int(min(r.r, min(r.g, r.b)));

    ivec2 stepI = uVertical == 1 ? ivec2(0, 1) : ivec2(1, 0);
    vec2 stepF = vec2(stepI);
    int coord = uVertical == 1 ? p.y : p.x;
    int limit = uVertical == 1 ? uSize.y : uSize.x;

    vec3 soma = texelFetch(uInput, p, 0).rgb * dentro;
    bool coreInside = (coord - miolo >= 0 && coord + miolo < limit);
    if (coreInside) {
        vec2 centerUv = (vec2(p) + 0.5) * uInvSize;
        vec2 stepUv = stepF * uInvSize;
        vec3 coreAcc = vec3(0.0);
        for (int i = 1; i <= miolo; i += 2) {
            if (i + 1 <= miolo) {
                vec2 off = stepUv * (float(i) + 0.5);
                coreAcc += (texture(uInput, centerUv + off).rgb + texture(uInput, centerUv - off).rgb) * 2.0;
            } else {
                coreAcc += texelFetch(uInput, p + stepI * i, 0).rgb + texelFetch(uInput, p - stepI * i, 0).rgb;
            }
        }
        soma += coreAcc * dentro;
    } else {
        vec3 coreAcc = vec3(0.0);
        for (int i = 1; i <= miolo; ++i) {
            coreAcc += sgFetch(p + stepI * i) + sgFetch(p - stepI * i);
        }
        soma += coreAcc * dentro;
    }

    for (int i = miolo + 1; i <= alcance; ++i) {
        float d = float(i);
        vec3 inBox = step(vec3(d), r + 0.5);
        vec3 peso = dentro * inBox + ponta * (step(vec3(d), r + 1.5) - inBox);
        if (peso.r + peso.g + peso.b <= 0.0) continue;
        soma += peso * (sgFetch(p + stepI * i) + sgFetch(p - stepI * i));
    }

    fragColor = vec4(sgFinite(soma.r), sgFinite(soma.g), sgFinite(soma.b), 1.0);
}
)";

static const char* const kSGlowCombineFrag = R"(#version 300 es
precision highp float;
precision highp int;
in vec2 acScreenNorm;
out vec4 fragColor;
uniform sampler2D uInput;
uniform sampler2D uGlow;
uniform ivec2 uFactor;
uniform ivec2 uGlowSize;
uniform vec3 uLightMul;
uniform float uAffectAlpha;
uniform int uCombine;
uniform float uGlowUnderSource;
uniform float uSourceOpacity;
uniform vec4 uPadFade;
float sgFinite(float v) {
    uint b = floatBitsToUint(v);
    if ((b & 0x7F800000u) == 0x7F800000u) return 0.0;
    return max(v, 0.0);
}
void main() {
    ivec2 T = textureSize(uInput, 0);
    ivec2 p = clamp(ivec2(gl_FragCoord.xy), ivec2(0), max(T - 1, ivec2(0)));
    vec3 blurRgb;
    if (uFactor.x == 1 && uFactor.y == 1) {
        blurRgb = texelFetch(uGlow, p, 0).rgb;
    } else {
        vec2 guv = (vec2(p) + 0.5) / (vec2(uFactor) * vec2(uGlowSize));
        blurRgb = texture(uGlow, clamp(guv, vec2(0.0), vec2(1.0))).rgb;
    }
    blurRgb = vec3(sgFinite(blurRgb.r), sgFinite(blurRgb.g), sgFinite(blurRgb.b));
    vec3 luz = min(blurRgb * uLightMul, vec3(1.0));
    float padFade = 1.0;
    if (uPadFade.x > 0.005) padFade *= smoothstep(0.0, uPadFade.x * 0.40, acScreenNorm.x);
    if (uPadFade.y > 0.005) padFade *= smoothstep(0.0, uPadFade.y * 0.40, 1.0 - acScreenNorm.x);
    if (uPadFade.z > 0.005) padFade *= smoothstep(0.0, uPadFade.z * 0.40, acScreenNorm.y);
    if (uPadFade.w > 0.005) padFade *= smoothstep(0.0, uPadFade.w * 0.40, 1.0 - acScreenNorm.y);
    luz *= padFade;
    float luzPeak = max(luz.r, max(luz.g, luz.b));
    luz *= smoothstep(0.002, 0.008, luzPeak);
    float aLuz = min(max(luz.r, max(luz.g, luz.b)) * uAffectAlpha, 1.0);
    vec4 fonte = texelFetch(uInput, p, 0);
    float q = clamp(uSourceOpacity, 0.0, 1.0);
    float aF = fonte.a * q;
    vec3 s = fonte.rgb * aF;

    vec3 cor;
    float alfa = 1.0 - (1.0 - aLuz) * (1.0 - aF);
    if (uCombine == 0) { cor = luz * s; alfa = aLuz * aF; }
    else if (uCombine == 1) { cor = luz + s; alfa = min(aLuz + aF, 1.0); }
    else if (uCombine == 2) { cor = 1.0 - (1.0 - luz) * (1.0 - s); }
    else if (uCombine == 3) { cor = abs(luz - s); }
    else { cor = mix(2.0 * luz * s, 1.0 - 2.0 * (1.0 - luz) * (1.0 - s), vec3(greaterThanEqual(s, vec3(0.5)))); }

    float sob = clamp(uGlowUnderSource, 0.0, 1.0);
    cor = mix(cor, s + luz * (1.0 - aF), sob);
    alfa = mix(alfa, aF + aLuz * (1.0 - aF), sob);

    cor = clamp(cor, 0.0, 1.0);
    fragColor = alfa > 0.0 ? vec4(min(cor / alfa, vec3(1.0)), alfa) : vec4(0.0);
}
)";

template <typename EvalFn>
TexBuffer* RunNovaSGlow(
    GlRunnerState& st,
    TexBuffer* chainInBuf,
    int baseW,
    int baseH,
    const GlXmlFrameInfo& frame,
    EvalFn&& evalParam) {
    NovaFxState::SGlowState& g = st.novafx.sglow;
    if (!g.progsAttempted) {
        g.progsAttempted = true;
        g.pThresh = LinkProgram(kFullscreenVert, kSGlowThreshFrag, "sglow/thresh");
        g.pDown = LinkProgram(kFullscreenVert, kSGlowDownFrag, "sglow/down");
        g.pBox = LinkProgram(kFullscreenVert, kSGlowBoxFrag, "sglow/box");
        g.pCombine = LinkProgram(kFullscreenVert, kSGlowCombineFrag, "sglow/combine");
        g.progsOk = (g.pThresh != 0 && g.pDown != 0 && g.pBox != 0 && g.pCombine != 0);
        if (!g.progsOk) {
            DestroySGlowState(g, true);
            g.progsAttempted = true;
        }
    }
    if (!g.progsOk || !chainInBuf || baseW <= 0 || baseH <= 0) return nullptr;

    const float pScale = (std::isfinite(frame.pixelScale) && frame.pixelScale > 0.0f) ? frame.pixelScale : 1.0f;
    const float brightness = std::max(0.0f, evalParam("brightness", 0, 2.0f));
    const float colR = evalParam("color", 1, 1.0f);
    const float colG = evalParam("color", 2, 1.0f);
    const float colB = evalParam("color", 3, 1.0f);
    const float threshold = evalParam("threshold", 0, 0.5f);
    const float thrAddR = evalParam("thresholdAddColor", 1, 0.0f);
    const float thrAddG = evalParam("thresholdAddColor", 2, 0.0f);
    const float thrAddB = evalParam("thresholdAddColor", 3, 0.0f);
    const float glowWidth = std::max(0.0f, evalParam("glowWidth", 0, 96.0f));
    const float widthX = std::max(0.0f, evalParam("widthX", 0, 1.0f));
    const float widthY = std::max(0.0f, evalParam("widthY", 0, 1.0f));
    const float widthR = std::max(0.0f, evalParam("widthRed", 0, 1.0f));
    const float widthG = std::max(0.0f, evalParam("widthGreen", 0, 1.2f));
    const float widthB = std::max(0.0f, evalParam("widthBlue", 0, 1.4f));
    const bool subpixel = evalParam("subpixel", 0, 1.0f) > 0.5f;
    const int show = static_cast<int>(std::lround(evalParam("show", 0, 0.0f)));
    const int combine = std::clamp(static_cast<int>(std::lround(evalParam("combine", 0, 2.0f))), 0, 4);
    const int edgeMode = static_cast<int>(std::lround(evalParam("edgeMode", 0, 1.0f)));
    const float affectAlpha = evalParam("affectAlpha", 0, 1.0f);
    const float glowFromAlpha = evalParam("glowFromAlpha", 0, 0.0f);
    const float glowUnderSource = evalParam("glowUnderSource", 0, 0.0f);
    const float sourceOpacity = evalParam("sourceOpacity", 0, 1.0f);
    float padL = 0.0f, padR = 0.0f, padB = 0.0f, padT = 0.0f;
    ComputeWorkPadFractions(frame, padL, padR, padB, padT);
    const int effectiveEdgeMode = (padL > 0.005f || padR > 0.005f || padB > 0.005f || padT > 0.005f) ? 0 : edgeMode;

    if (show == 0 && brightness <= 1e-5f && combine == 2 &&
        sourceOpacity >= 0.9999f && glowUnderSource <= 1e-5f) {
        return chainInBuf;
    }

    if (show == 1) {
        TexBuffer* outBuf = AcquireBuffer(st, baseW, baseH, GL_LINEAR, GL_CLAMP_TO_EDGE, GL_RGBA8);
        if (!outBuf) return nullptr;
        glUseProgram(g.pThresh);
        BindTexUnit2D(0, chainInBuf->tex);
        SetUniform1i(g.pThresh, "uInput", 0);
        SetUniform1f(g.pThresh, "uThreshold", threshold);
        SetUniform3f(g.pThresh, "uThresholdAddColor", thrAddR, thrAddG, thrAddB);
        SetUniform1f(g.pThresh, "uGlowFromAlpha", glowFromAlpha);
        SetUniform1i(g.pThresh, "uShow", 1);
        glDisable(GL_BLEND);
        DrawFullscreen(outBuf->fbo, baseW, baseH, st.vao);
        glUseProgram(0);
        UnbindTexUnits(1);
        return outBuf;
    }

    constexpr float kMaxWidth = 720.0f;
    const float wx[3] = {
        std::clamp(glowWidth * pScale * widthR * widthX, 0.0f, kMaxWidth),
        std::clamp(glowWidth * pScale * widthG * widthX, 0.0f, kMaxWidth),
        std::clamp(glowWidth * pScale * widthB * widthX, 0.0f, kMaxWidth),
    };
    const float wy[3] = {
        std::clamp(glowWidth * pScale * widthR * widthY, 0.0f, kMaxWidth),
        std::clamp(glowWidth * pScale * widthG * widthY, 0.0f, kMaxWidth),
        std::clamp(glowWidth * pScale * widthB * widthY, 0.0f, kMaxWidth),
    };

    auto chooseFactor = [](const float w3[3], int dim) -> int {
        float minPos = 1e9f;
        int posCount = 0;
        for (int c = 0; c < 3; ++c) {
            if (w3[c] > 0.0f) {
                minPos = std::min(minPos, w3[c]);
                ++posCount;
            }
        }
        if (posCount == 0) return 1;
        if (minPos >= 48.0f && dim / 4 >= 32) return 4;
        if (minPos >= 16.0f && dim / 2 >= 32) return 2;
        return 1;
    };

    const int fx = chooseFactor(wx, baseW);
    const int fy = chooseFactor(wy, baseH);
    const int gw = (fx > 1) ? std::max(1, (baseW + fx - 1) / fx) : baseW;
    const int gh = (fy > 1) ? std::max(1, (baseH + fy - 1) / fy) : baseH;

    TexBuffer* threshBuf = AcquireBuffer(st, baseW, baseH, GL_LINEAR, GL_CLAMP_TO_EDGE, GL_RGBA16F, false);
    if (!threshBuf) return nullptr;

    glUseProgram(g.pThresh);
    BindTexUnit2D(0, chainInBuf->tex);
    SetUniform1i(g.pThresh, "uInput", 0);
    SetUniform1f(g.pThresh, "uThreshold", threshold);
    SetUniform3f(g.pThresh, "uThresholdAddColor", thrAddR, thrAddG, thrAddB);
    SetUniform1f(g.pThresh, "uGlowFromAlpha", glowFromAlpha);
    SetUniform1i(g.pThresh, "uShow", 0);
    glDisable(GL_BLEND);
    DrawFullscreen(threshBuf->fbo, baseW, baseH, st.vao);
    glUseProgram(0);
    UnbindTexUnits(1);

    TexBuffer* bufA = nullptr;
    TexBuffer* bufB = nullptr;
    if (fx > 1 || fy > 1) {
        bufA = AcquireBuffer(st, gw, gh, GL_LINEAR, GL_CLAMP_TO_EDGE, GL_RGBA16F, false);
        if (!bufA) {
            ReleasePoolBuffer(threshBuf);
            return nullptr;
        }
        glUseProgram(g.pDown);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, threshBuf->tex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        threshBuf->filter = GL_LINEAR;
        SetUniform1i(g.pDown, "uInput", 0);
        SetUniform2i(g.pDown, "uFactor", fx, fy);
        SetUniform2i(g.pDown, "uSrcSize", baseW, baseH);
        DrawFullscreen(bufA->fbo, gw, gh, st.vao);
        glUseProgram(0);
        UnbindTexUnits(1);
        ReleasePoolBuffer(threshBuf);
    } else {
        bufA = threshBuf;
        threshBuf = nullptr;
    }

    const bool doX = (wx[0] > 0.0f || wx[1] > 0.0f || wx[2] > 0.0f);
    const bool doY = (wy[0] > 0.0f || wy[1] > 0.0f || wy[2] > 0.0f);
    if (doX || doY) {
        bufB = AcquireBuffer(st, gw, gh, GL_LINEAR, GL_CLAMP_TO_EDGE, GL_RGBA16F, false);
        if (!bufB) {
            ReleasePoolBuffer(bufA);
            return nullptr;
        }
        const float swx[3] = {
            wx[0] / static_cast<float>(fx),
            wx[1] / static_cast<float>(fx),
            wx[2] / static_cast<float>(fx),
        };
        const float swy[3] = {
            wy[0] / static_cast<float>(fy),
            wy[1] / static_cast<float>(fy),
            wy[2] / static_cast<float>(fy),
        };
        glUseProgram(g.pBox);
        SetUniform1i(g.pBox, "uInput", 0);
        SetUniform2i(g.pBox, "uSize", gw, gh);
        SetUniform2f(g.pBox, "uInvSize", 1.0f / static_cast<float>(gw), 1.0f / static_cast<float>(gh));
        SetUniform1i(g.pBox, "uSubpixel", subpixel ? 1 : 0);
        SetUniform1i(g.pBox, "uEdgeMode", effectiveEdgeMode);
        glActiveTexture(GL_TEXTURE0);

        auto runAxis = [&](bool vertical, const float widths[3]) {
            SetUniform1i(g.pBox, "uVertical", vertical ? 1 : 0);
            SetUniform3f(g.pBox, "uWidth", widths[0], widths[1], widths[2]);
            for (int qual = 0; qual < 3; ++qual) {
                SetUniform1i(g.pBox, "uQual", qual);
                glBindTexture(GL_TEXTURE_2D, bufA->tex);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
                bufA->filter = GL_LINEAR;
                DrawFullscreen(bufB->fbo, gw, gh, st.vao);
                std::swap(bufA, bufB);
            }
        };
        if (doX) runAxis(false, swx);
        if (doY) runAxis(true, swy);
        glUseProgram(0);
        UnbindTexUnits(1);
        ReleasePoolBuffer(bufB);
    }

    TexBuffer* outBuf = AcquireBuffer(st, baseW, baseH, GL_LINEAR, GL_CLAMP_TO_EDGE, GL_RGBA8);
    if (!outBuf) {
        ReleasePoolBuffer(bufA);
        return nullptr;
    }

    glUseProgram(g.pCombine);
    BindTexUnit2D(0, chainInBuf->tex);
    SetUniform1i(g.pCombine, "uInput", 0);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, bufA->tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    bufA->filter = GL_LINEAR;
    SetUniform1i(g.pCombine, "uGlow", 1);
    SetUniform2i(g.pCombine, "uFactor", fx, fy);
    SetUniform2i(g.pCombine, "uGlowSize", gw, gh);
    SetUniform3f(g.pCombine, "uLightMul", brightness * colR, brightness * colG, brightness * colB);
    SetUniform1f(g.pCombine, "uAffectAlpha", affectAlpha);
    SetUniform1i(g.pCombine, "uCombine", combine);
    SetUniform1f(g.pCombine, "uGlowUnderSource", glowUnderSource);
    SetUniform1f(g.pCombine, "uSourceOpacity", sourceOpacity);
    SetUniform4f(g.pCombine, "uPadFade", padL, padR, padB, padT);
    DrawFullscreen(outBuf->fbo, baseW, baseH, st.vao);
    glUseProgram(0);
    UnbindTexUnits(2);
    ReleasePoolBuffer(bufA);
    return outBuf;
}

// ============================================================================
// S_Sharpen (RGBA16F Domain Transform fast path, exact Nova/Sapphire Best math)
// ============================================================================
const char* kSSharpenJuntoFrag = R"(#version 300 es
precision highp float;
in vec2 acScreenNorm;
out vec4 fragColor;
uniform sampler2D uInput;
uniform sampler2D uCur;
uniform int uUseInput;
uniform ivec2 uSize;
uniform ivec2 uStep;
uniform int uMaxSteps;
uniform float uN;
uniform float uFrac;
uniform float uK;

void main() {
    ivec2 p = ivec2(min(floor(acScreenNorm * vec2(uSize)), vec2(uSize) - 1.0));
    vec3 rgbC = texelFetch(uInput, p, 0).rgb;
    vec3 vC = (uUseInput != 0) ? rgbC : texelFetch(uCur, p, 0).rgb;
    int limite = (uStep.y != 0) ? uSize.y : uSize.x;
    int aqui = (uStep.y != 0) ? p.y : p.x;

    vec3 soma = vC;
    int nE = 0, nD = 0;
    float distE = 0.0, distD = 0.0;
    vec3 endValE = vC, endValD = vC;

    for (int lado = 0; lado < 2; lado++) {
        vec3 antes = rgbC;
        float d = 0.0;
        ivec2 dir = (lado == 0) ? -uStep : uStep;
        int avail = (lado == 0) ? aqui : (limite - 1 - aqui);
        int lim = min(uMaxSteps, avail);
        for (int i = 1; i <= lim; i++) {
            ivec2 q = p + dir * i;
            vec3 rgbQ = texelFetch(uInput, q, 0).rgb;
            vec3 dif = abs(rgbQ - antes);
            d += 1.0 + uK * (dif.r + dif.g + dif.b);
            if (!(d <= uN)) break;
            vec3 vQ = (uUseInput != 0) ? rgbQ : texelFetch(uCur, q, 0).rgb;
            soma += vQ;
            if (lado == 0) { nE = i; distE = d; endValE = vQ; }
            else { nD = i; distD = d; endValD = vQ; }
            antes = rgbQ;
        }
    }
    float cont = float(1 + nE + nD);
    vec3 fora = soma / cont;
    vec3 dentro = vC;
    if (uN > 2.0) {
        vec3 s2 = soma;
        float c2 = cont;
        if (distE > uN - 1.0 && nE > 0) { s2 -= endValE; c2 -= 1.0; }
        if (distD > uN - 1.0 && nD > 0) { s2 -= endValD; c2 -= 1.0; }
        if (c2 > 0.0) dentro = s2 / c2;
    }
    fragColor = vec4(dentro + (fora - dentro) * uFrac, 1.0);
}
)";

const char* kSSharpenSepFrag = R"(#version 300 es
precision highp float;
in vec2 acScreenNorm;
out vec4 fragColor;
uniform sampler2D uInput;
uniform sampler2D uCur;
uniform int uUseInput;
uniform ivec2 uSize;
uniform ivec2 uStep;
uniform int uMaxSteps;
uniform float uN;
uniform float uFrac;
uniform float uK;

const vec3 BRILHO = vec3(5.0, 8.0, 3.0) / 16.0;
vec3 trabalho(vec3 rgb) {
    float l = dot(rgb, BRILHO);
    return vec3(l, rgb.r - l, rgb.b - l);
}

void main() {
    ivec2 p = ivec2(min(floor(acScreenNorm * vec2(uSize)), vec2(uSize) - 1.0));
    vec3 rgbC = texelFetch(uInput, p, 0).rgb;
    vec3 vC = (uUseInput != 0) ? trabalho(rgbC) : texelFetch(uCur, p, 0).rgb;
    int limite = (uStep.y != 0) ? uSize.y : uSize.x;
    int aqui = (uStep.y != 0) ? p.y : p.x;

    vec3 soma = vC;
    ivec2 nE = ivec2(0), nD = ivec2(0);
    vec2 distE = vec2(0.0), distD = vec2(0.0);
    vec3 endValE = vC, endValD = vC;

    for (int lado = 0; lado < 2; lado++) {
        vec3 antes = rgbC;
        vec2 d = vec2(0.0);
        ivec2 dir = (lado == 0) ? -uStep : uStep;
        int avail = (lado == 0) ? aqui : (limite - 1 - aqui);
        int lim = min(uMaxSteps, avail);
        for (int i = 1; i <= lim; i++) {
            ivec2 q = p + dir * i;
            vec3 rgbQ = texelFetch(uInput, q, 0).rgb;
            float la = dot(rgbQ, BRILHO);
            float lb = dot(antes, BRILHO);
            vec3 dc = abs((rgbQ - la) - (antes - lb));
            d += vec2(1.0 + uK * 3.0 * abs(la - lb), 1.0 + uK * (dc.r + dc.g + dc.b));
            ivec2 ja = (lado == 0) ? nE : nD;
            bool x = (ja.x == i - 1) && (d.x <= uN);
            bool y = (ja.y == i - 1) && (d.y <= uN);
            if (!x && !y) break;
            vec3 vQ = (uUseInput != 0) ? trabalho(rgbQ) : texelFetch(uCur, q, 0).rgb;
            if (x) {
                soma.x += vQ.x;
                if (lado == 0) { nE.x = i; distE.x = d.x; endValE.x = vQ.x; }
                else { nD.x = i; distD.x = d.x; endValD.x = vQ.x; }
            }
            if (y) {
                soma.yz += vQ.yz;
                if (lado == 0) { nE.y = i; distE.y = d.y; endValE.yz = vQ.yz; }
                else { nD.y = i; distD.y = d.y; endValD.yz = vQ.yz; }
            }
            antes = rgbQ;
        }
    }
    vec2 cont = vec2(1 + nE + nD);
    vec3 fora = soma / cont.xyy;
    vec3 dentro = vC;
    if (uN > 2.0) {
        vec3 s2 = soma;
        vec2 c2 = cont;
        if (distE.x > uN - 1.0 && nE.x > 0) { s2.x -= endValE.x; c2.x -= 1.0; }
        if (distD.x > uN - 1.0 && nD.x > 0) { s2.x -= endValD.x; c2.x -= 1.0; }
        if (distE.y > uN - 1.0 && nE.y > 0) { s2.yz -= endValE.yz; c2.y -= 1.0; }
        if (distD.y > uN - 1.0 && nD.y > 0) { s2.yz -= endValD.yz; c2.y -= 1.0; }
        if (c2.x > 0.0) dentro.x = s2.x / c2.x;
        if (c2.y > 0.0) dentro.yz = s2.yz / c2.y;
    }
    fragColor = vec4(dentro + (fora - dentro) * uFrac, 1.0);
}
)";

const char* kSSharpenSumFrag = R"(#version 300 es
precision highp float;
in vec2 acScreenNorm;
out vec4 fragColor;
uniform sampler2D uInput;
uniform sampler2D uF0;
uniform sampler2D uF1;
uniform sampler2D uF2;
uniform sampler2D uF3;
uniform ivec2 uSize;
uniform int uJunto;
uniform int uHasF[4];
uniform float uScale[4];
uniform float uAmp;
uniform float uLuma;
uniform float uChroma;
uniform vec3 uRgb;

const vec3 BRILHO = vec3(5.0, 8.0, 3.0) / 16.0;
vec3 trabalho(vec3 rgb) {
    float l = dot(rgb, BRILHO);
    return vec3(l, rgb.r - l, rgb.b - l);
}
vec3 corInteira(vec3 t) { return vec3(t.y, -(5.0 * t.y + 3.0 * t.z) / 8.0, t.z); }

void main() {
    ivec2 p = ivec2(min(floor(acScreenNorm * vec2(uSize)), vec2(uSize) - 1.0));
    vec4 src = texelFetch(uInput, p, 0);
    vec3 sC = (uJunto != 0) ? src.rgb : trabalho(src.rgb);
    vec3 F0 = (uHasF[0] != 0) ? texelFetch(uF0, p, 0).rgb : sC;
    vec3 F1 = (uHasF[1] != 0) ? texelFetch(uF1, p, 0).rgb : sC;
    vec3 F2 = (uHasF[2] != 0) ? texelFetch(uF2, p, 0).rgb : sC;
    vec3 F3 = (uHasF[3] != 0) ? texelFetch(uF3, p, 0).rgb : sC;
    vec3 det[4] = vec3[4](sC - F0, F0 - F1, F1 - F2, F2 - F3);
    vec3 saida;
    if (uJunto != 0) {
        saida = F3;
        for (int i = 0; i < 4; i++) {
            vec3 a = ((uScale[i] - 1.0) * uAmp * uRgb + 1.0) * 2.125;
            saida += tanh(a * det[i] * 0.5);
        }
    } else {
        float brilho = F3.x;
        vec3 cor = corInteira(F3);
        for (int i = 0; i < 4; i++) {
            float g = (uScale[i] - 1.0) * uAmp;
            brilho += tanh((g * uLuma + 1.0) * 2.125 * det[i].x * 0.5);
            cor += tanh((g * uChroma + 1.0) * 2.125 * corInteira(det[i]) * 0.5);
        }
        saida = brilho + cor;
    }
    fragColor = vec4(clamp(saida, 0.0, 1.0), src.a);
}
)";

template <typename EvalFn>
TexBuffer* RunNovaSSharpen(
    GlRunnerState& st,
    TexBuffer* chainInBuf,
    int baseW,
    int baseH,
    const GlXmlFrameInfo& frame,
    EvalFn&& evalParam) {
    NovaFxState::SSharpenState& s = st.novafx.ssharpen;
    if (!s.progsAttempted) {
        s.progsAttempted = true;
        s.pJunto = LinkProgram(kFullscreenVert, kSSharpenJuntoFrag, "ssharpen/junto");
        s.pSep = LinkProgram(kFullscreenVert, kSSharpenSepFrag, "ssharpen/sep");
        s.pSum = LinkProgram(kFullscreenVert, kSSharpenSumFrag, "ssharpen/sum");
        s.progsOk = (s.pJunto != 0 && s.pSep != 0 && s.pSum != 0);
        if (!s.progsOk) {
            DestroySSharpenState(s, true);
            s.progsAttempted = true;
        }
    }
    if (!s.progsOk || !chainInBuf || baseW <= 0 || baseH <= 0) return nullptr;

    const float pScale = (std::isfinite(frame.pixelScale) && frame.pixelScale > 0.0f) ? frame.pixelScale : 1.0f;
    const float sharpenAmp = evalParam("sharpenAmp", 0, 1.0f);
    const float edgeThreshold = evalParam("edgeThreshold", 0, 0.15f);
    const float smallDetailSize = evalParam("smallDetailSize", 0, 2.4f);
    const float scales[4] = {
        evalParam("scaleTiny", 0, 3.0f),
        evalParam("scaleSmall", 0, 1.5f),
        evalParam("scaleMedium", 0, 1.0f),
        evalParam("scaleLarge", 0, 2.0f),
    };
    const float sharpenLuma = evalParam("sharpenLuma", 0, 1.0f);
    const float sharpenChroma = evalParam("sharpenChroma", 0, 1.0f);
    const float sharpenRed = evalParam("sharpenRed", 0, 1.0f);
    const float sharpenGreen = evalParam("sharpenGreen", 0, 1.0f);
    const float sharpenBlue = evalParam("sharpenBlue", 0, 1.0f);

    const float sigma0 = 0.5f * std::max(0.0f, smallDetailSize) * pScale;
    if (sigma0 <= 1e-5f) {
        return chainInBuf;
    }

    const bool junto = (std::fabs(sharpenLuma - sharpenChroma) <= 1e-6f);
    const GLuint filterProg = junto ? s.pJunto : s.pSep;

    // Acquire reusable RGBA16F ping-pong buffers only if driver supports RGBA16F color render target
    TexBuffer* ping = AcquireBuffer(st, baseW, baseH, GL_NEAREST, GL_CLAMP_TO_EDGE, GL_RGBA16F, false);
    TexBuffer* pong = AcquireBuffer(st, baseW, baseH, GL_NEAREST, GL_CLAMP_TO_EDGE, GL_RGBA16F, false);
    if (!ping || !pong) {
        if (ping) ReleasePoolBuffer(ping);
        if (pong) ReleasePoolBuffer(pong);
        return nullptr;
    }

    TexBuffer* levelBufs[4] = {nullptr, nullptr, nullptr, nullptr};
    int hasF[4] = {0, 0, 0, 0};

    auto releaseAllTemp = [&]() {
        ReleasePoolBuffer(ping);
        ReleasePoolBuffer(pong);
        for (int i = 0; i < 4; ++i) {
            if (levelBufs[i]) {
                ReleasePoolBuffer(levelBufs[i]);
                levelBufs[i] = nullptr;
            }
        }
    };

    const float invEdge3 = 1.0f / (std::max(edgeThreshold, 1e-6f) * 3.0f);
    glDisable(GL_BLEND);

    for (int level = 0; level < 4; ++level) {
        const float sigma = sigma0 * std::exp2(static_cast<float>(level));
        const float k = sigma * invEdge3;

        // Collect only active iterations (r > 1.0) — skips no-op passes completely
        float activeR[3] = {0.0f, 0.0f, 0.0f};
        int activeCount = 0;
        for (int iter = 0; iter < 3; ++iter) {
            const float r = 3.0f * sigma * std::exp2(static_cast<float>(2 - iter)) / 7.93725393f;
            if (r > 1.0f) {
                activeR[activeCount++] = r;
            }
        }
        if (activeCount == 0) {
            hasF[level] = 0;
            continue;
        }

        TexBuffer* lvlOut = AcquireBuffer(st, baseW, baseH, GL_NEAREST, GL_CLAMP_TO_EDGE, GL_RGBA16F, false);
        if (!lvlOut) {
            releaseAllTemp();
            return nullptr;
        }

        glUseProgram(filterProg);
        BindTexUnit2D(0, chainInBuf->tex);
        SetUniform1i(filterProg, "uInput", 0);
        SetUniform1i(filterProg, "uCur", 1);
        SetUniform2i(filterProg, "uSize", baseW, baseH);
        SetUniform1f(filterProg, "uK", k);

        TexBuffer* curSrc = nullptr;
        const int totalSubPasses = activeCount * 2;
        for (int sp = 0; sp < totalSubPasses; ++sp) {
            const float r = activeR[sp / 2];
            const bool vertical = ((sp & 1) == 1);
            const float fl = std::floor(r);
            const float n = fl + 1.0f;
            const float frac = r - fl;
            const int maxSteps = std::clamp(static_cast<int>(n), 1, 80);

            const bool isLast = (sp == totalSubPasses - 1);
            TexBuffer* dst = isLast ? lvlOut : ((curSrc == ping) ? pong : ping);

            SetUniform1i(filterProg, "uUseInput", (curSrc == nullptr) ? 1 : 0);
            BindTexUnit2D(1, curSrc ? curSrc->tex : chainInBuf->tex);
            SetUniform2i(filterProg, "uStep", vertical ? 0 : 1, vertical ? 1 : 0);
            SetUniform1i(filterProg, "uMaxSteps", maxSteps);
            SetUniform1f(filterProg, "uN", n);
            SetUniform1f(filterProg, "uFrac", frac);
            DrawFullscreen(dst->fbo, baseW, baseH, st.vao);
            curSrc = dst;
        }

        levelBufs[level] = lvlOut;
        hasF[level] = 1;
    }

    TexBuffer* outBuf = AcquireBuffer(st, baseW, baseH, GL_LINEAR, GL_CLAMP_TO_EDGE, GL_RGBA8);
    if (!outBuf) {
        releaseAllTemp();
        return nullptr;
    }

    glUseProgram(s.pSum);
    BindTexUnit2D(0, chainInBuf->tex);
    SetUniform1i(s.pSum, "uInput", 0);
    for (int i = 0; i < 4; ++i) {
        BindTexUnit2D(static_cast<GLuint>(1 + i), levelBufs[i] ? levelBufs[i]->tex : chainInBuf->tex);
    }
    SetUniform1i(s.pSum, "uF0", 1);
    SetUniform1i(s.pSum, "uF1", 2);
    SetUniform1i(s.pSum, "uF2", 3);
    SetUniform1i(s.pSum, "uF3", 4);
    SetUniform2i(s.pSum, "uSize", baseW, baseH);
    SetUniform1i(s.pSum, "uJunto", junto ? 1 : 0);
    if (const GLint loc = glGetUniformLocation(s.pSum, "uHasF"); loc >= 0) {
        glUniform1iv(loc, 4, hasF);
    }
    if (const GLint loc = glGetUniformLocation(s.pSum, "uScale"); loc >= 0) {
        glUniform1fv(loc, 4, scales);
    }
    SetUniform1f(s.pSum, "uAmp", sharpenAmp);
    SetUniform1f(s.pSum, "uLuma", sharpenLuma);
    SetUniform1f(s.pSum, "uChroma", sharpenChroma);
    SetUniform3f(s.pSum, "uRgb", sharpenRed, sharpenGreen, sharpenBlue);
    DrawFullscreen(outBuf->fbo, baseW, baseH, st.vao);
    glUseProgram(0);
    UnbindTexUnits(5);
    releaseAllTemp();
    return outBuf;
}

// ============================================================================
// Unsharp Mask (single active pyramid level + bilinear Gaussian tap pairing)
// ============================================================================
const char* kUnsharpDownFrag = R"(#version 300 es
precision highp float;
in vec2 acScreenNorm;
out vec4 fragColor;
uniform sampler2D uInput;
uniform vec2 uInvSrcSize;
void main() {
    fragColor = 0.25 * (
        texture(uInput, acScreenNorm + uInvSrcSize * vec2(-1.0, -1.0)) +
        texture(uInput, acScreenNorm + uInvSrcSize * vec2( 1.0, -1.0)) +
        texture(uInput, acScreenNorm + uInvSrcSize * vec2(-1.0,  1.0)) +
        texture(uInput, acScreenNorm + uInvSrcSize * vec2( 1.0,  1.0)));
}
)";

const char* kUnsharpBlurFrag = R"(#version 300 es
precision highp float;
in vec2 acScreenNorm;
out vec4 fragColor;
uniform sampler2D uInput;
uniform vec2 uDir;
uniform vec2 uInvSize;
uniform int uKernel;
uniform float uSigmaPx;
uniform float uRadiusPx;
uniform float uEscala;
uniform int uMaxPairs;

void main() {
    float reach = (uKernel == 1) ? (uRadiusPx + 0.5) : (3.0 * uSigmaPx);
    float passo = max(1.0, reach / uEscala / 16.0);
    float largura = passo * uEscala;
    vec2 stepUv = uDir * uInvSize * passo;

    if (uKernel == 1) {
        // Box kernel (exact interval overlap weight)
        float m = uRadiusPx + 0.5;
        float ate = m / max(largura, 1e-6) + 0.5;
        int n = min(16, int(ceil(ate)));
        vec4 soma = vec4(0.0);
        float total = 0.0;
        for (int i = -n; i <= n; i++) {
            float d = float(i) * largura;
            float p = max(min(d + 0.5 * largura, m) - max(d - 0.5 * largura, -m), 0.0);
            soma += texture(uInput, acScreenNorm + stepUv * float(i)) * p;
            total += p;
        }
        fragColor = soma / max(total, 1e-6);
        return;
    }

    // Symmetric Gaussian kernel with exact bilinear tap pairing (halves texture fetches)
    float inv2s2 = 0.5 / max(uSigmaPx * uSigmaPx, 1e-6);
    vec4 soma = texture(uInput, acScreenNorm);
    float total = 1.0;
    for (int i = 1; i <= uMaxPairs; i += 2) {
        float d1 = float(i) * largura;
        float w1 = exp(-d1 * d1 * inv2s2);
        if (i + 1 <= uMaxPairs) {
            float d2 = float(i + 1) * largura;
            float w2 = exp(-d2 * d2 * inv2s2);
            float wPair = w1 + w2;
            float off = (float(i) * w1 + float(i + 1) * w2) / max(wPair, 1e-6);
            soma += (texture(uInput, acScreenNorm + stepUv * off) +
                     texture(uInput, acScreenNorm - stepUv * off)) * wPair;
            total += 2.0 * wPair;
        } else {
            soma += (texture(uInput, acScreenNorm + stepUv * float(i)) +
                     texture(uInput, acScreenNorm - stepUv * float(i))) * w1;
            total += 2.0 * w1;
        }
    }
    fragColor = soma / max(total, 1e-6);
}
)";

const char* kUnsharpCombineFrag = R"(#version 300 es
precision highp float;
in vec2 acScreenNorm;
out vec4 fragColor;
uniform sampler2D uInput;
uniform sampler2D uBlur;
uniform float uAmount;
uniform float uThreshold;
void main() {
    vec4 orig = texture(uInput, acScreenNorm);
    vec4 blur = texture(uBlur, acScreenNorm);
    vec3 det = orig.rgb - blur.rgb;
    float e = max(max(abs(det.r), abs(det.g)), abs(det.b));
    vec3 res = (e > uThreshold) ? (orig.rgb + det * uAmount) : orig.rgb;
    fragColor = vec4(clamp(res, 0.0, 1.0), orig.a);
}
)";

template <typename EvalFn>
TexBuffer* RunNovaUnsharpMask(
    GlRunnerState& st,
    TexBuffer* chainInBuf,
    int baseW,
    int baseH,
    const GlXmlFrameInfo& frame,
    EvalFn&& evalParam) {
    NovaFxState::UnsharpMaskState& u = st.novafx.unsharpmask;
    if (!u.progsAttempted) {
        u.progsAttempted = true;
        u.pDown = LinkProgram(kFullscreenVert, kUnsharpDownFrag, "unsharp/down");
        u.pBlur = LinkProgram(kFullscreenVert, kUnsharpBlurFrag, "unsharp/blur");
        u.pCombine = LinkProgram(kFullscreenVert, kUnsharpCombineFrag, "unsharp/combine");
        u.progsOk = (u.pDown != 0 && u.pBlur != 0 && u.pCombine != 0);
        if (!u.progsOk) {
            DestroyUnsharpMaskState(u, true);
            u.progsAttempted = true;
        }
    }
    if (!u.progsOk || !chainInBuf || baseW <= 0 || baseH <= 0) return nullptr;

    const float pScale = (std::isfinite(frame.pixelScale) && frame.pixelScale > 0.0f) ? frame.pixelScale : 1.0f;
    const float amount = evalParam("amount", 0, 1.0f);
    const float radius = std::max(0.0f, evalParam("radius", 0, 2.0f));
    const float threshold = evalParam("threshold", 0, 0.0f);
    const int kernel = static_cast<int>(std::lround(evalParam("kernel", 0, 0.0f)));

    if (std::fabs(amount) <= 1e-5f || (kernel == 1 && radius <= 1e-5f)) {
        return chainInBuf;
    }

    const float radiusPx = radius * pScale;
    const float sigmaPx = (0.775f * radius + 0.4f) * pScale;
    const float reachPx = (kernel == 1) ? (radiusPx + 0.5f) : (3.0f * sigmaPx);
    const int degrau = (reachPx <= 16.0f) ? 0 : ((reachPx <= 64.0f) ? 1 : 2);
    const int div = (degrau == 0) ? 1 : ((degrau == 1) ? 4 : 16);
    const float escala = static_cast<float>(div);

    glDisable(GL_BLEND);

    TexBuffer* srcBlur = chainInBuf;
    TexBuffer* down4 = nullptr;
    TexBuffer* down16 = nullptr;
    int bw = baseW;
    int bh = baseH;

    auto releaseTemps = [&]() {
        if (down4) { ReleasePoolBuffer(down4); down4 = nullptr; }
        if (down16) { ReleasePoolBuffer(down16); down16 = nullptr; }
    };

    if (degrau >= 1) {
        const int w4 = std::max(1, baseW / 4);
        const int h4 = std::max(1, baseH / 4);
        down4 = AcquireBuffer(st, w4, h4, GL_LINEAR, GL_CLAMP_TO_EDGE, GL_RGBA8);
        if (!down4) return nullptr;
        glUseProgram(u.pDown);
        BindTexUnit2D(0, chainInBuf->tex);
        SetUniform1i(u.pDown, "uInput", 0);
        SetUniform2f(u.pDown, "uInvSrcSize", 1.0f / static_cast<float>(baseW), 1.0f / static_cast<float>(baseH));
        DrawFullscreen(down4->fbo, w4, h4, st.vao);
        srcBlur = down4;
        bw = w4;
        bh = h4;
    }
    if (degrau == 2) {
        const int w16 = std::max(1, baseW / 16);
        const int h16 = std::max(1, baseH / 16);
        down16 = AcquireBuffer(st, w16, h16, GL_LINEAR, GL_CLAMP_TO_EDGE, GL_RGBA8);
        if (!down16) {
            releaseTemps();
            return nullptr;
        }
        glUseProgram(u.pDown);
        BindTexUnit2D(0, down4->tex);
        SetUniform1i(u.pDown, "uInput", 0);
        SetUniform2f(u.pDown, "uInvSrcSize", 1.0f / static_cast<float>(bw), 1.0f / static_cast<float>(bh));
        DrawFullscreen(down16->fbo, w16, h16, st.vao);
        ReleasePoolBuffer(down4);
        down4 = nullptr;
        srcBlur = down16;
        bw = w16;
        bh = h16;
    }

    TexBuffer* blurH = AcquireBuffer(st, bw, bh, GL_LINEAR, GL_CLAMP_TO_EDGE, GL_RGBA8);
    TexBuffer* blurV = AcquireBuffer(st, bw, bh, GL_LINEAR, GL_CLAMP_TO_EDGE, GL_RGBA8);
    if (!blurH || !blurV) {
        if (blurH) ReleasePoolBuffer(blurH);
        if (blurV) ReleasePoolBuffer(blurV);
        releaseTemps();
        return nullptr;
    }

    const float passo = std::max(1.0f, reachPx / escala / 16.0f);
    const float largura = passo * escala;
    const float ate = (kernel == 1)
        ? ((radiusPx + 0.5f) / std::max(largura, 1e-6f) + 0.5f)
        : (4.5f * sigmaPx / std::max(largura, 1e-6f));
    const int maxPairs = std::clamp(static_cast<int>(std::ceil(ate)), 1, 16);

    glUseProgram(u.pBlur);
    SetUniform1i(u.pBlur, "uInput", 0);
    SetUniform2f(u.pBlur, "uInvSize", 1.0f / static_cast<float>(bw), 1.0f / static_cast<float>(bh));
    SetUniform1i(u.pBlur, "uKernel", kernel);
    SetUniform1f(u.pBlur, "uSigmaPx", sigmaPx);
    SetUniform1f(u.pBlur, "uRadiusPx", radiusPx);
    SetUniform1f(u.pBlur, "uEscala", escala);
    SetUniform1i(u.pBlur, "uMaxPairs", maxPairs);

    BindTexUnit2D(0, srcBlur->tex);
    SetUniform2f(u.pBlur, "uDir", 1.0f, 0.0f);
    DrawFullscreen(blurH->fbo, bw, bh, st.vao);

    releaseTemps();

    BindTexUnit2D(0, blurH->tex);
    SetUniform2f(u.pBlur, "uDir", 0.0f, 1.0f);
    DrawFullscreen(blurV->fbo, bw, bh, st.vao);
    ReleasePoolBuffer(blurH);

    TexBuffer* outBuf = AcquireBuffer(st, baseW, baseH, GL_LINEAR, GL_CLAMP_TO_EDGE, GL_RGBA8);
    if (!outBuf) {
        ReleasePoolBuffer(blurV);
        return nullptr;
    }
    glUseProgram(u.pCombine);
    BindTexUnit2D(0, chainInBuf->tex);
    SetUniform1i(u.pCombine, "uInput", 0);
    BindTexUnit2D(1, blurV->tex);
    SetUniform1i(u.pCombine, "uBlur", 1);
    SetUniform1f(u.pCombine, "uAmount", amount);
    SetUniform1f(u.pCombine, "uThreshold", threshold);
    DrawFullscreen(outBuf->fbo, baseW, baseH, st.vao);
    glUseProgram(0);
    UnbindTexUnits(2);
    ReleasePoolBuffer(blurV);
    return outBuf;
}

// ============================================================================
// tracery (DRAGOY Tracery multi-pass GLES 3.0 detection, connections & MSDF)
// Mirrors PasseDoTracery (Ly09)
// ============================================================================
GLuint GetTraceryProg(NovaFxState::TraceryState& tr, const std::string& filename) {
    if (auto it = tr.progs.find(filename); it != tr.progs.end()) return it->second;
    if (tr.failedProgs.count(filename)) return 0;
    if (!tr.loadedComum) {
        tr.loadedComum = true;
        ReadAssetText("tracery/comum.glsl", tr.comumGlsl);
    }
    std::string body;
    if (tr.comumGlsl.empty() || !ReadAssetText("tracery/" + filename, body) || body.empty()) {
        tr.failedProgs.insert(filename);
        return 0;
    }
    const std::string fullSrc = std::string("#version 300 es\n") + tr.comumGlsl + "\n" + body;
    const std::string label = "tracery/" + filename;
    GLuint prog = LinkProgram(kFullscreenVert, fullSrc.c_str(), label.c_str());
    if (prog == 0) {
        tr.failedProgs.insert(filename);
        return 0;
    }
    tr.progs[filename] = prog;
    return prog;
}

template <typename EvalFn>
TexBuffer* RunNovaTracery(
    GlRunnerState& st,
    TexBuffer* chainInBuf,
    int baseW,
    int baseH,
    int x0,
    int y0,
    int cw,
    int ch,
    const GlXmlFrameInfo& frame,
    EvalFn&& evalParam) {
    NovaFxState::TraceryState& tr = st.novafx.tracery;
    if (tr.r32uiUnsupported) return nullptr;

    const GLuint pDist = GetTraceryProg(tr, "distancia.frag");
    const GLuint pMasc = GetTraceryProg(tr, "mascara.frag");
    const GLuint pGrade = GetTraceryProg(tr, "grade.frag");
    const GLuint pLinhas = GetTraceryProg(tr, "linhas.frag");
    const GLuint pDesenho = GetTraceryProg(tr, "desenho.frag");
    if (!pDist || !pMasc || !pGrade || !pLinhas || !pDesenho) return nullptr;

    if (!tr.fontAttempted) {
        tr.fontAttempted = true;
        std::vector<uint8_t> bytes;
        if (ReadAssetBytes("tracery/atlas.png", bytes) && !bytes.empty()) {
            sk_sp<SkData> encoded = SkData::MakeWithCopy(bytes.data(), bytes.size());
            std::unique_ptr<SkCodec> codec = encoded ? SkCodec::MakeFromData(std::move(encoded)) : nullptr;
            if (codec) {
                const SkImageInfo info = codec->getInfo();
                const int aw = info.width();
                const int ah = info.height();
                if (aw > 0 && ah > 0) {
                    std::vector<uint8_t> rgba(static_cast<size_t>(aw) * static_cast<size_t>(ah) * 4u);
                    const SkImageInfo dstInfo = SkImageInfo::Make(aw, ah, kRGBA_8888_SkColorType, kUnpremul_SkAlphaType, nullptr);
                    if (codec->getPixels(dstInfo, rgba.data(), static_cast<size_t>(aw) * 4u) == SkCodec::kSuccess) {
                        tr.fontTex = UploadRgba8Tex(aw, ah, GL_LINEAR, GL_CLAMP_TO_EDGE, rgba.data());
                    }
                }
            }
        }
    }
    if (tr.fontTex == 0) return nullptr;

    TexBuffer* premulBuf = PremulChainIntoBuf(st, chainInBuf, baseW, baseH);
    if (!premulBuf) return nullptr;

    const float pixelScale = (std::isfinite(frame.pixelScale) && frame.pixelScale > 0.0f) ? frame.pixelScale : 1.0f;
    const bool showMask = evalParam("showMask", 0, 0.0f) > 0.5f;
    const float blurStrength = std::max(evalParam("blurStrength", 0, 5.0f) * pixelScale, 0.0f);
    const float threshold = evalParam("threshold", 0, 50.0f);
    const bool alphaLayer = evalParam("alphaLayer", 0, 0.0f) > 0.5f;
    const int detQual = static_cast<int>(std::lround(evalParam("detectionQuality", 0, 1.0f)));
    const bool enableBoxes = evalParam("enableBoxes", 0, 0.0f) > 0.5f;
    const float borderThick = evalParam("borderThickness", 0, 2.0f);
    const float fillOpacity = evalParam("fillOpacity", 0, 0.0f);
    const bool enableGaps = evalParam("enableGaps", 0, 0.0f) > 0.5f;
    const float gapSize = evalParam("gapSize", 0, 0.3f);
    const bool enableText = evalParam("enableText", 0, 1.0f) > 0.5f;
    const float fontScale = evalParam("fontScale", 0, 7.0f);
    const float textVertOff = evalParam("textVerticalOffset", 0, -0.032f);
    const bool enableMarkers = evalParam("enableMarkers", 0, 1.0f) > 0.5f;
    const int markerType = static_cast<int>(std::lround(evalParam("markerType", 0, 1.0f))) - 1;
    const float markerSize = evalParam("markerSize", 0, 5.0f);
    const float markerLineThick = evalParam("markerLineThickness", 0, 1.0f);
    const bool enableLines = evalParam("enableLines", 0, 1.0f) > 0.5f;
    const int connType = static_cast<int>(std::lround(evalParam("connectionType", 0, 1.0f))) - 1;
    const float lineOpacity = evalParam("lineOpacity", 0, 0.8f);
    const float lineThick = evalParam("lineThickness", 0, 1.0f);
    const float curvature = evalParam("curvature", 0, 0.5f);
    const bool enableDash = evalParam("enableDash", 0, 1.0f) > 0.5f;
    const float dashLen = evalParam("dashLength", 0, 10.0f);
    const float gapLen = evalParam("gapLength", 0, 10.0f);
    const bool enableArrows = evalParam("enableArrows", 0, 0.0f) > 0.5f;
    const float arrowSize = evalParam("arrowSize", 0, 15.0f);
    const float arrowAngle = evalParam("arrowAngle", 0, 0.5f);
    const float arrowPos = evalParam("arrowPosition", 0, 0.5f);
    const bool filledArrows = evalParam("filledArrows", 0, 0.0f) > 0.5f;
    const bool needDetect = enableBoxes || enableText || enableMarkers || enableLines;

    const int sMeio = std::max(2, static_cast<int>(std::lround(
        static_cast<float>(nova_fx::tracery::PassoDaQualidade(detQual)) * pixelScale * 0.5f)) * 2);
    const int passoPx = sMeio / 2;
    const int gradeW = nova_fx::tracery::PontosDaGrade(cw, passoPx);
    const int gradeH = nova_fx::tracery::PontosDaGrade(ch, passoPx);

    auto setBaseUniforms = [&](GLuint p) {
        SetUniform2i(p, "uTamanho", cw, ch);
        SetUniform2i(p, "uOrigem", x0, y0);
        SetUniform1i(p, "uDePe", 1);
    };

    TexBuffer* horizBuf = nullptr;
    if (showMask || needDetect) {
        const int hw = showMask ? cw : gradeW;
        if (hw > 0 && ch > 0) {
            horizBuf = AcquireBuffer(st, hw, ch, GL_NEAREST, GL_CLAMP_TO_EDGE, GL_R32UI, false);
            if (!horizBuf) {
                ReleasePoolBuffer(premulBuf);
                tr.r32uiUnsupported = true;
                return nullptr;
            }
            glUseProgram(pDist);
            BindTexUnit2D(0, premulBuf->tex);
            SetUniform1i(pDist, "uEntrada", 0);
            setBaseUniforms(pDist);
            SetUniform1i(pDist, "uPassoX", showMask ? 1 : passoPx);
            SetUniform4f(
                pDist, "uChave",
                evalParam("keyColor", 0, 0.0f),
                evalParam("keyColor", 1, 0.0f),
                evalParam("keyColor", 2, 0.0f),
                evalParam("keyColor", 3, 1.0f));
            SetUniform1f(pDist, "uRaio", blurStrength);
            glDisable(GL_BLEND);
            glDisable(GL_SCISSOR_TEST);
            DrawFullscreen(horizBuf->fbo, hw, ch, st.vao);
        }
    }

    TexBuffer* maskBuf = nullptr;
    if (showMask && horizBuf) {
        maskBuf = AcquireBuffer(st, cw, ch, GL_NEAREST, GL_CLAMP_TO_EDGE, GL_RGBA8);
        if (!maskBuf) {
            ReleasePoolBuffer(horizBuf);
            ReleasePoolBuffer(premulBuf);
            return nullptr;
        }
        glUseProgram(pMasc);
        BindTexUnit2D(0, horizBuf->tex);
        SetUniform1i(pMasc, "uHorizontal", 0);
        setBaseUniforms(pMasc);
        SetUniform1f(pMasc, "uRaio", blurStrength);
        SetUniform1f(pMasc, "uLimiar", threshold);
        DrawFullscreen(maskBuf->fbo, cw, ch, st.vao);
    }

    std::vector<float> caixas;
    if (needDetect && horizBuf && gradeW > 0 && gradeH > 0) {
        const int cols32 = (gradeW + 31) / 32;
        if (tr.fboGrade == 0 || tr.grW != cols32 || tr.grH != gradeH) {
            if (!AllocImmutableFbo(tr.texGrade, tr.fboGrade, cols32, gradeH, GL_RGBA8)) {
                ReleasePoolBuffer(maskBuf);
                ReleasePoolBuffer(horizBuf);
                ReleasePoolBuffer(premulBuf);
                return nullptr;
            }
            tr.grW = cols32;
            tr.grH = gradeH;
        }
        glUseProgram(pGrade);
        BindTexUnit2D(0, horizBuf->tex);
        SetUniform1i(pGrade, "uHorizontal", 0);
        setBaseUniforms(pGrade);
        SetUniform1f(pGrade, "uRaio", blurStrength);
        SetUniform1f(pGrade, "uLimiar", threshold);
        SetUniform1i(pGrade, "uMeio", passoPx);
        SetUniform1i(pGrade, "uColunaH", showMask ? passoPx : 1);
        SetUniform2i(pGrade, "uGrade", gradeW, gradeH);
        DrawFullscreen(tr.fboGrade, cols32, gradeH, st.vao);

        const size_t readSize = static_cast<size_t>(cols32) * 4u * static_cast<size_t>(gradeH);
        if (tr.gradeReadBuf.size() < readSize) tr.gradeReadBuf.resize(readSize);
        glPixelStorei(GL_PACK_ALIGNMENT, 4);
        glBindFramebuffer(GL_FRAMEBUFFER, tr.fboGrade);
        glReadPixels(0, 0, cols32, gradeH, GL_RGBA, GL_UNSIGNED_BYTE, tr.gradeReadBuf.data());
        glBindFramebuffer(GL_FRAMEBUFFER, 0);

        caixas = nova_fx::tracery::CaixasDaGrade(tr.gradeReadBuf.data(), gradeW, gradeH, cw, ch, sMeio);
    }
    ReleasePoolBuffer(horizBuf);

    const int nBoxes = std::min(static_cast<int>(caixas.size() / 4u), 512);
    std::vector<int32_t> ligacoes;
    if (enableLines && nBoxes > 1) {
        ligacoes = nova_fx::tracery::Ligacoes(connType, caixas, static_cast<float>(cw), static_cast<float>(ch));
    }

    // Upload caixas -> RGBA32F (512 x 1)
    if (tr.texCaixas == 0) {
        if (!AllocImmutableTex(tr.texCaixas, 512, 1, GL_RGBA32F, GL_NEAREST)) {
            ReleasePoolBuffer(maskBuf);
            ReleasePoolBuffer(premulBuf);
            return nullptr;
        }
    }
    {
        float boxUpload[512 * 4]{};
        const int copyN = std::min(nBoxes * 4, 512 * 4);
        for (int i = 0; i < copyN; ++i) boxUpload[i] = caixas[static_cast<size_t>(i)];
        glBindTexture(GL_TEXTURE_2D, tr.texCaixas);
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 512, 1, GL_RGBA, GL_FLOAT, boxUpload);
        glBindTexture(GL_TEXTURE_2D, 0);
    }

    // Upload ligacoes -> RGBA32F (1024 x rows)
    const int nPairs = static_cast<int>(ligacoes.size() / 2u);
    const int ligRows = std::max(1, (nPairs + 1023) / 1024);
    if (tr.texLigacoes == 0 || tr.ligH < ligRows) {
        if (!AllocImmutableTex(tr.texLigacoes, 1024, ligRows, GL_RGBA32F, GL_NEAREST)) {
            ReleasePoolBuffer(maskBuf);
            ReleasePoolBuffer(premulBuf);
            return nullptr;
        }
        tr.ligH = ligRows;
    }
    {
        std::vector<float> ligBuf(static_cast<size_t>(tr.ligH) * 1024u * 4u, 0.0f);
        for (int i = 0; i < nPairs; ++i) {
            ligBuf[static_cast<size_t>(i) * 4u + 0u] = static_cast<float>(ligacoes[static_cast<size_t>(i) * 2u + 0u]);
            ligBuf[static_cast<size_t>(i) * 4u + 1u] = static_cast<float>(ligacoes[static_cast<size_t>(i) * 2u + 1u]);
        }
        glBindTexture(GL_TEXTURE_2D, tr.texLigacoes);
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 1024, ligRows, GL_RGBA, GL_FLOAT, ligBuf.data());
        glBindTexture(GL_TEXTURE_2D, 0);
    }

    nova_fx::tracery::TraceryMedidas med;
    med.caixas = enableBoxes;
    med.texto = enableText;
    med.escalaDoTexto = fontScale;
    med.alturaDoTexto = textVertOff;
    med.espessuraDaBorda = borderThick * pixelScale;
    med.marcadores = enableMarkers;
    med.tamanhoDoMarcador = markerSize * pixelScale;
    med.tracoDoMarcador = markerLineThick * pixelScale;
    med.linhas = enableLines;
    med.espessuraDaLinha = lineThick * pixelScale;
    med.curvatura = curvature;
    med.setas = enableArrows;
    med.tamanhoDaSeta = arrowSize * pixelScale;
    med.anguloDaSeta = arrowAngle;
    med.posicaoDaSeta = arrowPos;
    const nova_fx::tracery::TraceryListas listas = nova_fx::tracery::CalcBlocos(caixas, ligacoes, cw, ch, med);

    // Upload blocos -> RGBA32UI (nx x ny)
    if (tr.texBlocos == 0 || tr.blkW != listas.nx || tr.blkH != listas.ny) {
        if (!AllocImmutableTex(tr.texBlocos, listas.nx, listas.ny, GL_RGBA32UI, GL_NEAREST)) {
            ReleasePoolBuffer(maskBuf);
            ReleasePoolBuffer(premulBuf);
            return nullptr;
        }
        tr.blkW = listas.nx;
        tr.blkH = listas.ny;
    }
    glBindTexture(GL_TEXTURE_2D, tr.texBlocos);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, listas.nx, listas.ny, GL_RGBA_INTEGER, GL_UNSIGNED_INT, listas.cabecalho.data());
    glBindTexture(GL_TEXTURE_2D, 0);

    // Upload indices -> R32UI (4096 x idxRows)
    const int idxRows = std::max(1, (static_cast<int>(listas.indices.size()) + 4095) / 4096);
    if (tr.texIndices == 0 || tr.idxH < idxRows) {
        if (!AllocImmutableTex(tr.texIndices, 4096, idxRows, GL_R32UI, GL_NEAREST)) {
            ReleasePoolBuffer(maskBuf);
            ReleasePoolBuffer(premulBuf);
            return nullptr;
        }
        tr.idxH = idxRows;
    }
    {
        std::vector<uint32_t> padIdx(static_cast<size_t>(idxRows) * 4096u, 0u);
        for (size_t i = 0; i < listas.indices.size(); ++i) padIdx[i] = listas.indices[i];
        glBindTexture(GL_TEXTURE_2D, tr.texIndices);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 4096, idxRows, GL_RED_INTEGER, GL_UNSIGNED_INT, padIdx.data());
        glBindTexture(GL_TEXTURE_2D, 0);
    }

    const bool temLinhas = (enableLines && nBoxes > 1 && nPairs > 0);
    if (temLinhas) {
        if (tr.fboLinhas == 0 || tr.linW != cw || tr.linH != ch) {
            if (!AllocImmutableFbo(tr.texLinhas, tr.fboLinhas, cw, ch, GL_R32UI)) {
                ReleasePoolBuffer(maskBuf);
                ReleasePoolBuffer(premulBuf);
                tr.r32uiUnsupported = true;
                return nullptr;
            }
            tr.linW = cw;
            tr.linH = ch;
        }
        glUseProgram(pLinhas);
        BindTexUnit2D(0, tr.texCaixas);
        SetUniform1i(pLinhas, "uCaixas", 0);
        BindTexUnit2D(1, tr.texLigacoes);
        SetUniform1i(pLinhas, "uLigacoes", 1);
        BindTexUnit2D(2, tr.texBlocos);
        SetUniform1i(pLinhas, "uBlocos", 2);
        BindTexUnit2D(3, tr.texIndices);
        SetUniform1i(pLinhas, "uIndices", 3);
        setBaseUniforms(pLinhas);
        SetUniform1i(pLinhas, "uBloco", listas.lado);
        SetUniform1f(pLinhas, "CONNECTION_LINE_THICKNESS", lineThick * pixelScale);
        SetUniform1f(pLinhas, "CONNECTION_BEZIER_CURVATURE", curvature);
        SetUniform1i(pLinhas, "CONNECTION_ENABLE_DASH", enableDash ? 1 : 0);
        SetUniform1f(pLinhas, "CONNECTION_LINE_DASH_LENGTH", dashLen * pixelScale);
        SetUniform1f(pLinhas, "CONNECTION_LINE_GAP_LENGTH", gapLen * pixelScale);
        SetUniform1i(pLinhas, "ARROW_ENABLED", enableArrows ? 1 : 0);
        SetUniform1f(pLinhas, "ARROW_SIZE", arrowSize * pixelScale);
        SetUniform1f(pLinhas, "ARROW_ANGLE", arrowAngle);
        SetUniform1f(pLinhas, "ARROW_POSITION", arrowPos);
        SetUniform1i(pLinhas, "ARROW_FILLED", filledArrows ? 1 : 0);
        glDisable(GL_BLEND);
        glDisable(GL_SCISSOR_TEST);
        DrawFullscreen(tr.fboLinhas, cw, ch, st.vao);
    }

    TexBuffer* rawOutBuf = AcquireBuffer(st, baseW, baseH, GL_NEAREST, GL_CLAMP_TO_EDGE, GL_RGBA8);
    if (!rawOutBuf) {
        ReleasePoolBuffer(maskBuf);
        ReleasePoolBuffer(premulBuf);
        return nullptr;
    }

    glUseProgram(pDesenho);
    BindTexUnit2D(0, premulBuf->tex);
    SetUniform1i(pDesenho, "uEntrada", 0);
    BindTexUnit2D(1, maskBuf ? maskBuf->tex : premulBuf->tex);
    SetUniform1i(pDesenho, "uMascara", 1);
    BindTexUnit2D(2, tr.texCaixas);
    SetUniform1i(pDesenho, "uCaixas", 2);
    BindTexUnit2D(3, temLinhas ? tr.texLinhas : tr.texIndices);
    SetUniform1i(pDesenho, "uLinhas", 3);
    BindTexUnit2D(4, tr.fontTex);
    SetUniform1i(pDesenho, "fontTexture", 4);
    BindTexUnit2D(5, tr.texBlocos);
    SetUniform1i(pDesenho, "uBlocos", 5);
    BindTexUnit2D(6, tr.texIndices);
    SetUniform1i(pDesenho, "uIndices", 6);
    setBaseUniforms(pDesenho);
    SetUniform1f(pDesenho, "uEscala", pixelScale);
    SetUniform1i(pDesenho, "uBloco", listas.lado);
    SetUniform1i(pDesenho, "uTemLinhas", temLinhas ? 1 : 0);
    SetUniform1i(pDesenho, "showMask", showMask ? 1 : 0);
    SetUniform1i(pDesenho, "bboxCount", nBoxes);
    SetUniform1i(pDesenho, "alphaLayerMode", alphaLayer ? 1 : 0);
    SetUniform4f(
        pDesenho, "BOX_BORDER_COLOR",
        evalParam("borderColor", 0, 1.0f), evalParam("borderColor", 1, 0.2f),
        evalParam("borderColor", 2, 0.2f), evalParam("borderColor", 3, 1.0f));
    SetUniform1f(pDesenho, "BOX_BORDER_THICKNESS", borderThick * pixelScale);
    SetUniform4f(
        pDesenho, "BOX_FILL_COLOR",
        evalParam("fillColor", 0, 1.0f), evalParam("fillColor", 1, 1.0f),
        evalParam("fillColor", 2, 1.0f), evalParam("fillColor", 3, 1.0f));
    SetUniform1f(pDesenho, "BOX_FILL_OPACITY", fillOpacity);
    SetUniform1i(pDesenho, "BOX_ENABLED", enableBoxes ? 1 : 0);
    SetUniform1i(pDesenho, "BOX_ENABLE_GAP", enableGaps ? 1 : 0);
    SetUniform1f(pDesenho, "BOX_GAP_SIZE", gapSize);
    SetUniform4f(
        pDesenho, "TEXT_COLOR",
        evalParam("textColor", 0, 1.0f), evalParam("textColor", 1, 1.0f),
        evalParam("textColor", 2, 1.0f), evalParam("textColor", 3, 1.0f));
    SetUniform1f(pDesenho, "TEXT_SCALE", fontScale);
    SetUniform1f(pDesenho, "TEXT_VERTICAL_OFFSET", textVertOff);
    SetUniform1i(pDesenho, "TEXT_ENABLED", enableText ? 1 : 0);
    SetUniform1i(pDesenho, "MARKER_TYPE", markerType);
    SetUniform1i(pDesenho, "MARKER_ENABLED", enableMarkers ? 1 : 0);
    SetUniform4f(
        pDesenho, "MARKER_COLOR",
        evalParam("markerColor", 0, 0.0f), evalParam("markerColor", 1, 1.0f),
        evalParam("markerColor", 2, 0.0f), evalParam("markerColor", 3, 1.0f));
    SetUniform1f(pDesenho, "MARKER_SIZE", markerSize * pixelScale);
    SetUniform1f(pDesenho, "MARKER_LINE_THICKNESS", markerLineThick * pixelScale);
    SetUniform4f(
        pDesenho, "CONNECTION_LINE_COLOR",
        evalParam("lineColor", 0, 1.0f), evalParam("lineColor", 1, 1.0f),
        evalParam("lineColor", 2, 1.0f), lineOpacity);
    glDisable(GL_BLEND);
    glDisable(GL_SCISSOR_TEST);
    DrawFullscreen(rawOutBuf->fbo, baseW, baseH, st.vao);
    glUseProgram(0);
    UnbindTexUnits(8);

    ReleasePoolBuffer(maskBuf);
    ReleasePoolBuffer(premulBuf);
    TexBuffer* outBuf = UnpremulChainToOut(st, rawOutBuf, baseW, baseH);
    ReleasePoolBuffer(rawOutBuf);
    return outBuf;
}

// ============================================================================
// curvetracer (Satori Curve Tracer multi-pass GLES 3.0 vision + strips + halo)
// Mirrors PasseDoCurveTracer (Lyw8 / Lpr)
// ============================================================================
template <typename EvalFn>
TexBuffer* RunNovaCurveTracer(
    GlRunnerState& st,
    TexBuffer* chainInBuf,
    int baseW,
    int baseH,
    int x0,
    int y0,
    int cw,
    int ch,
    const GlXmlFrameInfo& frame,
    EvalFn&& evalParam) {
    NovaFxState::CurveTracerState& ct = st.novafx.curvetracer;
    if (!ct.progsAttempted) {
        ct.progsAttempted = true;
        std::string comum, cinzaFrag, linhaVert, linhaFrag, finalFrag;
        if (ReadAssetText("curvetracer/comum.glsl", comum) &&
            ReadAssetText("curvetracer/cinza.frag", cinzaFrag) &&
            ReadAssetText("curvetracer/linha.vert", linhaVert) &&
            ReadAssetText("curvetracer/linha.frag", linhaFrag) &&
            ReadAssetText("curvetracer/final.frag", finalFrag)) {
            const std::string hdr = std::string("#version 300 es\n") + comum + "\n";
            ct.pCinza = LinkProgram(kFullscreenVert, (hdr + cinzaFrag).c_str(), "curvetracer/cinza.frag");
            ct.pLinha = LinkProgram((hdr + linhaVert).c_str(), (hdr + linhaFrag).c_str(), "curvetracer/linha");
            ct.pFinal = LinkProgram(kFullscreenVert, (hdr + finalFrag).c_str(), "curvetracer/final.frag");
            ct.progsOk = (ct.pCinza != 0 && ct.pLinha != 0 && ct.pFinal != 0);
        }
        if (!ct.progsOk) {
            DestroyCurveTracerState(ct, true);
            ct.progsAttempted = true;
        }
    }
    if (!ct.progsOk) return nullptr;

    TexBuffer* premulBuf = PremulChainIntoBuf(st, chainInBuf, baseW, baseH);
    if (!premulBuf) return nullptr;

    const int cinzaW = (cw + 3) / 4;
    if (ct.fboCinza == 0 || ct.czW != cinzaW || ct.czH != ch) {
        if (ct.fboCinza != 0) { glDeleteFramebuffers(1, &ct.fboCinza); ct.fboCinza = 0; }
        if (ct.texCinza != 0) { glDeleteTextures(1, &ct.texCinza); ct.texCinza = 0; }
        if (!AllocImmutableFbo(ct.texCinza, ct.fboCinza, cinzaW, ch, GL_RGBA8)) {
            ReleasePoolBuffer(premulBuf);
            return nullptr;
        }
        ct.czW = cinzaW;
        ct.czH = ch;
    }

    auto setBaseUniforms = [&](GLuint p) {
        SetUniform2i(p, "uTamanho", cw, ch);
        SetUniform2i(p, "uOrigem", x0, y0);
        SetUniform1i(p, "uDePe", 1);
    };

    glDisable(GL_BLEND);
    glDisable(GL_SCISSOR_TEST);
    glUseProgram(ct.pCinza);
    BindTexUnit2D(0, premulBuf->tex);
    SetUniform1i(ct.pCinza, "uEntrada", 0);
    setBaseUniforms(ct.pCinza);
    DrawFullscreen(ct.fboCinza, cinzaW, ch, st.vao);
    glUseProgram(0);

    const size_t readSize = static_cast<size_t>(cinzaW) * 4u * static_cast<size_t>(ch);
    if (ct.readBuf.size() < readSize) ct.readBuf.resize(readSize);
    glPixelStorei(GL_PACK_ALIGNMENT, 4);
    glBindFramebuffer(GL_FRAMEBUFFER, ct.fboCinza);
    glReadPixels(0, 0, cinzaW, ch, GL_RGBA, GL_UNSIGNED_BYTE, ct.readBuf.data());
    glBindFramebuffer(GL_FRAMEBUFFER, 0);

    const size_t graySize = static_cast<size_t>(cw) * static_cast<size_t>(ch);
    if (ct.grayBuf.size() < graySize) ct.grayBuf.resize(graySize);
    const size_t packRowBytes = static_cast<size_t>(cinzaW) * 4u;
    for (int row = 0; row < ch; ++row) {
        std::memcpy(
            ct.grayBuf.data() + static_cast<size_t>(row) * static_cast<size_t>(cw),
            ct.readBuf.data() + static_cast<size_t>(row) * packRowBytes,
            static_cast<size_t>(cw));
    }

    nova_fx::curvetracer::Parametros p;
    auto evalColorBytes = [&](const char* name, int out[3]) {
        auto toB = [](float v) -> int {
            return nova_fx::ClampI(static_cast<int>(std::lround(nova_fx::ClampF(v, 0.0f, 1.0f) * 255.0f)), 0, 255);
        };
        out[0] = toB(evalParam(name, 0, static_cast<float>(out[0]) / 255.0f));
        out[1] = toB(evalParam(name, 1, static_cast<float>(out[1]) / 255.0f));
        out[2] = toB(evalParam(name, 2, static_cast<float>(out[2]) / 255.0f));
    };
    p.imageSmoothing = static_cast<double>(evalParam("imageSmoothing", 0, 6.0f));
    p.lowLimit = static_cast<double>(evalParam("lowLimit", 0, 150.0f));
    p.highLimit = static_cast<double>(evalParam("highLimit", 0, 500.0f));
    p.width = static_cast<double>(evalParam("width", 0, 2.5f));
    p.minimumLength = static_cast<double>(evalParam("minimumLength", 0, 0.0f));
    p.smoothing = static_cast<double>(evalParam("smoothing", 0, 10.0f));
    p.additionalSmoothing = static_cast<double>(evalParam("additionalSmoothing", 0, 0.0f));
    p.detail = static_cast<double>(evalParam("detail", 0, 100.0f));
    p.lineStyle = static_cast<int>(std::lround(evalParam("lineStyle", 0, 1.0f)));
    p.lineStyleLength = static_cast<double>(evalParam("lineStyleLength", 0, 2.0f));
    p.lineStylePhase = static_cast<double>(evalParam("lineStylePhase", 0, 0.0f));
    p.lineEndingLength = static_cast<double>(evalParam("lineEndingLength", 0, 50.0f));
    p.lineEndingWidth = static_cast<double>(evalParam("lineEndingWidth", 0, 0.0f));
    evalColorBytes("mainColor", p.mainColor);
    p.mainOpacity = static_cast<double>(evalParam("mainOpacity", 0, 100.0f));
    p.sourceColorMix = static_cast<double>(evalParam("sourceColorMix", 0, 0.0f));
    p.lightingCoverage = static_cast<double>(evalParam("lightingCoverage", 0, 60.0f));
    p.lightingWidthScale = static_cast<double>(evalParam("lightingWidthScale", 0, 100.0f));
    p.lightingAngle = static_cast<double>(evalParam("lightingAngle", 0, 0.0f));
    evalColorBytes("lightingColor", p.lightingColor);
    p.lightingOpacity = static_cast<double>(evalParam("lightingOpacity", 0, 100.0f));
    p.sketchingSteps = static_cast<double>(evalParam("sketchingSteps", 0, 0.0f));
    p.sketchSmoothing = static_cast<double>(evalParam("sketchSmoothing", 0, 1.0f));
    evalColorBytes("sketchColor", p.sketchColor);
    p.sketchOpacity = static_cast<double>(evalParam("sketchOpacity", 0, 100.0f));
    p.sketchSourceColorMix = static_cast<double>(evalParam("sketchSourceColorMix", 0, 0.0f));
    p.haloMain = static_cast<double>(evalParam("haloMain", 0, 0.0f));
    p.haloHighlightBias = static_cast<double>(evalParam("haloHighlightBias", 0, 0.0f));
    p.haloSize = static_cast<double>(evalParam("haloSize", 0, 8.0f));
    p.compositeOnOriginal = evalParam("compositeOnOriginal", 0, 0.0f) > 0.5f;
    p.blending = static_cast<int>(std::lround(evalParam("blending", 0, 1.0f)));

    const double pixelScale = (std::isfinite(frame.pixelScale) && frame.pixelScale > 0.0f)
                                  ? static_cast<double>(frame.pixelScale)
                                  : 1.0;
    const nova_fx::curvetracer::Entrada ent = nova_fx::curvetracer::MakeEntrada(p);
    const nova_fx::curvetracer::GeometriaRes geom = nova_fx::curvetracer::CalcGeometria(
        ct.grayBuf.data(), cw, ch, ent, pixelScale);
    const nova_fx::curvetracer::Faixas faixas = nova_fx::curvetracer::BuildFaixas(
        geom.curvas, p, cw, ch, geom.esc);

    TexBuffer* linesBuf = AcquireBuffer(st, cw, ch, GL_NEAREST, GL_CLAMP_TO_EDGE, GL_RGBA8);
    if (!linesBuf) {
        ReleasePoolBuffer(premulBuf);
        UnbindTexUnits(4);
        return nullptr;
    }

    if (ct.msaaW != cw || ct.msaaH != ch) {
        ReleaseCurveTracerMsaa(ct);
        ct.msaaW = cw;
        ct.msaaH = ch;
        GLint maxSamples = 0;
        glGetIntegerv(GL_MAX_SAMPLES, &maxSamples);
        const GLsizei samples = std::min<GLsizei>(4, maxSamples);
        if (samples > 1) {
            glGenRenderbuffers(1, &ct.msaaColorRbo);
            glGenRenderbuffers(1, &ct.msaaDepthRbo);
            glBindRenderbuffer(GL_RENDERBUFFER, ct.msaaColorRbo);
            glRenderbufferStorageMultisample(GL_RENDERBUFFER, samples, GL_RGBA8, cw, ch);
            glBindRenderbuffer(GL_RENDERBUFFER, ct.msaaDepthRbo);
            glRenderbufferStorageMultisample(GL_RENDERBUFFER, samples, GL_DEPTH24_STENCIL8, cw, ch);
            glGenFramebuffers(1, &ct.msaaFbo);
            glBindFramebuffer(GL_FRAMEBUFFER, ct.msaaFbo);
            glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, ct.msaaColorRbo);
            glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, ct.msaaDepthRbo);
            const GLenum stMsaa = glCheckFramebufferStatus(GL_FRAMEBUFFER);
            glBindRenderbuffer(GL_RENDERBUFFER, 0);
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
            if (stMsaa == GL_FRAMEBUFFER_COMPLETE) {
                ct.msaaOk = true;
            } else {
                ReleaseCurveTracerMsaa(ct);
                ct.msaaW = cw;
                ct.msaaH = ch;
            }
        }
    }

    if (ct.msaaOk) {
        glBindFramebuffer(GL_FRAMEBUFFER, ct.msaaFbo);
    } else {
        glBindFramebuffer(GL_FRAMEBUFFER, linesBuf->fbo);
    }
    glViewport(0, 0, cw, ch);
    glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    if (!faixas.tamanhos.empty()) {
        if (ct.vao == 0) {
            glGenVertexArrays(1, &ct.vao);
            glGenBuffers(1, &ct.vbo);
            glGenBuffers(1, &ct.ebo);
            glBindVertexArray(ct.vao);
            glBindBuffer(GL_ARRAY_BUFFER, ct.vbo);
            glEnableVertexAttribArray(0);
            glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 28, nullptr);
            glEnableVertexAttribArray(1);
            glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, 28, reinterpret_cast<const void*>(8));
            glEnableVertexAttribArray(2);
            glVertexAttribPointer(2, 1, GL_FLOAT, GL_FALSE, 28, reinterpret_cast<const void*>(24));
            glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ct.ebo);
            glBindVertexArray(0);
        }

        const GLsizeiptr vboBytes = static_cast<GLsizeiptr>(faixas.vertices.size() * sizeof(float));
        const size_t nStrips = faixas.tamanhos.size();
        const size_t nVerts = faixas.vertices.size() / 7u;
        ct.elemIdxBuf.clear();
        ct.elemIdxBuf.reserve(nVerts + nStrips - 1u);
        for (size_t si = 0; si < nStrips; ++si) {
            if (si > 0) ct.elemIdxBuf.push_back(-1);
            const int start = faixas.inicios[si];
            const int count = faixas.tamanhos[si];
            for (int vi = 0; vi < count; ++vi) {
                ct.elemIdxBuf.push_back(start + vi);
            }
        }
        const GLsizeiptr eboBytes = static_cast<GLsizeiptr>(ct.elemIdxBuf.size() * sizeof(int32_t));

        glBindVertexArray(ct.vao);
        glBindBuffer(GL_ARRAY_BUFFER, ct.vbo);
        if (vboBytes > ct.vboCap) {
            ct.vboCap = std::max(vboBytes, ct.vboCap * 2);
            glBufferData(GL_ARRAY_BUFFER, ct.vboCap, nullptr, GL_STREAM_DRAW);
        }
        glBufferSubData(GL_ARRAY_BUFFER, 0, vboBytes, faixas.vertices.data());

        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ct.ebo);
        if (eboBytes > ct.eboCap) {
            ct.eboCap = std::max(eboBytes, ct.eboCap * 2);
            glBufferData(GL_ELEMENT_ARRAY_BUFFER, ct.eboCap, nullptr, GL_STREAM_DRAW);
        }
        glBufferSubData(GL_ELEMENT_ARRAY_BUFFER, 0, eboBytes, ct.elemIdxBuf.data());

        glUseProgram(ct.pLinha);
        BindTexUnit2D(0, premulBuf->tex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        SetUniform1i(ct.pLinha, "uEntrada", 0);
        setBaseUniforms(ct.pLinha);
        SetUniform2f(ct.pLinha, "uBuffer", static_cast<float>(baseW), static_cast<float>(baseH));
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, (p.blending == 2) ? GL_ONE : GL_ONE_MINUS_SRC_ALPHA);
        glDrawElements(GL_TRIANGLE_STRIP, static_cast<GLsizei>(ct.elemIdxBuf.size()), GL_UNSIGNED_INT, nullptr);
        glDisable(GL_BLEND);

        glBindVertexArray(0);
        glBindBuffer(GL_ARRAY_BUFFER, 0);
        BindTexUnit2D(0, premulBuf->tex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    }

    if (ct.msaaOk) {
        glBindFramebuffer(GL_READ_FRAMEBUFFER, ct.msaaFbo);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, linesBuf->fbo);
        glBlitFramebuffer(0, 0, cw, ch, 0, 0, cw, ch, GL_COLOR_BUFFER_BIT, GL_NEAREST);
        glBindFramebuffer(GL_FRAMEBUFFER, ct.msaaFbo);
        const GLenum inv[2] = {GL_COLOR_ATTACHMENT0, GL_DEPTH_STENCIL_ATTACHMENT};
        glInvalidateFramebuffer(GL_FRAMEBUFFER, 2, inv);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
    } else {
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
    }

    TexBuffer* rawOutBuf = AcquireBuffer(st, baseW, baseH, GL_NEAREST, GL_CLAMP_TO_EDGE, GL_RGBA8);
    if (!rawOutBuf) {
        ReleasePoolBuffer(linesBuf);
        ReleasePoolBuffer(premulBuf);
        UnbindTexUnits(4);
        return nullptr;
    }

    const float lightOp = static_cast<float>(p.lightingOpacity / 100.0);
    glUseProgram(ct.pFinal);
    BindTexUnit2D(0, linesBuf->tex);
    SetUniform1i(ct.pFinal, "MyTexture", 0);
    BindTexUnit2D(1, premulBuf->tex);
    SetUniform1i(ct.pFinal, "uEntrada", 1);
    setBaseUniforms(ct.pFinal);
    SetUniform1f(ct.pFinal, "width", static_cast<float>(cw));
    SetUniform1f(ct.pFinal, "height", static_cast<float>(ch));
    SetUniform1f(ct.pFinal, "OverallBloom", static_cast<float>(p.haloMain / 100.0));
    SetUniform1f(ct.pFinal, "BloomKernelSize", static_cast<float>(p.haloSize * pixelScale));
    SetUniform1f(ct.pFinal, "LightingBloom", static_cast<float>(p.haloHighlightBias / 100.0));
    SetUniform3f(
        ct.pFinal, "LightingColor",
        static_cast<float>(static_cast<double>(p.lightingColor[0]) / 255.0) * lightOp,
        static_cast<float>(static_cast<double>(p.lightingColor[1]) / 255.0) * lightOp,
        static_cast<float>(static_cast<double>(p.lightingColor[2]) / 255.0) * lightOp);
    SetUniform1f(ct.pFinal, "showOrig", p.compositeOnOriginal ? 1.0f : 0.0f);
    glDisable(GL_BLEND);
    DrawFullscreen(rawOutBuf->fbo, baseW, baseH, st.vao);
    glUseProgram(0);
    UnbindTexUnits(4);

    ReleasePoolBuffer(linesBuf);
    ReleasePoolBuffer(premulBuf);
    TexBuffer* outBuf = UnpremulChainToOut(st, rawOutBuf, baseW, baseH);
    ReleasePoolBuffer(rawOutBuf);
    return outBuf;
}

TexBuffer* RunNovaSaber(
    GlRunnerState& st,
    const GlXmlChainItem& item,
    const GlXmlEffectDef& def,
    const LayerEffect& layerEffect,
    const GlXmlFrameInfo& frame,
    TexBuffer* chainInBuf,
    int baseW,
    int baseH,
    int x0,
    int y0,
    int cw,
    int ch) {
    if (!chainInBuf) return nullptr;

    auto evalAt = [&](const std::string& name, int idx, float fallback, float tMs) -> float {
        if (auto d = def.defaults.find(name); d != def.defaults.end()) {
            fallback = d->second.get(idx, tMs, fallback);
        }
        for (const Property& prop : layerEffect.props) {
            if (prop.name != name) continue;
            const float v = prop.anim.get(idx, tMs, fallback);
            return std::isfinite(v) ? v : fallback;
        }
        return fallback;
    };
    auto evalSel = [&](const char* name, int defSel, float tMs) -> int {
        int defIdx = 0;
        const GlXmlParam* paramPtr = nullptr;
        for (const GlXmlParam& p : def.params) {
            if (p.id == name) {
                paramPtr = &p;
                defIdx = p.defaultInt;
                break;
            }
        }
        const float rawIdx = evalAt(name, 0, static_cast<float>(defIdx), tMs);
        const int idx = static_cast<int>(std::lround(rawIdx));
        if (paramPtr && !paramPtr->selectorValues.empty()) {
            const int clamped = std::clamp(idx, 0, static_cast<int>(paramPtr->selectorValues.size()) - 1);
            return paramPtr->selectorValues[static_cast<size_t>(clamped)];
        }
        return defSel;
    };
    auto readAssetCb = [](void*, const char* relPath) -> std::string {
        std::string out;
        if (!ReadAssetText(relPath, out)) return {};
        return out;
    };

    const float tMs = frame.localTimeMs;
    nova_fx::saber::Controles c = nova_fx::saber::DefaultControles();
    c.brilhoLigado = evalAt("enableGlow", 0, 1.0f, tMs) > 0.5f;

    float defR = 0.0f, defG = 0.5f, defB = 1.0f;
    for (const GlXmlParam& p : def.params) {
        if (p.id == "glowColor") {
            defR = p.defaultVec[0];
            defG = p.defaultVec[1];
            defB = p.defaultVec[2];
            break;
        }
    }
    c.r = evalAt("glowColor", 1, defR, tMs);
    c.g = evalAt("glowColor", 2, defG, tMs);
    c.b = evalAt("glowColor", 3, defB, tMs);

    c.intensidade = evalAt("glowIntensity", 0, 50.0f, tMs);
    c.espalhar = evalAt("glowSpread", 0, 0.5f, tMs);
    c.vies = evalAt("glowBias", 0, 0.5f, tMs);
    c.nucleo = evalAt("coreSize", 0, 3.0f, tMs);
    c.coreType = evalSel("coreType", 1, tMs);
    c.maskEvolution = evalAt("maskEvolution", 0, 0.0f, tMs);
    c.tamanhoInicio = evalAt("startSize", 0, 100.0f, tMs);
    c.inicio = evalAt("startOffset", 0, 0.0f, tMs);
    c.redondoInicio = evalAt("startRoundness", 0, 0.5f, tMs);
    c.tamanhoFim = evalAt("endSize", 0, 100.0f, tMs);
    c.fim = evalAt("endOffset", 0, 100.0f, tMs);
    c.redondoFim = evalAt("endRoundness", 0, 0.5f, tMs);
    c.tamanhoNaPonta = evalAt("offsetSize", 0, 1.0f, tMs) > 0.5f;
    c.haloIntensidade = evalAt("haloIntensity", 0, 100.0f, tMs);
    c.haloTamanho = evalAt("haloSize", 0, 100.0f, tMs);
    c.suavidade = evalAt("coreSoftness", 0, 0.0f, tMs);
    c.cintilar = evalAt("flickerIntensity", 0, 0.0f, tMs);
    c.cintilarVelocidade = evalAt("flickerSpeed", 0, 15.0f, tMs);
    c.sortearMascaras = evalAt("maskRandomization", 0, 0.0f, tMs) > 0.5f;
    c.semente = static_cast<int>(std::lround(evalAt("randomSeed", 0, 5000.0f, tMs)));

    auto readDistorcao = [&](const char* prefix, nova_fx::saber::Distorcao& dst, bool hasComposite) {
        const std::string p(prefix);
        dst.quanto = evalAt(p + "Amount", 0, dst.quanto, tMs);
        dst.tipo = evalSel((p + "Type").c_str(), dst.tipo, tMs);
        dst.composicao = hasComposite ? evalSel((p + "Composite").c_str(), dst.composicao, tMs) : 1;
        dst.inverter = evalAt(p + "Invert", 0, dst.inverter ? 1.0f : 0.0f, tMs) > 0.5f;
        dst.vento = evalAt(p + "WindSpeed", 0, dst.vento, tMs);
        dst.direcaoGraus = evalAt(p + "WindDirection", 0, dst.direcaoGraus, tMs);
        dst.velocidade = evalAt(p + "NoiseSpeed", 0, dst.velocidade, tMs);
        dst.escala = evalAt(p + "NoiseScale", 0, dst.escala, tMs);
        dst.vies = evalAt(p + "NoiseBias", 0, dst.vies, tMs);
        dst.complexidade = static_cast<int>(std::lround(evalAt(p + "NoiseComplexity", 0, static_cast<float>(dst.complexidade), tMs)));
        dst.aspecto = evalAt(p + "NoiseAspect", 0, dst.aspecto, tMs);
        dst.borrao = evalAt(p + "MotionBlur", 0, dst.borrao, tMs);
        dst.semente = static_cast<int>(std::lround(evalAt(p + "Seed", 0, static_cast<float>(dst.semente), tMs)));
        dst.preso = evalAt(p + "Lock", 0, dst.preso ? 1.0f : 0.0f, tMs) > 0.5f;
    };
    readDistorcao("gd", c.distorcaoDoBrilho, true);
    readDistorcao("cd", c.distorcaoDoNucleo, false);
    c.nucleoPorCima = evalAt("blendOnTop", 0, 1.0f, tMs) > 0.5f;
    c.multiplicadorDaIntensidade = evalAt("glowIntensityMultiplier", 0, 67.64f, tMs);
    c.multiplicadorDoTamanho = evalAt("glowSizeMultiplier", 0, 3.07f, tMs);
    c.preGama = evalAt("glowPreGamma", 0, 1.0f, tMs);
    c.brilho1 = evalAt("glow1Intensity", 0, 2.13f, tMs);
    c.tamanho1 = evalAt("glow1Size", 0, 60.0f, tMs);
    c.brilho2 = evalAt("glow2Intensity", 0, 0.86f, tMs);
    c.tamanho2 = evalAt("glow2Size", 0, 19.9f, tMs);
    c.brilho3 = evalAt("glow3Intensity", 0, 0.37f, tMs);
    c.tamanho3 = evalAt("glow3Size", 0, 8.0f, tMs);
    c.brilho4 = evalAt("glow4Intensity", 0, 0.16f, tMs);
    c.tamanho4 = evalAt("glow4Size", 0, 2.9f, tMs);
    c.motionBlur = evalSel("motionBlur", 1, tMs);
    c.motionBlurMultiplier = evalAt("motionBlurMultiplier", 0, 1.0f, tMs);
    c.motionBlurPhase = evalAt("motionBlurPhase", 0, 0.0f, tMs);
    c.motionBlurClamp = evalAt("motionBlurClamp", 0, 0.0f, tMs);
    c.gama = evalAt("gamma", 0, 1.0f, tMs);
    c.luminosidade = evalAt("brightness", 0, 1.0f, tMs);
    c.saturacao = evalAt("saturation", 0, 1.2f, tMs);
    c.reforcoDoAlfa = evalAt("alphaBoost", 0, 0.0f, tMs);
    c.composicao = evalSel("compositeSettings", 2, tMs);
    c.modoDoAlfa = evalSel("alphaMode", 4, tMs);
    c.inverterMascaras = evalAt("invertMasks", 0, 0.0f, tMs) > 0.5f;
    c.useTextAlpha = evalAt("useTextAlpha", 0, 1.0f, tMs) > 0.5f;

    const float ds = (std::isfinite(frame.pixelScale) && frame.pixelScale > 0.0f)
        ? (1.0f / frame.pixelScale)
        : 1.0f;
    const float frameMs = frame.fps > 0.0f ? (1000.0f / frame.fps) : (1000.0f / 30.0f);
    auto sampleSeg = [&](float frameOff) -> nova_fx::saber::Segmento {
        const float sampleT = tMs + frameOff * frameMs;
        return nova_fx::saber::Segmento{
            evalAt("coreStart", 0, 0.5f, sampleT) * static_cast<float>(cw),
            evalAt("coreStart", 1, 0.85f, sampleT) * static_cast<float>(ch),
            evalAt("coreEnd", 0, 0.5f, sampleT) * static_cast<float>(cw),
            evalAt("coreEnd", 1, 0.15f, sampleT) * static_cast<float>(ch),
        };
    };
    const nova_fx::saber::Segmento primarySeg = sampleSeg(0.0f);
    const std::vector<nova_fx::saber::Segmento> segs = nova_fx::saber::BuildMotionSegments(c, primarySeg, sampleSeg, ds);

    TexBuffer* textUnpremulBuf = nullptr;
    GLuint resolvedTextTex = 0;
    bool hasTextTex = false;
    if (auto ltIt = item.layerTextures.find("textLayer"); ltIt != item.layerTextures.end() && ltIt->second) {
        GrBackendTexture btex;
        GrGLTextureInfo glInfo{};
        if (SkImages::GetBackendTextureFromImage(ltIt->second, &btex, false) &&
            GrBackendTextures::GetGLTextureInfo(btex, &glInfo) &&
            glInfo.fID != 0) {
            const int tw = std::max(1, ltIt->second->width());
            const int th = std::max(1, ltIt->second->height());
            textUnpremulBuf = AcquireBuffer(st, tw, th, GL_NEAREST, GL_CLAMP_TO_EDGE, GL_RGBA8);
            if (textUnpremulBuf && st.unpremulProg != 0u) {
                glBindFramebuffer(GL_FRAMEBUFFER, textUnpremulBuf->fbo);
                glViewport(0, 0, tw, th);
                glDisable(GL_SCISSOR_TEST);
                glDisable(GL_BLEND);
                glUseProgram(st.unpremulProg);
                BindTexUnit2D(0, glInfo.fID);
                SetUniform1i(st.unpremulProg, "uTex", 0);
                DrawFullscreen(textUnpremulBuf->fbo, tw, th, st.vao);
                glUseProgram(0);
                resolvedTextTex = textUnpremulBuf->tex;
                hasTextTex = true;
            }
        }
    }

    TexBuffer* outBuf = AcquireBuffer(st, baseW, baseH, GL_NEAREST, GL_CLAMP_TO_EDGE, GL_RGBA8);
    if (!outBuf) {
        if (textUnpremulBuf) ReleasePoolBuffer(textUnpremulBuf);
        return nullptr;
    }

    nova_fx::saber::SaberHost host;
    host.user = nullptr;
    host.readAsset = readAssetCb;
    host.layerTex = chainInBuf->tex;
    host.textTex = resolvedTextTex;
    host.hasTextTex = hasTextTex;
    host.outFbo = outBuf->fbo;
    host.baseW = baseW;
    host.baseH = baseH;
    host.x0 = x0;
    host.y0 = y0;
    host.cw = cw;
    host.ch = ch;
    host.sharedVao = st.vao;
    host.desktopGl330 = false;

    const bool ok = nova_fx::saber::RunSaberPipeline(
        st.novafx.saber,
        host,
        c,
        segs,
        primarySeg,
        frame.localTimeMs * 0.001f,
        ds);

    if (textUnpremulBuf) ReleasePoolBuffer(textUnpremulBuf);
    if (!ok) {
        ReleasePoolBuffer(outBuf);
        return nullptr;
    }
    return outBuf;
}

// ============================================================================
// Element 3D (Nova PasseDoElement + PasseDoDeformDoElement + IBL + Shadow + SSAO)
// ============================================================================
struct ScopedElement3dGlState {
    GLint prevDrawFbo = 0;
    GLint prevReadFbo = 0;
    GLint prevViewport[4]{0, 0, 0, 0};
    GLint prevProg = 0;
    GLint prevVao = 0;
    GLint prevArrayBuf = 0;
    GLint prevElemBuf = 0;
    GLint prevActiveTex = GL_TEXTURE0;
    GLint prevDepthFunc = GL_LESS;
    GLint prevCullMode = GL_BACK;
    GLint prevFrontFace = GL_CCW;
    GLboolean prevBlend = GL_FALSE;
    GLboolean prevScissor = GL_FALSE;

    ScopedElement3dGlState() {
        glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &prevDrawFbo);
        glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &prevReadFbo);
        glGetIntegerv(GL_VIEWPORT, prevViewport);
        glGetIntegerv(GL_CURRENT_PROGRAM, &prevProg);
        glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &prevVao);
        glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &prevArrayBuf);
        glGetIntegerv(GL_ELEMENT_ARRAY_BUFFER_BINDING, &prevElemBuf);
        glGetIntegerv(GL_ACTIVE_TEXTURE, &prevActiveTex);
        glGetIntegerv(GL_DEPTH_FUNC, &prevDepthFunc);
        glGetIntegerv(GL_CULL_FACE_MODE, &prevCullMode);
        glGetIntegerv(GL_FRONT_FACE, &prevFrontFace);
        prevBlend = glIsEnabled(GL_BLEND);
        prevScissor = glIsEnabled(GL_SCISSOR_TEST);
    }

    ~ScopedElement3dGlState() {
        glDisable(GL_RASTERIZER_DISCARD);
        glDisable(GL_POLYGON_OFFSET_FILL);
        glDisable(GL_DEPTH_TEST);
        glDisable(GL_CULL_FACE);
        glDepthMask(GL_TRUE);
        glDepthFunc(static_cast<GLenum>(prevDepthFunc));
        glCullFace(static_cast<GLenum>(prevCullMode));
        glFrontFace(static_cast<GLenum>(prevFrontFace));
        if (prevBlend) glEnable(GL_BLEND); else glDisable(GL_BLEND);
        if (prevScissor) glEnable(GL_SCISSOR_TEST); else glDisable(GL_SCISSOR_TEST);
        glBindBuffer(GL_TRANSFORM_FEEDBACK_BUFFER, 0);
        glBindVertexArray(0);
        glBindBuffer(GL_ARRAY_BUFFER, 0);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
        glUseProgram(0);
        glActiveTexture(GL_TEXTURE5);
        glBindTexture(GL_TEXTURE_CUBE_MAP, 0);
        glActiveTexture(GL_TEXTURE4);
        glBindTexture(GL_TEXTURE_2D_ARRAY, 0);
        glActiveTexture(static_cast<GLenum>(prevActiveTex));
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(prevDrawFbo));
        glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(prevReadFbo));
        glViewport(prevViewport[0], prevViewport[1], prevViewport[2], prevViewport[3]);
    }
};

GLuint LinkElement3dTransformFeedback(const char* vertSrc, const char* fragSrc) {
    GLuint vs = CompileShader(GL_VERTEX_SHADER, vertSrc, "element3d/deformar.vert");
    if (!vs) return 0;
    GLuint fs = CompileShader(GL_FRAGMENT_SHADER, fragSrc, "element3d/deformar.frag");
    if (!fs) {
        glDeleteShader(vs);
        return 0;
    }
    GLuint prog = glCreateProgram();
    if (!prog) {
        glDeleteShader(vs);
        glDeleteShader(fs);
        return 0;
    }
    glAttachShader(prog, vs);
    glAttachShader(prog, fs);
    const char* varyings[4] = {"outVertex", "outTexCoords", "outNormal", "outTangent"};
    glTransformFeedbackVaryings(prog, 4, varyings, GL_INTERLEAVED_ATTRIBS);
    glLinkProgram(prog);
    glDetachShader(prog, vs);
    glDetachShader(prog, fs);
    glDeleteShader(vs);
    glDeleteShader(fs);
    GLint ok = 0;
    glGetProgramiv(prog, GL_LINK_STATUS, &ok);
    if (!ok) {
        glDeleteProgram(prog);
        return 0;
    }
    return prog;
}

void BindElement3dUboSlots(GLuint prog) {
    auto bindBlock = [prog](const char* name, GLuint slot) {
        const GLuint idx = glGetUniformBlockIndex(prog, name);
        if (idx != GL_INVALID_INDEX) {
            glUniformBlockBinding(prog, idx, slot);
        }
    };
    bindBlock("ShaderState", 0u);
    bindBlock("TransformMatrices", 1u);
    bindBlock("ModelProperties", 2u);
    bindBlock("MaterialProperties", 3u);
    bindBlock("RenderProperties", 4u);
    bindBlock("Lights", 5u);
}

bool EnsureElement3dAssets(NovaFxState::Element3dState& e) {
    if (e.assetsAttempted) return e.assetsOk;
    e.assetsAttempted = true;

    std::vector<uint8_t> luzBytes;
    if (!ReadAssetBytes("element3d/luzes.bin", luzBytes) ||
        !nova_fx::element3d::ParseLuzesBin(luzBytes.data(), luzBytes.size(), e.lightPresets)) {
        return false;
    }

    std::vector<uint8_t> emsBytes;
    if (ReadAssetBytes("element3d/padrao.ems", emsBytes)) {
        nova_fx::element3d::ParsePadraoEms(emsBytes.data(), emsBytes.size(), e.emsDefaults);
    }

    std::string padroesTxt;
    if (ReadAssetText("element3d/padroes.txt", padroesTxt)) {
        nova_fx::element3d::ParsePadroesTxt(padroesTxt, e.paramDefaults);
    }

    e.assetsOk = !e.lightPresets.empty();
    return e.assetsOk;
}

bool EnsureElement3dPrograms(NovaFxState::Element3dState& e) {
    if (e.progsAttempted) return e.progsOk;
    e.progsAttempted = true;

    auto loadPair = [](const char* vName, const char* fName, const char* label) -> GLuint {
        std::string vSrc;
        std::string fSrc;
        if (!ReadAssetText(std::string("element3d/") + vName, vSrc) ||
            !ReadAssetText(std::string("element3d/") + fName, fSrc) ||
            vSrc.empty() || fSrc.empty()) {
            return 0;
        }
        return LinkProgram(vSrc.c_str(), fSrc.c_str(), label);
    };

    e.pFisico = loadPair("fisico.vert", "fisico.frag", "element3d/fisico");
    e.pStandard = loadPair("standard.vert", "standard.frag", "element3d/standard");
    if (!e.pFisico && !e.pStandard) return false;
    if (e.pFisico) BindElement3dUboSlots(e.pFisico);
    if (e.pStandard) BindElement3dUboSlots(e.pStandard);

    // Optional transform-feedback deformer
    std::string defV, defF;
    if (ReadAssetText("element3d/deformar.vert", defV) &&
        ReadAssetText("element3d/deformar.frag", defF) &&
        !defV.empty() && !defF.empty()) {
        e.pDeform = LinkElement3dTransformFeedback(defV.c_str(), defF.c_str());
        e.deformOk = (e.pDeform != 0);
    }

    // Optional shadow pass
    e.pSombra = loadPair("sombra.vert", "sombra.frag", "element3d/sombra");
    if (e.pSombra) {
        BindElement3dUboSlots(e.pSombra);
        e.sombraOk = true;
    }

    // Optional normal + SSAO + bilateral blur passes
    e.pNormalPass = loadPair("normal_pass.vert", "normal_pass.frag", "element3d/normal_pass");
    e.pSsao = loadPair("ssao.vert", "ssao.frag", "element3d/ssao");
    e.pSsaoBlur = loadPair("ssao_blur.vert", "ssao_blur.frag", "element3d/ssao_blur");
    if (e.pNormalPass && e.pSsao && e.pSsaoBlur) {
        BindElement3dUboSlots(e.pNormalPass);
        e.ssaoOk = true;
    }

    // Optional IBL equirect->cubemap & GGX prefilter passes
    e.pIblCubo = loadPair("ibl.vert", "ibl_cubo.frag", "element3d/ibl_cubo");
    e.pIblFiltro = loadPair("ibl.vert", "ibl_filtro.frag", "element3d/ibl_filtro");
    static constexpr const char* kEnvSwizzleFrag = R"(#version 300 es
precision mediump float;
in vec2 acScreenNorm;
out vec4 fragColor;
uniform sampler2D uTex;
uniform int uSwapRB;
void main() {
    vec4 c = texture(uTex, acScreenNorm);
    vec4 sw = (uSwapRB != 0) ? c.bgra : c;
    vec3 rgb = (sw.a > 1e-4) ? clamp(sw.rgb / sw.a, 0.0, 1.0) : vec3(0.0);
    fragColor = vec4(rgb, 1.0);
}
)";
    e.pEnvCopySwizzle = LinkProgram(kFullscreenVert, kEnvSwizzleFrag, "element3d/env_swizzle");
    static constexpr const char* kBloomExtractFrag = R"(#version 300 es
precision highp float;
in vec2 acScreenNorm;
out vec4 fragColor;
uniform sampler2D uSrc;
uniform float uThresh;
uniform float uKnee;
uniform vec3 uTint;
void main() {
    vec4 c = texture(uSrc, acScreenNorm);
    vec3 straight = c.rgb * c.a;
    float luma = dot(straight, vec3(0.2126, 0.7152, 0.0722));
    float soft = clamp(luma - uThresh + uKnee, 0.0, 2.0 * uKnee);
    float softTerm = (soft * soft) / (4.0 * uKnee + 1e-5);
    float contrib = max(luma - uThresh, softTerm) / max(luma, 1e-4);
    vec3 hi = min(straight * clamp(contrib, 0.0, 1.0), vec3(0.45));
    float peak = max(hi.r, max(hi.g, hi.b));
    float hiLuma = dot(hi, vec3(0.2126, 0.7152, 0.0722));
    vec3 neutralHi = mix(hi, vec3(hiLuma), 0.74);
    vec3 tinted = min(mix(neutralHi, uTint * peak, 0.16), vec3(0.45));
    fragColor = vec4(tinted, 1.0);
}
)";
    static constexpr const char* kBloomBlurFrag = R"(#version 300 es
precision highp float;
in vec2 acScreenNorm;
out vec4 fragColor;
uniform sampler2D uTex;
uniform vec2 uStep;
void main() {
    vec3 acc = texture(uTex, acScreenNorm).rgb * 0.227027;
    acc += (texture(uTex, acScreenNorm + uStep * 1.384615).rgb +
            texture(uTex, acScreenNorm - uStep * 1.384615).rgb) * 0.316216;
    acc += (texture(uTex, acScreenNorm + uStep * 3.230769).rgb +
            texture(uTex, acScreenNorm - uStep * 3.230769).rgb) * 0.070270;
    fragColor = vec4(acc, 1.0);
}
)";
    static constexpr const char* kBloomCompFrag = R"(#version 300 es
precision highp float;
in vec2 acScreenNorm;
out vec4 fragColor;
uniform sampler2D uBase;
uniform sampler2D uBloom;
uniform float uStrength;
void main() {
    vec4 base = texture(uBase, acScreenNorm);
    float borderDist = min(min(acScreenNorm.x, 1.0 - acScreenNorm.x), min(acScreenNorm.y, 1.0 - acScreenNorm.y));
    float borderFade = smoothstep(0.0, 0.10, borderDist);
    vec3 bloom = texture(uBloom, acScreenNorm).rgb * uStrength * borderFade;
    float bloomPeak = max(bloom.r, max(bloom.g, bloom.b));
    if (bloomPeak <= 0.006) {
        bloom = vec3(0.0);
        bloomPeak = 0.0;
    }
    float bloomA = clamp(bloomPeak * 0.85, 0.0, 1.0);
    float outA = max(base.a, bloomA);
    vec3 premulOut = base.rgb * base.a + bloom * mix(1.0, 0.35, base.a);
    float dither = 0.0;
    if (bloomPeak > 0.006) {
        float h1 = fract(sin(dot(gl_FragCoord.xy, vec2(12.9898, 78.233))) * 43758.5453);
        float h2 = fract(sin(dot(gl_FragCoord.xy + vec2(17.13, 31.71), vec2(39.346, 11.135))) * 43758.5453);
        dither = (h1 + h2 - 1.0) * (0.75 / 255.0) * smoothstep(0.006, 0.020, bloomPeak);
    }
    vec3 straightOut = (outA > 1e-4) ? clamp(premulOut / outA + dither, 0.0, 1.0) : vec3(0.0);
    fragColor = vec4(straightOut, outA);
}
)";
    static constexpr const char* kDownsampleFrag = R"(#version 300 es
precision highp float;
in vec2 acScreenNorm;
out vec4 fragColor;
uniform sampler2D uSrc;
uniform vec2 uTexelSize;
void main() {
    vec2 o1 = vec2(uTexelSize.x * 0.375, uTexelSize.y * 0.125);
    vec2 o2 = vec2(-uTexelSize.x * 0.125, uTexelSize.y * 0.375);
    vec4 s0 = texture(uSrc, acScreenNorm + o1);
    vec4 s1 = texture(uSrc, acScreenNorm - o1);
    vec4 s2 = texture(uSrc, acScreenNorm + o2);
    vec4 s3 = texture(uSrc, acScreenNorm - o2);
    vec3 premul = s0.rgb * s0.a + s1.rgb * s1.a + s2.rgb * s2.a + s3.rgb * s3.a;
    float aSum = s0.a + s1.a + s2.a + s3.a;
    float avgA = aSum * 0.25;
    vec3 straight = (aSum > 1e-4) ? clamp(premul / aSum, 0.0, 1.0) : vec3(0.0);
    fragColor = vec4(straight, avgA);
}
)";
    e.pBloomExtract = LinkProgram(kFullscreenVert, kBloomExtractFrag, "element3d/bloom_extract");
    e.pBloomBlur = LinkProgram(kFullscreenVert, kBloomBlurFrag, "element3d/bloom_blur");
    e.pBloomComp = LinkProgram(kFullscreenVert, kBloomCompFrag, "element3d/bloom_comp");
    e.pDownsample = LinkProgram(kFullscreenVert, kDownsampleFrag, "element3d/downsample");
    e.iblOk = (e.pIblCubo != 0 && e.pIblFiltro != 0);

    // Static quad + UBOs + VAOs
    static constexpr float kQuadVerts[24] = {
        -1.0f, -1.0f, 0.0f, 0.0f,
         1.0f, -1.0f, 1.0f, 0.0f,
         1.0f,  1.0f, 1.0f, 1.0f,
        -1.0f, -1.0f, 0.0f, 0.0f,
         1.0f,  1.0f, 1.0f, 1.0f,
        -1.0f,  1.0f, 0.0f, 1.0f,
    };
    glGenVertexArrays(1, &e.quadVao);
    glGenBuffers(1, &e.quadVbo);
    glBindVertexArray(e.quadVao);
    glBindBuffer(GL_ARRAY_BUFFER, e.quadVbo);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(sizeof(kQuadVerts)), kQuadVerts, GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), nullptr);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), reinterpret_cast<const void*>(2 * sizeof(float)));
    glBindVertexArray(0);

    glGenVertexArrays(1, &e.srcVao);
    glGenBuffers(1, &e.srcVbo);
    glGenVertexArrays(1, &e.deformVao);
    glGenBuffers(1, &e.deformVbo);
    glGenVertexArrays(1, &e.renderVao);
    glGenVertexArrays(1, &e.shadowVao);
    glGenVertexArrays(1, &e.normalVao);

    auto initUbo = [](GLuint& buf, size_t bytes) {
        glGenBuffers(1, &buf);
        glBindBuffer(GL_UNIFORM_BUFFER, buf);
        glBufferData(GL_UNIFORM_BUFFER, static_cast<GLsizeiptr>(bytes), nullptr, GL_DYNAMIC_DRAW);
    };
    initUbo(e.uboShaderState, sizeof(nova_fx::element3d::UboShaderState));
    initUbo(e.uboTransform, sizeof(nova_fx::element3d::UboTransformMatrices));
    initUbo(e.uboModel, sizeof(nova_fx::element3d::UboModelProperties));
    initUbo(e.uboMaterial, sizeof(nova_fx::element3d::UboMaterialProperties));
    initUbo(e.uboRender, sizeof(nova_fx::element3d::UboRenderProperties));
    initUbo(e.uboLights, sizeof(nova_fx::element3d::UboLights));
    glBindBuffer(GL_UNIFORM_BUFFER, 0);

    auto make1x1Tex = [](GLuint& tex, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
        const uint8_t px[4] = {r, g, b, a};
        glGenTextures(1, &tex);
        glBindTexture(GL_TEXTURE_2D, tex);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    };
    make1x1Tex(e.whiteTex, 255, 255, 255, 255);
    make1x1Tex(e.blackTex, 0, 0, 0, 255);
    make1x1Tex(e.flatNormalTex, 128, 128, 255, 255); // Nova Lmx8.h flat tangent-space normal
    make1x1Tex(e.zeroAoTex, 255, 255, 255, 255);     // 1.0 = unoccluded visibility in fisico.frag/standard.frag

    const float oneDepth = 1.0f;
    glGenTextures(1, &e.shadowFallbackTex);
    glBindTexture(GL_TEXTURE_2D_ARRAY, e.shadowFallbackTex);
    glTexImage3D(GL_TEXTURE_2D_ARRAY, 0, GL_R32F, 1, 1, 1, 0, GL_RED, GL_FLOAT, &oneDepth);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindTexture(GL_TEXTURE_2D_ARRAY, 0);

    const uint8_t blackPx[4] = {0u, 0u, 0u, 255u};
    glGenTextures(1, &e.blackCubeTex);
    glBindTexture(GL_TEXTURE_CUBE_MAP, e.blackCubeTex);
    for (int f = 0; f < 6; ++f) {
        glTexImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X + static_cast<GLenum>(f),
                     0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, blackPx);
    }
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_BASE_LEVEL, 0);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MAX_LEVEL, 0);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);
    glBindTexture(GL_TEXTURE_CUBE_MAP, 0);
    glBindTexture(GL_TEXTURE_2D, 0);

    e.progsOk = true;
    return true;
}

void DrawElement3dFullscreenQuad(GLuint prog, GLuint vao, GLuint vbo) {
    const GLint locPos = glGetAttribLocation(prog, "inPosition");
    const GLint locVtx = glGetAttribLocation(prog, "inVertex");
    const GLint locUv = glGetAttribLocation(prog, "inTexCoord");
    glBindVertexArray(vao);
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    const GLint posAttr = (locPos >= 0) ? locPos : locVtx;
    if (posAttr >= 0) {
        glEnableVertexAttribArray(static_cast<GLuint>(posAttr));
        glVertexAttribPointer(static_cast<GLuint>(posAttr), 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), nullptr);
    }
    if (locUv >= 0) {
        glEnableVertexAttribArray(static_cast<GLuint>(locUv));
        glVertexAttribPointer(static_cast<GLuint>(locUv), 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), reinterpret_cast<const void*>(2 * sizeof(float)));
    }
    glDrawArrays(GL_TRIANGLES, 0, 6);
    if (posAttr >= 0) glDisableVertexAttribArray(static_cast<GLuint>(posAttr));
    if (locUv >= 0) glDisableVertexAttribArray(static_cast<GLuint>(locUv));
}

bool EnsureElement3dIbl(
    NovaFxState::Element3dState& e,
    int envPreset,
    GLuint customEnvTex,
    int customEnvW,
    int customEnvH,
    GLenum customEnvFormat,
    uint64_t customEnvKey) {
    const bool useCustom = (customEnvTex != 0u && customEnvW > 0 && customEnvH > 0);
    if (!useCustom && !e.iblOk) return false;
    const int p = nova_fx::element3d::ClampI(envPreset, 0, 4);
    if (!useCustom && e.iblReady && !e.iblCustomActive && e.iblCachedPreset == p) return true;
    // Skip rebuilding the 48-face GGX cubemap when the attached `ambiente` layer image hasn't changed
    if (useCustom && e.iblReady && e.iblCustomActive && e.iblCustomKey == customEnvKey && customEnvKey != 0u) {
        return true;
    }

    constexpr int kCube = nova_fx::element3d::kIblCubeSize;
    constexpr int kMips = nova_fx::element3d::kIblMipLevels;
    constexpr int kSamples = nova_fx::element3d::kIblSamples;
    constexpr int kEnvW = 256;
    constexpr int kEnvH = 128;
    constexpr GLenum kGlBgraExt = 0x80E1u;
    constexpr GLenum kGlBgra8Ext = 0x93A1u;

    if (!e.iblFbo) glGenFramebuffers(1, &e.iblFbo);

    // Explicitly reset GL state before any IBL offscreen rendering
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_BLEND);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glDepthMask(GL_FALSE);

    if (e.iblOk && !e.iblSamplesTex) {
        std::vector<float> sampData;
        nova_fx::element3d::BuildIblSamplesTable(kSamples, kMips, sampData);
        glGenTextures(1, &e.iblSamplesTex);
        glBindTexture(GL_TEXTURE_2D, e.iblSamplesTex);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA32F, kSamples, kMips, 0, GL_RGBA, GL_FLOAT, sampData.data());
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_BASE_LEVEL, 0);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    }

    if (useCustom) {
        // Safely copy Skia's borrowed `ambiente` GL texture into our owned mipmapped RGBA8 texture.
        // Always copy & unpremultiply through e.pEnvCopySwizzle (with R<->B swap for BGRA) for crisp GL_REPEAT mipmaps.
        const int maxEnvDim = std::max(1, std::max(customEnvW, customEnvH));
        int envMaxLevel = 0;
        while ((maxEnvDim >> (envMaxLevel + 1)) >= 1) ++envMaxLevel;
        auto applyCustomEnvTexParams = [envMaxLevel]() {
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_BASE_LEVEL, 0);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, envMaxLevel);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_MIRRORED_REPEAT);
        };
        const bool needAlloc = (!e.iblEnvTex || !e.iblEnvIsCustom ||
                                e.iblEnvW != customEnvW || e.iblEnvH != customEnvH);
        if (needAlloc) {
            if (!e.iblEnvTex) glGenTextures(1, &e.iblEnvTex);
            glBindTexture(GL_TEXTURE_2D, e.iblEnvTex);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, customEnvW, customEnvH, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
            applyCustomEnvTexParams();
            e.iblEnvW = customEnvW;
            e.iblEnvH = customEnvH;
            e.iblEnvIsCustom = true;
        }
        (void)customEnvFormat;
        if (e.pEnvCopySwizzle != 0u) {
            glBindFramebuffer(GL_FRAMEBUFFER, e.iblFbo);
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, e.iblEnvTex, 0);
            const GLenum att0 = GL_COLOR_ATTACHMENT0;
            glDrawBuffers(1, &att0);
            if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
                glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, 0, 0);
                glBindFramebuffer(GL_FRAMEBUFFER, 0);
                return false;
            }
            glViewport(0, 0, customEnvW, customEnvH);
            glUseProgram(e.pEnvCopySwizzle);
            glActiveTexture(GL_TEXTURE0);
            glBindTexture(GL_TEXTURE_2D, customEnvTex);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            SetUniform1i(e.pEnvCopySwizzle, "uTex", 0);
            // GL texture() already returns RGBA for GL_BGRA8_EXT/GL_BGRA_EXT textures; never double-swizzle R<->B.
            SetUniform1i(e.pEnvCopySwizzle, "uSwapRB", 0);
            DrawElement3dFullscreenQuad(e.pEnvCopySwizzle, e.quadVao, e.quadVbo);
            glBindTexture(GL_TEXTURE_2D, 0);
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, 0, 0);
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
            glBindTexture(GL_TEXTURE_2D, e.iblEnvTex);
            applyCustomEnvTexParams();
            glGenerateMipmap(GL_TEXTURE_2D);
            glBindTexture(GL_TEXTURE_2D, 0);
        } else {
            if (!e.iblCopyReadFbo) glGenFramebuffers(1, &e.iblCopyReadFbo);
            glBindFramebuffer(GL_READ_FRAMEBUFFER, e.iblCopyReadFbo);
            glFramebufferTexture2D(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, customEnvTex, 0);
            if (glCheckFramebufferStatus(GL_READ_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE) {
                glActiveTexture(GL_TEXTURE0);
                glBindTexture(GL_TEXTURE_2D, e.iblEnvTex);
                applyCustomEnvTexParams();
                glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 0, 0, customEnvW, customEnvH);
                glGenerateMipmap(GL_TEXTURE_2D);
                glBindTexture(GL_TEXTURE_2D, 0);
            } else {
                glFramebufferTexture2D(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, 0, 0);
                glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
                return false;
            }
            glFramebufferTexture2D(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, 0, 0);
            glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
        }
        if (!e.iblOk) {
            e.iblCustomActive = true;
            e.iblCustomKey = customEnvKey;
            e.iblCachedPreset = -1;
            e.iblReady = false;
            return true;
        }
        if (e.iblReady && e.iblCustomActive && e.iblRawCubeTex && e.iblCubeTex) {
            e.iblCustomKey = customEnvKey;
            return true;
        }
    } else {
        // Upload procedural equirectangular map using core GLES 3.00 GL_RGBA8 for guaranteed GL_LINEAR sampling
        std::vector<float> envData;
        nova_fx::element3d::BuildProceduralEnvEquirect(kEnvW, kEnvH, p, envData);
        std::vector<uint8_t> envRgba8(envData.size(), 255u);
        for (size_t i = 0u; i < envData.size(); ++i) {
            const float c = nova_fx::element3d::ClampF(envData[i], 0.0f, 1.0f);
            envRgba8[i] = static_cast<uint8_t>(std::lround(c * 255.0f));
        }
        if (!e.iblEnvTex) glGenTextures(1, &e.iblEnvTex);
        glBindTexture(GL_TEXTURE_2D, e.iblEnvTex);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, kEnvW, kEnvH, 0, GL_RGBA, GL_UNSIGNED_BYTE, envRgba8.data());
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_BASE_LEVEL, 0);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        e.iblEnvW = kEnvW;
        e.iblEnvH = kEnvH;
        e.iblEnvIsCustom = false;
    }

    // Always use core GLES 3.00 GL_RGBA8 for cubemap IBL targets so glGenerateMipmap and
    // mip-chain FBO attachments work reliably across every Android GPU driver without incomplete mips.
    auto allocCubeTargets = [&](bool /*useRgba8*/) {
        if (!e.iblRawCubeTex) glGenTextures(1, &e.iblRawCubeTex);
        glBindTexture(GL_TEXTURE_CUBE_MAP, e.iblRawCubeTex);
        for (int mip = 0; mip < kMips; ++mip) {
            const int dim = std::max(1, kCube >> mip);
            for (int f = 0; f < 6; ++f) {
                glTexImage2D(
                    GL_TEXTURE_CUBE_MAP_POSITIVE_X + static_cast<GLenum>(f),
                    mip, GL_RGBA8, dim, dim, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
            }
        }
        glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_BASE_LEVEL, 0);
        glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MAX_LEVEL, kMips - 1);
        glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
        glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);

        if (!e.iblCubeTex) glGenTextures(1, &e.iblCubeTex);
        glBindTexture(GL_TEXTURE_CUBE_MAP, e.iblCubeTex);
        for (int mip = 0; mip < kMips; ++mip) {
            const int dim = std::max(1, kCube >> mip);
            for (int f = 0; f < 6; ++f) {
                glTexImage2D(
                    GL_TEXTURE_CUBE_MAP_POSITIVE_X + static_cast<GLenum>(f),
                    mip, GL_RGBA8, dim, dim, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
            }
        }
        glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_BASE_LEVEL, 0);
        glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MAX_LEVEL, kMips - 1);
        glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
        glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);
    };

    if (!e.iblRawCubeTex || !e.iblCubeTex) {
        e.iblForceRgba8 = true;
        allocCubeTargets(true);
    }

    glBindFramebuffer(GL_FRAMEBUFFER, e.iblFbo);
    const auto& bases = nova_fx::element3d::GetCubeFaceBases();

    auto renderCubePasses = [&]() -> bool {
        const GLuint rawCube = e.iblRawCubeTex;
        // Pass 1: Equirectangular -> rawCube mip 0 (preserve GL_LINEAR + GL_REPEAT on iblEnvTex)
        glUseProgram(e.pIblCubo);
        glViewport(0, 0, kCube, kCube);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, e.iblEnvTex);
        SetUniform1i(e.pIblCubo, "textureSampler", 0);
        for (int f = 0; f < 6; ++f) {
            glFramebufferTexture2D(
                GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                GL_TEXTURE_CUBE_MAP_POSITIVE_X + static_cast<GLenum>(f), rawCube, 0);
            if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
                return false;
            }
            SetUniform3f(e.pIblCubo, "initialCoord", bases[static_cast<size_t>(f)].init[0], bases[static_cast<size_t>(f)].init[1], bases[static_cast<size_t>(f)].init[2]);
            SetUniform3f(e.pIblCubo, "coordIncX", bases[static_cast<size_t>(f)].dx[0], bases[static_cast<size_t>(f)].dx[1], bases[static_cast<size_t>(f)].dx[2]);
            SetUniform3f(e.pIblCubo, "coordIncY", bases[static_cast<size_t>(f)].dy[0], bases[static_cast<size_t>(f)].dy[1], bases[static_cast<size_t>(f)].dy[2]);
            DrawElement3dFullscreenQuad(e.pIblCubo, e.quadVao, e.quadVbo);
        }

        glBindTexture(GL_TEXTURE_CUBE_MAP, rawCube);
        glGenerateMipmap(GL_TEXTURE_CUBE_MAP);

        // Pass 2: GGX importance-sampled prefilter -> iblCubeTex mips 0..6
        glUseProgram(e.pIblFiltro);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_CUBE_MAP, rawCube);
        SetUniform1i(e.pIblFiltro, "textureSampler", 0);
        glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, e.iblSamplesTex);
        SetUniform1i(e.pIblFiltro, "samplesSampler", 1);
        const GLint locNumSamples = glGetUniformLocation(e.pIblFiltro, "numSamples");
        const GLint locLayer = glGetUniformLocation(e.pIblFiltro, "roughnessLayer");
        if (locNumSamples >= 0) glUniform1ui(locNumSamples, static_cast<GLuint>(kSamples));

        for (int mip = 0; mip < kMips; ++mip) {
            const int dim = std::max(1, kCube >> mip);
            glViewport(0, 0, dim, dim);
            SetUniform1f(e.pIblFiltro, "sampleLod", static_cast<float>(mip) * 0.75f);
            if (locLayer >= 0) glUniform1ui(locLayer, static_cast<GLuint>(mip));
            for (int f = 0; f < 6; ++f) {
                glFramebufferTexture2D(
                    GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                    GL_TEXTURE_CUBE_MAP_POSITIVE_X + static_cast<GLenum>(f), e.iblCubeTex, mip);
                if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
                    return false;
                }
                SetUniform3f(e.pIblFiltro, "initialCoord", bases[static_cast<size_t>(f)].init[0], bases[static_cast<size_t>(f)].init[1], bases[static_cast<size_t>(f)].init[2]);
                SetUniform3f(e.pIblFiltro, "coordIncX", bases[static_cast<size_t>(f)].dx[0], bases[static_cast<size_t>(f)].dx[1], bases[static_cast<size_t>(f)].dx[2]);
                SetUniform3f(e.pIblFiltro, "coordIncY", bases[static_cast<size_t>(f)].dy[0], bases[static_cast<size_t>(f)].dy[1], bases[static_cast<size_t>(f)].dy[2]);
                DrawElement3dFullscreenQuad(e.pIblFiltro, e.quadVao, e.quadVbo);
            }
        }
        return true;
    };

    if (!renderCubePasses()) {
        if (!e.iblForceRgba8) {
            e.iblForceRgba8 = true;
            allocCubeTargets(true);
            if (!renderCubePasses()) return false;
        } else {
            return false;
        }
    }

    e.iblCustomActive = useCustom;
    e.iblCustomKey = useCustom ? customEnvKey : 0u;
    e.iblCachedPreset = useCustom ? -1 : p;
    e.iblReady = true;
    return true;
}

bool EnsureElement3dShadowFbo(NovaFxState::Element3dState& e) {
    if (!e.sombraOk) return false;
    if (e.shadowFboOk) return true;
    constexpr int kSz = nova_fx::element3d::kShadowMapSize;
    glGenTextures(1, &e.shadowTexArray);
    glBindTexture(GL_TEXTURE_2D_ARRAY, e.shadowTexArray);
    glTexImage3D(GL_TEXTURE_2D_ARRAY, 0, GL_R32F, kSz, kSz, 1, 0, GL_RED, GL_FLOAT, nullptr);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindTexture(GL_TEXTURE_2D_ARRAY, 0);

    glGenRenderbuffers(1, &e.shadowDepthRbo);
    glBindRenderbuffer(GL_RENDERBUFFER, e.shadowDepthRbo);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, kSz, kSz);
    glBindRenderbuffer(GL_RENDERBUFFER, 0);

    glGenFramebuffers(1, &e.shadowFbo);
    glBindFramebuffer(GL_FRAMEBUFFER, e.shadowFbo);
    glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, e.shadowTexArray, 0, 0);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, e.shadowDepthRbo);
    e.shadowFboOk = (glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE);
    return e.shadowFboOk;
}

bool EnsureElement3dNormalAndSsaoFbos(NovaFxState::Element3dState& e, int w, int h) {
    if (!e.ssaoOk) return false;
    if (e.normalW == w && e.normalH == h && e.normalFbo && e.ssaoFbo && e.ssaoBlurHFbo && e.ssaoBlurVFbo) {
        return true;
    }
    auto delTex = [](GLuint& id) { if (id) { glDeleteTextures(1, &id); id = 0; } };
    auto delRbo = [](GLuint& id) { if (id) { glDeleteRenderbuffers(1, &id); id = 0; } };
    auto delFbo = [](GLuint& id) { if (id) { glDeleteFramebuffers(1, &id); id = 0; } };

    delFbo(e.normalFbo); delTex(e.normalTex); delRbo(e.normalDepthRbo);
    delFbo(e.ssaoFbo); delTex(e.ssaoTex);
    delFbo(e.ssaoBlurHFbo); delTex(e.ssaoBlurHTex);
    delFbo(e.ssaoBlurVFbo); delTex(e.ssaoBlurVTex);
    e.normalW = 0; e.normalH = 0; e.ssaoW = 0; e.ssaoH = 0;

    glGenTextures(1, &e.normalTex);
    glBindTexture(GL_TEXTURE_2D, e.normalTex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA16F, w, h, 0, GL_RGBA, GL_HALF_FLOAT, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    glGenRenderbuffers(1, &e.normalDepthRbo);
    glBindRenderbuffer(GL_RENDERBUFFER, e.normalDepthRbo);
    while (glGetError() != GL_NO_ERROR) {}
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, w, h);
    if (glGetError() != GL_NO_ERROR) {
        glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT16, w, h);
    }
    glBindRenderbuffer(GL_RENDERBUFFER, 0);

    glGenFramebuffers(1, &e.normalFbo);
    glBindFramebuffer(GL_FRAMEBUFFER, e.normalFbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, e.normalTex, 0);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, e.normalDepthRbo);
    const GLenum att0 = GL_COLOR_ATTACHMENT0;
    glDrawBuffers(1, &att0);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        return false;
    }

    auto mkR8Target = [w, h](GLuint& fbo, GLuint& tex) -> bool {
        glGenTextures(1, &tex);
        glBindTexture(GL_TEXTURE_2D, tex);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, w, h, 0, GL_RED, GL_UNSIGNED_BYTE, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glGenFramebuffers(1, &fbo);
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
        const GLenum c0 = GL_COLOR_ATTACHMENT0;
        glDrawBuffers(1, &c0);
        return glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    };
    if (!mkR8Target(e.ssaoFbo, e.ssaoTex) ||
        !mkR8Target(e.ssaoBlurHFbo, e.ssaoBlurHTex) ||
        !mkR8Target(e.ssaoBlurVFbo, e.ssaoBlurVTex)) {
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        return false;
    }
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    e.normalW = w; e.normalH = h;
    e.ssaoW = w; e.ssaoH = h;
    return true;
}

void ReleaseElement3dMainMsaa(NovaFxState::Element3dState& e) {
    if (e.mainMsaaFbo != 0) {
        glDeleteFramebuffers(1, &e.mainMsaaFbo);
        e.mainMsaaFbo = 0;
    }
    if (e.mainMsaaColorRbo != 0) {
        glDeleteRenderbuffers(1, &e.mainMsaaColorRbo);
        e.mainMsaaColorRbo = 0;
    }
    if (e.mainMsaaDepthRbo != 0) {
        glDeleteRenderbuffers(1, &e.mainMsaaDepthRbo);
        e.mainMsaaDepthRbo = 0;
    }
    e.mainMsaaW = 0;
    e.mainMsaaH = 0;
    e.mainMsaaOk = false;
}

bool EnsureElement3dMainFbo(NovaFxState::Element3dState& e, int w, int h, GLuint colorTex) {
    if (w <= 0 || h <= 0 || colorTex == 0u) return false;
    if (!e.mainFbo) glGenFramebuffers(1, &e.mainFbo);
    const bool sizeChanged = (e.mainW != w || e.mainH != h || !e.mainDepthRbo);
    if (sizeChanged) {
        if (e.mainDepthRbo) glDeleteRenderbuffers(1, &e.mainDepthRbo);
        glGenRenderbuffers(1, &e.mainDepthRbo);
        glBindRenderbuffer(GL_RENDERBUFFER, e.mainDepthRbo);
        while (glGetError() != GL_NO_ERROR) {}
        glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, w, h);
        if (glGetError() != GL_NO_ERROR) {
            glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT16, w, h);
        }
        const bool rboOk = (glGetError() == GL_NO_ERROR);
        glBindRenderbuffer(GL_RENDERBUFFER, 0);
        e.mainW = rboOk ? w : 0;
        e.mainH = rboOk ? h : 0;
        e.mainLastColorTex = 0;
        e.mainLastCheckedOk = false;
        if (!rboOk) return false;
    }
    glBindFramebuffer(GL_FRAMEBUFFER, e.mainFbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, colorTex, 0);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, e.mainDepthRbo);
    const GLenum att0 = GL_COLOR_ATTACHMENT0;
    glDrawBuffers(1, &att0);
    glReadBuffer(GL_COLOR_ATTACHMENT0);
    e.mainLastColorTex = colorTex;
    e.mainLastCheckedOk = (glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE);
    if (!e.mainLastCheckedOk) {
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        return false;
    }

    if (e.mainMsaaW != w || e.mainMsaaH != h) {
        ReleaseElement3dMainMsaa(e);
        e.mainMsaaW = w;
        e.mainMsaaH = h;
        GLint maxSamples = 0;
        glGetIntegerv(GL_MAX_SAMPLES, &maxSamples);
        const GLsizei samples = std::min<GLsizei>(4, maxSamples);
        if (samples >= 2) {
            while (glGetError() != GL_NO_ERROR) {}
            glGenRenderbuffers(1, &e.mainMsaaColorRbo);
            glBindRenderbuffer(GL_RENDERBUFFER, e.mainMsaaColorRbo);
            glRenderbufferStorageMultisample(GL_RENDERBUFFER, samples, GL_RGBA8, w, h);
            const bool colorOk = (glGetError() == GL_NO_ERROR);
            glGenRenderbuffers(1, &e.mainMsaaDepthRbo);
            glBindRenderbuffer(GL_RENDERBUFFER, e.mainMsaaDepthRbo);
            glRenderbufferStorageMultisample(GL_RENDERBUFFER, samples, GL_DEPTH_COMPONENT24, w, h);
            if (glGetError() != GL_NO_ERROR) {
                glRenderbufferStorageMultisample(GL_RENDERBUFFER, samples, GL_DEPTH_COMPONENT16, w, h);
            }
            const bool depthOk = (glGetError() == GL_NO_ERROR);
            glBindRenderbuffer(GL_RENDERBUFFER, 0);
            if (colorOk && depthOk) {
                glGenFramebuffers(1, &e.mainMsaaFbo);
                glBindFramebuffer(GL_FRAMEBUFFER, e.mainMsaaFbo);
                glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, e.mainMsaaColorRbo);
                glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, e.mainMsaaDepthRbo);
                const GLenum msaaAtt0 = GL_COLOR_ATTACHMENT0;
                glDrawBuffers(1, &msaaAtt0);
                glReadBuffer(GL_COLOR_ATTACHMENT0);
                e.mainMsaaOk = (glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE);
            }
            if (!e.mainMsaaOk) {
                ReleaseElement3dMainMsaa(e);
                e.mainMsaaW = w;
                e.mainMsaaH = h;
            }
        }
    }
    glBindFramebuffer(GL_FRAMEBUFFER, e.mainMsaaOk ? e.mainMsaaFbo : e.mainFbo);
    return true;
}

void BindElement3dMeshAttribs(
    GLuint prog,
    GLuint vao,
    GLuint vbo,
    GLsizei stride,
    NovaFxState::Element3dState::VaoAttribCache* cache = nullptr) {
    glBindVertexArray(vao);
    if (cache && cache->prog == prog && cache->vbo == vbo && cache->stride == stride) {
        return;
    }
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    auto bindAttr = [prog, stride](const char* name, GLint size, size_t offsetBytes) {
        const GLint loc = glGetAttribLocation(prog, name);
        if (loc >= 0) {
            glEnableVertexAttribArray(static_cast<GLuint>(loc));
            glVertexAttribPointer(
                static_cast<GLuint>(loc),
                size, GL_FLOAT, GL_FALSE, stride,
                reinterpret_cast<const void*>(offsetBytes));
        }
    };
    bindAttr("inPosition", 3, 0u);
    bindAttr("inTexCoord", 2, 3u * sizeof(float));
    bindAttr("inNormal", 3, 5u * sizeof(float));
    bindAttr("inTangent", 4, 8u * sizeof(float));
    if (cache) {
        cache->prog = prog;
        cache->vbo = vbo;
        cache->stride = stride;
    }
}

float EvalElement3dAnim(const Anim& anim, int i, float t, float fallback) {
    if (!anim.links.empty() || anim.loopMode != 0 || anim.keys.empty() || !std::isfinite(t)) {
        return anim.get(i, t, fallback);
    }
    auto at = [&](const std::vector<float>& v) {
        return (i >= 0 && i < static_cast<int>(v.size())) ? v[static_cast<size_t>(i)] : fallback;
    };
    const auto& keys = anim.keys;
    if (t <= keys.front().t) return at(keys.front().v);
    if (t >= keys.back().t) return at(keys.back().v);
    auto next = std::upper_bound(
        keys.begin(), keys.end(), t,
        [](float time, const Keyframe& k) { return time < k.t; });
    if (next == keys.begin()) return at(keys.front().v);
    const Keyframe& b = *next;
    const Keyframe& a = *(next - 1);
    const float rawU = (b.t > a.t) ? std::clamp((t - a.t) / (b.t - a.t), 0.0f, 1.0f) : 0.0f;
    am::Easing clean = b.easing;
    if (clean.type == am::Easing::kCubicBezier) {
        clean.p[0] = std::clamp(clean.p[0], 0.0f, 1.0f);
        clean.p[1] = std::clamp(clean.p[1], 0.0f, 1.0f);
        clean.p[2] = std::clamp(clean.p[2], 0.0f, 1.0f);
        clean.p[3] = std::clamp(clean.p[3], 0.0f, 1.0f);
    }
    const float u = std::clamp(am::Ease(clean, rawU), 0.0f, 1.0f);
    const float va = at(a.v);
    const float vb = at(b.v);
    return va + (vb - va) * u;
}

bool HasElement3dKeyframedTransform(const LayerEffect& le, bool& outHasExplicitMotionPreset) {
    outHasExplicitMotionPreset = false;
    bool hasKeyed = false;
    for (const Property& prop : le.props) {
        if (prop.name == "motionPreset") {
            outHasExplicitMotionPreset = true;
        }
        if (prop.anim.keys.size() < 2u) continue;
        if (prop.name == "worldPosX" || prop.name == "worldPosY" || prop.name == "worldPosZ" ||
            prop.name == "worldRotX" || prop.name == "worldRotY" || prop.name == "worldRotZ" ||
            prop.name == "worldScale" ||
            prop.name == "particlePosX" || prop.name == "particlePosY" || prop.name == "particlePosZ" ||
            prop.name == "particleRotX" || prop.name == "particleRotY" || prop.name == "particleRotZ" ||
            prop.name == "particleSize" ||
            prop.name == "moSize" ||
            prop.name == "moRotX" || prop.name == "moRotY" || prop.name == "moRotZ" ||
            prop.name == "moRotRandom" || prop.name == "moDisplace" ||
            prop.name == "moDisplaceRandom" || prop.name == "moScatter" ||
            prop.name == "aeAnimation") {
            hasKeyed = true;
        }
    }
    return hasKeyed;
}

template <typename EvalFn>
TexBuffer* RunNovaElement3d(
    GlRunnerState& st,
    const GlXmlChainItem& item,
    const GlXmlFrameInfo& frame,
    TexBuffer* chainInBuf,
    int baseW,
    int baseH,
    const EvalFn& evalNow) {
    if (!chainInBuf || baseW <= 0 || baseH <= 0) return nullptr;
    NovaFxState::Element3dState& e = st.novafx.element3d;

    ScopedElement3dGlState glGuard;

    if (!EnsureElement3dAssets(e) || !EnsureElement3dPrograms(e)) {
        return nullptr;
    }

    auto resolveLayerGlTex = [&](const char* slotName, GLuint& outTex, int& outW, int& outH, GLenum* outFormat, uint64_t* outImgKey) -> bool {
        outTex = 0u;
        outW = 0;
        outH = 0;
        if (outFormat) *outFormat = 0u;
        if (outImgKey) *outImgKey = 0u;
        auto it = item.layerTextures.find(slotName);
        if (it == item.layerTextures.end() || !it->second) return false;
        GrBackendTexture btex;
        if (!SkImages::GetBackendTextureFromImage(it->second, &btex, false)) return false;
        GrGLTextureInfo glInfo{};
        if (!GrBackendTextures::GetGLTextureInfo(btex, &glInfo) || glInfo.fID == 0u) return false;
        outTex = glInfo.fID;
        outW = it->second->width();
        outH = it->second->height();
        if (outFormat) *outFormat = glInfo.fFormat;
        if (outImgKey) {
            uint64_t k = static_cast<uint64_t>(it->second->uniqueID());
            k ^= (static_cast<uint64_t>(glInfo.fID) << 32u);
            k ^= (static_cast<uint64_t>(outW) << 16u) ^ static_cast<uint64_t>(outH);
            k ^= static_cast<uint64_t>(glInfo.fFormat) * 0x9e3779b97f4a7c15ull;
            *outImgKey = k;
        }
        return (outW > 0 && outH > 0);
    };
    auto resolveFirstLayerGlTex = [&](const char* const* names, size_t count, GLuint& outTex) -> bool {
        int tmpW = 0;
        int tmpH = 0;
        for (size_t ni = 0u; ni < count; ++ni) {
            if (resolveLayerGlTex(names[ni], outTex, tmpW, tmpH, nullptr, nullptr)) return true;
        }
        return false;
    };

    // Property Anim.value for #AARRGGBB colors is {A, R, G, B} (indices 0,1,2,3).
    auto readColor = [&](const char* name, float outRgba[4], float dr, float dg, float db, float da) {
        nova_fx::element3d::UnpackArgbToRgba(
            evalNow(name, 0, da),
            evalNow(name, 1, dr),
            evalNow(name, 2, dg),
            evalNow(name, 3, db),
            outRgba);
    };

    // Read XML parameters
    nova_fx::element3d::MeshParams mp;
    mp.aspect = static_cast<float>(baseW) / static_cast<float>(std::max(1, baseH));
    mp.extrude = evalNow("extrude", 0, e.emsDefaults.valid ? e.emsDefaults.extrude : 1.0f);
    mp.expand = evalNow("expand", 0, 0.0f);
    mp.bevelSize = evalNow("bevelSize", 0, 0.5f);
    mp.bevelDepth = evalNow("bevelDepth", 0, 1.0f);
    mp.bevelCurve = evalNow("bevelCurve", 0, 1.0f);
    mp.bevelSegments = static_cast<int>(std::lround(evalNow("bevelSegments", 0, 3.0f)));
    mp.multiObject = evalNow("moEnable", 0, 1.0f) >= 0.5f;
    mp.objectCount = mp.multiObject ? 6 : 1;
    mp.segX = 18;
    mp.segY = 8;

    const bool useVectorMesh = frame.hasVectorOutlines && !frame.vectorOutlines.empty();
    const std::string key = useVectorMesh
        ? ("V|" + std::to_string(frame.vectorOutlineHash) + "|" +
           std::to_string(static_cast<int>(std::lround(mp.extrude * 20.0f))) + "|" +
           std::to_string(static_cast<int>(std::lround(mp.expand * 10.0f))) + "|" +
           std::to_string(static_cast<int>(std::lround(mp.bevelSize * 20.0f))) + "|" +
           std::to_string(static_cast<int>(std::lround(mp.bevelDepth * 20.0f))) + "|" +
           std::to_string(static_cast<int>(std::lround(mp.bevelCurve * 50.0f))) + "|" +
           std::to_string(mp.bevelSegments))
        : (std::to_string(baseW) + "x" + std::to_string(baseH) + "|" +
           std::to_string(static_cast<int>(std::lround(mp.extrude * 20.0f))) + "|" +
           std::to_string(static_cast<int>(std::lround(mp.expand * 10.0f))) + "|" +
           std::to_string(static_cast<int>(std::lround(mp.bevelSize * 20.0f))) + "|" +
           std::to_string(static_cast<int>(std::lround(mp.bevelDepth * 20.0f))) + "|" +
           std::to_string(static_cast<int>(std::lround(mp.bevelCurve * 50.0f))) + "|" +
           std::to_string(mp.bevelSegments) + "|" +
           (mp.multiObject ? "M" : "S"));
    NovaFxState::Element3dState::MeshCacheEntry* meshEntry = nullptr;
    for (auto& mc : e.meshCache) {
        if (mc.key == key && !mc.mesh.verts.empty() && mc.vbo != 0) {
            meshEntry = &mc;
            break;
        }
    }
    if (!meshEntry) {
        if (e.meshCache.size() >= NovaFxState::Element3dState::kMaxMeshCacheEntries) {
            auto victim = std::min_element(
                e.meshCache.begin(), e.meshCache.end(),
                [](const auto& a, const auto& b) { return a.lastSeq < b.lastSeq; });
            if (victim != e.meshCache.end()) {
                if (victim->vbo) glDeleteBuffers(1, &victim->vbo);
                e.meshCache.erase(victim);
            }
        }
        e.meshCache.emplace_back();
        meshEntry = &e.meshCache.back();
        meshEntry->key = key;
        if (useVectorMesh) {
            std::vector<nova_fx::element3d::ObjectOutline2D> vecObjs;
            vecObjs.reserve(frame.vectorOutlines.size());
            for (const auto& srcObj : frame.vectorOutlines) {
                nova_fx::element3d::ObjectOutline2D dstObj;
                dstObj.contours.reserve(srcObj.contours.size());
                for (const auto& srcC : srcObj.contours) {
                    nova_fx::element3d::Contour2D dstC;
                    dstC.pts.reserve(srcC.pts.size());
                    for (const auto& pt : srcC.pts) {
                        dstC.pts.push_back({pt.x, pt.y});
                    }
                    dstObj.contours.push_back(std::move(dstC));
                }
                vecObjs.push_back(std::move(dstObj));
            }
            nova_fx::element3d::BuildExtrudedVectorMesh(vecObjs, mp, meshEntry->mesh);
            if (meshEntry->mesh.verts.empty()) {
                nova_fx::element3d::BuildExtrudedSlabMesh(mp, meshEntry->mesh);
            }
        } else {
            nova_fx::element3d::BuildExtrudedSlabMesh(mp, meshEntry->mesh);
        }
        if (!meshEntry->mesh.verts.empty()) {
            const GLsizeiptr vBytes = static_cast<GLsizeiptr>(
                meshEntry->mesh.verts.size() * sizeof(nova_fx::element3d::Vertex));
            glGenBuffers(1, &meshEntry->vbo);
            glBindBuffer(GL_ARRAY_BUFFER, meshEntry->vbo);
            glBufferData(GL_ARRAY_BUFFER, vBytes, meshEntry->mesh.verts.data(), GL_STATIC_DRAW);
            meshEntry->vboCap = vBytes;
        }
    }
    meshEntry->lastSeq = ++e.meshCacheSeq;

    const nova_fx::element3d::MeshData& activeMesh = meshEntry->mesh;
    const int vertCount = static_cast<int>(activeMesh.verts.size());
    if (vertCount <= 0 || !meshEntry->vbo) return nullptr;

    // Deform parameters (deformar.vert via Transform Feedback; default OFF when absent)
    nova_fx::element3d::DeformParams dp;
    dp.enabled = evalNow("deform", 0, 0.0f) >= 0.5f;
    dp.twistEnabled = evalNow("twist", 0, 0.0f) >= 0.5f;
    dp.twistXDeg = evalNow("twistX", 0, 0.0f);
    dp.twistYDeg = evalNow("twistY", 0, 0.0f);
    dp.twistZDeg = evalNow("twistZ", 0, 0.0f);
    dp.bendEnabled = evalNow("bend", 0, 0.0f) >= 0.5f;
    dp.bendAxis = static_cast<int>(std::lround(evalNow("bendAxis", 0, 0.0f)));
    dp.bendAngleDeg = evalNow("bendAngle", 0, 0.0f);
    dp.bendDirectionDeg = evalNow("bendDirection", 0, 0.0f);
    dp.bendCenter = evalNow("bendCenter", 0, 0.0f) >= 0.5f;
    dp.taperEnabled = evalNow("taper", 0, 0.0f) >= 0.5f;
    dp.taperAmount = evalNow("taperAmount", 0, 0.0f);
    dp.taperCurve = evalNow("taperCurve", 0, 0.0f);
    dp.taperSymmetrical = evalNow("taperSymmetrical", 0, 0.0f) >= 0.5f;
    dp.noiseEnabled = evalNow("noise", 0, 0.0f) >= 0.5f;
    dp.noiseMethod = static_cast<int>(std::lround(evalNow("noiseMethod", 0, 0.0f)));
    dp.noiseIntensity = evalNow("noiseIntensity", 0, 0.0f);
    dp.noiseScale = evalNow("noiseScale", 0, 100.0f);
    dp.noiseEvolutionDeg = evalNow("noiseEvolution", 0, 0.0f);

    GLuint activeVbo = meshEntry->vbo;
    GLsizei activeStride = static_cast<GLsizei>(sizeof(nova_fx::element3d::Vertex));

    if (nova_fx::element3d::DeformHasEffect(dp)) {
        if (e.deformOk) {
            constexpr GLsizei kTfStride = static_cast<GLsizei>(12u * sizeof(float));
            const GLsizeiptr tfBytes = static_cast<GLsizeiptr>(vertCount) * static_cast<GLsizeiptr>(kTfStride);
            glBindBuffer(GL_ARRAY_BUFFER, e.deformVbo);
            if (tfBytes > e.deformVboCap) {
                e.deformVboCap = std::max(tfBytes, e.deformVboCap * 2);
                glBufferData(GL_ARRAY_BUFFER, e.deformVboCap, nullptr, GL_DYNAMIC_COPY);
            }
            glBindBuffer(GL_ARRAY_BUFFER, 0);

            glUseProgram(e.pDeform);
            const nova_fx::element3d::Mat4 id = nova_fx::element3d::Mat4Identity();
            const nova_fx::element3d::Mat4 bendOri = nova_fx::element3d::Mat4RotateZ(dp.bendDirectionDeg * nova_fx::element3d::kDegToRad);
            const nova_fx::element3d::Mat4 bendOriInv = nova_fx::element3d::Mat4RotateZ(-dp.bendDirectionDeg * nova_fx::element3d::kDegToRad);
            auto setM4 = [](GLuint prog, const char* name, const nova_fx::element3d::Mat4& mat) {
                const GLint loc = glGetUniformLocation(prog, name);
                if (loc >= 0) glUniformMatrix4fv(loc, 1, GL_FALSE, mat.m);
            };
            SetUniform3f(e.pDeform, "twistPhase", dp.twistXDeg * nova_fx::element3d::kDegToRad, dp.twistYDeg * nova_fx::element3d::kDegToRad, dp.twistZDeg * nova_fx::element3d::kDegToRad);
            SetUniform3f(e.pDeform, "twistRotate", 0.0f, 0.0f, 0.0f);
            setM4(e.pDeform, "twistOrientation", id);
            setM4(e.pDeform, "twistOrientationInv", id);
            SetUniform1i(e.pDeform, "bendAxis", nova_fx::element3d::ClampI(dp.bendAxis, 0, 2));
            SetUniform1f(e.pDeform, "bendAngle", dp.bendAngleDeg * nova_fx::element3d::kDegToRad);
            SetUniform1i(e.pDeform, "bendCenter", dp.bendCenter ? 1 : 0);
            setM4(e.pDeform, "bendOrientation", bendOri);
            setM4(e.pDeform, "bendOrientationInv", bendOriInv);
            SetUniform1f(e.pDeform, "taperAmount", dp.taperAmount);
            SetUniform1f(e.pDeform, "taperCurve", dp.taperCurve);
            SetUniform1i(e.pDeform, "taperSymmetrical", dp.taperSymmetrical ? 1 : 0);
            setM4(e.pDeform, "taperOrientation", id);
            setM4(e.pDeform, "taperOrientationInv", id);
            SetUniform1f(e.pDeform, "noiseBlur", 0.0f);
            SetUniform1f(e.pDeform, "noiseSmoothNormals", 0.0f);
            BindTexUnit2D(0, e.blackTex);
            SetUniform1i(e.pDeform, "displacementMap", 0);
            SetUniform1i(e.pDeform, "displacementMappingType", 0);
            SetUniform1f(e.pDeform, "normalStrength", 0.0f);
            SetUniform1f(e.pDeform, "expandAlongNormal", 0.0f);
            SetUniform2f(e.pDeform, "uvRepeat", 1.0f, 1.0f);
            SetUniform2f(e.pDeform, "uvOffset", 0.0f, 0.0f);
            SetUniform1f(e.pDeform, "fractal", dp.noiseIntensity * 0.002f);
            SetUniform1f(e.pDeform, "fractalDistort", 0.5f);
            SetUniform1f(e.pDeform, "fractalScale", std::max(0.01f, dp.noiseScale * 0.01f));
            SetUniform1f(e.pDeform, "fractalEvolution", dp.noiseEvolutionDeg * nova_fx::element3d::kDegToRad);
            SetUniform1f(e.pDeform, "fractalExponent", 1.0f);
            SetUniform1f(e.pDeform, "fractalMin", 0.0f);
            SetUniform1f(e.pDeform, "fractalMax", 1.0f);
            SetUniform1f(e.pDeform, "fractalOffset", 0.0f);
            SetUniform3f(e.pDeform, "distortionDirectionScale", 1.0f, 1.0f, 1.0f);
            SetUniform1i(e.pDeform, "fractalDistortionMethod", nova_fx::element3d::ClampI(dp.noiseMethod, 0, 2));
            SetUniform1f(e.pDeform, "noiseSeed", 0.0f);
            setM4(e.pDeform, "deformOrientation", id);
            setM4(e.pDeform, "deformOrientationInv", id);
            SetUniform3f(e.pDeform, "deformScale", std::max(0.01f, activeMesh.halfW), std::max(0.01f, activeMesh.halfH), std::max(0.01f, activeMesh.halfD));
            SetUniform1i(e.pDeform, "displaceEnabled", 0);
            SetUniform1i(e.pDeform, "twistEnabled", dp.twistEnabled ? 1 : 0);
            SetUniform1i(e.pDeform, "bendEnabled", dp.bendEnabled ? 1 : 0);
            SetUniform1i(e.pDeform, "taperEnabled", dp.taperEnabled ? 1 : 0);
            SetUniform1i(e.pDeform, "fractalEnabled", dp.noiseEnabled ? 1 : 0);
            SetUniform3f(e.pDeform, "modelFlip", 1.0f, 1.0f, 1.0f);

            glBindVertexArray(e.srcVao);
            glBindBuffer(GL_ARRAY_BUFFER, activeVbo);
            auto bindDefAttr = [&](const char* name, GLint sz, size_t off) {
                const GLint loc = glGetAttribLocation(e.pDeform, name);
                if (loc >= 0) {
                    glEnableVertexAttribArray(static_cast<GLuint>(loc));
                    glVertexAttribPointer(static_cast<GLuint>(loc), sz, GL_FLOAT, GL_FALSE, activeStride, reinterpret_cast<const void*>(off));
                }
            };
            bindDefAttr("inVertex", 3, 0u);
            bindDefAttr("inTexCoord", 2, 3u * sizeof(float));
            bindDefAttr("inNormal", 3, 5u * sizeof(float));
            bindDefAttr("inTangent", 4, 8u * sizeof(float));
            bindDefAttr("inSurfaceNormal", 3, 12u * sizeof(float));

            glEnable(GL_RASTERIZER_DISCARD);
            glBindBufferBase(GL_TRANSFORM_FEEDBACK_BUFFER, 0, e.deformVbo);
            glBeginTransformFeedback(GL_TRIANGLES);
            glDrawArrays(GL_TRIANGLES, 0, vertCount);
            glEndTransformFeedback();
            glBindBufferBase(GL_TRANSFORM_FEEDBACK_BUFFER, 0, 0);
            glDisable(GL_RASTERIZER_DISCARD);

            activeVbo = e.deformVbo;
            activeStride = kTfStride;
        } else {
            nova_fx::element3d::DeformMeshCpu(activeMesh.verts, dp, activeMesh.halfW, activeMesh.halfH, e.cpuDeformVerts);
            const GLsizeiptr srcBytes = static_cast<GLsizeiptr>(e.cpuDeformVerts.size() * sizeof(nova_fx::element3d::Vertex));
            glBindBuffer(GL_ARRAY_BUFFER, e.srcVbo);
            if (srcBytes > e.srcVboCap) {
                e.srcVboCap = std::max(srcBytes, e.srcVboCap * 2);
                glBufferData(GL_ARRAY_BUFFER, e.srcVboCap, nullptr, GL_DYNAMIC_DRAW);
            }
            glBufferSubData(GL_ARRAY_BUFFER, 0, srcBytes, e.cpuDeformVerts.data());
            activeVbo = e.srcVbo;
        }
    }

    // Acquire output buffer (allowFallback=false so unsupported drivers fall back cleanly)
    TexBuffer* rawOutBuf = AcquireBuffer(st, baseW, baseH, GL_LINEAR, GL_CLAMP_TO_EDGE, GL_RGBA8, false);
    if (!rawOutBuf) return nullptr;

    // World transform + Particle Replicator + camera (AE/Nova +Z into-screen -> GL -Z; +rotY/Z -> -rotY/Z)
    const float groupSize = std::max(0.01f, evalNow("groupSize", 0, 10.0f) * 0.1f);
    const float worldScale = std::max(0.01f, evalNow("worldScale", 0, 1.0f));
    const float particleSize = std::max(0.01f, evalNow("particleSize", 0, 1.0f));
    const float posX = evalNow("worldPosX", 0, 0.0f) * 0.002f;
    const float posY = -evalNow("worldPosY", 0, 0.0f) * 0.002f;
    const float posZ = -evalNow("worldPosZ", 0, 0.0f) * 0.002f;
    const float rotX = evalNow("worldRotX", 0, 0.0f) * nova_fx::element3d::kDegToRad;
    const float rotY = -evalNow("worldRotY", 0, 0.0f) * nova_fx::element3d::kDegToRad;
    const float rotZ = -evalNow("worldRotZ", 0, 0.0f) * nova_fx::element3d::kDegToRad;
    const int worldRotOrder = nova_fx::element3d::ClampI(
        static_cast<int>(std::lround(evalNow("worldRotOrder", 0, 0.0f))), 0, 5);
    const float pPosX = evalNow("particlePosX", 0, 0.0f) * 0.002f;
    const float pPosY = -evalNow("particlePosY", 0, 0.0f) * 0.002f;
    const float pPosZ = -evalNow("particlePosZ", 0, 0.0f) * 0.002f;
    const float pRotX = evalNow("particleRotX", 0, 0.0f) * nova_fx::element3d::kDegToRad;
    const float pRotY = -evalNow("particleRotY", 0, 0.0f) * nova_fx::element3d::kDegToRad;
    const float pRotZ = -evalNow("particleRotZ", 0, 0.0f) * nova_fx::element3d::kDegToRad;
    const int particleRotOrder = nova_fx::element3d::ClampI(
        static_cast<int>(std::lround(evalNow("particleRotOrder", 0, 0.0f))), 0, 5);
    const float sTot = groupSize * worldScale;

    nova_fx::element3d::NovaMotionParams motion;
    bool hasExplicitMotionPreset = false;
    const bool hasKeyedMotion = item.layerEffect &&
        HasElement3dKeyframedTransform(*item.layerEffect, hasExplicitMotionPreset);
    const float defaultMotionPreset = (!hasExplicitMotionPreset && hasKeyedMotion) ? 0.0f : 1.0f;
    motion.preset = nova_fx::element3d::ClampI(
        static_cast<int>(std::lround(evalNow("motionPreset", 0, defaultMotionPreset))), 0, 3);
    motion.speed = nova_fx::element3d::ClampF(evalNow("motionSpeed", 0, 1.0f), 0.1f, 4.0f);
    motion.stagger = nova_fx::element3d::ClampF(evalNow("motionStagger", 0, 0.35f), 0.0f, 1.0f);
    const float elapsedMs = frame.hasElapsedMs
        ? frame.elapsedMs
        : std::max(0.0f, frame.timeMs - frame.layerStartMs);
    motion.elapsedSec = std::max(0.0f, elapsedMs * 0.001f);
    motion.durationSec = std::max(0.5f, (frame.layerEndMs - frame.layerStartMs) * 0.001f);

    nova_fx::element3d::Mat4 wholeMotionMat{};
    float envSweepDeg = 0.0f;
    nova_fx::element3d::ComputeNovaWholeTransform(motion, wholeMotionMat, envSweepDeg);
    if (motion.preset <= 0) {
        envSweepDeg = motion.elapsedSec * 7.5f;
    }

    const nova_fx::element3d::Mat4 particleMat = nova_fx::element3d::Mat4Mul(
        nova_fx::element3d::Mat4Translate(pPosX, pPosY, pPosZ),
        nova_fx::element3d::Mat4Mul(
            nova_fx::element3d::Mat4Euler(pRotX, pRotY, pRotZ, particleRotOrder),
            nova_fx::element3d::Mat4Scale(particleSize, particleSize, particleSize)));
    const nova_fx::element3d::Mat4 worldLocalMat = nova_fx::element3d::Mat4Mul(
        nova_fx::element3d::Mat4Translate(posX, posY, posZ),
        nova_fx::element3d::Mat4Mul(
            nova_fx::element3d::Mat4Euler(rotX, rotY, rotZ, worldRotOrder),
            nova_fx::element3d::Mat4Scale(sTot, sTot, sTot)));
    const nova_fx::element3d::Mat4 worldMat = nova_fx::element3d::Mat4Mul(
        worldLocalMat,
        nova_fx::element3d::Mat4Mul(wholeMotionMat, particleMat));

    const float aspect = static_cast<float>(baseW) / static_cast<float>(std::max(1, baseH));
    const float fovRad = 54.0f * nova_fx::element3d::kDegToRad;
    const float tanHalfFov = std::tan(fovRad * 0.5f);
    // Match 2D placed scale 1:1 so layer/camera Z push-ins never get canceled by auto-fit
    const float fitHalfH = std::max(1.00f, (activeMesh.halfH + activeMesh.halfD * 0.25f) * 0.85f);
    const float fitHalfW = std::max(1.00f * aspect, (activeMesh.halfW + activeMesh.halfD * 0.25f) * 0.82f) / std::max(0.1f, aspect);
    const float camZ = std::max(fitHalfH, fitHalfW) / tanHalfFov;
    const nova_fx::element3d::Vec3 eyePos{0.0f, 0.0f, camZ};
    const nova_fx::element3d::Mat4 viewMat = nova_fx::element3d::Mat4LookAt(eyePos, {0.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f});
    const nova_fx::element3d::Mat4 projMat = nova_fx::element3d::Mat4Perspective(fovRad, aspect, 0.1f, 100.0f);

    // Multi-Object & Animation Engine params
    nova_fx::element3d::MultiObjParams mo;
    mo.enabled = mp.multiObject;
    mo.size = evalNow("moSize", 0, 1.0f);
    mo.sizeRandom = evalNow("moSizeRandom", 0, 0.0f);
    mo.rotXDeg = evalNow("moRotX", 0, 0.0f);
    mo.rotYDeg = evalNow("moRotY", 0, 0.0f);
    mo.rotZDeg = evalNow("moRotZ", 0, 0.0f);
    mo.rotOrder = static_cast<int>(std::lround(evalNow("moRotOrder", 0, 0.0f)));
    mo.rotRandomDeg = evalNow("moRotRandom", 0, 0.0f);
    mo.displace = evalNow("moDisplace", 0, 0.0f);
    mo.displaceRandom = evalNow("moDisplaceRandom", 0, 0.0f);
    mo.scatter = evalNow("moScatter", 0, 0.0f);
    mo.noise = evalNow("moNoise", 0, 0.0f);
    mo.noiseEvolutionDeg = evalNow("moNoiseEvolution", 0, 0.0f);
    mo.noiseScale = evalNow("moNoiseScale", 0, 1.0f);

    nova_fx::element3d::AnimEngineParams ae;
    ae.enabled = evalNow("aeEnable", 0, 0.0f) >= 0.5f;
    ae.startGroup = static_cast<int>(std::lround(evalNow("aeStartGroup", 0, 0.0f)));
    ae.finishGroup = static_cast<int>(std::lround(evalNow("aeFinishGroup", 0, 1.0f)));
    ae.animationPct = evalNow("aeAnimation", 0, 0.0f);
    ae.type = static_cast<int>(std::lround(evalNow("aeType", 0, 1.0f)));
    ae.smoothness = evalNow("aeSmoothness", 0, 50.0f);
    ae.randomness = evalNow("aeRandomness", 0, 0.0f);
    ae.ease = static_cast<int>(std::lround(evalNow("aeEase", 0, 1.0f)));
    ae.disconnect = evalNow("aeDisconnect", 0, 1.0f) >= 0.5f;
    ae.seed = evalNow("aeSeed", 0, 5000.0f);

    // Environment & Material params (Studio Dark-Chrome defaults when unset)
    const int envPreset = nova_fx::element3d::ClampI(
        static_cast<int>(std::lround(evalNow("envPreset", 0, 0.0f))), 0, 4);
    const float envExposure = std::max(0.0f, evalNow("envExposure", 0, 1.0f));
    const float envRotRad = (evalNow("envRotation", 0, 0.0f) + envSweepDeg) * nova_fx::element3d::kDegToRad;
    float envTint[4]{1.0f, 1.0f, 1.0f, 1.0f};
    readColor("envTint", envTint, 1.0f, 1.0f, 1.0f, 1.0f);

    float diffCol[4]{0.78f, 0.82f, 0.89f, 1.0f};
    float specCol[4]{1.0f, 1.0f, 1.0f, 1.0f};
    float bevelCol[4]{0.0f, 0.0f, 0.0f, 0.0f};
    readColor("diffuseColor", diffCol, 0.78f, 0.82f, 0.89f, 1.0f);
    readColor("specularColor", specCol, 1.0f, 1.0f, 1.0f, 1.0f);
    readColor("bevelColor", bevelCol, 0.0f, 0.0f, 0.0f, 0.0f);
    const float rawSpecular = std::max(0.0f, evalNow("specular", 0, 1.0f));
    const float rawShininess = std::max(0.0f, evalNow("shininess", 0, 0.5f));
    const float specular = (rawSpecular > 2.0f) ? (rawSpecular * 0.01f) : rawSpecular;
    const float shininess = (rawShininess > 2.0f) ? (rawShininess * 0.01f) : rawShininess;
    const float metallic = nova_fx::element3d::ClampF(evalNow("metallic", 0, 0.94f), 0.0f, 1.0f);
    const float roughness = nova_fx::element3d::ClampF(evalNow("roughness", 0, 0.14f), 0.04f, 1.0f);
    const float reflectivity = std::max(0.0f, evalNow("reflectivity", 0, 1.0f));
    const float illumination = std::max(0.0f, evalNow("illumination", 0, 0.0f));
    const float rawBloom = std::max(0.0f, evalNow("bloom", 0, 0.12f));
    const float bloomAmt = nova_fx::element3d::ClampF(rawBloom - 0.16f, 0.0f, 1.0f);
    const float gamma = std::max(0.5f, evalNow("gamma", 0, 2.2f));

    // Lighting rig from shared/assets/element3d/luzes.bin
    const int lightingIdx = static_cast<int>(std::lround(evalNow("lighting", 0, 1.0f)));
    const float lightBright = std::max(0.0f, evalNow("lightBrightness", 0, 100.0f)) * 0.01f;
    float lightTint[4]{1.0f, 1.0f, 1.0f, 1.0f};
    readColor("lightColor", lightTint, 1.0f, 1.0f, 1.0f, 1.0f);
    const float lightAngleRad = evalNow("lightAngle", 0, 0.0f) * nova_fx::element3d::kDegToRad;
    const float ambientLevel = std::max(0.0f, evalNow("ambientLevel", 0, 1.0f));

    // Resolve attached layer textures (`ambiente` equirectangular map + optional custom PBR map slots)
    GLuint customEnvTex = 0u;
    int customEnvW = 0;
    int customEnvH = 0;
    GLenum customEnvFormat = 0u;
    uint64_t customEnvKey = 0u;
    const bool hasCustomEnv = resolveLayerGlTex("ambiente", customEnvTex, customEnvW, customEnvH, &customEnvFormat, &customEnvKey);

    GLuint customDiffTex = 0u;
    static constexpr const char* kDiffNames[] = {"diffuseMap", "customDiffuse", "diffuseLayer"};
    const bool hasCustomDiff = resolveFirstLayerGlTex(kDiffNames, 3u, customDiffTex);
    GLuint customSpecTex = 0u;
    static constexpr const char* kSpecNames[] = {"specularMap", "customSpecular"};
    const bool hasCustomSpec = resolveFirstLayerGlTex(kSpecNames, 2u, customSpecTex);
    GLuint customReflTex = 0u;
    static constexpr const char* kReflNames[] = {"reflectMap", "customReflect", "reflectivityMap"};
    const bool hasCustomRefl = resolveFirstLayerGlTex(kReflNames, 3u, customReflTex);
    GLuint customEmisTex = 0u;
    static constexpr const char* kEmisNames[] = {"emissiveMap", "illuminationMap", "customIllumination"};
    const bool hasCustomEmis = resolveFirstLayerGlTex(kEmisNames, 3u, customEmisTex);
    GLuint customNormTex = 0u;
    static constexpr const char* kNormNames[] = {"normalMap", "bumpMap", "customNormal"};
    const bool hasCustomNorm = resolveFirstLayerGlTex(kNormNames, 3u, customNormTex);

    // Build IBL cubemap (cached when procedural preset or static `ambiente` layer image is unchanged)
    const bool iblBuilt = EnsureElement3dIbl(e, envPreset, customEnvTex, customEnvW, customEnvH, customEnvFormat, customEnvKey);
    const bool hasIbl = iblBuilt && (envExposure > 0.001f);
    const bool hasEnv = (iblBuilt || !hasCustomEnv || customEnvTex != 0u) && (envExposure > 0.001f);

    // Setup Lights UBO (neutral dark studio ambient so colored metals stay true-to-hue without blue cast)
    nova_fx::element3d::UboLights uLights{};
    uLights.ambientLights[0] = 0.06f * ambientLevel;
    uLights.ambientLights[1] = 0.06f * ambientLevel;
    uLights.ambientLights[2] = 0.06f * ambientLevel;
    uLights.ambientLights[3] = 1.0f;

    const nova_fx::element3d::Mat4 lightRot = nova_fx::element3d::Mat4RotateY(lightAngleRad);
    nova_fx::element3d::Vec3 keyDir{-0.48f, 0.72f, 0.50f};
    int outLightIdx = 0;

    if (lightingIdx > 0 && !e.lightPresets.empty()) {
        const size_t pIdx = static_cast<size_t>(
            nova_fx::element3d::ClampI(lightingIdx - 1, 0, static_cast<int>(e.lightPresets.size()) - 1));
        const auto& preset = e.lightPresets[pIdx];
        for (const auto& le : preset.lights) {
            if (le.type == 0) {
                uLights.ambientLights[0] += le.r * 0.35f * ambientLevel * lightTint[0];
                uLights.ambientLights[1] += le.g * 0.35f * ambientLevel * lightTint[1];
                uLights.ambientLights[2] += le.b * 0.35f * ambientLevel * lightTint[2];
                continue;
            }
            if (outLightIdx >= 8) break;
            nova_fx::element3d::UboLight& ul = uLights.lights[outLightIdx];
            const nova_fx::element3d::Vec3 rPos = nova_fx::element3d::Mat4TransformPoint(lightRot, {le.pos[0], -le.pos[1], le.pos[2]});
            const float dirZ = (le.type == 1 && le.pos[2] < 0.0f && le.dir[2] > 0.0f) ? -le.dir[2] : le.dir[2];
            const nova_fx::element3d::Vec3 rDirTravel = nova_fx::element3d::Vec3Normalize(
                nova_fx::element3d::Mat4TransformDir(lightRot, {le.dir[0], le.dir[1], dirZ}),
                {0.48f, -0.72f, -0.50f});
            // fisico.frag / standard.frag expect direction pointing TOWARD directional lights
            const nova_fx::element3d::Vec3 toLightDir = nova_fx::element3d::Vec3Scale(rDirTravel, -1.0f);
            nova_fx::element3d::Vec3 pDir = nova_fx::element3d::Vec3Normalize(rPos, toLightDir);
            if (le.type != 1 && std::fabs(pDir.z) > 0.45f) {
                pDir = nova_fx::element3d::Vec3Normalize({pDir.x >= 0.0f ? 0.68f : -0.68f, pDir.y >= 0.0f ? 0.66f : -0.60f, 0.28f});
            }
            const bool isLighting2BlueAccent = (lightingIdx == 2 && le.type == 2 && le.b > le.r * 2.0f);
            if (lightingIdx == 2 && le.type == 2) {
                if (isLighting2BlueAccent) {
                    const nova_fx::element3d::Vec3 accentDir = nova_fx::element3d::Mat4TransformDir(lightRot, {-0.76f, -0.62f, 0.19f});
                    pDir = nova_fx::element3d::Vec3Normalize(accentDir, pDir);
                } else {
                    const float xyLenSq = pDir.x * pDir.x + pDir.y * pDir.y;
                    if (xyLenSq > 1e-4f && (pDir.z < 0.14f || pDir.z > 0.20f)) {
                        const float xyScale = std::sqrt((1.0f - 0.17f * 0.17f) / xyLenSq);
                        pDir = nova_fx::element3d::Vec3Normalize({pDir.x * xyScale, pDir.y * xyScale, 0.17f}, pDir);
                    }
                }
            }
            // Place lights at distant studio radius (42 units) so point lights create crisp bevel glints, never center blobs
            const nova_fx::element3d::Vec3 pScaled = nova_fx::element3d::Vec3Scale(pDir, 42.0f);
            ul.position[0] = pScaled.x;
            ul.position[1] = pScaled.y;
            ul.position[2] = pScaled.z;
            ul.position[3] = 1.0f;
            if (le.type == 1) {
                ul.direction[0] = toLightDir.x;
                ul.direction[1] = toLightDir.y;
                ul.direction[2] = toLightDir.z;
            } else {
                ul.direction[0] = rDirTravel.x;
                ul.direction[1] = rDirTravel.y;
                ul.direction[2] = rDirTravel.z;
            }
            ul.direction[3] = 0.0f;
            const float blueAccentScale = isLighting2BlueAccent ? 0.40f : 1.0f;
            ul.diffuse[0] = le.r * blueAccentScale * lightBright * lightTint[0];
            ul.diffuse[1] = le.g * blueAccentScale * lightBright * lightTint[1];
            ul.diffuse[2] = le.b * blueAccentScale * lightBright * lightTint[2];
            ul.diffuse[3] = 1.0f;
            if (isLighting2BlueAccent) {
                const float accentPeak = std::max(ul.diffuse[0], std::max(ul.diffuse[1], ul.diffuse[2]));
                ul.diffuse[0] = ul.diffuse[0] * 0.55f + accentPeak * 0.75f * 0.45f;
                ul.diffuse[1] = ul.diffuse[1] * 0.55f + accentPeak * 0.84f * 0.45f;
                ul.diffuse[2] = ul.diffuse[2] * 0.55f + accentPeak * 1.00f * 0.45f;
            } else if (metallic > 0.5f && ul.diffuse[2] > ul.diffuse[0] * 1.2f) {
                const float lum = 0.2126f * ul.diffuse[0] + 0.7152f * ul.diffuse[1] + 0.0722f * ul.diffuse[2];
                ul.diffuse[0] = ul.diffuse[0] * 0.65f + lum * 0.35f;
                ul.diffuse[1] = ul.diffuse[1] * 0.65f + lum * 0.35f;
                ul.diffuse[2] = ul.diffuse[2] * 0.65f + lum * 0.35f;
            }
            // Exact shader light type mapping: 1=directional, 2=point, 3=spot (matches luzes.bin & fisico.frag)
            ul.type = nova_fx::element3d::ClampI(le.type, 1, 3);
            ul.cosCone = std::cos(nova_fx::element3d::ClampF(le.coneAngleDeg, 5.0f, 170.0f) * 0.5f * nova_fx::element3d::kDegToRad);
            ul.feather = 0.25f;
            ul.falloff = 0.0f;
            // Only directional/spot lights have a 2D shadow map; point lights must NOT sample iblCubeTex as shadow depth
            const bool canShadow = (ul.type == 1 || ul.type == 3);
            ul.shadowId = (canShadow && outLightIdx == 0) ? 0 : -1;
            ul.darkness = 0.55f;
            ul.shadowBias = 0.006f;
            if (outLightIdx == 0) {
                keyDir = (le.type == 1) ? toLightDir : nova_fx::element3d::Vec3Normalize(pScaled, keyDir);
            }
            ++outLightIdx;
        }
    }
    if (outLightIdx == 0) {
        nova_fx::element3d::UboLight& ul = uLights.lights[0];
        const nova_fx::element3d::Vec3 d = nova_fx::element3d::Vec3Normalize(
            nova_fx::element3d::Mat4TransformDir(lightRot, {-0.52f, 0.72f, 0.45f}), {0.0f, 0.7f, 0.7f});
        ul.position[0] = d.x * 42.0f; ul.position[1] = d.y * 42.0f; ul.position[2] = d.z * 42.0f; ul.position[3] = 1.0f;
        ul.direction[0] = d.x; ul.direction[1] = d.y; ul.direction[2] = d.z; ul.direction[3] = 0.0f;
        ul.diffuse[0] = 0.94f * lightBright * lightTint[0];
        ul.diffuse[1] = 0.94f * lightBright * lightTint[1];
        ul.diffuse[2] = 0.94f * lightBright * lightTint[2];
        ul.diffuse[3] = 1.0f;
        ul.type = 1; // directional
        ul.shadowId = 0;
        ul.darkness = 0.55f;
        ul.shadowBias = 0.006f;
        keyDir = d;
        outLightIdx = 1;
    }
    if (outLightIdx == 1) {
        // Grazing neutral studio rim light so bevel edges catch crisp highlights without color cast
        nova_fx::element3d::UboLight& ul = uLights.lights[1];
        const nova_fx::element3d::Vec3 rimD = nova_fx::element3d::Vec3Normalize(
            nova_fx::element3d::Mat4TransformDir(lightRot, {0.78f, -0.56f, 0.22f}), {0.78f, -0.56f, 0.22f});
        ul.position[0] = rimD.x * 42.0f; ul.position[1] = rimD.y * 42.0f; ul.position[2] = rimD.z * 42.0f; ul.position[3] = 1.0f;
        ul.direction[0] = rimD.x; ul.direction[1] = rimD.y; ul.direction[2] = rimD.z; ul.direction[3] = 0.0f;
        ul.diffuse[0] = 0.68f * lightBright * lightTint[0];
        ul.diffuse[1] = 0.68f * lightBright * lightTint[1];
        ul.diffuse[2] = 0.68f * lightBright * lightTint[2];
        ul.diffuse[3] = 1.0f;
        ul.type = 1;
        ul.shadowId = -1;
        ul.darkness = 0.0f;
        ul.shadowBias = 0.006f;
        outLightIdx = 2;
    }
    uLights.numLights = outLightIdx;
    if (metallic > 0.5f && uLights.ambientLights[2] > uLights.ambientLights[0] * 1.12f) {
        const float aLum = 0.2126f * uLights.ambientLights[0] + 0.7152f * uLights.ambientLights[1] + 0.0722f * uLights.ambientLights[2];
        const float aCap = std::min(aLum, 0.12f);
        uLights.ambientLights[0] = uLights.ambientLights[0] * 0.55f + aCap * 0.45f;
        uLights.ambientLights[1] = uLights.ambientLights[1] * 0.55f + aCap * 0.45f;
        uLights.ambientLights[2] = uLights.ambientLights[2] * 0.55f + aCap * 0.45f;
    }

    // Shadow matrices
    nova_fx::element3d::Mat4 shadowV{}, shadowP{}, shadowBiasMat{};
    const float boundR = std::sqrt(
        activeMesh.halfW * activeMesh.halfW +
        activeMesh.halfH * activeMesh.halfH +
        activeMesh.halfD * activeMesh.halfD) * std::max(0.5f, sTot * particleSize);
    const nova_fx::element3d::Vec3 shadowCenter{worldMat.m[12], worldMat.m[13], worldMat.m[14]};
    nova_fx::element3d::ComputeShadowMatrices(keyDir, boundR, shadowV, shadowP, shadowBiasMat, shadowCenter);
    std::memcpy(uLights.lights[0].shadowMatrix, shadowBiasMat.m, sizeof(shadowBiasMat.m));
    std::memcpy(uLights.lights[0].projectionMatrix, shadowP.m, sizeof(shadowP.m));

    GLint maxTexSize = 2048;
    GLint maxRboSize = 2048;
    GLint maxVpDims[2]{2048, 2048};
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &maxTexSize);
    glGetIntegerv(GL_MAX_RENDERBUFFER_SIZE, &maxRboSize);
    glGetIntegerv(GL_MAX_VIEWPORT_DIMS, maxVpDims);
    const int gpuMaxDim = std::max(1, std::min({
        static_cast<int>(maxTexSize),
        static_cast<int>(maxRboSize),
        static_cast<int>(maxVpDims[0]),
        static_cast<int>(maxVpDims[1])
    }));
    const int ssCapDim = std::min(gpuMaxDim, 2048);
    const int maxBaseDim = std::max(baseW, baseH);
    const int ssaoW = std::min(gpuMaxDim, std::max(1, baseW / 2));
    const int ssaoH = std::min(gpuMaxDim, std::max(1, baseH / 2));
    const bool hasSsao = EnsureElement3dNormalAndSsaoFbos(e, ssaoW, ssaoH);

    // Supersampled main FBO target (up to 2.0x capped at min(gpuMaxDim, 2048)) or fit to gpuMaxDim when Full exceeds GPU limits
    int renderW = baseW;
    int renderH = baseH;
    TexBuffer* ssBuf = nullptr;
    if (maxBaseDim > gpuMaxDim && e.pDownsample != 0u) {
        const float fitScale = static_cast<float>(gpuMaxDim) / static_cast<float>(maxBaseDim);
        const int candW = std::clamp(static_cast<int>(std::floor(static_cast<float>(baseW) * fitScale)), 1, gpuMaxDim);
        const int candH = std::clamp(static_cast<int>(std::floor(static_cast<float>(baseH) * fitScale)), 1, gpuMaxDim);
        ssBuf = AcquireBuffer(st, candW, candH, GL_LINEAR, GL_CLAMP_TO_EDGE, GL_RGBA8, false);
        if (ssBuf) {
            renderW = candW;
            renderH = candH;
        }
    } else if (maxBaseDim > 0 && ssCapDim > maxBaseDim && e.pDownsample != 0u) {
        const float ssScale = std::min(2.0f, static_cast<float>(ssCapDim) / static_cast<float>(maxBaseDim));
        if (ssScale > 1.05f) {
            const int candW = std::clamp(static_cast<int>(std::lround(static_cast<float>(baseW) * ssScale)), baseW, ssCapDim);
            const int candH = std::clamp(static_cast<int>(std::lround(static_cast<float>(baseH) * ssScale)), baseH, ssCapDim);
            ssBuf = AcquireBuffer(st, candW, candH, GL_LINEAR, GL_CLAMP_TO_EDGE, GL_RGBA8, false);
            if (ssBuf) {
                renderW = candW;
                renderH = candH;
            }
        }
    }

    // Upload Transform, Model, Material, Render, Lights UBOs
    nova_fx::element3d::UboTransformMatrices uXform{};
    std::memcpy(uXform.viewMatrix, viewMat.m, sizeof(viewMat.m));
    std::memcpy(uXform.projectionMatrix, projMat.m, sizeof(projMat.m));
    uXform.eyePosition[0] = eyePos.x; uXform.eyePosition[1] = eyePos.y; uXform.eyePosition[2] = eyePos.z;
    uXform.viewportScale[0] = static_cast<float>(ssaoW) / static_cast<float>(renderW);
    uXform.viewportScale[1] = static_cast<float>(ssaoH) / static_cast<float>(renderH);
    uXform.viewportOffset[0] = 0.0f; uXform.viewportOffset[1] = 0.0f;
    glBindBuffer(GL_UNIFORM_BUFFER, e.uboTransform);
    glBufferSubData(GL_UNIFORM_BUFFER, 0, sizeof(uXform), &uXform);

    nova_fx::element3d::UboModelProperties uModel{};
    uModel.modelFlip[0] = 1.0f; uModel.modelFlip[1] = 1.0f; uModel.modelFlip[2] = 1.0f; uModel.modelFlip[3] = 1.0f;
    uModel.uvRepeat[0] = 1.0f; uModel.uvRepeat[1] = 1.0f;
    uModel.uvOffset[0] = 0.0f; uModel.uvOffset[1] = 0.0f;
    uModel.normalInvert = 1.0f;
    uModel.flipNormal = 1.0f; // CRITICAL: 0.0 produces NaN normals in fisico.frag/standard.frag:394
    glBindBuffer(GL_UNIFORM_BUFFER, e.uboModel);
    glBufferSubData(GL_UNIFORM_BUFFER, 0, sizeof(uModel), &uModel);

    const bool useDiffuseMap = hasCustomDiff || !useVectorMesh;
    const bool usePhysical = (e.pFisico != 0);
    const float specShininess = usePhysical
        ? nova_fx::element3d::ClampF(1.0f - roughness, 0.0f, 1.0f)
        : nova_fx::element3d::ClampF(shininess * 0.5f, 0.05f, 1.0f);
    const float envMultScale = nova_fx::element3d::ClampF(0.85f + reflectivity * 0.35f, 0.75f, 1.45f);
    const float maxDiff = std::max({diffCol[0], diffCol[1], diffCol[2]});
    const bool diffNonBlack = (maxDiff > 0.02f);
    const float effMetallic = (!diffNonBlack && metallic < reflectivity)
        ? nova_fx::element3d::ClampF(reflectivity, 0.0f, 1.0f)
        : metallic;
    const float dielRefl = nova_fx::element3d::ClampF(0.16f * reflectivity, 0.0f, 1.0f);
    const float metalRefl = nova_fx::element3d::ClampF(reflectivity * 1.8f, 0.0f, 1.0f);
    const float reflAmt = nova_fx::element3d::ClampF(
        dielRefl * (1.0f - effMetallic) + metalRefl * effMetallic, 0.0f, 1.0f);

    nova_fx::element3d::UboMaterialProperties uMat{};
    std::memcpy(uMat.diffuseColor, diffCol, sizeof(diffCol));
    std::memcpy(uMat.specularColor, specCol, sizeof(specCol));
    uMat.emissiveColor[0] = diffCol[0]; uMat.emissiveColor[1] = diffCol[1]; uMat.emissiveColor[2] = diffCol[2]; uMat.emissiveColor[3] = 1.0f;
    // Match Nova v0.1130.0 material.reflectColor: colored specular drives black-diffuse chrome directly,
    // white/gray specular scales with diffuseColor for colored metals without double-darkening.
    const float specMin = std::min({specCol[0], specCol[1], specCol[2]});
    const float specMax = std::max({specCol[0], specCol[1], specCol[2]});
    const bool specNonWhite = (specMin < 0.98f);
    const bool specNearNeutral = ((specMax - specMin) < 0.08f);
    for (int ci = 0; ci < 3; ++ci) {
        if (specNonWhite) {
            uMat.reflectColor[ci] = (specNearNeutral && diffNonBlack)
                ? (specCol[ci] * ((1.0f - effMetallic) + diffCol[ci] * effMetallic))
                : specCol[ci];
        } else if (diffNonBlack) {
            uMat.reflectColor[ci] = (1.0f - effMetallic) + diffCol[ci] * effMetallic;
        } else {
            uMat.reflectColor[ci] = specCol[ci];
        }
    }
    uMat.reflectColor[3] = 1.0f;
    uMat.refractColor[0] = 1.0f; uMat.refractColor[1] = 1.0f; uMat.refractColor[2] = 1.0f; uMat.refractColor[3] = 1.0f;
    uMat.diffuseAmount = 1.0f;
    uMat.ambientAmount = 1.0f;
    uMat.specularAmount = nova_fx::element3d::ClampF(specular, 0.0f, 5.0f);
    uMat.emissiveAmount = hasCustomEmis ? std::max(illumination, 1.0f) : illumination;
    uMat.specularShininess = specShininess;
    uMat.specularSize = roughness;
    // Note: render.environmentExposure is already applied inside fisico.frag:get_ibl_texture_color()
    uMat.environmentMultiplier = hasEnv ? envMultScale : 0.0f;
    uMat.environmentDirection = 1.0f;
    uMat.opacity = 1.0f;
    uMat.twoSided = 1.0f;
    uMat.reflectAmount = reflAmt;
    const float bevelMax = std::max({bevelCol[0], bevelCol[1], bevelCol[2]});
    if (bevelCol[3] > 0.01f && bevelMax > 0.05f) {
        const float bw = bevelCol[3] * 0.25f;
        for (int ci = 0; ci < 3; ++ci) {
            uMat.specularColor[ci] = uMat.specularColor[ci] * (1.0f - bw) + bevelCol[ci] * bw;
        }
    }
    uMat.reflectSpecularInfluence = 1.0f;
    uMat.ambientOcclusionAmount = 0.65f;
    uMat.alphaThreshold = useDiffuseMap ? 0.05f : 0.01f;
    uMat.receiveShadow = 1;
    uMat.ignoreIbl = hasEnv ? 0 : 1;
    uMat.energyConservation = 1;
    uMat.normal.simple = 1;
    uMat.normal.swapXY = 0;
    uMat.normal.invert[0] = 1.0f;
    uMat.normal.invert[1] = 1.0f;
    nova_fx::element3d::InitDefaultChannel(uMat.diffuseChannel, useDiffuseMap ? 1.0f : 0.0f);
    nova_fx::element3d::InitDefaultChannel(uMat.specularChannel, hasCustomSpec ? 1.0f : 0.0f);
    nova_fx::element3d::InitDefaultChannel(uMat.occlusionChannel, 0.0f);
    nova_fx::element3d::InitDefaultChannel(uMat.emissiveChannel, hasCustomEmis ? 1.0f : 0.0f);
    nova_fx::element3d::InitDefaultChannel(uMat.normalChannel, hasCustomNorm ? 1.0f : 0.0f);
    nova_fx::element3d::InitDefaultChannel(uMat.environmentChannel, 1.0f);
    nova_fx::element3d::InitDefaultChannel(uMat.reflectChannel, hasCustomRefl ? 1.0f : 0.0f);
    glBindBuffer(GL_UNIFORM_BUFFER, e.uboMaterial);
    glBufferSubData(GL_UNIFORM_BUFFER, 0, sizeof(uMat), &uMat);

    // Precompute per-object matrices (or use fast single-draw when Multi-Object & AnimEngine are inactive)
    const int nObjs = static_cast<int>(activeMesh.objects.size());
    const bool usePerObjDraw = (nObjs >= 1) && nova_fx::element3d::IsSubObjectTransformActive(mo, ae, motion);
    nova_fx::element3d::Vec3 groupCenter{0.0f, 0.0f, 0.0f};
    if (usePerObjDraw) {
        for (int oi = 0; oi < nObjs; ++oi) {
            groupCenter = nova_fx::element3d::Vec3Add(groupCenter, activeMesh.objects[static_cast<size_t>(oi)].center);
        }
        groupCenter = nova_fx::element3d::Vec3Scale(groupCenter, 1.0f / static_cast<float>(nObjs));
    }
    std::vector<nova_fx::element3d::Mat4> objMats;
    std::vector<float> objAlphas;
    if (usePerObjDraw) {
        objMats.resize(static_cast<size_t>(nObjs));
        objAlphas.assign(static_cast<size_t>(nObjs), 1.0f);
        for (int oi = 0; oi < nObjs; ++oi) {
            float aScale = 1.0f;
            const nova_fx::element3d::Mat4 localM =
                nova_fx::element3d::ComputeSubObjectTransform(activeMesh.objects[static_cast<size_t>(oi)], nObjs, mo, ae, aScale, groupCenter, motion);
            objMats[static_cast<size_t>(oi)] = nova_fx::element3d::Mat4Mul(worldMat, localM);
            objAlphas[static_cast<size_t>(oi)] = aScale;
        }
    }

    auto uploadShaderState = [&](const nova_fx::element3d::Mat4& modelM,
                                 int objId,
                                 float alphaScale,
                                 bool useEnv,
                                 bool useAo,
                                 bool useShadows) {
        nova_fx::element3d::UboShaderState uState{};
        uState.renderState.globalEnvironment = useEnv ? 1 : 0;
        uState.renderState.ambientOcclusion = useAo ? 1 : 0;
        uState.renderState.shadowMaps = useShadows ? 1 : 0;
        uState.frameBufferSize[0] = static_cast<float>(renderW);
        uState.frameBufferSize[1] = static_cast<float>(renderH);
        uState.objectId = objId;
        uState.modelColor[0] = 1.0f;
        uState.modelColor[1] = 1.0f;
        uState.modelColor[2] = 1.0f;
        uState.modelColor[3] = alphaScale;
        std::memcpy(uState.modelMatrix, modelM.m, sizeof(modelM.m));
        std::memcpy(uState.baseModelMatrix, worldMat.m, sizeof(worldMat.m));
        const nova_fx::element3d::Mat4 nMat = nova_fx::element3d::Mat4NormalMatrix(modelM);
        std::memcpy(uState.normalMatrix, nMat.m, sizeof(nMat.m));
        const nova_fx::element3d::Mat4 id = nova_fx::element3d::Mat4Identity();
        std::memcpy(uState.dynamicPlaneMatrix, id.m, sizeof(id.m));
        glBindBuffer(GL_UNIFORM_BUFFER, e.uboShaderState);
        glBufferSubData(GL_UNIFORM_BUFFER, 0, sizeof(uState), &uState);
    };

    glBindBuffer(GL_UNIFORM_BUFFER, e.uboLights);
    glBufferSubData(GL_UNIFORM_BUFFER, 0, sizeof(uLights), &uLights);

    glBindBufferBase(GL_UNIFORM_BUFFER, 0, e.uboShaderState);
    glBindBufferBase(GL_UNIFORM_BUFFER, 1, e.uboTransform);
    glBindBufferBase(GL_UNIFORM_BUFFER, 2, e.uboModel);
    glBindBufferBase(GL_UNIFORM_BUFFER, 3, e.uboMaterial);
    glBindBufferBase(GL_UNIFORM_BUFFER, 4, e.uboRender);
    glBindBufferBase(GL_UNIFORM_BUFFER, 5, e.uboLights);

    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_STENCIL_TEST);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glDepthMask(GL_TRUE);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    glFrontFace(GL_CCW);
    glDisable(GL_BLEND);

    // 1) Shadow map pass (sombra.vert + sombra.frag) — only for directional/spot key light
    const bool hasShadow = (uLights.lights[0].shadowId == 0) && EnsureElement3dShadowFbo(e);
    if (hasShadow) {
        constexpr int kSz = nova_fx::element3d::kShadowMapSize;
        glBindFramebuffer(GL_FRAMEBUFFER, e.shadowFbo);
        glViewport(0, 0, kSz, kSz);
        glClearColor(1.0f, 1.0f, 1.0f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glEnable(GL_POLYGON_OFFSET_FILL);
        glPolygonOffset(1.5f, 2.0f);
        glUseProgram(e.pSombra);
        const GLint locSV = glGetUniformLocation(e.pSombra, "shadowV");
        const GLint locSP = glGetUniformLocation(e.pSombra, "shadowP");
        if (locSV >= 0) glUniformMatrix4fv(locSV, 1, GL_FALSE, shadowV.m);
        if (locSP >= 0) glUniformMatrix4fv(locSP, 1, GL_FALSE, shadowP.m);
        BindElement3dMeshAttribs(e.pSombra, e.shadowVao, activeVbo, activeStride, &e.shadowVaoCache);
        if (usePerObjDraw) {
            for (int oi = 0; oi < nObjs; ++oi) {
                if (objAlphas[static_cast<size_t>(oi)] <= 0.001f) continue;
                uploadShaderState(objMats[static_cast<size_t>(oi)], oi, objAlphas[static_cast<size_t>(oi)], false, false, false);
                glDrawArrays(GL_TRIANGLES, activeMesh.objects[static_cast<size_t>(oi)].firstVertex, activeMesh.objects[static_cast<size_t>(oi)].vertexCount);
            }
        } else {
            uploadShaderState(worldMat, 0, 1.0f, false, false, false);
            glDrawArrays(GL_TRIANGLES, 0, vertCount);
        }
        glDisable(GL_POLYGON_OFFSET_FILL);
    }

    // 2) Half-res Normal + inverse-depth G-buffer & 3) Half-res SSAO + bilateral H/V blur
    if (hasSsao) {
        glBindFramebuffer(GL_FRAMEBUFFER, e.normalFbo);
        glViewport(0, 0, ssaoW, ssaoH);
        glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glUseProgram(e.pNormalPass);
        BindElement3dMeshAttribs(e.pNormalPass, e.normalVao, activeVbo, activeStride, &e.normalVaoCache);
        if (usePerObjDraw) {
            for (int oi = 0; oi < nObjs; ++oi) {
                if (objAlphas[static_cast<size_t>(oi)] <= 0.001f) continue;
                uploadShaderState(objMats[static_cast<size_t>(oi)], oi, objAlphas[static_cast<size_t>(oi)], false, false, false);
                glDrawArrays(GL_TRIANGLES, activeMesh.objects[static_cast<size_t>(oi)].firstVertex, activeMesh.objects[static_cast<size_t>(oi)].vertexCount);
            }
        } else {
            uploadShaderState(worldMat, 0, 1.0f, false, false, false);
            glDrawArrays(GL_TRIANGLES, 0, vertCount);
        }

        const nova_fx::element3d::Mat4 invProj = nova_fx::element3d::Mat4Inverse(projMat);
        const nova_fx::element3d::Mat4 invView = nova_fx::element3d::Mat4Inverse(viewMat);
        glDisable(GL_DEPTH_TEST);

        glBindFramebuffer(GL_FRAMEBUFFER, e.ssaoFbo);
        glViewport(0, 0, ssaoW, ssaoH);
        glUseProgram(e.pSsao);
        BindTexUnit2D(0, e.normalTex);
        SetUniform1i(e.pSsao, "normalTexture", 0);
        SetUniform2f(e.pSsao, "screenSize", static_cast<float>(ssaoW), static_cast<float>(ssaoH));
        SetUniform1i(e.pSsao, "aoSamples", 4);
        SetUniform1f(e.pSsao, "aoIntensity", 1.0f);
        SetUniform1f(e.pSsao, "aoRadius", 25.0f);
        SetUniform1f(e.pSsao, "aoGamma", 1.0f);
        SetUniform1f(e.pSsao, "aoBias", 0.08f);
        SetUniform1f(e.pSsao, "depthInfluence", 1.0f);
        SetUniform1f(e.pSsao, "aoFalloffExponent", 1.0f);
        SetUniform1f(e.pSsao, "aoContactEnhancement", 0.01f);
        if (const GLint loc = glGetUniformLocation(e.pSsao, "invProjectionMatrix"); loc >= 0) glUniformMatrix4fv(loc, 1, GL_FALSE, invProj.m);
        if (const GLint loc = glGetUniformLocation(e.pSsao, "invModelviewMatrix"); loc >= 0) glUniformMatrix4fv(loc, 1, GL_FALSE, invView.m);
        if (const GLint loc = glGetUniformLocation(e.pSsao, "viewMatrix"); loc >= 0) glUniformMatrix4fv(loc, 1, GL_FALSE, viewMat.m);
        DrawElement3dFullscreenQuad(e.pSsao, e.quadVao, e.quadVbo);

        // Bilateral blur H
        glBindFramebuffer(GL_FRAMEBUFFER, e.ssaoBlurHFbo);
        glUseProgram(e.pSsaoBlur);
        BindTexUnit2D(0, e.ssaoTex);
        SetUniform1i(e.pSsaoBlur, "blurTexture", 0);
        BindTexUnit2D(1, e.normalTex);
        SetUniform1i(e.pSsaoBlur, "normalTexture", 1);
        SetUniform2f(e.pSsaoBlur, "blurDirection", 1.0f / static_cast<float>(ssaoW), 0.0f);
        SetUniform2f(e.pSsaoBlur, "texelSize", 1.0f / static_cast<float>(ssaoW), 1.0f / static_cast<float>(ssaoH));
        SetUniform1i(e.pSsaoBlur, "samples", 3);
        SetUniform1f(e.pSsaoBlur, "depthThreshold", 0.25f);
        SetUniform1f(e.pSsaoBlur, "normalThreshold", 0.25f);
        SetUniform1f(e.pSsaoBlur, "darken", 0.2f);
        DrawElement3dFullscreenQuad(e.pSsaoBlur, e.quadVao, e.quadVbo);

        // Bilateral blur V
        glBindFramebuffer(GL_FRAMEBUFFER, e.ssaoBlurVFbo);
        BindTexUnit2D(0, e.ssaoBlurHTex);
        SetUniform2f(e.pSsaoBlur, "blurDirection", 0.0f, 1.0f / static_cast<float>(ssaoH));
        DrawElement3dFullscreenQuad(e.pSsaoBlur, e.quadVao, e.quadVbo);
    }

    // Upload RenderProperties UBO (explicitly initialize every mixer & output field)
    nova_fx::element3d::UboRenderProperties uRender{};
    uRender.fog.color[0] = 0.0f; uRender.fog.color[1] = 0.0f; uRender.fog.color[2] = 0.0f; uRender.fog.color[3] = 0.0f;
    uRender.fog.start = 10000.0f;
    uRender.fog.invDistance = 0.0f;
    uRender.fog.falloff = 1.0f;
    uRender.shadow.enabled = hasShadow ? 1 : 0;
    uRender.shadow.rayTraced = 0;
    uRender.shadow.bias = 0.006f;
    uRender.shadow.penumbraDepth = 1.0f;
    uRender.shadow.softSamples = 2.0f;
    uRender.shadow.softRadius = std::max(0.015f, boundR * 0.025f);
    uRender.shadow.gamma = 1.0f;
    uRender.shadow.smoothSample = 1;
    uRender.shadow.invMapSize[0] = 1.0f / static_cast<float>(nova_fx::element3d::kShadowMapSize);
    uRender.shadow.invMapSize[1] = 1.0f / static_cast<float>(nova_fx::element3d::kShadowMapSize);
    uRender.shadow.softBlurDepthBias = 0.01f;
    uRender.ao.enabled = hasSsao ? 1 : 0;
    uRender.ao.colorMode = 1.0f;
    uRender.ao.color[0] = 0.0f; uRender.ao.color[1] = 0.0f; uRender.ao.color[2] = 0.0f; uRender.ao.color[3] = 1.0f;
    uRender.mixer.ambient = 1.0f;
    uRender.mixer.diffuse = 1.0f;
    uRender.mixer.specular = 1.0f;
    uRender.mixer.reflect = 1.0f;
    uRender.mixer.refract = 1.0f;
    uRender.mixer.emissive = 1.0f;
    uRender.mixer.subSurface = 1.0f;
    uRender.mixer.shadows = 1.0f;
    nova_fx::element3d::InitDefaultChannel(uRender.environmentChannel, 1.0f);
    uRender.environmentChannel.uvOffset[0] = motion.elapsedSec * 0.012f;
    uRender.environmentChannel.uvOffset[1] = std::sin(motion.elapsedSec * 0.65f) * 0.014f;
    const nova_fx::element3d::Mat4 envRotMat = nova_fx::element3d::Mat4RotateY(envRotRad);
    std::memcpy(uRender.environmentMatrix, envRotMat.m, sizeof(envRotMat.m));
    std::memcpy(uRender.environmentTint, envTint, sizeof(envTint));
    uRender.environmentExposure = envExposure;
    uRender.environmentGamma = 1.0f;
    uRender.gamma = gamma;
    uRender.outputProperties.depthMin = 0.0f;
    uRender.outputProperties.depthInvRange = 0.001f;
    uRender.outputProperties.depthClamp = 1.0f;
    uRender.outputProperties.specularCompression = 0.25f;
    uRender.outputProperties.wireframeOnly = 0.0f;
    const nova_fx::element3d::Mat4 idMat = nova_fx::element3d::Mat4Identity();
    std::memcpy(uRender.outputProperties.dofViewMatrix, idMat.m, sizeof(idMat.m));
    std::memcpy(uRender.outputProperties.dofProjectionMatrix, idMat.m, sizeof(idMat.m));
    glBindBuffer(GL_UNIFORM_BUFFER, e.uboRender);
    glBufferSubData(GL_UNIFORM_BUFFER, 0, sizeof(uRender), &uRender);

    // 4) Main PBR (fisico) or Standard pass into supersampled ssBuf (or rawOutBuf fallback) with depth RBO
    TexBuffer* mainTargetBuf = ssBuf ? ssBuf : rawOutBuf;
    if (!EnsureElement3dMainFbo(e, renderW, renderH, mainTargetBuf->tex)) {
        if (ssBuf) {
            ReleasePoolBuffer(ssBuf);
            ssBuf = nullptr;
            e.mainW = 0;
            e.mainH = 0;
            e.mainLastColorTex = 0;
            e.mainLastCheckedOk = false;
            renderW = baseW;
            renderH = baseH;
            uXform.viewportScale[0] = static_cast<float>(ssaoW) / static_cast<float>(renderW);
            uXform.viewportScale[1] = static_cast<float>(ssaoH) / static_cast<float>(renderH);
            glBindBuffer(GL_UNIFORM_BUFFER, e.uboTransform);
            glBufferSubData(GL_UNIFORM_BUFFER, 0, sizeof(uXform), &uXform);
            mainTargetBuf = rawOutBuf;
            if (!EnsureElement3dMainFbo(e, renderW, renderH, mainTargetBuf->tex)) {
                ReleasePoolBuffer(rawOutBuf);
                return nullptr;
            }
        } else {
            ReleasePoolBuffer(rawOutBuf);
            return nullptr;
        }
    }
    GLuint mainProg = usePhysical ? e.pFisico : e.pStandard;
    glBindFramebuffer(GL_FRAMEBUFFER, e.mainMsaaOk ? e.mainMsaaFbo : e.mainFbo);

    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_STENCIL_TEST);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glViewport(0, 0, renderW, renderH);
    glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glDepthMask(GL_TRUE);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    glFrontFace(GL_CCW);
    glDisable(GL_BLEND);

    glUseProgram(mainProg);
    const GLuint boundDiffTex = hasCustomDiff ? customDiffTex : (useVectorMesh ? e.whiteTex : chainInBuf->tex);
    BindTexUnit2D(0, boundDiffTex);
    SetUniform1i(mainProg, "diffuseSampler", 0);
    BindTexUnit2D(1, hasCustomSpec ? customSpecTex : e.whiteTex);
    SetUniform1i(mainProg, "specularSampler", 1);
    BindTexUnit2D(2, hasCustomNorm ? customNormTex : e.flatNormalTex);
    SetUniform1i(mainProg, "normalSampler", 2);
    BindTexUnit2D(3, hasSsao ? e.ssaoBlurVTex : e.zeroAoTex);
    SetUniform1i(mainProg, "ambientOcclusionSampler", 3);
    BindTexUnit2D(6, hasCustomRefl ? customReflTex : e.whiteTex);
    SetUniform1i(mainProg, "reflectSampler", 6);
    BindTexUnit2D(7, hasCustomEmis ? customEmisTex : e.whiteTex);
    SetUniform1i(mainProg, "emissiveSampler", 7);
    glActiveTexture(GL_TEXTURE8);
    glBindTexture(GL_TEXTURE_2D, e.iblEnvTex ? e.iblEnvTex : (hasCustomEnv ? customEnvTex : e.blackTex));
    SetUniform1i(mainProg, "environmentSampler", 8);
    SetUniform1i(mainProg, "dynamicReflectSampler", 8);
    BindTexUnit2D(9, e.whiteTex);
    SetUniform1i(mainProg, "occlusionSampler", 9);

    glActiveTexture(GL_TEXTURE4);
    glBindTexture(GL_TEXTURE_2D_ARRAY, hasShadow ? e.shadowTexArray : e.shadowFallbackTex);
    SetUniform1i(mainProg, "shadowMapSampler", 4);
    SetUniform1i(mainProg, "shadowRaySampler", 4);

    glActiveTexture(GL_TEXTURE5);
    glBindTexture(GL_TEXTURE_CUBE_MAP, (hasIbl && e.iblCubeTex) ? e.iblCubeTex : e.blackCubeTex);
    SetUniform1i(mainProg, "iblSampler", 5);
    SetUniform1i(mainProg, "dynamicReflectCubeSampler", 5);
    SetUniform1i(mainProg, "shadowCubemapSampler", 5);

    SetUniform4f(mainProg, "saidaBgColor", 0.0f, 0.0f, 0.0f, 0.0f);
    SetUniform1i(mainProg, "saidaGammaCorrect", (std::fabs(gamma - 2.2f) > 0.01f) ? 1 : 0);
    SetUniform1f(mainProg, "saidaGamma", 2.2f / std::max(0.1f, gamma));
    SetUniform1f(mainProg, "saidaHighlightCompression", 0.0f);
    SetUniform1i(mainProg, "uHasCustomEnv", hasCustomEnv ? 1 : 0);
    SetUniform1i(mainProg, "uStudioProcedural", hasCustomEnv ? 0 : 1);
    SetUniform1i(mainProg, "uStudioPreset", envPreset);
    SetUniform1f(mainProg, "uMaterialMetallic", effMetallic);
    SetUniform1f(mainProg, "uMaterialRoughness", roughness);

    BindElement3dMeshAttribs(mainProg, e.renderVao, activeVbo, activeStride, &e.renderVaoCache);
    if (usePerObjDraw) {
        for (int oi = 0; oi < nObjs; ++oi) {
            if (objAlphas[static_cast<size_t>(oi)] <= 0.001f) continue;
            uploadShaderState(objMats[static_cast<size_t>(oi)], oi, objAlphas[static_cast<size_t>(oi)], hasEnv, hasSsao, hasShadow);
            glDrawArrays(GL_TRIANGLES, activeMesh.objects[static_cast<size_t>(oi)].firstVertex, activeMesh.objects[static_cast<size_t>(oi)].vertexCount);
        }
    } else {
        uploadShaderState(worldMat, 0, 1.0f, hasEnv, hasSsao, hasShadow);
        glDrawArrays(GL_TRIANGLES, 0, vertCount);
    }

    UnbindTexUnits(9);

    if (e.mainMsaaOk) {
        glBindFramebuffer(GL_READ_FRAMEBUFFER, e.mainMsaaFbo);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, e.mainFbo);
        glBlitFramebuffer(0, 0, renderW, renderH, 0, 0, renderW, renderH, GL_COLOR_BUFFER_BIT, GL_NEAREST);
#if defined(GL_ES_VERSION_3_0)
        glBindFramebuffer(GL_FRAMEBUFFER, e.mainMsaaFbo);
        const GLenum inv[2] = {GL_COLOR_ATTACHMENT0, GL_DEPTH_ATTACHMENT};
        glInvalidateFramebuffer(GL_FRAMEBUFFER, 2, inv);
#endif
        glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
    }

    if (ssBuf) {
        glDisable(GL_SCISSOR_TEST);
        glDisable(GL_STENCIL_TEST);
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        glDisable(GL_DEPTH_TEST);
        glDepthMask(GL_FALSE);
        glDisable(GL_CULL_FACE);
        glDisable(GL_BLEND);
        glUseProgram(e.pDownsample);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, ssBuf->tex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        ssBuf->filter = GL_LINEAR;
        SetUniform1i(e.pDownsample, "uSrc", 0);
        SetUniform2f(e.pDownsample, "uTexelSize", 1.0f / static_cast<float>(renderW), 1.0f / static_cast<float>(renderH));
        const GLenum rawAtt0 = GL_COLOR_ATTACHMENT0;
        glBindFramebuffer(GL_FRAMEBUFFER, rawOutBuf->fbo);
        glDrawBuffers(1, &rawAtt0);
        DrawFullscreen(rawOutBuf->fbo, baseW, baseH, st.vao);
        UnbindTexUnits(1);
        ReleasePoolBuffer(ssBuf);
        ssBuf = nullptr;
    }

    // 5) Ultra-tight specular-only bloom (disabled by default; activates only when user boosts bloom > 0.16)
    if (bloomAmt > 0.005f && e.pBloomExtract && e.pBloomBlur && e.pBloomComp) {
        const int bw = std::max(1, baseW / 2);
        const int bh = std::max(1, baseH / 2);
        TexBuffer* bloomA = AcquireBuffer(st, bw, bh, GL_LINEAR, GL_CLAMP_TO_EDGE, GL_RGBA8, false);
        TexBuffer* bloomB = AcquireBuffer(st, bw, bh, GL_LINEAR, GL_CLAMP_TO_EDGE, GL_RGBA8, false);
        TexBuffer* bloomOut = AcquireBuffer(st, baseW, baseH, GL_LINEAR, GL_CLAMP_TO_EDGE, GL_RGBA8, false);
        if (bloomA && bloomB && bloomOut) {
            glDisable(GL_DEPTH_TEST);
            glDepthMask(GL_FALSE);
            glDisable(GL_CULL_FACE);
            glDisable(GL_BLEND);

            const float tintR = 0.98f;
            const float tintG = 0.99f;
            const float tintB = 1.00f;

            glUseProgram(e.pBloomExtract);
            BindTexUnit2D(0, rawOutBuf->tex);
            SetUniform1i(e.pBloomExtract, "uSrc", 0);
            SetUniform1f(e.pBloomExtract, "uThresh", 1.25f);
            SetUniform1f(e.pBloomExtract, "uKnee", 0.05f);
            SetUniform3f(e.pBloomExtract, "uTint", tintR, tintG, tintB);
            DrawFullscreen(bloomA->fbo, bw, bh, st.vao);

            const float stepX = 0.18f / static_cast<float>(bw);
            const float stepY = 0.18f / static_cast<float>(bh);
            glUseProgram(e.pBloomBlur);
            SetUniform1i(e.pBloomBlur, "uTex", 0);
            BindTexUnit2D(0, bloomA->tex);
            SetUniform2f(e.pBloomBlur, "uStep", stepX, 0.0f);
            DrawFullscreen(bloomB->fbo, bw, bh, st.vao);

            BindTexUnit2D(0, bloomB->tex);
            SetUniform2f(e.pBloomBlur, "uStep", 0.0f, stepY);
            DrawFullscreen(bloomA->fbo, bw, bh, st.vao);

            glUseProgram(e.pBloomComp);
            BindTexUnit2D(0, rawOutBuf->tex);
            SetUniform1i(e.pBloomComp, "uBase", 0);
            BindTexUnit2D(1, bloomA->tex);
            SetUniform1i(e.pBloomComp, "uBloom", 1);
            SetUniform1f(e.pBloomComp, "uStrength", std::min(bloomAmt, 1.0f) * 0.06f);
            DrawFullscreen(bloomOut->fbo, baseW, baseH, st.vao);

            UnbindTexUnits(2);
            ReleasePoolBuffer(bloomA);
            ReleasePoolBuffer(bloomB);
            ReleasePoolBuffer(rawOutBuf);
            return bloomOut;
        }
        ReleasePoolBuffer(bloomA);
        ReleasePoolBuffer(bloomB);
        ReleasePoolBuffer(bloomOut);
    }

    return rawOutBuf;
}

template <typename EvalFn>
TexBuffer* RunNovaPixelSort(
    GlRunnerState& st,
    TexBuffer* chainInBuf,
    int baseW,
    int baseH,
    int x0,
    int y0,
    int cw,
    int ch,
    const GlXmlFrameInfo& frame,
    EvalFn&& evalParam) {
    if (!chainInBuf || baseW <= 0 || baseH <= 0 || cw <= 0 || ch <= 0) return nullptr;
    TexBuffer* outBuf = AcquireBuffer(st, baseW, baseH, GL_LINEAR, GL_CLAMP_TO_EDGE, GL_RGBA8);
    if (!outBuf) return nullptr;

    nova_fx::pixelsort::Valores v{};
    v.mode = static_cast<int>(std::lround(evalParam("mode", 0, 0.0f)));
    v.sortAngle = evalParam("sortAngle", 0, 0.0f);
    v.centerX = evalParam("center", 0, 0.5f);
    v.centerY = evalParam("center", 1, 0.5f);
    v.startAngle = evalParam("startAngle", 0, 0.0f);
    v.degreesSorted = evalParam("degreesSorted", 0, 360.0f);
    v.innerRadius = evalParam("innerRadius", 0, 96.0f);
    v.rayLength = evalParam("rayLength", 0, 768.0f);
    v.varyRadius = evalParam("varyRadius", 0, 0.1f);
    v.circleCenterX = evalParam("circleCenter", 0, 0.5f);
    v.circleCenterY = evalParam("circleCenter", 1, 0.5f);
    v.circleStart = evalParam("circleStart", 0, 0.0f);
    v.circleDegrees = evalParam("circleDegrees", 0, 270.0f);
    v.varyStart = evalParam("varyStart", 0, 0.15f);
    v.circleInnerRadius = evalParam("circleInnerRadius", 0, 0.0f);
    v.thickness = evalParam("thickness", 0, 1056.0f);
    v.threshold = evalParam("threshold", 0, 0.3f);
    v.sortDirection = static_cast<int>(std::lround(evalParam("sortDirection", 0, 1.0f)));
    v.reverse = (evalParam("reverse", 0, 0.0f) > 0.5f);
    v.sortType = static_cast<int>(std::lround(evalParam("sortType", 0, 0.0f)));
    v.restart = evalParam("restart", 0, 100.0f);
    v.softenMask = evalParam("softenMask", 0, 24.0f);
    v.sortSeed = evalParam("sortSeed", 0, 0.273f);
    v.mixWithSource = evalParam("mixWithSource", 0, 0.0f);
    v.opacity = static_cast<int>(std::lround(evalParam("opacity", 0, 1.0f)));

    const float escala = (std::isfinite(frame.pixelScale) && frame.pixelScale > 0.0f)
        ? std::clamp(frame.pixelScale, 0.05f, 1.0f)
        : 1.0f;
    const auto reader = [](const std::string& relPath, std::string& outText) -> bool {
        return ReadAssetText(relPath, outText);
    };
    const bool ok = nova_fx::pixelsort::RunPixelSortPassChain(
        st.novafx.pixelsort,
        chainInBuf->tex,
        outBuf->fbo,
        baseW,
        baseH,
        x0,
        y0,
        cw,
        ch,
        true,
        escala,
        v,
        reader);
    if (!ok) {
        ReleasePoolBuffer(outBuf);
        return nullptr;
    }
    return outBuf;
}

TexBuffer* RunTileContinuationPrePass(
    GlRunnerState& st,
    TexBuffer* chainInBuf,
    int baseW,
    int baseH,
    float camX,
    float camY,
    const nova_fx::tilefx::TileState& tileState) {
    if (!chainInBuf || !tileState.active || baseW <= 0 || baseH <= 0) return nullptr;
    NovaFxState& nf = st.novafx;
    if (!nf.tileContinueAttempted) {
        nf.tileContinueAttempted = true;
        static const char* kTileContFrag = R"(#version 300 es
precision highp float;
precision highp int;
in vec2 acScreenNorm;
out vec4 fragColor;
uniform sampler2D uEntrada;
uniform vec2 acCamada;
uniform int   acMtAtivo;
uniform vec2  acMtCentro;
uniform vec2  acMtTam;
uniform vec2  acMtSaida;
uniform int   acMtEspelhar;
uniform float acMtFase;
uniform int   acMtFaseH;
bool acMtImpar(float k) { return mod(k, 2.0) == 1.0; }
float acMtNoLadrilho(float f, float k) { return (acMtEspelhar == 1 && acMtImpar(k)) ? 1.0 - f : f; }
float acMtDobrar(float x, float org, float t, float n, out float kDe, out float kPara) {
    float u = (x - org) / t;
    kDe = floor(u);
    float f = acMtNoLadrilho(u - kDe, kDe);
    float k0 = floor(-org / t);
    for (int i = 0; i < 3; i++) {
        float k = k0 + float(i);
        float y = org + (k + acMtNoLadrilho(f, k)) * t;
        if (y >= 0.0 && y < n) { kPara = k; return y; }
    }
    kPara = kDe;
    return clamp(x, 0.0, n - 0.5);
}
float acMtFaseDe(float k, float t) { return acMtImpar(k) ? acMtFase * t : 0.0; }
vec2 acMtPonto(vec2 p, vec2 T) {
    bool noBuffer = p.x >= 0.0 && p.y >= 0.0 && p.x < T.x && p.y < T.y;
    if (acMtAtivo != 1) return noBuffer ? p : vec2(-1.0);
    vec2 n = clamp(floor(max(acCamada, vec2(0.001)) * T + 0.5), vec2(1.0), T);
    vec2 inicio = floor((T - n) * 0.5);
    vec2 x = p - inicio;
    if (x.x >= 0.0 && x.y >= 0.0 && x.x < n.x && x.y < n.y) return p;
    if (any(greaterThan(abs(x / n - 0.5), acMtSaida * 0.5))) return vec2(-1.0);
    vec2 t = max(acMtTam * n, vec2(1e-3));
    vec2 org = acMtCentro * n - t * 0.5;
    vec2 y = x;
    float kDe = 0.0;
    float kPara = 0.0;
    if (acMtFaseH == 0) {
        if (x.x < 0.0 || x.x >= n.x) {
            y.x = acMtDobrar(x.x, org.x, t.x, n.x, kDe, kPara);
            y.y += acMtFaseDe(kPara, t.y) - acMtFaseDe(kDe, t.y);
        }
        if (y.y < 0.0 || y.y >= n.y) y.y = acMtDobrar(y.y, org.y, t.y, n.y, kDe, kPara);
    } else {
        if (x.y < 0.0 || x.y >= n.y) {
            y.y = acMtDobrar(x.y, org.y, t.y, n.y, kDe, kPara);
            y.x += acMtFaseDe(kPara, t.x) - acMtFaseDe(kDe, t.x);
        }
        if (y.x < 0.0 || y.x >= n.x) y.x = acMtDobrar(y.x, org.x, t.x, n.x, kDe, kPara);
    }
    return clamp(y + inicio, vec2(0.0), T - 0.001);
}
ivec2 acContinuarLadrilho(ivec2 c, ivec2 tam) {
    vec2 y = acMtPonto(vec2(c) + 0.5, vec2(tam));
    return y.x < 0.0 ? ivec2(-1) : ivec2(floor(y));
}
void main() {
    ivec2 tam = textureSize(uEntrada, 0);
    ivec2 c = acContinuarLadrilho(ivec2(gl_FragCoord.xy), tam);
    fragColor = c.x < 0 ? vec4(0.0) : texelFetch(uEntrada, c, 0);
}
)";
        nf.tileContinueProg = LinkProgram(kFullscreenVert, kTileContFrag, "ladrilho-continuacao");
        if (nf.tileContinueProg != 0) {
            nf.locTcEntrada = glGetUniformLocation(nf.tileContinueProg, "uEntrada");
            nf.locTcCamada = glGetUniformLocation(nf.tileContinueProg, "acCamada");
            nf.locTcMtAtivo = glGetUniformLocation(nf.tileContinueProg, "acMtAtivo");
            nf.locTcMtCentro = glGetUniformLocation(nf.tileContinueProg, "acMtCentro");
            nf.locTcMtTam = glGetUniformLocation(nf.tileContinueProg, "acMtTam");
            nf.locTcMtSaida = glGetUniformLocation(nf.tileContinueProg, "acMtSaida");
            nf.locTcMtEspelhar = glGetUniformLocation(nf.tileContinueProg, "acMtEspelhar");
            nf.locTcMtFase = glGetUniformLocation(nf.tileContinueProg, "acMtFase");
            nf.locTcMtFaseH = glGetUniformLocation(nf.tileContinueProg, "acMtFaseH");
        }
    }
    if (nf.tileContinueProg == 0) return nullptr;
    TexBuffer* outBuf = AcquireBuffer(st, baseW, baseH, GL_LINEAR, GL_CLAMP_TO_EDGE, GL_RGBA8);
    if (!outBuf) return nullptr;
    glDisable(GL_BLEND);
    glDisable(GL_SCISSOR_TEST);
    glUseProgram(nf.tileContinueProg);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, chainInBuf->tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    chainInBuf->filter = GL_NEAREST;
    chainInBuf->wrap = GL_CLAMP_TO_EDGE;
    if (nf.locTcEntrada >= 0) glUniform1i(nf.locTcEntrada, 0);
    if (nf.locTcCamada >= 0) glUniform2f(nf.locTcCamada, camX, camY);
    if (nf.locTcMtAtivo >= 0) glUniform1i(nf.locTcMtAtivo, 1);
    if (nf.locTcMtCentro >= 0) glUniform2f(nf.locTcMtCentro, tileState.centro[0], tileState.centro[1]);
    if (nf.locTcMtTam >= 0) glUniform2f(nf.locTcMtTam, tileState.tam[0], tileState.tam[1]);
    if (nf.locTcMtSaida >= 0) glUniform2f(nf.locTcMtSaida, tileState.saida[0], tileState.saida[1]);
    if (nf.locTcMtEspelhar >= 0) glUniform1i(nf.locTcMtEspelhar, tileState.espelhar);
    if (nf.locTcMtFase >= 0) glUniform1f(nf.locTcMtFase, tileState.fase);
    if (nf.locTcMtFaseH >= 0) glUniform1i(nf.locTcMtFaseH, tileState.faseH);
    DrawFullscreen(outBuf->fbo, outBuf->w, outBuf->h, st.vao);
    glBindTexture(GL_TEXTURE_2D, 0);
    glUseProgram(0);
    return outBuf;
}

bool ComputeStaticChainCacheKey(
    const std::vector<GlXmlChainItem>& items,
    const GlXmlFrameInfo& frame,
    uint64_t& outKey) {
    if (!frame.allowStaticOutputCache || items.empty()) return false;
    uint64_t h = 14695981039346656037ull;
    auto mixBytes = [&](const void* data, size_t len) {
        const auto* p = static_cast<const uint8_t*>(data);
        for (size_t i = 0; i < len; ++i) {
            h ^= static_cast<uint64_t>(p[i]);
            h *= 1099511628211ull;
        }
    };
    auto mixFloat = [&](float v) {
        const float clean = (v == 0.0f) ? 0.0f : v;
        uint32_t bits = 0;
        std::memcpy(&bits, &clean, sizeof(bits));
        mixBytes(&bits, sizeof(bits));
    };
    auto mixInt = [&](int v) { mixBytes(&v, sizeof(v)); };
    auto mixU64 = [&](uint64_t v) { mixBytes(&v, sizeof(v)); };
    auto mixStr = [&](const std::string& s) {
        const size_t n = s.size();
        mixBytes(&n, sizeof(n));
        if (n > 0) mixBytes(s.data(), n);
    };

    mixU64(frame.staticSourceKey);
    mixInt(frame.baseW);
    mixInt(frame.baseH);
    mixInt(frame.sceneW);
    mixInt(frame.sceneH);
    mixFloat(frame.pixelScale);

    for (const GlXmlChainItem& item : items) {
        if (!item.def || !item.layerEffect) return false;
        const GlXmlEffectDef& def = *item.def;
        const LayerEffect& le = *item.layerEffect;
        if (def.needsBackdrop || def.needsHistory || def.needsState ||
            def.usesTime || def.hasShutter || def.stage == "rsmb") {
            return false;
        }
        if (def.stage == "element3d" || def.stage == "saber") {
            return false;
        }
        if (!item.layerTextures.empty()) return false;
        for (const auto& p : def.passes) {
            if (!p.analysisSource.empty()) return false;
        }
        for (const auto& t : def.textures) {
            switch (t.srcKind) {
                case GlXmlTexSrc::Backdrop:
                case GlXmlTexSrc::History:
                case GlXmlTexSrc::Quadro:
                case GlXmlTexSrc::State:
                case GlXmlTexSrc::Audio:
                case GlXmlTexSrc::Spectrum:
                case GlXmlTexSrc::Waveform:
                case GlXmlTexSrc::Video:
                case GlXmlTexSrc::Layer:
                case GlXmlTexSrc::Mask:
                    return false;
                default:
                    break;
            }
        }
        mixStr(def.id);
        mixInt(item.effectIndex);
        mixInt(le.hidden ? 1 : 0);

        auto evalParamAt = [&](const std::string& name, int idx, float fallback) -> float {
            if (auto d = def.defaults.find(name); d != def.defaults.end()) {
                fallback = d->second.get(idx, frame.localTimeMs, fallback);
            }
            for (const Property& prop : le.props) {
                if (prop.name != name) continue;
                const float v = prop.anim.get(idx, frame.localTimeMs, fallback);
                return std::isfinite(v) ? v : fallback;
            }
            return fallback;
        };

        for (const GlXmlParam& p : def.params) {
            switch (p.kind) {
                case GlXmlParam::Kind::Slider:
                    mixFloat(evalParamAt(p.id, 0, p.defaultFloat));
                    break;
                case GlXmlParam::Kind::Switch:
                    mixInt(evalParamAt(p.id, 0, p.defaultBool ? 1.0f : 0.0f) > 0.5f ? 1 : 0);
                    break;
                case GlXmlParam::Kind::Selector:
                case GlXmlParam::Kind::Caminho:
                    mixInt(static_cast<int>(std::lround(evalParamAt(p.id, 0, static_cast<float>(p.defaultInt)))));
                    break;
                case GlXmlParam::Kind::Color:
                    mixFloat(evalParamAt(p.id, 0, p.defaultVec[3]));
                    mixFloat(evalParamAt(p.id, 1, p.defaultVec[0]));
                    mixFloat(evalParamAt(p.id, 2, p.defaultVec[1]));
                    mixFloat(evalParamAt(p.id, 3, p.defaultVec[2]));
                    break;
                case GlXmlParam::Kind::Point:
                    mixFloat(evalParamAt(p.id, 0, p.defaultVec[0]));
                    mixFloat(evalParamAt(p.id, 1, p.defaultVec[1]));
                    break;
                case GlXmlParam::Kind::Xyz:
                case GlXmlParam::Kind::Orient:
                    mixFloat(evalParamAt(p.id, 0, p.defaultVec[0]));
                    mixFloat(evalParamAt(p.id, 1, p.defaultVec[1]));
                    mixFloat(evalParamAt(p.id, 2, p.defaultVec[2]));
                    break;
            }
        }
        for (const Property& prop : le.props) {
            if (!prop.text.empty()) {
                mixStr(prop.name);
                mixStr(prop.text);
            }
        }
    }
    outKey = h;
    return true;
}

sk_sp<SkImage> RunGlXmlEffectChain(
    GrDirectContext* grContext,
    const std::vector<GlXmlChainItem>& items,
    const sk_sp<SkImage>& sourceImage,
    const sk_sp<SkImage>& backdropImage,
    const GlXmlFrameInfo& frame) {
    const int baseW = frame.baseW;
    const int baseH = frame.baseH;
    if (!grContext || !sourceImage || items.empty() || baseW <= 0 || baseH <= 0) {
        SetXmlFxError("Invalid arguments to RunGlXmlEffectChain");
        return nullptr;
    }

    uint64_t staticCacheKey = 0;
    const bool useStaticCache = ComputeStaticChainCacheKey(items, frame, staticCacheKey);

    // Flush Skia Ganesh GL before raw GL calls.
    grContext->flushAndSubmit();

    GrBackendTexture srcBackendTex;
    if (!SkImages::GetBackendTextureFromImage(sourceImage, &srcBackendTex, false)) {
        SetXmlFxError("GetBackendTextureFromImage failed");
        return nullptr;
    }
    GrGLTextureInfo srcGlInfo;
    if (!GrBackendTextures::GetGLTextureInfo(srcBackendTex, &srcGlInfo) || srcGlInfo.fID == 0) {
        SetXmlFxError("Invalid Skia GL texture (fID == 0)");
        return nullptr;
    }

    bool anyNeedsBackdrop = false;
    for (const GlXmlChainItem& item : items) {
        if (item.def && item.def->needsBackdrop) {
            anyNeedsBackdrop = true;
            break;
        }
    }

    GrGLTextureInfo backdropGlInfo{};
    bool hasBackdropTex = false;
    if (anyNeedsBackdrop && backdropImage) {
        GrBackendTexture backdropBackendTex;
        if (SkImages::GetBackendTextureFromImage(backdropImage, &backdropBackendTex, false) &&
            GrBackendTextures::GetGLTextureInfo(backdropBackendTex, &backdropGlInfo) &&
            backdropGlInfo.fID != 0) {
            hasBackdropTex = true;
        }
    }

    GlRunnerState& st = GetState();
    std::lock_guard<std::mutex> lock(st.mutex);

    if (!EnsureCommonResources(st)) {
        grContext->resetContext();
        return nullptr;
    }

    if (useStaticCache) {
        auto scIt = st.staticChainCache.find(staticCacheKey);
        if (scIt != st.staticChainCache.end() &&
            scIt->second.tex != 0 && scIt->second.fbo != 0 &&
            scIt->second.w == baseW && scIt->second.h == baseH) {
            scIt->second.lastUsedSeq = ++st.staticChainCacheSeq;
            GLuint outTex = 0;
            glGenTextures(1, &outTex);
            if (outTex != 0) {
                glBindTexture(GL_TEXTURE_2D, outTex);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
                glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, baseW, baseH);
                ResetMrtAttachments(st.mrtFbo, outTex);
                if (!st.mrtRgba8Verified) {
                    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
                        ResetMrtAttachments(st.mrtFbo, 0);
                        glDeleteTextures(1, &outTex);
                        glBindFramebuffer(GL_FRAMEBUFFER, 0);
                        glBindTexture(GL_TEXTURE_2D, 0);
                        grContext->resetContext(kAll_GrBackendState);
                        return nullptr;
                    }
                    st.mrtRgba8Verified = true;
                }
                glDisable(GL_SCISSOR_TEST);
                glBindFramebuffer(GL_READ_FRAMEBUFFER, scIt->second.fbo);
                glBindFramebuffer(GL_DRAW_FRAMEBUFFER, st.mrtFbo);
                glBlitFramebuffer(0, 0, baseW, baseH, 0, 0, baseW, baseH, GL_COLOR_BUFFER_BIT, GL_NEAREST);
                ResetMrtAttachments(st.mrtFbo, 0);
                glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
                glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
                glBindFramebuffer(GL_FRAMEBUFFER, 0);
                glBindTexture(GL_TEXTURE_2D, 0);
                grContext->resetContext(kAll_GrBackendState);

                GrGLTextureInfo outGlInfo;
                outGlInfo.fTarget = GL_TEXTURE_2D;
                outGlInfo.fID = outTex;
                outGlInfo.fFormat = GL_RGBA8;
                outGlInfo.fProtected = skgpu::Protected::kNo;
                GrBackendTexture outBackendTex = GrBackendTextures::MakeGL(baseW, baseH, skgpu::Mipmapped::kNo, outGlInfo);
                struct OutTexCtx { GLuint tex; };
                auto releaseProc = [](SkImages::ReleaseContext ctx) {
                    auto* c = static_cast<OutTexCtx*>(ctx);
                    if (c->tex) glDeleteTextures(1, &c->tex);
                    delete c;
                };
                return SkImages::BorrowTextureFrom(
                    grContext,
                    outBackendTex,
                    kBottomLeft_GrSurfaceOrigin,
                    kRGBA_8888_SkColorType,
                    kPremul_SkAlphaType,
                    SkColorSpace::MakeSRGB(),
                    releaseProc,
                    new OutTexCtx{outTex});
            }
        }
    }

    GLint maxTexUnits = 16;
    glGetIntegerv(GL_MAX_TEXTURE_IMAGE_UNITS, &maxTexUnits);
    const size_t maxUnitCount = static_cast<size_t>(std::max<GLint>(1, maxTexUnits));

    struct BufferGuard {
        GlRunnerState& state;
        ~BufferGuard() {
            ReleaseAllBuffers(state);
            for (auto& t : state.mblooks.pool) {
                if (t) t->inUse = false;
            }
            EvictIdleMbLooksPool(state.mblooks, kMaxMbLooksPoolBytes, kMaxIdleMbLooksPoolEntries);
        }
    } bufferGuard{st};

    const size_t cleanUnitCount = std::min<size_t>(maxUnitCount, 16u);
    auto restoreRawGlState = [&]() {
        for (size_t u = 0; u < cleanUnitCount; ++u) {
            glActiveTexture(GL_TEXTURE0 + static_cast<GLenum>(u));
            glBindTexture(GL_TEXTURE_2D, 0);
            glBindTexture(GL_TEXTURE_3D, 0);
            glBindSampler(static_cast<GLuint>(u), 0);
        }
        glActiveTexture(GL_TEXTURE0);
        glBindBuffer(GL_ARRAY_BUFFER, 0);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
        glBindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);
        glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
        glDisable(GL_SCISSOR_TEST);
        glDisable(GL_BLEND);
        glBlendEquation(GL_FUNC_ADD);
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glBindVertexArray(0);
        glUseProgram(0);
        grContext->resetContext(kAll_GrBackendState);
    };

    // Reset raw GL state that Skia Ganesh GL leaves dirty
    for (size_t u = 0; u < cleanUnitCount; ++u) {
        glActiveTexture(GL_TEXTURE0 + static_cast<GLenum>(u));
        glBindSampler(static_cast<GLuint>(u), 0);
    }
    glActiveTexture(GL_TEXTURE0);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glBindVertexArray(0);
    glUseProgram(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
    glBindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);
    glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_BLEND);
    glBlendEquation(GL_FUNC_ADD);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_DITHER);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glDepthMask(GL_FALSE);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);

    auto unpremulInto = [&](GLuint srcId, const TexBuffer* dst) {
        glUseProgram(st.unpremulProg);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, srcId);
        glUniform1i(st.unpremulTexLoc, 0);
        DrawFullscreen(dst->fbo, dst->w, dst->h, st.vao);
        glBindTexture(GL_TEXTURE_2D, 0);
    };

    TexBuffer* chainInBuf = AcquireBuffer(st, baseW, baseH, GL_LINEAR, GL_CLAMP_TO_EDGE, GL_RGBA8);
    if (!chainInBuf) {
        restoreRawGlState();
        return nullptr;
    }
    const bool skipInitialUnpremul = !items.empty() && items.front().def &&
        (items.front().def->id == "nova.effect.aeelement" || items.front().def->stage == "element3d") &&
        frame.hasVectorOutlines && !frame.vectorOutlines.empty();
    if (!skipInitialUnpremul) {
        unpremulInto(srcGlInfo.fID, chainInBuf);
    }

    TexBuffer* chainBackdropBuf = nullptr;
    const float pixelScale = (std::isfinite(frame.pixelScale) && frame.pixelScale > 0.0f) ? frame.pixelScale : 1.0f;
    const float screenW = frame.sceneW > 0 ? static_cast<float>(frame.sceneW) : static_cast<float>(baseW);
    const float screenH = frame.sceneH > 0 ? static_cast<float>(frame.sceneH) : static_cast<float>(baseH);
    const float layerW = frame.areaW > 0.0f ? frame.areaW : static_cast<float>(baseW);
    const float layerH = frame.areaH > 0.0f ? frame.areaH : static_cast<float>(baseH);
    const float workW = frame.workW > 0.0f ? frame.workW : static_cast<float>(baseW);
    const float workH = frame.workH > 0.0f ? frame.workH : static_cast<float>(baseH);
    const float layerCx = frame.areaLeft + layerW * 0.5f;
    const float layerCy = frame.areaTop + layerH * 0.5f;
    const float maxScreenDim = std::max(1.0f, std::max(screenW, screenH));
    const float durMs = std::max(1.0f, frame.layerEndMs - frame.layerStartMs);
    const float progress = std::clamp((frame.timeMs - frame.layerStartMs) / durMs, 0.0f, 1.0f);
    const float camX = std::clamp(layerW / workW, 0.001f, 1.0f);
    const float camY = std::clamp(layerH / workH, 0.001f, 1.0f);
    const float origX = (frame.areaLeft - frame.workLeft) / workW;
    const float origY = ((frame.workTop + workH) - (frame.areaTop + frame.areaH)) / workH;
    static const float kIdentMat3[9] = {1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f};

    float defaultInvVP[16];
    float defaultOlho[3];
    BuildDefaultCameraInvVP(screenW, screenH, defaultInvVP, defaultOlho);

    bool anyApplied = false;
    bool inLooksBlock = false;
    float looksStrength = 1.0f;
    TexBuffer* looksEntryBuf = nullptr;
    nova_fx::tilefx::TileState tileState{};

    auto flushLooksBlock = [&]() {
        if (!inLooksBlock) return;
        inLooksBlock = false;
        if (looksEntryBuf && (looksStrength < 0.9999f || chainInBuf->internalFormat != GL_RGBA8)) {
            if (TexBuffer* blended = AcquireBuffer(st, baseW, baseH, GL_LINEAR, GL_CLAMP_TO_EDGE, GL_RGBA8)) {
                glUseProgram(st.looksBlendProg);
                glActiveTexture(GL_TEXTURE0);
                glBindTexture(GL_TEXTURE_2D, looksEntryBuf->tex);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
                looksEntryBuf->filter = GL_NEAREST;
                looksEntryBuf->wrap = GL_CLAMP_TO_EDGE;
                glUniform1i(st.looksBlendEntryLoc, 0);

                glActiveTexture(GL_TEXTURE1);
                glBindTexture(GL_TEXTURE_2D, chainInBuf->tex);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
                chainInBuf->filter = GL_NEAREST;
                chainInBuf->wrap = GL_CLAMP_TO_EDGE;
                glUniform1i(st.looksBlendCurLoc, 1);
                glUniform1f(st.looksBlendStrengthLoc, looksStrength);

                glDisable(GL_BLEND);
                DrawFullscreen(blended->fbo, blended->w, blended->h, st.vao);
                glActiveTexture(GL_TEXTURE1);
                glBindTexture(GL_TEXTURE_2D, 0);
                glActiveTexture(GL_TEXTURE0);
                glBindTexture(GL_TEXTURE_2D, 0);
                glUseProgram(0);
                chainInBuf = blended;
                anyApplied = true;
            }
        }
        looksEntryBuf = nullptr;
        looksStrength = 1.0f;
        ReleaseUnusedChainBuffers(st, chainInBuf, chainBackdropBuf);
    };

    for (size_t itemIdx = 0; itemIdx < items.size(); ++itemIdx) {
        const GlXmlChainItem& item = items[itemIdx];
        if (!item.def || !item.layerEffect) continue;
        const GlXmlEffectDef& def = *item.def;
        const LayerEffect& layerEffect = *item.layerEffect;

        if (def.id == "nova.effect.mblooks") {
            flushLooksBlock();
            float rawStr = 100.0f;
            if (auto d = def.defaults.find("strength"); d != def.defaults.end()) {
                rawStr = d->second.get(0, frame.localTimeMs, rawStr);
            }
            for (const Property& prop : layerEffect.props) {
                if (prop.name == "strength") {
                    const float v = prop.anim.get(0, frame.localTimeMs, rawStr);
                    if (std::isfinite(v)) rawStr = v;
                    break;
                }
            }
            const float blockStrength = std::clamp(rawStr * 0.01f, 0.0f, 1.0f);

            std::vector<const GlXmlChainItem*> mbItems;
            size_t endIdx = itemIdx + 1;
            for (; endIdx < items.size(); ++endIdx) {
                const GlXmlChainItem& sub = items[endIdx];
                if (!sub.def || !sub.layerEffect) continue;
                if (sub.def->stage == "mblooks" && !sub.def->looksCode.empty()) {
                    mbItems.push_back(&sub);
                } else {
                    break;
                }
            }
            if (mbItems.empty()) {
                anyApplied = true;
                ReleaseUnusedChainBuffers(st, chainInBuf, chainBackdropBuf, looksEntryBuf);
                continue;
            }
            if (TexBuffer* mbOut = RunMbLooksBlock(st, mbItems, blockStrength, chainInBuf, baseW, baseH, frame)) {
                chainInBuf = mbOut;
                anyApplied = true;
                ReleaseUnusedChainBuffers(st, chainInBuf, chainBackdropBuf, looksEntryBuf);
                itemIdx = endIdx - 1;
                continue;
            }

            looksStrength = blockStrength;
            looksEntryBuf = AcquireBuffer(st, baseW, baseH, GL_LINEAR, GL_CLAMP_TO_EDGE, GL_RGBA8);
            if (looksEntryBuf) {
                CopyBuffer(st, chainInBuf, looksEntryBuf);
                inLooksBlock = true;
            }
            anyApplied = true;
            ReleaseUnusedChainBuffers(st, chainInBuf, chainBackdropBuf, looksEntryBuf);
            continue;
        }

        if (!inLooksBlock && def.stage == "mblooks" && !def.looksCode.empty()) {
            if (TexBuffer* mbOut = RunMbLooksBlock(st, {&item}, 1.0f, chainInBuf, baseW, baseH, frame)) {
                chainInBuf = mbOut;
                anyApplied = true;
                ReleaseUnusedChainBuffers(st, chainInBuf, chainBackdropBuf, looksEntryBuf);
                continue;
            }
        }

        if (inLooksBlock && def.id.rfind("nova.effect.mblooks.", 0) != 0) {
            flushLooksBlock();
        }

        // Evaluate animated parameters once per frame
        auto evalParamAt = [&](const std::string& name, int idx, float fallback, float tMs) -> float {
            if (auto d = def.defaults.find(name); d != def.defaults.end()) {
                fallback = d->second.get(idx, tMs, fallback);
            }
            for (const Property& prop : layerEffect.props) {
                if (prop.name != name) continue;
                const float v = prop.anim.get(idx, tMs, fallback);
                return std::isfinite(v) ? v : fallback;
            }
            return fallback;
        };

        if (tileState.active && !tileState.paddedApplied && def.id != "nova.effect.motiontile") {
            const int layerPxW = std::clamp(static_cast<int>(std::floor(std::max(camX, 0.001f) * static_cast<float>(baseW) + 0.5f)), 1, baseW);
            const int layerPxH = std::clamp(static_cast<int>(std::floor(std::max(camY, 0.001f) * static_cast<float>(baseH) + 0.5f)), 1, baseH);
            if (layerPxW < baseW || layerPxH < baseH) {
                if (TexBuffer* filled = RunTileContinuationPrePass(st, chainInBuf, baseW, baseH, camX, camY, tileState)) {
                    chainInBuf = filled;
                    anyApplied = true;
                    ReleaseUnusedChainBuffers(st, chainInBuf, chainBackdropBuf, looksEntryBuf);
                }
            }
            tileState.paddedApplied = true;
        }

        const bool isElement3d = (def.id == "nova.effect.aeelement" || def.stage == "element3d");
        if (def.stage == "univhs" || def.stage == "distortrgb" ||
            def.stage == "unichromab" || def.stage == "warpbubble" ||
            def.stage == "jpegdamage" || def.stage == "pixelsort") {
            const int cw = std::clamp(static_cast<int>(std::lround(camX * static_cast<float>(baseW))), 1, baseW);
            const int ch = std::clamp(static_cast<int>(std::lround(camY * static_cast<float>(baseH))), 1, baseH);
            const int x0 = std::clamp(static_cast<int>(std::lround(origX * static_cast<float>(baseW))), 0, std::max(0, baseW - cw));
            const int y0 = std::clamp(static_cast<int>(std::lround(origY * static_cast<float>(baseH))), 0, std::max(0, baseH - ch));
            auto evalNow = [&](const std::string& name, int idx, float fallback) -> float {
                if (isElement3d) {
                    if (auto d = def.defaults.find(name); d != def.defaults.end()) {
                        fallback = EvalElement3dAnim(d->second, idx, frame.localTimeMs, fallback);
                    }
                    for (const Property& prop : layerEffect.props) {
                        if (prop.name != name) continue;
                        const float v = EvalElement3dAnim(prop.anim, idx, frame.localTimeMs, fallback);
                        return std::isfinite(v) ? v : fallback;
                    }
                    return fallback;
                }
                return evalParamAt(name, idx, fallback, frame.localTimeMs);
            };
            auto hasParam = [&](const std::string& name) -> bool {
                if (def.defaults.find(name) != def.defaults.end()) return true;
                for (const Property& prop : layerEffect.props) {
                    if (prop.name == name) return true;
                }
                return false;
            };
            TexBuffer* novaOut = nullptr;
            if (def.stage == "univhs") {
                novaOut = RunNovaVhs(st, chainInBuf, baseW, baseH, x0, y0, cw, ch, frame, evalNow);
            } else if (def.stage == "distortrgb") {
                novaOut = RunNovaDistortRgb(st, chainInBuf, baseW, baseH, x0, y0, cw, ch, frame, evalNow, hasParam);
            } else if (def.stage == "unichromab") {
                novaOut = RunNovaChromab(st, item, chainInBuf, baseW, baseH, x0, y0, cw, ch, frame, evalNow);
            } else if (def.stage == "warpbubble") {
                novaOut = RunNovaWarpBubble(st, def, chainInBuf, baseW, baseH, x0, y0, cw, ch, frame, evalNow, hasParam);
            } else if (def.stage == "jpegdamage") {
                novaOut = RunNovaJpegDamage(st, chainInBuf, baseW, baseH, x0, y0, cw, ch, frame, evalNow);
            } else if (def.stage == "pixelsort") {
                novaOut = RunNovaPixelSort(st, chainInBuf, baseW, baseH, x0, y0, cw, ch, frame, evalNow);
            }
            if (novaOut) {
                chainInBuf = novaOut;
                anyApplied = true;
                ReleaseUnusedChainBuffers(st, chainInBuf, chainBackdropBuf, looksEntryBuf);
                continue;
            }
            ReleaseUnusedChainBuffers(st, chainInBuf, chainBackdropBuf, looksEntryBuf);
        }

        if (def.stage == "rsmb") {
            if (EnsureNovaRsmbReady(st)) {
                const std::string cacheKey = std::to_string(frame.layerId) + "#" +
                                             std::to_string(item.effectIndex) + "#" + def.id;
                auto [it, inserted] = st.fxCache.emplace(cacheKey, LayerFxCacheEntry{});
                LayerFxCacheEntry* cacheEntry = &it->second;
                if (inserted) {
                    cacheEntry->key = cacheKey;
                    cacheEntry->effectId = def.id;
                }
                cacheEntry->lastUsedSeq = ++st.fxCacheSeq;

                const float frameMs = frame.fps > 0.0f ? (1000.0f / frame.fps) : (1000.0f / 30.0f);
                const float dtMs = frame.localTimeMs - cacheEntry->lastTimeMs;
                const bool dimChanged = (cacheEntry->w != baseW || cacheEntry->h != baseH);
                const bool isFresh = inserted || dimChanged || cacheEntry->lastTimeMs < -1e8f ||
                                     dtMs < 0.0f || dtMs > frameMs * 2.5f;
                if (isFresh) {
                    ClearEntryHistory(st, *cacheEntry);
                    ClearEntryState(st, *cacheEntry, &def, dimChanged);
                    cacheEntry->trackedBlobs.clear();
                    cacheEntry->nextBlobId = 1;
                    if (st.novafx.rsmb.lastKey == cacheKey) {
                        st.novafx.rsmb.pyrValid = false;
                    }
                }

                const bool isPro = (def.id == "nova.effect.rsmbpro");
                const float blurAmount = std::clamp(evalParamAt("blurAmount", 0, 0.5f, frame.localTimeMs), -2.0f, 10.0f);
                const float motionSensitivity = std::clamp(evalParamAt("motionSensitivity", 0, 70.0f, frame.localTimeMs), 0.0f, 100.0f);
                const int displayMode = isPro ? static_cast<int>(std::lround(evalParamAt("display", 0, 0.0f, frame.localTimeMs))) : 0;
                const bool delinearize = isPro && (static_cast<int>(std::lround(evalParamAt("trackEnhance", 0, 0.0f, frame.localTimeMs))) == 1);

                const int cw = std::clamp(static_cast<int>(std::lround(camX * static_cast<float>(baseW))), 1, baseW);
                const int ch = std::clamp(static_cast<int>(std::lround(camY * static_cast<float>(baseH))), 1, baseH);
                const int x0 = std::clamp(static_cast<int>(std::lround(origX * static_cast<float>(baseW))), 0, std::max(0, baseW - cw));
                const int y0 = std::clamp(static_cast<int>(std::lround(origY * static_cast<float>(baseH))), 0, std::max(0, baseH - ch));

                const bool wantsBlur = (displayMode != 1) && (blurAmount > 1e-4f);
                const bool hasPrev = !cacheEntry->historyRing.empty() && cacheEntry->historyRing[0].tex != 0 &&
                                     cacheEntry->historyRing[0].w == baseW && cacheEntry->historyRing[0].h == baseH;
                const bool validSize = (cw / 2 >= 3 && ch / 2 >= 3);

                bool handled = false;
                TexBuffer* rsmbOut = nullptr;
                if (!wantsBlur || !hasPrev || !validSize) {
                    if (st.novafx.rsmb.lastKey == cacheKey) {
                        st.novafx.rsmb.pyrValid = false;
                    }
                    handled = true;
                } else {
                    rsmbOut = RunNovaRsmb(
                        st, cacheKey, chainInBuf, cacheEntry->historyRing[0].tex,
                        baseW, baseH, x0, y0, cw, ch, frame,
                        blurAmount, motionSensitivity, delinearize);
                    handled = (rsmbOut != nullptr);
                }

                if (handled) {
                    cacheEntry->w = baseW;
                    cacheEntry->h = baseH;
                    cacheEntry->lastTimeMs = frame.localTimeMs;
                    if (isFresh || dtMs > 0.0f || cacheEntry->historyRing.empty()) {
                        CachedTex pushed;
                        if (CopyTexBufferToCachedTex(st, chainInBuf, pushed)) {
                            cacheEntry->historyRing.push_front(pushed);
                            while (cacheEntry->historyRing.size() > 1u) {
                                DeleteCachedTex(st, cacheEntry->historyRing.back());
                                cacheEntry->historyRing.pop_back();
                            }
                        }
                    }
                    EvictFxCacheIfNeeded(st, cacheEntry->key);
                    if (rsmbOut) {
                        chainInBuf = rsmbOut;
                    }
                    anyApplied = true;
                    ReleaseUnusedChainBuffers(st, chainInBuf, chainBackdropBuf, looksEntryBuf);
                    continue;
                }
            }
        }

        const bool isSGlow = (def.id == "nova.effect.sglow");
        const bool isSSharpen = (def.id == "nova.effect.ssharpen");
        const bool isUnsharpMask = (def.id == "nova.effect.unsharpmask");
        const bool isGlowAe = (def.id == "nova.effect.aeglow" || def.stage == "glowae");
        const bool isSUltraGlow = (def.id == "nova.effect.sultraglow" || def.stage == "sultraglow");
        const bool isTracery = (def.id == "nova.effect.dragoy.tracery" || def.stage == "tracery");
        const bool isCurveTracer = (def.id == "nova.effect.satori.curvetracer" || def.stage == "curvetracer");
        const bool isSaber = (def.id == "nova.effect.saber" || def.stage == "saber");
        if (isSGlow || isSSharpen || isUnsharpMask || isGlowAe || isSUltraGlow || isTracery || isCurveTracer || isElement3d || isSaber) {
            const int cw = std::clamp(static_cast<int>(std::lround(camX * static_cast<float>(baseW))), 1, baseW);
            const int ch = std::clamp(static_cast<int>(std::lround(camY * static_cast<float>(baseH))), 1, baseH);
            const int x0 = std::clamp(static_cast<int>(std::lround(origX * static_cast<float>(baseW))), 0, std::max(0, baseW - cw));
            const int y0 = std::clamp(static_cast<int>(std::lround(origY * static_cast<float>(baseH))), 0, std::max(0, baseH - ch));
            auto evalNow = [&](const std::string& name, int idx, float fallback) -> float {
                if (isElement3d) {
                    if (auto d = def.defaults.find(name); d != def.defaults.end()) {
                        fallback = EvalElement3dAnim(d->second, idx, frame.localTimeMs, fallback);
                    }
                    for (const Property& prop : layerEffect.props) {
                        if (prop.name != name) continue;
                        const float v = EvalElement3dAnim(prop.anim, idx, frame.localTimeMs, fallback);
                        return std::isfinite(v) ? v : fallback;
                    }
                    return fallback;
                }
                return evalParamAt(name, idx, fallback, frame.localTimeMs);
            };
            TexBuffer* novaOut = nullptr;
            if (isSGlow) {
                novaOut = RunNovaSGlow(st, chainInBuf, baseW, baseH, frame, evalNow);
            } else if (isSSharpen) {
                novaOut = RunNovaSSharpen(st, chainInBuf, baseW, baseH, frame, evalNow);
            } else if (isUnsharpMask) {
                novaOut = RunNovaUnsharpMask(st, chainInBuf, baseW, baseH, frame, evalNow);
            } else if (isGlowAe) {
                novaOut = RunNovaGlowAe(st, chainInBuf, baseW, baseH, x0, y0, cw, ch, frame, evalNow);
            } else if (isSUltraGlow) {
                novaOut = RunNovaSUltraGlow(st, chainInBuf, baseW, baseH, frame, evalNow);
            } else if (isTracery) {
                novaOut = RunNovaTracery(st, chainInBuf, baseW, baseH, x0, y0, cw, ch, frame, evalNow);
            } else if (isCurveTracer) {
                novaOut = RunNovaCurveTracer(st, chainInBuf, baseW, baseH, x0, y0, cw, ch, frame, evalNow);
            } else if (isElement3d) {
                novaOut = RunNovaElement3d(st, item, frame, chainInBuf, baseW, baseH, evalNow);
            } else if (isSaber) {
                novaOut = RunNovaSaber(st, item, def, layerEffect, frame, chainInBuf, baseW, baseH, x0, y0, cw, ch);
            }
            if (novaOut) {
                chainInBuf = novaOut;
                anyApplied = true;
                ReleaseUnusedChainBuffers(st, chainInBuf, chainBackdropBuf, looksEntryBuf);
                continue;
            }
            ReleaseUnusedChainBuffers(st, chainInBuf, chainBackdropBuf, looksEntryBuf);
        }

        const bool specializePerPass = !def.hasPerPassShaders &&
                                       def.passes.size() > 1 &&
                                       def.passes.size() <= 64 &&
                                       ContainsIdentifier(def.shaderBody, "acPass");
        const bool perPassPrograms = def.hasPerPassShaders || specializePerPass || def.textures.size() > maxUnitCount;
        CachedProgram* sharedProg = nullptr;
        if (!perPassPrograms) {
            sharedProg = GetOrCompileProgram(st, def, def.id, def.shaderBody, -1);
            if (!sharedProg) {
                ReleaseUnusedChainBuffers(st, chainInBuf, chainBackdropBuf, looksEntryBuf);
                continue;
            }
        }

        float shutterStartMs = frame.localTimeMs;
        float shutterEndMs = frame.localTimeMs;
        if (def.hasShutter) {
            const float frameMs = frame.fps > 0.0f ? (1000.0f / frame.fps) : (1000.0f / 30.0f);
            const float normScale = frame.hasElapsedMs ? (1.0f / durMs) : 1.0f;
            if (def.shutterFrames) {
                const float durFrames = def.shutterAngleParam.empty()
                    ? 1.0f
                    : std::max(0.0f, evalParamAt(def.shutterAngleParam, 0, 1.0f, frame.localTimeMs));
                const float shiftFrames = def.shutterShiftParam.empty()
                    ? 0.0f
                    : evalParamAt(def.shutterShiftParam, 0, 0.0f, frame.localTimeMs);
                shutterStartMs = frame.localTimeMs + (shiftFrames - 0.5f * durFrames) * frameMs * normScale;
                shutterEndMs = frame.localTimeMs + (shiftFrames + 0.5f * durFrames) * frameMs * normScale;
            } else {
                const bool useComp = !def.shutterCompParam.empty() &&
                                     evalParamAt(def.shutterCompParam, 0, 0.0f, frame.localTimeMs) > 0.5f;
                const float angleDeg = useComp
                    ? 180.0f
                    : (def.shutterAngleParam.empty()
                        ? 0.0f
                        : std::max(0.0f, evalParamAt(def.shutterAngleParam, 0, 0.0f, frame.localTimeMs)));
                const float durFrames = angleDeg / 360.0f;
                shutterStartMs = frame.localTimeMs - 0.5f * durFrames * frameMs * normScale;
                shutterEndMs = frame.localTimeMs + 0.5f * durFrames * frameMs * normScale;
            }
        }

        struct EvalParamVal {
            float v[4] = {0.0f, 0.0f, 0.0f, 0.0f};
            bool boolVal = false;
            int intVal = 0;
        };
        auto evalAllParamsAt = [&](float tMs, std::vector<EvalParamVal>& out, std::unordered_map<std::string, float>* scalars) {
            for (size_t i = 0; i < def.params.size(); ++i) {
                const GlXmlParam& p = def.params[i];
                EvalParamVal& ev = out[i];
                switch (p.kind) {
                    case GlXmlParam::Kind::Slider: {
                        ev.v[0] = evalParamAt(p.id, 0, p.defaultFloat, tMs);
                        if (scalars) (*scalars)[p.id] = ev.v[0];
                        break;
                    }
                    case GlXmlParam::Kind::Switch: {
                        float v = evalParamAt(p.id, 0, p.defaultBool ? 1.0f : 0.0f, tMs);
                        ev.boolVal = v > 0.5f;
                        if (scalars) (*scalars)[p.id] = ev.boolVal ? 1.0f : 0.0f;
                        break;
                    }
                    case GlXmlParam::Kind::Selector: {
                        float v = evalParamAt(p.id, 0, static_cast<float>(p.defaultInt), tMs);
                        int idx = static_cast<int>(std::lround(v));
                        int outVal = idx;
                        if (!p.selectorValues.empty()) {
                            int clamped = std::clamp(idx, 0, static_cast<int>(p.selectorValues.size()) - 1);
                            outVal = p.selectorValues[clamped];
                        }
                        ev.intVal = outVal;
                        if (scalars) (*scalars)[p.id] = static_cast<float>(outVal);
                        break;
                    }
                    case GlXmlParam::Kind::Color: {
                        ev.v[3] = evalParamAt(p.id, 0, p.defaultVec[3], tMs); // a
                        ev.v[0] = evalParamAt(p.id, 1, p.defaultVec[0], tMs); // r
                        ev.v[1] = evalParamAt(p.id, 2, p.defaultVec[1], tMs); // g
                        ev.v[2] = evalParamAt(p.id, 3, p.defaultVec[2], tMs); // b
                        if (scalars) (*scalars)[p.id] = std::max({std::fabs(ev.v[0]), std::fabs(ev.v[1]), std::fabs(ev.v[2]), std::fabs(ev.v[3])});
                        break;
                    }
                    case GlXmlParam::Kind::Point: {
                        ev.v[0] = evalParamAt(p.id, 0, p.defaultVec[0], tMs);
                        ev.v[1] = evalParamAt(p.id, 1, p.defaultVec[1], tMs);
                        if (scalars) (*scalars)[p.id] = std::max(std::fabs(ev.v[0]), std::fabs(ev.v[1]));
                        break;
                    }
                    case GlXmlParam::Kind::Xyz:
                    case GlXmlParam::Kind::Orient: {
                        ev.v[0] = evalParamAt(p.id, 0, p.defaultVec[0], tMs);
                        ev.v[1] = evalParamAt(p.id, 1, p.defaultVec[1], tMs);
                        ev.v[2] = evalParamAt(p.id, 2, p.defaultVec[2], tMs);
                        if (scalars) (*scalars)[p.id] = std::max({std::fabs(ev.v[0]), std::fabs(ev.v[1]), std::fabs(ev.v[2])});
                        break;
                    }
                    case GlXmlParam::Kind::Caminho: {
                        float v = evalParamAt(p.id, 0, static_cast<float>(p.defaultInt), tMs);
                        ev.intVal = static_cast<int>(std::lround(v));
                        if (scalars) (*scalars)[p.id] = static_cast<float>(ev.intVal);
                        break;
                    }
                }
            }
        };

        std::vector<EvalParamVal> evalParams(def.params.size());
        std::vector<EvalParamVal> evalParamsFim(def.params.size());
        std::unordered_map<std::string, float> scalarValues;
        scalarValues["acSemRascunho"] = 1.0f;
        scalarValues["acRascunho"] = 0.0f;
        scalarValues["acVelocidadeDoAm"] = 0.0f;
        scalarValues["acGiroPorQuadroDoAm"] = 0.0f;
        scalarValues["acEscalaPorQuadroDoAm"] = 0.0f;

        evalAllParamsAt(shutterStartMs, evalParams, &scalarValues);
        if (std::fabs(shutterEndMs - shutterStartMs) > 1e-3f) {
            evalAllParamsAt(shutterEndMs, evalParamsFim, nullptr);
        } else {
            evalParamsFim = evalParams;
        }

        bool shutterMoved = false;
        for (size_t i = 0; i < def.params.size() && !shutterMoved; ++i) {
            const EvalParamVal& a = evalParams[i];
            const EvalParamVal& b = evalParamsFim[i];
            if (a.boolVal != b.boolVal || a.intVal != b.intVal) {
                shutterMoved = true;
                break;
            }
            for (int c = 0; c < 4; ++c) {
                if (std::fabs(a.v[c] - b.v[c]) > 1e-5f) {
                    shutterMoved = true;
                    break;
                }
            }
        }
        const int shutterAmostras = shutterMoved ? 16 : 1;

        auto tokenVal = [&](const std::string& name) -> float {
            auto it = scalarValues.find(name);
            if (it != scalarValues.end()) return it->second;
            char* end = nullptr;
            float literal = std::strtof(name.c_str(), &end);
            if (end != name.c_str() && *end == '\0' && std::isfinite(literal)) return literal;
            return 0.0f;
        };

        int iterCount = 1;
        if (!def.iterationsParam.empty()) {
            iterCount = std::clamp(static_cast<int>(std::lround(tokenVal(def.iterationsParam))), 1, 16);
        }

        auto isTargetedInAnyPass = [&](const std::string& texId) -> bool {
            for (const auto& p : def.passes) {
                for (const auto& tgt : p.targets) {
                    if (tgt == texId) return true;
                }
            }
            return false;
        };

        std::unordered_map<std::string, TexBuffer*> texMap;
        std::unordered_map<std::string, GLuint> fallbackTexIds;
        TexBuffer* srcRawBuf = def.needsSrcRaw ? chainInBuf : nullptr;
        if (srcRawBuf && (srcRawBuf->filter != GL_LINEAR || srcRawBuf->wrap != GL_CLAMP_TO_EDGE)) {
            glBindTexture(GL_TEXTURE_2D, srcRawBuf->tex);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            glBindTexture(GL_TEXTURE_2D, 0);
            srcRawBuf->filter = GL_LINEAR;
            srcRawBuf->wrap = GL_CLAMP_TO_EDGE;
        }

        bool itemAllocOk = true;
        bool contentAliased = false;
        bool backdropAliased = false;
        bool hasOtherLayerTex = false;
        const uint64_t itemAssetSeqStart = st.assetTexCacheSeq + 1;
        for (const auto& t : def.textures) {
            if (t.srcKind == GlXmlTexSrc::Mask || t.srcKind == GlXmlTexSrc::ColoristaKey) {
                fallbackTexIds[t.id] = st.whiteFallbackTex;
                continue;
            }
            if (t.srcKind == GlXmlTexSrc::Audio || t.srcKind == GlXmlTexSrc::Spectrum ||
                t.srcKind == GlXmlTexSrc::Waveform || t.srcKind == GlXmlTexSrc::Cycle ||
                t.srcKind == GlXmlTexSrc::Curve || t.srcKind == GlXmlTexSrc::ColoristaCurves) {
                fallbackTexIds[t.id] = st.transparentFallbackTex;
                continue;
            }
            if (t.srcKind == GlXmlTexSrc::NodeGrading3D) {
                fallbackTexIds[t.id] = st.lutFallback3DTex;
                continue;
            }
            if (t.srcKind == GlXmlTexSrc::FilmConvertLut) {
                const auto enIt = scalarValues.find("filmEnable");
                const bool filmEnabled = (enIt == scalarValues.end()) ? true : (enIt->second > 0.5f);
                GLuint lutTex = 0;
                if (filmEnabled) {
                    int stock = 0;
                    const auto stIt = scalarValues.find("filmStock");
                    if (stIt != scalarValues.end() && std::isfinite(stIt->second)) {
                        stock = static_cast<int>(std::lround(stIt->second));
                    }
                    lutTex = GetOrLoadFilmConvertLutTex(st.novafx.filmconvert, stock);
                }
                fallbackTexIds[t.id] = (lutTex != 0) ? lutTex : st.transparentFallbackTex;
                continue;
            }
            if (t.srcKind == GlXmlTexSrc::FilmConvertGrain) {
                const auto enIt = scalarValues.find("grainEnable");
                const bool grainEnabled = (enIt == scalarValues.end()) ? true : (enIt->second > 0.5f);
                const auto strIt = scalarValues.find("grainStrength");
                const float grainStrength = (strIt != scalarValues.end() && std::isfinite(strIt->second))
                    ? strIt->second : 100.0f;
                GLuint grainTex = 0;
                if (grainEnabled && grainStrength > 0.0f) {
                    int stock = 0;
                    const auto stIt = scalarValues.find("filmStock");
                    if (stIt != scalarValues.end() && std::isfinite(stIt->second)) {
                        stock = static_cast<int>(std::lround(stIt->second));
                    }
                    float grainSize = 0.7f;
                    const auto szIt = scalarValues.find("grainSize");
                    if (szIt != scalarValues.end() && std::isfinite(szIt->second)) {
                        grainSize = szIt->second;
                    }
                    grainTex = GetOrCreateFilmConvertGrainTex(
                        st.novafx.filmconvert, grainSize, stock, baseW);
                }
                fallbackTexIds[t.id] = (grainTex != 0) ? grainTex : st.transparentFallbackTex;
                continue;
            }
            if (t.srcKind == GlXmlTexSrc::Video) {
                // Optional on-demand video plates (e.g. vhs/overlay_*.mp4, vhs/glitch_*.mp4).
                // Selector value 0 = None; values 1..N index imageFiles[0..N-1].
                const GLuint neutralTex = IsOsdBlueKeyVideoTex(t)
                    ? st.blueKeyFallbackTex : st.blackFallbackTex;
                std::string resolvedPath;
                if (!t.imageFiles.empty()) {
                    int rawIdx = 0;
                    if (!t.selectorParam.empty()) {
                        const auto selIt = scalarValues.find(t.selectorParam);
                        if (selIt != scalarValues.end() && std::isfinite(selIt->second)) {
                            rawIdx = static_cast<int>(std::lround(selIt->second));
                        }
                    }
                    if (rawIdx >= 1) {
                        const size_t fileIdx = static_cast<size_t>(
                            std::clamp(rawIdx - 1, 0, static_cast<int>(t.imageFiles.size()) - 1));
                        resolvedPath = ResolveOptionalAssetPath(t.imageFiles[fileIdx]);
                    }
                }
                // Bind neutral fallback when absent or until a video-plate frame decoder provides frames
                // (blue-key for OSD overlays so chromakey yields alpha=0, black for glitch plates).
                (void)resolvedPath;
                fallbackTexIds[t.id] = neutralTex;
                continue;
            }
            if (t.srcKind == GlXmlTexSrc::Image) {
                GLuint texId = 0;
                if (!t.imageFiles.empty()) {
                    size_t fileIdx = 0;
                    if (!t.selectorParam.empty()) {
                        const auto selIt = scalarValues.find(t.selectorParam);
                        if (selIt != scalarValues.end() && std::isfinite(selIt->second)) {
                            const int rawIdx = static_cast<int>(std::lround(selIt->second));
                            fileIdx = static_cast<size_t>(
                                std::clamp(rawIdx, 0, static_cast<int>(t.imageFiles.size()) - 1));
                        }
                    }
                    texId = GetOrLoadAssetTex(
                        st, t.imageFiles[fileIdx], t.filter, t.wrap, itemAssetSeqStart);
                }
                if (texId == 0) {
                    texId = GetOrCreateProcTex(st, t.procTexKind);
                }
                fallbackTexIds[t.id] = texId;
                continue;
            }
            if (t.srcKind == GlXmlTexSrc::History) {
                fallbackTexIds[t.id] = st.transparentFallbackTex;
                continue;
            }
            if (t.srcKind == GlXmlTexSrc::Quadro) {
                auto ltIt = item.layerTextures.find(t.id);
                if (ltIt != item.layerTextures.end() && ltIt->second) {
                    GrBackendTexture qBackendTex;
                    GrGLTextureInfo qGlInfo{};
                    if (SkImages::GetBackendTextureFromImage(ltIt->second, &qBackendTex, false) &&
                        GrBackendTextures::GetGLTextureInfo(qBackendTex, &qGlInfo) &&
                        qGlInfo.fID != 0) {
                        const int qw = std::max(1, ltIt->second->width());
                        const int qh = std::max(1, ltIt->second->height());
                        TexBuffer* qBuf = AcquireBuffer(st, qw, qh, t.filter, t.wrap, GL_RGBA8);
                        if (!qBuf) {
                            itemAllocOk = false;
                            break;
                        }
                        unpremulInto(qGlInfo.fID, qBuf);
                        texMap[t.id] = qBuf;
                        continue;
                    }
                }
                fallbackTexIds[t.id] = (def.id == "nova.effect.stimewarprgbae" && srcRawBuf)
                    ? srcRawBuf->tex
                    : st.transparentFallbackTex;
                continue;
            }
            if (t.srcKind == GlXmlTexSrc::Layer) {
                auto ltIt = item.layerTextures.find(t.id);
                if (ltIt != item.layerTextures.end() && ltIt->second) {
                    GrBackendTexture layerBackendTex;
                    GrGLTextureInfo layerGlInfo{};
                    if (SkImages::GetBackendTextureFromImage(ltIt->second, &layerBackendTex, false) &&
                        GrBackendTextures::GetGLTextureInfo(layerBackendTex, &layerGlInfo) &&
                        layerGlInfo.fID != 0) {
                        const int lw = std::max(1, ltIt->second->width());
                        const int lh = std::max(1, ltIt->second->height());
                        TexBuffer* layerBuf = AcquireBuffer(st, lw, lh, t.filter, t.wrap, GL_RGBA8);
                        if (!layerBuf) {
                            itemAllocOk = false;
                            break;
                        }
                        unpremulInto(layerGlInfo.fID, layerBuf);
                        texMap[t.id] = layerBuf;
                        hasOtherLayerTex = true;
                        continue;
                    }
                }
                if (t.emptyTransparent) {
                    fallbackTexIds[t.id] = st.transparentFallbackTex;
                    continue;
                }
            }
            if (t.srcKind == GlXmlTexSrc::Original || t.srcKind == GlXmlTexSrc::Layer ||
                t.srcKind == GlXmlTexSrc::ColoristaRegions ||
                t.srcKind == GlXmlTexSrc::Custom) {
                fallbackTexIds[t.id] = srcRawBuf ? srcRawBuf->tex : st.transparentFallbackTex;
                continue;
            }

            if (t.isContent && !contentAliased && iterCount == 1 && !t.isSrgb && !t.isHalf &&
                !isTargetedInAnyPass(t.id) &&
                (!def.needsSrcRaw || (t.filter == GL_LINEAR && t.wrap == GL_CLAMP_TO_EDGE))) {
                if (chainInBuf->filter != t.filter || chainInBuf->wrap != t.wrap) {
                    glBindTexture(GL_TEXTURE_2D, chainInBuf->tex);
                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, static_cast<GLint>(t.filter));
                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, static_cast<GLint>(t.filter));
                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, static_cast<GLint>(t.wrap));
                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, static_cast<GLint>(t.wrap));
                    glBindTexture(GL_TEXTURE_2D, 0);
                    chainInBuf->filter = t.filter;
                    chainInBuf->wrap = t.wrap;
                }
                texMap[t.id] = chainInBuf;
                contentAliased = true;
                continue;
            }

            if (t.isBackdrop && hasBackdropTex) {
                if (!chainBackdropBuf) {
                    chainBackdropBuf = AcquireBuffer(st, baseW, baseH, GL_LINEAR, GL_CLAMP_TO_EDGE, GL_RGBA8);
                    if (!chainBackdropBuf) {
                        itemAllocOk = false;
                        break;
                    }
                    unpremulInto(backdropGlInfo.fID, chainBackdropBuf);
                }
                if (!backdropAliased && !t.isSrgb && !t.isHalf && !isTargetedInAnyPass(t.id) &&
                    t.filter == GL_LINEAR && t.wrap == GL_CLAMP_TO_EDGE) {
                    texMap[t.id] = chainBackdropBuf;
                    backdropAliased = true;
                    continue;
                }
            }

            int tw = baseW;
            int th = baseH;
            if (!t.isContent && !t.isBackdrop) {
                if (t.width > 0 && t.height > 0) {
                    tw = t.width;
                    th = t.height;
                } else if (t.width > 0) {
                    tw = t.width;
                    th = std::max(1, static_cast<int>(std::floor(baseH * t.scale)));
                } else if (t.height > 0) {
                    tw = std::max(1, static_cast<int>(std::floor(baseW * t.scale)));
                    th = t.height;
                } else {
                    tw = std::max(1, static_cast<int>(std::floor(baseW * t.scale))) + 2 * t.margin;
                    th = std::max(1, static_cast<int>(std::floor(baseH * t.scale))) + 2 * t.margin;
                }
                if (t.pack > 1 && t.width == 0) {
                    tw = std::max(1, (tw + t.pack - 1) / t.pack);
                }
            }
            GLenum fmt = GL_RGBA8;
            if (t.isSrgb) {
                fmt = GL_SRGB8_ALPHA8;
            } else if (t.isHalf && t.srcKind != GlXmlTexSrc::State && !t.isAnalysisTarget) {
                fmt = GL_RGBA16F;
            }
            TexBuffer* buf = AcquireBuffer(st, tw, th, t.filter, t.wrap, fmt);
            if (!buf) {
                itemAllocOk = false;
                break;
            }
            if (t.isContent) {
                CopyBuffer(st, chainInBuf, buf);
            } else if (t.isBackdrop && hasBackdropTex) {
                CopyBuffer(st, chainBackdropBuf, buf);
            } else {
                ClearBuffer(buf);
            }
            texMap[t.id] = buf;
        }
        if (!itemAllocOk) {
            ReleaseUnusedChainBuffers(st, chainInBuf, chainBackdropBuf, looksEntryBuf);
            continue;
        }

        const GLenum finalFmt = inLooksBlock ? GL_RGBA16F : GL_RGBA8;
        TexBuffer* finalRawBuf = AcquireBuffer(st, baseW, baseH, GL_LINEAR, GL_CLAMP_TO_EDGE, finalFmt);
        if (!finalRawBuf) {
            ReleaseUnusedChainBuffers(st, chainInBuf, chainBackdropBuf, looksEntryBuf);
            continue;
        }
        ClearBuffer(finalRawBuf);

        auto mod360 = [](float a) -> float {
            return a - 360.0f * std::floor(a / 360.0f);
        };

        auto uploadParamVal = [](GLint loc, const GlXmlParam& p, const EvalParamVal& ev) {
            if (loc < 0) return;
            switch (p.kind) {
                case GlXmlParam::Kind::Slider: glUniform1f(loc, ev.v[0]); break;
                case GlXmlParam::Kind::Switch: glUniform1i(loc, ev.boolVal ? 1 : 0); break;
                case GlXmlParam::Kind::Selector: glUniform1i(loc, ev.intVal); break;
                case GlXmlParam::Kind::Color: glUniform4f(loc, ev.v[0], ev.v[1], ev.v[2], ev.v[3]); break;
                case GlXmlParam::Kind::Point: glUniform2f(loc, ev.v[0], ev.v[1]); break;
                case GlXmlParam::Kind::Xyz: glUniform3f(loc, ev.v[0], ev.v[1], ev.v[2]); break;
                case GlXmlParam::Kind::Orient: {
                    float mat[16];
                    BuildOrientMat4(ev.v[0], ev.v[1], ev.v[2], mat);
                    glUniformMatrix4fv(loc, 1, GL_FALSE, mat);
                    break;
                }
                case GlXmlParam::Kind::Caminho: break;
            }
        };

        auto getScalar = [&](const char* key, float defVal) -> float {
            auto it = scalarValues.find(key);
            return it != scalarValues.end() ? it->second : defVal;
        };
        auto findColorVal = [&](const char* id, float out[4]) {
            for (size_t i = 0; i < def.params.size(); ++i) {
                if (def.params[i].id == id && def.params[i].kind == GlXmlParam::Kind::Color) {
                    std::memcpy(out, evalParams[i].v, sizeof(float) * 4);
                    return;
                }
            }
        };

        const float elapsedMs = frame.hasElapsedMs ? frame.elapsedMs : frame.localTimeMs;
        const float timeSec = elapsedMs / 1000.0f;
        for (const auto& t : def.textures) {
            if (t.srcKind == GlXmlTexSrc::Audio) {
                if (TexBuffer* b = GenerateAudioTex(st, timeSec)) {
                    fallbackTexIds[t.id] = b->tex;
                }
            } else if (t.srcKind == GlXmlTexSrc::Spectrum) {
                float inCol[4] = {1.0f, 0.0f, 1.0f, 1.0f};
                float outCol[4] = {1.0f, 0.196f, 0.588f, 1.0f};
                findColorVal("insideColor", inCol);
                findColorVal("outsideColor", outCol);
                const int bands = static_cast<int>(std::lround(getScalar("bands", 64.0f)));
                const float hueDeg = getScalar("hue", 0.0f);
                const bool dynHue = getScalar("dynamicHue", 1.0f) > 0.5f;
                const bool symCol = getScalar("colorSymmetry", 1.0f) > 0.5f;
                if (TexBuffer* b = GenerateSpectrumTex(st, bands, inCol, outCol, hueDeg, dynHue, symCol, timeSec)) {
                    fallbackTexIds[t.id] = b->tex;
                }
            } else if (t.srcKind == GlXmlTexSrc::Waveform) {
                const int samples = static_cast<int>(std::lround(getScalar("samples", 120.0f)));
                const int disp = static_cast<int>(std::lround(getScalar("display", 1.0f)));
                if (TexBuffer* b = GenerateWaveformTex(st, samples, disp, timeSec)) {
                    fallbackTexIds[t.id] = b->tex;
                }
            } else if (t.srcKind == GlXmlTexSrc::Cycle) {
                const int preset = static_cast<int>(std::lround(
                    evalParamAt(t.cyclePresetParam.empty() ? (t.id + "Preset") : t.cyclePresetParam, 0, 0.0f, frame.localTimeMs)));
                if (TexBuffer* b = GenerateCycleTex(st, preset)) {
                    fallbackTexIds[t.id] = b->tex;
                }
            } else if (t.srcKind == GlXmlTexSrc::Curve) {
                auto propText = [&](const char* name) -> std::string {
                    for (const Property& prop : layerEffect.props) {
                        if (prop.name == name) return prop.text;
                    }
                    return {};
                };
                const std::vector<CurvePt> mPts = ParseNovaCurvePoints(propText("novaCurveMaster"));
                const std::vector<CurvePt> rPts = ParseNovaCurvePoints(propText("novaCurveRed"));
                const std::vector<CurvePt> gPts = ParseNovaCurvePoints(propText("novaCurveGreen"));
                const std::vector<CurvePt> bPts = ParseNovaCurvePoints(propText("novaCurveBlue"));
                if (!mPts.empty() || !rPts.empty() || !gPts.empty() || !bPts.empty()) {
                    if (TexBuffer* b = GenerateCurveTexFromPoints(st, mPts, rPts, gPts, bPts)) {
                        fallbackTexIds[t.id] = b->tex;
                    }
                } else if (TexBuffer* b = GenerateCurveTex(
                        st,
                        evalParamAt("curveContrast", 0, 0.0f, frame.localTimeMs),
                        evalParamAt("curveShadows", 0, 0.0f, frame.localTimeMs),
                        evalParamAt("curveMidtones", 0, 0.0f, frame.localTimeMs),
                        evalParamAt("curveHighlights", 0, 0.0f, frame.localTimeMs),
                        evalParamAt("curveRed", 0, 0.0f, frame.localTimeMs),
                        evalParamAt("curveGreen", 0, 0.0f, frame.localTimeMs),
                        evalParamAt("curveBlue", 0, 0.0f, frame.localTimeMs))) {
                    fallbackTexIds[t.id] = b->tex;
                }
            } else if (t.srcKind == GlXmlTexSrc::ColoristaCurves) {
                if (TexBuffer* b = GenerateColoristaCurvesTex(st, getScalar("contrast", 0.0f))) {
                    fallbackTexIds[t.id] = b->tex;
                }
            } else if (t.srcKind == GlXmlTexSrc::NodeGrading3D) {
                float liftCol[4] = {1.0f, 1.0f, 1.0f, 0.5f};
                float gammaCol[4] = {1.0f, 1.0f, 1.0f, 0.5f};
                float gainCol[4] = {1.0f, 1.0f, 1.0f, 0.5f};
                float filtCol[4] = {1.0f, 1.0f, 1.0f, 1.0f};
                findColorVal("lift", liftCol);
                findColorVal("gamma", gammaCol);
                findColorVal("gain", gainCol);
                findColorVal("colorFilter", filtCol);
                const float chMix[9] = {
                    getScalar("rRed", 100.0f), getScalar("rGreen", 0.0f), getScalar("rBlue", 0.0f),
                    getScalar("gRed", 0.0f), getScalar("gGreen", 100.0f), getScalar("gBlue", 0.0f),
                    getScalar("bRed", 0.0f), getScalar("bGreen", 0.0f), getScalar("bBlue", 100.0f),
                };
                fallbackTexIds[t.id] = GetOrBakeNodeGrading3D(
                    st,
                    static_cast<int>(std::lround(getScalar("toneMapping", 0.0f))),
                    liftCol, gammaCol, gainCol,
                    getScalar("temperature", 0.0f),
                    getScalar("tint", 0.0f),
                    getScalar("exposure", 0.0f),
                    filtCol,
                    getScalar("hueShift", 0.0f),
                    getScalar("saturation", 0.0f),
                    getScalar("contrast", -0.5f),
                    chMix);
            }
        }

        auto bindProgramUniforms = [&](const CachedProgram* prog, int iterIdx, int curIterCount) {
            if (prog->locAcZero >= 0) glUniform1i(prog->locAcZero, 0);
            if (prog->locAcEscalaDePixel >= 0) glUniform1f(prog->locAcEscalaDePixel, pixelScale);
            if (prog->locAcTime >= 0) glUniform1f(prog->locAcTime, timeSec);
            if (prog->locAcAspect >= 0) glUniform1f(prog->locAcAspect, static_cast<float>(baseW) / static_cast<float>(baseH));
            if (prog->locAcScreenSize >= 0) glUniform2f(prog->locAcScreenSize, screenW, screenH);
            if (prog->locAcTamanhoDaTela >= 0) glUniform2f(prog->locAcTamanhoDaTela, screenW, screenH);
            if (prog->locAcTamanhoDaCamada >= 0) glUniform2f(prog->locAcTamanhoDaCamada, layerW, layerH);
            if (prog->locAcFrameDuration >= 0) glUniform1f(prog->locAcFrameDuration, frame.fps > 0.0f ? 1.0f / frame.fps : 1.0f / 30.0f);
            if (prog->locAcProgress >= 0) glUniform1f(prog->locAcProgress, progress);
            if (prog->locAcDuracaoDaCamada >= 0) glUniform1f(prog->locAcDuracaoDaCamada, durMs / 1000.0f);
            if (prog->locAcRascunho >= 0) glUniform1i(prog->locAcRascunho, 0);
            if (prog->locAcCentroDaCamadaPx >= 0) glUniform2f(prog->locAcCentroDaCamadaPx, layerCx, layerCy);
            if (prog->locAcCentroDaCamadaNorm >= 0) glUniform2f(prog->locAcCentroDaCamadaNorm, layerCx / screenW, (screenH - layerCy) / screenH);
            if (prog->locAcCentroDaCamada >= 0) glUniform2f(prog->locAcCentroDaCamada, layerCx / screenW, layerCy / screenH);
            if (prog->locAcIteration >= 0) glUniform1i(prog->locAcIteration, iterIdx);
            if (prog->locAcIterationCount >= 0) glUniform1i(prog->locAcIterationCount, curIterCount);
            if (prog->locAcProporcaoDoNode >= 0) glUniform2f(prog->locAcProporcaoDoNode, screenW / maxScreenDim, screenH / maxScreenDim);
            if (prog->locAcEntradaDePe >= 0) glUniform1i(prog->locAcEntradaDePe, 1);
            if (prog->locAcCamada >= 0) glUniform2f(prog->locAcCamada, camX, camY);
            if (prog->locAcCamadaOrigem >= 0) glUniform2f(prog->locAcCamadaOrigem, origX, origY);
            if (prog->locAcCamadaParaTela >= 0) glUniformMatrix3fv(prog->locAcCamadaParaTela, 1, GL_FALSE, kIdentMat3);
            if (prog->locAcParaTela >= 0) glUniformMatrix3fv(prog->locAcParaTela, 1, GL_FALSE, kIdentMat3);
            if (prog->locAcCamadaPropria >= 0) glUniform1i(prog->locAcCamadaPropria, (!hasOtherLayerTex && def.hasLayerSelfFallback) ? 1 : 0);
            if (prog->locAcFolgaDaCamada >= 0) glUniform2f(prog->locAcFolgaDaCamada, 1.0f, 1.0f);
            if (prog->locAcAlemDaTela >= 0) glUniform2f(prog->locAcAlemDaTela, 1.0f, 1.0f);
            if (prog->locAcEntradaAlemDaTela >= 0) glUniform2f(prog->locAcEntradaAlemDaTela, 1.0f, 1.0f);
            if (prog->locAcVelocidadeDoAm >= 0) glUniform2f(prog->locAcVelocidadeDoAm, 0.0f, 0.0f);
            if (prog->locAcGiroPorQuadroDoAm >= 0) glUniform1f(prog->locAcGiroPorQuadroDoAm, 0.0f);
            if (prog->locAcEscalaPorQuadroDoAm >= 0) glUniform1f(prog->locAcEscalaPorQuadroDoAm, 0.0f);
            if (prog->locAcPivoDoAm >= 0) glUniform2f(prog->locAcPivoDoAm, 0.0f, 0.0f);
            if (prog->locAcStateFresh >= 0) glUniform1i(prog->locAcStateFresh, 1);
            if (prog->locAcAmostras >= 0) glUniform1i(prog->locAcAmostras, shutterAmostras);
            if (prog->locAcMapaDeOutraCamada >= 0) glUniform1i(prog->locAcMapaDeOutraCamada, hasOtherLayerTex ? 1 : 0);
            if (prog->locAcCaixaDoTexto >= 0) glUniform4f(prog->locAcCaixaDoTexto, frame.textBox[0], frame.textBox[1], frame.textBox[2], frame.textBox[3]);
            if (prog->locAcTamanhoDoTexto >= 0) glUniform1f(prog->locAcTamanhoDoTexto, frame.textSize);
            if (prog->locAcGlyphCount >= 0) glUniform1i(prog->locAcGlyphCount, std::clamp(frame.glyphCount, 0, GlXmlFrameInfo::kMaxGlyphBoxes));
            if (prog->locAcGlyphBoxes >= 0) glUniform4fv(prog->locAcGlyphBoxes, GlXmlFrameInfo::kMaxGlyphBoxes, frame.glyphBoxes);
            if (prog->locAcCamera3D >= 0) glUniform1i(prog->locAcCamera3D, frame.hasCamera3D ? 1 : 0);
            if (prog->locAcCameraInvVP >= 0) glUniformMatrix4fv(prog->locAcCameraInvVP, 1, GL_FALSE, frame.hasCamera3D ? frame.cameraInvVP : defaultInvVP);
            if (prog->locAcCameraOlho >= 0) {
                const float* o = frame.hasCamera3D ? frame.cameraOlho : defaultOlho;
                glUniform3f(prog->locAcCameraOlho, o[0], o[1], o[2]);
            }
            if (prog->locAcCameraOlhoNova >= 0) {
                const float* o = frame.hasCamera3D ? frame.cameraOlhoNova : defaultOlho;
                glUniform3f(prog->locAcCameraOlhoNova, o[0], o[1], o[2]);
            }
            if (prog->locGradacaoPosExposicao >= 0) {
                glUniform1f(prog->locGradacaoPosExposicao, std::pow(2.0f, getScalar("exposure", 0.0f)));
            }
            const int mtActiveInt = tileState.active ? 1 : 0;
            if (prog->locAcMtAtivo >= 0) glUniform1i(prog->locAcMtAtivo, mtActiveInt);
            if (prog->locAcMtCentro >= 0) glUniform2f(prog->locAcMtCentro, tileState.centro[0], tileState.centro[1]);
            if (prog->locAcMtTam >= 0) glUniform2f(prog->locAcMtTam, tileState.tam[0], tileState.tam[1]);
            if (prog->locAcMtSaida >= 0) glUniform2f(prog->locAcMtSaida, tileState.saida[0], tileState.saida[1]);
            if (prog->locAcMtEspelhar >= 0) glUniform1i(prog->locAcMtEspelhar, tileState.espelhar);
            if (prog->locAcMtFase >= 0) glUniform1f(prog->locAcMtFase, tileState.fase);
            if (prog->locAcMtFaseH >= 0) glUniform1i(prog->locAcMtFaseH, tileState.faseH);
            if (prog->locMtAtivo >= 0) glUniform1i(prog->locMtAtivo, mtActiveInt);
            if (prog->locMtCentro >= 0) glUniform2f(prog->locMtCentro, tileState.centro[0], tileState.centro[1]);
            if (prog->locMtTam >= 0) glUniform2f(prog->locMtTam, tileState.tam[0], tileState.tam[1]);
            if (prog->locMtSaida >= 0) glUniform2f(prog->locMtSaida, tileState.saida[0], tileState.saida[1]);
            if (prog->locMtEspelhar >= 0) glUniform1i(prog->locMtEspelhar, tileState.espelhar);
            if (prog->locMtFase >= 0) glUniform1f(prog->locMtFase, tileState.fase);
            if (prog->locMtFaseH >= 0) glUniform1i(prog->locMtFaseH, tileState.faseH);

            for (size_t i = 0; i < def.params.size(); ++i) {
                if (def.params[i].kind == GlXmlParam::Kind::Caminho) {
                    if (i < prog->caminhoLocs.size()) {
                        const auto& cl = prog->caminhoLocs[i];
                        if (cl.count >= 0 || cl.p0 >= 0 || cl.p1 >= 0) {
                            float p0[99 * 4];
                            float p1[99 * 4];
                            const int segCount = BuildCaminhoSegments(evalParams[i].intVal, p0, p1);
                            if (cl.count >= 0) glUniform1i(cl.count, segCount);
                            if (cl.proporcao >= 0) glUniform2f(cl.proporcao, screenW / maxScreenDim, screenH / maxScreenDim);
                            if (cl.p0 >= 0) glUniform4fv(cl.p0, 99, p0);
                            if (cl.p1 >= 0) glUniform4fv(cl.p1, 99, p1);
                        }
                    }
                    continue;
                }
                uploadParamVal(prog->paramLocs[i], def.params[i], evalParams[i]);
                if (i < prog->paramFimLocs.size()) {
                    uploadParamVal(prog->paramFimLocs[i], def.params[i], evalParamsFim[i]);
                }
            }

            if (def.id == "nova.effect.bccripple") {
                constexpr float kPi = 3.14159265358979323846f;
                constexpr float kDegToRad = kPi / 180.0f;
                const float height = getScalar("height", 35.0f);
                const float perpHeight = getScalar("perpHeight", 0.0f);
                const float waveWidth = getScalar("waveWidth", 40.0f);
                const float speed = getScalar("speed", 1.0f);
                const float phase = getScalar("phase", 0.0f);
                const int waveForm = static_cast<int>(std::lround(getScalar("waveForm", 0.0f)));
                const int chaosWave = static_cast<int>(std::lround(getScalar("chaosWave", 0.0f)));
                const float chaosBlend = std::clamp(getScalar("chaosBlend", 0.0f) * 0.01f, 0.0f, 1.0f);
                const float waveDist = std::clamp(getScalar("waveDistortion", 0.0f) * 0.01f, -1.0f, 1.0f);
                const int intensity = static_cast<int>(std::lround(getScalar("intensity", 1.0f)));
                const float stretch = getScalar("stretch", 0.0f);
                const float stretchAngle = getScalar("stretchAngle", 90.0f);
                const float lightLevel = getScalar("lightLevel", 50.0f);
                const float lightWidth = getScalar("lightWidth", 40.0f);
                const float lightFocus = getScalar("lightFocus", 30.0f);
                const float lightElevation = getScalar("lightElevation", 75.0f);
                const float ambientLight = getScalar("ambientLight", 100.0f);
                const int pin = static_cast<int>(std::lround(getScalar("pin", 1.0f)));

                const float rpFase = mod360(-phase - 360.0f * speed * timeSec);
                const float iScale = (intensity == 0) ? 0.1f : (intensity == 2 ? 10.0f : 1.0f);
                const float rpAltura = height * iScale;
                const float rpPerp = perpHeight * iScale;
                const float rpMeia = (intensity == 2) ? (waveWidth * 5.0f) : waveWidth;
                const int rpNivel = static_cast<int>(std::lround(lightLevel * 2.56f));
                const int rpAmb = static_cast<int>(std::lround(ambientLight * 2.56f));
                const bool rpLuzAtiva = lightElevation < 100.0f;
                const float e = std::max(0.0f, 100.0f - lightElevation);
                const float rpEf = e * 0.1f;
                const float rpEt = rpEf * 2.0f + 1.0f;
                const float rpM = 0.35f;
                const float rpAspecto = (stretch >= 0.0f) ? (1.0f + stretch * 0.01f) : (1.0f / std::max(0.01f, 1.0f - stretch * 0.01f));
                const float rpAngEst = mod360(-std::round(stretchAngle));

                static const int kPinX[9] = {0, 1, 2, 3, 0, 4, 0, 1, 0};
                static const int kPinY[9] = {0, 1, 2, 0, 3, 0, 4, 0, 1};
                const int pinClamped = std::clamp(pin, 0, 8);
                const int rpPinoX = kPinX[pinClamped];
                const int rpPinoY = kPinY[pinClamped];

                auto spectrumVal = [](int specIdx, float t) -> float {
                    uint32_t s = static_cast<uint32_t>(specIdx + 1) * 0x9E3779B9u;
                    float sum = 0.0f;
                    const int harms = 3 + (specIdx % 5);
                    for (int h = 1; h <= harms; ++h) {
                        s ^= s << 13; s ^= s >> 17; s ^= s << 5;
                        float amp = 1.0f / static_cast<float>(h);
                        float ph = static_cast<float>(s & 1023u) / 1024.0f * 2.0f * kPi;
                        sum += amp * std::sin(2.0f * kPi * static_cast<float>(h) * t + ph);
                    }
                    return std::clamp(sum * 0.7f, -1.0f, 1.0f);
                };
                auto waveSample = [&](int form, float t) -> float {
                    t = t - std::floor(t);
                    if (waveDist != 0.0f) {
                        const float p = (waveDist > 0.0f) ? (1.0f + waveDist * 2.0f) : (1.0f / (1.0f - waveDist * 2.0f));
                        t = (t < 0.5f) ? (0.5f * std::pow(2.0f * t, p)) : (1.0f - 0.5f * std::pow(2.0f * (1.0f - t), p));
                    }
                    switch (form) {
                        case 0: return std::sin(2.0f * kPi * t);
                        case 1: {
                            if (t < 0.25f) return 4.0f * t;
                            if (t < 0.75f) return 2.0f - 4.0f * t;
                            return 4.0f * t - 4.0f;
                        }
                        case 2: return t < 0.5f ? 1.0f : -1.0f;
                        case 3: return 1.0f - 2.0f * t;
                        case 4: {
                            float u = (t < 0.5f) ? (4.0f * t - 1.0f) : (4.0f * (t - 0.5f) - 1.0f);
                            float v = std::sqrt(std::max(0.0f, 1.0f - u * u));
                            return t < 0.5f ? v : -v;
                        }
                        case 5: {
                            float u = 2.0f * t - 1.0f;
                            return std::sqrt(std::max(0.0f, 1.0f - u * u));
                        }
                        case 6: {
                            float u = 2.0f * t - 1.0f;
                            return 1.0f - std::sqrt(std::max(0.0f, 1.0f - u * u));
                        }
                        case 7: return std::fabs(std::sin(kPi * t));
                        default: return spectrumVal(std::max(0, form - 8), t);
                    }
                };

                float rpOnda[91 * 4] = {};
                for (int deg = 0; deg < 362; ++deg) {
                    const float t = static_cast<float>(deg % 360) / 360.0f;
                    const float w0 = waveSample(waveForm, t);
                    const float w1 = waveSample(8 + std::clamp(chaosWave, 0, 13), t);
                    rpOnda[deg] = w0 + (w1 - w0) * chaosBlend;
                }

                const float halfW = std::clamp(lightWidth * 1.8f, 1.0f, 179.0f);
                const float l2c = 180.0f - halfW;
                const float l30 = 180.0f + halfW;
                const float kFoco = -lightFocus * 0.01f;
                const float sElev = std::clamp(e / 100.0f, 0.0f, 1.0f);
                const float elevDeg = 90.0f * (sElev * sElev * (3.0f - 2.0f * sElev));
                auto loboFn = [&](float y) -> float {
                    y = mod360(y);
                    if (y >= l30 || y <= l2c) return 0.0f;
                    float u = 1.0f;
                    if (y < 180.0f) u = (y - l2c) / halfW;
                    else if (y > 180.0f) u = (l30 - y) / halfW;
                    const float c = std::clamp(u * (u * kFoco + (1.0f - kFoco)), 0.0f, 1.0f);
                    return std::floor(static_cast<float>(rpNivel) * c);
                };
                auto loboCruFn = [&](int idx, float& outA, float& outB) {
                    const float x = static_cast<float>(idx) + rpFase;
                    const float sv = std::sin(x * kDegToRad);
                    const float sv2 = std::sin((x - 0.1f) * kDegToRad);
                    float ac = std::acos(std::clamp(sv, -1.0f, 1.0f)) / kDegToRad;
                    if (sv > sv2) ac = -ac;
                    outA = loboFn(ac + elevDeg);
                    outB = loboFn(ac - elevDeg);
                };
                float rpLuz[91 * 4] = {};
                for (int deg = 0; deg < 362; ++deg) {
                    float aM2, bM2, aM1, bM1, a0, b0, aP1, bP1, aP2, bP2;
                    loboCruFn(deg - 2, aM2, bM2);
                    loboCruFn(deg - 1, aM1, bM1);
                    loboCruFn(deg, a0, b0);
                    loboCruFn(deg + 1, aP1, bP1);
                    loboCruFn(deg + 2, aP2, bP2);
                    const float la = std::clamp(std::floor((aM2 + aP2) * 0.1f + (aM1 + a0 + aP1) * 0.26666668f), 0.0f, 2047.0f);
                    const float lb = std::clamp(std::floor((bM2 + bP2) * 0.1f + (bM1 + b0 + bP1) * 0.26666668f), 0.0f, 2047.0f);
                    rpLuz[deg] = la + 2048.0f * lb;
                }

                if (prog->locRpOnda >= 0) glUniform4fv(prog->locRpOnda, 91, rpOnda);
                if (prog->locRpLuz >= 0) glUniform4fv(prog->locRpLuz, 91, rpLuz);
                if (prog->locRpFase >= 0) glUniform1f(prog->locRpFase, rpFase);
                if (prog->locRpAltura >= 0) glUniform1f(prog->locRpAltura, rpAltura);
                if (prog->locRpPerp >= 0) glUniform1f(prog->locRpPerp, rpPerp);
                if (prog->locRpMeia >= 0) glUniform1f(prog->locRpMeia, rpMeia);
                if (prog->locRpNivel >= 0) glUniform1i(prog->locRpNivel, rpNivel);
                if (prog->locRpAmb >= 0) glUniform1i(prog->locRpAmb, rpAmb);
                if (prog->locRpLuzAtiva >= 0) glUniform1i(prog->locRpLuzAtiva, rpLuzAtiva ? 1 : 0);
                if (prog->locRpEf >= 0) glUniform1f(prog->locRpEf, rpEf);
                if (prog->locRpEt >= 0) glUniform1f(prog->locRpEt, rpEt);
                if (prog->locRpM >= 0) glUniform1f(prog->locRpM, rpM);
                if (prog->locRpAspecto >= 0) glUniform1f(prog->locRpAspecto, rpAspecto);
                if (prog->locRpAngEst >= 0) glUniform1f(prog->locRpAngEst, rpAngEst);
                if (prog->locRpPinoX >= 0) glUniform1i(prog->locRpPinoX, rpPinoX);
                if (prog->locRpPinoY >= 0) glUniform1i(prog->locRpPinoY, rpPinoY);
            } else if (def.id == "nova.effect.bccrippledissolve") {
                const int animation = static_cast<int>(std::lround(getScalar("animation", 1.0f)));
                const float percentDone = getScalar("percentDone", 50.0f);
                const float t = (animation == 0) ? progress : std::clamp(percentDone * 0.01f, 0.0f, 1.0f);
                const float s = 1.0f - t;
                const float radiusPeak = getScalar("radiusPeak", 500.0f);
                const float height = getScalar("height", 30.0f);
                const float perpHeight = getScalar("perpHeight", 0.0f);
                const float waveWidth = getScalar("waveWidth", 50.0f);
                const float widthIncrease = getScalar("widthIncrease", 300.0f);
                const float speed = getScalar("speed", 20.0f);
                const float phase = getScalar("phase", 0.0f);
                const float insideRadius = getScalar("insideRadius", 400.0f);
                const float fallOff = getScalar("fallOff", 50.0f);
                const float lightLevel = getScalar("lightLevel", 75.0f);
                const float lightWidth = getScalar("lightWidth", 50.0f);
                const float lightFocus = getScalar("lightFocus", -90.0f);
                const float lightElevation = getScalar("lightElevation", 75.0f);
                const bool dissolver = getScalar("dissolver", 1.0f) > 0.5f;
                const float dissolveDuration = getScalar("dissolveDuration", 60.0f);
                const float heightScale = getScalar("heightScale", 100.0f) * 0.01f;
                const float widthScale = getScalar("widthScale", 100.0f) * 0.01f;
                const float speedScale = getScalar("speedScale", 100.0f) * 0.01f;

                const float rdAltura = height * heightScale * s;
                const float rdPerp = perpHeight * heightScale * s;
                const float rdMeia = waveWidth * widthScale * (1.0f + widthIncrease * 0.01f * t);
                const float rdRaio = radiusPeak * std::min(2.0f * t, 1.0f);
                const float rdInterno = insideRadius * std::min(2.0f * t, 1.0f);
                const float rdQueda = fallOff * 0.01f;
                const float rdFase = mod360(-phase - 360.0f * speed * speedScale * timeSec);
                const int rdNivel = static_cast<int>(std::lround(lightLevel * 2.56f * s));
                int rdK8 = 255;
                if (dissolver) {
                    const float D = std::max(1.0f, dissolveDuration);
                    const float p = t * 100.0f;
                    const float k = std::clamp((50.0f + 0.5f * D - p) / D, 0.0f, 1.0f);
                    rdK8 = static_cast<int>(std::lround(k * 255.0f));
                }
                const bool rdLuzAtiva = lightElevation < 100.0f;
                const float e = std::max(0.0f, 100.0f - lightElevation);
                const float sElev = std::clamp(e / 100.0f, 0.0f, 1.0f);
                const float rdElev = 90.0f * (sElev * sElev * (3.0f - 2.0f * sElev));
                const float rdEf = e * 0.1f;
                const float rdEt = rdEf * 2.0f + 1.0f;
                const float rdM = 0.35f;
                const float halfW = std::clamp(lightWidth * 1.8f, 1.0f, 179.0f);
                const float kFoco = -lightFocus * 0.01f;

                if (prog->locRdAltura >= 0) glUniform1f(prog->locRdAltura, rdAltura);
                if (prog->locRdMeia >= 0) glUniform1f(prog->locRdMeia, rdMeia);
                if (prog->locRdPerp >= 0) glUniform1f(prog->locRdPerp, rdPerp);
                if (prog->locRdInterno >= 0) glUniform1f(prog->locRdInterno, rdInterno);
                if (prog->locRdRaio >= 0) glUniform1f(prog->locRdRaio, rdRaio);
                if (prog->locRdQueda >= 0) glUniform1f(prog->locRdQueda, rdQueda);
                if (prog->locRdFase >= 0) glUniform1f(prog->locRdFase, rdFase);
                if (prog->locRdNivel >= 0) glUniform1i(prog->locRdNivel, rdNivel);
                if (prog->locRdK8 >= 0) glUniform1i(prog->locRdK8, rdK8);
                if (prog->locRdLuzAtiva >= 0) glUniform1i(prog->locRdLuzAtiva, rdLuzAtiva ? 1 : 0);
                if (prog->locRdElev >= 0) glUniform1f(prog->locRdElev, rdElev);
                if (prog->locRdEf >= 0) glUniform1f(prog->locRdEf, rdEf);
                if (prog->locRdEt >= 0) glUniform1f(prog->locRdEt, rdEt);
                if (prog->locRdM >= 0) glUniform1f(prog->locRdM, rdM);
                if (prog->locRdLobo >= 0) glUniform4f(prog->locRdLobo, 180.0f - halfW, 180.0f + halfW, halfW, halfW);
                if (prog->locRdFoco >= 0) glUniform2f(prog->locRdFoco, kFoco, 1.0f - kFoco);
            } else if (def.id == "nova.effect.aedropshadow") {
                constexpr double kDegToRad = 3.14159265358979323846 / 180.0;
                const double pScale = static_cast<double>(pixelScale);
                const double dir = static_cast<double>(getScalar("direction", 135.0f));
                const double dist = std::max(0.0, static_cast<double>(getScalar("shadowDistance", 5.0f))) * pScale;
                const double softness = std::max(0.0, static_cast<double>(getScalar("softness", 0.0f))) * pScale;
                const float opacity = std::clamp(getScalar("opacity", 0.5f), 0.0f, 1.0f);
                const double theta = (90.0 - dir) * kDegToRad;
                const int dsDx = static_cast<int>(std::trunc(std::cos(theta) * dist));
                const int dsDy = static_cast<int>(std::trunc(-std::sin(theta) * dist));
                const double dsRaio = softness * 0.5 / 2.71;
                const int dsN = std::clamp(static_cast<int>(std::ceil(dsRaio)), 0, 255);
                if (prog->locDsDx >= 0) glUniform1i(prog->locDsDx, dsDx);
                if (prog->locDsDy >= 0) glUniform1i(prog->locDsDy, dsDy);
                if (prog->locDsRaio >= 0) glUniform1f(prog->locDsRaio, static_cast<float>(dsRaio));
                if (prog->locDsN >= 0) glUniform1i(prog->locDsN, dsN);
                if (prog->locDsOpacidade >= 0) glUniform1f(prog->locDsOpacidade, opacity);
            }
        };

        bool hasAnalysisPass = false;
        for (const auto& p : def.passes) {
            if (!p.analysisSource.empty()) {
                hasAnalysisPass = true;
                break;
            }
        }

        LayerFxCacheEntry* cacheEntry = nullptr;
        int stateFresh = 1;
        bool anyHistoryActive = false;
        int maxHistoryNeeded = 0;

        if (def.needsHistory || def.needsState || hasAnalysisPass) {
            const std::string cacheKey = std::to_string(frame.layerId) + "#" +
                                         std::to_string(item.effectIndex) + "#" + def.id;
            auto [it, inserted] = st.fxCache.emplace(cacheKey, LayerFxCacheEntry{});
            cacheEntry = &it->second;
            if (inserted) {
                cacheEntry->key = cacheKey;
                cacheEntry->effectId = def.id;
            }
            cacheEntry->lastUsedSeq = ++st.fxCacheSeq;

            const float frameMs = frame.fps > 0.0f ? (1000.0f / frame.fps) : (1000.0f / 30.0f);
            const float dtMs = frame.localTimeMs - cacheEntry->lastTimeMs;
            const bool dimChanged = (cacheEntry->w != baseW || cacheEntry->h != baseH);
            const bool isFresh = inserted || dimChanged || cacheEntry->lastTimeMs < -1e8f ||
                                 dtMs <= 0.0f || dtMs > frameMs * 2.5f;
            stateFresh = isFresh ? 1 : 0;

            if (isFresh) {
                ClearEntryHistory(st, *cacheEntry);
                ClearEntryState(st, *cacheEntry, &def, dimChanged);
                cacheEntry->trackedBlobs.clear();
                cacheEntry->nextBlobId = 1;
            }

            for (const auto& t : def.textures) {
                if (t.srcKind == GlXmlTexSrc::History) {
                    const bool active = t.activeWhenParam.empty() || std::fabs(tokenVal(t.activeWhenParam)) > 1e-6f;
                    if (!active) {
                        fallbackTexIds[t.id] = st.transparentFallbackTex;
                        continue;
                    }
                    anyHistoryActive = true;
                    int spacing = 1;
                    if (!t.historySpacingParam.empty()) {
                        spacing = std::max(1, static_cast<int>(std::lround(tokenVal(t.historySpacingParam))));
                    }
                    const int effOffset = std::max(1, t.historyOffset * spacing);
                    maxHistoryNeeded = std::max(maxHistoryNeeded, effOffset);
                    const size_t ringIdx = static_cast<size_t>(effOffset - 1);
                    if (ringIdx < cacheEntry->historyRing.size() && cacheEntry->historyRing[ringIdx].tex != 0) {
                        fallbackTexIds[t.id] = cacheEntry->historyRing[ringIdx].tex;
                    } else {
                        fallbackTexIds[t.id] = st.transparentFallbackTex;
                    }
                } else if (t.srcKind == GlXmlTexSrc::Quadro) {
                    anyHistoryActive = true;
                    if (def.id == "nova.effect.stimewarprgbae") {
                        maxHistoryNeeded = std::max(maxHistoryNeeded, 8);
                        if (texMap.find(t.id) == texMap.end()) {
                            const char* shiftParam = (t.id == "quadroR") ? "shiftR" : ((t.id == "quadroG") ? "shiftG" : "shiftB");
                            const int shiftFrames = nova_fx::timefx::ClampChannelShift(tokenVal(shiftParam));
                            if (shiftFrames < 0 && !cacheEntry->historyRing.empty()) {
                                const size_t ringIdx = static_cast<size_t>(std::max(0, -shiftFrames - 1));
                                if (ringIdx < cacheEntry->historyRing.size() && cacheEntry->historyRing[ringIdx].tex != 0) {
                                    fallbackTexIds[t.id] = cacheEntry->historyRing[ringIdx].tex;
                                } else {
                                    fallbackTexIds[t.id] = srcRawBuf ? srcRawBuf->tex : st.transparentFallbackTex;
                                }
                            } else {
                                fallbackTexIds[t.id] = srcRawBuf ? srcRawBuf->tex : st.transparentFallbackTex;
                            }
                        }
                    } else {
                        const int delay = std::max(1, static_cast<int>(std::abs(std::lround(tokenVal("delayFrames")))));
                        maxHistoryNeeded = std::max(maxHistoryNeeded, delay);
                        const size_t ringIdx = static_cast<size_t>(delay - 1);
                        if (ringIdx < cacheEntry->historyRing.size() && cacheEntry->historyRing[ringIdx].tex != 0) {
                            fallbackTexIds[t.id] = cacheEntry->historyRing[ringIdx].tex;
                        } else {
                            fallbackTexIds[t.id] = st.transparentFallbackTex;
                        }
                    }
                } else if (t.srcKind == GlXmlTexSrc::State) {
                    auto bufIt = texMap.find(t.id);
                    if (bufIt == texMap.end() || !bufIt->second) continue;
                    auto stIt = cacheEntry->stateTextures.find(t.id);
                    if (stIt != cacheEntry->stateTextures.end() &&
                        stIt->second.tex != 0 &&
                        stIt->second.w == bufIt->second->w &&
                        stIt->second.h == bufIt->second->h &&
                        (t.stateMemoryCache || !isFresh)) {
                        BlitCachedTexToBuffer(st, stIt->second, bufIt->second);
                    } else {
                        ClearBuffer(bufIt->second);
                    }
                }
            }
        }

        auto bindStateFresh = [&](const CachedProgram* prog) {
            if (prog && prog->locAcStateFresh >= 0) {
                glUniform1i(prog->locAcStateFresh, stateFresh);
            }
        };

        size_t maxBoundUnit = 0;
        const CachedProgram* activeProg = nullptr;
        if (sharedProg) {
            glUseProgram(sharedProg->program);
            activeProg = sharedProg;
            bindProgramUniforms(sharedProg, 0, iterCount);
            bindStateFresh(sharedProg);
        }

        bool itemPassOk = true;
        for (int iterIdx = 0; iterIdx < iterCount && itemPassOk; ++iterIdx) {
            if (sharedProg && iterIdx > 0 && sharedProg->locAcIteration >= 0) {
                glUniform1i(sharedProg->locAcIteration, iterIdx);
            }

            for (size_t passIdx = 0; passIdx < def.passes.size(); ++passIdx) {
                const GlXmlPass& pass = def.passes[passIdx];

                if (!pass.skipIfZero.empty()) {
                    bool allZero = true;
                    for (const auto& name : pass.skipIfZero) {
                        if (std::fabs(tokenVal(name)) > 1e-6f) {
                            allZero = false;
                            break;
                        }
                    }
                    if (allZero) continue;
                }
                if (!pass.skipIfDifferent.first.empty() && !pass.skipIfDifferent.second.empty()) {
                    if (std::fabs(tokenVal(pass.skipIfDifferent.first) - tokenVal(pass.skipIfDifferent.second)) > 1e-6f) {
                        continue;
                    }
                }
                if (!pass.skipIfEqual.first.empty() && !pass.skipIfEqual.second.empty()) {
                    if (std::fabs(tokenVal(pass.skipIfEqual.first) - tokenVal(pass.skipIfEqual.second)) <= 1e-6f) {
                        continue;
                    }
                }

                if (def.id == "nova.effect.ssharpen" && passIdx < 48u && pass.targets.size() == 1) {
                    const int passe = static_cast<int>(passIdx < 24u ? passIdx : passIdx - 24u);
                    const int nivel = passe / 6;
                    const int j = passe - nivel * 6;
                    if (j > 0) {
                        const int iteracao = j / 2;
                        const float smallDetail = getScalar("smallDetailSize", 2.4f);
                        const float sigma = 0.5f * smallDetail * pixelScale * std::ldexp(1.0f, nivel);
                        const float r = 3.0f * sigma * std::ldexp(1.0f, 2 - iteracao) / 7.93725393f;
                        if (r <= 1.0f) {
                            const char* srcName = ((j & 1) == 1) ? "t1" : "t2";
                            auto srcIt = texMap.find(srcName);
                            auto dstIt = texMap.find(pass.targets[0]);
                            if (srcIt != texMap.end() && srcIt->second &&
                                dstIt != texMap.end() && dstIt->second &&
                                srcIt->second != dstIt->second) {
                                CopyBuffer(st, srcIt->second, dstIt->second);
                                if (activeProg) {
                                    glUseProgram(activeProg->program);
                                }
                                continue;
                            }
                        }
                    }
                }

                if (!pass.analysisSource.empty()) {
                    auto srcIt = texMap.find(pass.analysisSource);
                    TexBuffer* srcAnalysisBuf = (srcIt != texMap.end()) ? srcIt->second : nullptr;
                    TexBuffer* dstAnalysisBuf = finalRawBuf;
                    if (!pass.targets.empty()) {
                        auto dstIt = texMap.find(pass.targets[0]);
                        if (dstIt != texMap.end() && dstIt->second) dstAnalysisBuf = dstIt->second;
                    }
                    if (srcAnalysisBuf && dstAnalysisBuf) {
                        const float cutVal = pass.analysisParams.size() > 0 ? tokenVal(pass.analysisParams[0]) : 0.5f;
                        const float minAreaVal = pass.analysisParams.size() > 1 ? tokenVal(pass.analysisParams[1]) : 0.002f;
                        const float maxAreaVal = pass.analysisParams.size() > 2 ? tokenVal(pass.analysisParams[2]) : 0.8f;
                        RunBlobAnalysisPass(st, cacheEntry, srcAnalysisBuf, dstAnalysisBuf, cutVal, minAreaVal, maxAreaVal);
                        if (activeProg) {
                            glUseProgram(activeProg->program);
                        }
                    }
                    continue;
                }

                CachedProgram* prog = sharedProg;
                if (!prog) {
                    const std::string& bodySrc = pass.shaderBody.empty() ? def.shaderBody : pass.shaderBody;
                    const std::string key = def.id + "#p" + std::to_string(passIdx);
                    prog = GetOrCompileProgram(st, def, key, bodySrc, static_cast<int>(passIdx),
                                               activeProg ? activeProg->program : 0);
                    if (!prog) {
                        itemPassOk = false;
                        break;
                    }
                }
                if (prog != activeProg) {
                    glUseProgram(prog->program);
                    activeProg = prog;
                    bindProgramUniforms(prog, iterIdx, iterCount);
                    bindStateFresh(prog);
                } else if (!sharedProg && prog->locAcIteration >= 0) {
                    glUniform1i(prog->locAcIteration, iterIdx);
                }

                // Detect self-reading target textures (e.g., state ping-pong) and write to a fresh scratch buffer
                std::vector<TexBuffer*> targets;
                std::vector<std::pair<std::string, TexBuffer*>> targetSwaps;
                if (pass.targets.empty()) {
                    targets.push_back(finalRawBuf);
                } else {
                    for (const auto& tName : pass.targets) {
                        auto it = texMap.find(tName);
                        if (it != texMap.end() && it->second) {
                            TexBuffer* origBuf = it->second;
                            bool isUsedAsSampler = false;
                            for (size_t ti = 0; ti < def.textures.size(); ++ti) {
                                if (def.textures[ti].id == tName && prog->texLocs[ti] >= 0) {
                                    isUsedAsSampler = true;
                                    break;
                                }
                            }
                            if (isUsedAsSampler) {
                                TexBuffer* scratch = AcquireBuffer(st, origBuf->w, origBuf->h, origBuf->filter, origBuf->wrap, origBuf->internalFormat);
                                if (!scratch) {
                                    itemPassOk = false;
                                    break;
                                }
                                targets.push_back(scratch);
                                targetSwaps.push_back({tName, scratch});
                            } else {
                                targets.push_back(origBuf);
                            }
                        } else {
                            targets.push_back(finalRawBuf);
                        }
                    }
                }
                if (!itemPassOk) break;

                TexBuffer* primaryTarget = targets[0];
                if (prog->locAcPass >= 0) {
                    glUniform1i(prog->locAcPass, static_cast<int>(passIdx));
                }
                if (prog->locAcResolution >= 0) {
                    glUniform2f(prog->locAcResolution, static_cast<float>(primaryTarget->w), static_cast<float>(primaryTarget->h));
                }
                if (prog->locAcTexelSize >= 0) {
                    glUniform2f(prog->locAcTexelSize, 1.0f / static_cast<float>(primaryTarget->w), 1.0f / static_cast<float>(primaryTarget->h));
                }

                // Bind active declared textures to sequential units. If a target was swapped to a scratch buffer,
                // texMap[t.id] still points to the previous buffer so self-feedback reads work without GL feedback loops.
                size_t nextUnit = 0;
                for (size_t ti = 0; ti < def.textures.size(); ++ti) {
                    if (prog->texLocs[ti] < 0) continue;
                    if (nextUnit >= maxUnitCount) {
                        SetXmlFxError("XML effect active texture count exceeds GL_MAX_TEXTURE_IMAGE_UNITS (" + def.id + ")");
                        itemPassOk = false;
                        break;
                    }
                    glActiveTexture(GL_TEXTURE0 + static_cast<GLenum>(nextUnit));
                    const auto& t = def.textures[ti];
                    bool isTargetNoSwap = false;
                    if (std::find(pass.targets.begin(), pass.targets.end(), t.id) != pass.targets.end()) {
                        bool swapped = false;
                        for (const auto& sw : targetSwaps) {
                            if (sw.first == t.id) { swapped = true; break; }
                        }
                        isTargetNoSwap = !swapped;
                    }
                    if (isTargetNoSwap) {
                        glBindTexture(t.is3D ? GL_TEXTURE_3D : GL_TEXTURE_2D, 0);
                    } else if (t.is3D) {
                        auto fbIt = fallbackTexIds.find(t.id);
                        glBindTexture(GL_TEXTURE_3D, fbIt != fallbackTexIds.end() ? fbIt->second : st.lutFallback3DTex);
                    } else {
                        auto it = texMap.find(t.id);
                        if (it != texMap.end() && it->second) {
                            glBindTexture(GL_TEXTURE_2D, it->second->tex);
                        } else {
                            auto fbIt = fallbackTexIds.find(t.id);
                            glBindTexture(GL_TEXTURE_2D, fbIt != fallbackTexIds.end() ? fbIt->second : st.transparentFallbackTex);
                        }
                    }
                    glUniform1i(prog->texLocs[ti], static_cast<int>(nextUnit));
                    ++nextUnit;
                    maxBoundUnit = std::max(maxBoundUnit, nextUnit);
                }
                if (!itemPassOk) break;

                for (size_t li = 0; li < prog->lutLocs.size(); ++li) {
                    if (prog->lutLocs[li] < 0) continue;
                    if (nextUnit >= maxUnitCount) break;
                    GLuint lutTex = 0;
                    if (li < def.lutIds.size()) {
                        const std::string& lutId = def.lutIds[li];
                        const std::string fileKey = lutId + "File";
                        std::string lutPath;
                        for (const Property& prop : layerEffect.props) {
                            if ((prop.name == fileKey || prop.name == lutId || prop.name == "lutFile") && !prop.text.empty()) {
                                lutPath = prop.text;
                                break;
                            }
                        }
                        if (!lutPath.empty()) {
                            lutTex = GetOrLoadLut3D(st, lutPath);
                        }
                    }
                    glActiveTexture(GL_TEXTURE0 + static_cast<GLenum>(nextUnit));
                    glBindTexture(GL_TEXTURE_3D, lutTex ? lutTex : st.lutFallback3DTex);
                    glUniform1i(prog->lutLocs[li], static_cast<int>(nextUnit));
                    ++nextUnit;
                    maxBoundUnit = std::max(maxBoundUnit, nextUnit);
                }

                if (pass.additive) {
                    glEnable(GL_BLEND);
                    glBlendEquation(GL_FUNC_ADD);
                    glBlendFunc(GL_ONE, GL_ONE);
                } else {
                    glDisable(GL_BLEND);
                }

                if (targets.size() <= 1) {
                    DrawFullscreen(primaryTarget->fbo, primaryTarget->w, primaryTarget->h, st.vao);
                } else {
                    const int count = std::min<int>(4, static_cast<int>(targets.size()));
                    GLenum bufs[4] = {
                        GL_COLOR_ATTACHMENT0,
                        GL_COLOR_ATTACHMENT1,
                        GL_COLOR_ATTACHMENT2,
                        GL_COLOR_ATTACHMENT3
                    };
                    glBindFramebuffer(GL_FRAMEBUFFER, st.mrtFbo);
                    for (int i = 0; i < count; ++i) {
                        glFramebufferTexture2D(GL_FRAMEBUFFER, bufs[i], GL_TEXTURE_2D, targets[i]->tex, 0);
                    }
                    for (int i = count; i < 4; ++i) {
                        glFramebufferTexture2D(GL_FRAMEBUFFER, bufs[i], GL_TEXTURE_2D, 0, 0);
                    }
                    glDrawBuffers(count, bufs);
                    glViewport(0, 0, primaryTarget->w, primaryTarget->h);
                    glBindVertexArray(st.vao);
                    glDrawArrays(GL_TRIANGLES, 0, 3);
                    ResetMrtAttachments(st.mrtFbo, 0);
                    glBindFramebuffer(GL_FRAMEBUFFER, 0);
                }

                if (pass.additive) {
                    glDisable(GL_BLEND);
                }

                for (const auto& sw : targetSwaps) {
                    TexBuffer* oldBuf = texMap[sw.first];
                    texMap[sw.first] = sw.second;
                    if (oldBuf && oldBuf != sw.second &&
                        oldBuf != chainInBuf && oldBuf != chainBackdropBuf &&
                        oldBuf != looksEntryBuf && oldBuf != srcRawBuf &&
                        oldBuf != finalRawBuf) {
                        bool stillReferenced = false;
                        for (const auto& kv : texMap) {
                            if (kv.second == oldBuf) {
                                stillReferenced = true;
                                break;
                            }
                        }
                        if (!stillReferenced) {
                            oldBuf->inUse = false;
                        }
                    }
                }
            }

            if (itemPassOk && iterIdx + 1 < iterCount) {
                for (const auto& t : def.textures) {
                    if (!t.isContent) continue;
                    auto dstIt = texMap.find(t.id);
                    if (dstIt == texMap.end() || !dstIt->second) continue;
                    TexBuffer* dst = dstIt->second;
                    glBindFramebuffer(GL_READ_FRAMEBUFFER, finalRawBuf->fbo);
                    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, dst->fbo);
                    glBlitFramebuffer(0, 0, finalRawBuf->w, finalRawBuf->h, 0, 0, dst->w, dst->h, GL_COLOR_BUFFER_BIT, GL_LINEAR);
                    glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
                    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
                }
                ClearBuffer(finalRawBuf);
                if (activeProg) {
                    glUseProgram(activeProg->program);
                }
            }
        }

        // Unbind texture units
        for (size_t ti = 0; ti < maxBoundUnit; ++ti) {
            glActiveTexture(GL_TEXTURE0 + static_cast<GLenum>(ti));
            glBindTexture(GL_TEXTURE_2D, 0);
            glBindTexture(GL_TEXTURE_3D, 0);
        }
        glDisable(GL_BLEND);

        if (!itemPassOk) {
            ReleaseUnusedChainBuffers(st, chainInBuf, chainBackdropBuf, looksEntryBuf);
            continue;
        }

        if (cacheEntry) {
            cacheEntry->w = baseW;
            cacheEntry->h = baseH;
            cacheEntry->lastTimeMs = frame.localTimeMs;
            if (def.needsHistory && anyHistoryActive && srcRawBuf) {
                const size_t cap = std::clamp<size_t>(static_cast<size_t>(std::max(1, maxHistoryNeeded)), 1u, kMaxHistoryFramesPerEntry);
                CachedTex pushed;
                if (CopyTexBufferToCachedTex(st, srcRawBuf, pushed)) {
                    cacheEntry->historyRing.push_front(pushed);
                    while (cacheEntry->historyRing.size() > cap) {
                        DeleteCachedTex(st, cacheEntry->historyRing.back());
                        cacheEntry->historyRing.pop_back();
                    }
                }
            }
            if (def.needsState) {
                for (const auto& t : def.textures) {
                    if (t.srcKind != GlXmlTexSrc::State) continue;
                    auto bufIt = texMap.find(t.id);
                    if (bufIt == texMap.end() || !bufIt->second) continue;
                    CopyTexBufferToCachedTex(st, bufIt->second, cacheEntry->stateTextures[t.id]);
                }
            }
            EvictFxCacheIfNeeded(st, cacheEntry->key);
        }

        chainInBuf = finalRawBuf;
        anyApplied = true;
        if (def.id == "nova.effect.motiontile") {
            tileState.active = true;
            tileState.paddedApplied = false;
            tileState.centro[0] = evalParamAt("tileCenter", 0, 0.5f, frame.localTimeMs);
            tileState.centro[1] = evalParamAt("tileCenter", 1, 0.5f, frame.localTimeMs);
            tileState.tam[0] = std::max(evalParamAt("tileWidth", 0, 100.0f, frame.localTimeMs) * 0.01f, 1e-4f);
            tileState.tam[1] = std::max(evalParamAt("tileHeight", 0, 100.0f, frame.localTimeMs) * 0.01f, 1e-4f);
            tileState.saida[0] = std::max(evalParamAt("outputWidth", 0, 100.0f, frame.localTimeMs) * 0.01f, 1e-4f);
            tileState.saida[1] = std::max(evalParamAt("outputHeight", 0, 100.0f, frame.localTimeMs) * 0.01f, 1e-4f);
            tileState.espelhar = (evalParamAt("mirrorEdges", 0, 0.0f, frame.localTimeMs) > 0.5f) ? 1 : 0;
            tileState.fase = evalParamAt("phase", 0, 0.0f, frame.localTimeMs) / 360.0f;
            tileState.faseH = (evalParamAt("horizontalPhase", 0, 0.0f, frame.localTimeMs) > 0.5f) ? 1 : 0;
        } else if (tileState.active &&
                   (ContainsIdentifier(def.shaderBody, "acContinuarLadrilho") ||
                    ContainsIdentifier(def.shaderBody, "acContinuarLadrilhoUv") ||
                    ContainsIdentifier(def.shaderBody, "mtAtivo") ||
                    def.id == "nova.effect.crop" ||
                    def.id == "nova.effect.transform" ||
                    def.id == "nova.effect.tojitransform")) {
            tileState.active = false;
        }
        ReleaseUnusedChainBuffers(st, chainInBuf, chainBackdropBuf, looksEntryBuf);
    }

    flushLooksBlock();

    if (!anyApplied) {
        restoreRawGlState();
        return nullptr;
    }

    // 3) Premultiply final output into a fresh immutable GL texture owned by Skia
    GLuint outTex = 0;
    glGenTextures(1, &outTex);
    glBindTexture(GL_TEXTURE_2D, outTex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, baseW, baseH);

    ResetMrtAttachments(st.mrtFbo, outTex);
    if (!st.mrtRgba8Verified) {
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
            SetXmlFxError("Output FBO incomplete");
            ResetMrtAttachments(st.mrtFbo, 0);
            glDeleteTextures(1, &outTex);
            restoreRawGlState();
            return nullptr;
        }
        st.mrtRgba8Verified = true;
    }

    glUseProgram(st.premulProg);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, chainInBuf->tex);
    glUniform1i(st.premulTexLoc, 0);
    DrawFullscreen(st.mrtFbo, baseW, baseH, st.vao);

    if (useStaticCache) {
        const size_t entryBytes = BufferByteSize(baseW, baseH, GL_RGBA8);
        if (entryBytes <= kMaxStaticChainCacheBytes) {
            EvictStaticChainCacheIfNeeded(st, entryBytes);
            GlRunnerState::StaticChainCacheEntry entry;
            entry.w = baseW;
            entry.h = baseH;
            entry.byteSize = entryBytes;
            entry.lastUsedSeq = ++st.staticChainCacheSeq;
            glGenTextures(1, &entry.tex);
            if (entry.tex != 0) {
                glBindTexture(GL_TEXTURE_2D, entry.tex);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
                glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, baseW, baseH);
                glGenFramebuffers(1, &entry.fbo);
                glBindFramebuffer(GL_FRAMEBUFFER, entry.fbo);
                glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, entry.tex, 0);
                if (glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE) {
                    glBindFramebuffer(GL_READ_FRAMEBUFFER, st.mrtFbo);
                    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, entry.fbo);
                    glBlitFramebuffer(0, 0, baseW, baseH, 0, 0, baseW, baseH, GL_COLOR_BUFFER_BIT, GL_NEAREST);
                    auto oldIt = st.staticChainCache.find(staticCacheKey);
                    if (oldIt != st.staticChainCache.end()) {
                        if (oldIt->second.fbo != 0) glDeleteFramebuffers(1, &oldIt->second.fbo);
                        if (oldIt->second.tex != 0) glDeleteTextures(1, &oldIt->second.tex);
                        if (st.staticChainCacheBytes >= oldIt->second.byteSize) {
                            st.staticChainCacheBytes -= oldIt->second.byteSize;
                        } else {
                            st.staticChainCacheBytes = 0;
                        }
                        st.staticChainCache.erase(oldIt);
                    }
                    st.staticChainCacheBytes += entry.byteSize;
                    st.staticChainCache[staticCacheKey] = entry;
                } else {
                    glDeleteFramebuffers(1, &entry.fbo);
                    glDeleteTextures(1, &entry.tex);
                }
            }
        }
    }

    ResetMrtAttachments(st.mrtFbo, 0);
    restoreRawGlState();

    GrGLTextureInfo outGlInfo;
    outGlInfo.fTarget = GL_TEXTURE_2D;
    outGlInfo.fID = outTex;
    outGlInfo.fFormat = GL_RGBA8;
    outGlInfo.fProtected = skgpu::Protected::kNo;
    GrBackendTexture outBackendTex = GrBackendTextures::MakeGL(baseW, baseH, skgpu::Mipmapped::kNo, outGlInfo);

    struct OutTexCtx {
        GLuint tex;
    };
    auto releaseProc = [](SkImages::ReleaseContext ctx) {
        auto* c = static_cast<OutTexCtx*>(ctx);
        if (c->tex) glDeleteTextures(1, &c->tex);
        delete c;
    };

    return SkImages::BorrowTextureFrom(
        grContext,
        outBackendTex,
        kBottomLeft_GrSurfaceOrigin,
        kRGBA_8888_SkColorType,
        kPremul_SkAlphaType,
        SkColorSpace::MakeSRGB(),
        releaseProc,
        new OutTexCtx{outTex});
}

sk_sp<SkImage> RunGlXmlEffect(
    GrDirectContext* grContext,
    const GlXmlEffectDef& def,
    const sk_sp<SkImage>& sourceImage,
    const sk_sp<SkImage>& backdropImage,
    const LayerEffect& layerEffect,
    const GlXmlFrameInfo& frame) {
    std::vector<GlXmlChainItem> items(1);
    items[0].def = &def;
    items[0].layerEffect = &layerEffect;
    items[0].effectIndex = frame.effectIndex;
    return RunGlXmlEffectChain(grContext, items, sourceImage, backdropImage, frame);
}

void TrimGlXmlCache(bool purgePrograms) {
    if (GlRunnerState* st = FindStateIfPresent()) {
        TrimStateResources(*st, purgePrograms);
    }
}

void InvalidateGlXmlStaticChainCache() {
    if (GlRunnerState* st = FindStateIfPresent()) {
        std::lock_guard<std::mutex> lock(st->mutex);
        ClearStaticChainCache(*st);
    }
}

void DestroyGlXmlContextResources() {
    EGLContext ctx = eglGetCurrentContext();
    std::unique_ptr<GlRunnerState> removed;
    {
        std::lock_guard<std::mutex> lock(StateMapMutex());
        auto& states = StateMap();
        auto it = states.find(ctx);
        if (it != states.end()) {
            removed = std::move(it->second);
            states.erase(it);
        }
    }
    if (removed) {
        DestroyStateResources(*removed);
    }
}

void SetOptionalAssetRoot(const std::string& dir) {
    std::lock_guard<std::mutex> lock(OptionalAssetRootMutex());
    std::string clean = dir;
    while (!clean.empty() && clean.back() == '/') clean.pop_back();
    OptionalAssetRootPath() = std::move(clean);
}

std::string ResolveOptionalAssetPath(const std::string& relPath) {
    if (!IsSafeAssetRelPath(relPath)) return {};
    std::string root;
    {
        std::lock_guard<std::mutex> lock(OptionalAssetRootMutex());
        root = OptionalAssetRootPath();
    }
    if (root.empty()) return {};
    const std::string candidate = root + "/" + relPath;
    if (FileExistsRegular(candidate)) return candidate;
    return {};
}

void SetXmlFxError(const std::string& msg) {
    if (msg.empty()) return;
    std::lock_guard<std::mutex> lock(ErrorMutex());
    if (TestErrorMode() || ReportedErrors().insert(msg).second) {
        if (LastError().empty()) {
            LastError() = msg;
        } else if (LastError().size() < 360) {
            LastError() += " | " + msg;
        }
    }
}

std::string PopXmlFxError() {
    std::lock_guard<std::mutex> lock(ErrorMutex());
    std::string out = std::move(LastError());
    LastError().clear();
    return out;
}

std::string SanitizeSingleLine(std::string s) {
    for (char& ch : s) {
        const unsigned char u = static_cast<unsigned char>(ch);
        if (u < 0x20 || u >= 0x7F) {
            ch = ' ';
        }
    }
    return TrimStr(s.c_str(), s.size());
}

std::string TestGlXmlEffect(GrDirectContext* grContext, const std::string& id, const std::string& xml) {
    if (!grContext) {
        return "RENDER_ERR: null GrDirectContext";
    }
    std::string parseError;
    auto root = ParseXml(xml, &parseError);
    if (!root || root->name != "effect") {
        return "PARSE_ERR: " + (parseError.empty() ? "invalid <effect> XML" : SanitizeSingleLine(parseError));
    }
    std::shared_ptr<GlXmlEffectDef> glDef = ParseGlXmlEffect(*root, &parseError);
    if (!glDef) {
        return "PARSE_ERR: " + (parseError.empty() ? "not a GLSL XML effect" : SanitizeSingleLine(parseError));
    }

    constexpr int kSize = 128;
    constexpr size_t kByteCount = static_cast<size_t>(kSize) * kSize * 4;
    const SkImageInfo info = SkImageInfo::Make(
        kSize, kSize, kRGBA_8888_SkColorType, kPremul_SkAlphaType, SkColorSpace::MakeSRGB());

    sk_sp<SkSurface> inSurf = SkSurfaces::RenderTarget(
        grContext, skgpu::Budgeted::kNo, info, 0, kBottomLeft_GrSurfaceOrigin, nullptr);
    if (!inSurf) {
        return "RENDER_ERR: failed to create input SkSurface";
    }

    {
        SkCanvas* c = inSurf->getCanvas();
        c->clear(SK_ColorTRANSPARENT);

        // Semi-transparent margin leaving a 4px transparent outer border
        SkPaint marginPaint;
        marginPaint.setColor4f({0.25f, 0.50f, 0.90f, 0.45f});
        c->drawRect(SkRect::MakeLTRB(4.0f, 4.0f, 124.0f, 124.0f), marginPaint);

        // Colorful RGB gradient inside the center region
        const SkPoint ends[2] = {{12.0f, 12.0f}, {116.0f, 116.0f}};
        const SkColor4f gradColors[] = {
            {1.0f, 0.15f, 0.25f, 1.0f},
            {0.15f, 0.95f, 0.35f, 1.0f},
            {0.20f, 0.45f, 1.0f, 1.0f},
            {1.0f, 0.85f, 0.15f, 1.0f},
        };
        const float gradStops[] = {0.0f, 0.35f, 0.70f, 1.0f};
        SkPaint gradPaint;
        gradPaint.setShader(SkShaders::LinearGradient(
            ends, SkGradient(SkGradient::Colors(gradColors, gradStops, SkTileMode::kClamp), {})));
        c->drawRect(SkRect::MakeLTRB(12.0f, 12.0f, 116.0f, 116.0f), gradPaint);

        // Bright white shapes and lines for glow/blur/distortion visibility
        SkPaint whitePaint;
        whitePaint.setAntiAlias(true);
        whitePaint.setColor4f({1.0f, 1.0f, 1.0f, 1.0f});
        c->drawCircle(44.0f, 48.0f, 15.0f, whitePaint);
        c->drawRect(SkRect::MakeLTRB(72.0f, 32.0f, 102.0f, 62.0f), whitePaint);

        SkPaint linePaint;
        linePaint.setAntiAlias(true);
        linePaint.setStyle(SkPaint::kStroke_Style);
        linePaint.setStrokeWidth(3.0f);
        linePaint.setColor4f({1.0f, 1.0f, 1.0f, 1.0f});
        c->drawLine(20.0f, 104.0f, 108.0f, 24.0f, linePaint);
        c->drawLine(20.0f, 24.0f, 108.0f, 104.0f, linePaint);
    }

    std::vector<uint8_t> inPixels(kByteCount);
    if (!inSurf->readPixels(info, inPixels.data(), static_cast<size_t>(kSize) * 4, 0, 0)) {
        return "RENDER_ERR: failed to read input pixels";
    }

    sk_sp<SkImage> srcImg = inSurf->makeImageSnapshot();
    if (!srcImg) {
        return "RENDER_ERR: makeImageSnapshot failed";
    }

    LayerEffect layerEffect;
    layerEffect.id = !glDef->id.empty() ? glDef->id : id;

    GlXmlFrameInfo frameInfo;
    frameInfo.localTimeMs = 1000.0f;
    frameInfo.timeMs = 1000.0f;
    frameInfo.layerStartMs = 0.0f;
    frameInfo.layerEndMs = 3000.0f;
    frameInfo.fps = 30.0f;
    frameInfo.sceneW = kSize;
    frameInfo.sceneH = kSize;
    frameInfo.workLeft = 0.0f;
    frameInfo.workTop = 0.0f;
    frameInfo.workW = static_cast<float>(kSize);
    frameInfo.workH = static_cast<float>(kSize);
    frameInfo.areaLeft = 0.0f;
    frameInfo.areaTop = 0.0f;
    frameInfo.areaW = static_cast<float>(kSize);
    frameInfo.areaH = static_cast<float>(kSize);
    frameInfo.baseW = kSize;
    frameInfo.baseH = kSize;

    TestErrorGuard errorGuard;
    sk_sp<SkImage> outImg = RunGlXmlEffect(grContext, *glDef, srcImg, srcImg, layerEffect, frameInfo);
    if (!outImg) {
        std::string err = SanitizeSingleLine(PopXmlFxError());
        srcImg.reset();
        inSurf.reset();
        grContext->flushAndSubmit(GrSyncCpu::kYes);
        PurgeGlXmlEffectResources(glDef->id);
        grContext->freeGpuResources();
        grContext->resetContext();
        return "RENDER_ERR: " + (err.empty() ? "RunGlXmlEffect returned null" : err);
    }

    sk_sp<SkSurface> outSurf = SkSurfaces::RenderTarget(
        grContext, skgpu::Budgeted::kNo, info, 0, kBottomLeft_GrSurfaceOrigin, nullptr);
    std::vector<uint8_t> outPixels(kByteCount);
    bool readOk = false;
    if (outSurf) {
        outSurf->getCanvas()->clear(SK_ColorTRANSPARENT);
        SkPaint copyPaint;
        copyPaint.setBlendMode(SkBlendMode::kSrc);
        outSurf->getCanvas()->drawImage(outImg, 0.0f, 0.0f, SkSamplingOptions(), &copyPaint);
        readOk = outSurf->readPixels(info, outPixels.data(), static_cast<size_t>(kSize) * 4, 0, 0);
    }

    outImg.reset();
    srcImg.reset();
    inSurf.reset();
    outSurf.reset();
    grContext->flushAndSubmit(GrSyncCpu::kYes);
    PurgeGlXmlEffectResources(glDef->id);
    grContext->freeGpuResources();
    grContext->resetContext();

    if (!readOk) {
        return "RENDER_ERR: failed to read output pixels";
    }

    bool anyAlpha = false;
    bool anyRgb = false;
    int maxDiff = 0;
    for (size_t i = 0; i < kByteCount; i += 4) {
        const uint8_t r = outPixels[i];
        const uint8_t g = outPixels[i + 1];
        const uint8_t b = outPixels[i + 2];
        const uint8_t a = outPixels[i + 3];
        if (a != 0) anyAlpha = true;
        if (r != 0 || g != 0 || b != 0) anyRgb = true;
        for (int ch = 0; ch < 4; ++ch) {
            const int diff = std::abs(static_cast<int>(outPixels[i + ch]) - static_cast<int>(inPixels[i + ch]));
            if (diff > maxDiff) maxDiff = diff;
        }
    }

    if (!anyAlpha || !anyRgb) {
        return "BLACK_OR_EMPTY";
    }
    if (maxDiff <= 1) {
        return "NO_OP";
    }
    return "OK";
}

} // namespace am
