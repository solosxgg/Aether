#include "element3d.h"
#include "gl_xml_fx.h"
#include "scene.h"
#include "text.h"

#include "include/gpu/ganesh/GrDirectContext.h"
#include "include/gpu/ganesh/GrTypes.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#ifdef __ANDROID__
#include <EGL/egl.h>
#include <GLES3/gl3.h>
#include <android/log.h>

#define E3D_LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "AMElement3D", __VA_ARGS__)
#endif

namespace am {

#ifdef __ANDROID__
namespace {

static_assert(sizeof(GLuint) == sizeof(uint32_t), "GLuint must be 32-bit");

constexpr float kPi = 3.14159265358979323846f;
constexpr float kTwoPi = 6.28318530717958647692f;
constexpr float kDegToRad = kPi / 180.0f;

constexpr int kIblCubeSize = 64;     // mips 0..6 (64..1) matches fisico.frag lod=roughness*6.0
constexpr int kIblMipLevels = 7;
constexpr int kIblSamples = 32;
constexpr int kShadowMapSize = 512;
constexpr size_t kMaxMeshCacheEntries = 24;
constexpr size_t kMaxDeformVerts = 65536;

float ClampF(float v, float lo, float hi) {
    return std::max(lo, std::min(hi, v));
}

int ClampI(int v, int lo, int hi) {
    return std::max(lo, std::min(hi, v));
}

// ---------- Vector & Matrix Math (column-major OpenGL / GLSL) ----------

struct Vec2 {
    float x = 0.0f;
    float y = 0.0f;
    Vec2 operator+(const Vec2& o) const { return {x + o.x, y + o.y}; }
    Vec2 operator-(const Vec2& o) const { return {x - o.x, y - o.y}; }
    Vec2 operator*(float s) const { return {x * s, y * s}; }
};

struct Vec3 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    Vec3 operator+(const Vec3& o) const { return {x + o.x, y + o.y, z + o.z}; }
    Vec3 operator-(const Vec3& o) const { return {x - o.x, y - o.y, z - o.z}; }
    Vec3 operator*(float s) const { return {x * s, y * s, z * s}; }
};

float Dot2(Vec2 a, Vec2 b) { return a.x * b.x + a.y * b.y; }
float Cross2(Vec2 a, Vec2 b) { return a.x * b.y - a.y * b.x; }
float Len2Sq(Vec2 a) { return Dot2(a, a); }

Vec2 Norm2(Vec2 a) {
    const float l = std::sqrt(Len2Sq(a));
    return l > 1e-8f ? a * (1.0f / l) : Vec2{0.0f, 0.0f};
}

float Dot3(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

Vec3 Cross3(Vec3 a, Vec3 b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

Vec3 Norm3(Vec3 a, Vec3 fallback = {0.0f, 0.0f, 1.0f}) {
    const float l = std::sqrt(Dot3(a, a));
    return l > 1e-6f ? a * (1.0f / l) : fallback;
}

struct Mat4 {
    float m[16] = {
        1.0f, 0.0f, 0.0f, 0.0f,
        0.0f, 1.0f, 0.0f, 0.0f,
        0.0f, 0.0f, 1.0f, 0.0f,
        0.0f, 0.0f, 0.0f, 1.0f
    };

    static Mat4 Identity() { return Mat4{}; }

    static Mat4 Translate(Vec3 t) {
        Mat4 r;
        r.m[12] = t.x;
        r.m[13] = t.y;
        r.m[14] = t.z;
        return r;
    }

    static Mat4 Scale(float s) {
        Mat4 r;
        r.m[0] = s;
        r.m[5] = s;
        r.m[10] = s;
        return r;
    }

    static Mat4 RotX(float rad) {
        Mat4 r;
        const float c = std::cos(rad), s = std::sin(rad);
        r.m[5] = c; r.m[6] = s;
        r.m[9] = -s; r.m[10] = c;
        return r;
    }

    static Mat4 RotY(float rad) {
        Mat4 r;
        const float c = std::cos(rad), s = std::sin(rad);
        r.m[0] = c; r.m[2] = -s;
        r.m[8] = s; r.m[10] = c;
        return r;
    }

    static Mat4 RotZ(float rad) {
        Mat4 r;
        const float c = std::cos(rad), s = std::sin(rad);
        r.m[0] = c; r.m[1] = s;
        r.m[4] = -s; r.m[5] = c;
        return r;
    }

    static Mat4 Perspective(float fovYDeg, float aspect, float nearZ, float farZ) {
        Mat4 r;
        std::memset(r.m, 0, sizeof(r.m));
        const float safeAspect = std::max(0.01f, aspect);
        const float safeNear = std::max(0.001f, nearZ);
        const float safeFar = std::max(safeNear + 0.1f, farZ);
        const float f = 1.0f / std::tan(fovYDeg * 0.5f * kDegToRad);
        const float depth = safeFar - safeNear;
        r.m[0] = f / safeAspect;
        r.m[5] = f;
        r.m[10] = -(safeFar + safeNear) / depth;
        r.m[11] = -1.0f;
        r.m[14] = -(2.0f * safeFar * safeNear) / depth;
        r.m[15] = 0.0f;
        return r;
    }

    static Mat4 Ortho(float left, float right, float bottom, float top, float nearZ, float farZ) {
        Mat4 r;
        std::memset(r.m, 0, sizeof(r.m));
        const float rl = (right - left == 0.0f) ? 1.0f : (right - left);
        const float tb = (top - bottom == 0.0f) ? 1.0f : (top - bottom);
        const float fn = (farZ - nearZ == 0.0f) ? 1.0f : (farZ - nearZ);
        r.m[0] = 2.0f / rl;
        r.m[5] = 2.0f / tb;
        r.m[10] = -2.0f / fn;
        r.m[12] = -(right + left) / rl;
        r.m[13] = -(top + bottom) / tb;
        r.m[14] = -(farZ + nearZ) / fn;
        r.m[15] = 1.0f;
        return r;
    }

    static Mat4 LookAt(Vec3 eye, Vec3 center, Vec3 up) {
        const Vec3 f = Norm3(center - eye, {0.0f, 0.0f, -1.0f});
        const Vec3 s = Norm3(Cross3(f, up), {1.0f, 0.0f, 0.0f});
        const Vec3 u = Cross3(s, f);
        Mat4 r;
        r.m[0] = s.x;  r.m[4] = s.y;  r.m[8]  = s.z;
        r.m[1] = u.x;  r.m[5] = u.y;  r.m[9]  = u.z;
        r.m[2] = -f.x; r.m[6] = -f.y; r.m[10] = -f.z;
        r.m[12] = -Dot3(s, eye);
        r.m[13] = -Dot3(u, eye);
        r.m[14] = Dot3(f, eye);
        return r;
    }

    Mat4 operator*(const Mat4& b) const {
        Mat4 r;
        for (int col = 0; col < 4; ++col) {
            for (int row = 0; row < 4; ++row) {
                float acc = 0.0f;
                for (int k = 0; k < 4; ++k) {
                    acc += m[k * 4 + row] * b.m[col * 4 + k];
                }
                r.m[col * 4 + row] = acc;
            }
        }
        return r;
    }

    Vec3 TransformPoint(Vec3 p) const {
        return {
            m[0] * p.x + m[4] * p.y + m[8] * p.z + m[12],
            m[1] * p.x + m[5] * p.y + m[9] * p.z + m[13],
            m[2] * p.x + m[6] * p.y + m[10] * p.z + m[14]
        };
    }

    Vec3 TransformDir(Vec3 d) const {
        return {
            m[0] * d.x + m[4] * d.y + m[8] * d.z,
            m[1] * d.x + m[5] * d.y + m[9] * d.z,
            m[2] * d.x + m[6] * d.y + m[10] * d.z
        };
    }
};

Mat4 EulerMat4(float rxDeg, float ryDeg, float rzDeg, int order) {
    const Mat4 rx = Mat4::RotX(rxDeg * kDegToRad);
    const Mat4 ry = Mat4::RotY(ryDeg * kDegToRad);
    const Mat4 rz = Mat4::RotZ(rzDeg * kDegToRad);
    switch (ClampI(order, 0, 5)) {
        case 1: return ry * rz * rx; // XZY
        case 2: return rz * rx * ry; // YXZ
        case 3: return rx * rz * ry; // YZX
        case 4: return ry * rx * rz; // ZXY
        case 5: return rx * ry * rz; // ZYX
        default: return rz * ry * rx; // XYZ
    }
}

Mat4 Mat4Inverse(const Mat4& src) {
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
        return Mat4::Identity();
    }
    const float invDet = 1.0f / det;
    Mat4 r;
    for (int i = 0; i < 16; ++i) r.m[i] = inv[i] * invDet;
    return r;
}

Mat4 Mat4NormalMatrix(const Mat4& model) {
    const Mat4 inv = Mat4Inverse(model);
    Mat4 r = Mat4::Identity();
    r.m[0] = inv.m[0]; r.m[4] = inv.m[1]; r.m[8]  = inv.m[2];
    r.m[1] = inv.m[4]; r.m[5] = inv.m[5]; r.m[9]  = inv.m[6];
    r.m[2] = inv.m[8]; r.m[6] = inv.m[9]; r.m[10] = inv.m[10];
    return r;
}

uint32_t HashU32(uint32_t x) {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}

float Rand01(uint32_t seed, uint32_t glyphIdx, uint32_t channel) {
    const uint32_t h = HashU32(seed ^ HashU32(glyphIdx * 1664525u + channel * 1013904223u + 1u));
    return static_cast<float>(h & 0x00FFFFFFu) * (1.0f / 16777216.0f);
}

float RandSigned(uint32_t seed, uint32_t glyphIdx, uint32_t channel) {
    return Rand01(seed, glyphIdx, channel) * 2.0f - 1.0f;
}

Vec3 EvalSmoothNoise3D(Vec3 p, float phaseRad) {
    const float nx = std::sin(p.x * 1.7f + phaseRad) * std::cos(p.y * 1.3f - phaseRad * 0.7f) +
                     0.5f * std::sin(p.z * 2.3f + p.x * 0.9f + phaseRad * 1.3f);
    const float ny = std::cos(p.y * 1.9f - phaseRad * 0.9f) * std::sin(p.z * 1.5f + phaseRad * 0.5f) +
                     0.5f * std::cos(p.x * 2.1f - p.y * 1.1f + phaseRad * 1.1f);
    const float nz = std::sin(p.z * 1.6f + phaseRad * 1.1f) * std::cos(p.x * 1.4f + phaseRad * 0.8f) +
                     0.5f * std::sin(p.y * 2.5f + p.z * 0.8f - phaseRad * 0.6f);
    return {nx * 0.6667f, ny * 0.6667f, nz * 0.6667f};
}

// ---------- Exact std140 UBO Layouts Matching fisico.frag / standard.frag ----------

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

void InitDefaultChannel(UboChannel& c, float amount = 0.0f) {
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

// ---------- Asset Parsers (luzes.bin, padrao.ems, padroes.txt) ----------

uint16_t ReadLeU16(const uint8_t* p) {
    return static_cast<uint16_t>(
        static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8u));
}

uint32_t ReadLeU32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8u) |
           (static_cast<uint32_t>(p[2]) << 16u) |
           (static_cast<uint32_t>(p[3]) << 24u);
}

float ReadLeF32(const uint8_t* p) {
    const uint32_t bits = ReadLeU32(p);
    float f = 0.0f;
    std::memcpy(&f, &bits, sizeof(float));
    return f;
}

struct LightEntry {
    int32_t type = 0; // 0=ambient, 1=directional, 2=point, 3=spot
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

bool ParseLuzesBin(const uint8_t* data, size_t size, std::vector<LightPreset>& out) {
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
    float extrude = 1.0f;
};

struct EmsMaterial {
    bool valid = false;
    float stdDiffuse[4]{1.0f, 1.0f, 1.0f, 1.0f};
    bool hasStdDiffuse = false;
    float stdSpecular = 1.0f;
    bool hasStdSpecular = false;
    float stdShininess = 0.5f;
    bool hasStdShininess = false;
    float illumination = 0.0f;
    bool hasIllumination = false;
    float stdReflect[4]{1.0f, 1.0f, 1.0f, 1.0f};
    bool hasStdReflect = false;

    bool physActive = false;
    float physDiffuse[4]{1.0f, 1.0f, 1.0f, 1.0f};
    bool hasPhysDiffuse = false;
    float physSpec[4]{1.0f, 1.0f, 1.0f, 1.0f};
    bool hasPhysSpec = false;
    float physRoughness = 0.25f;
    bool hasPhysRoughness = false;
    float physReflectivity = 0.5f;
    bool hasPhysReflectivity = false;
    float physMetallic = 0.0f;
    bool hasPhysMetallic = false;
    float physTint[4]{1.0f, 1.0f, 1.0f, 1.0f};
    bool hasPhysTint = false;
};

struct EmsBevelCopy {
    int layerIndex = 0;
    bool present = false;
    bool enabled = true;
    bool enabledSet = false;
    float extrude = 1.0f;
    bool hasExtrude = false;
    float expand = 0.0f;
    bool hasExpand = false;
    float zOffset = 0.0f;
    bool hasZOffset = false;
    float bevelSize = 0.5f;
    bool hasBevelSize = false;
    float bevelDepth = 1.0f;
    bool hasBevelDepth = false;
    float bevelCurve = 1.0f;
    bool hasBevelCurve = false;
    float bevelSegments = 3.0f;
    bool hasBevelSegments = false;
    bool backBevel = false;
    bool outline = false;
    int materialSlot = -1;
    int bevelMaterialSlot = -1;
};

struct EmsSceneData {
    bool valid = false;
    bool hasEnvExposure = false;
    float envExposure = 1.0f;
    bool hasEnvTint = false;
    float envTint[4]{1.0f, 1.0f, 1.0f, 1.0f};
    std::vector<EmsMaterial> materials;
    std::vector<EmsBevelCopy> bevelCopies;
    int fallbackSlot0 = -1;
    int fallbackSlot1 = -1;
};

bool DecodeBase64(const std::string& input, std::vector<uint8_t>& out) {
    out.clear();
    if (input.empty()) return false;
    static constexpr int8_t kDec[256] = {
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-2,-2,-1,-1,-2,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -2,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,62,-1,-1,-1,63,
        52,53,54,55,56,57,58,59,60,61,-1,-1,-1,-3,-1,-1,
        -1, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9,10,11,12,13,14,
        15,16,17,18,19,20,21,22,23,24,25,-1,-1,-1,-1,-1,
        -1,26,27,28,29,30,31,32,33,34,35,36,37,38,39,40,
        41,42,43,44,45,46,47,48,49,50,51,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
    };
    out.reserve((input.size() * 3u) / 4u + 4u);
    uint32_t acc = 0u;
    int bits = 0;
    bool sawPad = false;
    for (unsigned char ch : input) {
        const int8_t d = kDec[ch];
        if (d == -2) continue;
        if (d == -3) {
            sawPad = true;
            continue;
        }
        if (d < 0 || sawPad) {
            out.clear();
            return false;
        }
        acc = (acc << 6u) | static_cast<uint32_t>(d);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back(static_cast<uint8_t>((acc >> static_cast<unsigned>(bits)) & 0xFFu));
        }
    }
    return !out.empty();
}

void ReadRgba8(const uint8_t* p, float out[4]) {
    out[0] = static_cast<float>(p[0]) * (1.0f / 255.0f);
    out[1] = static_cast<float>(p[1]) * (1.0f / 255.0f);
    out[2] = static_cast<float>(p[2]) * (1.0f / 255.0f);
    out[3] = static_cast<float>(p[3]) * (1.0f / 255.0f);
}

bool ParseEmsSceneData(const uint8_t* data, size_t size, EmsSceneData& out) {
    out = EmsSceneData{};
    if (!data || size < 8u) return false;
    if (data[0] != 'E' || data[1] != 'M' || data[2] != 'S' || data[3] != 0x04) {
        return false;
    }

    enum class Section { Header, Material, Object };
    Section sec = Section::Header;
    int curMatIdx = -1;
    bool curObjIsExtrusion = false;
    bool sawExtrusionObj = false;
    int curBevelIdx = -1;
    int pendingEnableIdx = -1;
    bool any300Seen = false;
    std::array<EmsBevelCopy, 5> copies{};
    for (int i = 0; i < 5; ++i) {
        copies[static_cast<size_t>(i)].layerIndex = i;
        copies[static_cast<size_t>(i)].enabled = (i == 0);
    }

    size_t pos = 4u;
    int tags = 0;
    while (pos + 4u <= size) {
        const uint16_t tag = ReadLeU16(data + pos);
        const uint16_t sz = ReadLeU16(data + pos + 2u);
        pos += 4u;
        if (tag == 0xFFFFu || sz > size - pos) break;
        const uint8_t* p = data + pos;
        ++tags;

        if (tag == 500u) {
            sec = Section::Material;
            curObjIsExtrusion = false;
            curBevelIdx = -1;
            out.materials.emplace_back();
            curMatIdx = static_cast<int>(out.materials.size()) - 1;
            out.materials.back().valid = true;
        } else if (tag == 501u && (sec != Section::Material || curMatIdx < 0)) {
            sec = Section::Material;
            curObjIsExtrusion = false;
            curBevelIdx = -1;
            out.materials.emplace_back();
            curMatIdx = static_cast<int>(out.materials.size()) - 1;
            out.materials.back().valid = true;
        } else if (tag == 100u) {
            sec = Section::Object;
            curMatIdx = -1;
            curObjIsExtrusion = false;
            curBevelIdx = -1;
            pendingEnableIdx = -1;
        } else if (sec == Section::Header) {
            if (tag == 52u && sz == 4u) {
                const float v = ReadLeF32(p);
                if (std::isfinite(v)) {
                    out.hasEnvExposure = true;
                    out.envExposure = ClampF(v, 0.0f, 5.0f);
                }
            } else if (tag == 63u && sz == 12u) {
                const float r = ReadLeF32(p + 0u);
                const float g = ReadLeF32(p + 4u);
                const float b = ReadLeF32(p + 8u);
                if (std::isfinite(r) && std::isfinite(g) && std::isfinite(b)) {
                    out.hasEnvTint = true;
                    out.envTint[0] = ClampF(r, 0.0f, 1.0f);
                    out.envTint[1] = ClampF(g, 0.0f, 1.0f);
                    out.envTint[2] = ClampF(b, 0.0f, 1.0f);
                    out.envTint[3] = 1.0f;
                }
            }
        } else if (sec == Section::Material && curMatIdx >= 0) {
            EmsMaterial& m = out.materials[static_cast<size_t>(curMatIdx)];
            switch (tag) {
                case 510u:
                    if (sz == 4u) { ReadRgba8(p, m.stdDiffuse); m.hasStdDiffuse = true; }
                    break;
                case 513u:
                    if (sz == 4u) {
                        const float v = ReadLeF32(p);
                        if (std::isfinite(v)) { m.stdSpecular = ClampF(v, 0.0f, 10.0f); m.hasStdSpecular = true; }
                    }
                    break;
                case 514u:
                    if (sz == 4u) {
                        const float v = ReadLeF32(p);
                        if (std::isfinite(v)) { m.stdShininess = ClampF(v, 0.0f, 10.0f); m.hasStdShininess = true; }
                    }
                    break;
                case 516u:
                    if (sz == 4u) {
                        const float v = ReadLeF32(p);
                        if (std::isfinite(v)) { m.illumination = ClampF(v, 0.0f, 5.0f); m.hasIllumination = true; }
                    }
                    break;
                case 517u:
                    if (sz == 4u) { ReadRgba8(p, m.stdReflect); m.hasStdReflect = true; }
                    break;
                case 650u:
                    if (sz == 4u) m.physActive = (ReadLeF32(p) > 0.5f);
                    else if (sz == 1u) m.physActive = (p[0] != 0u);
                    break;
                case 652u:
                    if (sz == 4u) { ReadRgba8(p, m.physDiffuse); m.hasPhysDiffuse = true; }
                    break;
                case 653u:
                    if (sz == 4u) { ReadRgba8(p, m.physSpec); m.hasPhysSpec = true; }
                    break;
                case 654u:
                    if (sz == 4u) {
                        const float v = ReadLeF32(p);
                        if (std::isfinite(v)) { m.physRoughness = ClampF(v, 0.0f, 1.0f); m.hasPhysRoughness = true; }
                    }
                    break;
                case 655u:
                    if (sz == 4u) {
                        const float v = ReadLeF32(p);
                        if (std::isfinite(v)) { m.physReflectivity = ClampF(v, 0.0f, 2.0f); m.hasPhysReflectivity = true; }
                    }
                    break;
                case 656u:
                    if (sz == 4u) {
                        const float v = ReadLeF32(p);
                        if (std::isfinite(v)) { m.physMetallic = ClampF(v, 0.0f, 1.0f); m.hasPhysMetallic = true; }
                    }
                    break;
                case 658u:
                    if (sz == 4u) { ReadRgba8(p, m.physTint); m.hasPhysTint = true; }
                    break;
                default:
                    break;
            }
        } else if (sec == Section::Object) {
            if ((tag == 101u || tag == 102u) && sz >= 15u) {
                if (std::memcmp(p, "Extrusion Model", 15u) == 0) {
                    curObjIsExtrusion = true;
                    sawExtrusionObj = true;
                }
            } else if (curObjIsExtrusion) {
                switch (tag) {
                    case 300u:
                        if (sz == 4u) {
                            const int32_t idx = static_cast<int32_t>(ReadLeU32(p));
                            if (idx >= 0 && idx < 5) {
                                pendingEnableIdx = idx;
                                any300Seen = true;
                            }
                        }
                        break;
                    case 301u:
                        if (pendingEnableIdx >= 0 && pendingEnableIdx < 5 && (sz == 1u || sz == 4u)) {
                            const bool en = (sz == 1u) ? (p[0] != 0u) : (ReadLeU32(p) != 0u);
                            copies[static_cast<size_t>(pendingEnableIdx)].enabled = en;
                            copies[static_cast<size_t>(pendingEnableIdx)].enabledSet = true;
                        }
                        break;
                    case 160u:
                        if (sz == 4u) {
                            const int32_t idx = static_cast<int32_t>(ReadLeU32(p));
                            if (idx >= 0 && idx < 5) {
                                curBevelIdx = idx;
                                copies[static_cast<size_t>(idx)].present = true;
                            }
                        }
                        break;
                    case 161u:
                        if (sz == 4u && curBevelIdx >= 0 && curBevelIdx < 5) {
                            const float v = ReadLeF32(p);
                            if (std::isfinite(v)) {
                                auto& c = copies[static_cast<size_t>(curBevelIdx)];
                                c.extrude = ClampF(v, 0.0f, 100.0f);
                                c.hasExtrude = true;
                            }
                        }
                        break;
                    case 162u:
                        if (sz == 4u && curBevelIdx >= 0 && curBevelIdx < 5) {
                            const float v = ReadLeF32(p);
                            if (std::isfinite(v)) {
                                auto& c = copies[static_cast<size_t>(curBevelIdx)];
                                c.expand = ClampF(v, -20.0f, 40.0f);
                                c.hasExpand = true;
                            }
                        }
                        break;
                    case 163u:
                        if (sz == 4u && curBevelIdx >= 0 && curBevelIdx < 5) {
                            const float v = ReadLeF32(p);
                            if (std::isfinite(v)) {
                                auto& c = copies[static_cast<size_t>(curBevelIdx)];
                                c.zOffset = ClampF(v, -100.0f, 100.0f);
                                c.hasZOffset = true;
                            }
                        }
                        break;
                    case 164u:
                        if (sz == 4u && curBevelIdx >= 0 && curBevelIdx < 5) {
                            const float v = ReadLeF32(p);
                            if (std::isfinite(v)) {
                                auto& c = copies[static_cast<size_t>(curBevelIdx)];
                                c.bevelSize = ClampF(v, 0.0f, 100.0f);
                                c.hasBevelSize = true;
                            }
                        }
                        break;
                    case 165u:
                        if (sz == 4u && curBevelIdx >= 0 && curBevelIdx < 5) {
                            const float v = ReadLeF32(p);
                            if (std::isfinite(v)) {
                                auto& c = copies[static_cast<size_t>(curBevelIdx)];
                                c.bevelCurve = ClampF(v, -1.0f, 1.0f);
                                c.hasBevelCurve = true;
                            }
                        }
                        break;
                    case 166u:
                        if (sz == 4u && curBevelIdx >= 0 && curBevelIdx < 5) {
                            const float v = ReadLeF32(p);
                            if (std::isfinite(v)) {
                                auto& c = copies[static_cast<size_t>(curBevelIdx)];
                                c.bevelDepth = ClampF(v, -100.0f, 100.0f);
                                c.hasBevelDepth = true;
                            }
                        }
                        break;
                    case 167u:
                        if (sz == 4u && curBevelIdx >= 0 && curBevelIdx < 5) {
                            const float v = ReadLeF32(p);
                            if (std::isfinite(v)) {
                                auto& c = copies[static_cast<size_t>(curBevelIdx)];
                                c.bevelSegments = ClampF(v, 0.0f, 16.0f);
                                c.hasBevelSegments = true;
                            }
                        }
                        break;
                    case 168u:
                        if ((sz == 1u || sz == 4u) && curBevelIdx >= 0 && curBevelIdx < 5) {
                            copies[static_cast<size_t>(curBevelIdx)].backBevel =
                                (sz == 1u) ? (p[0] != 0u) : (ReadLeU32(p) != 0u);
                        }
                        break;
                    case 169u:
                        if ((sz == 1u || sz == 4u) && curBevelIdx >= 0 && curBevelIdx < 5) {
                            copies[static_cast<size_t>(curBevelIdx)].outline =
                                (sz == 1u) ? (p[0] != 0u) : (ReadLeU32(p) != 0u);
                        }
                        break;
                    case 200u:
                        if (sz == 4u) {
                            const int32_t matIdx = static_cast<int32_t>(ReadLeU32(p));
                            if (out.fallbackSlot0 < 0) out.fallbackSlot0 = matIdx;
                            else if (out.fallbackSlot1 < 0) out.fallbackSlot1 = matIdx;
                            if (curBevelIdx >= 0 && curBevelIdx < 5) {
                                auto& c = copies[static_cast<size_t>(curBevelIdx)];
                                if (c.materialSlot < 0) c.materialSlot = matIdx;
                                else if (c.bevelMaterialSlot < 0) c.bevelMaterialSlot = matIdx;
                            }
                        }
                        break;
                    default:
                        break;
                }
            }
        }
        pos += static_cast<size_t>(sz);
    }

    for (int i = 0; i < 5; ++i) {
        auto& c = copies[static_cast<size_t>(i)];
        if (!c.present) continue;
        const bool isEnabled = any300Seen ? (c.enabledSet ? c.enabled : (i == 0)) : true;
        if (!isEnabled) continue;
        if (c.materialSlot < 0 && out.fallbackSlot0 >= 0) {
            c.materialSlot = out.fallbackSlot0;
        }
        out.bevelCopies.push_back(c);
    }
    if (out.bevelCopies.empty() && (sawExtrusionObj || !out.materials.empty())) {
        EmsBevelCopy defCopy;
        defCopy.present = true;
        defCopy.enabled = true;
        defCopy.materialSlot = (out.fallbackSlot0 >= 0) ? out.fallbackSlot0 : (out.materials.empty() ? -1 : 0);
        defCopy.bevelMaterialSlot = (out.fallbackSlot1 >= 0 && out.fallbackSlot1 != defCopy.materialSlot)
            ? out.fallbackSlot1 : -1;
        out.bevelCopies.push_back(defCopy);
    }

    out.valid = (tags > 0) && (!out.materials.empty() || !out.bevelCopies.empty());
    return out.valid;
}

bool ParsePadraoEms(const uint8_t* data, size_t size, EmsDefaults& out) {
    out = EmsDefaults{};
    EmsSceneData scene;
    if (ParseEmsSceneData(data, size, scene)) {
        out.valid = true;
        if (!scene.bevelCopies.empty() && scene.bevelCopies[0].hasExtrude) {
            out.extrude = scene.bevelCopies[0].extrude;
        }
    }
    if (!data || size < 4u || data[0] != 'E' || data[1] != 'M' || data[2] != 'S' || data[3] != 0x04) {
        return out.valid;
    }
    size_t pos = 4u;
    int tags = 0;
    while (pos + 4u <= size) {
        const uint16_t tag = ReadLeU16(data + pos);
        const uint16_t sz = ReadLeU16(data + pos + 2u);
        pos += 4u;
        if (tag == 0xFFFFu || sz > size - pos) break;
        const uint8_t* payload = data + pos;
        ++tags;
        if (tag == 105u && sz == 4u) {
            const float v = ReadLeF32(payload);
            if (std::isfinite(v) && v >= 0.0f && v <= 100.0f) out.extrude = v;
        }
        pos += static_cast<size_t>(sz);
    }
    out.valid = out.valid || (tags > 0);
    return out.valid;
}

// ---------- IBL Helpers: GGX Samples + GLES3 RGBA8 Studio Equirect Maps ----------

struct CubeFaceBasis {
    float init[3];
    float dx[3];
    float dy[3];
};

const std::array<CubeFaceBasis, 6>& GetCubeFaceBases() {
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

float RadicalInverseVdC(uint32_t bits) {
    bits = (bits << 16u) | (bits >> 16u);
    bits = ((bits & 0x55555555u) << 1u) | ((bits & 0xAAAAAAAAu) >> 1u);
    bits = ((bits & 0x33333333u) << 2u) | ((bits & 0xCCCCCCCCu) >> 2u);
    bits = ((bits & 0x0F0F0F0Fu) << 4u) | ((bits & 0xF0F0F0F0u) >> 4u);
    bits = ((bits & 0x00FF00FFu) << 8u) | ((bits & 0xFF00FF00u) >> 8u);
    return static_cast<float>(bits) * 2.3283064365386963e-10f;
}

void BuildIblSamplesTable(int numSamples, int numLayers, std::vector<float>& outRgba32f) {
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

float SmoothStepF(float edge0, float edge1, float x) {
    const float t = ClampF((x - edge0) / std::max(1e-6f, edge1 - edge0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

// High-contrast 360-degree studio/HDRI equirectangular map encoded in core GLES 3.00 GL_RGBA8.
// Razor-sharp studio softbox panels & horizon silhouettes yield crisp metallic & glossy reflections.
void BuildProceduralEnvEquirectRGBA8(int w, int h, int preset, std::vector<uint8_t>& outRgba8) {
    const int sw = std::max(16, w);
    const int sh = std::max(8, h);
    outRgba8.assign(static_cast<size_t>(sw) * static_cast<size_t>(sh) * 4u, 255u);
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

            // Preset 0: Studio Softbox (deep charcoal studio + crisp neutral white softboxes)
            float skyTop[3]{0.02f, 0.03f, 0.05f};
            float skyHor[3]{0.32f, 0.35f, 0.40f};
            float gndHor[3]{0.03f, 0.03f, 0.04f};
            float gndBot[3]{0.01f, 0.01f, 0.02f};
            float boxA[3]{1.00f, 0.99f, 0.96f};
            float boxB[3]{0.78f, 0.88f, 1.00f};
            float rim[3]{0.95f, 0.98f, 1.00f};
            float gndBounce[3]{0.28f, 0.31f, 0.36f};
            float horizGlow = 0.25f;

            if (p == 1) { // Chrome Horizon (midnight zenith + razor-sharp bright silver horizon)
                skyTop[0] = 0.02f; skyTop[1] = 0.04f; skyTop[2] = 0.11f;
                skyHor[0] = 0.90f; skyHor[1] = 0.94f; skyHor[2] = 1.00f;
                gndHor[0] = 0.02f; gndHor[1] = 0.03f; gndHor[2] = 0.05f;
                gndBot[0] = 0.05f; gndBot[1] = 0.07f; gndBot[2] = 0.10f;
                boxA[0] = 1.00f; boxA[1] = 1.00f; boxA[2] = 1.00f;
                boxB[0] = 0.72f; boxB[1] = 0.85f; boxB[2] = 1.00f;
                rim[0] = 0.92f; rim[1] = 0.96f; rim[2] = 1.00f;
                gndBounce[0] = 0.35f; gndBounce[1] = 0.40f; gndBounce[2] = 0.48f;
                horizGlow = 0.75f;
            } else if (p == 2) { // Cyber Neon (pitch-dark void + electric cyan & hot magenta neon bars)
                skyTop[0] = 0.01f; skyTop[1] = 0.01f; skyTop[2] = 0.04f;
                skyHor[0] = 0.06f; skyHor[1] = 0.38f; skyHor[2] = 0.56f;
                gndHor[0] = 0.10f; gndHor[1] = 0.01f; gndHor[2] = 0.08f;
                gndBot[0] = 0.01f; gndBot[1] = 0.00f; gndBot[2] = 0.02f;
                boxA[0] = 0.04f; boxA[1] = 0.96f; boxA[2] = 1.00f;
                boxB[0] = 1.00f; boxB[1] = 0.08f; boxB[2] = 0.68f;
                rim[0] = 0.58f; rim[1] = 0.16f; rim[2] = 1.00f;
                gndBounce[0] = 0.36f; gndBounce[1] = 0.04f; gndBounce[2] = 0.28f;
                horizGlow = 0.55f;
            } else if (p == 3) { // Warm Sunset (twilight indigo zenith + blazing amber horizon & cool fill)
                skyTop[0] = 0.04f; skyTop[1] = 0.06f; skyTop[2] = 0.19f;
                skyHor[0] = 1.00f; skyHor[1] = 0.44f; skyHor[2] = 0.08f;
                gndHor[0] = 0.07f; gndHor[1] = 0.03f; gndHor[2] = 0.02f;
                gndBot[0] = 0.02f; gndBot[1] = 0.01f; gndBot[2] = 0.01f;
                boxA[0] = 1.00f; boxA[1] = 0.74f; boxA[2] = 0.28f;
                boxB[0] = 0.26f; boxB[1] = 0.50f; boxB[2] = 0.96f;
                rim[0] = 1.00f; rim[1] = 0.48f; rim[2] = 0.16f;
                gndBounce[0] = 0.38f; gndBounce[1] = 0.18f; gndBounce[2] = 0.07f;
                horizGlow = 0.65f;
            } else if (p == 4) { // Clean Blue (deep sapphire zenith + crisp sky-cyan horizon & ice panels)
                skyTop[0] = 0.02f; skyTop[1] = 0.07f; skyTop[2] = 0.24f;
                skyHor[0] = 0.38f; skyHor[1] = 0.74f; skyHor[2] = 1.00f;
                gndHor[0] = 0.02f; gndHor[1] = 0.05f; gndHor[2] = 0.12f;
                gndBot[0] = 0.01f; gndBot[1] = 0.02f; gndBot[2] = 0.07f;
                boxA[0] = 0.88f; boxA[1] = 0.96f; boxA[2] = 1.00f;
                boxB[0] = 0.28f; boxB[1] = 0.58f; boxB[2] = 1.00f;
                rim[0] = 0.65f; rim[1] = 0.88f; rim[2] = 1.00f;
                gndBounce[0] = 0.14f; gndBounce[1] = 0.30f; gndBounce[2] = 0.52f;
                horizGlow = 0.50f;
            }

            const float upMask = SmoothStepF(-0.012f, 0.012f, dirY);
            const float skyT = std::pow(ClampF(dirY, 0.0f, 1.0f), 0.38f);
            const float gndT = std::pow(ClampF(-dirY, 0.0f, 1.0f), 0.55f);

            float rgb[3];
            for (int c = 0; c < 3; ++c) {
                const float skyCol = skyHor[c] + (skyTop[c] - skyHor[c]) * skyT;
                const float gndCol = gndHor[c] + (gndBot[c] - gndHor[c]) * gndT;
                rgb[c] = gndCol + (skyCol - gndCol) * upMask;
            }

            // Crisp architectural skyline silhouette near horizon for unmistakable reflection breakup
            const float waveA = std::sin(lon * 3.0f + 0.35f) * 0.5f + 0.5f;
            const float waveB = std::cos(lon * 7.0f - 0.85f) * 0.5f + 0.5f;
            const float blockH = 0.03f + 0.11f * waveA * waveB;
            const float silhouette = (dirY > 0.0f) ? SmoothStepF(blockH - 0.012f, blockH + 0.012f, dirY) : 1.0f;
            const float horizBand = std::exp(-std::fabs(dirY) * 18.0f);
            for (int c = 0; c < 3; ++c) {
                rgb[c] *= (0.18f + 0.82f * silhouette);
                rgb[c] += skyHor[c] * horizBand * horizGlow * silhouette;
            }

            // Razor-sharp studio softbox panels (overhead strip, front-upper key, left/right vertical strips, rear rim, ground bounce)
            const float topBox = SmoothStepF(0.60f, 0.67f, dirY) * SmoothStepF(0.50f, 0.38f, std::fabs(dirX));
            const float frontUpperBox = SmoothStepF(0.60f, 0.67f, dirZ) *
                                        SmoothStepF(0.12f, 0.18f, dirY) * SmoothStepF(0.56f, 0.49f, dirY) *
                                        SmoothStepF(0.52f, 0.43f, std::fabs(dirX - 0.14f));
            const float sideA = SmoothStepF(0.66f, 0.74f, std::cos(lon - 1.15f)) *
                                SmoothStepF(-0.12f, -0.04f, dirY) * SmoothStepF(0.62f, 0.52f, dirY);
            const float sideB = SmoothStepF(0.66f, 0.74f, std::cos(lon + 1.95f)) *
                                SmoothStepF(-0.12f, -0.04f, dirY) * SmoothStepF(0.64f, 0.54f, dirY);
            const float backRim = SmoothStepF(0.72f, 0.80f, std::cos(lon - 3.0f)) *
                                  SmoothStepF(0.02f, 0.10f, dirY) * SmoothStepF(0.52f, 0.42f, dirY);
            const float gndStrip = SmoothStepF(0.38f, 0.48f, dirZ) *
                                   SmoothStepF(-0.56f, -0.46f, dirY) * SmoothStepF(-0.16f, -0.24f, dirY);

            // Crisp specular hotspot accents
            const float keySpot = std::exp(-((dirX - 0.26f) * (dirX - 0.26f) + (dirY - 0.36f) * (dirY - 0.36f) + (dirZ - 0.82f) * (dirZ - 0.82f)) * 22.0f);
            const float fillSpot = std::exp(-((dirX + 0.56f) * (dirX + 0.56f) + (dirY - 0.20f) * (dirY - 0.20f) + (dirZ - 0.64f) * (dirZ - 0.64f)) * 24.0f);

            const float wA = ClampF(topBox * 0.96f + frontUpperBox * 0.92f + sideA * 0.94f + keySpot * 0.95f, 0.0f, 1.0f);
            const float wB = ClampF(sideB * 0.92f + fillSpot * 0.82f, 0.0f, 1.0f);
            const float wR = ClampF(backRim * 0.90f, 0.0f, 1.0f);

            for (int c = 0; c < 3; ++c) {
                rgb[c] = rgb[c] + boxA[c] * wA + boxB[c] * wB + rim[c] * wR + gndBounce[c] * gndStrip;
                const float clamped = ClampF(rgb[c], 0.0f, 1.0f);
                const size_t idx = (static_cast<size_t>(y) * static_cast<size_t>(sw) +
                                    static_cast<size_t>(x)) * 4u;
                outRgba8[idx + static_cast<size_t>(c)] = static_cast<uint8_t>(std::lround(clamped * 255.0f));
            }
        }
    }
}

// ---------- Polygon-with-Holes Cleanup, Bridging, Ear-Clipping & Bevel Builder ----------

std::vector<Vec2> CleanContour(const std::vector<Element3dVec2>& raw) {
    std::vector<Vec2> pts;
    pts.reserve(raw.size());
    for (const auto& rp : raw) {
        if (!std::isfinite(rp.x) || !std::isfinite(rp.y)) continue;
        Vec2 p{rp.x, rp.y};
        if (!pts.empty() && Len2Sq(p - pts.back()) < 1e-11f) continue;
        pts.push_back(p);
    }
    while (pts.size() >= 2u && Len2Sq(pts.front() - pts.back()) < 1e-11f) {
        pts.pop_back();
    }
    if (pts.size() < 3u) return {};

    // Drop collinear middle vertices and 180-degree spike backtracks
    bool removed = true;
    while (removed && pts.size() >= 3u) {
        removed = false;
        const size_t n = pts.size();
        for (size_t i = 0u; i < n; ++i) {
            const Vec2 prev = pts[(i + n - 1u) % n];
            const Vec2 cur = pts[i];
            const Vec2 next = pts[(i + 1u) % n];
            const Vec2 e1 = cur - prev;
            const Vec2 e2 = next - cur;
            const float l1 = std::sqrt(Len2Sq(e1));
            const float l2 = std::sqrt(Len2Sq(e2));
            if (l1 < 1e-6f || l2 < 1e-6f) {
                pts.erase(pts.begin() + static_cast<std::ptrdiff_t>(i));
                removed = true;
                break;
            }
            const float cr = std::fabs(Cross2(e1, e2));
            const float dt = Dot2(e1, e2);
            if (cr <= 1e-6f * l1 * l2 && (dt > 0.0f || dt < -0.999f * l1 * l2)) {
                pts.erase(pts.begin() + static_cast<std::ptrdiff_t>(i));
                removed = true;
                break;
            }
        }
    }
    return pts.size() >= 3u ? pts : std::vector<Vec2>{};
}

double SignedArea2(const std::vector<Vec2>& pts) {
    double a = 0.0;
    const size_t n = pts.size();
    for (size_t i = 0u; i < n; ++i) {
        const Vec2& p0 = pts[i];
        const Vec2& p1 = pts[(i + 1u) % n];
        a += static_cast<double>(p0.x) * static_cast<double>(p1.y) -
             static_cast<double>(p1.x) * static_cast<double>(p0.y);
    }
    return a * 0.5;
}

bool PointInPolygon(Vec2 p, const std::vector<Vec2>& poly) {
    bool inside = false;
    const size_t n = poly.size();
    for (size_t i = 0u, j = n - 1u; i < n; j = i++) {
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

bool PointInTriangleCCW(Vec2 p, Vec2 a, Vec2 b, Vec2 c, float tol = -1e-6f) {
    return Cross2(b - a, p - a) >= tol &&
           Cross2(c - b, p - b) >= tol &&
           Cross2(a - c, p - c) >= tol;
}

bool SegmentsIntersectProper2D(Vec2 a, Vec2 b, Vec2 c, Vec2 d) {
    const float d1 = Cross2(b - a, c - a);
    const float d2 = Cross2(b - a, d - a);
    const float d3 = Cross2(d - c, a - c);
    const float d4 = Cross2(d - c, b - c);
    return ((d1 > 1e-7f && d2 < -1e-7f) || (d1 < -1e-7f && d2 > 1e-7f)) &&
           ((d3 > 1e-7f && d4 < -1e-7f) || (d3 < -1e-7f && d4 > 1e-7f));
}

struct ClassifiedRing {
    std::vector<Vec2> pts;
    double absArea = 0.0;
    int depth = 0;
    bool isHole = false;
    int parentOuter = -1;
};

std::vector<ClassifiedRing> ClassifyGlyphContours(const std::vector<Element3dContour>& rawContours) {
    std::vector<ClassifiedRing> rings;
    rings.reserve(rawContours.size());
    for (const auto& rc : rawContours) {
        std::vector<Vec2> cleaned = CleanContour(rc.pts);
        if (cleaned.size() < 3u) continue;
        const double sa = SignedArea2(cleaned);
        if (std::fabs(sa) < 1e-9) continue;
        ClassifiedRing ring;
        ring.pts = std::move(cleaned);
        ring.absArea = std::fabs(sa);
        rings.push_back(std::move(ring));
    }
    const int n = static_cast<int>(rings.size());
    for (int i = 0; i < n; ++i) {
        const Vec2 probe = rings[static_cast<size_t>(i)].pts[0];
        int depth = 0;
        int bestParent = -1;
        double bestArea = std::numeric_limits<double>::max();
        for (int j = 0; j < n; ++j) {
            if (i == j) continue;
            if (rings[static_cast<size_t>(j)].absArea <= rings[static_cast<size_t>(i)].absArea) continue;
            if (PointInPolygon(probe, rings[static_cast<size_t>(j)].pts)) {
                ++depth;
                if (rings[static_cast<size_t>(j)].absArea < bestArea) {
                    bestArea = rings[static_cast<size_t>(j)].absArea;
                    bestParent = j;
                }
            }
        }
        auto& ri = rings[static_cast<size_t>(i)];
        ri.depth = depth;
        ri.isHole = (depth % 2) == 1;
        ri.parentOuter = ri.isHole ? bestParent : -1;
        const double sa = SignedArea2(ri.pts);
        if ((!ri.isHole && sa < 0.0) || (ri.isHole && sa > 0.0)) {
            std::reverse(ri.pts.begin(), ri.pts.end());
        }
    }
    return rings;
}

std::vector<Vec2> BridgeOuterAndHoles(const std::vector<Vec2>& outerCCW, const std::vector<const std::vector<Vec2>*>& holesCW) {
    std::vector<Vec2> poly = outerCCW;
    if (holesCW.empty()) return poly;

    struct HoleRef {
        const std::vector<Vec2>* pts;
        size_t maxIdx;
        float maxX;
    };
    std::vector<HoleRef> sorted;
    sorted.reserve(holesCW.size());
    for (const auto* h : holesCW) {
        if (!h || h->size() < 3u) continue;
        size_t mi = 0u;
        for (size_t k = 1u; k < h->size(); ++k) {
            if ((*h)[k].x > (*h)[mi].x || ((*h)[k].x == (*h)[mi].x && (*h)[k].y < (*h)[mi].y)) {
                mi = k;
            }
        }
        sorted.push_back({h, mi, (*h)[mi].x});
    }
    std::sort(sorted.begin(), sorted.end(), [](const HoleRef& a, const HoleRef& b) {
        return a.maxX > b.maxX;
    });

    for (const HoleRef& hr : sorted) {
        const std::vector<Vec2>& hole = *hr.pts;
        const Vec2 M = hole[hr.maxIdx];
        const size_t n = poly.size();

        float bestX = std::numeric_limits<float>::max();
        size_t bestEdgeStart = SIZE_MAX;
        Vec2 hitPt = M;
        for (size_t i = 0u; i < n; ++i) {
            const Vec2 A = poly[i];
            const Vec2 B = poly[(i + 1u) % n];
            const bool crosses = (A.y <= M.y && B.y > M.y) || (B.y <= M.y && A.y > M.y);
            if (!crosses) continue;
            const float t = (M.y - A.y) / (B.y - A.y);
            const float ix = A.x + t * (B.x - A.x);
            if (ix >= M.x - 1e-6f && ix < bestX) {
                bestX = ix;
                bestEdgeStart = i;
                hitPt = {ix, M.y};
            }
        }

        size_t bridgeIdx = 0u;
        if (bestEdgeStart != SIZE_MAX) {
            const size_t i0 = bestEdgeStart;
            const size_t i1 = (bestEdgeStart + 1u) % n;
            size_t pIdx = (poly[i0].x >= poly[i1].x) ? i0 : i1;
            const Vec2 P = poly[pIdx];

            if (std::fabs(P.y - M.y) > 1e-6f && std::fabs(hitPt.x - M.x) > 1e-6f) {
                const bool ccwTri = Cross2(hitPt - M, P - M) >= 0.0f;
                const Vec2 triA = M;
                const Vec2 triB = ccwTri ? hitPt : P;
                const Vec2 triC = ccwTri ? P : hitPt;

                float bestAngleScore = -2.0f;
                float bestDistSq = std::numeric_limits<float>::max();
                for (size_t k = 0u; k < n; ++k) {
                    if (k == pIdx) continue;
                    const Vec2 R = poly[k];
                    if (R.x < M.x - 1e-6f) continue;
                    const Vec2 prev = poly[(k + n - 1u) % n];
                    const Vec2 next = poly[(k + 1u) % n];
                    if (Cross2(R - prev, next - R) >= 0.0f) continue;
                    if (!PointInTriangleCCW(R, triA, triB, triC, 0.0f)) continue;
                    const Vec2 d = R - M;
                    const float d2 = Len2Sq(d);
                    if (d2 < 1e-12f) continue;
                    const float cosAng = d.x / std::sqrt(d2);
                    if (cosAng > bestAngleScore + 1e-6f ||
                        (std::fabs(cosAng - bestAngleScore) <= 1e-6f && d2 < bestDistSq)) {
                        bestAngleScore = cosAng;
                        bestDistSq = d2;
                        pIdx = k;
                    }
                }
            }
            bridgeIdx = pIdx;
        } else {
            float bestD2 = std::numeric_limits<float>::max();
            for (size_t k = 0u; k < n; ++k) {
                const float d2 = Len2Sq(poly[k] - M);
                if (d2 < bestD2) {
                    bool blocked = false;
                    for (size_t e = 0u; e < n; ++e) {
                        const size_t en = (e + 1u) % n;
                        if (e == k || en == k) continue;
                        if (SegmentsIntersectProper2D(M, poly[k], poly[e], poly[en])) {
                            blocked = true;
                            break;
                        }
                    }
                    if (!blocked) {
                        bestD2 = d2;
                        bridgeIdx = k;
                    }
                }
            }
        }

        std::vector<Vec2> merged;
        merged.reserve(n + hole.size() + 2u);
        for (size_t i = 0u; i <= bridgeIdx; ++i) merged.push_back(poly[i]);
        const size_t hn = hole.size();
        for (size_t k = 0u; k <= hn; ++k) merged.push_back(hole[(hr.maxIdx + k) % hn]);
        merged.push_back(poly[bridgeIdx]);
        for (size_t i = bridgeIdx + 1u; i < n; ++i) merged.push_back(poly[i]);
        poly = std::move(merged);
    }
    return poly;
}

void EarClipPolygon(const std::vector<Vec2>& poly, std::vector<std::array<Vec2, 3>>& outTris) {
    const size_t n0 = poly.size();
    if (n0 < 3u) return;
    std::vector<size_t> idx(n0);
    for (size_t i = 0u; i < n0; ++i) idx[i] = i;

    auto samePt = [&](size_t a, size_t b) {
        return Len2Sq(poly[a] - poly[b]) <= 1e-11f;
    };

    auto removeZeroEars = [&]() {
        bool changed = true;
        while (changed && idx.size() > 3u) {
            changed = false;
            const size_t m = idx.size();
            for (size_t i = 0u; i < m; ++i) {
                const size_t ia = idx[(i + m - 1u) % m];
                const size_t ib = idx[i];
                const size_t ic = idx[(i + 1u) % m];
                const Vec2& a = poly[ia];
                const Vec2& b = poly[ib];
                const Vec2& c = poly[ic];
                if (std::fabs(Cross2(b - a, c - b)) < 1e-10f) {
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
        for (int pass = 0; pass < 2 && !clipped; ++pass) {
            const float triTol = (pass == 0) ? 0.0f : -1e-5f;
            for (size_t i = 0u; i < m; ++i) {
                const size_t ia = idx[(i + m - 1u) % m];
                const size_t ib = idx[i];
                const size_t ic = idx[(i + 1u) % m];
                const Vec2& a = poly[ia];
                const Vec2& b = poly[ib];
                const Vec2& c = poly[ic];
                if (Cross2(b - a, c - b) <= 1e-9f) continue;

                bool hasInside = false;
                for (size_t j = 0u; j < m; ++j) {
                    const size_t ij = idx[j];
                    if (ij == ia || ij == ib || ij == ic) continue;
                    if (samePt(ij, ia) || samePt(ij, ib) || samePt(ij, ic)) continue;
                    if (PointInTriangleCCW(poly[ij], a, b, c, triTol)) {
                        hasInside = true;
                        break;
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
                size_t bestI = 0u;
                float bestArea = 0.0f;
                for (size_t i = 0u; i < m; ++i) {
                    const float cr = Cross2(
                        poly[idx[i]] - poly[idx[(i + m - 1u) % m]],
                        poly[idx[(i + 1u) % m]] - poly[idx[i]]);
                    if (cr > bestArea) {
                        bestArea = cr;
                        bestI = i;
                    }
                }
                if (bestArea > 1e-10f) {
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
        if (Cross2(b - a, c - b) > 1e-10f) {
            outTris.push_back({a, b, c});
        }
    }
}

// ---------- 3D Mesh Format Matching deformar.vert & fisico.vert (15 floats = 60 bytes) ----------

struct Vertex {
    float px = 0.0f, py = 0.0f, pz = 0.0f;
    float u = 0.0f, v = 0.0f;
    float nx = 0.0f, ny = 0.0f, nz = 1.0f;
    float tx = 1.0f, ty = 0.0f, tz = 0.0f, tw = 1.0f;
    float snx = 0.0f, sny = 0.0f, snz = 1.0f;
};
static_assert(sizeof(Vertex) == 15 * sizeof(float), "Vertex size mismatch");

struct MeshSubObject {
    int firstVertex = 0;
    int vertexCount = 0;
    int bodyFirstVertex = 0;
    int bodyVertexCount = 0;
    int bevelFirstVertex = 0;
    int bevelVertexCount = 0;
    Vec3 center{};
    Vec3 minLocal{};
    Vec3 maxLocal{};
    int index = 0;
    int bevelCopyIndex = 0;
    int materialSlot = -1;
    int bevelMatSlot = -1;
};

struct ResolvedBevelCopy {
    float extrude = 1.0f;
    float expand = 0.0f;
    float zOffset = 0.0f;
    float bevelSize = 0.5f;
    float bevelDepth = 1.0f;
    float bevelCurve = 1.0f;
    int bevelSegs = 3;
    bool outline = false;
    int materialSlot = -1;
    int bevelMatSlot = -1;
};

struct BaseMesh {
    std::vector<Vertex> verts;
    std::vector<MeshSubObject> slices;
    int glyphCount = 0;
    Vec3 groupCenter{};
    float halfW = 1.0f;
    float halfH = 1.0f;
    float halfD = 0.1f;
    float refGlyphH = 0.5f;
    bool isRasterSlab = false;
    uint64_t lastUsedSeq = 0;
};

std::vector<Vec2> ComputeOutwardMiterNormals(const std::vector<Vec2>& ring) {
    const size_t n = ring.size();
    std::vector<Vec2> out(n, {0.0f, 0.0f});
    for (size_t i = 0u; i < n; ++i) {
        const Vec2 prev = ring[(i + n - 1u) % n];
        const Vec2 cur = ring[i];
        const Vec2 next = ring[(i + 1u) % n];
        const Vec2 t0 = Norm2(cur - prev);
        const Vec2 t1 = Norm2(next - cur);
        const Vec2 n0{t0.y, -t0.x};
        const Vec2 n1{t1.y, -t1.x};
        const Vec2 sum = n0 + n1;
        if (Len2Sq(sum) < 1e-8f) {
            out[i] = n1;
        } else {
            const Vec2 bis = Norm2(sum);
            const bool isReflex = Cross2(t0, t1) < 0.0f;
            const float minDenom = isReflex ? 0.87f : 0.625f;
            const float maxScale = isReflex ? 1.15f : 1.6f;
            const float denom = std::max(minDenom, Dot2(bis, n1));
            const float scale = std::min(maxScale, 1.0f / denom);
            out[i] = bis * scale;
        }
    }
    return out;
}

std::vector<Vec2> ComputeSafeBevelMiters(const std::vector<Vec2>& ring, float maxOffset, bool isHole) {
    const size_t n = ring.size();
    std::vector<Vec2> miters = ComputeOutwardMiterNormals(ring);
    if (n < 3u || maxOffset <= 1e-8f) return miters;

    float baseScale = 1.0f;
    float hCx = 0.0f, hCy = 0.0f;
    if (isHole) {
        float minX = ring[0].x, maxX = ring[0].x;
        float minY = ring[0].y, maxY = ring[0].y;
        for (size_t i = 0u; i < n; ++i) {
            hCx += ring[i].x;
            hCy += ring[i].y;
            minX = std::min(minX, ring[i].x);
            maxX = std::max(maxX, ring[i].x);
            minY = std::min(minY, ring[i].y);
            maxY = std::max(maxY, ring[i].y);
        }
        hCx /= static_cast<float>(n);
        hCy /= static_cast<float>(n);
        const float minExtent = std::min(maxX - minX, maxY - minY);
        const float safeHoleMax = 0.28f * minExtent;
        if (safeHoleMax < maxOffset) {
            baseScale = std::max(0.0f, safeHoleMax / maxOffset);
        }
    }

    std::vector<float> scale(n, baseScale);
    if (isHole) {
        for (size_t i = 0u; i < n; ++i) {
            const float rx = hCx - ring[i].x;
            const float ry = hCy - ring[i].y;
            const float distC = std::sqrt(rx * rx + ry * ry);
            const float mLen = std::sqrt(Len2Sq(miters[i])) * maxOffset;
            const float maxR = distC * 0.35f;
            if (mLen * scale[i] > maxR && mLen > 1e-6f) {
                scale[i] = std::min(scale[i], maxR / mLen);
            }
        }
    }

    for (int pass = 0; pass < 3; ++pass) {
        for (size_t i = 0u; i < n; ++i) {
            const size_t iNext = (i + 1u) % n;
            const Vec2 d = ring[iNext] - ring[i];
            const float len = std::sqrt(Len2Sq(d));
            if (len < 1e-8f) {
                scale[i] = 0.0f;
                scale[iNext] = 0.0f;
                continue;
            }
            const Vec2 t = d * (1.0f / len);
            const float curShrink = Dot2(miters[i] * scale[i] - miters[iNext] * scale[iNext], t);
            if (curShrink * maxOffset > 0.72f * len) {
                const float f = (0.72f * len) / (curShrink * maxOffset);
                scale[i] *= f;
                scale[iNext] *= f;
            }
        }
    }
    for (size_t i = 0u; i < n; ++i) {
        miters[i] = miters[i] * scale[i];
    }
    return miters;
}

Vertex MakeMeshVert(Vec3 p, Vec3 n, Vec3 surfN, float invW, float invH, bool isSlab, float slabMinX, float slabMinY) {
    Vertex vt;
    vt.px = p.x;
    vt.py = p.y;
    vt.pz = p.z;
    if (isSlab) {
        vt.u = ClampF((p.x - slabMinX) * invW, 0.0f, 1.0f);
        vt.v = ClampF((p.y - slabMinY) * invH, 0.0f, 1.0f);
    } else {
        vt.u = ClampF(p.x * invW + 0.5f, 0.0f, 1.0f);
        vt.v = ClampF(p.y * invH + 0.5f, 0.0f, 1.0f);
    }
    const Vec3 nn = Norm3(n);
    const Vec3 sn = Norm3(surfN, nn);
    vt.nx = nn.x; vt.ny = nn.y; vt.nz = nn.z;
    vt.snx = sn.x; vt.sny = sn.y; vt.snz = sn.z;
    const Vec3 ref = (std::fabs(nn.y) < 0.9f) ? Vec3{0.0f, 1.0f, 0.0f} : Vec3{1.0f, 0.0f, 0.0f};
    const Vec3 tg = Norm3(Cross3(ref, nn), {1.0f, 0.0f, 0.0f});
    vt.tx = tg.x; vt.ty = tg.y; vt.tz = tg.z; vt.tw = 1.0f;
    return vt;
}

void PushTri(std::vector<Vertex>& dst, const Vertex& a, const Vertex& b, const Vertex& c) {
    dst.push_back(a);
    dst.push_back(b);
    dst.push_back(c);
}

void AppendGlyphGeometry(
    BaseMesh& mesh,
    const Element3dGlyphOutline& g,
    int glyphIndex,
    int bevelCopyIndex,
    int materialSlot,
    int bevelMatSlot,
    float boundsW,
    float boundsH,
    float halfD,
    float zOffsetAmt,
    float expandAmt,
    float bevelW,
    float bevelZ,
    float bevelCurve,
    int bevelSegs,
    bool outlineOnly,
    bool isSlab,
    float slabMinX,
    float slabMinY) {
    std::vector<ClassifiedRing> rings = ClassifyGlyphContours(g.contours);
    if (rings.empty()) return;

    if (std::fabs(expandAmt) > 1e-6f) {
        for (ClassifiedRing& r : rings) {
            const std::vector<Vec2> miters = ComputeSafeBevelMiters(r.pts, std::fabs(expandAmt), r.isHole);
            for (size_t i = 0u; i < r.pts.size(); ++i) {
                r.pts[i] = r.pts[i] + miters[i] * expandAmt;
            }
        }
    }

    MeshSubObject slice;
    slice.center = {g.centroid.x, g.centroid.y, 0.0f};
    slice.index = glyphIndex;
    slice.bevelCopyIndex = bevelCopyIndex;
    slice.materialSlot = materialSlot;
    slice.bevelMatSlot = bevelMatSlot;
    slice.firstVertex = static_cast<int>(mesh.verts.size());
    slice.bodyFirstVertex = slice.firstVertex;
    slice.minLocal = {1e9f, 1e9f, 1e9f};
    slice.maxLocal = {-1e9f, -1e9f, -1e9f};

    const float invW = 1.0f / std::max(0.01f, boundsW);
    const float invH = 1.0f / std::max(0.01f, boundsH);

    auto makeV = [&](Vec3 p, Vec3 n, Vec3 sn) -> Vertex {
        p.z += zOffsetAmt;
        slice.minLocal.x = std::min(slice.minLocal.x, p.x);
        slice.minLocal.y = std::min(slice.minLocal.y, p.y);
        slice.minLocal.z = std::min(slice.minLocal.z, p.z);
        slice.maxLocal.x = std::max(slice.maxLocal.x, p.x);
        slice.maxLocal.y = std::max(slice.maxLocal.y, p.y);
        slice.maxLocal.z = std::max(slice.maxLocal.z, p.z);
        return MakeMeshVert(p, n, sn, invW, invH, isSlab, slabMinX, slabMinY);
    };

    const bool hasBevel = (bevelSegs > 0 && bevelW > 1e-6f);
    float effBevelZ = hasBevel ? bevelZ : 0.0f;
    if (hasBevel && std::fabs(effBevelZ) < 1e-4f) {
        effBevelZ = (effBevelZ >= 0.0f) ? 1e-4f : -1e-4f;
    }
    const float capZ = halfD + effBevelZ;
    const float wallZ = halfD;

    // 1) Body triangles first: Front & Back caps (unless outlineOnly with rim) + Side walls
    const bool buildCaps = !outlineOnly || (!hasBevel && wallZ <= 1e-6f);
    if (buildCaps) {
        for (int ri = 0; ri < static_cast<int>(rings.size()); ++ri) {
            if (rings[static_cast<size_t>(ri)].isHole) continue;
            std::vector<const std::vector<Vec2>*> childHoles;
            for (int hj = 0; hj < static_cast<int>(rings.size()); ++hj) {
                if (rings[static_cast<size_t>(hj)].isHole && rings[static_cast<size_t>(hj)].parentOuter == ri) {
                    childHoles.push_back(&rings[static_cast<size_t>(hj)].pts);
                }
            }
            const std::vector<Vec2> merged = BridgeOuterAndHoles(rings[static_cast<size_t>(ri)].pts, childHoles);
            std::vector<std::array<Vec2, 3>> tris;
            EarClipPolygon(merged, tris);
            for (const auto& t : tris) {
                const Vec3 fn{0.0f, 0.0f, 1.0f};
                const Vec3 bn{0.0f, 0.0f, -1.0f};
                PushTri(mesh.verts,
                        makeV({t[0].x, t[0].y, capZ}, fn, fn),
                        makeV({t[1].x, t[1].y, capZ}, fn, fn),
                        makeV({t[2].x, t[2].y, capZ}, fn, fn));
                PushTri(mesh.verts,
                        makeV({t[0].x, t[0].y, -capZ}, bn, bn),
                        makeV({t[2].x, t[2].y, -capZ}, bn, bn),
                        makeV({t[1].x, t[1].y, -capZ}, bn, bn));
            }
        }
    }

    // Precompute per-ring safe bevel miters and smooth edge normals
    struct RingMiters {
        std::vector<Vec2> miters;
        std::vector<Vec2> edgeNormals;
    };
    std::vector<RingMiters> ringData(rings.size());
    for (size_t ri = 0u; ri < rings.size(); ++ri) {
        const auto& pts = rings[ri].pts;
        const size_t n = pts.size();
        ringData[ri].miters = ComputeSafeBevelMiters(pts, hasBevel ? bevelW : 0.0f, rings[ri].isHole);
        ringData[ri].edgeNormals.resize(n);
        for (size_t i = 0u; i < n; ++i) {
            const Vec2 edgeT = Norm2(pts[(i + 1u) % n] - pts[i]);
            ringData[ri].edgeNormals[i] = {edgeT.y, -edgeT.x};
        }
    }

    // Side walls (part of body)
    const float shoulderR = hasBevel ? bevelW : 0.0f;
    if (wallZ > 1e-6f) {
        for (size_t ri = 0u; ri < rings.size(); ++ri) {
            const auto& pts = rings[ri].pts;
            const auto& miters = ringData[ri].miters;
            const auto& edgeNormals = ringData[ri].edgeNormals;
            const size_t n = pts.size();
            for (size_t i = 0u; i < n; ++i) {
                const size_t iPrev = (i + n - 1u) % n;
                const size_t iNext = (i + 1u) % n;
                const Vec2 p0 = pts[i] + miters[i] * shoulderR;
                const Vec2 p1 = pts[iNext] + miters[iNext] * shoulderR;
                const Vec2 edgeT = Norm2(p1 - p0);
                const Vec2 edgeN{edgeT.y, -edgeT.x};
                const Vec2 vn0 = (Dot2(edgeNormals[iPrev], edgeN) > 0.25f) ? Norm2(edgeNormals[iPrev] + edgeN) : edgeN;
                const Vec2 vn1 = (Dot2(edgeN, edgeNormals[iNext]) > 0.25f) ? Norm2(edgeN + edgeNormals[iNext]) : edgeN;
                const Vec3 sideN0{vn0.x, vn0.y, 0.0f};
                const Vec3 sideN1{vn1.x, vn1.y, 0.0f};

                const Vertex vf0 = makeV({p0.x, p0.y, wallZ}, sideN0, sideN0);
                const Vertex vf1 = makeV({p1.x, p1.y, wallZ}, sideN1, sideN1);
                const Vertex vb0 = makeV({p0.x, p0.y, -wallZ}, sideN0, sideN0);
                const Vertex vb1 = makeV({p1.x, p1.y, -wallZ}, sideN1, sideN1);

                PushTri(mesh.verts, vf0, vb0, vb1);
                PushTri(mesh.verts, vf0, vb1, vf1);
            }
        }
    }

    slice.bodyVertexCount = static_cast<int>(mesh.verts.size()) - slice.bodyFirstVertex;
    slice.bevelFirstVertex = static_cast<int>(mesh.verts.size());

    // 2) Bevel triangles (contiguous after body so bevelColor can tint bevels cleanly)
    if (hasBevel) {
        struct ProfileStep {
            float r = 0.0f;
            float dz = 0.0f;
            float nr = 0.0f;
            float nz = 1.0f;
        };
        std::vector<ProfileStep> profile(static_cast<size_t>(bevelSegs) + 1u);
        const float c = ClampF(bevelCurve, -1.0f, 1.0f);
        for (int s = 0; s <= bevelSegs; ++s) {
            const float u = static_cast<float>(s) / static_cast<float>(bevelSegs);
            const float ang = u * (kPi * 0.5f);
            float rNorm = u;
            float zNorm = 1.0f - u;
            if (c >= 0.0f) {
                rNorm = rNorm + c * (std::sin(ang) - rNorm);
                zNorm = zNorm + c * (std::cos(ang) - zNorm);
            } else {
                rNorm = rNorm + (-c) * ((1.0f - std::cos(ang)) - rNorm);
                zNorm = zNorm + (-c) * ((1.0f - std::sin(ang)) - zNorm);
            }
            profile[static_cast<size_t>(s)].r = rNorm * bevelW;
            profile[static_cast<size_t>(s)].dz = zNorm * effBevelZ;
        }
        for (int s = 0; s <= bevelSegs; ++s) {
            const int sPrev = std::max(0, s - 1);
            const int sNext = std::min(bevelSegs, s + 1);
            const float dr = profile[static_cast<size_t>(sNext)].r - profile[static_cast<size_t>(sPrev)].r;
            const float dz = profile[static_cast<size_t>(sNext)].dz - profile[static_cast<size_t>(sPrev)].dz;
            const float l = std::hypot(dr, dz);
            if (l > 1e-8f) {
                profile[static_cast<size_t>(s)].nr = -dz / l;
                profile[static_cast<size_t>(s)].nz = dr / l;
            } else {
                profile[static_cast<size_t>(s)].nr = 0.7071f;
                profile[static_cast<size_t>(s)].nz = 0.7071f;
            }
        }

        for (size_t ri = 0u; ri < rings.size(); ++ri) {
            const auto& pts = rings[ri].pts;
            const auto& miters = ringData[ri].miters;
            const auto& edgeNormals = ringData[ri].edgeNormals;
            const size_t n = pts.size();
            for (size_t i = 0u; i < n; ++i) {
                const size_t iPrev = (i + n - 1u) % n;
                const size_t iNext = (i + 1u) % n;
                const Vec2 p0 = pts[i];
                const Vec2 p1 = pts[iNext];
                const Vec2 m0 = miters[i];
                const Vec2 m1 = miters[iNext];
                const Vec2 edgeN = edgeNormals[i];
                const Vec2 vn0 = (Dot2(edgeNormals[iPrev], edgeN) > 0.25f) ? Norm2(edgeNormals[iPrev] + edgeN) : edgeN;
                const Vec2 vn1 = (Dot2(edgeN, edgeNormals[iNext]) > 0.25f) ? Norm2(edgeN + edgeNormals[iNext]) : edgeN;

                for (int s = 0; s < bevelSegs; ++s) {
                    const ProfileStep& ps0 = profile[static_cast<size_t>(s)];
                    const ProfileStep& ps1 = profile[static_cast<size_t>(s + 1)];
                    const Vec2 q00 = p0 + m0 * ps0.r;
                    const Vec2 q10 = p1 + m1 * ps0.r;
                    const Vec2 q01 = p0 + m0 * ps1.r;
                    const Vec2 q11 = p1 + m1 * ps1.r;

                    const Vec3 nF00 = Norm3({vn0.x * ps0.nr, vn0.y * ps0.nr, ps0.nz});
                    const Vec3 nF10 = Norm3({vn1.x * ps0.nr, vn1.y * ps0.nr, ps0.nz});
                    const Vec3 nF01 = Norm3({vn0.x * ps1.nr, vn0.y * ps1.nr, ps1.nz});
                    const Vec3 nF11 = Norm3({vn1.x * ps1.nr, vn1.y * ps1.nr, ps1.nz});

                    const Vertex f00 = makeV({q00.x, q00.y, wallZ + ps0.dz}, nF00, nF00);
                    const Vertex f10 = makeV({q10.x, q10.y, wallZ + ps0.dz}, nF10, nF10);
                    const Vertex f01 = makeV({q01.x, q01.y, wallZ + ps1.dz}, nF01, nF01);
                    const Vertex f11 = makeV({q11.x, q11.y, wallZ + ps1.dz}, nF11, nF11);
                    PushTri(mesh.verts, f00, f01, f11);
                    PushTri(mesh.verts, f00, f11, f10);

                    const Vec3 nB00 = Norm3({vn0.x * ps0.nr, vn0.y * ps0.nr, -ps0.nz});
                    const Vec3 nB10 = Norm3({vn1.x * ps0.nr, vn1.y * ps0.nr, -ps0.nz});
                    const Vec3 nB01 = Norm3({vn0.x * ps1.nr, vn0.y * ps1.nr, -ps1.nz});
                    const Vec3 nB11 = Norm3({vn1.x * ps1.nr, vn1.y * ps1.nr, -ps1.nz});

                    const Vertex b00 = makeV({q00.x, q00.y, -(wallZ + ps0.dz)}, nB00, nB00);
                    const Vertex b10 = makeV({q10.x, q10.y, -(wallZ + ps0.dz)}, nB10, nB10);
                    const Vertex b01 = makeV({q01.x, q01.y, -(wallZ + ps1.dz)}, nB01, nB01);
                    const Vertex b11 = makeV({q11.x, q11.y, -(wallZ + ps1.dz)}, nB11, nB11);
                    PushTri(mesh.verts, b00, b11, b01);
                    PushTri(mesh.verts, b00, b10, b11);
                }
            }
        }
    }

    slice.bevelVertexCount = static_cast<int>(mesh.verts.size()) - slice.bevelFirstVertex;
    slice.vertexCount = static_cast<int>(mesh.verts.size()) - slice.firstVertex;
    if (slice.vertexCount > 0) {
        mesh.slices.push_back(slice);
    }
}

std::unique_ptr<BaseMesh> BuildBaseMesh(
    const Element3dGeometryInput& input,
    float aspect,
    const std::vector<ResolvedBevelCopy>& copies) {
    auto mesh = std::make_unique<BaseMesh>();
    const bool useOutlines = input.hasOutlines && !input.glyphs.empty();
    const float refH = useOutlines ? std::max(0.12f, input.refGlyphH) : 1.0f;
    mesh->refGlyphH = refH;

    auto appendForCopy = [&](const Element3dGlyphOutline& g, int glyphIdx, int copyIdx, const ResolvedBevelCopy& cp,
                             float bw, float bh, bool isSlab, float slabMinX, float slabMinY) {
        const float halfD = std::max(0.002f, cp.extrude * 0.11f * refH);
        const float rawBevelW = std::max(0.0f, cp.bevelSize * 0.0175f * refH);
        const float bevelW = std::min(rawBevelW, refH * 0.18f);
        const float bevelZ = ClampF(cp.bevelDepth * 0.0175f * refH, -halfD * 0.85f, halfD * 2.5f);
        const float expandAmt = ClampF(cp.expand * 0.012f * refH, -refH * 0.12f, refH * 0.35f);
        const float zOffsetAmt = cp.zOffset * 0.22f * refH;
        AppendGlyphGeometry(
            *mesh, g, glyphIdx, copyIdx, cp.materialSlot, cp.bevelMatSlot,
            bw, bh, halfD, zOffsetAmt, expandAmt, bevelW, bevelZ, cp.bevelCurve, cp.bevelSegs,
            cp.outline, isSlab, slabMinX, slabMinY);
    };

    if (useOutlines) {
        mesh->isRasterSlab = false;
        const float bw = std::max(0.05f, input.boundsW);
        const float bh = std::max(0.05f, input.boundsH);
        mesh->glyphCount = static_cast<int>(input.glyphs.size());
        for (size_t ci = 0u; ci < copies.size(); ++ci) {
            const int copyIdx = static_cast<int>(ci);
            for (size_t gi = 0u; gi < input.glyphs.size(); ++gi) {
                appendForCopy(input.glyphs[gi], static_cast<int>(gi), copyIdx, copies[ci], bw, bh, false, 0.0f, 0.0f);
            }
        }
    }

    if (mesh->slices.empty()) {
        mesh->isRasterSlab = true;
        mesh->glyphCount = 1;
        const float hw = ClampF(aspect * 0.65f, 0.2f, 2.5f);
        const float hh = 0.65f;
        Element3dGlyphOutline slab;
        slab.centroid = {0.0f, 0.0f};
        Element3dContour rect;
        rect.pts = {{-hw, -hh}, {hw, -hh}, {hw, hh}, {-hw, hh}};
        slab.contours.push_back(std::move(rect));
        for (size_t ci = 0u; ci < copies.size(); ++ci) {
            appendForCopy(slab, 0, static_cast<int>(ci), copies[ci], hw * 2.0f, hh * 2.0f, true, -hw, -hh);
        }
    }

    if (!mesh->slices.empty()) {
        Vec3 minB{1e9f, 1e9f, 1e9f};
        Vec3 maxB{-1e9f, -1e9f, -1e9f};
        for (const auto& s : mesh->slices) {
            minB.x = std::min(minB.x, s.minLocal.x);
            minB.y = std::min(minB.y, s.minLocal.y);
            minB.z = std::min(minB.z, s.minLocal.z);
            maxB.x = std::max(maxB.x, s.maxLocal.x);
            maxB.y = std::max(maxB.y, s.maxLocal.y);
            maxB.z = std::max(maxB.z, s.maxLocal.z);
        }
        mesh->groupCenter = {(minB.x + maxB.x) * 0.5f, (minB.y + maxB.y) * 0.5f, (minB.z + maxB.z) * 0.5f};
        mesh->halfW = std::max(0.05f, (maxB.x - minB.x) * 0.5f);
        mesh->halfH = std::max(0.05f, (maxB.y - minB.y) * 0.5f);
        mesh->halfD = std::max(0.01f, (maxB.z - minB.z) * 0.5f);
    }
    return mesh;
}

// Subdivide triangle-list vertex range for smooth deformar.vert twist/bend/taper/noise
void SubdivideTriangleListRange(std::vector<Vertex>& verts, float maxEdge) {
    if (maxEdge <= 1e-4f || verts.size() < 3u || verts.size() >= kMaxDeformVerts) return;
    const float maxEdgeSq = maxEdge * maxEdge;
    auto lerpVert = [](const Vertex& a, const Vertex& b) -> Vertex {
        Vertex m;
        m.px = 0.5f * (a.px + b.px);
        m.py = 0.5f * (a.py + b.py);
        m.pz = 0.5f * (a.pz + b.pz);
        m.u = 0.5f * (a.u + b.u);
        m.v = 0.5f * (a.v + b.v);
        const Vec3 nn = Norm3({a.nx + b.nx, a.ny + b.ny, a.nz + b.nz});
        const Vec3 sn = Norm3({a.snx + b.snx, a.sny + b.sny, a.snz + b.snz}, nn);
        m.nx = nn.x; m.ny = nn.y; m.nz = nn.z;
        m.snx = sn.x; m.sny = sn.y; m.snz = sn.z;
        const Vec3 ref = (std::fabs(nn.y) < 0.9f) ? Vec3{0.0f, 1.0f, 0.0f} : Vec3{1.0f, 0.0f, 0.0f};
        const Vec3 tg = Norm3(Cross3(ref, nn), {1.0f, 0.0f, 0.0f});
        m.tx = tg.x; m.ty = tg.y; m.tz = tg.z; m.tw = 1.0f;
        return m;
    };

    for (int pass = 0; pass < 2; ++pass) {
        std::vector<Vertex> next;
        next.reserve(verts.size() * 2u);
        bool anySplit = false;
        for (size_t i = 0u; i + 2u < verts.size(); i += 3u) {
            const Vertex& v0 = verts[i];
            const Vertex& v1 = verts[i + 1u];
            const Vertex& v2 = verts[i + 2u];
            const float d01 = (v1.px - v0.px) * (v1.px - v0.px) + (v1.py - v0.py) * (v1.py - v0.py) + (v1.pz - v0.pz) * (v1.pz - v0.pz);
            const float d12 = (v2.px - v1.px) * (v2.px - v1.px) + (v2.py - v1.py) * (v2.py - v1.py) + (v2.pz - v1.pz) * (v2.pz - v1.pz);
            const float d20 = (v0.px - v2.px) * (v0.px - v2.px) + (v0.py - v2.py) * (v0.py - v2.py) + (v0.pz - v2.pz) * (v0.pz - v2.pz);
            if ((d01 > maxEdgeSq || d12 > maxEdgeSq || d20 > maxEdgeSq) && next.size() + 12u < kMaxDeformVerts) {
                const Vertex m01 = lerpVert(v0, v1);
                const Vertex m12 = lerpVert(v1, v2);
                const Vertex m20 = lerpVert(v2, v0);
                PushTri(next, v0, m01, m20);
                PushTri(next, m01, v1, m12);
                PushTri(next, m20, m12, v2);
                PushTri(next, m01, m12, m20);
                anySplit = true;
            } else {
                PushTri(next, v0, v1, v2);
            }
        }
        verts = std::move(next);
        if (!anySplit) break;
    }
}

// ---------- Multi-Object & Animation Engine + Deform Structures ----------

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
    uint32_t seed = 5000u;
};

struct AnimEngineParams {
    bool enabled = false;
    int startGroup = 0;
    int finishGroup = 1;
    float animationPct = 0.0f;
    int type = 0; // 0=Directional, 1=Radial, 2=Random
    float smoothness = 50.0f;
    float randomness = 0.0f;
    float ease = 50.0f;
    bool disconnect = false;
    uint32_t seed = 5000u;
};

float EvalAeEase(float t, float easePct) {
    t = ClampF(t, 0.0f, 1.0f);
    const float e = ClampF(easePct * 0.01f, 0.0f, 1.0f);
    if (e <= 1e-4f) return t;
    const float cubic = t * t * (3.0f - 2.0f * t);
    if (e <= 0.5f) {
        const float w = e * 2.0f;
        return t + (cubic - t) * w;
    }
    const float quintic = t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f);
    const float w = (e - 0.5f) * 2.0f;
    return cubic + (quintic - cubic) * w;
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

bool DeformHasEffect(const DeformParams& d) {
    if (!d.enabled) return false;
    const bool hasTwist = d.twistEnabled &&
        (std::fabs(d.twistXDeg) > 1e-3f || std::fabs(d.twistYDeg) > 1e-3f || std::fabs(d.twistZDeg) > 1e-3f);
    const bool hasBend = d.bendEnabled && std::fabs(d.bendAngleDeg) > 1e-3f;
    const bool hasTaper = d.taperEnabled && (std::fabs(d.taperAmount) > 1e-3f || std::fabs(d.taperCurve) > 1e-3f);
    const bool hasNoise = d.noiseEnabled && std::fabs(d.noiseIntensity) > 1e-3f;
    return hasTwist || hasBend || hasTaper || hasNoise;
}

void DeformMeshCpuFallback(const std::vector<Vertex>& src, const DeformParams& d, float halfW, float halfH, float halfD, std::vector<Vertex>& dst) {
    dst = src;
    if (!DeformHasEffect(d)) return;
    const float invW = 1.0f / std::max(0.01f, halfW);
    const float invH = 1.0f / std::max(0.01f, halfH);
    const float invD = 1.0f / std::max(0.01f, halfD);
    for (Vertex& v : dst) {
        if (d.noiseEnabled && std::fabs(d.noiseIntensity) > 1e-3f) {
            const float freq = (d.noiseMethod == 1 ? 1.6f : 1.0f) * (100.0f / std::max(1.0f, d.noiseScale));
            const float amp = d.noiseIntensity * 0.002f * std::max(halfH, 0.25f);
            const Vec3 n = EvalSmoothNoise3D({v.px * freq, v.py * freq, v.pz * freq}, d.noiseEvolutionDeg * kDegToRad);
            v.px += n.x * amp;
            v.py += n.y * amp;
            if (d.noiseMethod != 1) v.pz += n.z * amp;
        }
        if (d.taperEnabled && (std::fabs(d.taperAmount) > 1e-3f || std::fabs(d.taperCurve) > 1e-3f)) {
            const float yNorm = ClampF(v.py * invH, -1.0f, 1.0f);
            const float s = d.taperSymmetrical ? std::fabs(yNorm) : (yNorm + 1.0f) * 0.5f;
            const float intensity = s * d.taperAmount + std::sin(s * kPi) * d.taperCurve;
            const float sc = std::max(0.02f, 1.0f + intensity);
            v.px *= sc;
            v.pz *= sc;
        }
        if (d.twistEnabled) {
            const float ax = (v.px * invW) * d.twistXDeg * kDegToRad;
            const float ay = (v.py * invH) * d.twistYDeg * kDegToRad;
            const float az = (v.pz * invD) * d.twistZDeg * kDegToRad;
            if (std::fabs(ax) > 1e-5f) {
                const float c = std::cos(ax), s = std::sin(ax);
                const float ny = v.py * c - v.pz * s, nz = v.py * s + v.pz * c;
                v.py = ny; v.pz = nz;
                const float nny = v.ny * c - v.nz * s, nnz = v.ny * s + v.nz * c;
                v.ny = nny; v.nz = nnz;
            }
            if (std::fabs(ay) > 1e-5f) {
                const float c = std::cos(ay), s = std::sin(ay);
                const float nx = v.px * c + v.pz * s, nz = -v.px * s + v.pz * c;
                v.px = nx; v.pz = nz;
                const float nnx = v.nx * c + v.nz * s, nnz = -v.nx * s + v.nz * c;
                v.nx = nnx; v.nz = nnz;
            }
            if (std::fabs(az) > 1e-5f) {
                const float c = std::cos(az), s = std::sin(az);
                const float nx = v.px * c - v.py * s, ny = v.px * s + v.py * c;
                v.px = nx; v.py = ny;
                const float nnx = v.nx * c - v.ny * s, nny = v.nx * s + v.ny * c;
                v.nx = nnx; v.ny = nny;
            }
        }
        if (d.bendEnabled && std::fabs(d.bendAngleDeg) > 1e-3f) {
            const float ang = d.bendAngleDeg * kDegToRad;
            const float dir = d.bendDirectionDeg * kDegToRad;
            const float cd = std::cos(dir), sd = std::sin(dir);
            const float span = (d.bendAxis == 1) ? halfH : ((d.bendAxis == 2) ? halfD : halfW);
            const float coord = (d.bendAxis == 1) ? v.py : ((d.bendAxis == 2) ? v.pz : v.px);
            const float u = d.bendCenter ? coord : (coord + span);
            const float r = std::max(span, 0.1f) / ang;
            const float phi = u / r;
            const float vx = v.px, vy = v.py, vz = v.pz;
            const float w = (-vx * sd + vz * cd);
            const float rEff = r - w;
            if (d.bendAxis == 1) {
                v.py = rEff * std::sin(phi) - (d.bendCenter ? 0.0f : span);
                v.pz = r - rEff * std::cos(phi);
                v.px = vx * cd + vy * sd * 0.0f + vx * (1.0f - cd) * 0.0f;
            } else {
                v.px = rEff * std::sin(phi) - (d.bendCenter ? 0.0f : span);
                v.pz = r - rEff * std::cos(phi);
            }
        }
    }
}

void ComputeShadowMatrices(Vec3 lightDir, float boundRadius, Mat4& outView, Mat4& outProj, Mat4& outShadowMatrix) {
    const Vec3 d = Norm3(lightDir, {-0.4f, 0.6f, 0.7f});
    const float r = std::max(0.5f, boundRadius);
    const Vec3 eye = d * (r * 3.0f);
    const Vec3 up = (std::fabs(d.y) > 0.9f) ? Vec3{0.0f, 0.0f, 1.0f} : Vec3{0.0f, 1.0f, 0.0f};
    outView = Mat4::LookAt(eye, {0.0f, 0.0f, 0.0f}, up);
    outProj = Mat4::Ortho(-r * 1.4f, r * 1.4f, -r * 1.4f, r * 1.4f, 0.1f, r * 6.0f);
    Mat4 bias = Mat4::Identity();
    bias.m[0] = 0.5f;  bias.m[5] = 0.5f;  bias.m[10] = 0.5f;
    bias.m[12] = 0.5f; bias.m[13] = 0.5f; bias.m[14] = 0.5f;
    outShadowMatrix = bias * outProj * outView;
}

// ---------- OpenGL ES 3.00 Helpers & Context State ----------

bool HasGlExtension(const char* name) {
    if (!name) return false;
    GLint numExt = 0;
    glGetIntegerv(GL_NUM_EXTENSIONS, &numExt);
    for (GLint i = 0; i < numExt; ++i) {
        const char* ext = reinterpret_cast<const char*>(glGetStringi(GL_EXTENSIONS, static_cast<GLuint>(i)));
        if (ext && std::strcmp(ext, name) == 0) return true;
    }
    return false;
}

GLuint CompileShader(GLenum type, const char* src, const char* label) {
    GLuint sh = glCreateShader(type);
    if (!sh) return 0;
    glShaderSource(sh, 1, &src, nullptr);
    glCompileShader(sh);
    GLint ok = 0;
    glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char logBuf[512];
        glGetShaderInfoLog(sh, sizeof(logBuf), nullptr, logBuf);
        E3D_LOGE("Shader compile failed (%s): %s", label ? label : "?", logBuf);
        glDeleteShader(sh);
        return 0;
    }
    return sh;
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
        char logBuf[512];
        glGetProgramInfoLog(prog, sizeof(logBuf), nullptr, logBuf);
        E3D_LOGE("Program link failed (%s): %s", label ? label : "?", logBuf);
        glDeleteProgram(prog);
        return 0;
    }
    return prog;
}

GLuint LinkTransformFeedbackProgram(const char* vertSrc, const char* fragSrc) {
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
        char logBuf[512];
        glGetProgramInfoLog(prog, sizeof(logBuf), nullptr, logBuf);
        E3D_LOGE("TransformFeedback link failed: %s", logBuf);
        glDeleteProgram(prog);
        return 0;
    }
    return prog;
}

void BindUboSlots(GLuint prog) {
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

void SetUniform1i(GLuint prog, const char* name, int v) {
    const GLint loc = glGetUniformLocation(prog, name);
    if (loc >= 0) glUniform1i(loc, v);
}

void SetUniform1f(GLuint prog, const char* name, float v) {
    const GLint loc = glGetUniformLocation(prog, name);
    if (loc >= 0) glUniform1f(loc, v);
}

void SetUniform2f(GLuint prog, const char* name, float x, float y) {
    const GLint loc = glGetUniformLocation(prog, name);
    if (loc >= 0) glUniform2f(loc, x, y);
}

void SetUniform3f(GLuint prog, const char* name, float x, float y, float z) {
    const GLint loc = glGetUniformLocation(prog, name);
    if (loc >= 0) glUniform3f(loc, x, y, z);
}

void SetUniform4f(GLuint prog, const char* name, float x, float y, float z, float w) {
    const GLint loc = glGetUniformLocation(prog, name);
    if (loc >= 0) glUniform4f(loc, x, y, z, w);
}

void BindTexUnit2D(int unit, GLuint tex) {
    glActiveTexture(GL_TEXTURE0 + static_cast<GLenum>(unit));
    glBindTexture(GL_TEXTURE_2D, tex);
}

void DrawFullscreenQuad(GLuint prog, GLuint vao, GLuint vbo) {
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

void BindMeshAttribs(GLuint prog, GLuint vao, GLuint vbo, GLsizei stride) {
    glBindVertexArray(vao);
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
}

struct ScopedGlState {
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

    ScopedGlState() {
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

    ~ScopedGlState() {
        glDisable(GL_RASTERIZER_DISCARD);
        glDisable(GL_DEPTH_TEST);
        glDisable(GL_CULL_FACE);
        glDisable(GL_STENCIL_TEST);
        glDepthMask(GL_TRUE);
        glDepthFunc(static_cast<GLenum>(prevDepthFunc));
        glCullFace(static_cast<GLenum>(prevCullMode));
        glFrontFace(static_cast<GLenum>(prevFrontFace));
        if (prevBlend) glEnable(GL_BLEND); else glDisable(GL_BLEND);
        if (prevScissor) glEnable(GL_SCISSOR_TEST); else glDisable(GL_SCISSOR_TEST);
        glBindBufferBase(GL_TRANSFORM_FEEDBACK_BUFFER, 0, 0);
        glBindBuffer(GL_TRANSFORM_FEEDBACK_BUFFER, 0);
        for (int u = 0; u <= 8; ++u) {
            glActiveTexture(GL_TEXTURE0 + static_cast<GLenum>(u));
            glBindTexture(GL_TEXTURE_2D, 0);
            glBindTexture(GL_TEXTURE_CUBE_MAP, 0);
            glBindTexture(GL_TEXTURE_2D_ARRAY, 0);
        }
        glActiveTexture(static_cast<GLenum>(prevActiveTex));
        glBindVertexArray(static_cast<GLuint>(prevVao));
        glBindBuffer(GL_ARRAY_BUFFER, static_cast<GLuint>(prevArrayBuf));
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLuint>(prevElemBuf));
        glUseProgram(static_cast<GLuint>(prevProg));
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(prevDrawFbo));
        glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(prevReadFbo));
        glViewport(prevViewport[0], prevViewport[1], prevViewport[2], prevViewport[3]);
    }
};

struct CachedGpuMesh {
    std::unique_ptr<BaseMesh> base;
    GLuint vbo = 0;
    uint64_t lastUsedSeq = 0;
};

struct Element3dContextState {
    std::mutex mutex;

    bool assetsAttempted = false;
    bool assetsOk = false;
    std::vector<LightPreset> lightPresets;
    EmsDefaults emsDefaults{};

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
    GLuint pEnvCopy = 0;
    GLuint pResolve = 0;
    bool deformOk = false;
    bool sombraOk = false;
    bool ssaoOk = false;
    bool iblOk = false;

    bool hasFloatColorBuf = false;
    bool hasHalfFloatColorBuf = false;

    GLuint quadVao = 0;
    GLuint quadVbo = 0;
    GLuint srcVao = 0;
    GLuint dynSrcVbo = 0;
    GLsizeiptr dynSrcCap = 0;
    GLuint deformVbo = 0;
    GLsizeiptr deformCap = 0;
    GLuint renderVao = 0;
    GLuint shadowVao = 0;
    GLuint normalVao = 0;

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

    GLuint shadowFbo = 0;
    GLuint shadowTexArray = 0;
    GLuint shadowDepthRbo = 0;
    bool shadowFboAttempted = false;
    bool shadowFboOk = false;

    GLuint normalFbo = 0;
    GLuint normalTex = 0;
    GLuint normalDepthRbo = 0;
    GLuint ssaoFbo = 0;
    GLuint ssaoTex = 0;
    GLuint ssaoBlurHFbo = 0;
    GLuint ssaoBlurHTex = 0;
    GLuint ssaoBlurVFbo = 0;
    GLuint ssaoBlurVTex = 0;
    int ssaoW = 0;
    int ssaoH = 0;
    bool ssaoFailed = false;

    GLuint msaaFbo = 0;
    GLuint msaaColorRbo = 0;
    GLuint msaaDepthRbo = 0;
    GLuint resolveFbo = 0;
    GLuint resolveTex = 0;
    int fboW = 0;
    int fboH = 0;
    int fboSamples = 0;

    GLuint iblFbo = 0;
    GLuint iblRawCubeTex = 0;
    GLuint iblCubeTex = 0;
    bool iblCubeIsHalfFloat = false;
    GLuint iblSamplesTex = 0;
    GLuint iblEnvTex = 0;
    int iblEnvW = 0;
    int iblEnvH = 0;
    bool iblEnvIsCustom = false;
    int iblCachedPreset = -1;
    bool iblReady = false;

    std::unordered_map<uint64_t, CachedGpuMesh> meshCache;
    uint64_t meshSeq = 0;

    uint64_t cachedSceneDataHash = 0;
    std::string cachedSceneDataStr;
    EmsSceneData cachedEmsScene{};
};

std::mutex& ContextMapMutex() {
    static std::mutex m;
    return m;
}

std::unordered_map<EGLContext, std::unique_ptr<Element3dContextState>>& ContextMap() {
    static std::unordered_map<EGLContext, std::unique_ptr<Element3dContextState>> map;
    return map;
}

Element3dContextState& GetContextState() {
    EGLContext ctx = eglGetCurrentContext();
    std::lock_guard<std::mutex> lock(ContextMapMutex());
    auto& ptr = ContextMap()[ctx];
    if (!ptr) ptr = std::make_unique<Element3dContextState>();
    return *ptr;
}

Element3dContextState* FindContextState() {
    EGLContext ctx = eglGetCurrentContext();
    std::lock_guard<std::mutex> lock(ContextMapMutex());
    auto it = ContextMap().find(ctx);
    return it != ContextMap().end() ? it->second.get() : nullptr;
}

void DelTex(GLuint& id) { if (id) { glDeleteTextures(1, &id); id = 0; } }
void DelRbo(GLuint& id) { if (id) { glDeleteRenderbuffers(1, &id); id = 0; } }
void DelFbo(GLuint& id) { if (id) { glDeleteFramebuffers(1, &id); id = 0; } }
void DelBuf(GLuint& id) { if (id) { glDeleteBuffers(1, &id); id = 0; } }
void DelVao(GLuint& id) { if (id) { glDeleteVertexArrays(1, &id); id = 0; } }
void DelProg(GLuint& id) { if (id) { glDeleteProgram(id); id = 0; } }

void ReleaseRenderFbo(Element3dContextState& st) {
    DelFbo(st.msaaFbo);
    DelRbo(st.msaaColorRbo);
    DelRbo(st.msaaDepthRbo);
    DelFbo(st.resolveFbo);
    DelTex(st.resolveTex);
    st.fboW = 0;
    st.fboH = 0;
    st.fboSamples = 0;
}

void ReleaseSsaoFbos(Element3dContextState& st) {
    DelFbo(st.normalFbo); DelTex(st.normalTex); DelRbo(st.normalDepthRbo);
    DelFbo(st.ssaoFbo); DelTex(st.ssaoTex);
    DelFbo(st.ssaoBlurHFbo); DelTex(st.ssaoBlurHTex);
    DelFbo(st.ssaoBlurVFbo); DelTex(st.ssaoBlurVTex);
    st.ssaoW = 0;
    st.ssaoH = 0;
}

void ReleaseShadowFbo(Element3dContextState& st) {
    DelFbo(st.shadowFbo);
    DelTex(st.shadowTexArray);
    DelRbo(st.shadowDepthRbo);
    st.shadowFboAttempted = false;
    st.shadowFboOk = false;
}

void ReleaseIblResources(Element3dContextState& st) {
    DelFbo(st.iblFbo);
    DelTex(st.iblRawCubeTex);
    DelTex(st.iblCubeTex);
    DelTex(st.iblSamplesTex);
    DelTex(st.iblEnvTex);
    st.iblEnvW = 0;
    st.iblEnvH = 0;
    st.iblEnvIsCustom = false;
    st.iblCachedPreset = -1;
    st.iblReady = false;
}

void DestroyContextState(Element3dContextState& st, bool purgePrograms) {
    std::lock_guard<std::mutex> lock(st.mutex);
    ReleaseRenderFbo(st);
    ReleaseSsaoFbos(st);
    ReleaseShadowFbo(st);
    ReleaseIblResources(st);
    for (auto& kv : st.meshCache) {
        DelBuf(kv.second.vbo);
    }
    st.meshCache.clear();
    DelVao(st.quadVao); DelBuf(st.quadVbo);
    DelVao(st.srcVao);
    DelBuf(st.dynSrcVbo); st.dynSrcCap = 0;
    DelBuf(st.deformVbo); st.deformCap = 0;
    DelVao(st.renderVao);
    DelVao(st.shadowVao);
    DelVao(st.normalVao);
    DelBuf(st.uboShaderState);
    DelBuf(st.uboTransform);
    DelBuf(st.uboModel);
    DelBuf(st.uboMaterial);
    DelBuf(st.uboRender);
    DelBuf(st.uboLights);
    DelTex(st.whiteTex);
    DelTex(st.blackTex);
    DelTex(st.flatNormalTex);
    DelTex(st.zeroAoTex);
    DelTex(st.shadowFallbackTex);
    if (purgePrograms) {
        DelProg(st.pFisico);
        DelProg(st.pStandard);
        DelProg(st.pDeform);
        DelProg(st.pSombra);
        DelProg(st.pNormalPass);
        DelProg(st.pSsao);
        DelProg(st.pSsaoBlur);
        DelProg(st.pIblCubo);
        DelProg(st.pIblFiltro);
        DelProg(st.pEnvCopy);
        DelProg(st.pResolve);
        st.progsAttempted = false;
        st.progsOk = false;
        st.deformOk = false;
        st.sombraOk = false;
        st.ssaoOk = false;
        st.iblOk = false;
    }
}

bool EnsureAssets(Element3dContextState& st) {
    if (st.assetsAttempted) return st.assetsOk;
    st.assetsAttempted = true;

    std::vector<uint8_t> luzBytes;
    if (!ReadAssetBytes("element3d/luzes.bin", luzBytes) ||
        !ParseLuzesBin(luzBytes.data(), luzBytes.size(), st.lightPresets)) {
        E3D_LOGE("Failed to load element3d/luzes.bin");
        return false;
    }

    std::vector<uint8_t> emsBytes;
    if (ReadAssetBytes("element3d/padrao.ems", emsBytes)) {
        ParsePadraoEms(emsBytes.data(), emsBytes.size(), st.emsDefaults);
    }

    st.assetsOk = !st.lightPresets.empty();
    return st.assetsOk;
}

bool EnsurePrograms(Element3dContextState& st) {
    if (st.progsAttempted) return st.progsOk;
    st.progsAttempted = true;

    st.hasFloatColorBuf = HasGlExtension("GL_EXT_color_buffer_float");
    st.hasHalfFloatColorBuf = st.hasFloatColorBuf || HasGlExtension("GL_EXT_color_buffer_half_float");

    auto loadPair = [](const char* vName, const char* fName, const char* label) -> GLuint {
        std::string vSrc, fSrc;
        if (!ReadAssetText(std::string("element3d/") + vName, vSrc) ||
            !ReadAssetText(std::string("element3d/") + fName, fSrc) ||
            vSrc.empty() || fSrc.empty()) {
            E3D_LOGE("Missing Element 3D shader asset: %s / %s", vName, fName);
            return 0;
        }
        return LinkProgram(vSrc.c_str(), fSrc.c_str(), label);
    };

    st.pFisico = loadPair("fisico.vert", "fisico.frag", "element3d/fisico");
    st.pStandard = loadPair("standard.vert", "standard.frag", "element3d/standard");
    if (!st.pFisico && !st.pStandard) return false;
    if (st.pFisico) BindUboSlots(st.pFisico);
    if (st.pStandard) BindUboSlots(st.pStandard);

    std::string defV, defF;
    if (ReadAssetText("element3d/deformar.vert", defV) &&
        ReadAssetText("element3d/deformar.frag", defF) &&
        !defV.empty() && !defF.empty()) {
        st.pDeform = LinkTransformFeedbackProgram(defV.c_str(), defF.c_str());
        st.deformOk = (st.pDeform != 0);
    }

    st.pSombra = loadPair("sombra.vert", "sombra.frag", "element3d/sombra");
    if (st.pSombra) {
        BindUboSlots(st.pSombra);
        st.sombraOk = true;
    }

    st.pNormalPass = loadPair("normal_pass.vert", "normal_pass.frag", "element3d/normal_pass");
    st.pSsao = loadPair("ssao.vert", "ssao.frag", "element3d/ssao");
    st.pSsaoBlur = loadPair("ssao_blur.vert", "ssao_blur.frag", "element3d/ssao_blur");
    if (st.pNormalPass && st.pSsao && st.pSsaoBlur) {
        BindUboSlots(st.pNormalPass);
        st.ssaoOk = true;
    }

    st.pIblCubo = loadPair("ibl.vert", "ibl_cubo.frag", "element3d/ibl_cubo");
    st.pIblFiltro = loadPair("ibl.vert", "ibl_filtro.frag", "element3d/ibl_filtro");

    static constexpr const char* kQuadVert = R"(#version 300 es
precision highp float;
in vec2 inPosition;
in vec2 inTexCoord;
out vec2 vUv;
void main() {
    gl_Position = vec4(inPosition, 0.0, 1.0);
    vUv = inTexCoord;
}
)";
    static constexpr const char* kEnvCopyFrag = R"(#version 300 es
precision highp float;
in vec2 vUv;
out vec4 fragColor;
uniform sampler2D uTex;
void main() {
    vec4 c = texture(uTex, vUv);
    if (c.a > 1e-5) {
        fragColor = vec4(clamp(c.rgb / c.a, 0.0, 1.0), 1.0);
    } else {
        fragColor = vec4(0.0, 0.0, 0.0, 1.0);
    }
}
)";
    static constexpr const char* kResolveFrag = R"(#version 300 es
precision highp float;
in vec2 vUv;
out vec4 fragColor;
uniform sampler2D uTex;
uniform int uUnpremul;
uniform float uOpacity;
void main() {
    vec4 c = texture(uTex, vUv);
    if (uUnpremul != 0) {
        if (c.a > 1e-5) {
            c.rgb = clamp(c.rgb / c.a, 0.0, 1.0);
        } else {
            c = vec4(0.0);
        }
    }
    fragColor = vec4(clamp(c.rgb, 0.0, 1.0), clamp(c.a * uOpacity, 0.0, 1.0));
}
)";
    st.pEnvCopy = LinkProgram(kQuadVert, kEnvCopyFrag, "element3d/env_copy");
    st.pResolve = LinkProgram(kQuadVert, kResolveFrag, "element3d/resolve");
    st.iblOk = (st.pIblCubo != 0 && st.pIblFiltro != 0);
    if (!st.pResolve) return false;

    static constexpr float kQuadVerts[24] = {
        -1.0f, -1.0f, 0.0f, 0.0f,
         1.0f, -1.0f, 1.0f, 0.0f,
         1.0f,  1.0f, 1.0f, 1.0f,
        -1.0f, -1.0f, 0.0f, 0.0f,
         1.0f,  1.0f, 1.0f, 1.0f,
        -1.0f,  1.0f, 0.0f, 1.0f,
    };
    glGenVertexArrays(1, &st.quadVao);
    glGenBuffers(1, &st.quadVbo);
    glBindVertexArray(st.quadVao);
    glBindBuffer(GL_ARRAY_BUFFER, st.quadVbo);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(sizeof(kQuadVerts)), kQuadVerts, GL_STATIC_DRAW);
    glBindVertexArray(0);

    glGenVertexArrays(1, &st.srcVao);
    glGenBuffers(1, &st.dynSrcVbo);
    glGenBuffers(1, &st.deformVbo);
    glGenVertexArrays(1, &st.renderVao);
    glGenVertexArrays(1, &st.shadowVao);
    glGenVertexArrays(1, &st.normalVao);

    auto initUbo = [](GLuint& buf, size_t bytes) {
        glGenBuffers(1, &buf);
        glBindBuffer(GL_UNIFORM_BUFFER, buf);
        glBufferData(GL_UNIFORM_BUFFER, static_cast<GLsizeiptr>(bytes), nullptr, GL_DYNAMIC_DRAW);
    };
    initUbo(st.uboShaderState, sizeof(UboShaderState));
    initUbo(st.uboTransform, sizeof(UboTransformMatrices));
    initUbo(st.uboModel, sizeof(UboModelProperties));
    initUbo(st.uboMaterial, sizeof(UboMaterialProperties));
    initUbo(st.uboRender, sizeof(UboRenderProperties));
    initUbo(st.uboLights, sizeof(UboLights));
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
    make1x1Tex(st.whiteTex, 255, 255, 255, 255);
    make1x1Tex(st.blackTex, 0, 0, 0, 255);
    make1x1Tex(st.flatNormalTex, 128, 128, 255, 255);
    make1x1Tex(st.zeroAoTex, 255, 255, 255, 255);

    const uint8_t oneByte = 255u;
    glGenTextures(1, &st.shadowFallbackTex);
    glBindTexture(GL_TEXTURE_2D_ARRAY, st.shadowFallbackTex);
    glTexImage3D(GL_TEXTURE_2D_ARRAY, 0, GL_R8, 1, 1, 1, 0, GL_RED, GL_UNSIGNED_BYTE, &oneByte);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindTexture(GL_TEXTURE_2D_ARRAY, 0);
    glBindTexture(GL_TEXTURE_2D, 0);

    st.progsOk = true;
    return true;
}

bool AllocateCubeTextures(Element3dContextState& st, bool useHalfFloat) {
    DelTex(st.iblRawCubeTex);
    DelTex(st.iblCubeTex);
    const GLint internalFmt = useHalfFloat ? GL_RGBA16F : GL_RGBA8;
    const GLenum pixType = useHalfFloat ? GL_HALF_FLOAT : GL_UNSIGNED_BYTE;

    glGenTextures(1, &st.iblRawCubeTex);
    glBindTexture(GL_TEXTURE_CUBE_MAP, st.iblRawCubeTex);
    for (int f = 0; f < 6; ++f) {
        glTexImage2D(
            GL_TEXTURE_CUBE_MAP_POSITIVE_X + static_cast<GLenum>(f),
            0, internalFmt, kIblCubeSize, kIblCubeSize, 0, GL_RGBA, pixType, nullptr);
    }
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);

    glGenTextures(1, &st.iblCubeTex);
    glBindTexture(GL_TEXTURE_CUBE_MAP, st.iblCubeTex);
    for (int mip = 0; mip < kIblMipLevels; ++mip) {
        const int dim = std::max(1, kIblCubeSize >> mip);
        for (int f = 0; f < 6; ++f) {
            glTexImage2D(
                GL_TEXTURE_CUBE_MAP_POSITIVE_X + static_cast<GLenum>(f),
                mip, internalFmt, dim, dim, 0, GL_RGBA, pixType, nullptr);
        }
    }
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_BASE_LEVEL, 0);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MAX_LEVEL, kIblMipLevels - 1);
    glBindTexture(GL_TEXTURE_CUBE_MAP, 0);

    glBindFramebuffer(GL_FRAMEBUFFER, st.iblFbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_CUBE_MAP_POSITIVE_X, st.iblRawCubeTex, 0);
    const bool rawOk = (glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_CUBE_MAP_POSITIVE_X, st.iblCubeTex, 0);
    const bool filtOk = (glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_CUBE_MAP_POSITIVE_X, 0, 0);
    if (!rawOk || !filtOk) {
        DelTex(st.iblRawCubeTex);
        DelTex(st.iblCubeTex);
        return false;
    }
    st.iblCubeIsHalfFloat = useHalfFloat;
    return true;
}

bool EnsureIbl(Element3dContextState& st, int envPreset, GLuint customEnvTex) {
    if (!st.iblOk) return false;
    const bool useCustom = (customEnvTex != 0u);
    const int p = ClampI(envPreset, 0, 4);
    if (!useCustom && st.iblReady && !st.iblEnvIsCustom && st.iblCachedPreset == p) {
        return true;
    }

    constexpr int kProcEnvW = 512;
    constexpr int kProcEnvH = 256;
    constexpr int kCustomEnvSz = 512;

    if (!st.iblFbo) glGenFramebuffers(1, &st.iblFbo);

    if (!st.iblSamplesTex) {
        std::vector<float> sampData;
        BuildIblSamplesTable(kIblSamples, kIblMipLevels, sampData);
        glGenTextures(1, &st.iblSamplesTex);
        glBindTexture(GL_TEXTURE_2D, st.iblSamplesTex);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA32F, kIblSamples, kIblMipLevels, 0, GL_RGBA, GL_FLOAT, sampData.data());
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    }

    // Always upload/copy equirectangular environment texture as core GLES 3.00 GL_RGBA8 + GL_LINEAR
    if (useCustom && st.pEnvCopy != 0u) {
        if (!st.iblEnvTex || !st.iblEnvIsCustom || st.iblEnvW != kCustomEnvSz || st.iblEnvH != kCustomEnvSz) {
            if (!st.iblEnvTex) glGenTextures(1, &st.iblEnvTex);
            glBindTexture(GL_TEXTURE_2D, st.iblEnvTex);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, kCustomEnvSz, kCustomEnvSz, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            st.iblEnvW = kCustomEnvSz;
            st.iblEnvH = kCustomEnvSz;
            st.iblEnvIsCustom = true;
        }
        glDisable(GL_DEPTH_TEST);
        glDisable(GL_CULL_FACE);
        glDisable(GL_BLEND);
        glBindFramebuffer(GL_FRAMEBUFFER, st.iblFbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, st.iblEnvTex, 0);
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, 0, 0);
            return false;
        }
        glViewport(0, 0, kCustomEnvSz, kCustomEnvSz);
        glUseProgram(st.pEnvCopy);
        BindTexUnit2D(0, customEnvTex);
        SetUniform1i(st.pEnvCopy, "uTex", 0);
        DrawFullscreenQuad(st.pEnvCopy, st.quadVao, st.quadVbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, 0, 0);
        glBindTexture(GL_TEXTURE_2D, st.iblEnvTex);
        glGenerateMipmap(GL_TEXTURE_2D);
    } else {
        std::vector<uint8_t> envRgba8;
        BuildProceduralEnvEquirectRGBA8(kProcEnvW, kProcEnvH, p, envRgba8);
        if (!st.iblEnvTex) glGenTextures(1, &st.iblEnvTex);
        glBindTexture(GL_TEXTURE_2D, st.iblEnvTex);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, kProcEnvW, kProcEnvH, 0, GL_RGBA, GL_UNSIGNED_BYTE, envRgba8.data());
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        st.iblEnvW = kProcEnvW;
        st.iblEnvH = kProcEnvH;
        st.iblEnvIsCustom = false;
    }

    // Allocate cubemaps: try GL_RGBA16F only if half/float color buffer ext is present & FBO-complete,
    // otherwise cleanly fall back to core GLES 3.00 GL_RGBA8 (never black on Mali/Adreno).
    if (!st.iblRawCubeTex || !st.iblCubeTex) {
        bool cubeOk = false;
        if (st.hasHalfFloatColorBuf) {
            cubeOk = AllocateCubeTextures(st, true);
        }
        if (!cubeOk) {
            cubeOk = AllocateCubeTextures(st, false);
        }
        if (!cubeOk) return false;
    }

    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_BLEND);
    glBindFramebuffer(GL_FRAMEBUFFER, st.iblFbo);
    const auto& bases = GetCubeFaceBases();

    // Pass 1: Equirectangular -> iblRawCubeTex mip 0
    glUseProgram(st.pIblCubo);
    glViewport(0, 0, kIblCubeSize, kIblCubeSize);
    BindTexUnit2D(0, st.iblEnvTex);
    SetUniform1i(st.pIblCubo, "textureSampler", 0);
    for (int f = 0; f < 6; ++f) {
        glFramebufferTexture2D(
            GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
            GL_TEXTURE_CUBE_MAP_POSITIVE_X + static_cast<GLenum>(f), st.iblRawCubeTex, 0);
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
            if (st.iblCubeIsHalfFloat && AllocateCubeTextures(st, false)) {
                glFramebufferTexture2D(
                    GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                    GL_TEXTURE_CUBE_MAP_POSITIVE_X + static_cast<GLenum>(f), st.iblRawCubeTex, 0);
            }
            if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
                return false;
            }
        }
        SetUniform3f(st.pIblCubo, "initialCoord", bases[static_cast<size_t>(f)].init[0], bases[static_cast<size_t>(f)].init[1], bases[static_cast<size_t>(f)].init[2]);
        SetUniform3f(st.pIblCubo, "coordIncX", bases[static_cast<size_t>(f)].dx[0], bases[static_cast<size_t>(f)].dx[1], bases[static_cast<size_t>(f)].dx[2]);
        SetUniform3f(st.pIblCubo, "coordIncY", bases[static_cast<size_t>(f)].dy[0], bases[static_cast<size_t>(f)].dy[1], bases[static_cast<size_t>(f)].dy[2]);
        DrawFullscreenQuad(st.pIblCubo, st.quadVao, st.quadVbo);
    }

    glBindTexture(GL_TEXTURE_CUBE_MAP, st.iblRawCubeTex);
    glGenerateMipmap(GL_TEXTURE_CUBE_MAP);

    // Pass 2: GGX importance-sampled prefilter -> iblCubeTex mips 0..6
    glUseProgram(st.pIblFiltro);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_CUBE_MAP, st.iblRawCubeTex);
    SetUniform1i(st.pIblFiltro, "textureSampler", 0);
    BindTexUnit2D(1, st.iblSamplesTex);
    SetUniform1i(st.pIblFiltro, "samplesSampler", 1);
    const GLint locNumSamples = glGetUniformLocation(st.pIblFiltro, "numSamples");
    const GLint locLayer = glGetUniformLocation(st.pIblFiltro, "roughnessLayer");
    if (locNumSamples >= 0) glUniform1ui(locNumSamples, static_cast<GLuint>(kIblSamples));

    for (int mip = 0; mip < kIblMipLevels; ++mip) {
        const int dim = std::max(1, kIblCubeSize >> mip);
        glViewport(0, 0, dim, dim);
        SetUniform1f(st.pIblFiltro, "sampleLod", static_cast<float>(mip) * 0.75f);
        if (locLayer >= 0) glUniform1ui(locLayer, static_cast<GLuint>(mip));
        for (int f = 0; f < 6; ++f) {
            glFramebufferTexture2D(
                GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                GL_TEXTURE_CUBE_MAP_POSITIVE_X + static_cast<GLenum>(f), st.iblCubeTex, mip);
            if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
                return false;
            }
            SetUniform3f(st.pIblFiltro, "initialCoord", bases[static_cast<size_t>(f)].init[0], bases[static_cast<size_t>(f)].init[1], bases[static_cast<size_t>(f)].init[2]);
            SetUniform3f(st.pIblFiltro, "coordIncX", bases[static_cast<size_t>(f)].dx[0], bases[static_cast<size_t>(f)].dx[1], bases[static_cast<size_t>(f)].dx[2]);
            SetUniform3f(st.pIblFiltro, "coordIncY", bases[static_cast<size_t>(f)].dy[0], bases[static_cast<size_t>(f)].dy[1], bases[static_cast<size_t>(f)].dy[2]);
            DrawFullscreenQuad(st.pIblFiltro, st.quadVao, st.quadVbo);
        }
    }

    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_CUBE_MAP_POSITIVE_X, 0, 0);
    st.iblCachedPreset = useCustom ? -1 : p;
    st.iblReady = true;
    return true;
}

bool EnsureShadowFbo(Element3dContextState& st) {
    if (!st.sombraOk) return false;
    if (st.shadowFboAttempted) return st.shadowFboOk;
    st.shadowFboAttempted = true;
    if (!st.hasHalfFloatColorBuf) return false;

    const GLint internalFmt = st.hasFloatColorBuf ? GL_R32F : GL_R16F;
    const GLenum pixType = st.hasFloatColorBuf ? GL_FLOAT : GL_HALF_FLOAT;

    glGenTextures(1, &st.shadowTexArray);
    glBindTexture(GL_TEXTURE_2D_ARRAY, st.shadowTexArray);
    glTexImage3D(GL_TEXTURE_2D_ARRAY, 0, internalFmt, kShadowMapSize, kShadowMapSize, 1, 0, GL_RED, pixType, nullptr);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindTexture(GL_TEXTURE_2D_ARRAY, 0);

    glGenRenderbuffers(1, &st.shadowDepthRbo);
    glBindRenderbuffer(GL_RENDERBUFFER, st.shadowDepthRbo);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, kShadowMapSize, kShadowMapSize);
    glBindRenderbuffer(GL_RENDERBUFFER, 0);

    glGenFramebuffers(1, &st.shadowFbo);
    glBindFramebuffer(GL_FRAMEBUFFER, st.shadowFbo);
    glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, st.shadowTexArray, 0, 0);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, st.shadowDepthRbo);
    st.shadowFboOk = (glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE);
    if (!st.shadowFboOk) {
        DelFbo(st.shadowFbo);
        DelTex(st.shadowTexArray);
        DelRbo(st.shadowDepthRbo);
    }
    return st.shadowFboOk;
}

bool EnsureNormalAndSsaoFbos(Element3dContextState& st, int w, int h) {
    if (!st.ssaoOk || st.ssaoFailed || !st.hasHalfFloatColorBuf) return false;
    if (st.ssaoW == w && st.ssaoH == h && st.normalFbo && st.ssaoFbo && st.ssaoBlurHFbo && st.ssaoBlurVFbo) {
        return true;
    }
    ReleaseSsaoFbos(st);

    glGenTextures(1, &st.normalTex);
    glBindTexture(GL_TEXTURE_2D, st.normalTex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA16F, w, h, 0, GL_RGBA, GL_HALF_FLOAT, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    glGenRenderbuffers(1, &st.normalDepthRbo);
    glBindRenderbuffer(GL_RENDERBUFFER, st.normalDepthRbo);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, w, h);

    glGenFramebuffers(1, &st.normalFbo);
    glBindFramebuffer(GL_FRAMEBUFFER, st.normalFbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, st.normalTex, 0);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, st.normalDepthRbo);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
        ReleaseSsaoFbos(st);
        st.ssaoFailed = true;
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
        return glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    };
    if (!mkR8Target(st.ssaoFbo, st.ssaoTex) ||
        !mkR8Target(st.ssaoBlurHFbo, st.ssaoBlurHTex) ||
        !mkR8Target(st.ssaoBlurVFbo, st.ssaoBlurVTex)) {
        ReleaseSsaoFbos(st);
        st.ssaoFailed = true;
        return false;
    }
    st.ssaoW = w;
    st.ssaoH = h;
    return true;
}

bool EnsureRenderFbo(Element3dContextState& st, int w, int h) {
    if (st.msaaFbo && st.resolveFbo && st.fboW == w && st.fboH == h) return true;
    ReleaseRenderFbo(st);

    glGenTextures(1, &st.resolveTex);
    glBindTexture(GL_TEXTURE_2D, st.resolveTex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindTexture(GL_TEXTURE_2D, 0);

    glGenFramebuffers(1, &st.resolveFbo);
    glBindFramebuffer(GL_FRAMEBUFFER, st.resolveFbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, st.resolveTex, 0);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
        ReleaseRenderFbo(st);
        return false;
    }

    GLint maxSamples = 0;
    glGetIntegerv(GL_MAX_SAMPLES, &maxSamples);
    const int trySamples[2] = {std::min<int>(4, std::max<int>(0, maxSamples)), 0};
    for (int s : trySamples) {
        if (s == 1) continue;
        glGenFramebuffers(1, &st.msaaFbo);
        glGenRenderbuffers(1, &st.msaaColorRbo);
        glGenRenderbuffers(1, &st.msaaDepthRbo);

        glBindRenderbuffer(GL_RENDERBUFFER, st.msaaColorRbo);
        if (s > 1) {
            glRenderbufferStorageMultisample(GL_RENDERBUFFER, s, GL_RGBA8, w, h);
        } else {
            glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, w, h);
        }

        glBindRenderbuffer(GL_RENDERBUFFER, st.msaaDepthRbo);
        if (s > 1) {
            glRenderbufferStorageMultisample(GL_RENDERBUFFER, s, GL_DEPTH_COMPONENT24, w, h);
        } else {
            glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, w, h);
        }
        glBindRenderbuffer(GL_RENDERBUFFER, 0);

        glBindFramebuffer(GL_FRAMEBUFFER, st.msaaFbo);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, st.msaaColorRbo);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, st.msaaDepthRbo);
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE) {
            st.fboW = w;
            st.fboH = h;
            st.fboSamples = s;
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
            return true;
        }
        DelFbo(st.msaaFbo);
        DelRbo(st.msaaColorRbo);
        DelRbo(st.msaaDepthRbo);
        if (s == 0) break;
    }

    ReleaseRenderFbo(st);
    return false;
}

uint64_t ComputeMeshKey(
    uint64_t outlineHash,
    bool hasOutlines,
    float aspect,
    const std::vector<ResolvedBevelCopy>& copies) {
    uint64_t h = 14695981039346656037ull;
    auto mixVal = [&](uint64_t v) {
        h ^= v;
        h *= 1099511628211ull;
    };
    auto mixF = [&](float f) {
        const float clean = (f == 0.0f) ? 0.0f : f;
        uint32_t bits = 0;
        std::memcpy(&bits, &clean, sizeof(bits));
        mixVal(bits);
    };
    mixVal(hasOutlines ? outlineHash : 0x51AB51ABu);
    if (!hasOutlines) mixF(aspect);
    mixVal(static_cast<uint64_t>(copies.size()));
    for (const auto& cp : copies) {
        mixF(cp.extrude);
        mixF(cp.expand);
        mixF(cp.zOffset);
        mixF(cp.bevelSize);
        mixF(cp.bevelDepth);
        mixF(cp.bevelCurve);
        mixVal(static_cast<uint64_t>(cp.bevelSegs));
        mixVal(cp.outline ? 1ull : 0ull);
        mixVal(static_cast<uint64_t>(static_cast<int64_t>(cp.materialSlot)));
        mixVal(static_cast<uint64_t>(static_cast<int64_t>(cp.bevelMatSlot)));
    }
    return h;
}

CachedGpuMesh* GetOrBuildGpuMesh(
    Element3dContextState& st,
    const Element3dGeometryInput& input,
    float aspect,
    const std::vector<ResolvedBevelCopy>& copies) {
    const uint64_t key = ComputeMeshKey(
        input.outlineHash, input.hasOutlines && !input.glyphs.empty(), aspect, copies);

    if (auto it = st.meshCache.find(key); it != st.meshCache.end()) {
        it->second.lastUsedSeq = ++st.meshSeq;
        return &it->second;
    }

    while (st.meshCache.size() >= kMaxMeshCacheEntries) {
        uint64_t victimKey = 0;
        uint64_t bestSeq = UINT64_MAX;
        for (const auto& kv : st.meshCache) {
            if (kv.second.lastUsedSeq < bestSeq) {
                bestSeq = kv.second.lastUsedSeq;
                victimKey = kv.first;
            }
        }
        auto vic = st.meshCache.find(victimKey);
        if (vic == st.meshCache.end()) break;
        DelBuf(vic->second.vbo);
        st.meshCache.erase(vic);
    }

    std::unique_ptr<BaseMesh> base = BuildBaseMesh(input, aspect, copies);
    if (!base || base->verts.empty() || base->slices.empty()) return nullptr;

    CachedGpuMesh gm;
    gm.base = std::move(base);
    gm.lastUsedSeq = ++st.meshSeq;

    glGenBuffers(1, &gm.vbo);
    glBindBuffer(GL_ARRAY_BUFFER, gm.vbo);
    glBufferData(GL_ARRAY_BUFFER,
                 static_cast<GLsizeiptr>(gm.base->verts.size() * sizeof(Vertex)),
                 gm.base->verts.data(), GL_STATIC_DRAW);
    glBindBuffer(GL_ARRAY_BUFFER, 0);

    auto [insIt, _] = st.meshCache.emplace(key, std::move(gm));
    return &insIt->second;
}

} // namespace

bool RunElement3dEffect(
    GrDirectContext* grContext,
    const GlXmlEffectDef& def,
    const LayerEffect& layerEffect,
    const GlXmlFrameInfo& frame,
    uint32_t srcTex,
    uint32_t dstFbo,
    int width,
    int height,
    uint32_t envLayerTex) {
    if (width <= 0 || height <= 0) return false;

    auto evalParam = [&](const char* name, int idx, float fallback) -> float {
        if (auto d = def.defaults.find(name); d != def.defaults.end()) {
            fallback = d->second.get(idx, frame.localTimeMs, fallback);
        }
        for (const Property& prop : layerEffect.props) {
            if (prop.name != name) continue;
            const float v = prop.anim.get(idx, frame.localTimeMs, fallback);
            return std::isfinite(v) ? v : fallback;
        }
        return fallback;
    };

    auto hasLayerProp = [&](const char* name) -> bool {
        for (const Property& prop : layerEffect.props) {
            if (prop.name == name) return true;
        }
        return false;
    };

    auto evalColor = [&](const char* name, float defR, float defG, float defB, float defA, float out[4]) {
        // Color Anim stores {A, R, G, B}
        out[0] = ClampF(evalParam(name, 1, defR), 0.0f, 1.0f);
        out[1] = ClampF(evalParam(name, 2, defG), 0.0f, 1.0f);
        out[2] = ClampF(evalParam(name, 3, defB), 0.0f, 1.0f);
        out[3] = ClampF(evalParam(name, 0, defA), 0.0f, 1.0f);
    };

    struct MaterialParams {
        float diffCol[4]{1.0f, 1.0f, 1.0f, 1.0f};
        float reflCol[4]{1.0f, 1.0f, 1.0f, 1.0f};
        float metallic = 0.0f;
        float roughness = 0.25f;
        float reflectivity = 0.5f;
        float specular = 1.0f;
        float shininess = 0.5f;
        float illumination = 0.0f;
    };

    auto buildMaterialUbo = [&](const MaterialParams& mp,
                                bool hasIblFlag,
                                bool useDiffuseMapFlag,
                                float alphaThreshold,
                                bool clearDiffuseForModelColor) -> UboMaterialProperties {
        float effRough = mp.roughness;
        if (mp.shininess >= 0.5f) {
            const float t = ClampF((mp.shininess - 0.5f) * 2.0f, 0.0f, 1.0f);
            effRough = mp.roughness * (1.0f - 0.65f * t);
        } else {
            const float t = ClampF((0.5f - mp.shininess) * 2.0f, 0.0f, 1.0f);
            effRough = mp.roughness + (1.0f - mp.roughness) * 0.5f * t;
        }
        effRough = ClampF(effRough, 0.01f, 1.0f);
        const float envMultScale = ClampF(0.90f + mp.reflectivity * 0.40f, 0.80f, 1.60f);
        const float dielRefl = ClampF(0.36f * mp.reflectivity, 0.0f, 1.0f);
        const float metalRefl = ClampF(mp.reflectivity * 1.8f, 0.0f, 1.0f);
        const float reflAmt = ClampF(dielRefl * (1.0f - mp.metallic) + metalRefl * mp.metallic, 0.0f, 1.0f);

        UboMaterialProperties uMat{};
        if (clearDiffuseForModelColor) {
            uMat.diffuseColor[0] = 1.0f; uMat.diffuseColor[1] = 1.0f; uMat.diffuseColor[2] = 1.0f; uMat.diffuseColor[3] = 1.0f;
        } else {
            uMat.diffuseColor[0] = mp.diffCol[0]; uMat.diffuseColor[1] = mp.diffCol[1]; uMat.diffuseColor[2] = mp.diffCol[2]; uMat.diffuseColor[3] = 1.0f;
        }
        const bool reflExplicitlyTinted = (std::min({mp.reflCol[0], mp.reflCol[1], mp.reflCol[2]}) < 0.98f);
        std::memcpy(uMat.specularColor, mp.reflCol, sizeof(mp.reflCol));
        uMat.emissiveColor[0] = mp.diffCol[0]; uMat.emissiveColor[1] = mp.diffCol[1]; uMat.emissiveColor[2] = mp.diffCol[2]; uMat.emissiveColor[3] = 1.0f;
        for (int ci = 0; ci < 3; ++ci) {
            uMat.reflectColor[ci] = reflExplicitlyTinted
                ? mp.reflCol[ci]
                : (1.0f - mp.metallic) + mp.diffCol[ci] * mp.metallic;
        }
        uMat.reflectColor[3] = 1.0f;
        uMat.refractColor[0] = 1.0f; uMat.refractColor[1] = 1.0f; uMat.refractColor[2] = 1.0f; uMat.refractColor[3] = 1.0f;
        uMat.diffuseAmount = 1.0f;
        uMat.ambientAmount = 1.0f;
        uMat.specularAmount = ClampF(mp.specular, 0.0f, 5.0f);
        uMat.emissiveAmount = mp.illumination;
        uMat.specularShininess = ClampF(1.0f - effRough, 0.0f, 1.0f);
        uMat.specularSize = effRough;
        uMat.environmentMultiplier = hasIblFlag ? envMultScale : 0.0f;
        uMat.opacity = 1.0f;
        uMat.twoSided = 1.0f;
        uMat.reflectAmount = reflAmt;
        uMat.reflectSpecularInfluence = 1.0f;
        uMat.ambientOcclusionAmount = 0.65f;
        uMat.alphaThreshold = alphaThreshold;
        uMat.receiveShadow = 1;
        uMat.ignoreIbl = hasIblFlag ? 0 : 1;
        uMat.energyConservation = 1;
        uMat.normal.simple = 1;
        uMat.normal.swapXY = 0;
        uMat.normal.invert[0] = 1.0f;
        uMat.normal.invert[1] = 1.0f;
        InitDefaultChannel(uMat.diffuseChannel, useDiffuseMapFlag ? 1.0f : 0.0f);
        InitDefaultChannel(uMat.specularChannel, 0.0f);
        InitDefaultChannel(uMat.occlusionChannel, 0.0f);
        InitDefaultChannel(uMat.emissiveChannel, 0.0f);
        InitDefaultChannel(uMat.normalChannel, 0.0f);
        InitDefaultChannel(uMat.environmentChannel, 1.0f);
        InitDefaultChannel(uMat.reflectChannel, 0.0f);
        return uMat;
    };

    auto emsMatToParams = [](const EmsMaterial& m) -> MaterialParams {
        MaterialParams mp;
        if (m.physActive) {
            const bool hasNonWhiteTint = m.hasPhysTint &&
                (std::min({m.physTint[0], m.physTint[1], m.physTint[2]}) < 0.99f);
            if (hasNonWhiteTint) {
                std::memcpy(mp.diffCol, m.physTint, sizeof(mp.diffCol));
            } else if (m.hasPhysDiffuse) {
                std::memcpy(mp.diffCol, m.physDiffuse, sizeof(mp.diffCol));
            } else if (m.hasStdDiffuse) {
                std::memcpy(mp.diffCol, m.stdDiffuse, sizeof(mp.diffCol));
            }
            if (m.hasPhysSpec) {
                std::memcpy(mp.reflCol, m.physSpec, sizeof(mp.reflCol));
            } else if (m.hasStdReflect) {
                std::memcpy(mp.reflCol, m.stdReflect, sizeof(mp.reflCol));
            }
            mp.metallic = m.hasPhysMetallic ? m.physMetallic : 0.0f;
            mp.roughness = m.hasPhysRoughness ? m.physRoughness : 0.25f;
            mp.reflectivity = m.hasPhysReflectivity ? m.physReflectivity : 0.5f;
        } else {
            if (m.hasStdDiffuse) {
                std::memcpy(mp.diffCol, m.stdDiffuse, sizeof(mp.diffCol));
            }
            if (m.hasStdReflect) {
                std::memcpy(mp.reflCol, m.stdReflect, sizeof(mp.reflCol));
            }
            mp.metallic = 0.0f;
            mp.shininess = m.hasStdShininess ? m.stdShininess : 0.5f;
            mp.roughness = ClampF((1.0f - mp.shininess) * 0.55f, 0.04f, 0.95f);
            mp.reflectivity = m.hasStdReflect ? 0.5f : 0.35f;
        }
        mp.specular = m.hasStdSpecular ? m.stdSpecular : 1.0f;
        mp.shininess = m.hasStdShininess ? m.stdShininess : 0.5f;
        mp.illumination = m.hasIllumination ? m.illumination : 0.0f;
        return mp;
    };

    auto findStringProp = [&](const char* name) -> const std::string* {
        for (const Property& prop : layerEffect.props) {
            if (prop.name == name && !prop.text.empty()) return &prop.text;
        }
        return nullptr;
    };

    Element3dContextState& st = GetContextState();
    std::lock_guard<std::mutex> lock(st.mutex);
    ScopedGlState glGuard;

    if (!EnsureAssets(st) || !EnsurePrograms(st) || !EnsureRenderFbo(st, width, height)) {
        if (grContext) grContext->resetContext(kAll_GrBackendState);
        return false;
    }

    EmsSceneData emsScene;
    if (const std::string* sceneProp = findStringProp("sceneData")) {
        uint64_t sh = 14695981039346656037ull;
        for (unsigned char ch : *sceneProp) {
            sh ^= ch;
            sh *= 1099511628211ull;
        }
        if (sh == st.cachedSceneDataHash && *sceneProp == st.cachedSceneDataStr) {
            emsScene = st.cachedEmsScene;
        } else {
            std::vector<uint8_t> raw;
            if (DecodeBase64(*sceneProp, raw)) {
                ParseEmsSceneData(raw.data(), raw.size(), emsScene);
            }
            st.cachedSceneDataHash = sh;
            st.cachedSceneDataStr = *sceneProp;
            st.cachedEmsScene = emsScene;
        }
    }

    // Top-level & Bevel parameters (`inputImg` supplies raster srcTex; `ambiente` supplies envLayerTex)
    const GLuint inputImgTex = static_cast<GLuint>(srcTex);
    const GLuint ambienteTex = static_cast<GLuint>(envLayerTex);
    (void)evalParam("ambiente", 0, 0.0f);
    (void)evalParam("inputImg", 0, 0.0f);

    const float extrudeDef = (emsScene.valid && !emsScene.bevelCopies.empty() && emsScene.bevelCopies[0].hasExtrude)
        ? emsScene.bevelCopies[0].extrude
        : (st.emsDefaults.valid ? st.emsDefaults.extrude : 1.0f);
    const float extrude = ClampF(evalParam("extrude", 0, extrudeDef), 0.0f, 100.0f);
    const float expand = ClampF(evalParam("expand", 0, 0.0f), -20.0f, 40.0f);
    const float bevelSize = ClampF(evalParam("bevelSize", 0, 0.5f), 0.0f, 100.0f);
    const float bevelDepth = ClampF(evalParam("bevelDepth", 0, 1.0f), -100.0f, 100.0f);
    const float bevelCurve = ClampF(evalParam("bevelCurve", 0, 1.0f), -1.0f, 1.0f);
    const int bevelSegs = ClampI(static_cast<int>(std::lround(evalParam("bevelSegments", 0, 3.0f))), 0, 16);

    std::vector<ResolvedBevelCopy> copies;
    if (emsScene.valid && !emsScene.bevelCopies.empty()) {
        const auto& c0 = emsScene.bevelCopies[0];
        const float ext0 = c0.hasExtrude ? c0.extrude : extrude;
        const float bs0 = c0.hasBevelSize ? c0.bevelSize : bevelSize;
        const float bd0 = c0.hasBevelDepth ? c0.bevelDepth : bevelDepth;
        const float exp0 = c0.hasExpand ? c0.expand : 0.0f;
        const float extScale = (ext0 > 1e-4f) ? (extrude / ext0) : 1.0f;
        const float bsScale = (bs0 > 1e-4f) ? (bevelSize / bs0) : 1.0f;
        const float bdScale = (std::fabs(bd0) > 1e-4f) ? (bevelDepth / bd0) : 1.0f;
        const float expDelta = expand - exp0;

        copies.reserve(emsScene.bevelCopies.size());
        for (size_t bi = 0u; bi < emsScene.bevelCopies.size(); ++bi) {
            const auto& c = emsScene.bevelCopies[bi];
            ResolvedBevelCopy rc;
            if (bi == 0u) {
                rc.extrude = extrude;
                rc.expand = expand;
                rc.zOffset = c.hasZOffset ? c.zOffset : 0.0f;
                rc.bevelSize = bevelSize;
                rc.bevelDepth = bevelDepth;
                rc.bevelCurve = bevelCurve;
                rc.bevelSegs = bevelSegs;
            } else {
                rc.extrude = (ext0 > 1e-4f)
                    ? std::max(0.0f, (c.hasExtrude ? c.extrude : ext0) * extScale)
                    : std::max(0.0f, (c.hasExtrude ? c.extrude : ext0) + (extrude - ext0));
                rc.expand = (c.hasExpand ? c.expand : 0.0f) + expDelta;
                rc.zOffset = c.hasZOffset ? c.zOffset : 0.0f;
                rc.bevelSize = (bs0 > 1e-4f)
                    ? std::max(0.0f, (c.hasBevelSize ? c.bevelSize : bs0) * bsScale)
                    : std::max(0.0f, (c.hasBevelSize ? c.bevelSize : bs0) + (bevelSize - bs0));
                rc.bevelDepth = (std::fabs(bd0) > 1e-4f)
                    ? ((c.hasBevelDepth ? c.bevelDepth : bd0) * bdScale)
                    : ((c.hasBevelDepth ? c.bevelDepth : bd0) + (bevelDepth - bd0));
                rc.bevelCurve = c.hasBevelCurve ? c.bevelCurve : bevelCurve;
                rc.bevelSegs = c.hasBevelSegments
                    ? ClampI(static_cast<int>(std::lround(c.bevelSegments)), 0, 16)
                    : bevelSegs;
            }
            rc.outline = c.outline;
            rc.materialSlot = c.materialSlot;
            rc.bevelMatSlot = c.bevelMaterialSlot;
            copies.push_back(rc);
        }
    } else {
        ResolvedBevelCopy single;
        single.extrude = extrude;
        single.expand = expand;
        single.bevelSize = bevelSize;
        single.bevelDepth = bevelDepth;
        single.bevelCurve = bevelCurve;
        single.bevelSegs = bevelSegs;
        copies.push_back(single);
    }

    const float aspect = static_cast<float>(width) / static_cast<float>(height);
    CachedGpuMesh* gpuMesh = GetOrBuildGpuMesh(st, frame.element3d, aspect, copies);
    if (!gpuMesh || !gpuMesh->base || gpuMesh->base->slices.empty()) {
        if (grContext) grContext->resetContext(kAll_GrBackendState);
        return false;
    }
    const BaseMesh& base = *gpuMesh->base;

    // Transform parameters
    const float groupSize = std::max(0.0f, evalParam("groupSize", 0, 10.0f));
    const float worldScale = std::max(0.0f, evalParam("worldScale", 0, 1.0f));
    const float restScale = base.isRasterSlab ? 1.0f : 1.12f;
    const float totalScale = std::max(0.001f, worldScale * (groupSize * 0.1f) * restScale);
    const float worldPosX = evalParam("worldPosX", 0, 0.0f);
    const float worldPosY = evalParam("worldPosY", 0, 0.0f);
    const float worldPosZ = evalParam("worldPosZ", 0, 0.0f);
    const float worldRotX = evalParam("worldRotX", 0, 0.0f);
    const float worldRotY = evalParam("worldRotY", 0, 0.0f);
    const float worldRotZ = evalParam("worldRotZ", 0, 0.0f);
    const int worldRotOrder = ClampI(static_cast<int>(std::lround(evalParam("worldRotOrder", 0, 0.0f))), 0, 5);

    const float unitPerPx = 2.0f / static_cast<float>(std::max(1, height));
    const Vec3 worldOffset{worldPosX * unitPerPx, -worldPosY * unitPerPx, worldPosZ * unitPerPx};
    const Mat4 matWorldRot = EulerMat4(worldRotX, worldRotY, worldRotZ, worldRotOrder);
    const Mat4 matWorldUnit =
        Mat4::Translate(base.groupCenter) *
        matWorldRot *
        Mat4::Translate(base.groupCenter * -1.0f);
    const Mat4 matWorldNoPos =
        Mat4::Translate(base.groupCenter) *
        matWorldRot *
        Mat4::Scale(totalScale) *
        Mat4::Translate(base.groupCenter * -1.0f);
    const Mat4 matWorldFull = Mat4::Translate(worldOffset) * matWorldNoPos;

    // Multi-Object parameters
    MultiObjParams mo;
    mo.enabled = evalParam("moEnable", 0, 1.0f) > 0.5f;
    mo.size = std::max(0.0f, evalParam("moSize", 0, 1.0f));
    mo.sizeRandom = std::max(0.0f, evalParam("moSizeRandom", 0, 0.0f));
    mo.rotXDeg = evalParam("moRotX", 0, 0.0f);
    mo.rotYDeg = evalParam("moRotY", 0, 0.0f);
    mo.rotZDeg = evalParam("moRotZ", 0, 0.0f);
    mo.rotOrder = ClampI(static_cast<int>(std::lround(evalParam("moRotOrder", 0, 0.0f))), 0, 5);
    mo.rotRandomDeg = evalParam("moRotRandom", 0, 0.0f);
    mo.displace = evalParam("moDisplace", 0, 0.0f);
    mo.displaceRandom = std::max(0.0f, evalParam("moDisplaceRandom", 0, 0.0f));
    mo.scatter = std::max(0.0f, evalParam("moScatter", 0, 0.0f));
    mo.noise = evalParam("moNoise", 0, 0.0f);
    mo.noiseScale = std::max(0.0f, evalParam("moNoiseScale", 0, 1.0f));
    mo.noiseEvolutionDeg = evalParam("moNoiseEvolution", 0, 0.0f);
    mo.seed = static_cast<uint32_t>(std::max<int64_t>(0, std::llround(evalParam("moSeed", 0, 5000.0f))));

    // Animation Engine parameters (all 10 active)
    AnimEngineParams ae;
    ae.enabled = evalParam("aeEnable", 0, 0.0f) > 0.5f;
    ae.startGroup = ClampI(static_cast<int>(std::lround(evalParam("aeStartGroup", 0, 0.0f))), 0, 4);
    ae.finishGroup = ClampI(static_cast<int>(std::lround(evalParam("aeFinishGroup", 0, 1.0f))), 0, 4);
    ae.animationPct = ClampF(evalParam("aeAnimation", 0, 0.0f), 0.0f, 100.0f);
    ae.type = ClampI(static_cast<int>(std::lround(evalParam("aeType", 0, 0.0f))), 0, 2);
    ae.smoothness = ClampF(evalParam("aeSmoothness", 0, 50.0f), 0.0f, 100.0f);
    ae.randomness = ClampF(evalParam("aeRandomness", 0, 0.0f), 0.0f, 100.0f);
    ae.ease = ClampF(evalParam("aeEase", 0, 50.0f), 0.0f, 100.0f);
    ae.disconnect = evalParam("aeDisconnect", 0, 0.0f) > 0.5f;
    ae.seed = static_cast<uint32_t>(std::max<int64_t>(0, std::llround(evalParam("aeSeed", 0, 5000.0f))));

    const size_t glyphCount = static_cast<size_t>(std::max(1, base.glyphCount));
    std::vector<Vec3> glyphCenters(glyphCount, base.groupCenter);
    std::vector<bool> haveCenter(glyphCount, false);
    for (const auto& sl : base.slices) {
        if (sl.index >= 0 && static_cast<size_t>(sl.index) < glyphCount) {
            const size_t gi = static_cast<size_t>(sl.index);
            if (!haveCenter[gi]) {
                glyphCenters[gi] = sl.center;
                haveCenter[gi] = true;
            }
        }
    }

    std::vector<Mat4> moAeMats(glyphCount, Mat4::Identity());
    const Vec3 G = base.groupCenter;

    float minX = 1e9f, maxX = -1e9f, maxRad = 1e-4f;
    for (size_t gi = 0u; gi < glyphCount; ++gi) {
        const Vec3 c = glyphCenters[gi];
        minX = std::min(minX, c.x);
        maxX = std::max(maxX, c.x);
        const Vec3 d = c - G;
        maxRad = std::max(maxRad, std::sqrt(Dot3(d, d)));
    }
    const float spanCenterX = std::max(1e-4f, maxX - minX);
    const float noisePhase = mo.noiseEvolutionDeg * kDegToRad;
    const float animNorm = ae.animationPct * 0.01f;
    const bool aeHasEffect = ae.enabled && (animNorm > 1e-4f || ae.startGroup != 0);

    for (size_t gi = 0u; gi < glyphCount; ++gi) {
        const uint32_t ugi = static_cast<uint32_t>(gi);
        const Vec3 Ci = glyphCenters[gi];

        float gScale = 1.0f;
        float rx = 0.0f, ry = 0.0f, rz = 0.0f;
        Vec3 newCenter = Ci;

        if (mo.enabled) {
            gScale = std::max(0.0f, mo.size * (1.0f + mo.sizeRandom * 0.01f * RandSigned(mo.seed, ugi, 3u)));
            rx = mo.rotXDeg;
            ry = mo.rotYDeg;
            rz = mo.rotZDeg;
            if (std::fabs(mo.rotRandomDeg) > 1e-4f) {
                const float wx = RandSigned(mo.seed, ugi, 0u) * 0.55f;
                const float wy = RandSigned(mo.seed, ugi, 1u) * 0.85f;
                const float wz = RandSigned(mo.seed, ugi, 2u) * 0.45f;
                const float wLen = std::sqrt(wx * wx + wy * wy + wz * wz);
                const float mag = 0.35f + 0.65f * Rand01(mo.seed, ugi, 8u);
                const float k = (wLen > 1e-5f) ? (mo.rotRandomDeg * mag / std::max(1.0f, wLen)) : 0.0f;
                rx += wx * k;
                ry += wy * k;
                rz += wz * k;
            }

            const float dispFactor = 1.0f + mo.displace + (mo.displaceRandom * 0.01f) * RandSigned(mo.seed, ugi, 4u);
            newCenter = G + (Ci - G) * dispFactor;

            if (mo.scatter > 1e-5f) {
                const float scAmp = mo.scatter * 0.008f * base.refGlyphH;
                newCenter.x += RandSigned(mo.seed, ugi, 5u) * scAmp;
                newCenter.y += RandSigned(mo.seed, ugi, 6u) * scAmp;
                newCenter.z += RandSigned(mo.seed, ugi, 7u) * scAmp;
            }
            if (std::fabs(mo.noise) > 1e-5f) {
                const Vec3 nv = EvalSmoothNoise3D(Ci * (2.5f * std::max(0.05f, mo.noiseScale)), noisePhase);
                const float nAmp = mo.noise * 0.004f * base.refGlyphH;
                newCenter = newCenter + nv * nAmp;
            }
            if (std::fabs(mo.displace) > 1e-3f || mo.displaceRandom > 1e-3f) {
                newCenter.z += static_cast<float>(gi % 16u) * 2e-5f;
            }
        }

        if (aeHasEffect) {
            float order = 0.0f;
            if (ae.disconnect && glyphCount > 1u) {
                if (ae.type == 0) {
                    const float nx = (Ci.x - minX) / spanCenterX;
                    order = (ae.finishGroup < ae.startGroup) ? (1.0f - nx) : nx;
                } else if (ae.type == 1) {
                    const Vec3 d = Ci - G;
                    order = ClampF(std::sqrt(Dot3(d, d)) / maxRad, 0.0f, 1.0f);
                } else {
                    order = Rand01(ae.seed, ugi, 10u);
                }
            }
            const float jitter = RandSigned(ae.seed, ugi, 11u) * (ae.randomness * 0.01f);
            order = ClampF(order + jitter, 0.0f, 1.0f);
            const float win = ClampF(ae.smoothness * 0.01f, 0.04f, 1.0f);
            const float tRaw = (animNorm <= 0.0f) ? 0.0f
                             : (animNorm >= 1.0f) ? 1.0f
                             : ClampF((animNorm - order * (1.0f - win)) / win, 0.0f, 1.0f);
            const float t = EvalAeEase(tRaw, ae.ease);

            auto groupPose = [&](int grp, float& pScale, Vec3& pOff, Vec3& pRot) {
                if (grp == 0) {
                    pScale = 1.0f;
                    pOff = {0.0f, 0.0f, 0.0f};
                    pRot = {0.0f, 0.0f, 0.0f};
                } else {
                    const float gf = static_cast<float>(grp);
                    pScale = 0.0f;
                    const float dirSign = (grp % 2 == 1) ? 1.0f : -1.0f;
                    pOff = {
                        dirSign * 0.18f * gf * base.refGlyphH * RandSigned(ae.seed, ugi, 12u),
                        0.22f * gf * base.refGlyphH * (0.5f + 0.5f * Rand01(ae.seed, ugi, 13u)),
                        -0.45f * gf * base.refGlyphH};
                    pRot = {35.0f * gf * dirSign, 75.0f * gf, 20.0f * gf * RandSigned(ae.seed, ugi, 14u)};
                }
            };

            float s0 = 1.0f, s1 = 0.0f;
            Vec3 off0{}, off1{}, rot0{}, rot1{};
            groupPose(ae.startGroup, s0, off0, rot0);
            if (ae.finishGroup == ae.startGroup) {
                s1 = 0.0f;
                off1 = {0.0f, 0.2f * base.refGlyphH, -0.55f * base.refGlyphH};
                rot1 = {45.0f, 90.0f, 0.0f};
            } else {
                groupPose(ae.finishGroup, s1, off1, rot1);
            }

            const float aeScale = std::max(0.0f, s0 + (s1 - s0) * t);
            gScale *= aeScale;
            newCenter = newCenter + off0 + (off1 - off0) * t;
            rx += rot0.x + (rot1.x - rot0.x) * t;
            ry += rot0.y + (rot1.y - rot0.y) * t;
            rz += rot0.z + (rot1.z - rot0.z) * t;
        }

        moAeMats[gi] =
            Mat4::Translate(newCenter) *
            EulerMat4(rx, ry, rz, mo.rotOrder) *
            Mat4::Scale(gScale) *
            Mat4::Translate(Ci * -1.0f);
    }

    // Deform parameters: only run deformar.vert when master toggle AND >=1 sub-toggle is ON
    DeformParams dp;
    const bool deformMaster = evalParam("deform", 0, 0.0f) > 0.5f;
    if (deformMaster) {
        dp.twistEnabled = evalParam("twist", 0, 0.0f) > 0.5f;
        dp.bendEnabled = evalParam("bend", 0, 0.0f) > 0.5f;
        dp.taperEnabled = evalParam("taper", 0, 0.0f) > 0.5f;
        dp.noiseEnabled = evalParam("noise", 0, 0.0f) > 0.5f;
        dp.enabled = dp.twistEnabled || dp.bendEnabled || dp.taperEnabled || dp.noiseEnabled;
    }
    if (dp.enabled) {
        dp.twistXDeg = evalParam("twistX", 0, 0.0f);
        dp.twistYDeg = evalParam("twistY", 0, 0.0f);
        dp.twistZDeg = evalParam("twistZ", 0, 0.0f);
        dp.bendAxis = ClampI(static_cast<int>(std::lround(evalParam("bendAxis", 0, 0.0f))), 0, 2);
        dp.bendAngleDeg = evalParam("bendAngle", 0, 0.0f);
        dp.bendDirectionDeg = evalParam("bendDirection", 0, 0.0f);
        dp.bendCenter = evalParam("bendCenter", 0, 0.0f) > 0.5f;
        dp.taperAmount = evalParam("taperAmount", 0, 0.0f);
        dp.taperCurve = evalParam("taperCurve", 0, 0.0f);
        dp.taperSymmetrical = evalParam("taperSymmetrical", 0, 0.0f) > 0.5f;
        dp.noiseMethod = ClampI(static_cast<int>(std::lround(evalParam("noiseMethod", 0, 0.0f))), 0, 2);
        dp.noiseIntensity = evalParam("noiseIntensity", 0, 0.0f);
        dp.noiseScale = evalParam("noiseScale", 0, 100.0f);
        dp.noiseEvolutionDeg = evalParam("noiseEvolution", 0, 0.0f);
    }
    const bool runDeform = DeformHasEffect(dp);

    // Compute pre-deform bounds (unscaled for stable camera framing + scaled for near/far planes)
    Vec3 minPre{1e9f, 1e9f, 1e9f}, maxPre{-1e9f, -1e9f, -1e9f};
    Vec3 minUnitCam{1e9f, 1e9f, 1e9f}, maxUnitCam{-1e9f, -1e9f, -1e9f};
    Vec3 minScaledCam{1e9f, 1e9f, 1e9f}, maxScaledCam{-1e9f, -1e9f, -1e9f};
    for (const auto& sl : base.slices) {
        const size_t gi = static_cast<size_t>(ClampI(sl.index, 0, static_cast<int>(glyphCount) - 1));
        const Mat4 mMo = moAeMats[gi];
        const Mat4 mUnit = matWorldUnit * mMo;
        const Mat4 mScaled = matWorldNoPos * mMo;
        for (int cx = 0; cx < 2; ++cx) {
            for (int cy = 0; cy < 2; ++cy) {
                for (int cz = 0; cz < 2; ++cz) {
                    const Vec3 c{
                        cx ? sl.maxLocal.x : sl.minLocal.x,
                        cy ? sl.maxLocal.y : sl.minLocal.y,
                        cz ? sl.maxLocal.z : sl.minLocal.z};
                    const Vec3 pMo = mMo.TransformPoint(c);
                    minPre.x = std::min(minPre.x, pMo.x); minPre.y = std::min(minPre.y, pMo.y); minPre.z = std::min(minPre.z, pMo.z);
                    maxPre.x = std::max(maxPre.x, pMo.x); maxPre.y = std::max(maxPre.y, pMo.y); maxPre.z = std::max(maxPre.z, pMo.z);

                    const Vec3 pU = mUnit.TransformPoint(c);
                    minUnitCam.x = std::min(minUnitCam.x, pU.x); minUnitCam.y = std::min(minUnitCam.y, pU.y); minUnitCam.z = std::min(minUnitCam.z, pU.z);
                    maxUnitCam.x = std::max(maxUnitCam.x, pU.x); maxUnitCam.y = std::max(maxUnitCam.y, pU.y); maxUnitCam.z = std::max(maxUnitCam.z, pU.z);

                    const Vec3 pS = mScaled.TransformPoint(c);
                    minScaledCam.x = std::min(minScaledCam.x, pS.x); minScaledCam.y = std::min(minScaledCam.y, pS.y); minScaledCam.z = std::min(minScaledCam.z, pS.z);
                    maxScaledCam.x = std::max(maxScaledCam.x, pS.x); maxScaledCam.y = std::max(maxScaledCam.y, pS.y); maxScaledCam.z = std::max(maxScaledCam.z, pS.z);
                }
            }
        }
    }

    // Build deformed vertex buffer if Deform is active, else draw directly from cached VBO
    const bool hasMultiMat = emsScene.valid && !emsScene.materials.empty();
    struct DeformBatch {
        int firstVert = 0;
        int vertCount = 0;
        int matSlot = -1;
        bool isBevel = false;
    };
    std::vector<DeformBatch> deformBatches;
    GLuint activeVbo = gpuMesh->vbo;
    GLsizei activeStride = static_cast<GLsizei>(sizeof(Vertex));
    int deformTotalVerts = 0;

    if (runDeform) {
        struct DeformBucket {
            int matSlot = -1;
            bool isBevel = false;
            std::vector<Vertex> verts;
        };
        std::vector<DeformBucket> buckets;
        auto bucketFor = [&](int matSlot, bool isBevel) -> std::vector<Vertex>& {
            for (auto& b : buckets) {
                if (b.matSlot == matSlot && b.isBevel == isBevel) return b.verts;
            }
            buckets.push_back({matSlot, isBevel, {}});
            return buckets.back().verts;
        };

        for (const auto& sl : base.slices) {
            const size_t gi = static_cast<size_t>(ClampI(sl.index, 0, static_cast<int>(glyphCount) - 1));
            const Mat4& mMo = moAeMats[gi];
            const Mat4 nMat = Mat4NormalMatrix(mMo);
            auto xformRange = [&](int first, int count, std::vector<Vertex>& dst) {
                for (int vi = 0; vi < count; ++vi) {
                    const Vertex& src = base.verts[static_cast<size_t>(first + vi)];
                    const Vec3 p = mMo.TransformPoint({src.px, src.py, src.pz});
                    const Vec3 n = Norm3(nMat.TransformDir({src.nx, src.ny, src.nz}));
                    const Vec3 sn = Norm3(nMat.TransformDir({src.snx, src.sny, src.snz}), n);
                    const Vec3 tg = Norm3(mMo.TransformDir({src.tx, src.ty, src.tz}), {1.0f, 0.0f, 0.0f});
                    Vertex outV = src;
                    outV.px = p.x; outV.py = p.y; outV.pz = p.z;
                    outV.nx = n.x; outV.ny = n.y; outV.nz = n.z;
                    outV.snx = sn.x; outV.sny = sn.y; outV.snz = sn.z;
                    outV.tx = tg.x; outV.ty = tg.y; outV.tz = tg.z;
                    dst.push_back(outV);
                }
            };
            if (hasMultiMat) {
                const int bSlot = sl.materialSlot;
                const int bevSlot = (sl.bevelMatSlot >= 0) ? sl.bevelMatSlot : sl.materialSlot;
                if (sl.bodyVertexCount > 0) xformRange(sl.bodyFirstVertex, sl.bodyVertexCount, bucketFor(bSlot, false));
                if (sl.bevelVertexCount > 0) xformRange(sl.bevelFirstVertex, sl.bevelVertexCount, bucketFor(bevSlot, true));
            } else {
                if (sl.bodyVertexCount > 0) xformRange(sl.bodyFirstVertex, sl.bodyVertexCount, bucketFor(-1, false));
                if (sl.bevelVertexCount > 0) xformRange(sl.bevelFirstVertex, sl.bevelVertexCount, bucketFor(-1, true));
            }
        }

        const float maxEdge = base.refGlyphH * 0.16f;
        std::vector<Vertex> combined;
        for (auto& b : buckets) {
            if (combined.size() < kMaxDeformVerts / 2u) {
                SubdivideTriangleListRange(b.verts, b.isBevel ? (maxEdge * 1.4f) : maxEdge);
            }
            if (b.verts.empty()) continue;
            const int firstV = static_cast<int>(combined.size());
            const int cntV = static_cast<int>(b.verts.size());
            combined.insert(combined.end(), b.verts.begin(), b.verts.end());
            deformBatches.push_back({firstV, cntV, b.matSlot, b.isBevel});
        }
        deformTotalVerts = static_cast<int>(combined.size());

        const float defHalfW = std::max(0.05f, (maxPre.x - minPre.x) * 0.5f);
        const float defHalfH = std::max(0.05f, (maxPre.y - minPre.y) * 0.5f);
        const float defHalfD = std::max(0.02f, (maxPre.z - minPre.z) * 0.5f);

        if (st.deformOk && deformTotalVerts > 0) {
            const GLsizeiptr srcBytes = static_cast<GLsizeiptr>(combined.size() * sizeof(Vertex));
            glBindBuffer(GL_ARRAY_BUFFER, st.dynSrcVbo);
            if (srcBytes > st.dynSrcCap) {
                st.dynSrcCap = std::max(srcBytes, st.dynSrcCap * 2);
                glBufferData(GL_ARRAY_BUFFER, st.dynSrcCap, nullptr, GL_DYNAMIC_DRAW);
            }
            glBufferSubData(GL_ARRAY_BUFFER, 0, srcBytes, combined.data());

            constexpr GLsizei kTfStride = static_cast<GLsizei>(12u * sizeof(float));
            const GLsizeiptr tfBytes = static_cast<GLsizeiptr>(deformTotalVerts) * static_cast<GLsizeiptr>(kTfStride);
            glBindBuffer(GL_ARRAY_BUFFER, st.deformVbo);
            if (tfBytes > st.deformCap) {
                st.deformCap = std::max(tfBytes, st.deformCap * 2);
                glBufferData(GL_ARRAY_BUFFER, st.deformCap, nullptr, GL_DYNAMIC_COPY);
            }
            glBindBuffer(GL_ARRAY_BUFFER, 0);

            glUseProgram(st.pDeform);
            const Mat4 id = Mat4::Identity();
            const Mat4 bendOri = Mat4::RotZ(dp.bendDirectionDeg * kDegToRad);
            const Mat4 bendOriInv = Mat4::RotZ(-dp.bendDirectionDeg * kDegToRad);
            auto setM4 = [](GLuint prog, const char* name, const Mat4& mat) {
                const GLint loc = glGetUniformLocation(prog, name);
                if (loc >= 0) glUniformMatrix4fv(loc, 1, GL_FALSE, mat.m);
            };
            SetUniform3f(st.pDeform, "twistPhase", 0.0f, 0.0f, 0.0f);
            SetUniform3f(st.pDeform, "twistRotate", dp.twistXDeg * kDegToRad, dp.twistYDeg * kDegToRad, dp.twistZDeg * kDegToRad);
            setM4(st.pDeform, "twistOrientation", id);
            setM4(st.pDeform, "twistOrientationInv", id);
            SetUniform1i(st.pDeform, "bendAxis", dp.bendAxis);
            SetUniform1f(st.pDeform, "bendAngle", dp.bendAngleDeg * kDegToRad);
            SetUniform1i(st.pDeform, "bendCenter", dp.bendCenter ? 1 : 0);
            setM4(st.pDeform, "bendOrientation", bendOri);
            setM4(st.pDeform, "bendOrientationInv", bendOriInv);
            SetUniform1f(st.pDeform, "taperAmount", dp.taperAmount);
            SetUniform1f(st.pDeform, "taperCurve", dp.taperCurve);
            SetUniform1i(st.pDeform, "taperSymmetrical", dp.taperSymmetrical ? 1 : 0);
            setM4(st.pDeform, "taperOrientation", id);
            setM4(st.pDeform, "taperOrientationInv", id);
            SetUniform1f(st.pDeform, "noiseBlur", 0.0f);
            SetUniform1f(st.pDeform, "noiseSmoothNormals", 0.0f);
            BindTexUnit2D(0, st.blackTex);
            SetUniform1i(st.pDeform, "displacementMap", 0);
            SetUniform1i(st.pDeform, "displacementMappingType", 0);
            SetUniform1f(st.pDeform, "normalStrength", 0.0f);
            SetUniform1f(st.pDeform, "expandAlongNormal", 0.0f);
            SetUniform2f(st.pDeform, "uvRepeat", 1.0f, 1.0f);
            SetUniform2f(st.pDeform, "uvOffset", 0.0f, 0.0f);
            SetUniform1f(st.pDeform, "fractal", dp.noiseIntensity * 0.004f * std::max(defHalfH, 0.25f));
            SetUniform1f(st.pDeform, "fractalDistort", 0.5f);
            SetUniform1f(st.pDeform, "fractalScale", std::max(0.05f, 100.0f / std::max(1.0f, dp.noiseScale)));
            SetUniform1f(st.pDeform, "fractalEvolution", dp.noiseEvolutionDeg * kDegToRad);
            SetUniform1f(st.pDeform, "fractalExponent", 1.0f);
            SetUniform1f(st.pDeform, "fractalMin", 0.0f);
            SetUniform1f(st.pDeform, "fractalMax", 1.0f);
            SetUniform1f(st.pDeform, "fractalOffset", 0.0f);
            SetUniform3f(st.pDeform, "distortionDirectionScale", 1.0f, 1.0f, 1.0f);
            SetUniform1i(st.pDeform, "fractalDistortionMethod", ClampI(dp.noiseMethod, 0, 2));
            SetUniform1f(st.pDeform, "noiseSeed", 0.0f);
            setM4(st.pDeform, "deformOrientation", id);
            setM4(st.pDeform, "deformOrientationInv", id);
            SetUniform3f(st.pDeform, "deformScale", defHalfW, defHalfH, defHalfD);
            SetUniform1i(st.pDeform, "displaceEnabled", 0);
            SetUniform1i(st.pDeform, "twistEnabled", dp.twistEnabled ? 1 : 0);
            SetUniform1i(st.pDeform, "bendEnabled", dp.bendEnabled ? 1 : 0);
            SetUniform1i(st.pDeform, "taperEnabled", dp.taperEnabled ? 1 : 0);
            SetUniform1i(st.pDeform, "fractalEnabled", dp.noiseEnabled ? 1 : 0);
            SetUniform3f(st.pDeform, "modelFlip", 1.0f, 1.0f, 1.0f);

            glBindVertexArray(st.srcVao);
            glBindBuffer(GL_ARRAY_BUFFER, st.dynSrcVbo);
            auto bindDefAttr = [&](const char* name, GLint sz, size_t off) {
                const GLint loc = glGetAttribLocation(st.pDeform, name);
                if (loc >= 0) {
                    glEnableVertexAttribArray(static_cast<GLuint>(loc));
                    glVertexAttribPointer(static_cast<GLuint>(loc), sz, GL_FLOAT, GL_FALSE, static_cast<GLsizei>(sizeof(Vertex)), reinterpret_cast<const void*>(off));
                }
            };
            bindDefAttr("inVertex", 3, 0u);
            bindDefAttr("inTexCoord", 2, 3u * sizeof(float));
            bindDefAttr("inNormal", 3, 5u * sizeof(float));
            bindDefAttr("inTangent", 4, 8u * sizeof(float));
            bindDefAttr("inSurfaceNormal", 3, 12u * sizeof(float));

            glEnable(GL_RASTERIZER_DISCARD);
            glBindBufferBase(GL_TRANSFORM_FEEDBACK_BUFFER, 0, st.deformVbo);
            glBeginTransformFeedback(GL_TRIANGLES);
            glDrawArrays(GL_TRIANGLES, 0, deformTotalVerts);
            glEndTransformFeedback();
            glBindBufferBase(GL_TRANSFORM_FEEDBACK_BUFFER, 0, 0);
            glDisable(GL_RASTERIZER_DISCARD);
            glBindVertexArray(0);
            glBindBuffer(GL_ARRAY_BUFFER, 0);

            activeVbo = st.deformVbo;
            activeStride = kTfStride;
        } else if (deformTotalVerts > 0) {
            std::vector<Vertex> cpuDeformed;
            DeformMeshCpuFallback(combined, dp, defHalfW, defHalfH, defHalfD, cpuDeformed);
            const GLsizeiptr srcBytes = static_cast<GLsizeiptr>(cpuDeformed.size() * sizeof(Vertex));
            glBindBuffer(GL_ARRAY_BUFFER, st.dynSrcVbo);
            if (srcBytes > st.dynSrcCap) {
                st.dynSrcCap = std::max(srcBytes, st.dynSrcCap * 2);
                glBufferData(GL_ARRAY_BUFFER, st.dynSrcCap, nullptr, GL_DYNAMIC_DRAW);
            }
            glBufferSubData(GL_ARRAY_BUFFER, 0, srcBytes, cpuDeformed.data());
            glBindBuffer(GL_ARRAY_BUFFER, 0);
            activeVbo = st.dynSrcVbo;
            activeStride = static_cast<GLsizei>(sizeof(Vertex));
        }
    }

    // Perspective Camera (FOV 45 deg) framed cleanly from unit bounds so worldScale/groupSize/worldPosZ zoom naturally
    constexpr float kFovY = 45.0f;
    const float tanHalfY = std::tan(kFovY * 0.5f * kDegToRad);
    const float tanHalfX = tanHalfY * std::max(0.1f, aspect);
    const float unitHalfW = std::max(std::fabs(minUnitCam.x), std::fabs(maxUnitCam.x));
    const float unitHalfH = std::max(std::fabs(minUnitCam.y), std::fabs(maxUnitCam.y));
    const float camDistBase = 1.0f / tanHalfY;
    const float fitDistY = (maxUnitCam.z * restScale) + (unitHalfH * restScale * 1.14f) / tanHalfY;
    const float fitDistX = (maxUnitCam.z * restScale) + (unitHalfW * restScale * 1.14f) / tanHalfX;
    const float camDist = std::max({camDistBase, fitDistY, fitDistX});

    const float frontZ = maxScaledCam.z + std::max(0.0f, worldOffset.z);
    const float backZ = minScaledCam.z + std::min(0.0f, worldOffset.z);
    const float nearZ = std::max(0.02f, std::min((camDist - frontZ) * 0.25f, camDist * 0.15f));
    const float farZ = std::max(nearZ + 20.0f, (camDist - backZ) * 2.5f + 20.0f);

    const Vec3 eyePos{0.0f, 0.0f, camDist};
    const Mat4 viewMat = Mat4::LookAt(eyePos, {0.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f});
    const Mat4 projMat = Mat4::Perspective(kFovY, aspect, nearZ, farZ);

    // Environment, Material & Lighting parameters
    auto evalEnvPreset = [&]() -> int {
        const Property* envProp = nullptr;
        for (const Property& prop : layerEffect.props) {
            if (prop.name == "envPreset") {
                envProp = &prop;
                break;
            }
        }
        if (envProp) {
            if (!envProp->anim.keys.empty() || !envProp->anim.value.empty()) {
                const float v = envProp->anim.get(0, frame.localTimeMs, 0.0f);
                if (std::isfinite(v)) return ClampI(static_cast<int>(std::lround(v)), 0, 4);
            }
            if (!envProp->text.empty()) {
                char* endPtr = nullptr;
                const float num = std::strtof(envProp->text.c_str(), &endPtr);
                if (endPtr != envProp->text.c_str() && std::isfinite(num)) {
                    return ClampI(static_cast<int>(std::lround(num)), 0, 4);
                }
                std::string lower;
                lower.reserve(envProp->text.size());
                for (unsigned char ch : envProp->text) {
                    lower.push_back(static_cast<char>(std::tolower(ch)));
                }
                if (lower.find("chrome") != std::string::npos) return 1;
                if (lower.find("cyber") != std::string::npos || lower.find("neon") != std::string::npos) return 2;
                if (lower.find("warm") != std::string::npos || lower.find("sunset") != std::string::npos) return 3;
                if (lower.find("clean") != std::string::npos || lower.find("blue") != std::string::npos) return 4;
                if (lower.find("studio") != std::string::npos || lower.find("softbox") != std::string::npos) return 0;
            }
        }
        return ClampI(static_cast<int>(std::lround(evalParam("envPreset", 0, 0.0f))), 0, 4);
    };
    const int envPreset = evalEnvPreset();
    const float envExposureDef = emsScene.hasEnvExposure ? emsScene.envExposure : 1.0f;
    const float envExposure = ClampF(evalParam("envExposure", 0, envExposureDef), 0.0f, 5.0f);
    const float envRotRad = evalParam("envRotation", 0, 0.0f) * kDegToRad;
    float envTint[4]{1.0f, 1.0f, 1.0f, 1.0f};
    if (!hasLayerProp("envTint") && emsScene.hasEnvTint) {
        std::memcpy(envTint, emsScene.envTint, sizeof(envTint));
    } else {
        evalColor("envTint", 1.0f, 1.0f, 1.0f, 1.0f, envTint);
    }

    float diffCol[4]{1.0f, 1.0f, 1.0f, 1.0f};
    float reflCol[4]{1.0f, 1.0f, 1.0f, 1.0f};
    float bevelCol[4]{0.0f, 0.0f, 0.0f, 0.0f};
    evalColor("diffuseColor", 1.0f, 1.0f, 1.0f, 1.0f, diffCol);
    if (hasLayerProp("reflectColor") || !hasLayerProp("specularColor")) {
        evalColor("reflectColor", 1.0f, 1.0f, 1.0f, 1.0f, reflCol);
    } else {
        evalColor("specularColor", 1.0f, 1.0f, 1.0f, 1.0f, reflCol);
    }
    evalColor("bevelColor", 0.0f, 0.0f, 0.0f, 0.0f, bevelCol);

    const float rawSpecular = std::max(0.0f, evalParam("specular", 0, 1.0f));
    const float rawShininess = std::max(0.0f, evalParam("shininess", 0, 0.5f));
    const float specular = (rawSpecular > 10.0f) ? (rawSpecular * 0.01f) : rawSpecular;
    const float shininess = (rawShininess > 10.0f) ? (rawShininess * 0.01f) : rawShininess;
    const float metallic = ClampF(evalParam("metallic", 0, 0.0f), 0.0f, 1.0f);
    const float roughness = ClampF(evalParam("roughness", 0, 0.25f), 0.0f, 1.0f);
    const float reflectivity = ClampF(evalParam("reflectivity", 0, 0.5f), 0.0f, 2.0f);
    const float illumination = ClampF(evalParam("illumination", 0, 0.0f), 0.0f, 5.0f);

    const int lightingIdx = ClampI(static_cast<int>(std::lround(evalParam("lighting", 0, 1.0f))), 0, 20);
    const float lightBright = std::max(0.0f, evalParam("lightBrightness", 0, 100.0f)) * 0.01f;
    float lightTint[4]{1.0f, 1.0f, 1.0f, 1.0f};
    evalColor("lightColor", 1.0f, 1.0f, 1.0f, 1.0f, lightTint);
    const float lightAngleRad = evalParam("lightAngle", 0, 0.0f) * kDegToRad;
    const float ambientLevel = std::max(0.0f, evalParam("ambientLevel", 0, 1.0f));
    const bool compLightsOn = evalParam("compLights", 0, 1.0f) > 0.5f;
    const float gamma = ClampF(evalParam("gamma", 0, 2.2f), 0.1f, 5.0f);

    // Build / fetch GLES3 RGBA8-safe GGX IBL cubemap
    const bool hasCustomEnv = (ambienteTex != 0u);
    const bool hasIbl = EnsureIbl(st, envPreset, ambienteTex) && (envExposure > 0.001f);

    // Setup Lights UBO from shared/assets/element3d/luzes.bin + optional compLights
    UboLights uLights{};
    uLights.ambientLights[0] = 0.24f * ambientLevel;
    uLights.ambientLights[1] = 0.24f * ambientLevel;
    uLights.ambientLights[2] = 0.26f * ambientLevel;
    uLights.ambientLights[3] = 1.0f;

    const Mat4 lightRot = Mat4::RotY(lightAngleRad);
    Vec3 keyDir{-0.48f, 0.72f, 0.50f};
    int outLightIdx = 0;

    if (lightingIdx > 0 && !st.lightPresets.empty()) {
        const size_t pIdx = static_cast<size_t>(
            ClampI(lightingIdx - 1, 0, static_cast<int>(st.lightPresets.size()) - 1));
        const auto& preset = st.lightPresets[pIdx];
        for (const auto& le : preset.lights) {
            if (le.type == 0) {
                uLights.ambientLights[0] += le.r * ambientLevel * lightTint[0];
                uLights.ambientLights[1] += le.g * ambientLevel * lightTint[1];
                uLights.ambientLights[2] += le.b * ambientLevel * lightTint[2];
                continue;
            }
            if (outLightIdx >= 8) break;
            UboLight& ul = uLights.lights[outLightIdx];
            const Vec3 rPos = lightRot.TransformPoint({le.pos[0], -le.pos[1], le.pos[2]});
            const Vec3 rDirTravel = Norm3(
                lightRot.TransformDir({le.dir[0], -le.dir[1], le.dir[2]}),
                {0.48f, -0.72f, -0.50f});
            const Vec3 toLightDir = rDirTravel * -1.0f;
            const Vec3 pScaled = Norm3(rPos, toLightDir) * 8.0f;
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
            ul.diffuse[0] = le.r * lightBright * lightTint[0];
            ul.diffuse[1] = le.g * lightBright * lightTint[1];
            ul.diffuse[2] = le.b * lightBright * lightTint[2];
            ul.diffuse[3] = 1.0f;
            ul.type = ClampI(le.type, 1, 3);
            ul.cosCone = std::cos(ClampF(le.coneAngleDeg, 5.0f, 170.0f) * 0.5f * kDegToRad);
            ul.feather = 0.25f;
            ul.falloff = 0.0f;
            const bool canShadow = (ul.type == 1 || ul.type == 3);
            ul.shadowId = (canShadow && outLightIdx == 0) ? 0 : -1;
            ul.darkness = 0.55f;
            ul.shadowBias = 0.006f;
            if (outLightIdx == 0) {
                keyDir = (le.type == 1) ? toLightDir : Norm3(pScaled, keyDir);
            }
            ++outLightIdx;
        }
    }

    if (compLightsOn && frame.compLightCount > 0) {
        const int nComp = ClampI(frame.compLightCount, 0, 4);
        for (int ci = 0; ci < nComp; ++ci) {
            const float* cd = &frame.compLightData[ci * 8];
            const int lType = static_cast<int>(std::lround(cd[3]));
            const float lr = cd[4] * cd[7] * lightTint[0];
            const float lg = cd[5] * cd[7] * lightTint[1];
            const float lb = cd[6] * cd[7] * lightTint[2];
            if (lType == 0) {
                uLights.ambientLights[0] += lr * ambientLevel;
                uLights.ambientLights[1] += lg * ambientLevel;
                uLights.ambientLights[2] += lb * ambientLevel;
                continue;
            }
            if (outLightIdx >= 8) break;
            UboLight& ul = uLights.lights[outLightIdx];
            const Vec3 vDir = lightRot.TransformDir({cd[0], cd[1], cd[2]});
            if (lType == 2) {
                ul.position[0] = vDir.x * 6.0f;
                ul.position[1] = vDir.y * 6.0f;
                ul.position[2] = vDir.z * 6.0f;
                ul.position[3] = 1.0f;
                ul.direction[0] = 0.0f; ul.direction[1] = 0.0f; ul.direction[2] = -1.0f; ul.direction[3] = 0.0f;
                ul.type = 2;
            } else {
                const Vec3 toL = Norm3(vDir * -1.0f, {0.0f, 0.7f, 0.7f});
                ul.position[0] = toL.x * 6.0f;
                ul.position[1] = toL.y * 6.0f;
                ul.position[2] = toL.z * 6.0f;
                ul.position[3] = 1.0f;
                ul.direction[0] = toL.x;
                ul.direction[1] = toL.y;
                ul.direction[2] = toL.z;
                ul.direction[3] = 0.0f;
                ul.type = 1;
            }
            ul.diffuse[0] = lr * lightBright;
            ul.diffuse[1] = lg * lightBright;
            ul.diffuse[2] = lb * lightBright;
            ul.diffuse[3] = 1.0f;
            ul.cosCone = 0.5f;
            ul.feather = 0.25f;
            ul.falloff = 0.0f;
            ul.shadowId = -1;
            ul.darkness = 0.5f;
            ul.shadowBias = 0.006f;
            ++outLightIdx;
        }
    }

    if (outLightIdx == 0 && lightingIdx == 0) {
        UboLight& ul = uLights.lights[0];
        const Vec3 d = Norm3(lightRot.TransformDir({-0.48f, 0.72f, 0.50f}), {0.0f, 0.7f, 0.7f});
        ul.position[0] = d.x * 6.0f; ul.position[1] = d.y * 6.0f; ul.position[2] = d.z * 6.0f; ul.position[3] = 1.0f;
        ul.direction[0] = d.x; ul.direction[1] = d.y; ul.direction[2] = d.z; ul.direction[3] = 0.0f;
        ul.diffuse[0] = 0.65f * lightBright * lightTint[0];
        ul.diffuse[1] = 0.65f * lightBright * lightTint[1];
        ul.diffuse[2] = 0.65f * lightBright * lightTint[2];
        ul.diffuse[3] = 1.0f;
        ul.type = 1;
        ul.shadowId = -1;
        keyDir = d;
        outLightIdx = 1;
    }
    uLights.numLights = outLightIdx;

    // Shadow matrices
    Mat4 shadowV{}, shadowP{}, shadowBiasMat{};
    const float boundR = std::sqrt(
        base.halfW * base.halfW + base.halfH * base.halfH + base.halfD * base.halfD) * std::max(0.5f, totalScale);
    ComputeShadowMatrices(keyDir, boundR, shadowV, shadowP, shadowBiasMat);
    std::memcpy(uLights.lights[0].shadowMatrix, shadowBiasMat.m, sizeof(shadowBiasMat.m));
    std::memcpy(uLights.lights[0].projectionMatrix, shadowP.m, sizeof(shadowP.m));

    // Upload TransformMatrices & ModelProperties UBOs
    UboTransformMatrices uXform{};
    std::memcpy(uXform.viewMatrix, viewMat.m, sizeof(viewMat.m));
    std::memcpy(uXform.projectionMatrix, projMat.m, sizeof(projMat.m));
    uXform.eyePosition[0] = eyePos.x; uXform.eyePosition[1] = eyePos.y; uXform.eyePosition[2] = eyePos.z;
    uXform.viewportScale[0] = 1.0f; uXform.viewportScale[1] = 1.0f;
    uXform.viewportOffset[0] = 0.0f; uXform.viewportOffset[1] = 0.0f;
    glBindBuffer(GL_UNIFORM_BUFFER, st.uboTransform);
    glBufferSubData(GL_UNIFORM_BUFFER, 0, sizeof(uXform), &uXform);

    UboModelProperties uModel{};
    uModel.modelFlip[0] = 1.0f; uModel.modelFlip[1] = 1.0f; uModel.modelFlip[2] = 1.0f; uModel.modelFlip[3] = 1.0f;
    uModel.uvRepeat[0] = 1.0f; uModel.uvRepeat[1] = 1.0f;
    uModel.uvOffset[0] = 0.0f; uModel.uvOffset[1] = 0.0f;
    uModel.normalInvert = 1.0f;
    uModel.flipNormal = 1.0f;
    glBindBuffer(GL_UNIFORM_BUFFER, st.uboModel);
    glBufferSubData(GL_UNIFORM_BUFFER, 0, sizeof(uModel), &uModel);

    // Upload MaterialProperties UBOs (per-slot EMS4 materials + consistent live UI overrides)
    const bool hasBevelTint = (bevelCol[3] > 0.01f);
    const bool useDiffuseMap = (base.isRasterSlab && inputImgTex != 0u);
    const float alphaThresh = useDiffuseMap ? 0.05f : 0.01f;

    MaterialParams uiMatParams;
    std::memcpy(uiMatParams.diffCol, diffCol, sizeof(diffCol));
    std::memcpy(uiMatParams.reflCol, reflCol, sizeof(reflCol));
    uiMatParams.metallic = metallic;
    uiMatParams.roughness = roughness;
    uiMatParams.reflectivity = reflectivity;
    uiMatParams.specular = specular;
    uiMatParams.shininess = shininess;
    uiMatParams.illumination = illumination;

    const bool useSplitModelColor = !hasMultiMat && hasBevelTint;
    const UboMaterialProperties uiMatUbo = buildMaterialUbo(
        uiMatParams, hasIbl, useDiffuseMap, alphaThresh, useSplitModelColor);

    const bool diffEdited = hasLayerProp("diffuseColor") &&
        (std::fabs(diffCol[0] - 1.0f) > 0.01f || std::fabs(diffCol[1] - 1.0f) > 0.01f || std::fabs(diffCol[2] - 1.0f) > 0.01f);
    const bool reflColEdited = (hasLayerProp("reflectColor") || hasLayerProp("specularColor")) &&
        (std::fabs(reflCol[0] - 1.0f) > 0.01f || std::fabs(reflCol[1] - 1.0f) > 0.01f || std::fabs(reflCol[2] - 1.0f) > 0.01f);
    const bool metallicEdited = hasLayerProp("metallic") && std::fabs(metallic - 0.0f) > 0.01f;
    const bool roughnessEdited = hasLayerProp("roughness") && std::fabs(roughness - 0.25f) > 0.01f;
    const bool reflectivityEdited = hasLayerProp("reflectivity") && std::fabs(reflectivity - 0.5f) > 0.01f;
    const bool specularEdited = hasLayerProp("specular") && std::fabs(specular - 1.0f) > 0.01f;
    const bool shininessEdited = hasLayerProp("shininess") && std::fabs(shininess - 0.5f) > 0.01f;
    const bool illumEdited = hasLayerProp("illumination") && std::fabs(illumination - 0.0f) > 0.01f;

    std::vector<UboMaterialProperties> emsMatUbos;
    if (hasMultiMat) {
        emsMatUbos.reserve(emsScene.materials.size());
        for (size_t mi = 0u; mi < emsScene.materials.size(); ++mi) {
            MaterialParams mp = emsMatToParams(emsScene.materials[mi]);
            if (diffEdited) {
                for (int c = 0; c < 3; ++c) mp.diffCol[c] = ClampF(mp.diffCol[c] * diffCol[c], 0.0f, 1.0f);
            }
            if (reflColEdited) {
                for (int c = 0; c < 3; ++c) mp.reflCol[c] = ClampF(mp.reflCol[c] * reflCol[c], 0.0f, 1.0f);
            }
            if (metallicEdited) {
                mp.metallic = metallic;
            }
            if (roughnessEdited) {
                if (roughness >= 0.25f) {
                    const float t = ClampF((roughness - 0.25f) / 0.75f, 0.0f, 1.0f);
                    mp.roughness = mp.roughness + (1.0f - mp.roughness) * t;
                } else {
                    const float t = ClampF(roughness / 0.25f, 0.0f, 1.0f);
                    mp.roughness = mp.roughness * t;
                }
            }
            if (reflectivityEdited) {
                mp.reflectivity = ClampF(mp.reflectivity * (reflectivity / 0.5f), 0.0f, 2.0f);
            }
            if (specularEdited) {
                mp.specular = ClampF(mp.specular * specular, 0.0f, 5.0f);
            }
            if (shininessEdited) {
                mp.shininess = ClampF(mp.shininess * (shininess / 0.5f), 0.0f, 10.0f);
            }
            if (illumEdited) {
                mp.illumination = ClampF(mp.illumination + illumination, 0.0f, 5.0f);
            }
            emsMatUbos.push_back(buildMaterialUbo(mp, hasIbl, useDiffuseMap, alphaThresh, false));
        }
    }

    int lastBoundMatSlot = -999;
    auto bindMaterialSlot = [&](int slot) {
        if (slot == lastBoundMatSlot) return;
        lastBoundMatSlot = slot;
        const UboMaterialProperties* target = &uiMatUbo;
        if (hasMultiMat && slot >= 0 && static_cast<size_t>(slot) < emsMatUbos.size()) {
            target = &emsMatUbos[static_cast<size_t>(slot)];
        }
        glBindBuffer(GL_UNIFORM_BUFFER, st.uboMaterial);
        glBufferSubData(GL_UNIFORM_BUFFER, 0, sizeof(UboMaterialProperties), target);
    };

    glBindBuffer(GL_UNIFORM_BUFFER, st.uboMaterial);
    glBufferSubData(GL_UNIFORM_BUFFER, 0, sizeof(UboMaterialProperties), &uiMatUbo);

    auto uploadShaderState = [&](const Mat4& modelM,
                                 int objId,
                                 const float modelCol[4],
                                 bool useEnv,
                                 bool useAo,
                                 bool useShadows) {
        UboShaderState uState{};
        uState.renderState.globalEnvironment = useEnv ? 1 : 0;
        uState.renderState.ambientOcclusion = useAo ? 1 : 0;
        uState.renderState.shadowMaps = useShadows ? 1 : 0;
        uState.frameBufferSize[0] = static_cast<float>(width);
        uState.frameBufferSize[1] = static_cast<float>(height);
        uState.objectId = objId;
        std::memcpy(uState.modelColor, modelCol, 4u * sizeof(float));
        std::memcpy(uState.modelMatrix, modelM.m, sizeof(modelM.m));
        std::memcpy(uState.baseModelMatrix, matWorldFull.m, sizeof(matWorldFull.m));
        const Mat4 nMat = Mat4NormalMatrix(modelM);
        std::memcpy(uState.normalMatrix, nMat.m, sizeof(nMat.m));
        const Mat4 id = Mat4::Identity();
        std::memcpy(uState.dynamicPlaneMatrix, id.m, sizeof(id.m));
        glBindBuffer(GL_UNIFORM_BUFFER, st.uboShaderState);
        glBufferSubData(GL_UNIFORM_BUFFER, 0, sizeof(uState), &uState);
    };

    glBindBuffer(GL_UNIFORM_BUFFER, st.uboLights);
    glBufferSubData(GL_UNIFORM_BUFFER, 0, sizeof(uLights), &uLights);

    glBindBufferBase(GL_UNIFORM_BUFFER, 0, st.uboShaderState);
    glBindBufferBase(GL_UNIFORM_BUFFER, 1, st.uboTransform);
    glBindBufferBase(GL_UNIFORM_BUFFER, 2, st.uboModel);
    glBindBufferBase(GL_UNIFORM_BUFFER, 3, st.uboMaterial);
    glBindBufferBase(GL_UNIFORM_BUFFER, 4, st.uboRender);
    glBindBufferBase(GL_UNIFORM_BUFFER, 5, st.uboLights);

    const float whiteCol[4]{1.0f, 1.0f, 1.0f, 1.0f};
    const float bevelMixCol[4]{
        diffCol[0] * (1.0f - bevelCol[3]) + bevelCol[0] * bevelCol[3],
        diffCol[1] * (1.0f - bevelCol[3]) + bevelCol[1] * bevelCol[3],
        diffCol[2] * (1.0f - bevelCol[3]) + bevelCol[2] * bevelCol[3],
        1.0f
    };
    const float bevelTintMul[4]{
        (1.0f - bevelCol[3]) + bevelCol[0] * bevelCol[3],
        (1.0f - bevelCol[3]) + bevelCol[1] * bevelCol[3],
        (1.0f - bevelCol[3]) + bevelCol[2] * bevelCol[3],
        1.0f
    };

    auto drawScenePass = [&](bool useEnv, bool useAo, bool useShadows, bool bindMaterials) {
        if (runDeform) {
            for (const DeformBatch& b : deformBatches) {
                if (b.vertCount <= 0) continue;
                if (bindMaterials && hasMultiMat) {
                    bindMaterialSlot(b.matSlot);
                    const float* col = (b.isBevel && hasBevelTint) ? bevelTintMul : whiteCol;
                    uploadShaderState(matWorldFull, 0, col, useEnv, useAo, useShadows);
                } else if (bindMaterials && useSplitModelColor) {
                    uploadShaderState(matWorldFull, 0, b.isBevel ? bevelMixCol : diffCol, useEnv, useAo, useShadows);
                } else {
                    uploadShaderState(matWorldFull, 0, whiteCol, useEnv, useAo, useShadows);
                }
                glDrawArrays(GL_TRIANGLES, b.firstVert, b.vertCount);
            }
        } else {
            for (const auto& sl : base.slices) {
                const int gi = ClampI(sl.index, 0, static_cast<int>(glyphCount) - 1);
                const Mat4 modelM = matWorldFull * moAeMats[static_cast<size_t>(gi)];
                if (bindMaterials && hasMultiMat) {
                    const int bevSlot = (sl.bevelMatSlot >= 0) ? sl.bevelMatSlot : sl.materialSlot;
                    if ((bevSlot != sl.materialSlot || hasBevelTint) && sl.bevelVertexCount > 0) {
                        if (sl.bodyVertexCount > 0) {
                            bindMaterialSlot(sl.materialSlot);
                            uploadShaderState(modelM, gi, whiteCol, useEnv, useAo, useShadows);
                            glDrawArrays(GL_TRIANGLES, sl.bodyFirstVertex, sl.bodyVertexCount);
                        }
                        bindMaterialSlot(bevSlot);
                        uploadShaderState(modelM, gi, hasBevelTint ? bevelTintMul : whiteCol, useEnv, useAo, useShadows);
                        glDrawArrays(GL_TRIANGLES, sl.bevelFirstVertex, sl.bevelVertexCount);
                    } else if (sl.vertexCount > 0) {
                        bindMaterialSlot(sl.materialSlot);
                        uploadShaderState(modelM, gi, whiteCol, useEnv, useAo, useShadows);
                        glDrawArrays(GL_TRIANGLES, sl.firstVertex, sl.vertexCount);
                    }
                } else if (bindMaterials && useSplitModelColor) {
                    if (sl.bodyVertexCount > 0) {
                        uploadShaderState(modelM, gi, diffCol, useEnv, useAo, useShadows);
                        glDrawArrays(GL_TRIANGLES, sl.bodyFirstVertex, sl.bodyVertexCount);
                    }
                    if (sl.bevelVertexCount > 0) {
                        uploadShaderState(modelM, gi, bevelMixCol, useEnv, useAo, useShadows);
                        glDrawArrays(GL_TRIANGLES, sl.bevelFirstVertex, sl.bevelVertexCount);
                    }
                } else if (sl.vertexCount > 0) {
                    uploadShaderState(modelM, gi, whiteCol, useEnv, useAo, useShadows);
                    glDrawArrays(GL_TRIANGLES, sl.firstVertex, sl.vertexCount);
                }
            }
        }
    };

    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_BLEND);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glDepthMask(GL_TRUE);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    glFrontFace(GL_CCW);

    // 1) Shadow map pass (sombra.vert + sombra.frag)
    const bool hasShadow = (uLights.lights[0].shadowId == 0) && EnsureShadowFbo(st);
    if (hasShadow) {
        glBindFramebuffer(GL_FRAMEBUFFER, st.shadowFbo);
        glViewport(0, 0, kShadowMapSize, kShadowMapSize);
        glClearColor(1.0f, 1.0f, 1.0f, 1.0f);
        glClearDepthf(1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glUseProgram(st.pSombra);
        const GLint locSV = glGetUniformLocation(st.pSombra, "shadowV");
        const GLint locSP = glGetUniformLocation(st.pSombra, "shadowP");
        if (locSV >= 0) glUniformMatrix4fv(locSV, 1, GL_FALSE, shadowV.m);
        if (locSP >= 0) glUniformMatrix4fv(locSP, 1, GL_FALSE, shadowP.m);
        BindMeshAttribs(st.pSombra, st.shadowVao, activeVbo, activeStride);
        drawScenePass(false, false, false, false);
    }

    // 2) Normal + inverse-depth G-buffer & 3) SSAO + bilateral H/V blur
    const bool hasSsao = EnsureNormalAndSsaoFbos(st, width, height);
    if (hasSsao) {
        glBindFramebuffer(GL_FRAMEBUFFER, st.normalFbo);
        glViewport(0, 0, width, height);
        glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
        glClearDepthf(1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glUseProgram(st.pNormalPass);
        BindMeshAttribs(st.pNormalPass, st.normalVao, activeVbo, activeStride);
        drawScenePass(false, false, false, false);

        const Mat4 invProj = Mat4Inverse(projMat);
        const Mat4 invView = Mat4Inverse(viewMat);
        glDisable(GL_DEPTH_TEST);
        glDisable(GL_CULL_FACE);

        glBindFramebuffer(GL_FRAMEBUFFER, st.ssaoFbo);
        glViewport(0, 0, width, height);
        glUseProgram(st.pSsao);
        BindTexUnit2D(0, st.normalTex);
        SetUniform1i(st.pSsao, "normalTexture", 0);
        SetUniform2f(st.pSsao, "screenSize", static_cast<float>(width), static_cast<float>(height));
        SetUniform1i(st.pSsao, "aoSamples", 4);
        SetUniform1f(st.pSsao, "aoIntensity", 1.0f);
        SetUniform1f(st.pSsao, "aoRadius", 25.0f);
        SetUniform1f(st.pSsao, "aoGamma", 1.0f);
        SetUniform1f(st.pSsao, "aoBias", 0.08f);
        SetUniform1f(st.pSsao, "depthInfluence", 1.0f);
        SetUniform1f(st.pSsao, "aoFalloffExponent", 1.0f);
        SetUniform1f(st.pSsao, "aoContactEnhancement", 0.01f);
        if (const GLint loc = glGetUniformLocation(st.pSsao, "invProjectionMatrix"); loc >= 0) glUniformMatrix4fv(loc, 1, GL_FALSE, invProj.m);
        if (const GLint loc = glGetUniformLocation(st.pSsao, "invModelviewMatrix"); loc >= 0) glUniformMatrix4fv(loc, 1, GL_FALSE, invView.m);
        if (const GLint loc = glGetUniformLocation(st.pSsao, "viewMatrix"); loc >= 0) glUniformMatrix4fv(loc, 1, GL_FALSE, viewMat.m);
        DrawFullscreenQuad(st.pSsao, st.quadVao, st.quadVbo);

        glBindFramebuffer(GL_FRAMEBUFFER, st.ssaoBlurHFbo);
        glUseProgram(st.pSsaoBlur);
        BindTexUnit2D(0, st.ssaoTex);
        SetUniform1i(st.pSsaoBlur, "blurTexture", 0);
        BindTexUnit2D(1, st.normalTex);
        SetUniform1i(st.pSsaoBlur, "normalTexture", 1);
        SetUniform2f(st.pSsaoBlur, "blurDirection", 1.0f / static_cast<float>(width), 0.0f);
        SetUniform2f(st.pSsaoBlur, "texelSize", 1.0f / static_cast<float>(width), 1.0f / static_cast<float>(height));
        SetUniform1i(st.pSsaoBlur, "samples", 3);
        SetUniform1f(st.pSsaoBlur, "depthThreshold", 0.25f);
        SetUniform1f(st.pSsaoBlur, "normalThreshold", 0.25f);
        SetUniform1f(st.pSsaoBlur, "darken", 0.2f);
        DrawFullscreenQuad(st.pSsaoBlur, st.quadVao, st.quadVbo);

        glBindFramebuffer(GL_FRAMEBUFFER, st.ssaoBlurVFbo);
        BindTexUnit2D(0, st.ssaoBlurHTex);
        SetUniform2f(st.pSsaoBlur, "blurDirection", 0.0f, 1.0f / static_cast<float>(height));
        DrawFullscreenQuad(st.pSsaoBlur, st.quadVao, st.quadVbo);
    }

    // Upload RenderProperties UBO (explicitly initialize every mixer, environment, shadow, AO & gamma field)
    UboRenderProperties uRender{};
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
    uRender.shadow.invMapSize[0] = 1.0f / static_cast<float>(kShadowMapSize);
    uRender.shadow.invMapSize[1] = 1.0f / static_cast<float>(kShadowMapSize);
    uRender.shadow.softBlurDepthBias = 0.01f;
    uRender.ao.enabled = hasSsao ? 1 : 0;
    uRender.ao.colorMode = 1.0f;
    uRender.ao.color[3] = 1.0f;
    uRender.mixer.ambient = 1.0f;
    uRender.mixer.diffuse = 1.0f;
    uRender.mixer.specular = 1.0f;
    uRender.mixer.reflect = 1.0f;
    uRender.mixer.refract = 1.0f;
    uRender.mixer.emissive = 1.0f;
    uRender.mixer.subSurface = 1.0f;
    uRender.mixer.shadows = 1.0f;
    InitDefaultChannel(uRender.environmentChannel, 1.0f);
    const Mat4 envRotMat = Mat4::RotY(envRotRad);
    std::memcpy(uRender.environmentMatrix, envRotMat.m, sizeof(envRotMat.m));
    std::memcpy(uRender.environmentTint, envTint, sizeof(envTint));
    uRender.environmentExposure = hasCustomEnv ? envExposure : (envExposure * 1.45f);
    uRender.environmentGamma = hasCustomEnv ? 1.8f : 1.35f;
    uRender.gamma = gamma;
    uRender.outputProperties.depthMin = 0.0f;
    uRender.outputProperties.depthInvRange = 0.001f;
    uRender.outputProperties.depthClamp = 1.0f;
    uRender.outputProperties.specularCompression = 0.35f;
    uRender.outputProperties.wireframeOnly = 0.0f;
    const Mat4 idMat = Mat4::Identity();
    std::memcpy(uRender.outputProperties.dofViewMatrix, idMat.m, sizeof(idMat.m));
    std::memcpy(uRender.outputProperties.dofProjectionMatrix, idMat.m, sizeof(idMat.m));
    glBindBuffer(GL_UNIFORM_BUFFER, st.uboRender);
    glBufferSubData(GL_UNIFORM_BUFFER, 0, sizeof(uRender), &uRender);

    // 4) Main PBR pass (fisico.vert + fisico.frag) into MSAA FBO
    const GLuint mainProg = st.pFisico ? st.pFisico : st.pStandard;
    glBindFramebuffer(GL_FRAMEBUFFER, st.msaaFbo);
    glViewport(0, 0, width, height);
    glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
    glClearDepthf(1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glDepthMask(GL_TRUE);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    glFrontFace(GL_CCW);
    glDisable(GL_BLEND);

    glUseProgram(mainProg);
    const GLuint boundDiffTex = (base.isRasterSlab && inputImgTex != 0u) ? inputImgTex : st.whiteTex;
    BindTexUnit2D(0, boundDiffTex);
    SetUniform1i(mainProg, "diffuseSampler", 0);
    BindTexUnit2D(1, st.whiteTex);
    SetUniform1i(mainProg, "specularSampler", 1);
    SetUniform1i(mainProg, "occlusionSampler", 1);
    BindTexUnit2D(2, st.flatNormalTex);
    SetUniform1i(mainProg, "normalSampler", 2);
    BindTexUnit2D(3, hasSsao ? st.ssaoBlurVTex : st.zeroAoTex);
    SetUniform1i(mainProg, "ambientOcclusionSampler", 3);
    BindTexUnit2D(6, st.whiteTex);
    SetUniform1i(mainProg, "reflectSampler", 6);
    BindTexUnit2D(7, st.whiteTex);
    SetUniform1i(mainProg, "emissiveSampler", 7);
    BindTexUnit2D(8, hasIbl ? st.iblEnvTex : st.blackTex);
    SetUniform1i(mainProg, "environmentSampler", 8);
    SetUniform1i(mainProg, "dynamicReflectSampler", 8);

    glActiveTexture(GL_TEXTURE4);
    glBindTexture(GL_TEXTURE_2D_ARRAY, hasShadow ? st.shadowTexArray : st.shadowFallbackTex);
    SetUniform1i(mainProg, "shadowMapSampler", 4);
    SetUniform1i(mainProg, "shadowRaySampler", 4);

    glActiveTexture(GL_TEXTURE5);
    glBindTexture(GL_TEXTURE_CUBE_MAP, hasIbl ? st.iblCubeTex : 0u);
    SetUniform1i(mainProg, "iblSampler", 5);
    SetUniform1i(mainProg, "dynamicReflectCubeSampler", 5);
    SetUniform1i(mainProg, "shadowCubemapSampler", 5);

    SetUniform4f(mainProg, "saidaBgColor", 0.0f, 0.0f, 0.0f, 0.0f);
    SetUniform1i(mainProg, "saidaGammaCorrect", (std::fabs(gamma - 2.2f) > 0.01f) ? 1 : 0);
    SetUniform1f(mainProg, "saidaGamma", 2.2f / std::max(0.1f, gamma));
    SetUniform1f(mainProg, "saidaHighlightCompression", 0.35f);

    BindMeshAttribs(mainProg, st.renderVao, activeVbo, activeStride);
    drawScenePass(hasIbl, hasSsao, hasShadow, true);

    // 5) Resolve MSAA to straight-alpha RGBA8 in dstFbo (gl_xml_fx premultiplies at chain exit)
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, st.msaaFbo);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, st.resolveFbo);
    glBlitFramebuffer(0, 0, width, height, 0, 0, width, height, GL_COLOR_BUFFER_BIT, GL_NEAREST);

    glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(dstFbo));
    glViewport(0, 0, width, height);
    glUseProgram(st.pResolve);
    BindTexUnit2D(0, st.resolveTex);
    SetUniform1i(st.pResolve, "uTex", 0);
    SetUniform1i(st.pResolve, "uUnpremul", (st.fboSamples > 1) ? 1 : 0);
    SetUniform1f(st.pResolve, "uOpacity", diffCol[3]);
    DrawFullscreenQuad(st.pResolve, st.quadVao, st.quadVbo);

    if (grContext) {
        grContext->resetContext(kAll_GrBackendState);
    }
    return true;
}

void TrimElement3dCache(bool purgePrograms) {
    Element3dContextState* st = FindContextState();
    if (!st) return;
    std::lock_guard<std::mutex> lock(st->mutex);
    ReleaseRenderFbo(*st);
    ReleaseSsaoFbos(*st);
    ReleaseShadowFbo(*st);
    for (auto& kv : st->meshCache) {
        DelBuf(kv.second.vbo);
    }
    st->meshCache.clear();
    if (purgePrograms) {
        ReleaseIblResources(*st);
        DelProg(st->pFisico);
        DelProg(st->pStandard);
        DelProg(st->pDeform);
        DelProg(st->pSombra);
        DelProg(st->pNormalPass);
        DelProg(st->pSsao);
        DelProg(st->pSsaoBlur);
        DelProg(st->pIblCubo);
        DelProg(st->pIblFiltro);
        DelProg(st->pEnvCopy);
        DelProg(st->pResolve);
        st->progsAttempted = false;
        st->progsOk = false;
        st->deformOk = false;
        st->sombraOk = false;
        st->ssaoOk = false;
        st->iblOk = false;
    }
}

void DestroyElement3dContextResources() {
    EGLContext ctx = eglGetCurrentContext();
    std::unique_ptr<Element3dContextState> removed;
    {
        std::lock_guard<std::mutex> lock(ContextMapMutex());
        auto& map = ContextMap();
        auto it = map.find(ctx);
        if (it != map.end()) {
            removed = std::move(it->second);
            map.erase(it);
        }
    }
    if (removed) {
        DestroyContextState(*removed, true);
    }
}

#else

bool RunElement3dEffect(
    GrDirectContext* grContext,
    const GlXmlEffectDef& def,
    const LayerEffect& layerEffect,
    const GlXmlFrameInfo& frame,
    uint32_t srcTex,
    uint32_t dstFbo,
    int width,
    int height,
    uint32_t envLayerTex) {
    (void)grContext;
    (void)def;
    (void)layerEffect;
    (void)frame;
    (void)srcTex;
    (void)dstFbo;
    (void)width;
    (void)height;
    (void)envLayerTex;
    return false;
}

void TrimElement3dCache(bool purgePrograms) {
    (void)purgePrograms;
}

void DestroyElement3dContextResources() {}

#endif

} // namespace am
