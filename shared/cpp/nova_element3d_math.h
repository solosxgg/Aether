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

constexpr int kIblCubeSize = 64;     // mips 0..6 (64..1) matches fisico.frag lod=roughness*6.0
constexpr int kIblMipLevels = 7;
constexpr int kIblSamples = 32;      // hammersley/GGX samples per roughness layer
constexpr int kShadowMapSize = 512;

inline float ClampF(float v, float lo, float hi) {
    return std::max(lo, std::min(hi, v));
}

inline int ClampI(int v, int lo, int hi) {
    return std::max(lo, std::min(hi, v));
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
static_assert(offsetof(UboShaderState, frameBufferSize) == 48, "ShaderState.frameBufferSize");
static_assert(offsetof(UboShaderState, objectId) == 56, "ShaderState.objectId");
static_assert(offsetof(UboShaderState, modelUvOffset) == 64, "ShaderState.modelUvOffset");
static_assert(offsetof(UboShaderState, modelColor) == 80, "ShaderState.modelColor");
static_assert(offsetof(UboShaderState, modelMatrix) == 96, "ShaderState.modelMatrix");
static_assert(offsetof(UboShaderState, baseModelMatrix) == 160, "ShaderState.baseModelMatrix");
static_assert(offsetof(UboShaderState, normalMatrix) == 224, "ShaderState.normalMatrix");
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
    float flipNormal = 0.0f;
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
static_assert(offsetof(UboMaterialProperties, diffuseChannel) == 336, "MaterialProperties.diffuseChannel");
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
    float penumbraDepth = 0.0f;
    float softSamples = 4.0f;
    float softRadius = 1.0f;
    float jitter = 0.0f;
    float reflectionInfluence = 0.0f;
    float gamma = 1.0f;
    float bias = 0.002f;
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
static_assert(offsetof(UboRenderProperties, environmentChannel) == 416, "RenderProperties.environmentChannel");
static_assert(offsetof(UboRenderProperties, environmentMatrix) == 480, "RenderProperties.environmentMatrix");
static_assert(offsetof(UboRenderProperties, environmentTint) == 544, "RenderProperties.environmentTint");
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
            const float up = ClampF(dirY * 0.5f + 0.5f, 0.0f, 1.0f);

            float r = 0.25f;
            float g = 0.26f;
            float b = 0.28f;
            if (p == 0) { // Studio Softbox
                const float band = std::exp(-std::pow((dirY - 0.55f) * 5.0f, 2.0f));
                const float box1 = std::exp(-((dirX - 0.6f) * (dirX - 0.6f) + (dirY - 0.4f) * (dirY - 0.4f)) * 10.0f);
                const float box2 = std::exp(-((dirX + 0.7f) * (dirX + 0.7f) + (dirY - 0.2f) * (dirY - 0.2f)) * 12.0f);
                const float base = 0.14f + 0.22f * up;
                r = base + band * 0.85f + box1 * 2.2f + box2 * 1.1f;
                g = base + band * 0.88f + box1 * 2.15f + box2 * 1.25f;
                b = base + band * 0.95f + box1 * 2.05f + box2 * 1.55f;
            } else if (p == 1) { // Chrome Horizon
                const float horizon = std::exp(-std::fabs(dirY) * 18.0f);
                const float sky = ClampF(dirY, 0.0f, 1.0f);
                const float ground = ClampF(-dirY, 0.0f, 1.0f);
                r = 0.08f + sky * 0.55f + ground * 0.12f + horizon * 2.6f;
                g = 0.10f + sky * 0.65f + ground * 0.11f + horizon * 2.6f;
                b = 0.14f + sky * 0.85f + ground * 0.10f + horizon * 2.7f;
            } else if (p == 2) { // Cyber Neon
                const float leftNeon = std::exp(-std::pow(dirX + 0.65f, 2.0f) * 8.0f) * (0.4f + 0.6f * std::fabs(dirZ));
                const float rightNeon = std::exp(-std::pow(dirX - 0.65f, 2.0f) * 8.0f) * (0.4f + 0.6f * std::fabs(dirZ));
                r = 0.06f + rightNeon * 2.4f + leftNeon * 0.15f;
                g = 0.08f + leftNeon * 1.9f + rightNeon * 0.22f;
                b = 0.16f + leftNeon * 2.5f + rightNeon * 1.85f;
            } else if (p == 3) { // Warm Sunset
                const float horizon = std::exp(-std::fabs(dirY - 0.05f) * 7.5f);
                const float sun = std::pow(ClampF(dirX * 0.5f + dirZ * 0.7f + dirY * 0.35f, 0.0f, 1.0f), 18.0f);
                r = 0.16f + 0.40f * up + horizon * 1.45f + sun * 3.0f;
                g = 0.11f + 0.25f * up + horizon * 0.72f + sun * 1.8f;
                b = 0.14f + 0.45f * up + horizon * 0.35f + sun * 0.9f;
            } else { // Clean Blue
                const float key = std::pow(ClampF(-dirX * 0.4f + dirY * 0.7f + dirZ * 0.55f, 0.0f, 1.0f), 8.0f);
                r = 0.18f + 0.35f * up + key * 1.5f;
                g = 0.28f + 0.48f * up + key * 1.7f;
                b = 0.45f + 0.65f * up + key * 2.1f;
            }
            const size_t idx = (static_cast<size_t>(y) * static_cast<size_t>(sw) +
                                static_cast<size_t>(x)) * 4u;
            outRgba32f[idx + 0u] = r;
            outRgba32f[idx + 1u] = g;
            outRgba32f[idx + 2u] = b;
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
    const float zFront = halfDepth + std::max(0.0f, safeBevD);
    const float zBack = -halfDepth - std::max(0.0f, safeBevD);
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
    const int rings = std::max(1, ClampI(bevSegs, 0, 8));
    auto evalBevelProfile = [&](float t, float& outExpand, float& outZ) {
        const float expAmt = (bevCurve >= 0.0f)
            ? std::pow(t, 1.0f / (1.0f + bevCurve * 1.5f))
            : std::pow(t, 1.0f - bevCurve * 1.5f);
        outExpand = safeBev * expAmt;
        outZ = safeBevD * (1.0f - t);
    };

    auto pushPerimeterBand = [&](float insetA, float zA, float insetB, float zB, float zSign) {
        const float ax0 = x0 - insetA;
        const float ax1 = x1 + insetA;
        const float ay0 = y0 - insetA;
        const float ay1 = y1 + insetA;
        const float bx0 = x0 - insetB;
        const float bx1 = x1 + insetB;
        const float by0 = y0 - insetB;
        const float by1 = y1 + insetB;

        const float nz = (zA != zB) ? (zSign * 0.55f) : 0.0f;
        // Top
        PushQuad(verts,
                 mkV(ax0, ay1, zA, u0, v1, {0.0f, 1.0f, nz}),
                 mkV(bx0, by1, zB, u0, v1, {0.0f, 1.0f, nz}),
                 mkV(bx1, by1, zB, u1, v1, {0.0f, 1.0f, nz}),
                 mkV(ax1, ay1, zA, u1, v1, {0.0f, 1.0f, nz}));
        // Bottom
        PushQuad(verts,
                 mkV(ax1, ay0, zA, u1, v0, {0.0f, -1.0f, nz}),
                 mkV(bx1, by0, zB, u1, v0, {0.0f, -1.0f, nz}),
                 mkV(bx0, by0, zB, u0, v0, {0.0f, -1.0f, nz}),
                 mkV(ax0, ay0, zA, u0, v0, {0.0f, -1.0f, nz}));
        // Right
        PushQuad(verts,
                 mkV(ax1, ay1, zA, u1, v1, {1.0f, 0.0f, nz}),
                 mkV(bx1, by1, zB, u1, v1, {1.0f, 0.0f, nz}),
                 mkV(bx1, by0, zB, u1, v0, {1.0f, 0.0f, nz}),
                 mkV(ax1, ay0, zA, u1, v0, {1.0f, 0.0f, nz}));
        // Left
        PushQuad(verts,
                 mkV(ax0, ay0, zA, u0, v0, {-1.0f, 0.0f, nz}),
                 mkV(bx0, by0, zB, u0, v0, {-1.0f, 0.0f, nz}),
                 mkV(bx0, by1, zB, u0, v1, {-1.0f, 0.0f, nz}),
                 mkV(ax0, ay1, zA, u0, v1, {-1.0f, 0.0f, nz}));
    };

    float outerExpand = safeBev;
    if (safeBev > 1e-4f || std::fabs(safeBevD) > 1e-4f) {
        for (int r = 0; r < rings; ++r) {
            const float t0 = static_cast<float>(r) / static_cast<float>(rings);
            const float t1 = static_cast<float>(r + 1) / static_cast<float>(rings);
            float e0 = 0.0f, z0Off = 0.0f, e1 = 0.0f, z1Off = 0.0f;
            evalBevelProfile(t0, e0, z0Off);
            evalBevelProfile(t1, e1, z1Off);
            pushPerimeterBand(e0, zWallF + z0Off, e1, zWallF + z1Off, 1.0f);
            pushPerimeterBand(e1, zWallB - z1Off, e0, zWallB - z0Off, -1.0f);
        }
    } else {
        outerExpand = 0.0f;
    }

    // Extruded outer side walls
    pushPerimeterBand(outerExpand, zWallF, outerExpand, zWallB, 0.0f);
}

inline void BuildExtrudedSlabMesh(const MeshParams& p, MeshData& out) {
    out.verts.clear();
    out.objects.clear();

    const float aspect = ClampF(p.aspect, 0.1f, 10.0f);
    const float expandPad = ClampF(p.expand * 0.008f, -0.15f, 0.35f);
    const float halfH = std::max(0.25f, 0.9f + expandPad);
    const float halfW = std::max(0.25f, halfH * aspect);
    const float halfD = ClampF(p.extrude * 0.04f, 0.004f, 0.8f);
    const float bevSize = ClampF(p.bevelSize * 0.015f, 0.0f, 0.12f);
    const float bevDepth = ClampF(p.bevelDepth * 0.018f, -halfD * 0.6f, 0.18f);
    const int nObj = p.multiObject ? ClampI(p.objectCount, 1, 12) : 1;

    out.halfW = halfW;
    out.halfH = halfH;
    out.halfD = halfD;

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

// Deterministic hash for Multi-Object / Animation Engine randomness
inline float HashObj(int idx, int salt) {
    uint32_t x = static_cast<uint32_t>(idx * 374761393 + salt * 668265263);
    x = (x ^ (x >> 13u)) * 1274126177u;
    x ^= (x >> 16u);
    return static_cast<float>(x & 0x00ffffffu) / static_cast<float>(0x00ffffffu);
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
    float animationPct = 0.0f;
    int type = 1; // 0=Uniform, 1=Directional, 2=Radial, 3=Random, 4=Shape Order
    float smoothness = 50.0f;
    float randomness = 0.0f;
    int ease = 1; // 0=Off, 1=Ease, 2=Ease-In, 3=Ease-Out
    bool disconnect = true;
    float seed = 5000.0f;
};

inline float EvalAeEase(float t, int ease) {
    t = ClampF(t, 0.0f, 1.0f);
    switch (ease) {
        case 1: return t * t * (3.0f - 2.0f * t);
        case 2: return t * t;
        case 3: return 1.0f - (1.0f - t) * (1.0f - t);
        default: return t;
    }
}

inline Mat4 ComputeSubObjectTransform(
    const MeshSubObject& obj,
    int totalObjects,
    const MultiObjParams& mo,
    const AnimEngineParams& ae,
    float& outAlphaScale) {
    outAlphaScale = 1.0f;
    Mat4 m = Mat4Identity();

    const int i = obj.index;
    const float nDenom = static_cast<float>(std::max(1, totalObjects - 1));
    const float normIdx = (totalObjects > 1) ? static_cast<float>(i) / nDenom : 0.5f;

    float sx = 1.0f, sy = 1.0f, sz = 1.0f;
    float tx = 0.0f, ty = 0.0f, tz = 0.0f;
    float rx = 0.0f, ry = 0.0f, rz = 0.0f;

    if (mo.enabled) {
        const float rSize = (HashObj(i, 11) * 2.0f - 1.0f) * (mo.sizeRandom * 0.01f);
        const float s = std::max(0.01f, mo.size * (1.0f + rSize));
        sx = s; sy = s; sz = s;

        const float rRot = (HashObj(i, 23) * 2.0f - 1.0f) * mo.rotRandomDeg;
        rx = (mo.rotXDeg + rRot * 0.6f) * kDegToRad;
        ry = (mo.rotYDeg + rRot) * kDegToRad;
        rz = (mo.rotZDeg + rRot * 0.4f) * kDegToRad;

        const float dispRand = 1.0f + (HashObj(i, 37) * 2.0f - 1.0f) * (mo.displaceRandom * 0.01f);
        const float dispAmt = mo.displace * dispRand * 0.02f;
        tx += obj.center.x * dispAmt;
        ty += obj.center.y * dispAmt;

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
            tx += std::sin(obj.center.x * ns * 2.1f + ev) * na;
            ty += std::cos(obj.center.x * ns * 1.7f + ev * 1.1f) * na;
            tz += std::sin(obj.center.x * ns * 1.3f - ev * 0.8f) * na;
        }
    }

    if (ae.enabled) {
        const float anim = ClampF(ae.animationPct * 0.01f, 0.0f, 1.0f);
        float order = 0.0f;
        if (ae.disconnect && totalObjects > 1) {
            if (ae.type == 1) order = normIdx;
            else if (ae.type == 2) order = std::fabs(normIdx - 0.5f) * 2.0f;
            else if (ae.type == 3) order = HashObj(i, static_cast<int>(ae.seed));
            else if (ae.type == 4) order = 1.0f - normIdx;
            else order = 0.0f;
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
        ry += t * 0.65f;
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

inline void ComputeShadowMatrices(const Vec3& lightDir, float boundRadius, Mat4& outView, Mat4& outProj, Mat4& outShadowMatrix) {
    const Vec3 d = Vec3Normalize(lightDir, {-0.4f, 0.6f, 0.7f});
    const float r = std::max(0.5f, boundRadius);
    const Vec3 eye = Vec3Scale(d, r * 3.0f);
    const Vec3 up = std::fabs(d.y) > 0.9f ? Vec3{0.0f, 0.0f, 1.0f} : Vec3{0.0f, 1.0f, 0.0f};
    outView = Mat4LookAt(eye, {0.0f, 0.0f, 0.0f}, up);
    outProj = Mat4Ortho(-r * 1.4f, r * 1.4f, -r * 1.4f, r * 1.4f, 0.1f, r * 6.0f);
    Mat4 bias = Mat4Identity();
    bias.m[0] = 0.5f;  bias.m[5] = 0.5f;  bias.m[10] = 0.5f;
    bias.m[12] = 0.5f; bias.m[13] = 0.5f; bias.m[14] = 0.5f;
    outShadowMatrix = Mat4Mul(bias, Mat4Mul(outProj, outView));
}

}  // namespace element3d
}  // namespace nova_fx
