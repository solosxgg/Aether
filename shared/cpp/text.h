#pragma once
#include <cstdint>
#include <vector>
#include "scene.h"
#include "xml.h"
#include "include/core/SkPaint.h"

class SkTypeface;

namespace am {
enum class TextPart { kAll, kPlain, kColor };
std::shared_ptr<TextLayout> ParseText(const XmlNode& node);
void AlightText(TextLayout& text, bool transformed);
SkPath TextPath(const Layer& layer, float t);
SkPath TextHitPath(const Layer& layer, float t);
SkPath TextGlyphPath(const Layer& layer, float t = 0, int fps = 30);
std::vector<SkPath> TextGlyphPaths(const Layer& layer, float t = 0, int fps = 30);
void DrawText(SkCanvas* canvas, const Layer& layer, float t, const SkPaint& paint, int fps = 30, TextPart part = TextPart::kAll);
bool TextAnimated(const Layer& layer);
bool TextAnimatorHandlesStroke(const Layer& layer);
SkVector TextAnimatorPad(const Layer& layer, float t);
SkVector TextPresetsPad(const Layer& layer, float t);
SkVector Text3DProPad(const Layer& layer, float t);
SkRect TextInkBounds(const Layer& layer);
std::vector<SkRect> TextGlyphBounds(const Layer& layer, float t = 0, int fps = 30);
sk_sp<SkTypeface> MonoFace(int32_t character);
bool FontOpens(const void* data, size_t size, int faces);
void SetAssetRoot(const std::string& dir);
#ifdef __ANDROID__
void SetAndroidAssetManager(void* mgr);
#endif
bool ReadAssetBytes(const std::string& relPath, std::vector<uint8_t>& out);
bool ReadAssetText(const std::string& relPath, std::string& out);
void TrimRansomCache();
}
