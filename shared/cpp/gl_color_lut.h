#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace am {
namespace colorlut {

enum class ColorLutKind : int {
    None = 0,
    Lut1D = 1,
    Lut3D = 2,
};

struct ColorLutData {
    ColorLutKind kind = ColorLutKind::None;
    int size = 0;
    float domainMin[3] = {0.0f, 0.0f, 0.0f};
    float domainMax[3] = {1.0f, 1.0f, 1.0f};
    // Stored as dense RGB float triples: n*3 for 1D, (n^3)*3 for 3D (R fastest, B slowest).
    std::vector<float> rgb;

    bool IsValid() const {
        if (kind == ColorLutKind::Lut1D) {
            return size >= 2 && size <= 65536 && rgb.size() == static_cast<size_t>(size) * 3u;
        }
        if (kind == ColorLutKind::Lut3D) {
            const size_t n = static_cast<size_t>(size);
            return size >= 2 && size <= 256 && rgb.size() == n * n * n * 3u;
        }
        return false;
    }
};

// Pure C++20 LUT parsers (.cube 1D/3D, .3dl 3D, .nlut binary 3D).
bool ParseCubeBytes(const std::vector<uint8_t>& bytes, ColorLutData& outLut);
bool Parse3dlBytes(const std::vector<uint8_t>& bytes, ColorLutData& outLut);
bool ParseNlutBytes(const std::vector<uint8_t>& bytes, ColorLutData& outLut);
bool ParseColorLutBytes(const std::vector<uint8_t>& bytes, ColorLutData& outLut);

// Thread-safe (path, mtime, size) cached loader; returns shared immutable table or nullptr.
std::shared_ptr<const ColorLutData> LoadColorLutFileCached(const std::string& rawPath);
void ClearColorLutFileCache();

// Pure C++20 CPU evaluators matching Nova Lvx7 GLSL semantics.
void EvaluateColorLut1D(const ColorLutData& lut, const float normalizedRgb[3], float outRgb[3]);
void EvaluateColorLut3DTrilinear(const ColorLutData& lut, const float normalizedRgb[3], float outRgb[3]);
void EvaluateColorLut3DTetrahedral(const ColorLutData& lut, const float normalizedRgb[3], float outRgb[3]);
void ApplyColorLut(const ColorLutData& lut, const float rgb[3], bool tetrahedral, float outRgb[3]);
void ApplyLumetriColorLut(
    const ColorLutData* inputLut,
    const ColorLutData* lookLut,
    float intensityPct,
    bool tetrahedral,
    const float rgb[3],
    float outRgb[3]);

#if defined(__ANDROID__) || defined(AM_GL_TEST)

// Exact Lvx7 GLSL ES 3.00 / Desktop GL 3.30 helper functions for <lut> samplers.
extern const char* const kColorLutGlslPreamble;

struct GlLutTexture {
    uint32_t tex = 0;
    ColorLutKind kind = ColorLutKind::None;
    int size = 0;
    float domainMin[3] = {0.0f, 0.0f, 0.0f};
    float domainMax[3] = {1.0f, 1.0f, 1.0f};
    int texW = 0;
    int texH = 0;
    int texD = 0;
    size_t byteSize = 0;
};

// Uploads a 1D (packed WxHx1 with W <= 256) or 3D (NxNxN) GL_TEXTURE_3D (RGBA16F with RGBA8 fallback).
bool UploadColorLutTexture3D(const ColorLutData& lut, GlLutTexture& out);

// Releases an uploaded GlLutTexture cleanly.
void DestroyGlLutTexture(GlLutTexture& tex);

#endif // defined(__ANDROID__) || defined(AM_GL_TEST)

} // namespace colorlut
} // namespace am
