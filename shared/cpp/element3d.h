#pragma once

#include <cstdint>
#include <vector>

class GrDirectContext;

namespace am {

struct GlXmlEffectDef;
struct GlXmlFrameInfo;
struct LayerEffect;

struct Element3dVec2 {
    float x = 0.0f;
    float y = 0.0f;
};

struct Element3dContour {
    std::vector<Element3dVec2> pts;
};

struct Element3dGlyphOutline {
    Element3dVec2 centroid;
    std::vector<Element3dContour> contours;
};

struct Element3dGeometryInput {
    bool hasOutlines = false;
    uint64_t outlineHash = 0;
    float boundsW = 0.0f;
    float boundsH = 0.0f;
    float refGlyphH = 0.5f;
    std::vector<Element3dGlyphOutline> glyphs;
};

bool RunElement3dEffect(
    GrDirectContext* grContext,
    const GlXmlEffectDef& def,
    const LayerEffect& layerEffect,
    const GlXmlFrameInfo& frame,
    uint32_t srcTex,
    uint32_t dstFbo,
    int width,
    int height,
    uint32_t envLayerTex = 0);

void TrimElement3dCache(bool purgePrograms);
void DestroyElement3dContextResources();

} // namespace am
