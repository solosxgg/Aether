#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace nova_fx {
namespace element3d {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kTwoPi = 6.28318530717958647692f;
constexpr float kDegToRad = kPi / 180.0f;

constexpr int kIblCubeSize = 128;    // mips 0..7 (128..1) for crisp studio chrome reflections
constexpr int kIblMipLevels = 8;
constexpr int kIblSamples = 32;      // hammersley/GGX samples per roughness layer
constexpr int kShadowMapSize = 512;

inline float ClampF(float v, float lo, float hi) {
    return std::max(lo, std::min(hi, v));
}

inline int ClampI(int v, int lo, int hi) {
    return std::max(lo, std::min(hi, v));
}

// Aether stores #AARRGGBB color properties in {A, R, G, B} order (scene.cpp ParseValue /
// gl_xml_fx.cpp ParseHexColor). Unpack into linear-slot RGBA float[4] without R/B or A/R swaps.
inline void UnpackArgbToRgba(float a, float r, float g, float b, float outRgba[4]) {
    outRgba[0] = ClampF(r, 0.0f, 1.0f);
    outRgba[1] = ClampF(g, 0.0f, 1.0f);
    outRgba[2] = ClampF(b, 0.0f, 1.0f);
    outRgba[3] = ClampF(a, 0.0f, 1.0f);
}

// ============================================================================
// Minimal column-major 3D math (OpenGL / GLSL convention)
// ============================================================================
struct Vec3 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

struct Vec4 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float w = 1.0f;
};

struct Mat4 {
    float m[16]{};
};

inline Vec3 Vec3Add(const Vec3& a, const Vec3& b) {
    return {a.x + b.x, a.y + b.y, a.z + b.z};
}

inline Vec3 Vec3Sub(const Vec3& a, const Vec3& b) {
    return {a.x - b.x, a.y - b.y, a.z - b.z};
}

inline Vec3 Vec3Scale(const Vec3& a, float s) {
    return {a.x * s, a.y * s, a.z * s};
}

inline float Vec3Dot(const Vec3& a, const Vec3& b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

inline Vec3 Vec3Cross(const Vec3& a, const Vec3& b) {
    return {
        a.y * b.z - a.z * b.y,
        a.z * b.x - a.x * b.z,
        a.x * b.y - a.y * b.x,
    };
}

inline float Vec3Len(const Vec3& a) {
    return std::sqrt(std::max(0.0f, Vec3Dot(a, a)));
}

inline Vec3 Vec3Normalize(const Vec3& a, const Vec3& fallback = {0.0f, 0.0f, 1.0f}) {
    const float len = Vec3Len(a);
    if (len < 1e-6f) return fallback;
    const float inv = 1.0f / len;
    return {a.x * inv, a.y * inv, a.z * inv};
}

inline Mat4 Mat4Identity() {
    Mat4 r{};
    r.m[0] = 1.0f;
    r.m[5] = 1.0f;
    r.m[10] = 1.0f;
    r.m[15] = 1.0f;
    return r;
}

inline Mat4 Mat4Mul(const Mat4& a, const Mat4& b) {
    Mat4 r{};
    for (int col = 0; col < 4; ++col) {
        for (int row = 0; row < 4; ++row) {
            float sum = 0.0f;
            for (int k = 0; k < 4; ++k) {
                sum += a.m[k * 4 + row] * b.m[col * 4 + k];
            }
            r.m[col * 4 + row] = sum;
        }
    }
    return r;
}

inline Vec3 Mat4TransformPoint(const Mat4& mat, const Vec3& p) {
    return {
        mat.m[0] * p.x + mat.m[4] * p.y + mat.m[8] * p.z + mat.m[12],
        mat.m[1] * p.x + mat.m[5] * p.y + mat.m[9] * p.z + mat.m[13],
        mat.m[2] * p.x + mat.m[6] * p.y + mat.m[10] * p.z + mat.m[14],
    };
}

inline Vec3 Mat4TransformDir(const Mat4& mat, const Vec3& d) {
    return {
        mat.m[0] * d.x + mat.m[4] * d.y + mat.m[8] * d.z,
        mat.m[1] * d.x + mat.m[5] * d.y + mat.m[9] * d.z,
        mat.m[2] * d.x + mat.m[6] * d.y + mat.m[10] * d.z,
    };
}

inline Mat4 Mat4Translate(float x, float y, float z) {
    Mat4 r = Mat4Identity();
    r.m[12] = x;
    r.m[13] = y;
    r.m[14] = z;
    return r;
}

inline Mat4 Mat4Scale(float x, float y, float z) {
    Mat4 r{};
    r.m[0] = x;
    r.m[5] = y;
    r.m[10] = z;
    r.m[15] = 1.0f;
    return r;
}

inline Mat4 Mat4RotateX(float rad) {
    Mat4 r = Mat4Identity();
    const float c = std::cos(rad);
    const float s = std::sin(rad);
    r.m[5] = c;
    r.m[6] = s;
    r.m[9] = -s;
    r.m[10] = c;
    return r;
}

inline Mat4 Mat4RotateY(float rad) {
    Mat4 r = Mat4Identity();
    const float c = std::cos(rad);
    const float s = std::sin(rad);
    r.m[0] = c;
    r.m[2] = -s;
    r.m[8] = s;
    r.m[10] = c;
    return r;
}

inline Mat4 Mat4RotateZ(float rad) {
    Mat4 r = Mat4Identity();
    const float c = std::cos(rad);
    const float s = std::sin(rad);
    r.m[0] = c;
    r.m[1] = s;
    r.m[4] = -s;
    r.m[5] = c;
    return r;
}

// order: 0=XYZ, 1=XZY, 2=YXZ, 3=YZX, 4=ZXY, 5=ZYX (ae-element-3d.xml moRotOrder)
inline Mat4 Mat4Euler(float rx, float ry, float rz, int order) {
    const Mat4 mx = Mat4RotateX(rx);
    const Mat4 my = Mat4RotateY(ry);
    const Mat4 mz = Mat4RotateZ(rz);
    switch (ClampI(order, 0, 5)) {
        case 1: return Mat4Mul(my, Mat4Mul(mz, mx));
        case 2: return Mat4Mul(mz, Mat4Mul(mx, my));
        case 3: return Mat4Mul(mx, Mat4Mul(mz, my));
        case 4: return Mat4Mul(my, Mat4Mul(mx, mz));
        case 5: return Mat4Mul(mx, Mat4Mul(my, mz));
        default: return Mat4Mul(mz, Mat4Mul(my, mx));
    }
}

inline Mat4 Mat4Perspective(float fovYRad, float aspect, float nearZ, float farZ) {
    const float safeAspect = std::max(0.01f, aspect);
    const float safeNear = std::max(0.001f, nearZ);
    const float safeFar = std::max(safeNear + 0.1f, farZ);
    const float f = 1.0f / std::tan(fovYRad * 0.5f);
    Mat4 r{};
    r.m[0] = f / safeAspect;
    r.m[5] = f;
    r.m[10] = (safeFar + safeNear) / (safeNear - safeFar);
    r.m[11] = -1.0f;
    r.m[14] = (2.0f * safeFar * safeNear) / (safeNear - safeFar);
    return r;
}

inline Mat4 Mat4Ortho(float left, float right, float bottom, float top, float nearZ, float farZ) {
    Mat4 r{};
    const float rl = std::max(1e-5f, std::fabs(right - left));
    const float tb = std::max(1e-5f, std::fabs(top - bottom));
    const float fn = std::max(1e-5f, std::fabs(farZ - nearZ));
    r.m[0] = 2.0f / rl;
    r.m[5] = 2.0f / tb;
    r.m[10] = -2.0f / fn;
    r.m[12] = -(right + left) / (right - left == 0.0f ? 1.0f : (right - left));
    r.m[13] = -(top + bottom) / (top - bottom == 0.0f ? 1.0f : (top - bottom));
    r.m[14] = -(farZ + nearZ) / (farZ - nearZ == 0.0f ? 1.0f : (farZ - nearZ));
    r.m[15] = 1.0f;
    return r;
}

inline Mat4 Mat4LookAt(const Vec3& eye, const Vec3& center, const Vec3& up) {
    const Vec3 f = Vec3Normalize(Vec3Sub(center, eye), {0.0f, 0.0f, -1.0f});
    const Vec3 s = Vec3Normalize(Vec3Cross(f, up), {1.0f, 0.0f, 0.0f});
    const Vec3 u = Vec3Cross(s, f);
    Mat4 r = Mat4Identity();
    r.m[0] = s.x;  r.m[4] = s.y;  r.m[8]  = s.z;
    r.m[1] = u.x;  r.m[5] = u.y;  r.m[9]  = u.z;
    r.m[2] = -f.x; r.m[6] = -f.y; r.m[10] = -f.z;
    r.m[12] = -Vec3Dot(s, eye);
    r.m[13] = -Vec3Dot(u, eye);
    r.m[14] = Vec3Dot(f, eye);
    return r;
}

inline Mat4 Mat4Inverse(const Mat4& src) {
    const float* m = src.m;
    float inv[16]{};

    inv[0] = m[5] * m[10] * m[15] - m[5] * m[11] * m[14] - m[9] * m[6] * m[15] +
             m[9] * m[7] * m[14] + m[13] * m[6] * m[11] - m[13] * m[7] * m[10];
    inv[4] = -m[4] * m[10] * m[15] + m[4] * m[11] * m[14] + m[8] * m[6] * m[15] -
             m[8] * m[7] * m[14] - m[12] * m[6] * m[11] + m[12] * m[7] * m[10];
    inv[8] = m[4] * m[9] * m[15] - m[4] * m[11] * m[13] - m[8] * m[5] * m[15] +
             m[8] * m[7] * m[13] + m[12] * m[5] * m[11] - m[12] * m[7] * m[9];
    inv[12] = -m[4] * m[9] * m[14] + m[4] * m[10] * m[13] + m[8] * m[5] * m[14] -
              m[8] * m[6] * m[13] - m[12] * m[5] * m[10] + m[12] * m[6] * m[9];

    inv[1] = -m[1] * m[10] * m[15] + m[1] * m[11] * m[14] + m[9] * m[2] * m[15] -
             m[9] * m[3] * m[14] - m[13] * m[2] * m[11] + m[13] * m[3] * m[10];
    inv[5] = m[0] * m[10] * m[15] - m[0] * m[11] * m[14] - m[8] * m[2] * m[15] +
             m[8] * m[3] * m[14] + m[12] * m[2] * m[11] - m[12] * m[3] * m[10];
    inv[9] = -m[0] * m[9] * m[15] + m[0] * m[11] * m[13] + m[8] * m[1] * m[15] -
             m[8] * m[3] * m[13] - m[12] * m[1] * m[11] + m[12] * m[3] * m[9];
    inv[13] = m[0] * m[9] * m[14] - m[0] * m[10] * m[13] - m[8] * m[1] * m[14] +
              m[8] * m[2] * m[13] + m[12] * m[1] * m[10] - m[12] * m[2] * m[9];

    inv[2] = m[1] * m[6] * m[15] - m[1] * m[7] * m[14] - m[5] * m[2] * m[15] +
             m[5] * m[3] * m[14] + m[13] * m[2] * m[7] - m[13] * m[3] * m[6];
    inv[6] = -m[0] * m[6] * m[15] + m[0] * m[7] * m[14] + m[4] * m[2] * m[15] -
             m[4] * m[3] * m[14] - m[12] * m[2] * m[7] + m[12] * m[3] * m[6];
    inv[10] = m[0] * m[5] * m[15] - m[0] * m[7] * m[13] - m[4] * m[1] * m[15] +
              m[4] * m[3] * m[13] + m[12] * m[1] * m[7] - m[12] * m[3] * m[5];
    inv[14] = -m[0] * m[5] * m[14] + m[0] * m[6] * m[13] + m[4] * m[1] * m[14] -
              m[4] * m[2] * m[13] - m[12] * m[1] * m[6] + m[12] * m[2] * m[5];

    inv[3] = -m[1] * m[6] * m[11] + m[1] * m[7] * m[10] + m[5] * m[2] * m[11] -
             m[5] * m[3] * m[10] - m[9] * m[2] * m[7] + m[9] * m[3] * m[6];
    inv[7] = m[0] * m[6] * m[11] - m[0] * m[7] * m[10] - m[4] * m[2] * m[11] +
             m[4] * m[3] * m[10] + m[8] * m[2] * m[7] - m[8] * m[3] * m[6];
    inv[11] = -m[0] * m[5] * m[11] + m[0] * m[7] * m[9] + m[4] * m[1] * m[11] -
              m[4] * m[3] * m[9] - m[8] * m[1] * m[7] + m[8] * m[3] * m[5];
    inv[15] = m[0] * m[5] * m[10] - m[0] * m[6] * m[9] - m[4] * m[1] * m[10] +
              m[4] * m[2] * m[9] + m[8] * m[1] * m[6] - m[8] * m[2] * m[5];

    const float det = m[0] * inv[0] + m[1] * inv[4] + m[2] * inv[8] + m[3] * inv[12];
    if (std::fabs(det) < 1e-12f) {
        return Mat4Identity();
    }
    const float invDet = 1.0f / det;
    Mat4 r{};
    for (int i = 0; i < 16; ++i) r.m[i] = inv[i] * invDet;
    return r;
}

inline Mat4 Mat4NormalMatrix(const Mat4& model) {
    Mat4 inv = Mat4Inverse(model);
    Mat4 r = Mat4Identity();
    // Transpose upper 3x3 of inverse
    r.m[0] = inv.m[0]; r.m[4] = inv.m[1]; r.m[8]  = inv.m[2];
    r.m[1] = inv.m[4]; r.m[5] = inv.m[5]; r.m[9]  = inv.m[6];
    r.m[2] = inv.m[8]; r.m[6] = inv.m[9]; r.m[10] = inv.m[10];
    return r;
}

// ============================================================================
// Exact std140 UBO layouts matching shared/assets/element3d/fisico.frag & standard.frag
// ============================================================================
struct alignas(16) UboRenderState {
    int32_t dynamicReflection = 0;
    int32_t clipPlane = 0;
    int32_t globalEnvironment = 0;
    int32_t ambientOcclusion = 0;
    int32_t rayTracedShadows = 0;
    int32_t shadowMaps = 0;
    int32_t blendOpacity = 0;
    int32_t globalWireframe = 0;
    int32_t wireframeSupersample = 0;
    int32_t flipNormals = 0;
    int32_t pad0 = 0;
    int32_t pad1 = 0;
};
static_assert(sizeof(UboRenderState) == 48, "RenderState std140 mismatch");

struct alignas(16) UboShaderState {
    UboRenderState renderState{};
    float frameBufferSize[2]{1.0f, 1.0f};
    int32_t objectId = 0;
    int32_t padA = 0;
    float modelUvOffset[2]{0.0f, 0.0f};
    float padB[2]{0.0f, 0.0f};
    float modelColor[4]{1.0f, 1.0f, 1.0f, 1.0f};
    float modelMatrix[16]{};
    float baseModelMatrix[16]{};
    float normalMatrix[16]{};
    float dynamicPlaneMatrix[16]{};
    float cubeViewMatrix[6][16]{};
    float clipPlane[4]{0.0f, 0.0f, 0.0f, 0.0f};
};
static_assert(sizeof(UboShaderState) == 752, "ShaderState std140 mismatch");
static_assert(offsetof(UboShaderState, renderState) == 0, "ShaderState.renderState");
static_assert(offsetof(UboShaderState, frameBufferSize) == 48, "ShaderState.frameBufferSize");
static_assert(offsetof(UboShaderState, objectId) == 56, "ShaderState.objectId");
static_assert(offsetof(UboShaderState, modelUvOffset) == 64, "ShaderState.modelUvOffset");
static_assert(offsetof(UboShaderState, modelColor) == 80, "ShaderState.modelColor");
static_assert(offsetof(UboShaderState, modelMatrix) == 96, "ShaderState.modelMatrix");
static_assert(offsetof(UboShaderState, baseModelMatrix) == 160, "ShaderState.baseModelMatrix");
static_assert(offsetof(UboShaderState, normalMatrix) == 224, "ShaderState.normalMatrix");
static_assert(offsetof(UboShaderState, dynamicPlaneMatrix) == 288, "ShaderState.dynamicPlaneMatrix");
static_assert(offsetof(UboShaderState, cubeViewMatrix) == 352, "ShaderState.cubeViewMatrix");
static_assert(offsetof(UboShaderState, clipPlane) == 736, "ShaderState.clipPlane");

struct alignas(16) UboTransformMatrices {
    float viewMatrix[16]{};
    float projectionMatrix[16]{};
    float eyePosition[3]{0.0f, 0.0f, 1.0f};
    float pad0 = 0.0f;
    float viewportScale[2]{1.0f, 1.0f};
    float viewportOffset[2]{0.0f, 0.0f};
};
static_assert(sizeof(UboTransformMatrices) == 160, "TransformMatrices std140 mismatch");
static_assert(offsetof(UboTransformMatrices, eyePosition) == 128, "TransformMatrices.eyePosition");
static_assert(offsetof(UboTransformMatrices, viewportScale) == 144, "TransformMatrices.viewportScale");
static_assert(offsetof(UboTransformMatrices, viewportOffset) == 152, "TransformMatrices.viewportOffset");

struct alignas(16) UboDynamicReflection {
    int32_t clipMirror = 0;
    int32_t disableEnvironment = 0;
    int32_t pad0 = 0;
    int32_t pad1 = 0;
    float offset[4]{0.0f, 0.0f, 0.0f, 0.0f};
    float reflectDirection[4]{0.0f, 0.0f, 1.0f, 0.0f};
};
static_assert(sizeof(UboDynamicReflection) == 48, "DynamicReflection std140 mismatch");

struct alignas(16) UboModelProperties {
    float modelFlip[4]{1.0f, 1.0f, 1.0f, 1.0f};
    float uvRepeat[2]{1.0f, 1.0f};
    float uvOffset[2]{0.0f, 0.0f};
    float normalInvert = 1.0f;
    float flipNormal = 1.0f;
    float pad0[2]{0.0f, 0.0f};
    UboDynamicReflection dynamicReflection{};
};
static_assert(sizeof(UboModelProperties) == 96, "ModelProperties std140 mismatch");
static_assert(offsetof(UboModelProperties, dynamicReflection) == 48, "ModelProperties.dynamicReflection");

struct alignas(16) UboChannel {
    float gamma = 1.0f;
    float amount = 0.0f;
    float contrast = 0.0f;
    float saturation = 1.0f;
    float brightness = 1.0f;
    float invert = 0.0f;
    int32_t unmultiply = 0;
    int32_t pad1 = 0;
    float uvRepeat[2]{1.0f, 1.0f};
    float uvOffset[2]{0.0f, 0.0f};
    float levelInput[2]{0.0f, 1.0f};
    float levelOutput[2]{0.0f, 1.0f};
};
static_assert(sizeof(UboChannel) == 64, "Channel std140 mismatch");

struct alignas(16) UboSubSurfaceMaterial {
    int32_t enabled = 0;
    float intensity = 0.0f;
    float diffusion = 0.5f;
    float absorption = 0.5f;
    float absorptionExponent = 1.0f;
    float penetrationExponent = 1.0f;
    float pad0 = 0.0f;
    float pad1 = 0.0f;
    float color[4]{1.0f, 1.0f, 1.0f, 1.0f};
};
static_assert(sizeof(UboSubSurfaceMaterial) == 48, "SubSurfaceMaterial std140 mismatch");

struct alignas(16) UboNormal {
    int32_t simple = 0;
    int32_t swapXY = 0;
    float invert[2]{1.0f, 1.0f};
};
static_assert(sizeof(UboNormal) == 16, "Normal std140 mismatch");

struct alignas(16) UboWireframeMaterial {
    int32_t enabled = 0;
    float lineWidth = 1.0f;
    int32_t drawMode = 0;
    int32_t colorMode = 0;
    int32_t transferMode = 0;
    int32_t hasFogInfluence = 0;
    float fresnel = 0.0f;
    float bias = 1.0f;
    float color[4]{1.0f, 1.0f, 1.0f, 1.0f};
};
static_assert(sizeof(UboWireframeMaterial) == 48, "WireframeMaterial std140 mismatch");

struct alignas(16) UboMaterialProperties {
    float diffuseColor[4]{1.0f, 1.0f, 1.0f, 1.0f};
    float specularColor[4]{1.0f, 1.0f, 1.0f, 1.0f};
    float emissiveColor[4]{0.0f, 0.0f, 0.0f, 1.0f};
    float reflectColor[4]{1.0f, 1.0f, 1.0f, 1.0f};
    float refractColor[4]{1.0f, 1.0f, 1.0f, 1.0f};
    float diffuseAmount = 1.0f;
    float ambientAmount = 1.0f;
    float specularAmount = 1.0f;
    float emissiveAmount = 0.0f;
    float specularShininess = 0.5f;
    float specularSize = 0.5f;
    float flatShading = 0.0f;
    float environmentMultiplier = 1.0f;
    float opacity = 1.0f;
    float matteShadow = 0.0f;
    float matteReflection = 0.0f;
    float matteUseDiffuseAlpha = 0.0f;
    float twoSided = 1.0f;
    float reflectAmount = 0.5f;
    float refractAmount = 0.0f;
    float refractDistortion = 1.0f;
    float reflectSpecularInfluence = 1.0f;
    float refractSpecularInfluence = 0.0f;
    float reflectFresnel = 0.0f;
    float refractFresnel = 0.0f;
    float reflectBias = 1.0f;
    float refractBias = 1.0f;
    int32_t reflectMode = 0;
    int32_t refractMode = 0;
    float emissiveFresnel = 0.0f;
    float emissiveBias = 1.0f;
    float emissiveDiffuse = 1.0f;
    float ambientOcclusionAmount = 1.0f;
    float glowAmount = 0.0f;
    float environmentDirection = 0.0f;
    float alphaThreshold = 0.05f;
    int32_t receiveShadow = 1;
    int32_t ignoreIbl = 0;
    int32_t energyConservation = 1;
    int32_t pad0 = 0;
    int32_t pad1 = 0;
    UboSubSurfaceMaterial subSurface{};
    UboNormal normal{};
    UboWireframeMaterial wireframe{};
    UboChannel diffuseChannel{};
    UboChannel specularChannel{};
    UboChannel occlusionChannel{};
    UboChannel emissiveChannel{};
    UboChannel normalChannel{};
    UboChannel environmentChannel{};
    UboChannel reflectChannel{};
};
static_assert(sizeof(UboMaterialProperties) == 784, "MaterialProperties std140 mismatch");
static_assert(offsetof(UboMaterialProperties, diffuseAmount) == 80, "MaterialProperties.diffuseAmount");
static_assert(offsetof(UboMaterialProperties, specularShininess) == 96, "MaterialProperties.specularShininess");
static_assert(offsetof(UboMaterialProperties, reflectAmount) == 132, "MaterialProperties.reflectAmount");
static_assert(offsetof(UboMaterialProperties, receiveShadow) == 204, "MaterialProperties.receiveShadow");
static_assert(offsetof(UboMaterialProperties, subSurface) == 224, "MaterialProperties.subSurface");
static_assert(offsetof(UboMaterialProperties, normal) == 272, "MaterialProperties.normal");
static_assert(offsetof(UboMaterialProperties, wireframe) == 288, "MaterialProperties.wireframe");
static_assert(offsetof(UboMaterialProperties, diffuseChannel) == 336, "MaterialProperties.diffuseChannel");
static_assert(offsetof(UboMaterialProperties, specularChannel) == 400, "MaterialProperties.specularChannel");
static_assert(offsetof(UboMaterialProperties, occlusionChannel) == 464, "MaterialProperties.occlusionChannel");
static_assert(offsetof(UboMaterialProperties, emissiveChannel) == 528, "MaterialProperties.emissiveChannel");
static_assert(offsetof(UboMaterialProperties, normalChannel) == 592, "MaterialProperties.normalChannel");
static_assert(offsetof(UboMaterialProperties, environmentChannel) == 656, "MaterialProperties.environmentChannel");
static_assert(offsetof(UboMaterialProperties, reflectChannel) == 720, "MaterialProperties.reflectChannel");

struct alignas(16) UboFog {
    float color[4]{0.0f, 0.0f, 0.0f, 0.0f};
    float start = 10000.0f;
    float invDistance = 0.0f;
    float falloff = 1.0f;
    float pad0 = 0.0f;
};
static_assert(sizeof(UboFog) == 32, "Fog std140 mismatch");

struct alignas(16) UboShadow {
    int32_t enabled = 0;
    int32_t rayTraced = 0;
    float penumbraDepth = 1.0f;
    float softSamples = 2.0f;
    float softRadius = 0.04f;
    float jitter = 0.0f;
    float reflectionInfluence = 0.0f;
    float gamma = 1.0f;
    float bias = 0.006f;
    int32_t smoothSample = 1;
    float invMapSize[2]{1.0f / 512.0f, 1.0f / 512.0f};
    float softBlurDepthBias = 0.01f;
    float pad0[3]{0.0f, 0.0f, 0.0f};
};
static_assert(sizeof(UboShadow) == 64, "Shadow std140 mismatch");

struct alignas(16) UboSubSurface {
    int32_t enabled = 0;
    float intensity = 0.0f;
    float samples = 4.0f;
    float diffusion = 0.5f;
    float tintFactor = 0.5f;
    float jitter = 0.0f;
    float absorptionMultiplier = 1.0f;
    float falloffMultiplier = 1.0f;
    float lightBlending = 0.5f;
    float sssBias = 0.01f;
    float pad0[2]{0.0f, 0.0f};
};
static_assert(sizeof(UboSubSurface) == 48, "SubSurface std140 mismatch");

struct alignas(16) UboAmbientOcclusion {
    int32_t enabled = 0;
    float emissiveInfluence = 0.0f;
    float lightInfluence = 0.0f;
    float fogInfluence = 0.0f;
    float colorMode = 0.0f;
    float contrast = 0.0f;
    float pad0 = 0.0f;
    float pad1 = 0.0f;
    float color[4]{0.0f, 0.0f, 0.0f, 1.0f};
};
static_assert(sizeof(UboAmbientOcclusion) == 48, "AmbientOcclusion std140 mismatch");

struct alignas(16) UboMatteShadow {
    float opacity = 1.0f;
    float lightInfluence = 0.0f;
    float pad0[2]{0.0f, 0.0f};
    float shadowTint[4]{0.0f, 0.0f, 0.0f, 1.0f};
};
static_assert(sizeof(UboMatteShadow) == 32, "MatteShadow std140 mismatch");

struct alignas(16) UboMixer {
    float ambient = 1.0f;
    float diffuse = 1.0f;
    float specular = 1.0f;
    float reflect = 1.0f;
    float refract = 1.0f;
    float emissive = 1.0f;
    float subSurface = 1.0f;
    float shadows = 1.0f;
};
static_assert(sizeof(UboMixer) == 32, "Mixer std140 mismatch");

struct alignas(16) UboOutputProperties {
    float depthMin = 0.0f;
    float depthInvRange = 0.001f;
    float depthClamp = 1.0f;
    float pad0 = 0.0f;
    float dofViewMatrix[16]{};
    float dofProjectionMatrix[16]{};
    float dofSpacing = 0.0f;
    float wireframeOnly = 0.0f;
    float specularCompression = 0.0f;
    float pad1 = 0.0f;
};
static_assert(sizeof(UboOutputProperties) == 160, "OutputProperties std140 mismatch");

struct alignas(16) UboRenderProperties {
    UboFog fog{};
    UboShadow shadow{};
    UboSubSurface subSurface{};
    UboAmbientOcclusion ao{};
    UboMatteShadow matteShadow{};
    UboMixer mixer{};
    UboOutputProperties outputProperties{};
    UboChannel environmentChannel{};
    float environmentMatrix[16]{};
    float environmentTint[4]{1.0f, 1.0f, 1.0f, 1.0f};
    float environmentExposure = 1.0f;
    float environmentGamma = 1.0f;
    float gamma = 2.2f;
    float globalWireframeWidth = 1.0f;
    float lineWidthMultiplicator = 1.0f;
    float tailPad[3]{0.0f, 0.0f, 0.0f};
};
static_assert(sizeof(UboRenderProperties) == 592, "RenderProperties std140 mismatch");
static_assert(offsetof(UboRenderProperties, shadow) == 32, "RenderProperties.shadow");
static_assert(offsetof(UboRenderProperties, subSurface) == 96, "RenderProperties.subSurface");
static_assert(offsetof(UboRenderProperties, ao) == 144, "RenderProperties.ao");
static_assert(offsetof(UboRenderProperties, matteShadow) == 192, "RenderProperties.matteShadow");
static_assert(offsetof(UboRenderProperties, mixer) == 224, "RenderProperties.mixer");
static_assert(offsetof(UboRenderProperties, outputProperties) == 256, "RenderProperties.outputProperties");
static_assert(offsetof(UboRenderProperties, environmentChannel) == 416, "RenderProperties.environmentChannel");
static_assert(offsetof(UboRenderProperties, environmentMatrix) == 480, "RenderProperties.environmentMatrix");
static_assert(offsetof(UboRenderProperties, environmentTint) == 544, "RenderProperties.environmentTint");
static_assert(offsetof(UboRenderProperties, environmentExposure) == 560, "RenderProperties.environmentExposure");
static_assert(offsetof(UboRenderProperties, lineWidthMultiplicator) == 576, "RenderProperties.lineWidthMultiplicator");

struct alignas(16) UboLight {
    float position[4]{0.0f, 0.0f, 0.0f, 1.0f};
    float direction[4]{0.0f, 0.0f, -1.0f, 0.0f};
    float diffuse[4]{1.0f, 1.0f, 1.0f, 1.0f};
    float cosCone = 0.0f;
    float feather = 0.0f;
    float falloff = 0.0f;
    int32_t type = 0;
    int32_t shadowId = -1;
    float diffusion = 0.0f;
    float darkness = 0.0f;
    float shadowBias = 0.002f;
    float shadowMatrix[16]{};
    float projectionMatrix[16]{};
};
static_assert(sizeof(UboLight) == 208, "Light std140 mismatch");

struct alignas(16) UboLights {
    int32_t numLights = 0;
    int32_t pad0 = 0;
    int32_t pad1 = 0;
    int32_t pad2 = 0;
    UboLight lights[8]{};
    float ambientLights[4]{0.15f, 0.15f, 0.15f, 1.0f};
};
static_assert(sizeof(UboLights) == 1696, "Lights std140 mismatch");
static_assert(offsetof(UboLights, ambientLights) == 1680, "Lights.ambientLights");

inline void InitDefaultChannel(UboChannel& c, float amount = 0.0f) {
    c.gamma = 1.0f;
    c.amount = amount;
    c.contrast = 0.0f;
    c.saturation = 1.0f;
    c.brightness = 1.0f;
    c.invert = 0.0f;
    c.unmultiply = 0;
    c.pad1 = 0;
    c.uvRepeat[0] = 1.0f; c.uvRepeat[1] = 1.0f;
    c.uvOffset[0] = 0.0f; c.uvOffset[1] = 0.0f;
    c.levelInput[0] = 0.0f; c.levelInput[1] = 1.0f;
    c.levelOutput[0] = 0.0f; c.levelOutput[1] = 1.0f;
}

// ============================================================================
// Binary & text asset parsers (luzes.bin, padrao.ems, padroes.txt)
// ============================================================================
inline uint16_t ReadLeU16(const uint8_t* p) {
    return static_cast<uint16_t>(
        static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8u));
}

inline uint32_t ReadLeU32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8u) |
           (static_cast<uint32_t>(p[2]) << 16u) |
           (static_cast<uint32_t>(p[3]) << 24u);
}

inline float ReadLeF32(const uint8_t* p) {
    const uint32_t bits = ReadLeU32(p);
    float f = 0.0f;
    std::memcpy(&f, &bits, sizeof(float));
    return f;
}

struct LightEntry {
    int32_t type = 0; // 0=ambient, 1=directional/parallel, 2=point, 3=spot
    float r = 1.0f;
    float g = 1.0f;
    float b = 1.0f;
    float pos[3]{0.0f, 0.0f, 0.0f};
    float dir[3]{0.0f, 0.0f, -1.0f};
    float coneAngleDeg = 90.0f;
    float falloff = 1.0f;
};

struct LightPreset {
    std::vector<LightEntry> lights;
};

inline bool ParseLuzesBin(const uint8_t* data, size_t size, std::vector<LightPreset>& out) {
    out.clear();
    if (!data || size < 4u) return false;
    const uint32_t numPresets = ReadLeU32(data);
    if (numPresets == 0u || numPresets > 256u) return false;
    size_t pos = 4u;
    out.reserve(numPresets);
    for (uint32_t p = 0; p < numPresets; ++p) {
        if (pos + 4u > size) {
            out.clear();
            return false;
        }
        const uint32_t nLights = ReadLeU32(data + pos);
        pos += 4u;
        if (nLights > 64u || nLights * 192u > size - pos) {
            out.clear();
            return false;
        }
        LightPreset preset;
        preset.lights.reserve(nLights);
        for (uint32_t l = 0; l < nLights; ++l) {
            const uint8_t* rec = data + pos;
            LightEntry e;
            e.type = static_cast<int32_t>(ReadLeU32(rec + 0));
            e.r = ReadLeF32(rec + 4);
            e.g = ReadLeF32(rec + 8);
            e.b = ReadLeF32(rec + 12);
            e.pos[0] = ReadLeF32(rec + 16);
            e.pos[1] = ReadLeF32(rec + 20);
            e.pos[2] = ReadLeF32(rec + 24);
            e.dir[0] = ReadLeF32(rec + 28);
            e.dir[1] = ReadLeF32(rec + 32);
            e.dir[2] = ReadLeF32(rec + 36);
            e.coneAngleDeg = ReadLeF32(rec + 48);
            e.falloff = ReadLeF32(rec + 52);
            preset.lights.push_back(e);
            pos += 192u;
        }
        out.push_back(std::move(preset));
    }
    return true;
}

struct EmsDefaults {
    bool valid = false;
    std::string sceneName;
    std::string author;
    int tagCount = 0;
    float extrude = 1.0f;
    float bevelSize = 0.5f;
    float bevelDepth = 1.0f;
    float bevelCurve = 1.0f;
    int bevelSegments = 3;
};

inline bool ParsePadraoEms(const uint8_t* data, size_t size, EmsDefaults& out) {
    out = EmsDefaults{};
    if (!data || size < 4u) return false;
    if (data[0] != 'E' || data[1] != 'M' || data[2] != 'S' || data[3] != 0x04) {
        return false;
    }
    size_t pos = 4u;
    while (pos + 4u <= size) {
        const uint16_t tag = ReadLeU16(data + pos);
        const uint16_t sz = ReadLeU16(data + pos + 2u);
        pos += 4u;
        if (tag == 0xffffu || sz > size - pos) break;
        const uint8_t* payload = data + pos;
        ++out.tagCount;
        if (tag == 101u && sz > 1u) {
            out.sceneName.assign(reinterpret_cast<const char*>(payload),
                                 static_cast<size_t>(sz - (payload[sz - 1u] == 0 ? 1u : 0u)));
        } else if (tag == 102u && sz > 1u) {
            out.author.assign(reinterpret_cast<const char*>(payload),
                              static_cast<size_t>(sz - (payload[sz - 1u] == 0 ? 1u : 0u)));
        } else if (tag == 105u && sz == 4u) {
            const float v = ReadLeF32(payload);
            if (std::isfinite(v) && v >= 0.0f && v <= 100.0f) out.extrude = v;
        }
        pos += static_cast<size_t>(sz);
    }
    out.valid = (out.tagCount > 0);
    return out.valid;
}

struct ParamDefault {
    int id = 0;
    std::string type;
    std::string rawValue;
};

inline void ParsePadroesTxt(const std::string& text, std::vector<ParamDefault>& out) {
    out.clear();
    size_t lineStart = 0;
    while (lineStart < text.size()) {
        size_t lineEnd = text.find('\n', lineStart);
        if (lineEnd == std::string::npos) lineEnd = text.size();
        size_t a = lineStart;
        size_t b = lineEnd;
        while (a < b && (text[a] == ' ' || text[a] == '\t' || text[a] == '\r')) ++a;
        while (b > a && (text[b - 1] == ' ' || text[b - 1] == '\t' || text[b - 1] == '\r')) --b;
        if (a < b && text[a] != '#') {
            const size_t sp1 = text.find(' ', a);
            if (sp1 != std::string::npos && sp1 < b) {
                const int id = std::atoi(text.substr(a, sp1 - a).c_str());
                size_t tStart = sp1 + 1;
                while (tStart < b && text[tStart] == ' ') ++tStart;
                const size_t sp2 = text.find(' ', tStart);
                if (sp2 != std::string::npos && sp2 < b) {
                    ParamDefault pd;
                    pd.id = id;
                    pd.type = text.substr(tStart, sp2 - tStart);
                    size_t vStart = sp2 + 1;
                    while (vStart < b && text[vStart] == ' ') ++vStart;
                    pd.rawValue = text.substr(vStart, b - vStart);
                    out.push_back(std::move(pd));
                }
            }
        }
        lineStart = lineEnd + 1;
    }
}

// ============================================================================
// IBL helpers: Hammersley/GGX importance samples + procedural HDR equirect maps
// ============================================================================
struct CubeFaceBasis {
    float init[3];
    float dx[3];
    float dy[3];
};

inline const std::array<CubeFaceBasis, 6>& GetCubeFaceBases() {
    static constexpr std::array<CubeFaceBasis, 6> kFaces = {{
        {{ 1.0f,  1.0f,  1.0f}, { 0.0f,  0.0f, -2.0f}, { 0.0f, -2.0f,  0.0f}}, // +X
        {{-1.0f,  1.0f, -1.0f}, { 0.0f,  0.0f,  2.0f}, { 0.0f, -2.0f,  0.0f}}, // -X
        {{-1.0f,  1.0f, -1.0f}, { 2.0f,  0.0f,  0.0f}, { 0.0f,  0.0f,  2.0f}}, // +Y
        {{-1.0f, -1.0f,  1.0f}, { 2.0f,  0.0f,  0.0f}, { 0.0f,  0.0f, -2.0f}}, // -Y
        {{-1.0f,  1.0f,  1.0f}, { 2.0f,  0.0f,  0.0f}, { 0.0f, -2.0f,  0.0f}}, // +Z
        {{ 1.0f,  1.0f, -1.0f}, {-2.0f,  0.0f,  0.0f}, { 0.0f, -2.0f,  0.0f}}, // -Z
    }};
    return kFaces;
}

inline float RadicalInverseVdC(uint32_t bits) {
    bits = (bits << 16u) | (bits >> 16u);
    bits = ((bits & 0x55555555u) << 1u) | ((bits & 0xAAAAAAAAu) >> 1u);
    bits = ((bits & 0x33333333u) << 2u) | ((bits & 0xCCCCCCCCu) >> 2u);
    bits = ((bits & 0x0F0F0F0Fu) << 4u) | ((bits & 0xF0F0F0F0u) >> 4u);
    bits = ((bits & 0x00FF00FFu) << 8u) | ((bits & 0xFF00FF00u) >> 8u);
    return static_cast<float>(bits) * 2.3283064365386963e-10f;
}

inline void BuildIblSamplesTable(int numSamples, int numLayers, std::vector<float>& outRgba32f) {
    const int ns = std::max(1, numSamples);
    const int nl = std::max(1, numLayers);
    outRgba32f.assign(static_cast<size_t>(ns) * static_cast<size_t>(nl) * 4u, 0.0f);
    for (int layer = 0; layer < nl; ++layer) {
        const float rough = (nl > 1)
            ? ClampF(static_cast<float>(layer) / static_cast<float>(nl - 1), 0.02f, 1.0f)
            : 0.02f;
        const float a = rough * rough;
        const float a2 = a * a;
        for (int i = 0; i < ns; ++i) {
            const float xi1 = static_cast<float>(i) / static_cast<float>(ns);
            const float xi2 = RadicalInverseVdC(static_cast<uint32_t>(i));
            const float phi = kTwoPi * xi1;
            const float denom = std::max(1e-6f, 1.0f + (a2 - 1.0f) * xi2);
            const float cosTheta = std::sqrt(ClampF((1.0f - xi2) / denom, 0.0f, 1.0f));
            const float sinTheta = std::sqrt(ClampF(1.0f - cosTheta * cosTheta, 0.0f, 1.0f));
            const size_t idx = (static_cast<size_t>(layer) * static_cast<size_t>(ns) +
                                static_cast<size_t>(i)) * 4u;
            outRgba32f[idx + 0u] = sinTheta * std::cos(phi);
            outRgba32f[idx + 1u] = sinTheta * std::sin(phi);
            outRgba32f[idx + 2u] = cosTheta;
            outRgba32f[idx + 3u] = 1.0f;
        }
    }
}

inline float SmoothStepF(float edge0, float edge1, float x) {
    const float t = ClampF((x - edge0) / std::max(1e-5f, edge1 - edge0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

inline void BuildProceduralEnvEquirect(int w, int h, int preset, std::vector<float>& outRgba32f) {
    const int sw = std::max(16, w);
    const int sh = std::max(8, h);
    outRgba32f.assign(static_cast<size_t>(sw) * static_cast<size_t>(sh) * 4u, 1.0f);
    const int p = ClampI(preset, 0, 4);
    for (int y = 0; y < sh; ++y) {
        const float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(sh);
        const float lat = (v - 0.5f) * kPi;
        const float dirY = std::sin(lat);
        const float cosLat = std::cos(lat);
        for (int x = 0; x < sw; ++x) {
            const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(sw);
            const float lon = (u - 0.5f) * kTwoPi;
            const float dirX = cosLat * std::sin(lon);
            const float dirZ = cosLat * std::cos(lon);

            // Preset 0: Studio Softbox (deep obsidian studio + neutral silver-white strips + subtle cool rim)
            float skyTop[3]{0.014f, 0.016f, 0.022f};
            float skyHor[3]{0.065f, 0.072f, 0.090f};
            float gndHor[3]{0.014f, 0.016f, 0.022f};
            float gndBot[3]{0.008f, 0.010f, 0.014f};
            float boxA[3]{1.00f, 1.00f, 1.00f};
            float boxB[3]{0.68f, 0.76f, 0.96f};
            float rim[3]{0.92f, 0.95f, 1.00f};
            float horizGlow = 0.12f;

            if (p == 1) { // Chrome Horizon (obsidian studio + sharp neutral silver horizon band)
                skyTop[0] = 0.008f; skyTop[1] = 0.010f; skyTop[2] = 0.018f;
                skyHor[0] = 0.22f; skyHor[1] = 0.24f; skyHor[2] = 0.28f;
                gndHor[0] = 0.008f; gndHor[1] = 0.010f; gndHor[2] = 0.016f;
                gndBot[0] = 0.02f; gndBot[1] = 0.024f; gndBot[2] = 0.032f;
                horizGlow = 0.24f;
            } else if (p == 2) { // Cyber Neon
                skyTop[0] = 0.02f; skyTop[1] = 0.025f; skyTop[2] = 0.08f;
                skyHor[0] = 0.08f; skyHor[1] = 0.26f; skyHor[2] = 0.48f;
                gndHor[0] = 0.06f; gndHor[1] = 0.02f; gndHor[2] = 0.06f;
                gndBot[0] = 0.01f; gndBot[1] = 0.008f; gndBot[2] = 0.025f;
                boxA[0] = 0.25f; boxA[1] = 0.92f; boxA[2] = 1.00f;
                boxB[0] = 1.00f; boxB[1] = 0.22f; boxB[2] = 0.72f;
                rim[0] = 0.65f; rim[1] = 0.35f; rim[2] = 1.00f;
            } else if (p == 3) { // Warm Sunset
                skyTop[0] = 0.04f; skyTop[1] = 0.05f; skyTop[2] = 0.12f;
                skyHor[0] = 0.48f; skyHor[1] = 0.22f; skyHor[2] = 0.10f;
                gndHor[0] = 0.05f; gndHor[1] = 0.03f; gndHor[2] = 0.02f;
                gndBot[0] = 0.02f; gndBot[1] = 0.012f; gndBot[2] = 0.012f;
                boxA[0] = 1.00f; boxA[1] = 0.74f; boxA[2] = 0.40f;
                boxB[0] = 0.55f; boxB[1] = 0.68f; boxB[2] = 0.92f;
                rim[0] = 1.00f; rim[1] = 0.60f; rim[2] = 0.32f;
            } else if (p == 4) { // Clean Blue
                skyTop[0] = 0.012f; skyTop[1] = 0.035f; skyTop[2] = 0.11f;
                skyHor[0] = 0.14f; skyHor[1] = 0.30f; skyHor[2] = 0.62f;
                gndHor[0] = 0.012f; gndHor[1] = 0.024f; gndHor[2] = 0.06f;
                gndBot[0] = 0.008f; gndBot[1] = 0.014f; gndBot[2] = 0.032f;
                boxA[0] = 0.84f; boxA[1] = 0.94f; boxA[2] = 1.00f;
                boxB[0] = 0.36f; boxB[1] = 0.64f; boxB[2] = 1.00f;
            }

            const float upMask = SmoothStepF(-0.03f, 0.03f, dirY);
            const float skyT = std::pow(ClampF(dirY, 0.0f, 1.0f), 0.75f);
            const float gndT = std::pow(ClampF(-dirY, 0.0f, 1.0f), 0.70f);

            const float skyline = 0.50f + 0.50f * std::sin(lon * 3.0f + 0.4f) * std::cos(lon * 5.0f - 0.7f);
            const float horizBand = std::exp(-std::fabs(dirY) * 20.0f);
            const float skyMod = 1.0f + ((0.45f + 0.75f * skyline) - 1.0f) * horizBand * 0.70f;

            const float topBox = SmoothStepF(0.64f, 0.82f, dirY) * SmoothStepF(0.55f, 0.12f, std::fabs(std::sin(lon * 0.5f)));
            const float upperDiagonalStrip = SmoothStepF(0.36f, 0.48f, dirY * 0.82f + dirX * 0.45f - dirZ * 0.22f) *
                                             SmoothStepF(0.68f, 0.54f, dirY * 0.82f + dirX * 0.45f - dirZ * 0.22f);
            const float sideA = SmoothStepF(0.68f, 0.92f, std::cos(lon - 1.15f)) *
                                SmoothStepF(-0.14f, 0.12f, dirY) * SmoothStepF(0.68f, 0.28f, dirY);
            const float sideB = SmoothStepF(0.68f, 0.92f, std::cos(lon + 2.05f)) *
                                SmoothStepF(-0.16f, 0.12f, dirY) * SmoothStepF(0.70f, 0.30f, dirY);
            const float backRim = SmoothStepF(0.70f, 0.92f, std::cos(lon - 3.0f)) *
                                  SmoothStepF(-0.08f, 0.26f, dirY) * SmoothStepF(0.68f, 0.35f, dirY);

            const float wA = ClampF(topBox * 0.45f + upperDiagonalStrip * 0.42f + sideA * 0.45f, 0.0f, 1.0f);
            const float wB = ClampF(sideB * 0.38f, 0.0f, 1.0f);
            const float wR = ClampF(backRim * 0.36f, 0.0f, 1.0f);
            const float bevelRing = std::exp(-dirZ * dirZ * 6.5f) * (0.72f + 0.28f * std::cos(lon * 2.0f - 0.9f));
            const float frontSheen = SmoothStepF(0.25f, 0.85f, dirZ) *
                (0.03f + 0.12f * (0.5f + 0.5f * std::sin((dirX * 0.65f + dirY * 0.76f) * 3.2f + 0.35f)));

            float rgb[3]{};
            for (int c = 0; c < 3; ++c) {
                const float skyCol = skyHor[c] + (skyTop[c] - skyHor[c]) * skyT;
                const float gndCol = gndHor[c] + (gndBot[c] - gndHor[c]) * gndT;
                const float base = gndCol + (skyCol - gndCol) * upMask;
                const float modulated = base * skyMod + horizBand * horizGlow * skyHor[c];
                const float ringVal = (p < 2) ? (bevelRing * 0.45f + frontSheen) : 0.0f;
                rgb[c] = ClampF(modulated + boxA[c] * wA + boxB[c] * wB + rim[c] * wR + ringVal, 0.0f, 1.0f);
            }
            const size_t idx = (static_cast<size_t>(y) * static_cast<size_t>(sw) +
                                static_cast<size_t>(x)) * 4u;
            outRgba32f[idx + 0u] = rgb[0];
            outRgba32f[idx + 1u] = rgb[1];
            outRgba32f[idx + 2u] = rgb[2];
            outRgba32f[idx + 3u] = 1.0f;
        }
    }
}

// ============================================================================
// Extruded beveled 3D mesh + Multi-Object + Animation Engine + Deform builder
// ============================================================================
struct Vertex {
    float px = 0.0f;
    float py = 0.0f;
    float pz = 0.0f;
    float u = 0.0f;
    float v = 0.0f;
    float nx = 0.0f;
    float ny = 0.0f;
    float nz = 1.0f;
    float tx = 1.0f;
    float ty = 0.0f;
    float tz = 0.0f;
    float tw = 1.0f;
    float snx = 0.0f;
    float sny = 0.0f;
    float snz = 1.0f;
};

struct MeshSubObject {
    int firstVertex = 0;
    int vertexCount = 0;
    Vec3 center{};
    int index = 0;
};

struct MeshData {
    std::vector<Vertex> verts;
    std::vector<MeshSubObject> objects;
    float halfW = 1.0f;
    float halfH = 1.0f;
    float halfD = 0.1f;
};

struct MeshParams {
    float aspect = 1.0f;
    float extrude = 1.0f;
    float expand = 0.0f;
    float bevelSize = 0.5f;
    float bevelDepth = 1.0f;
    float bevelCurve = 1.0f;
    int bevelSegments = 3;
    bool multiObject = false;
    int objectCount = 1;
    int segX = 16;
    int segY = 8;
};

inline void PushTri(std::vector<Vertex>& dst, const Vertex& a, const Vertex& b, const Vertex& c) {
    dst.push_back(a);
    dst.push_back(b);
    dst.push_back(c);
}

inline void PushQuad(std::vector<Vertex>& dst,
                     const Vertex& a,
                     const Vertex& b,
                     const Vertex& c,
                     const Vertex& d) {
    PushTri(dst, a, b, c);
    PushTri(dst, a, c, d);
}

inline void EvalBevelProfileAndWeights(
    float t,
    float bevSize,
    float bevDepth,
    float bevCurve,
    float& outFrac,
    float& outZ,
    float& outHorizW,
    float& outVertW) {
    auto evalProfile = [&](float u, float& f, float& z) {
        const float cAmt = ClampF(bevCurve, -1.0f, 1.0f);
        if (cAmt >= 0.0f) {
            const float arcF = std::sin(u * (kPi * 0.5f));
            const float arcZ = std::cos(u * (kPi * 0.5f));
            const float blend = cAmt * 0.92f;
            f = u * (1.0f - blend) + arcF * blend;
            z = bevDepth * ((1.0f - u) * (1.0f - blend) + arcZ * blend);
        } else {
            f = std::pow(u, 1.0f - cAmt * 1.35f);
            z = bevDepth * (1.0f - u);
        }
    };
    evalProfile(t, outFrac, outZ);
    const float dt = 0.02f;
    float fa = 0.0f, za = 0.0f, fb = 0.0f, zb = 0.0f;
    evalProfile(std::max(0.0f, t - dt), fa, za);
    evalProfile(std::min(1.0f, t + dt), fb, zb);
    const float dr = (fb - fa) * bevSize;
    const float dz = za - zb;
    const float len = std::sqrt(dr * dr + dz * dz);
    float hw = 0.7071f;
    float vw = 0.7071f;
    if (len > 1e-6f) {
        hw = std::fabs(dz) / len;
        vw = std::fabs(dr) / len;
    }
    // For flat or negative bevelDepth, preserve outward-tilted rim highlights without snapping rounded positive bevels
    if (bevDepth <= 1e-5f) {
        const float minTilt = (0.89f + 0.62f * t) * (kPi * 0.25f);
        const float targetMinHw = std::sin(minTilt);
        if (hw < targetMinHw) {
            hw = targetMinHw;
            vw = std::sqrt(std::max(0.0f, 1.0f - hw * hw));
        }
    }
    outHorizW = hw;
    outVertW = vw;
}

inline void BuildExtrudedSlabObject(
    std::vector<Vertex>& verts,
    float x0,
    float x1,
    float y0,
    float y1,
    float u0,
    float u1,
    float v0,
    float v1,
    float halfDepth,
    float bevSize,
    float bevDepth,
    float bevCurve,
    int bevSegs,
    int nx,
    int ny) {
    const int sx = std::max(1, nx);
    const int sy = std::max(1, ny);
    const float w = x1 - x0;
    const float h = y1 - y0;
    const float safeBev = ClampF(bevSize, 0.0f, std::min(w, h) * 0.25f);
    const float safeBevD = ClampF(bevDepth, -halfDepth * 0.8f, 0.35f);
    const float zFront = halfDepth + safeBevD;
    const float zBack = -halfDepth - safeBevD;
    const float zWallF = halfDepth;
    const float zWallB = -halfDepth;

    auto mkV = [](float px, float py, float pz, float u, float v, const Vec3& n) {
        Vertex vt;
        vt.px = px; vt.py = py; vt.pz = pz;
        vt.u = u; vt.v = v;
        const Vec3 nn = Vec3Normalize(n);
        vt.nx = nn.x; vt.ny = nn.y; vt.nz = nn.z;
        vt.snx = nn.x; vt.sny = nn.y; vt.snz = nn.z;
        // Orthogonal tangent
        const Vec3 ref = std::fabs(nn.y) < 0.9f ? Vec3{0.0f, 1.0f, 0.0f} : Vec3{1.0f, 0.0f, 0.0f};
        const Vec3 tg = Vec3Normalize(Vec3Cross(ref, nn), {1.0f, 0.0f, 0.0f});
        vt.tx = tg.x; vt.ty = tg.y; vt.tz = tg.z; vt.tw = 1.0f;
        return vt;
    };

    // Subdivided front & back faces (allows smooth deformar.vert twist/bend/taper/noise)
    for (int iy = 0; iy < sy; ++iy) {
        const float ty0 = static_cast<float>(iy) / static_cast<float>(sy);
        const float ty1 = static_cast<float>(iy + 1) / static_cast<float>(sy);
        const float py0 = y0 + ty0 * h;
        const float py1 = y0 + ty1 * h;
        const float tv0 = v0 + ty0 * (v1 - v0);
        const float tv1 = v0 + ty1 * (v1 - v0);
        for (int ix = 0; ix < sx; ++ix) {
            const float tx0 = static_cast<float>(ix) / static_cast<float>(sx);
            const float tx1 = static_cast<float>(ix + 1) / static_cast<float>(sx);
            const float px0 = x0 + tx0 * w;
            const float px1 = x0 + tx1 * w;
            const float tu0 = u0 + tx0 * (u1 - u0);
            const float tu1 = u0 + tx1 * (u1 - u0);

            // Front (+Z)
            PushQuad(verts,
                     mkV(px0, py0, zFront, tu0, tv0, {0.0f, 0.0f, 1.0f}),
                     mkV(px1, py0, zFront, tu1, tv0, {0.0f, 0.0f, 1.0f}),
                     mkV(px1, py1, zFront, tu1, tv1, {0.0f, 0.0f, 1.0f}),
                     mkV(px0, py1, zFront, tu0, tv1, {0.0f, 0.0f, 1.0f}));

            // Back (-Z)
            PushQuad(verts,
                     mkV(px1, py0, zBack, tu1, tv0, {0.0f, 0.0f, -1.0f}),
                     mkV(px0, py0, zBack, tu0, tv0, {0.0f, 0.0f, -1.0f}),
                     mkV(px0, py1, zBack, tu0, tv1, {0.0f, 0.0f, -1.0f}),
                     mkV(px1, py1, zBack, tu1, tv1, {0.0f, 0.0f, -1.0f}));
        }
    }

    // Beveled perimeter rings (front & back) connecting cap edge to extruded side wall
    const int rings = (safeBev > 1e-4f || std::fabs(safeBevD) > 1e-4f)
        ? std::max(1, ClampI(bevSegs, 0, 8))
        : 0;

    auto pushPerimeterBand = [&](float insetA, float zA, float hwA, float vwA,
                                 float insetB, float zB, float hwB, float vwB,
                                 float zSign) {
        const float ax0 = x0 - insetA;
        const float ax1 = x1 + insetA;
        const float ay0 = y0 - insetA;
        const float ay1 = y1 + insetA;
        const float bx0 = x0 - insetB;
        const float bx1 = x1 + insetB;
        const float by0 = y0 - insetB;
        const float by1 = y1 + insetB;

        const float nzA = zSign * vwA;
        const float nzB = zSign * vwB;
        // Top (outward CCW)
        PushQuad(verts,
                 mkV(ax1, ay1, zA, u1, v1, {0.0f, hwA, nzA}),
                 mkV(bx1, by1, zB, u1, v1, {0.0f, hwB, nzB}),
                 mkV(bx0, by1, zB, u0, v1, {0.0f, hwB, nzB}),
                 mkV(ax0, ay1, zA, u0, v1, {0.0f, hwA, nzA}));
        // Bottom (outward CCW)
        PushQuad(verts,
                 mkV(ax0, ay0, zA, u0, v0, {0.0f, -hwA, nzA}),
                 mkV(bx0, by0, zB, u0, v0, {0.0f, -hwB, nzB}),
                 mkV(bx1, by0, zB, u1, v0, {0.0f, -hwB, nzB}),
                 mkV(ax1, ay0, zA, u1, v0, {0.0f, -hwA, nzA}));
        // Right (outward CCW)
        PushQuad(verts,
                 mkV(ax1, ay0, zA, u1, v0, {hwA, 0.0f, nzA}),
                 mkV(bx1, by0, zB, u1, v0, {hwB, 0.0f, nzB}),
                 mkV(bx1, by1, zB, u1, v1, {hwB, 0.0f, nzB}),
                 mkV(ax1, ay1, zA, u1, v1, {hwA, 0.0f, nzA}));
        // Left (outward CCW)
        PushQuad(verts,
                 mkV(ax0, ay1, zA, u0, v1, {-hwA, 0.0f, nzA}),
                 mkV(bx0, by1, zB, u0, v1, {-hwB, 0.0f, nzB}),
                 mkV(bx0, by0, zB, u0, v0, {-hwB, 0.0f, nzB}),
                 mkV(ax0, ay0, zA, u0, v0, {-hwA, 0.0f, nzA}));
    };

    float outerExpand = safeBev;
    if (rings > 0) {
        for (int r = 0; r < rings; ++r) {
            const float t0 = static_cast<float>(r) / static_cast<float>(rings);
            const float t1 = static_cast<float>(r + 1) / static_cast<float>(rings);
            float f0 = 0.0f, z0Off = 0.0f, f1 = 0.0f, z1Off = 0.0f;
            float hw0 = 0.7071f, vw0 = 0.7071f, hw1 = 0.7071f, vw1 = 0.7071f;
            EvalBevelProfileAndWeights(t0, safeBev, safeBevD, bevCurve, f0, z0Off, hw0, vw0);
            EvalBevelProfileAndWeights(t1, safeBev, safeBevD, bevCurve, f1, z1Off, hw1, vw1);
            pushPerimeterBand(safeBev * f0, zWallF + z0Off, hw0, vw0, safeBev * f1, zWallF + z1Off, hw1, vw1, 1.0f);
            pushPerimeterBand(safeBev * f1, zWallB - z1Off, hw1, vw1, safeBev * f0, zWallB - z0Off, hw0, vw0, -1.0f);
        }
    } else {
        outerExpand = 0.0f;
    }

    // Extruded outer side walls
    pushPerimeterBand(outerExpand, zWallF, 1.0f, 0.0f, outerExpand, zWallB, 1.0f, 0.0f, 0.0f);
}

inline void BuildExtrudedSlabMesh(const MeshParams& p, MeshData& out) {
    out.verts.clear();
    out.objects.clear();

    const float aspect = ClampF(p.aspect, 0.1f, 10.0f);
    const float expandPad = ClampF(p.expand * 0.012f, -0.18f, 0.40f);
    const float halfH = std::max(0.25f, 0.9f + expandPad);
    const float halfW = std::max(0.25f, halfH * aspect);
    const float halfD = ClampF(p.extrude * 0.105f * halfH, 0.004f, 1.6f * halfH);
    const float bevSize = ClampF(p.bevelSize * 0.052f * halfH, 0.0f, std::min(halfW, halfH) * 0.18f);
    const float bevDepth = ClampF(p.bevelDepth * 0.036f * halfH, -halfD * 0.60f, 0.40f * halfH);
    const int nObj = p.multiObject ? ClampI(p.objectCount, 1, 12) : 1;

    out.halfW = halfW;
    out.halfH = halfH;
    out.halfD = halfD + std::max(0.0f, bevDepth);

    const int subSegX = std::max(2, p.segX / nObj);
    const int subSegY = std::max(2, p.segY);

    for (int i = 0; i < nObj; ++i) {
        const float u0 = static_cast<float>(i) / static_cast<float>(nObj);
        const float u1 = static_cast<float>(i + 1) / static_cast<float>(nObj);
        const float x0 = -halfW + u0 * (2.0f * halfW);
        const float x1 = -halfW + u1 * (2.0f * halfW);
        const float cx = 0.5f * (x0 + x1);

        MeshSubObject obj;
        obj.firstVertex = static_cast<int>(out.verts.size());
        obj.center = {cx, 0.0f, 0.0f};
        obj.index = i;

        BuildExtrudedSlabObject(
            out.verts,
            x0, x1, -halfH, halfH,
            u0, u1, 0.0f, 1.0f,
            halfD, bevSize, bevDepth, p.bevelCurve, p.bevelSegments,
            subSegX, subSegY);

        obj.vertexCount = static_cast<int>(out.verts.size()) - obj.firstVertex;
        out.objects.push_back(obj);
    }
}

// ============================================================================
// Vector 2D contour cleanup, polygon-with-holes triangulation & 3D extrusion
// (Pure C++20, -fno-exceptions -fno-rtti, zero Skia dependency)
// ============================================================================
struct Vec2 {
    float x = 0.0f;
    float y = 0.0f;
};

struct Contour2D {
    std::vector<Vec2> pts;
};

struct ObjectOutline2D {
    std::vector<Contour2D> contours;
};

inline float Cross2D(const Vec2& a, const Vec2& b, const Vec2& c) {
    return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
}

inline double SignedArea2D(const std::vector<Vec2>& pts) {
    const size_t n = pts.size();
    if (n < 3u) return 0.0;
    double area = 0.0;
    for (size_t i = 0; i < n; ++i) {
        const Vec2& a = pts[i];
        const Vec2& b = pts[(i + 1u) % n];
        area += static_cast<double>(a.x) * static_cast<double>(b.y) -
                static_cast<double>(b.x) * static_cast<double>(a.y);
    }
    return area * 0.5;
}

inline void CleanContour2D(const std::vector<Vec2>& raw, std::vector<Vec2>& out, float eps = 1e-5f) {
    out.clear();
    if (raw.size() < 3u) return;
    const float eps2 = eps * eps;
    out.reserve(raw.size());
    for (const Vec2& p : raw) {
        if (!std::isfinite(p.x) || !std::isfinite(p.y)) continue;
        if (!out.empty()) {
            const float dx = p.x - out.back().x;
            const float dy = p.y - out.back().y;
            if (dx * dx + dy * dy <= eps2) continue;
        }
        out.push_back(p);
    }
    while (out.size() >= 2u) {
        const float dx = out.back().x - out.front().x;
        const float dy = out.back().y - out.front().y;
        if (dx * dx + dy * dy <= eps2) {
            out.pop_back();
        } else {
            break;
        }
    }
    // Remove strictly collinear middle vertices so ear clipping & miter normals stay clean
    bool removed = true;
    while (removed && out.size() >= 3u) {
        removed = false;
        const size_t n = out.size();
        for (size_t i = 0; i < n; ++i) {
            const Vec2& prev = out[(i + n - 1u) % n];
            const Vec2& curr = out[i];
            const Vec2& next = out[(i + 1u) % n];
            const float ux = curr.x - prev.x;
            const float uy = curr.y - prev.y;
            const float vx = next.x - curr.x;
            const float vy = next.y - curr.y;
            const float lenU = std::sqrt(ux * ux + uy * uy);
            const float lenV = std::sqrt(vx * vx + vy * vy);
            if (lenU <= eps || lenV <= eps) {
                out.erase(out.begin() + static_cast<std::ptrdiff_t>(i));
                removed = true;
                break;
            }
            const float sinTheta = std::fabs(ux * vy - uy * vx) / (lenU * lenV);
            const float cosTheta = (ux * vx + uy * vy) / (lenU * lenV);
            // Remove collinear middle vertices and 180-degree hairpin spikes
            if (sinTheta < 1e-4f && (cosTheta > 0.0f || cosTheta < -0.9999f)) {
                out.erase(out.begin() + static_cast<std::ptrdiff_t>(i));
                removed = true;
                break;
            }
        }
    }
    if (out.size() < 3u || std::fabs(SignedArea2D(out)) < 1e-9) {
        out.clear();
    }
}

inline bool PointInContour2D(const std::vector<Vec2>& poly, const Vec2& p) {
    const size_t n = poly.size();
    bool inside = false;
    for (size_t i = 0, j = n - 1u; i < n; j = i++) {
        const Vec2& a = poly[i];
        const Vec2& b = poly[j];
        if ((a.y > p.y) != (b.y > p.y)) {
            const double xInt = static_cast<double>(b.x - a.x) * static_cast<double>(p.y - a.y) /
                                static_cast<double>(b.y - a.y) + static_cast<double>(a.x);
            if (static_cast<double>(p.x) < xInt) inside = !inside;
        }
    }
    return inside;
}

inline bool PointInTri2D(const Vec2& p, const Vec2& a, const Vec2& b, const Vec2& c, float tol = -1e-6f) {
    const float c1 = Cross2D(a, b, p);
    const float c2 = Cross2D(b, c, p);
    const float c3 = Cross2D(c, a, p);
    return (c1 >= tol && c2 >= tol && c3 >= tol);
}

inline Vec2 InteriorProbePoint2D(const std::vector<Vec2>& rawPts) {
    const size_t n = rawPts.size();
    if (n < 3u) return n > 0u ? rawPts[0u] : Vec2{};
    std::vector<Vec2> ccw = rawPts;
    if (SignedArea2D(ccw) < 0.0) {
        std::reverse(ccw.begin(), ccw.end());
    }
    for (size_t i = 0u; i < n; ++i) {
        const Vec2& a = ccw[(i + n - 1u) % n];
        const Vec2& b = ccw[i];
        const Vec2& c = ccw[(i + 1u) % n];
        if (Cross2D(a, b, c) <= 1e-8f) continue;
        bool hasInside = false;
        for (size_t j = 0u; j < n; ++j) {
            if (j == (i + n - 1u) % n || j == i || j == (i + 1u) % n) continue;
            if (PointInTri2D(ccw[j], a, b, c, -1e-6f)) {
                hasInside = true;
                break;
            }
        }
        if (!hasInside) {
            return {(a.x + b.x + c.x) * (1.0f / 3.0f),
                    (a.y + b.y + c.y) * (1.0f / 3.0f)};
        }
    }
    return rawPts[0u];
}
inline bool SegmentsIntersectProper2D(const Vec2& a, const Vec2& b, const Vec2& c, const Vec2& d) {
    const float d1 = Cross2D(a, b, c);
    const float d2 = Cross2D(a, b, d);
    const float d3 = Cross2D(c, d, a);
    const float d4 = Cross2D(c, d, b);
    return ((d1 > 1e-7f && d2 < -1e-7f) || (d1 < -1e-7f && d2 > 1e-7f)) &&
           ((d3 > 1e-7f && d4 < -1e-7f) || (d3 < -1e-7f && d4 > 1e-7f));
}

// Bridges a CW hole contour into a CCW outer contour via Eberly mutual-visibility check
inline void BridgeHoleIntoOuter(std::vector<Vec2>& outer, const std::vector<Vec2>& hole) {
    const size_t hn = hole.size();
    const size_t on = outer.size();
    if (hn < 3u || on < 3u) return;

    // 1) Find rightmost vertex M on hole
    size_t hMaxIdx = 0u;
    for (size_t i = 1u; i < hn; ++i) {
        if (hole[i].x > hole[hMaxIdx].x ||
            (hole[i].x == hole[hMaxIdx].x && hole[i].y < hole[hMaxIdx].y)) {
            hMaxIdx = i;
        }
    }
    const Vec2& M = hole[hMaxIdx];

    // 2) Cast ray +X from M against edges of outer to find closest intersection I
    bool foundHit = false;
    float bestX = 0.0f;
    size_t hitEdgeA = 0u;
    size_t hitEdgeB = 0u;
    for (size_t i = 0u; i < on; ++i) {
        const size_t j = (i + 1u) % on;
        const Vec2& a = outer[i];
        const Vec2& b = outer[j];
        if ((a.y <= M.y && b.y >= M.y) || (b.y <= M.y && a.y >= M.y)) {
            const float dy = b.y - a.y;
            if (std::fabs(dy) < 1e-8f) {
                if (std::fabs(a.y - M.y) < 1e-6f) {
                    const float ex = std::max(a.x, b.x);
                    if (ex >= M.x - 1e-6f) {
                        const float candX = std::max(M.x, std::min(a.x, b.x));
                        if (!foundHit || candX < bestX) {
                            foundHit = true;
                            bestX = candX;
                            hitEdgeA = i;
                            hitEdgeB = j;
                        }
                    }
                }
                continue;
            }
            const float t = (M.y - a.y) / dy;
            if (t >= 0.0f && t <= 1.0f) {
                const float ix = a.x + t * (b.x - a.x);
                if (ix >= M.x - 1e-6f && (!foundHit || ix < bestX)) {
                    foundHit = true;
                    bestX = ix;
                    hitEdgeA = i;
                    hitEdgeB = j;
                }
            }
        }
    }

    size_t bridgeIdx = 0u;
    if (foundHit) {
        const Vec2 I{bestX, M.y};
        size_t Pidx = (outer[hitEdgeA].x >= outer[hitEdgeB].x) ? hitEdgeA : hitEdgeB;
        const Vec2& P = outer[Pidx];

        // Check if any reflex outer vertex falls strictly inside triangle (M, I, P)
        float bestAngleCos = -2.0f;
        float bestDist2 = 1e30f;
        size_t bestReflex = Pidx;
        const bool checkTri = std::fabs(P.y - M.y) > 1e-6f && std::fabs(I.x - M.x) > 1e-6f;
        if (checkTri) {
            const bool ccwTri = Cross2D(M, I, P) > 0.0f;
            const Vec2 ta = M;
            const Vec2 tb = ccwTri ? I : P;
            const Vec2 tc = ccwTri ? P : I;
            for (size_t i = 0u; i < on; ++i) {
                if (i == Pidx) continue;
                const Vec2& v = outer[i];
                if (v.x < M.x - 1e-6f) continue;
                const Vec2& prev = outer[(i + on - 1u) % on];
                const Vec2& next = outer[(i + 1u) % on];
                // Reflex vertex of CCW polygon has cross(prev, v, next) < 0
                if (Cross2D(prev, v, next) >= 0.0f) continue;
                if (PointInTri2D(v, ta, tb, tc, 0.0f)) {
                    const float dx = v.x - M.x;
                    const float dy = v.y - M.y;
                    const float d2 = dx * dx + dy * dy;
                    if (d2 > 1e-12f) {
                        const float cosA = dx / std::sqrt(d2);
                        if (cosA > bestAngleCos + 1e-6f ||
                            (std::fabs(cosA - bestAngleCos) <= 1e-6f && d2 < bestDist2)) {
                            bestAngleCos = cosA;
                            bestDist2 = d2;
                            bestReflex = i;
                        }
                    }
                }
            }
        }
        bridgeIdx = bestReflex;
    } else {
        // Fallback: closest mutually visible outer vertex
        float bestD2 = 1e30f;
        for (size_t i = 0u; i < on; ++i) {
            const float dx = outer[i].x - M.x;
            const float dy = outer[i].y - M.y;
            const float d2 = dx * dx + dy * dy;
            if (d2 < bestD2) {
                bool blocked = false;
                for (size_t e = 0u; e < on; ++e) {
                    const size_t en = (e + 1u) % on;
                    if (e == i || en == i) continue;
                    if (SegmentsIntersectProper2D(M, outer[i], outer[e], outer[en])) {
                        blocked = true;
                        break;
                    }
                }
                if (!blocked) {
                    bestD2 = d2;
                    bridgeIdx = i;
                }
            }
        }
    }

    // Splice: outer[0..bridgeIdx], hole[hMaxIdx..wrap..hMaxIdx], outer[bridgeIdx..end]
    std::vector<Vec2> merged;
    merged.reserve(on + hn + 2u);
    for (size_t i = 0u; i <= bridgeIdx; ++i) merged.push_back(outer[i]);
    for (size_t k = 0u; k <= hn; ++k) merged.push_back(hole[(hMaxIdx + k) % hn]);
    merged.push_back(outer[bridgeIdx]);
    for (size_t i = bridgeIdx + 1u; i < on; ++i) merged.push_back(outer[i]);
    outer.swap(merged);
}

inline void EarClipPolygon2D(const std::vector<Vec2>& poly, std::vector<std::array<Vec2, 3>>& outTris) {
    const size_t n0 = poly.size();
    if (n0 < 3u) return;
    std::vector<size_t> idx(n0);
    for (size_t i = 0u; i < n0; ++i) idx[i] = i;

    auto removeZeroEars = [&]() {
        bool changed = true;
        while (changed && idx.size() > 3u) {
            changed = false;
            const size_t m = idx.size();
            for (size_t i = 0u; i < m; ++i) {
                const Vec2& a = poly[idx[(i + m - 1u) % m]];
                const Vec2& b = poly[idx[i]];
                const Vec2& c = poly[idx[(i + 1u) % m]];
                if (std::fabs(Cross2D(a, b, c)) < 1e-10f) {
                    // Check if b lies between a and c or coincides with neighbors
                    const float dx1 = b.x - a.x, dy1 = b.y - a.y;
                    const float dx2 = c.x - b.x, dy2 = c.y - b.y;
                    if (dx1 * dx2 + dy1 * dy2 >= -1e-9f ||
                        (dx1 * dx1 + dy1 * dy1 < 1e-10f) ||
                        (dx2 * dx2 + dy2 * dy2 < 1e-10f)) {
                        idx.erase(idx.begin() + static_cast<std::ptrdiff_t>(i));
                        changed = true;
                        break;
                    }
                }
            }
        }
    };

    const size_t maxIters = n0 * n0 + 64u;
    size_t iters = 0u;
    while (idx.size() > 3u && iters < maxIters) {
        ++iters;
        bool clipped = false;
        const size_t m = idx.size();
        for (size_t pass = 0u; pass < 2u && !clipped; ++pass) {
            const float triTol = (pass == 0u) ? 0.0f : -1e-5f;
            for (size_t i = 0u; i < m; ++i) {
                const size_t ia = idx[(i + m - 1u) % m];
                const size_t ib = idx[i];
                const size_t ic = idx[(i + 1u) % m];
                const Vec2& a = poly[ia];
                const Vec2& b = poly[ib];
                const Vec2& c = poly[ic];
                if (Cross2D(a, b, c) <= 1e-9f) continue;

                bool hasInside = false;
                const auto samePt = [](const Vec2& u, const Vec2& v) {
                    const float dx = u.x - v.x;
                    const float dy = u.y - v.y;
                    return dx * dx + dy * dy <= 1e-10f;
                };
                for (size_t j = 0u; j < m; ++j) {
                    const size_t ij = idx[j];
                    if (ij == ia || ij == ib || ij == ic) continue;
                    const Vec2& p = poly[ij];
                    // Skip bridge duplicate vertices located right on a, b, or c
                    if (samePt(p, a) || samePt(p, b) || samePt(p, c)) continue;
                    if (PointInTri2D(p, a, b, c, triTol)) {
                        hasInside = true;
                        break;
                    }
                }
                if (!hasInside && pass == 1u) {
                    for (size_t e = 0u; e < m; ++e) {
                        const size_t ea = idx[e];
                        const size_t eb = idx[(e + 1u) % m];
                        if (ea == ia || ea == ib || ea == ic || eb == ia || eb == ib || eb == ic) continue;
                        if (SegmentsIntersectProper2D(a, c, poly[ea], poly[eb])) {
                            hasInside = true;
                            break;
                        }
                    }
                }
                if (!hasInside) {
                    outTris.push_back({a, b, c});
                    idx.erase(idx.begin() + static_cast<std::ptrdiff_t>(i));
                    clipped = true;
                    break;
                }
            }
        }
        if (!clipped) {
            removeZeroEars();
            if (idx.size() == m) {
                // Emergency progress: prefer non-crossing positive-area ear, never emit overlapping degenerate ears
                size_t bestI = 0u;
                float bestArea = 0.0f;
                bool bestCrosses = true;
                for (size_t i = 0u; i < m; ++i) {
                    const size_t ia = idx[(i + m - 1u) % m];
                    const size_t ib = idx[i];
                    const size_t ic = idx[(i + 1u) % m];
                    const float cr = Cross2D(poly[ia], poly[ib], poly[ic]);
                    if (cr <= 1e-9f) continue;
                    bool crosses = false;
                    for (size_t e = 0u; e < m; ++e) {
                        const size_t ea = idx[e];
                        const size_t eb = idx[(e + 1u) % m];
                        if (ea == ia || ea == ib || ea == ic || eb == ia || eb == ib || eb == ic) continue;
                        if (SegmentsIntersectProper2D(poly[ia], poly[ic], poly[ea], poly[eb])) {
                            crosses = true;
                            break;
                        }
                    }
                    if ((!crosses && bestCrosses) || (crosses == bestCrosses && cr > bestArea)) {
                        bestArea = cr;
                        bestI = i;
                        bestCrosses = crosses;
                    }
                }
                if (bestArea > 1e-9f && !bestCrosses) {
                    outTris.push_back({
                        poly[idx[(bestI + m - 1u) % m]],
                        poly[idx[bestI]],
                        poly[idx[(bestI + 1u) % m]],
                    });
                }
                idx.erase(idx.begin() + static_cast<std::ptrdiff_t>(bestI));
            }
        }
    }
    if (idx.size() == 3u) {
        const Vec2& a = poly[idx[0u]];
        const Vec2& b = poly[idx[1u]];
        const Vec2& c = poly[idx[2u]];
        if (Cross2D(a, b, c) > 1e-10f) {
            outTris.push_back({a, b, c});
        }
    }
}

inline void ComputeContourMiterNormals2D(
    const std::vector<Vec2>& pts,
    std::vector<Vec2>& outNormals,
    float maxOffset = -1.0f) {
    const size_t n = pts.size();
    outNormals.assign(n, {0.0f, 1.0f});
    if (n < 3u) return;
    // For CCW outer contour & CW hole contour, edge (a -> b) has outward normal (dy, -dx) / len.
    // Clamp miter length both by angle limit and by adjacent edge lengths when maxOffset > 0
    // so narrow curved hole contours (like 'e' or 'a') never fold or self-intersect.
    for (size_t i = 0u; i < n; ++i) {
        const Vec2& prev = pts[(i + n - 1u) % n];
        const Vec2& curr = pts[i];
        const Vec2& next = pts[(i + 1u) % n];
        const float dx0 = curr.x - prev.x;
        const float dy0 = curr.y - prev.y;
        const float dx1 = next.x - curr.x;
        const float dy1 = next.y - curr.y;
        const float l0 = std::max(1e-6f, std::sqrt(dx0 * dx0 + dy0 * dy0));
        const float l1 = std::max(1e-6f, std::sqrt(dx1 * dx1 + dy1 * dy1));
        const Vec2 n0{dy0 / l0, -dx0 / l0};
        const Vec2 n1{dy1 / l1, -dx1 / l1};
        const float bx = n0.x + n1.x;
        const float by = n0.y + n1.y;
        const float bl = std::sqrt(bx * bx + by * by);
        if (bl < 1e-4f) {
            outNormals[i] = n0;
        } else {
            const Vec2 miterDir{bx / bl, by / bl};
            const float denom = std::max(0.55f, miterDir.x * n0.x + miterDir.y * n0.y);
            float miterLen = std::min(1.35f, 1.0f / denom);
            if (maxOffset > 1e-6f) {
                const float sinTurn = std::fabs(dx0 * dy1 - dy0 * dx1) / (l0 * l1);
                const float turnWeight = std::max(0.15f, sinTurn);
                const float maxSafe = 0.45f * std::min(l0, l1) / (maxOffset * turnWeight);
                const float edgeClamp = ClampF(maxSafe, 0.05f, 1.35f);
                const float cross = dx0 * dy1 - dy0 * dx1;
                if (cross < 0.0f) {
                    miterLen = std::min(miterLen, edgeClamp);
                } else {
                    miterLen = std::min(miterLen, std::max(0.75f, edgeClamp));
                }
            }
            outNormals[i] = {miterDir.x * miterLen, miterDir.y * miterLen};
        }
    }
}

inline void BuildExtrudedVectorMesh(
    const std::vector<ObjectOutline2D>& objects,
    const MeshParams& p,
    MeshData& out) {
    out.verts.clear();
    out.objects.clear();
    if (objects.empty()) return;

    float gMinX = 1e30f, gMaxX = -1e30f;
    float gMinY = 1e30f, gMaxY = -1e30f;
    bool anyPt = false;
    for (const auto& obj : objects) {
        for (const auto& c : obj.contours) {
            for (const auto& pt : c.pts) {
                if (!std::isfinite(pt.x) || !std::isfinite(pt.y)) continue;
                gMinX = std::min(gMinX, pt.x);
                gMaxX = std::max(gMaxX, pt.x);
                gMinY = std::min(gMinY, pt.y);
                gMaxY = std::max(gMaxY, pt.y);
                anyPt = true;
            }
        }
    }
    if (!anyPt) return;

    const float spanW = std::max(1e-4f, gMaxX - gMinX);
    const float spanH = std::max(1e-4f, gMaxY - gMinY);
    const float halfH = std::max(0.05f, spanH * 0.5f);
    const float halfW = std::max(0.05f, spanW * 0.5f);
    const float refScale = std::min(spanH * 1.15f, std::max(spanH, spanW * 0.16f));
    const float halfD = ClampF(p.extrude * 0.15f * refScale, 0.006f, 1.5f * refScale);
    const float maxSafeBev = std::min(halfH * 0.20f, halfW * 0.11f);
    const float bevSize = ClampF(p.bevelSize * 0.165f * refScale, 0.0f, maxSafeBev);
    const float bevDepth = ClampF(p.bevelDepth * 0.040f * refScale, -halfD * 0.60f, 0.40f * refScale);
    const float zFront = halfD + bevDepth;
    const float zBack = -halfD - bevDepth;
    const float zWallF = halfD;
    const float zWallB = -halfD;
    const float expandOff = ClampF(p.expand * 0.008f * refScale, -0.08f * refScale, 0.18f * refScale);
    const int rings = (p.bevelSegments > 0 && (bevSize > 1e-5f || std::fabs(bevDepth) > 1e-5f))
        ? std::max(2, ClampI(p.bevelSegments, 1, 6))
        : 0;

    out.halfW = halfW;
    out.halfH = halfH;
    out.halfD = halfD + std::max(0.0f, bevDepth);

    auto makeVert = [&](float px, float py, float pz, const Vec3& n) -> Vertex {
        Vertex vt;
        vt.px = px;
        vt.py = py;
        vt.pz = pz;
        vt.u = (px - gMinX) / spanW;
        vt.v = (py - gMinY) / spanH;
        const Vec3 nn = Vec3Normalize(n);
        vt.nx = nn.x; vt.ny = nn.y; vt.nz = nn.z;
        vt.snx = nn.x; vt.sny = nn.y; vt.snz = nn.z;
        const Vec3 ref = (std::fabs(nn.y) < 0.9f) ? Vec3{0.0f, 1.0f, 0.0f} : Vec3{1.0f, 0.0f, 0.0f};
        const Vec3 tg = Vec3Normalize(Vec3Cross(ref, nn), {1.0f, 0.0f, 0.0f});
        vt.tx = tg.x; vt.ty = tg.y; vt.tz = tg.z; vt.tw = 1.0f;
        return vt;
    };

    int objOutIdx = 0;
    for (const auto& rawObj : objects) {
        // 1) Clean all contours of this glyph/shape
        struct CleanContour {
            std::vector<Vec2> pts;
            double absArea = 0.0;
            bool isHole = false;
            int parentIdx = -1;
            std::vector<int> holes;
            float maxX = 0.0f;
        };
        std::vector<CleanContour> contours;
        contours.reserve(rawObj.contours.size());
        for (const auto& rc : rawObj.contours) {
            std::vector<Vec2> cleaned;
            CleanContour2D(rc.pts, cleaned);
            if (cleaned.size() < 3u) continue;
            const double area = SignedArea2D(cleaned);
            CleanContour cc;
            cc.pts = std::move(cleaned);
            cc.absArea = std::fabs(area);
            cc.maxX = cc.pts[0u].x;
            for (const Vec2& q : cc.pts) cc.maxX = std::max(cc.maxX, q.x);
            contours.push_back(std::move(cc));
        }
        if (contours.empty()) continue;

        // 2) Classify outer vs hole contours by even-odd nesting depth using strictly interior ear-centroid probes
        const size_t nc = contours.size();
        for (size_t i = 0u; i < nc; ++i) {
            int depth = 0;
            int bestParent = -1;
            double bestParentArea = 1e300;
            const Vec2 probe = InteriorProbePoint2D(contours[i].pts);
            for (size_t j = 0u; j < nc; ++j) {
                if (i == j || contours[j].absArea <= contours[i].absArea) continue;
                if (PointInContour2D(contours[j].pts, probe)) {
                    ++depth;
                    if (contours[j].absArea < bestParentArea) {
                        bestParentArea = contours[j].absArea;
                        bestParent = static_cast<int>(j);
                    }
                }
            }
            contours[i].isHole = ((depth & 1) == 1);
            contours[i].parentIdx = bestParent;
            const double sa = SignedArea2D(contours[i].pts);
            if (contours[i].isHole) {
                if (sa > 0.0) std::reverse(contours[i].pts.begin(), contours[i].pts.end());
            } else {
                if (sa < 0.0) std::reverse(contours[i].pts.begin(), contours[i].pts.end());
            }
        }
        for (size_t i = 0u; i < nc; ++i) {
            if (contours[i].isHole && contours[i].parentIdx >= 0) {
                contours[static_cast<size_t>(contours[i].parentIdx)].holes.push_back(static_cast<int>(i));
            }
        }

        // Apply optional expand offset smoothly along outward miter normals
        std::vector<std::vector<Vec2>> miters(nc);
        std::vector<float> contourBevSize(nc, bevSize);
        for (size_t i = 0u; i < nc; ++i) {
            if (contours[i].isHole && bevSize > 1e-6f) {
                float hMinX = contours[i].pts[0u].x, hMaxX = hMinX;
                float hMinY = contours[i].pts[0u].y, hMaxY = hMinY;
                for (const Vec2& q : contours[i].pts) {
                    hMinX = std::min(hMinX, q.x);
                    hMaxX = std::max(hMaxX, q.x);
                    hMinY = std::min(hMinY, q.y);
                    hMaxY = std::max(hMaxY, q.y);
                }
                const float hMinSpan = std::min(hMaxX - hMinX, hMaxY - hMinY);
                // Keep hole bevel strictly below ~40% of the hole's minimum radius so 'e'/'a'/'o' holes visibly tighten without pinching closed
                const float holeLimit = std::max(0.0f, hMinSpan * 0.20f);
                contourBevSize[i] = std::min(bevSize, holeLimit);
            }
            ComputeContourMiterNormals2D(contours[i].pts, miters[i], contourBevSize[i]);
            if (std::fabs(expandOff) > 1e-6f) {
                const float maxExp = contours[i].isHole
                    ? std::min(std::fabs(expandOff), contourBevSize[i] * 0.5f) * (expandOff >= 0.0f ? 1.0f : -1.0f)
                    : expandOff;
                for (size_t vi = 0u; vi < contours[i].pts.size(); ++vi) {
                    contours[i].pts[vi].x += miters[i][vi].x * maxExp;
                    contours[i].pts[vi].y += miters[i][vi].y * maxExp;
                }
                contours[i].maxX = contours[i].pts[0u].x;
                for (const Vec2& q : contours[i].pts) contours[i].maxX = std::max(contours[i].maxX, q.x);
            }
        }

        // 3) Compute sub-object center from its bounding box
        float oMinX = 1e30f, oMaxX = -1e30f, oMinY = 1e30f, oMaxY = -1e30f;
        for (const auto& c : contours) {
            for (const Vec2& q : c.pts) {
                oMinX = std::min(oMinX, q.x);
                oMaxX = std::max(oMaxX, q.x);
                oMinY = std::min(oMinY, q.y);
                oMaxY = std::max(oMaxY, q.y);
            }
        }

        MeshSubObject sub;
        sub.firstVertex = static_cast<int>(out.verts.size());
        sub.center = {0.5f * (oMinX + oMaxX), 0.5f * (oMinY + oMaxY), 0.0f};
        sub.index = objOutIdx;

        // 4) Triangulate each outer contour with its direct holes -> front & back caps
        std::vector<std::array<Vec2, 3>> tris;
        for (size_t i = 0u; i < nc; ++i) {
            if (contours[i].isHole) continue;
            std::vector<Vec2> poly = contours[i].pts;
            std::vector<int> hList = contours[i].holes;
            std::sort(hList.begin(), hList.end(), [&](int a, int b) {
                return contours[static_cast<size_t>(a)].maxX > contours[static_cast<size_t>(b)].maxX;
            });
            for (int hi : hList) {
                BridgeHoleIntoOuter(poly, contours[static_cast<size_t>(hi)].pts);
            }
            EarClipPolygon2D(poly, tris);
        }

        for (const auto& tri : tris) {
            // Front cap (+Z, CCW)
            PushTri(out.verts,
                    makeVert(tri[0].x, tri[0].y, zFront, {0.0f, 0.0f, 1.0f}),
                    makeVert(tri[1].x, tri[1].y, zFront, {0.0f, 0.0f, 1.0f}),
                    makeVert(tri[2].x, tri[2].y, zFront, {0.0f, 0.0f, 1.0f}));
            // Back cap (-Z, CW)
            PushTri(out.verts,
                    makeVert(tri[0].x, tri[0].y, zBack, {0.0f, 0.0f, -1.0f}),
                    makeVert(tri[2].x, tri[2].y, zBack, {0.0f, 0.0f, -1.0f}),
                    makeVert(tri[1].x, tri[1].y, zBack, {0.0f, 0.0f, -1.0f}));
        }

        // 5) Bevel strips & extruded side walls for every contour (outer AND hole!)
        for (size_t ci = 0u; ci < nc; ++ci) {
            const auto& pts = contours[ci].pts;
            const auto& mn = miters[ci];
            const size_t n = pts.size();
            const float cBevSize = contourBevSize[ci];
            const bool isHole = contours[ci].isHole;

            // Compute unit outward vertex directions (smoothed tangentially along the contour,
            // never averaged with flat front/back caps) and split cleanly at Nova's 30-degree crease threshold.
            constexpr float kCreaseCos = 0.8660254f; // cos(30 deg), matching ExtrusaoDoElement::ACOS_30
            std::vector<Vec2> smoothDir(n, {0.0f, 1.0f});
            for (size_t vi = 0u; vi < n; ++vi) {
                const Vec2& prev = pts[(vi + n - 1u) % n];
                const Vec2& curr = pts[vi];
                const Vec2& next = pts[(vi + 1u) % n];
                const float dx0 = curr.x - prev.x, dy0 = curr.y - prev.y;
                const float dx1 = next.x - curr.x, dy1 = next.y - curr.y;
                const float l0 = std::max(1e-6f, std::sqrt(dx0 * dx0 + dy0 * dy0));
                const float l1 = std::max(1e-6f, std::sqrt(dx1 * dx1 + dy1 * dy1));
                const Vec2 n0{dy0 / l0, -dx0 / l0};
                const Vec2 n1{dy1 / l1, -dx1 / l1};
                const float dotN = n0.x * n1.x + n0.y * n1.y;
                if (dotN > kCreaseCos) {
                    const float sx = n0.x + n1.x, sy = n0.y + n1.y;
                    const float sl = std::sqrt(sx * sx + sy * sy);
                    smoothDir[vi] = (sl > 1e-5f) ? Vec2{sx / sl, sy / sl} : n0;
                } else {
                    smoothDir[vi] = n1;
                }
            }

            // Clamp per-vertex bevel offset so adjacent segments on tight holes/concave corners never cross or invert
            std::vector<Vec2> safeOff(n, {0.0f, 0.0f});
            float hCx = 0.0f, hCy = 0.0f;
            if (isHole && n > 0u) {
                for (const Vec2& q : pts) { hCx += q.x; hCy += q.y; }
                hCx /= static_cast<float>(n);
                hCy /= static_cast<float>(n);
            }
            for (size_t vi = 0u; vi < n; ++vi) {
                float ox = mn[vi].x * cBevSize;
                float oy = mn[vi].y * cBevSize;
                if (isHole) {
                    const float rx = hCx - pts[vi].x;
                    const float ry = hCy - pts[vi].y;
                    const float distC = std::sqrt(rx * rx + ry * ry);
                    const float oLen = std::sqrt(ox * ox + oy * oy);
                    const float maxR = distC * 0.38f;
                    if (oLen > maxR && oLen > 1e-6f) {
                        const float k = maxR / oLen;
                        ox *= k;
                        oy *= k;
                    }
                }
                safeOff[vi] = {ox, oy};
            }
            for (int iter = 0; iter < 8; ++iter) {
                bool anyAdjusted = false;
                for (size_t ei = 0u; ei < n; ++ei) {
                    const size_t ej = (ei + 1u) % n;
                    const float ex = pts[ej].x - pts[ei].x;
                    const float ey = pts[ej].y - pts[ei].y;
                    const float elen2 = ex * ex + ey * ey;
                    if (elen2 < 1e-12f) continue;
                    const float elen = std::sqrt(elen2);
                    const Vec2 edgeOut{ey / elen, -ex / elen};
                    const float ox = ex + (safeOff[ej].x - safeOff[ei].x);
                    const float oy = ey + (safeOff[ej].y - safeOff[ei].y);
                    const float proj = ex * ox + ey * oy;
                    const Vec2 a1{pts[ei].x + safeOff[ei].x, pts[ei].y + safeOff[ei].y};
                    const Vec2 b1{pts[ej].x + safeOff[ej].x, pts[ej].y + safeOff[ej].y};
                    const float d0 = safeOff[ei].x * edgeOut.x + safeOff[ei].y * edgeOut.y;
                    const float d1 = safeOff[ej].x * edgeOut.x + safeOff[ej].y * edgeOut.y;
                    const float cA = Cross2D(pts[ei], a1, b1);
                    const float cB = Cross2D(pts[ei], b1, pts[ej]);
                    if (proj < 0.05f * elen2 || d0 <= 0.0f || d1 <= 0.0f || cA <= 0.0f || cB <= 0.0f) {
                        const float shrink = (proj < 0.05f * elen2)
                            ? ClampF((0.95f * elen2) / std::max(1e-12f, elen2 - proj), 0.0f, 0.70f)
                            : 0.50f;
                        safeOff[ei].x *= shrink;
                        safeOff[ei].y *= shrink;
                        safeOff[ej].x *= shrink;
                        safeOff[ej].y *= shrink;
                        anyAdjusted = true;
                    }
                }
                if (!anyAdjusted) break;
            }

            for (size_t ei = 0u; ei < n; ++ei) {
                const size_t ej = (ei + 1u) % n;
                const Vec2& p0 = pts[ei];
                const Vec2& p1 = pts[ej];
                const float dx = p1.x - p0.x;
                const float dy = p1.y - p0.y;
                const float elen = std::max(1e-6f, std::sqrt(dx * dx + dy * dy));
                const Vec2 edgeOut{dy / elen, -dx / elen};
                const Vec2 nDir0 = (edgeOut.x * smoothDir[ei].x + edgeOut.y * smoothDir[ei].y > kCreaseCos) ? smoothDir[ei] : edgeOut;
                const Vec2 nDir1 = (edgeOut.x * smoothDir[ej].x + edgeOut.y * smoothDir[ej].y > kCreaseCos) ? smoothDir[ej] : edgeOut;

                if (rings > 0 && (cBevSize > 1e-6f || std::fabs(bevDepth) > 1e-6f)) {
                    const bool flatBevel = (std::fabs(bevDepth) <= 1e-5f);
                    const int effRings = flatBevel ? 1 : rings;
                    for (int r = 0; r < effRings; ++r) {
                        const float t0 = static_cast<float>(r) / static_cast<float>(effRings);
                        const float t1 = static_cast<float>(r + 1) / static_cast<float>(effRings);
                        float f0 = 0.0f, zOff0 = 0.0f, f1 = 0.0f, zOff1 = 0.0f;
                        float hw0 = 0.7071f, vw0 = 0.7071f, hw1 = 0.7071f, vw1 = 0.7071f;
                        if (flatBevel) {
                            f0 = 0.0f; zOff0 = 0.0f; hw0 = 0.0f; vw0 = 1.0f;
                            f1 = 1.0f; zOff1 = 0.0f; hw1 = 0.0f; vw1 = 1.0f;
                        } else {
                            EvalBevelProfileAndWeights(t0, cBevSize, bevDepth, p.bevelCurve, f0, zOff0, hw0, vw0);
                            EvalBevelProfileAndWeights(t1, cBevSize, bevDepth, p.bevelCurve, f1, zOff1, hw1, vw1);
                        }

                        // Smoothly interpolated profile normals across bevel rings, separate from flat caps
                        const Vec3 nF0_a = Vec3Normalize({nDir0.x * hw0, nDir0.y * hw0, vw0});
                        const Vec3 nF1_a = Vec3Normalize({nDir1.x * hw0, nDir1.y * hw0, vw0});
                        const Vec3 nF0_b = Vec3Normalize({nDir0.x * hw1, nDir0.y * hw1, vw1});
                        const Vec3 nF1_b = Vec3Normalize({nDir1.x * hw1, nDir1.y * hw1, vw1});
                        const Vec3 nB0_a = Vec3Normalize({nDir0.x * hw0, nDir0.y * hw0, -vw0});
                        const Vec3 nB1_a = Vec3Normalize({nDir1.x * hw0, nDir1.y * hw0, -vw0});
                        const Vec3 nB0_b = Vec3Normalize({nDir0.x * hw1, nDir0.y * hw1, -vw1});
                        const Vec3 nB1_b = Vec3Normalize({nDir1.x * hw1, nDir1.y * hw1, -vw1});

                        const float ax0 = p0.x + safeOff[ei].x * f0, ay0 = p0.y + safeOff[ei].y * f0;
                        const float ax1 = p1.x + safeOff[ej].x * f0, ay1 = p1.y + safeOff[ej].y * f0;
                        const float bx0 = p0.x + safeOff[ei].x * f1, by0 = p0.y + safeOff[ei].y * f1;
                        const float bx1 = p1.x + safeOff[ej].x * f1, by1 = p1.y + safeOff[ej].y * f1;

                        // Front bevel band (CCW facing outward +Z)
                        PushQuad(out.verts,
                                 makeVert(ax0, ay0, zWallF + zOff0, nF0_a),
                                 makeVert(bx0, by0, zWallF + zOff1, nF0_b),
                                 makeVert(bx1, by1, zWallF + zOff1, nF1_b),
                                 makeVert(ax1, ay1, zWallF + zOff0, nF1_a));

                        // Back bevel band (CCW facing outward -Z)
                        PushQuad(out.verts,
                                 makeVert(bx0, by0, zWallB - zOff1, nB0_b),
                                 makeVert(ax0, ay0, zWallB - zOff0, nB0_a),
                                 makeVert(ax1, ay1, zWallB - zOff0, nB1_a),
                                 makeVert(bx1, by1, zWallB - zOff1, nB1_b));
                    }
                }

                // Side wall (outermost ring at contour's safe bevel offset)
                const float wx0 = p0.x + safeOff[ei].x;
                const float wy0 = p0.y + safeOff[ei].y;
                const float wx1 = p1.x + safeOff[ej].x;
                const float wy1 = p1.y + safeOff[ej].y;
                const Vec3 sideN0{nDir0.x, nDir0.y, 0.0f};
                const Vec3 sideN1{nDir1.x, nDir1.y, 0.0f};
                PushQuad(out.verts,
                         makeVert(wx0, wy0, zWallF, sideN0),
                         makeVert(wx0, wy0, zWallB, sideN0),
                         makeVert(wx1, wy1, zWallB, sideN1),
                         makeVert(wx1, wy1, zWallF, sideN1));
            }
        }

        sub.vertexCount = static_cast<int>(out.verts.size()) - sub.firstVertex;
        if (sub.vertexCount > 0) {
            out.objects.push_back(sub);
            ++objOutIdx;
        }
    }
}

// Deterministic hash for Multi-Object / Animation Engine randomness
inline float HashObj(int idx, int salt) {
    uint32_t x = static_cast<uint32_t>(idx) * 374761393u + static_cast<uint32_t>(salt) * 668265263u;
    x = (x ^ (x >> 13u)) * 1274126177u;
    x ^= (x >> 16u);
    return static_cast<float>(x & 0x00ffffffu) / static_cast<float>(0x00ffffffu);
}

inline float HashObj(int idx, int salt, int axis) {
    return HashObj(idx * 3 + axis, salt);
}

inline float Hash3D(int ix, int iy, int iz, int seed) {
    uint32_t h = static_cast<uint32_t>(ix * 374761393 + iy * 668265263 + iz * 2147483647 + seed * 1597334677);
    h = (h ^ (h >> 13u)) * 1274126177u;
    h ^= (h >> 16u);
    return static_cast<float>(h & 0x00ffffffu) / static_cast<float>(0x00ffffffu) * 2.0f - 1.0f;
}

inline float ValueNoise3D(float x, float y, float z, int seed) {
    const int ix = static_cast<int>(std::floor(x));
    const int iy = static_cast<int>(std::floor(y));
    const int iz = static_cast<int>(std::floor(z));
    const float fx = x - static_cast<float>(ix);
    const float fy = y - static_cast<float>(iy);
    const float fz = z - static_cast<float>(iz);
    const float ux = fx * fx * (3.0f - 2.0f * fx);
    const float uy = fy * fy * (3.0f - 2.0f * fy);
    const float uz = fz * fz * (3.0f - 2.0f * fz);
    auto lerp = [](float a, float b, float t) { return a + (b - a) * t; };
    const float c000 = Hash3D(ix, iy, iz, seed);
    const float c100 = Hash3D(ix + 1, iy, iz, seed);
    const float c010 = Hash3D(ix, iy + 1, iz, seed);
    const float c110 = Hash3D(ix + 1, iy + 1, iz, seed);
    const float c001 = Hash3D(ix, iy, iz + 1, seed);
    const float c101 = Hash3D(ix + 1, iy, iz + 1, seed);
    const float c011 = Hash3D(ix, iy + 1, iz + 1, seed);
    const float c111 = Hash3D(ix + 1, iy + 1, iz + 1, seed);
    const float x00 = lerp(c000, c100, ux);
    const float x10 = lerp(c010, c110, ux);
    const float x01 = lerp(c001, c101, ux);
    const float x11 = lerp(c011, c111, ux);
    const float y0 = lerp(x00, x10, uy);
    const float y1 = lerp(x01, x11, uy);
    return lerp(y0, y1, uz);
}

struct MultiObjParams {
    bool enabled = false;
    float size = 1.0f;
    float sizeRandom = 0.0f;
    float rotXDeg = 0.0f;
    float rotYDeg = 0.0f;
    float rotZDeg = 0.0f;
    int rotOrder = 0;
    float rotRandomDeg = 0.0f;
    float displace = 0.0f;
    float displaceRandom = 0.0f;
    float scatter = 0.0f;
    float noise = 0.0f;
    float noiseEvolutionDeg = 0.0f;
    float noiseScale = 1.0f;
};

struct AnimEngineParams {
    bool enabled = false;
    int startGroup = 0;
    int finishGroup = 1;
    float animationPct = 0.0f;
    int type = 1; // 0=Uniform, 1=Directional, 2=Radial, 3=Random, 4=Shape Order
    float smoothness = 50.0f;
    float randomness = 0.0f;
    int ease = 1; // 0=Off, 1=Ease, 2=Ease-In, 3=Ease-Out
    bool disconnect = true;
    float seed = 5000.0f;
};

struct NovaMotionParams {
    int preset = 0; // 0=None, 1=Nova Cluster Unfold, 2=Cinematic Push, 3=3D Flip Unfold
    float speed = 1.0f;
    float stagger = 0.35f;
    float elapsedSec = 0.0f;
    float durationSec = 2.0f;
};

inline float EvalClampedCubicBezier01(float x1, float y1, float x2, float y2, float u) {
    const double cx1 = static_cast<double>(ClampF(x1, 0.0f, 1.0f));
    const double cy1 = static_cast<double>(ClampF(y1, 0.0f, 1.0f));
    const double cx2 = static_cast<double>(ClampF(x2, 0.0f, 1.0f));
    const double cy2 = static_cast<double>(ClampF(y2, 0.0f, 1.0f));
    const double tu = static_cast<double>(ClampF(u, 0.0f, 1.0f));
    if (tu <= 0.0) return 0.0f;
    if (tu >= 1.0) return 1.0f;
    auto bAt = [](double a, double b, double s) {
        const double c1 = 3.0 * a;
        const double c2 = 3.0 * (b - a) - c1;
        const double c3 = 1.0 - c1 - c2;
        return ((c3 * s + c2) * s + c1) * s;
    };
    auto bSlope = [](double a, double b, double s) {
        const double c1 = 3.0 * a;
        const double c2 = 3.0 * (b - a) - c1;
        const double c3 = 1.0 - c1 - c2;
        return (3.0 * c3 * s + 2.0 * c2) * s + c1;
    };
    double s = tu;
    bool found = false;
    for (int i = 0; i < 8; ++i) {
        const double miss = bAt(cx1, cx2, s) - tu;
        if (std::fabs(miss) < 1e-7) {
            found = (s >= 0.0 && s <= 1.0);
            break;
        }
        const double slope = bSlope(cx1, cx2, s);
        if (std::fabs(slope) < 1e-6) break;
        const double next = s - miss / slope;
        if (!(next >= 0.0 && next <= 1.0)) break;
        s = next;
    }
    if (!found) {
        double lo = 0.0;
        double hi = 1.0;
        for (int i = 0; i < 40; ++i) {
            s = 0.5 * (lo + hi);
            if (bAt(cx1, cx2, s) < tu) lo = s;
            else hi = s;
        }
        s = 0.5 * (lo + hi);
    }
    return ClampF(static_cast<float>(bAt(cy1, cy2, s)), 0.0f, 1.0f);
}

inline void ComputeNovaWholeTransform(
    const NovaMotionParams& motion,
    Mat4& outMat,
    float& outEnvSweepDeg) {
    outMat = Mat4Identity();
    outEnvSweepDeg = 0.0f;
    if (motion.preset <= 0) return;

    const float dur = std::max(0.4f, motion.durationSec);
    const float spd = ClampF(motion.speed, 0.1f, 4.0f);
    const float tNorm = ClampF((motion.elapsedSec * spd) / dur, 0.0f, 1.0f);
    const float pushEase = SmoothStepF(0.0f, 1.0f, ClampF(motion.elapsedSec / dur, 0.0f, 1.0f));

    // Whole-title smooth continuous zoom-in + subtle HDRI reflection glide, rock-solid level baseline
    const float wholeScale = (motion.preset == 2)
        ? (0.90f + 0.20f * pushEase)
        : (0.94f + 0.14f * pushEase);
    outEnvSweepDeg = motion.elapsedSec * (7.5f + 2.5f * spd);

    const float introWholeEase = 1.0f - std::pow(1.0f - ClampF(tNorm * 2.5f, 0.0f, 1.0f), 4.0f);
    const float introPopScale = (motion.preset == 2) ? 1.0f : (0.92f + 0.08f * introWholeEase);
    const float finalScale = wholeScale * introPopScale;

    outMat = Mat4Scale(finalScale, finalScale, finalScale);
}

inline float EvalAeEase(float t, int ease) {
    t = ClampF(t, 0.0f, 1.0f);
    switch (ease) {
        case 1: return t * t * (3.0f - 2.0f * t);
        case 2: return t * t;
        case 3: return 1.0f - std::pow(1.0f - t, 4.0f);
        default: return t;
    }
}

inline bool IsSubObjectTransformActive(
    const MultiObjParams& mo,
    const AnimEngineParams& ae,
    const NovaMotionParams& motion = NovaMotionParams{}) {
    const bool moActive = mo.enabled && (
        std::fabs(mo.size - 1.0f) > 1e-4f ||
        std::fabs(mo.sizeRandom) > 1e-4f ||
        std::fabs(mo.rotXDeg) > 1e-4f ||
        std::fabs(mo.rotYDeg) > 1e-4f ||
        std::fabs(mo.rotZDeg) > 1e-4f ||
        std::fabs(mo.rotRandomDeg) > 1e-4f ||
        std::fabs(mo.displace) > 1e-4f ||
        std::fabs(mo.displaceRandom) > 1e-4f ||
        std::fabs(mo.scatter) > 1e-4f ||
        std::fabs(mo.noise) > 1e-4f);
    const bool aeActive = ae.enabled && (std::fabs(ae.animationPct) > 1e-4f);
    const bool motionPerLetter = (motion.preset == 1 || motion.preset == 3);
    return moActive || aeActive || motionPerLetter;
}

inline Mat4 ComputeSubObjectTransform(
    const MeshSubObject& obj,
    int totalObjects,
    const MultiObjParams& mo,
    const AnimEngineParams& ae,
    float& outAlphaScale,
    Vec3 groupCenter = {0.0f, 0.0f, 0.0f},
    const NovaMotionParams& motion = NovaMotionParams{}) {
    outAlphaScale = 1.0f;
    Mat4 m = Mat4Identity();

    const int i = obj.index;
    const float nDenom = static_cast<float>(std::max(1, totalObjects - 1));
    const float normIdx = (totalObjects > 1) ? static_cast<float>(i) / nDenom : 0.5f;

    float sx = 1.0f, sy = 1.0f, sz = 1.0f;
    float tx = 0.0f, ty = 0.0f, tz = 0.0f;
    float rx = 0.0f, ry = 0.0f, rz = 0.0f;

    const bool rRotActive = (std::fabs(mo.rotRandomDeg) > 1e-4f);
    const bool moActive = mo.enabled && (
        std::fabs(mo.size - 1.0f) > 1e-4f ||
        std::fabs(mo.sizeRandom) > 1e-4f ||
        std::fabs(mo.rotXDeg) > 1e-4f ||
        std::fabs(mo.rotYDeg) > 1e-4f ||
        std::fabs(mo.rotZDeg) > 1e-4f ||
        rRotActive ||
        std::fabs(mo.displace) > 1e-4f ||
        std::fabs(mo.displaceRandom) > 1e-4f ||
        std::fabs(mo.scatter) > 1e-4f ||
        std::fabs(mo.noise) > 1e-4f);
    const bool aeActive = ae.enabled && (std::fabs(ae.animationPct) > 1e-4f);
    const bool motionPerLetter = (motion.preset == 1 || motion.preset == 3);
    if (!moActive && !aeActive && !motionPerLetter) {
        return Mat4Identity();
    }

    if (moActive) {
        const float rSize = (HashObj(i, 11) * 2.0f - 1.0f) * (mo.sizeRandom * 0.01f);
        const float s = std::max(0.01f, mo.size * (1.0f + rSize));
        sx = s; sy = s; sz = s;

        const int rotSeed = static_cast<int>(ae.seed) + 23;
        const float rRotX = rRotActive ? ClampF((HashObj(i, rotSeed, 0) * 2.0f - 1.0f) * mo.rotRandomDeg * 0.38f, -75.0f, 75.0f) : 0.0f;
        const float rRotY = rRotActive ? ClampF((HashObj(i, rotSeed, 1) * 2.0f - 1.0f) * mo.rotRandomDeg * 0.40f, -78.0f, 78.0f) : 0.0f;
        const float rRotZ = rRotActive ? ClampF((HashObj(i, rotSeed, 2) * 2.0f - 1.0f) * mo.rotRandomDeg * 0.26f, -55.0f, 55.0f) : 0.0f;
        rx = (mo.rotXDeg + rRotX) * kDegToRad;
        ry = -(mo.rotYDeg + rRotY) * kDegToRad;
        rz = -(mo.rotZDeg + rRotZ) * kDegToRad;

        const float dispRand = (std::fabs(mo.displaceRandom) > 1e-4f)
            ? (HashObj(i, 37) * 2.0f - 1.0f) * (mo.displaceRandom * 0.01f)
            : 0.0f;
        const float displaceScale = mo.displace * (1.0f + dispRand) + dispRand * 0.5f;
        tx += (obj.center.x - groupCenter.x) * displaceScale;
        ty += (obj.center.y - groupCenter.y) * displaceScale;
        tz += (obj.center.z - groupCenter.z) * displaceScale;

        if (std::fabs(mo.scatter) > 1e-4f) {
            const float sc = mo.scatter * 0.002f;
            tx += (HashObj(i, 53) * 2.0f - 1.0f) * sc;
            ty += (HashObj(i, 67) * 2.0f - 1.0f) * sc;
            tz += (HashObj(i, 79) * 2.0f - 1.0f) * sc;
        }
        if (std::fabs(mo.noise) > 1e-4f) {
            const float ev = mo.noiseEvolutionDeg * kDegToRad;
            const float ns = std::max(0.05f, mo.noiseScale);
            const float na = mo.noise * 0.002f;
            const float nx = obj.center.x * ns + ev * 0.5f;
            const float ny = obj.center.y * ns - ev * 0.35f;
            const float nz = obj.center.z * ns + ev * 0.25f;
            const int nSeed = static_cast<int>(ae.seed);
            tx += ValueNoise3D(nx, ny, nz, nSeed + 101) * na;
            ty += ValueNoise3D(nx + 17.3f, ny + 31.7f, nz + 7.1f, nSeed + 211) * na;
            tz += ValueNoise3D(nx + 43.1f, ny + 11.9f, nz + 29.3f, nSeed + 307) * na;
        }
    }

    if (aeActive && ae.startGroup != ae.finishGroup) {
        const float anim = ClampF(ae.animationPct * 0.01f, 0.0f, 1.0f);
        float order = 0.0f;
        if (ae.disconnect && totalObjects > 1) {
            const float dx = obj.center.x - groupCenter.x;
            const float dy = obj.center.y - groupCenter.y;
            const float dz = obj.center.z - groupCenter.z;
            if (ae.type == 1) {
                order = ClampF((dx - dy * 0.25f) * 0.5f + 0.5f, 0.0f, 1.0f);
            } else if (ae.type == 2) {
                order = ClampF(std::sqrt(dx * dx + dy * dy + dz * dz) * 1.25f, 0.0f, 1.0f);
            } else if (ae.type == 3) {
                order = HashObj(i, static_cast<int>(ae.seed));
            } else if (ae.type == 4) {
                order = normIdx;
            } else {
                order = 0.0f;
            }
        }
        const float jitter = (HashObj(i, static_cast<int>(ae.seed) + 7) - 0.5f) * (ae.randomness * 0.01f);
        order = ClampF(order + jitter, 0.0f, 1.0f);
        const float win = ClampF(ae.smoothness * 0.01f, 0.05f, 1.0f);
        const float tRaw = (anim - order * (1.0f - win)) / win;
        const float t = EvalAeEase(tRaw, ae.ease);
        const float scaleAe = std::max(0.0f, 1.0f - t);
        sx *= scaleAe;
        sy *= scaleAe;
        sz *= scaleAe;
        outAlphaScale = scaleAe;
        tz -= t * 0.45f;
    }

    // Nova compact-cluster exponential settle: strictly locks per-letter offsets & rotations to 0 once rawP >= 1.0
    if (motionPerLetter) {
        const float spd = ClampF(motion.speed, 0.1f, 4.0f);
        const float introDur = ClampF(0.52f / spd, 0.18f, std::min(0.56f, std::max(0.22f, motion.durationSec * 0.36f)));
        const float staggerSpan = ClampF(motion.stagger * 0.40f, 0.0f, 0.40f);
        const float delay = (totalObjects > 1) ? (normIdx * staggerSpan * introDur) : 0.0f;
        const float letterDur = std::max(0.08f, introDur * (1.0f - staggerSpan));
        const float rawP = ClampF((motion.elapsedSec - delay) / letterDur, 0.0f, 1.0f);
        if (rawP < 1.0f) {
            const float settle = 1.0f - std::pow(1.0f - rawP, 4.0f);
            const float rem = 1.0f - settle;
            const float sIntro = 0.52f + 0.48f * settle;
            sx *= sIntro;
            sy *= sIntro;
            sz *= sIntro;
            outAlphaScale *= ClampF(rawP * 6.0f, 0.0f, 1.0f);

            const float dx = obj.center.x - groupCenter.x;
            const float dy = obj.center.y - groupCenter.y;
            tx += -dx * 0.40f * rem;
            ty += -dy * 0.22f * rem;
            tz += (-0.16f + (HashObj(i, 31) * 2.0f - 1.0f) * 0.10f) * rem;

            if (motion.preset == 1) {
                const float sgnX = (HashObj(i, 13) >= 0.5f) ? 1.0f : -1.0f;
                const float sgnY = (HashObj(i, 19) >= 0.5f) ? 1.0f : -1.0f;
                const float sgnZ = (HashObj(i, 29) >= 0.5f) ? 1.0f : -1.0f;
                rx += sgnX * (12.0f + 10.0f * HashObj(i, 17)) * rem * kDegToRad;
                ry += -sgnY * (16.0f + 12.0f * HashObj(i, 23)) * rem * kDegToRad;
                rz += -sgnZ * (8.0f + 6.0f * HashObj(i, 37)) * rem * kDegToRad;
            } else {
                const float sgnY = (i % 2 == 0) ? 1.0f : -1.0f;
                rx += 24.0f * rem * kDegToRad;
                ry += -sgnY * 28.0f * rem * kDegToRad;
                rz += -(HashObj(i, 41) * 2.0f - 1.0f) * 12.0f * rem * kDegToRad;
            }
        }
    }

    m = Mat4Mul(m, Mat4Translate(obj.center.x + tx, obj.center.y + ty, obj.center.z + tz));
    m = Mat4Mul(m, Mat4Euler(rx, ry, rz, mo.rotOrder));
    m = Mat4Mul(m, Mat4Scale(sx, sy, sz));
    m = Mat4Mul(m, Mat4Translate(-obj.center.x, -obj.center.y, -obj.center.z));
    return m;
}

struct DeformParams {
    bool enabled = false;
    bool twistEnabled = false;
    float twistXDeg = 0.0f;
    float twistYDeg = 0.0f;
    float twistZDeg = 0.0f;
    bool bendEnabled = false;
    int bendAxis = 0;
    float bendAngleDeg = 0.0f;
    float bendDirectionDeg = 0.0f;
    bool bendCenter = false;
    bool taperEnabled = false;
    float taperAmount = 0.0f;
    float taperCurve = 0.0f;
    bool taperSymmetrical = false;
    bool noiseEnabled = false;
    int noiseMethod = 0;
    float noiseIntensity = 0.0f;
    float noiseScale = 100.0f;
    float noiseEvolutionDeg = 0.0f;
};

inline bool DeformHasEffect(const DeformParams& d) {
    if (!d.enabled) return false;
    const bool hasTwist = d.twistEnabled &&
        (std::fabs(d.twistXDeg) > 1e-3f || std::fabs(d.twistYDeg) > 1e-3f || std::fabs(d.twistZDeg) > 1e-3f);
    const bool hasBend = d.bendEnabled && std::fabs(d.bendAngleDeg) > 1e-3f;
    const bool hasTaper = d.taperEnabled && std::fabs(d.taperAmount) > 1e-3f;
    const bool hasNoise = d.noiseEnabled && std::fabs(d.noiseIntensity) > 1e-3f;
    return hasTwist || hasBend || hasTaper || hasNoise;
}

// Lightweight CPU fallback when Transform Feedback is unavailable
inline void DeformMeshCpu(const std::vector<Vertex>& src, const DeformParams& d, float halfW, float halfH, std::vector<Vertex>& dst) {
    dst = src;
    if (!DeformHasEffect(d)) return;
    const float invW = 1.0f / std::max(0.01f, halfW);
    const float invH = 1.0f / std::max(0.01f, halfH);
    for (Vertex& v : dst) {
        if (d.taperEnabled && std::fabs(d.taperAmount) > 1e-3f) {
            float t = ClampF(v.py * invH * 0.5f + 0.5f, 0.0f, 1.0f);
            if (d.taperSymmetrical) t = std::fabs(t * 2.0f - 1.0f);
            const float expC = std::pow(2.0f, -d.taperCurve * 0.5f);
            const float s = std::max(0.05f, 1.0f + d.taperAmount * 0.25f * std::pow(t, expC));
            v.px *= s;
            v.pz *= s;
        }
        if (d.twistEnabled) {
            const float ax = v.px * invW * d.twistXDeg * kDegToRad * 0.5f;
            const float ay = v.py * invH * d.twistYDeg * kDegToRad * 0.5f;
            if (std::fabs(ay) > 1e-5f) {
                const float c = std::cos(ay), s = std::sin(ay);
                const float nx = v.px * c - v.pz * s;
                const float nz = v.px * s + v.pz * c;
                v.px = nx; v.pz = nz;
                const float nnx = v.nx * c - v.nz * s;
                const float nnz = v.nx * s + v.nz * c;
                v.nx = nnx; v.nz = nnz;
            }
            if (std::fabs(ax) > 1e-5f) {
                const float c = std::cos(ax), s = std::sin(ax);
                const float ny = v.py * c - v.pz * s;
                const float nz = v.py * s + v.pz * c;
                v.py = ny; v.pz = nz;
                const float nny = v.ny * c - v.nz * s;
                const float nnz = v.ny * s + v.nz * c;
                v.ny = nny; v.nz = nnz;
            }
        }
        if (d.bendEnabled && std::fabs(d.bendAngleDeg) > 1e-3f) {
            const float ang = d.bendAngleDeg * kDegToRad;
            const float coord = (d.bendAxis == 1) ? (v.py * invH) : (v.px * invW);
            const float t = d.bendCenter ? coord : (coord + 1.0f) * 0.5f;
            const float theta = t * ang;
            const float c = std::cos(theta), s = std::sin(theta);
            v.pz += (1.0f - c) * 0.45f * (ang >= 0.0f ? 1.0f : -1.0f);
            if (d.bendAxis == 1) v.py *= (std::fabs(ang) > 0.01f ? s / ang + 0.5f : 1.0f);
        }
        if (d.noiseEnabled && std::fabs(d.noiseIntensity) > 1e-3f) {
            const float sc = std::max(0.01f, d.noiseScale * 0.02f);
            const float ev = d.noiseEvolutionDeg * kDegToRad;
            const float disp = std::sin(v.px * sc * 3.0f + ev) * std::cos(v.py * sc * 2.7f - ev * 0.6f) * (d.noiseIntensity * 0.001f);
            v.px += v.snx * disp;
            v.py += v.sny * disp;
            v.pz += v.snz * disp;
        }
    }
}

inline void ComputeShadowMatrices(const Vec3& lightDir, float boundRadius, Mat4& outView, Mat4& outProj, Mat4& outShadowMatrix, const Vec3& targetCenter = {0.0f, 0.0f, 0.0f}) {
    const Vec3 d = Vec3Normalize(lightDir, {-0.4f, 0.6f, 0.7f});
    const float r = std::max(0.5f, boundRadius);
    const Vec3 eye = Vec3Add(targetCenter, Vec3Scale(d, r * 3.0f));
    const Vec3 up = std::fabs(d.y) > 0.9f ? Vec3{0.0f, 0.0f, 1.0f} : Vec3{0.0f, 1.0f, 0.0f};
    outView = Mat4LookAt(eye, targetCenter, up);
    outProj = Mat4Ortho(-r * 1.4f, r * 1.4f, -r * 1.4f, r * 1.4f, 0.1f, r * 6.0f);
    Mat4 bias = Mat4Identity();
    bias.m[0] = 0.5f;  bias.m[5] = 0.5f;  bias.m[10] = 0.5f;
    bias.m[12] = 0.5f; bias.m[13] = 0.5f; bias.m[14] = 0.5f;
    outShadowMatrix = Mat4Mul(bias, Mat4Mul(outProj, outView));
}

}  // namespace element3d
}  // namespace nova_fx
