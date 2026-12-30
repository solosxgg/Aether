#pragma once

#include "scene.h"
#include "include/core/SkRefCnt.h"
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

class GrDirectContext;
class SkImage;

namespace am {

struct XmlNode;

enum class GlXmlTexSrc {
    Buffer,
    Content,
    Backdrop,
    Original,
    Layer,
    Mask,
    Image,
    Video,
    History,
    State,
    Quadro,
    Audio,
    Spectrum,
    Waveform,
    Cycle,
    Curve,
    NodeGrading3D,
    ColoristaCurves,
    ColoristaRegions,
    ColoristaKey,
    FilmConvertLut,
    FilmConvertGrain,
    Custom,
};

enum class GlXmlProcTexKind {
    None,
    SimplexTable,
    FilmDamageTabelas,
    FilmDamageStain,
    FilmDamageDust,
    FilmDamageHair,
    FilmDamageScratch,
    SShake,
    SFlicker,
    BccGlint,
    BccDbGraus,
    AeWaveWarp,
    AeBrightnessContrast,
};

struct GlXmlTexture {
    std::string id;
    GlXmlTexSrc srcKind = GlXmlTexSrc::Buffer;
    bool isContent = false;
    bool isBackdrop = false;
    bool emptyTransparent = false;
    bool isSrgb = false;
    bool isHalf = false;
    bool isHighp = false;
    bool isSimplexTable = false;
    bool is3D = false;
    bool stateMemoryCache = false;
    bool isAnalysisTarget = false;
    GlXmlProcTexKind procTexKind = GlXmlProcTexKind::None;
    int historyOffset = 1;
    int pack = 1;
    std::string historySpacingParam;
    std::string activeWhenParam;
    std::string cyclePresetParam;
    std::vector<std::string> imageFiles;
    std::string selectorParam;
    float scale = 1.0f;
    int width = 0;
    int height = 0;
    int margin = 0;
    unsigned int filter = 0x2601; // GL_LINEAR
    unsigned int wrap = 0x812F;   // GL_CLAMP_TO_EDGE
};

struct GlXmlParam {
    enum class Kind { Slider, Switch, Selector, Color, Point, Xyz, Orient, Caminho };
    std::string id;
    Kind kind = Kind::Slider;
    Anim defaultAnim;
    float defaultFloat = 0.0f;
    bool defaultBool = false;
    int defaultInt = 0;
    float defaultVec[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    std::vector<int> selectorValues;
};

struct GlXmlPass {
    std::vector<std::string> targets; // empty = final output texture
    std::vector<std::string> skipIfZero;
    std::pair<std::string, std::string> skipIfDifferent;
    std::pair<std::string, std::string> skipIfEqual;
    std::string shaderId;
    std::string shaderBody;
    std::string analysisSource;
    std::vector<std::string> analysisParams;
    bool additive = false;
};

struct GlXmlEffectDef {
    std::string id;
    std::string stage;
    std::string looksCode;
    std::vector<GlXmlTexture> textures;
    std::vector<GlXmlParam> params;
    std::vector<GlXmlPass> passes;
    std::string shaderBody;
    std::string iterationsParam;
    std::map<std::string, Anim> defaults;
    bool needsBackdrop = false;
    bool needsSrcRaw = false;
    bool needsHistory = false;
    bool needsState = false;
    bool hasLayerSelfFallback = false;
    bool hasPerPassShaders = false;
    bool usesTime = false;
    bool hasShutter = false;
    bool shutterFrames = false;
    int maxHistoryOffset = 0;
    std::string shutterAngleParam;
    std::string shutterShiftParam;
    std::string shutterCompParam;
    int maxOutputs = 1;
    std::vector<std::string> lutIds;
};

struct Element3dVec2 {
    float x = 0.0f;
    float y = 0.0f;
};

struct Element3dContour {
    std::vector<Element3dVec2> pts;
};

struct Element3dObjectOutline {
    std::vector<Element3dContour> contours;
};

struct GlXmlFrameInfo {
    int64_t layerId = 0;
    int effectIndex = 0;
    float localTimeMs = 0.0f;
    float elapsedMs = 0.0f;
    bool hasElapsedMs = false;
    float timeMs = 0.0f;
    float layerStartMs = 0.0f;
    float layerEndMs = 0.0f;
    float fps = 30.0f;
    int sceneW = 0;
    int sceneH = 0;
    float workLeft = 0.0f;
    float workTop = 0.0f;
    float workW = 0.0f;
    float workH = 0.0f;
    float areaLeft = 0.0f;
    float areaTop = 0.0f;
    float areaW = 0.0f;
    float areaH = 0.0f;
    int baseW = 0;
    int baseH = 0;
    float pixelScale = 1.0f;
    bool hasCamera3D = false;
    float cameraInvVP[16] = {
        1.0f, 0.0f, 0.0f, 0.0f,
        0.0f, 1.0f, 0.0f, 0.0f,
        0.0f, 0.0f, 1.0f, 0.0f,
        0.0f, 0.0f, 0.0f, 1.0f
    };
    float cameraOlho[3] = {0.0f, 0.0f, 0.0f};
    float cameraOlhoNova[3] = {0.0f, 0.0f, 0.0f};
    float textBox[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    float textSize = 0.0f;
    static constexpr int kMaxGlyphBoxes = 24;
    int glyphCount = 0;
    float glyphBoxes[kMaxGlyphBoxes * 4] = {};
    bool hasVectorOutlines = false;
    std::vector<Element3dObjectOutline> vectorOutlines;
    uint64_t vectorOutlineHash = 0;
    float vectorBoundsW = 0.0f;
    float vectorBoundsH = 0.0f;
    bool allowStaticOutputCache = false;
    uint64_t staticSourceKey = 0;
};

// Parses an XML effect definition (<effect> with <params>, <passes>, <shader>).
// Returns nullptr if this XML is not a GLSL XML effect (e.g. no <shader> or <passes>).
std::shared_ptr<GlXmlEffectDef> ParseGlXmlEffect(const XmlNode& root, std::string* error);

struct GlXmlChainItem {
    const GlXmlEffectDef* def = nullptr;
    const LayerEffect* layerEffect = nullptr;
    int effectIndex = 0;
    std::unordered_map<std::string, sk_sp<SkImage>> layerTextures;
};

// Runs a multi-pass GLSL ES 3.00 XML effect on a premultiplied Skia Ganesh GL source image.
// Flushes GrDirectContext before raw GL calls and calls resetContext() afterward.
// Returns a premultiplied SkImage backed by a Ganesh GL texture, or nullptr on failure.
sk_sp<SkImage> RunGlXmlEffect(
    GrDirectContext* grContext,
    const GlXmlEffectDef& def,
    const sk_sp<SkImage>& sourceImage,
    const sk_sp<SkImage>& backdropImage,
    const LayerEffect& layerEffect,
    const GlXmlFrameInfo& frame);

// Chains 1+ consecutive GLSL ES 3.00 XML effects directly on the GPU without intermediate
// Skia round-trips, unpremultiplying once at entry and premultiplying once at exit.
sk_sp<SkImage> RunGlXmlEffectChain(
    GrDirectContext* grContext,
    const std::vector<GlXmlChainItem>& items,
    const sk_sp<SkImage>& sourceImage,
    const sk_sp<SkImage>& backdropImage,
    const GlXmlFrameInfo& frame);

void TrimGlXmlCache(bool purgePrograms);
void InvalidateGlXmlStaticChainCache();
void DestroyGlXmlContextResources();

void SetOptionalAssetRoot(const std::string& dir);
std::string ResolveOptionalAssetPath(const std::string& relPath);

void SetXmlFxError(const std::string& msg);
std::string PopXmlFxError();

// Tests a single GLSL XML effect on an offscreen 128x128 Ganesh GL surface
// and immediately deletes its compiled GL programs and temporary buffers.
std::string TestGlXmlEffect(GrDirectContext* grContext, const std::string& id, const std::string& xml);

} // namespace am
