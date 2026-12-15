#pragma once

#include "scene.h"
#include "include/core/SkRefCnt.h"
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

class GrDirectContext;
class SkImage;

namespace am {

struct XmlNode;

struct GlXmlTexture {
    std::string id;
    bool isContent = false;
    float scale = 1.0f;
};

struct GlXmlParam {
    enum class Kind { Slider, Switch, Selector, Color };
    std::string id;
    Kind kind = Kind::Slider;
    Anim defaultAnim;
    float defaultFloat = 0.0f;
    bool defaultBool = false;
    int defaultInt = 0;
    float defaultColor[4] = {1.0f, 1.0f, 1.0f, 1.0f};
};

struct GlXmlPass {
    std::string target; // empty = final output texture
};

struct GlXmlEffectDef {
    std::string id;
    std::vector<GlXmlTexture> textures;
    std::vector<GlXmlParam> params;
    std::vector<GlXmlPass> passes;
    std::string shaderBody;
    std::map<std::string, Anim> defaults;
};

// Parses an XML effect definition (<effect> with <params>, <passes>, <shader>).
// Returns nullptr if this XML is not a GLSL XML effect (e.g. no <shader> or <passes>).
std::shared_ptr<GlXmlEffectDef> ParseGlXmlEffect(const XmlNode& root, std::string* error);

// Runs a multi-pass GLSL ES 3.00 XML effect on a premultiplied Skia Ganesh GL source image.
// Flushes GrDirectContext before raw GL calls and calls resetContext() afterward.
// Returns a premultiplied SkImage backed by a Ganesh GL texture, or nullptr on failure.
sk_sp<SkImage> RunGlXmlEffect(
    GrDirectContext* grContext,
    const GlXmlEffectDef& def,
    const sk_sp<SkImage>& sourceImage,
    const LayerEffect& layerEffect,
    float localTimeMs,
    int baseW,
    int baseH);

void SetXmlFxError(const std::string& msg);
std::string PopXmlFxError();

} // namespace am
