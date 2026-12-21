#include "element3d.h"
#include "gl_xml_fx.h"
#include "scene.h"

#include "include/gpu/ganesh/GrDirectContext.h"
#include "include/gpu/ganesh/GrTypes.h"

#include <EGL/egl.h>
#include <GLES3/gl3.h>
#include <android/log.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#define E3D_LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "AMElement3D", __VA_ARGS__)

namespace am {
namespace {

static_assert(sizeof(GLuint) == sizeof(uint32_t), "GLuint must be 32-bit");

constexpr float kPi = 3.14159265358979323846f;
constexpr float kDegToRad = kPi / 180.0f;
constexpr size_t kMaxMeshCacheEntries = 24;
constexpr size_t kMaxDeformVerts = 65536;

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
Vec3 Norm3(Vec3 a) {
    const float l = std::sqrt(Dot3(a, a));
    return l > 1e-8f ? a * (1.0f / l) : Vec3{0.0f, 0.0f, 1.0f};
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
        const float f = 1.0f / std::tan(fovYDeg * 0.5f * kDegToRad);
        const float depth = std::max(1e-5f, farZ - nearZ);
        r.m[0] = f / std::max(1e-4f, aspect);
        r.m[5] = f;
        r.m[10] = -(farZ + nearZ) / depth;
        r.m[11] = -1.0f;
        r.m[14] = -(2.0f * farZ * nearZ) / depth;
        r.m[15] = 0.0f;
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
    switch (order) {
        case 0: return rz * ry * rx; // XYZ
        case 1: return ry * rz * rx; // XZY
        case 2: return rz * rx * ry; // YXZ
        case 3: return rx * rz * ry; // YZX
        case 4: return ry * rx * rz; // ZXY
        case 5: return rx * ry * rz; // ZYX
        default: return rz * ry * rx;
    }
}

void ComputeNormalMat3(const Mat4& model, float out3x3[9]) {
    const float a00 = model.m[0], a01 = model.m[4], a02 = model.m[8];
    const float a10 = model.m[1], a11 = model.m[5], a12 = model.m[9];
    const float a20 = model.m[2], a21 = model.m[6], a22 = model.m[10];

    const float c00 = a11 * a22 - a12 * a21;
    const float c01 = -(a10 * a22 - a12 * a20);
    const float c02 = a10 * a21 - a11 * a20;
    const float c10 = -(a01 * a22 - a02 * a21);
    const float c11 = a00 * a22 - a02 * a20;
    const float c12 = -(a00 * a21 - a01 * a20);
    const float c20 = a01 * a12 - a02 * a11;
    const float c21 = -(a00 * a12 - a02 * a10);
    const float c22 = a00 * a11 - a01 * a10;

    const float det = a00 * c00 + a01 * c01 + a02 * c02;
    if (std::fabs(det) < 1e-12f) {
        out3x3[0] = 1.0f; out3x3[1] = 0.0f; out3x3[2] = 0.0f;
        out3x3[3] = 0.0f; out3x3[4] = 1.0f; out3x3[5] = 0.0f;
        out3x3[6] = 0.0f; out3x3[7] = 0.0f; out3x3[8] = 1.0f;
        return;
    }
    const float invDet = 1.0f / det;
    // Column-major inverse-transpose = cofactor matrix in column-major order
    out3x3[0] = c00 * invDet; out3x3[1] = c01 * invDet; out3x3[2] = c02 * invDet;
    out3x3[3] = c10 * invDet; out3x3[4] = c11 * invDet; out3x3[5] = c12 * invDet;
    out3x3[6] = c20 * invDet; out3x3[7] = c21 * invDet; out3x3[8] = c22 * invDet;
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

// ---------- Polygon-with-Holes Triangulation ----------

std::vector<Vec2> CleanContour(const std::vector<Element3dVec2>& raw) {
    std::vector<Vec2> pts;
    pts.reserve(raw.size());
    for (const auto& rp : raw) {
        if (!std::isfinite(rp.x) || !std::isfinite(rp.y)) continue;
        Vec2 p{rp.x, rp.y};
        if (!pts.empty() && Len2Sq(p - pts.back()) < 1e-11f) continue;
        pts.push_back(p);
    }
    if (pts.size() >= 2 && Len2Sq(pts.front() - pts.back()) < 1e-11f) {
        pts.pop_back();
    }
    if (pts.size() < 3) return {};

    // Drop strictly collinear intermediate vertices
    std::vector<Vec2> out;
    out.reserve(pts.size());
    const size_t n = pts.size();
    for (size_t i = 0; i < n; ++i) {
        const Vec2 prev = pts[(i + n - 1) % n];
        const Vec2 cur = pts[i];
        const Vec2 next = pts[(i + 1) % n];
        const Vec2 e1 = cur - prev;
        const Vec2 e2 = next - cur;
        const float l1 = std::sqrt(Len2Sq(e1));
        const float l2 = std::sqrt(Len2Sq(e2));
        if (l1 < 1e-6f || l2 < 1e-6f) continue;
        const float cr = std::fabs(Cross2(e1, e2));
        if (cr <= 1e-7f * l1 * l2 && Dot2(e1, e2) > 0.0f) continue;
        out.push_back(cur);
    }
    return out.size() >= 3 ? out : std::vector<Vec2>{};
}

float SignedArea2(const std::vector<Vec2>& pts) {
    double a = 0.0;
    const size_t n = pts.size();
    for (size_t i = 0; i < n; ++i) {
        const Vec2& p0 = pts[i];
        const Vec2& p1 = pts[(i + 1) % n];
        a += static_cast<double>(p0.x) * static_cast<double>(p1.y) -
             static_cast<double>(p1.x) * static_cast<double>(p0.y);
    }
    return static_cast<float>(a);
}

bool PointInPolygon(Vec2 p, const std::vector<Vec2>& poly) {
    bool inside = false;
    const size_t n = poly.size();
    for (size_t i = 0, j = n - 1; i < n; j = i++) {
        const Vec2& a = poly[i];
        const Vec2& b = poly[j];
        if (((a.y > p.y) != (b.y > p.y)) &&
            (p.x < (b.x - a.x) * (p.y - a.y) / (b.y - a.y + 1e-20f) + a.x)) {
            inside = !inside;
        }
    }
    return inside;
}

bool PointInTriangleCCW(Vec2 p, Vec2 a, Vec2 b, Vec2 c) {
    const float eps = -1e-9f;
    return Cross2(b - a, p - a) >= eps &&
           Cross2(c - b, p - b) >= eps &&
           Cross2(a - c, p - c) >= eps;
}

struct ClassifiedRing {
    std::vector<Vec2> pts;
    float absArea = 0.0f;
    int depth = 0;
    bool isHole = false;
    int parentOuter = -1;
};

std::vector<ClassifiedRing> ClassifyGlyphContours(const std::vector<Element3dContour>& rawContours) {
    std::vector<ClassifiedRing> rings;
    rings.reserve(rawContours.size());
    for (const auto& rc : rawContours) {
        std::vector<Vec2> cleaned = CleanContour(rc.pts);
        if (cleaned.size() < 3) continue;
        const float sa = SignedArea2(cleaned);
        if (std::fabs(sa) < 1e-10f) continue;
        ClassifiedRing ring;
        ring.pts = std::move(cleaned);
        ring.absArea = std::fabs(sa);
        rings.push_back(std::move(ring));
    }
    const int n = static_cast<int>(rings.size());
    for (int i = 0; i < n; ++i) {
        const Vec2 probe = rings[i].pts[0];
        int depth = 0;
        int bestParent = -1;
        float bestArea = std::numeric_limits<float>::max();
        for (int j = 0; j < n; ++j) {
            if (i == j) continue;
            if (rings[j].absArea <= rings[i].absArea) continue;
            if (PointInPolygon(probe, rings[j].pts)) {
                ++depth;
                if (rings[j].absArea < bestArea) {
                    bestArea = rings[j].absArea;
                    bestParent = j;
                }
            }
        }
        rings[i].depth = depth;
        rings[i].isHole = (depth % 2) == 1;
        rings[i].parentOuter = rings[i].isHole ? bestParent : -1;
        // Enforce CCW for outer rings, CW for holes
        const float sa = SignedArea2(rings[i].pts);
        if ((!rings[i].isHole && sa < 0.0f) || (rings[i].isHole && sa > 0.0f)) {
            std::reverse(rings[i].pts.begin(), rings[i].pts.end());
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
        if (!h || h->size() < 3) continue;
        size_t mi = 0;
        for (size_t k = 1; k < h->size(); ++k) {
            if ((*h)[k].x > (*h)[mi].x || ((*h)[k].x == (*h)[mi].x && (*h)[k].y > (*h)[mi].y)) {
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

        // Cast +X ray from M to find closest intersection with poly edges
        float bestX = std::numeric_limits<float>::max();
        size_t bestEdgeStart = SIZE_MAX;
        Vec2 hitPt = M;
        for (size_t i = 0; i < n; ++i) {
            const Vec2 A = poly[i];
            const Vec2 B = poly[(i + 1) % n];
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

        size_t bridgeIdx = 0;
        if (bestEdgeStart != SIZE_MAX) {
            const size_t i0 = bestEdgeStart;
            const size_t i1 = (bestEdgeStart + 1) % n;
            size_t pIdx = (poly[i0].x >= poly[i1].x) ? i0 : i1;
            const Vec2 P = poly[pIdx];

            // Check reflex vertices inside triangle (M, hitPt, P)
            const Vec2 triA = M;
            const Vec2 triB = (Cross2(hitPt - M, P - M) >= 0.0f) ? hitPt : P;
            const Vec2 triC = (Cross2(hitPt - M, P - M) >= 0.0f) ? P : hitPt;

            float bestAngleScore = -std::numeric_limits<float>::max();
            float bestDistSq = std::numeric_limits<float>::max();
            for (size_t k = 0; k < n; ++k) {
                if (k == pIdx) continue;
                const Vec2 R = poly[k];
                if (R.x < M.x - 1e-6f) continue;
                const Vec2 prev = poly[(k + n - 1) % n];
                const Vec2 next = poly[(k + 1) % n];
                if (Cross2(R - prev, next - R) > 1e-10f) continue; // only reflex/collinear
                if (!PointInTriangleCCW(R, triA, triB, triC)) continue;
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
            bridgeIdx = pIdx;
        } else {
            // Fallback: closest vertex in poly to M
            float bestD2 = std::numeric_limits<float>::max();
            for (size_t k = 0; k < n; ++k) {
                const float d2 = Len2Sq(poly[k] - M);
                if (d2 < bestD2) {
                    bestD2 = d2;
                    bridgeIdx = k;
                }
            }
        }

        // Insert hole into poly at bridgeIdx
        std::vector<Vec2> merged;
        merged.reserve(n + hole.size() + 2);
        for (size_t i = 0; i <= bridgeIdx; ++i) {
            merged.push_back(poly[i]);
        }
        const size_t hn = hole.size();
        for (size_t k = 0; k <= hn; ++k) {
            merged.push_back(hole[(hr.maxIdx + k) % hn]);
        }
        merged.push_back(poly[bridgeIdx]);
        for (size_t i = bridgeIdx + 1; i < n; ++i) {
            merged.push_back(poly[i]);
        }
        poly = std::move(merged);
    }
    return poly;
}

std::vector<uint32_t> EarClipPolygon(const std::vector<Vec2>& poly) {
    std::vector<uint32_t> tris;
    const size_t n = poly.size();
    if (n < 3) return tris;
    tris.reserve((n - 2) * 3);

    std::vector<uint32_t> idx(n);
    for (size_t i = 0; i < n; ++i) idx[i] = static_cast<uint32_t>(i);

    auto samePt = [&](uint32_t a, uint32_t b) {
        return Len2Sq(poly[a] - poly[b]) < 1e-12f;
    };

    size_t guard = 0;
    const size_t maxGuards = n * n + n * 4;
    while (idx.size() >= 3 && guard < maxGuards) {
        const size_t m = idx.size();
        if (m == 3) {
            const float cr = Cross2(poly[idx[1]] - poly[idx[0]], poly[idx[2]] - poly[idx[1]]);
            if (std::fabs(cr) > 1e-12f) {
                if (cr > 0.0f) {
                    tris.push_back(idx[0]); tris.push_back(idx[1]); tris.push_back(idx[2]);
                } else {
                    tris.push_back(idx[0]); tris.push_back(idx[2]); tris.push_back(idx[1]);
                }
            }
            break;
        }

        bool clipped = false;
        for (int pass = 0; pass < 2 && !clipped; ++pass) {
            const float minCross = (pass == 0) ? 1e-11f : -1e-9f;
            for (size_t i = 0; i < m; ++i) {
                const uint32_t iPrev = idx[(i + m - 1) % m];
                const uint32_t iCur = idx[i];
                const uint32_t iNext = idx[(i + 1) % m];

                if (samePt(iPrev, iCur) || samePt(iCur, iNext) || samePt(iPrev, iNext)) {
                    idx.erase(idx.begin() + static_cast<ptrdiff_t>(i));
                    clipped = true;
                    break;
                }

                const Vec2 a = poly[iPrev];
                const Vec2 b = poly[iCur];
                const Vec2 c = poly[iNext];
                const float cr = Cross2(b - a, c - b);
                if (cr <= minCross) continue;

                bool containsOther = false;
                if (pass == 0) {
                    for (size_t k = 0; k < m; ++k) {
                        const uint32_t ik = idx[k];
                        if (ik == iPrev || ik == iCur || ik == iNext) continue;
                        if (samePt(ik, iPrev) || samePt(ik, iCur) || samePt(ik, iNext)) continue;
                        if (PointInTriangleCCW(poly[ik], a, b, c)) {
                            containsOther = true;
                            break;
                        }
                    }
                }
                if (containsOther) continue;

                tris.push_back(iPrev);
                tris.push_back(iCur);
                tris.push_back(iNext);
                idx.erase(idx.begin() + static_cast<ptrdiff_t>(i));
                clipped = true;
                break;
            }
        }
        if (!clipped) break;
        ++guard;
    }
    return tris;
}

// ---------- 3D Mesh Data & Builder ----------

struct Vertex3D {
    float px = 0.0f, py = 0.0f, pz = 0.0f;
    float nx = 0.0f, ny = 0.0f, nz = 1.0f;
    float u = 0.0f, v = 0.0f;
    float isBevel = 0.0f;
};

struct GlyphMeshSlice {
    Vec3 centroid;
    Vec3 minLocal;
    Vec3 maxLocal;
    uint32_t vertOffset = 0;
    uint32_t vertCount = 0;
    uint32_t indexOffset = 0;
    uint32_t indexCount = 0;
};

struct BaseMesh {
    std::vector<Vertex3D> verts;
    std::vector<uint32_t> indices;
    std::vector<GlyphMeshSlice> slices;
    Vec3 groupCenter;
    float refGlyphH = 0.5f;
    bool isRasterSlab = false;
    uint64_t lastUsedSeq = 0;
};

std::vector<Vec2> ComputeOutwardMiterNormals(const std::vector<Vec2>& ring) {
    const size_t n = ring.size();
    std::vector<Vec2> out(n, {0.0f, 0.0f});
    for (size_t i = 0; i < n; ++i) {
        const Vec2 prev = ring[(i + n - 1) % n];
        const Vec2 cur = ring[i];
        const Vec2 next = ring[(i + 1) % n];
        const Vec2 t0 = Norm2(cur - prev);
        const Vec2 t1 = Norm2(next - cur);
        // Right-hand outward normal: (ty, -tx) works for both CCW outer and CW hole
        const Vec2 n0{t0.y, -t0.x};
        const Vec2 n1{t1.y, -t1.x};
        const Vec2 sum = n0 + n1;
        const float sumLenSq = Len2Sq(sum);
        if (sumLenSq < 1e-8f) {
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
    if (n < 3 || maxOffset <= 1e-8f) return miters;

    float baseScale = 1.0f;
    if (isHole) {
        float minX = ring[0].x, maxX = ring[0].x;
        float minY = ring[0].y, maxY = ring[0].y;
        for (size_t i = 1; i < n; ++i) {
            minX = std::min(minX, ring[i].x);
            maxX = std::max(maxX, ring[i].x);
            minY = std::min(minY, ring[i].y);
            maxY = std::max(maxY, ring[i].y);
        }
        const float minExtent = std::min(maxX - minX, maxY - minY);
        const float safeHoleMax = 0.32f * minExtent;
        if (safeHoleMax < maxOffset) {
            baseScale = std::max(0.0f, safeHoleMax / maxOffset);
        }
    }

    std::vector<float> scale(n, baseScale);
    for (int pass = 0; pass < 3; ++pass) {
        for (size_t i = 0; i < n; ++i) {
            const size_t iNext = (i + 1) % n;
            const Vec2 d = ring[iNext] - ring[i];
            const float len = std::sqrt(Len2Sq(d));
            if (len < 1e-8f) {
                scale[i] = 0.0f;
                scale[iNext] = 0.0f;
                continue;
            }
            const Vec2 t = d * (1.0f / len);
            const float curShrink = Dot2(miters[i] * scale[i] - miters[iNext] * scale[iNext], t);
            if (curShrink * maxOffset > 0.75f * len) {
                const float f = (0.75f * len) / (curShrink * maxOffset);
                scale[i] *= f;
                scale[iNext] *= f;
            }
        }
    }
    for (size_t i = 0; i < n; ++i) {
        miters[i] = miters[i] * scale[i];
    }
    return miters;
}

void AppendGlyphGeometry(
    BaseMesh& mesh,
    const Element3dGlyphOutline& g,
    float boundsW,
    float boundsH,
    float halfD,
    float expandAmt,
    float bevelW,
    float bevelZ,
    float bevelCurve,
    int bevelSegs) {
    std::vector<ClassifiedRing> rings = ClassifyGlyphContours(g.contours);
    if (rings.empty()) return;

    // Apply expansion to contours before triangulation and extrusion
    if (std::fabs(expandAmt) > 1e-6f) {
        for (ClassifiedRing& r : rings) {
            const std::vector<Vec2> miters = ComputeSafeBevelMiters(r.pts, std::fabs(expandAmt), r.isHole);
            for (size_t i = 0; i < r.pts.size(); ++i) {
                r.pts[i] = r.pts[i] + miters[i] * expandAmt;
            }
        }
    }

    GlyphMeshSlice slice;
    slice.centroid = {g.centroid.x, g.centroid.y, 0.0f};
    slice.vertOffset = static_cast<uint32_t>(mesh.verts.size());
    slice.indexOffset = static_cast<uint32_t>(mesh.indices.size());
    slice.minLocal = {1e9f, 1e9f, 1e9f};
    slice.maxLocal = {-1e9f, -1e9f, -1e9f};

    const float invW = 1.0f / std::max(0.01f, boundsW);
    const float invH = 1.0f / std::max(0.01f, boundsH);
    auto pushVert = [&](Vec3 p, Vec3 n, float isB) -> uint32_t {
        const float u = std::clamp(p.x * invW + 0.5f, 0.0f, 1.0f);
        const float v = std::clamp(p.y * invH + 0.5f, 0.0f, 1.0f);
        slice.minLocal.x = std::min(slice.minLocal.x, p.x);
        slice.minLocal.y = std::min(slice.minLocal.y, p.y);
        slice.minLocal.z = std::min(slice.minLocal.z, p.z);
        slice.maxLocal.x = std::max(slice.maxLocal.x, p.x);
        slice.maxLocal.y = std::max(slice.maxLocal.y, p.y);
        slice.maxLocal.z = std::max(slice.maxLocal.z, p.z);
        const uint32_t idx = static_cast<uint32_t>(mesh.verts.size());
        mesh.verts.push_back({p.x, p.y, p.z, n.x, n.y, n.z, u, v, isB});
        return idx;
    };

    const bool hasBevel = (bevelSegs > 0 && bevelW > 1e-6f);
    float effBevelZ = hasBevel ? bevelZ : 0.0f;
    if (hasBevel && std::fabs(effBevelZ) < 1e-4f) {
        effBevelZ = (effBevelZ >= 0.0f) ? 1e-4f : -1e-4f;
    }
    const float capZ = halfD + effBevelZ;
    const float wallZ = halfD;

    // 1) Front & back caps (triangulated per outer shell + its direct holes)
    for (int ri = 0; ri < static_cast<int>(rings.size()); ++ri) {
        if (rings[ri].isHole) continue;
        std::vector<const std::vector<Vec2>*> childHoles;
        for (int hj = 0; hj < static_cast<int>(rings.size()); ++hj) {
            if (rings[hj].isHole && rings[hj].parentOuter == ri) {
                childHoles.push_back(&rings[hj].pts);
            }
        }
        std::vector<Vec2> merged = BridgeOuterAndHoles(rings[ri].pts, childHoles);
        std::vector<uint32_t> tris = EarClipPolygon(merged);
        if (tris.empty()) continue;

        const uint32_t fBase = static_cast<uint32_t>(mesh.verts.size());
        for (const Vec2& p : merged) {
            pushVert({p.x, p.y, capZ}, {0.0f, 0.0f, 1.0f}, 0.0f);
        }
        for (size_t k = 0; k + 2 < tris.size(); k += 3) {
            mesh.indices.push_back(fBase + tris[k]);
            mesh.indices.push_back(fBase + tris[k + 1]);
            mesh.indices.push_back(fBase + tris[k + 2]);
        }

        const uint32_t bBase = static_cast<uint32_t>(mesh.verts.size());
        for (const Vec2& p : merged) {
            pushVert({p.x, p.y, -capZ}, {0.0f, 0.0f, -1.0f}, 0.0f);
        }
        for (size_t k = 0; k + 2 < tris.size(); k += 3) {
            mesh.indices.push_back(bBase + tris[k]);
            mesh.indices.push_back(bBase + tris[k + 2]);
            mesh.indices.push_back(bBase + tris[k + 1]);
        }
    }

    // 2) Multi-segment curved bevels + flat side walls for each contour
    struct ProfileStep {
        float r = 0.0f;   // 0..bevelW
        float dz = 0.0f;  // effBevelZ..0 (relative to wallZ)
        float nr = 0.0f;  // outward radial normal component
        float nz = 1.0f;  // +Z normal component
    };
    std::vector<ProfileStep> profile;
    if (hasBevel) {
        profile.resize(static_cast<size_t>(bevelSegs) + 1);
        const float c = std::clamp(bevelCurve, -1.0f, 1.0f);
        for (int s = 0; s <= bevelSegs; ++s) {
            const float u = static_cast<float>(s) / static_cast<float>(bevelSegs);
            const float ang = u * (kPi * 0.5f);
            float rNorm = u;
            float zNorm = 1.0f - u;
            if (c >= 0.0f) {
                const float rConv = std::sin(ang);
                const float zConv = std::cos(ang);
                rNorm = rNorm + c * (rConv - rNorm);
                zNorm = zNorm + c * (zConv - zNorm);
            } else {
                const float rConc = 1.0f - std::cos(ang);
                const float zConc = 1.0f - std::sin(ang);
                rNorm = rNorm + (-c) * (rConc - rNorm);
                zNorm = zNorm + (-c) * (zConc - zNorm);
            }
            profile[static_cast<size_t>(s)].r = rNorm * bevelW;
            profile[static_cast<size_t>(s)].dz = zNorm * effBevelZ;
        }
        // Analytical profile tangent -> normal
        for (int s = 0; s <= bevelSegs; ++s) {
            const int sPrev = std::max(0, s - 1);
            const int sNext = std::min(bevelSegs, s + 1);
            const float dr = profile[static_cast<size_t>(sNext)].r - profile[static_cast<size_t>(sPrev)].r;
            const float dz = profile[static_cast<size_t>(sNext)].dz - profile[static_cast<size_t>(sPrev)].dz;
            const float l = std::hypot(dr, dz);
            if (l > 1e-8f) {
                // Outward normal to (dr, dz) in (R, +Z) plane is (-dz, +dr)
                profile[static_cast<size_t>(s)].nr = -dz / l;
                profile[static_cast<size_t>(s)].nz = dr / l;
            } else {
                profile[static_cast<size_t>(s)].nr = 0.7071f;
                profile[static_cast<size_t>(s)].nz = 0.7071f;
            }
        }
    }

    for (const ClassifiedRing& ring : rings) {
        const size_t n = ring.pts.size();
        const std::vector<Vec2> miters = ComputeSafeBevelMiters(ring.pts, hasBevel ? bevelW : 0.0f, ring.isHole);

        std::vector<Vec2> edgeNormals(n);
        for (size_t i = 0; i < n; ++i) {
            const Vec2 edgeT = Norm2(ring.pts[(i + 1) % n] - ring.pts[i]);
            edgeNormals[i] = {edgeT.y, -edgeT.x};
        }

        if (hasBevel) {
            for (size_t i = 0; i < n; ++i) {
                const size_t iPrev = (i + n - 1) % n;
                const size_t iNext = (i + 1) % n;
                const Vec2 p0 = ring.pts[i];
                const Vec2 p1 = ring.pts[iNext];
                const Vec2 m0 = miters[i];
                const Vec2 m1 = miters[iNext];
                const Vec2 edgeN = edgeNormals[i];
                const Vec2 vn0 = (Dot2(edgeNormals[iPrev], edgeN) > 0.25f) ? Norm2(edgeNormals[iPrev] + edgeN) : edgeN;
                const Vec2 vn1 = (Dot2(edgeN, edgeNormals[iNext]) > 0.25f) ? Norm2(edgeN + edgeNormals[iNext]) : edgeN;

                // Front bevel strip (s = 0..bevelSegs)
                for (int s = 0; s < bevelSegs; ++s) {
                    const ProfileStep& ps0 = profile[static_cast<size_t>(s)];
                    const ProfileStep& ps1 = profile[static_cast<size_t>(s + 1)];
                    const Vec2 q00 = p0 + m0 * ps0.r;
                    const Vec2 q10 = p1 + m1 * ps0.r;
                    const Vec2 q01 = p0 + m0 * ps1.r;
                    const Vec2 q11 = p1 + m1 * ps1.r;

                    const Vec3 n00 = Norm3({vn0.x * ps0.nr, vn0.y * ps0.nr, ps0.nz});
                    const Vec3 n10 = Norm3({vn1.x * ps0.nr, vn1.y * ps0.nr, ps0.nz});
                    const Vec3 n01 = Norm3({vn0.x * ps1.nr, vn0.y * ps1.nr, ps1.nz});
                    const Vec3 n11 = Norm3({vn1.x * ps1.nr, vn1.y * ps1.nr, ps1.nz});

                    const uint32_t v00 = pushVert({q00.x, q00.y, wallZ + ps0.dz}, n00, 1.0f);
                    const uint32_t v10 = pushVert({q10.x, q10.y, wallZ + ps0.dz}, n10, 1.0f);
                    const uint32_t v01 = pushVert({q01.x, q01.y, wallZ + ps1.dz}, n01, 1.0f);
                    const uint32_t v11 = pushVert({q11.x, q11.y, wallZ + ps1.dz}, n11, 1.0f);

                    mesh.indices.push_back(v00); mesh.indices.push_back(v01); mesh.indices.push_back(v11);
                    mesh.indices.push_back(v00); mesh.indices.push_back(v11); mesh.indices.push_back(v10);
                }

                // Back bevel strip (mirrored in Z, reversed winding)
                for (int s = 0; s < bevelSegs; ++s) {
                    const ProfileStep& ps0 = profile[static_cast<size_t>(s)];
                    const ProfileStep& ps1 = profile[static_cast<size_t>(s + 1)];
                    const Vec2 q00 = p0 + m0 * ps0.r;
                    const Vec2 q10 = p1 + m1 * ps0.r;
                    const Vec2 q01 = p0 + m0 * ps1.r;
                    const Vec2 q11 = p1 + m1 * ps1.r;

                    const Vec3 n00 = Norm3({vn0.x * ps0.nr, vn0.y * ps0.nr, -ps0.nz});
                    const Vec3 n10 = Norm3({vn1.x * ps0.nr, vn1.y * ps0.nr, -ps0.nz});
                    const Vec3 n01 = Norm3({vn0.x * ps1.nr, vn0.y * ps1.nr, -ps1.nz});
                    const Vec3 n11 = Norm3({vn1.x * ps1.nr, vn1.y * ps1.nr, -ps1.nz});

                    const uint32_t v00 = pushVert({q00.x, q00.y, -(wallZ + ps0.dz)}, n00, 1.0f);
                    const uint32_t v10 = pushVert({q10.x, q10.y, -(wallZ + ps0.dz)}, n10, 1.0f);
                    const uint32_t v01 = pushVert({q01.x, q01.y, -(wallZ + ps1.dz)}, n01, 1.0f);
                    const uint32_t v11 = pushVert({q11.x, q11.y, -(wallZ + ps1.dz)}, n11, 1.0f);

                    mesh.indices.push_back(v00); mesh.indices.push_back(v11); mesh.indices.push_back(v01);
                    mesh.indices.push_back(v00); mesh.indices.push_back(v10); mesh.indices.push_back(v11);
                }
            }
        }

        // Side walls at outer bevel shoulder r = (hasBevel ? bevelW : 0)
        const float shoulderR = hasBevel ? bevelW : 0.0f;
        if (wallZ > 1e-6f) {
            for (size_t i = 0; i < n; ++i) {
                const size_t iPrev = (i + n - 1) % n;
                const size_t iNext = (i + 1) % n;
                const Vec2 p0 = ring.pts[i] + miters[i] * shoulderR;
                const Vec2 p1 = ring.pts[iNext] + miters[iNext] * shoulderR;
                const Vec2 edgeT = Norm2(p1 - p0);
                const Vec2 edgeN{edgeT.y, -edgeT.x};
                const Vec2 vn0 = (Dot2(edgeNormals[iPrev], edgeN) > 0.25f) ? Norm2(edgeNormals[iPrev] + edgeN) : edgeN;
                const Vec2 vn1 = (Dot2(edgeN, edgeNormals[iNext]) > 0.25f) ? Norm2(edgeN + edgeNormals[iNext]) : edgeN;
                const Vec3 sideN0{vn0.x, vn0.y, 0.0f};
                const Vec3 sideN1{vn1.x, vn1.y, 0.0f};

                const uint32_t vf0 = pushVert({p0.x, p0.y, wallZ}, sideN0, 0.0f);
                const uint32_t vf1 = pushVert({p1.x, p1.y, wallZ}, sideN1, 0.0f);
                const uint32_t vb0 = pushVert({p0.x, p0.y, -wallZ}, sideN0, 0.0f);
                const uint32_t vb1 = pushVert({p1.x, p1.y, -wallZ}, sideN1, 0.0f);

                mesh.indices.push_back(vf0); mesh.indices.push_back(vb0); mesh.indices.push_back(vb1);
                mesh.indices.push_back(vf0); mesh.indices.push_back(vb1); mesh.indices.push_back(vf1);
            }
        }
    }

    slice.vertCount = static_cast<uint32_t>(mesh.verts.size()) - slice.vertOffset;
    slice.indexCount = static_cast<uint32_t>(mesh.indices.size()) - slice.indexOffset;
    if (slice.indexCount > 0 && slice.vertCount > 0) {
        mesh.slices.push_back(slice);
    }
}

std::unique_ptr<BaseMesh> BuildBaseMesh(
    const Element3dGeometryInput& input,
    float aspect,
    float extrude,
    float expand,
    float bevelSize,
    float bevelDepth,
    float bevelCurve,
    int bevelSegs) {
    auto mesh = std::make_unique<BaseMesh>();
    const bool useOutlines = input.hasOutlines && !input.glyphs.empty();
    const float refH = useOutlines ? std::max(0.12f, input.refGlyphH) : 1.0f;

    const float halfD = std::max(0.002f, extrude * 0.11f * refH);
    const float rawBevelW = std::max(0.0f, bevelSize * 0.0175f * refH);
    const float bevelW = std::min(rawBevelW, refH * 0.18f);
    const float bevelZ = std::clamp(bevelDepth * 0.0175f * refH, -halfD * 0.85f, halfD * 2.5f);
    const float expandAmt = std::clamp(expand * 0.012f * refH, -refH * 0.12f, refH * 0.35f);
    mesh->refGlyphH = refH;

    if (useOutlines) {
        mesh->isRasterSlab = false;
        const float bw = std::max(0.05f, input.boundsW);
        const float bh = std::max(0.05f, input.boundsH);
        for (const auto& g : input.glyphs) {
            AppendGlyphGeometry(*mesh, g, bw, bh, halfD, expandAmt, bevelW, bevelZ, bevelCurve, bevelSegs);
        }
    }

    // Fallback to cleanly beveled slab for raster/non-text layers or if outline produced 0 triangles
    if (mesh->slices.empty()) {
        mesh->isRasterSlab = true;
        const float hw = std::clamp(aspect * 0.65f, 0.2f, 2.5f);
        const float hh = 0.65f;
        Element3dGlyphOutline slab;
        slab.centroid = {0.0f, 0.0f};
        Element3dContour rect;
        rect.pts = {{-hw, -hh}, {hw, -hh}, {hw, hh}, {-hw, hh}};
        slab.contours.push_back(std::move(rect));
        AppendGlyphGeometry(*mesh, slab, hw * 2.0f, hh * 2.0f, halfD, expandAmt, bevelW, bevelZ, bevelCurve, bevelSegs);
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
    }
    return mesh;
}

void SubdivideMeshForDeform(std::vector<Vertex3D>& verts, std::vector<uint32_t>& indices, float maxEdge) {
    if (maxEdge <= 1e-4f || indices.size() < 3 || verts.size() >= kMaxDeformVerts) return;
    const float maxEdgeSq = maxEdge * maxEdge;
    for (int pass = 0; pass < 2; ++pass) {
        std::vector<uint32_t> nextIndices;
        nextIndices.reserve(indices.size() * 2);
        std::unordered_map<uint64_t, uint32_t> edgeMid;
        edgeMid.reserve(indices.size());

        auto getMid = [&](uint32_t a, uint32_t b) -> uint32_t {
            const uint32_t lo = std::min(a, b);
            const uint32_t hi = std::max(a, b);
            const uint64_t key = (static_cast<uint64_t>(lo) << 32) | static_cast<uint64_t>(hi);
            if (auto it = edgeMid.find(key); it != edgeMid.end()) return it->second;
            const Vertex3D& va = verts[a];
            const Vertex3D& vb = verts[b];
            Vertex3D mid;
            mid.px = 0.5f * (va.px + vb.px);
            mid.py = 0.5f * (va.py + vb.py);
            mid.pz = 0.5f * (va.pz + vb.pz);
            const Vec3 mn = Norm3({va.nx + vb.nx, va.ny + vb.ny, va.nz + vb.nz});
            mid.nx = mn.x; mid.ny = mn.y; mid.nz = mn.z;
            mid.u = 0.5f * (va.u + vb.u);
            mid.v = 0.5f * (va.v + vb.v);
            mid.isBevel = 0.5f * (va.isBevel + vb.isBevel);
            const uint32_t ni = static_cast<uint32_t>(verts.size());
            verts.push_back(mid);
            edgeMid[key] = ni;
            return ni;
        };

        bool anySplit = false;
        for (size_t i = 0; i + 2 < indices.size(); i += 3) {
            const uint32_t i0 = indices[i];
            const uint32_t i1 = indices[i + 1];
            const uint32_t i2 = indices[i + 2];
            const Vertex3D& v0 = verts[i0];
            const Vertex3D& v1 = verts[i1];
            const Vertex3D& v2 = verts[i2];
            const float d01 = (v1.px - v0.px) * (v1.px - v0.px) + (v1.py - v0.py) * (v1.py - v0.py) + (v1.pz - v0.pz) * (v1.pz - v0.pz);
            const float d12 = (v2.px - v1.px) * (v2.px - v1.px) + (v2.py - v1.py) * (v2.py - v1.py) + (v2.pz - v1.pz) * (v2.pz - v1.pz);
            const float d20 = (v0.px - v2.px) * (v0.px - v2.px) + (v0.py - v2.py) * (v0.py - v2.py) + (v0.pz - v2.pz) * (v0.pz - v2.pz);

            if ((d01 > maxEdgeSq || d12 > maxEdgeSq || d20 > maxEdgeSq) && verts.size() + 3 < kMaxDeformVerts) {
                const uint32_t m01 = getMid(i0, i1);
                const uint32_t m12 = getMid(i1, i2);
                const uint32_t m20 = getMid(i2, i0);
                nextIndices.push_back(i0); nextIndices.push_back(m01); nextIndices.push_back(m20);
                nextIndices.push_back(m01); nextIndices.push_back(i1); nextIndices.push_back(m12);
                nextIndices.push_back(m20); nextIndices.push_back(m12); nextIndices.push_back(i2);
                nextIndices.push_back(m01); nextIndices.push_back(m12); nextIndices.push_back(m20);
                anySplit = true;
            } else {
                nextIndices.push_back(i0); nextIndices.push_back(i1); nextIndices.push_back(i2);
            }
        }
        indices = std::move(nextIndices);
        if (!anySplit) break;
    }
}

struct DeformParams {
    bool enabled = false;
    bool useTwist = false;
    float twistX = 0.0f, twistY = 0.0f, twistZ = 0.0f;
    bool useBend = false;
    int bendAxis = 0;
    float bendAngle = 0.0f, bendDir = 0.0f;
    bool bendCenter = false;
    bool useTaper = false;
    float taperAmount = 0.0f, taperCurve = 0.0f;
    bool taperSym = false;
    bool useNoise = false;
    int noiseMethod = 0;
    float noiseIntensity = 0.0f, noiseScale = 100.0f, noiseEvol = 0.0f;
    Vec3 halfExtents{0.5f, 0.5f, 0.1f};
    float refGlyphH = 0.5f;
};

Vec3 ApplyDeformPoint(Vec3 p, const DeformParams& dp) {
    if (!dp.enabled) return p;

    if (dp.useTaper && std::fabs(dp.taperAmount) > 1e-5f) {
        const float u = std::clamp(p.y / std::max(dp.halfExtents.y, 0.05f), -1.0f, 1.0f);
        const float t = std::clamp(dp.taperSym ? std::fabs(u) : 0.5f * (u + 1.0f), 0.0f, 1.0f);
        const float expVal = std::pow(2.0f, std::clamp(dp.taperCurve, -4.0f, 4.0f) * 0.5f);
        const float sc = std::max(0.02f, 1.0f + dp.taperAmount * (std::pow(t, expVal) - 0.5f));
        p.x *= sc;
        p.z *= sc;
    }

    if (dp.useTwist) {
        if (std::fabs(dp.twistX) > 1e-4f) {
            const float a = dp.twistX * kDegToRad * (p.x / std::max(dp.halfExtents.x, 0.1f));
            const float c = std::cos(a), s = std::sin(a);
            const float ny = p.y * c - p.z * s;
            const float nz = p.y * s + p.z * c;
            p.y = ny; p.z = nz;
        }
        if (std::fabs(dp.twistY) > 1e-4f) {
            const float a = dp.twistY * kDegToRad * (p.y / std::max(dp.halfExtents.y, 0.1f));
            const float c = std::cos(a), s = std::sin(a);
            const float nx = p.x * c + p.z * s;
            const float nz = -p.x * s + p.z * c;
            p.x = nx; p.z = nz;
        }
        if (std::fabs(dp.twistZ) > 1e-4f) {
            const float a = dp.twistZ * kDegToRad * (p.z / std::max(dp.halfExtents.z, 0.05f));
            const float c = std::cos(a), s = std::sin(a);
            const float nx = p.x * c - p.y * s;
            const float ny = p.x * s + p.y * c;
            p.x = nx; p.y = ny;
        }
    }

    if (dp.useBend && std::fabs(dp.bendAngle) > 1e-4f) {
        const float theta = dp.bendAngle * kDegToRad;
        const float dirRad = dp.bendDir * kDegToRad;
        const float cd = std::cos(dirRad), sd = std::sin(dirRad);

        auto bendAlong = [&](float& u, float& v, float& w, float halfSpan) {
            const float vr = v * cd + w * sd;
            const float wr = -v * sd + w * cd;
            const float span = std::max(halfSpan * 2.0f, 0.2f);
            const float uShift = dp.bendCenter ? u : (u + halfSpan);
            const float R = span / theta;
            const float phi = uShift / R;
            const float rEff = R - wr;
            const float uNew = rEff * std::sin(phi) - (dp.bendCenter ? 0.0f : halfSpan);
            const float wNew = R - rEff * std::cos(phi);
            u = uNew;
            v = vr * cd - wNew * sd;
            w = vr * sd + wNew * cd;
        };

        if (dp.bendAxis == 0) {
            bendAlong(p.x, p.y, p.z, dp.halfExtents.x);
        } else if (dp.bendAxis == 1) {
            bendAlong(p.y, p.x, p.z, dp.halfExtents.y);
        } else {
            bendAlong(p.z, p.x, p.y, dp.halfExtents.z);
        }
    }

    if (dp.useNoise && std::fabs(dp.noiseIntensity) > 1e-4f) {
        const float freq = (dp.noiseMethod == 1 ? 160.0f : 100.0f) / std::max(dp.noiseScale, 1.0f);
        const float amp = dp.noiseIntensity * 0.002f * dp.refGlyphH;
        const Vec3 n = EvalSmoothNoise3D(p * freq, dp.noiseEvol * kDegToRad);
        if (dp.noiseMethod == 1) {
            p.x += n.x * amp;
            p.y += n.y * amp;
        } else {
            p.x += n.x * amp;
            p.y += n.y * amp;
            p.z += n.z * amp;
        }
    }

    return p;
}

Vec3 ApplyDeformNormal(Vec3 p, Vec3 n, const DeformParams& dp) {
    const float eps = std::max(1e-4f, dp.refGlyphH * 0.002f);
    const Vec3 dx = (ApplyDeformPoint({p.x + eps, p.y, p.z}, dp) - ApplyDeformPoint({p.x - eps, p.y, p.z}, dp)) * (0.5f / eps);
    const Vec3 dy = (ApplyDeformPoint({p.x, p.y + eps, p.z}, dp) - ApplyDeformPoint({p.x, p.y - eps, p.z}, dp)) * (0.5f / eps);
    const Vec3 dz = (ApplyDeformPoint({p.x, p.y, p.z + eps}, dp) - ApplyDeformPoint({p.x, p.y, p.z - eps}, dp)) * (0.5f / eps);
    // Cofactor columns of Jacobian J = [dx, dy, dz]
    const Vec3 c0 = Cross3(dy, dz);
    const Vec3 c1 = Cross3(dz, dx);
    const Vec3 c2 = Cross3(dx, dy);
    return Norm3(c0 * n.x + c1 * n.y + c2 * n.z);
}

// ---------- Embedded GLSL ES 3.00 PBR + Procedural 360 Studio IBL Shaders ----------

const char* kElement3dVert = R"(#version 300 es
precision highp float;
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNormal;
layout(location = 2) in vec2 aUv;
layout(location = 3) in float aBevel;

uniform mat4 uModel;
uniform mat4 uViewProj;
uniform mat3 uNormalMat;

out vec3 vWorldPos;
out vec3 vNormal;
out vec2 vUv;
out float vBevel;

void main() {
    vec4 wp = uModel * vec4(aPos, 1.0);
    vWorldPos = wp.xyz;
    vNormal = normalize(uNormalMat * aNormal);
    vUv = aUv;
    vBevel = aBevel;
    gl_Position = uViewProj * wp;
}
)";

const char* kElement3dFrag = R"(#version 300 es
precision highp float;

in vec3 vWorldPos;
in vec3 vNormal;
in vec2 vUv;
in float vBevel;

uniform vec3 uCamPos;
uniform sampler2D uSrcTex;
uniform int uUseSrcTex;
uniform sampler2D uEnvTex;
uniform int uHasEnvTex;

uniform vec4 uDiffuseColor;
uniform vec4 uSpecularColor;
uniform vec4 uBevelColor;
uniform float uMetallic;
uniform float uRoughness;
uniform float uShininess;
uniform float uSpecular;
uniform float uReflectivity;
uniform float uIllumination;

uniform int uEnvPreset;
uniform vec4 uEnvTint;
uniform float uEnvExposure;
uniform float uEnvRotation;

uniform int uLightingPreset;
uniform float uLightBrightness;
uniform vec4 uLightColor;
uniform float uLightAngle;
uniform float uAmbientLevel;
uniform float uGamma;

uniform int uCompLightsOn;
uniform int uCompLightCount;
uniform vec4 uCompLightDir[4];
uniform vec4 uCompLightColor[4];

out vec4 fragColor;

const float PI = 3.14159265359;

vec3 toLinear(vec3 c) {
    return pow(max(c, vec3(0.0)), vec3(2.2));
}

vec3 rotateY(vec3 v, float a) {
    float c = cos(a);
    float s = sin(a);
    return vec3(v.x * c + v.z * s, v.y, -v.x * s + v.z * c);
}

// Procedural 360-degree HDRI Studio / Town environment reflection
vec3 sampleProceduralEnv(vec3 dir, float rough, int preset) {
    float phi = atan(dir.z, dir.x);
    float y = clamp(dir.y, -1.0, 1.0);
    float blurW = mix(0.035, 0.55, rough * rough);

    vec3 skyTop = vec3(0.55, 0.62, 0.72);
    vec3 skyHoriz = vec3(0.92, 0.94, 0.98);
    vec3 groundHoriz = vec3(0.16, 0.17, 0.20);
    vec3 groundBot = vec3(0.07, 0.08, 0.10);
    vec3 boxACol = vec3(4.2, 4.1, 4.0);
    vec3 boxBCol = vec3(2.8, 3.1, 3.6);
    vec3 rimCol = vec3(2.2, 2.3, 2.5);

    if (preset == 1) {
        // Chrome Horizon: crisp dark-light studio horizon bands for sharp metallic bevels
        skyTop = vec3(0.22, 0.27, 0.36);
        skyHoriz = vec3(1.45, 1.52, 1.65);
        groundHoriz = vec3(0.06, 0.07, 0.09);
        groundBot = vec3(0.18, 0.20, 0.24);
        boxACol = vec3(5.5, 5.5, 5.8);
        boxBCol = vec3(3.4, 3.6, 4.0);
    } else if (preset == 2) {
        // Cyber Neon
        skyTop = vec3(0.08, 0.12, 0.28);
        skyHoriz = vec3(0.35, 0.85, 1.15);
        groundHoriz = vec3(0.22, 0.05, 0.18);
        groundBot = vec3(0.04, 0.03, 0.08);
        boxACol = vec3(0.6, 3.8, 4.8);
        boxBCol = vec3(4.4, 0.8, 2.8);
        rimCol = vec3(2.6, 1.2, 3.8);
    } else if (preset == 3) {
        // Warm Sunset
        skyTop = vec3(0.22, 0.26, 0.45);
        skyHoriz = vec3(1.45, 0.82, 0.42);
        groundHoriz = vec3(0.24, 0.14, 0.10);
        groundBot = vec3(0.08, 0.05, 0.04);
        boxACol = vec3(4.8, 2.9, 1.6);
        boxBCol = vec3(2.2, 2.5, 3.4);
    } else if (preset == 4) {
        // Clean Blue
        skyTop = vec3(0.18, 0.42, 0.82);
        skyHoriz = vec3(0.78, 0.92, 1.15);
        groundHoriz = vec3(0.14, 0.20, 0.30);
        groundBot = vec3(0.06, 0.09, 0.15);
        boxACol = vec3(3.6, 4.3, 5.2);
        boxBCol = vec3(2.2, 3.2, 4.4);
    }

    float upMask = smoothstep(-blurW, blurW, y);
    vec3 skyGrad = mix(skyHoriz, skyTop, pow(max(y, 0.0), 0.55));
    vec3 gndGrad = mix(groundHoriz, groundBot, pow(max(-y, 0.0), 0.6));
    vec3 env = mix(gndGrad, skyGrad, upMask);

    // Town / studio architectural horizon modulation for realistic reflection breakup
    float skyline = 0.55 + 0.45 * sin(phi * 3.0 + 0.4) * cos(phi * 5.0 - 0.7);
    float horizBand = exp(-abs(y) * mix(16.0, 4.0, rough));
    env *= mix(1.0, 0.65 + 0.65 * skyline, horizBand * 0.65);

    // Overhead key softbox
    float topBox = smoothstep(0.62 - blurW * 0.6, 0.78 + blurW * 0.2, y) *
                   smoothstep(0.45 + blurW, 0.10, abs(sin(phi * 0.5)));
    // Side studio strip softboxes (left & right)
    float sideA = smoothstep(0.55 + blurW, 0.88 - blurW * 0.3, cos(phi - 0.85)) *
                  smoothstep(-0.35 - blurW, 0.10, y) * smoothstep(0.75 + blurW, 0.25, y);
    float sideB = smoothstep(0.55 + blurW, 0.88 - blurW * 0.3, cos(phi + 2.15)) *
                  smoothstep(-0.25 - blurW, 0.15, y) * smoothstep(0.80 + blurW, 0.30, y);
    // Bright specular rim bar behind/above
    float backStrip = smoothstep(0.65 + blurW, 0.92 - blurW * 0.2, cos(phi - 3.0)) *
                      smoothstep(-0.10 - blurW, 0.35, y) * smoothstep(0.70 + blurW, 0.35, y);

    float sharpness = mix(1.0, 0.28, rough);
    env += boxACol * (topBox * 0.85 + sideA * 0.95) * sharpness;
    env += boxBCol * (sideB * 0.85) * sharpness;
    env += rimCol * (backStrip * 0.75) * sharpness;

    return env;
}

vec3 evalEnv(vec3 dir, float rough) {
    vec3 rd = normalize(rotateY(dir, uEnvRotation));
    if (uHasEnvTex == 1) {
        vec2 eqUv = vec2(atan(rd.z, rd.x) / (2.0 * PI) + 0.5, acos(clamp(rd.y, -1.0, 1.0)) / PI);
        vec3 texCol = toLinear(texture(uEnvTex, eqUv).rgb);
        // Add subtle studio specular lift on bright regions so metallic reflections pop
        float luma = dot(texCol, vec3(0.2126, 0.7152, 0.0722));
        texCol *= mix(1.0, 2.2, smoothstep(0.65, 0.98, luma) * (1.0 - rough * 0.7));
        return texCol * toLinear(uEnvTint.rgb) * uEnvExposure;
    }
    return sampleProceduralEnv(rd, rough, uEnvPreset) * toLinear(uEnvTint.rgb) * uEnvExposure;
}

float distributionGGX(vec3 N, vec3 H, float roughness) {
    float a = roughness * roughness;
    float a2 = a * a;
    float NdotH = max(dot(N, H), 0.0);
    float NdotH2 = NdotH * NdotH;
    float denom = (NdotH2 * (a2 - 1.0) + 1.0);
    return a2 / max(PI * denom * denom, 1e-5);
}

float geometrySchlickGGX(float NdotV, float roughness) {
    float r = roughness + 1.0;
    float k = (r * r) / 8.0;
    return NdotV / max(NdotV * (1.0 - k) + k, 1e-5);
}

float geometrySmith(vec3 N, vec3 V, vec3 L, float roughness) {
    return geometrySchlickGGX(max(dot(N, V), 0.0), roughness) *
           geometrySchlickGGX(max(dot(N, L), 0.0), roughness);
}

vec3 fresnelSchlick(float cosTheta, vec3 F0) {
    return F0 + (1.0 - F0) * pow(clamp(1.0 - cosTheta, 0.0, 1.0), 5.0);
}

vec3 fresnelSchlickRoughness(float cosTheta, vec3 F0, float roughness) {
    return F0 + (max(vec3(1.0 - roughness), F0) - F0) * pow(clamp(1.0 - cosTheta, 0.0, 1.0), 5.0);
}

vec3 evalDirectLight(vec3 N, vec3 V, vec3 L, vec3 radiance, vec3 albedo, float metallic, float roughness, vec3 F0) {
    float NdotL = max(dot(N, L), 0.0);
    if (NdotL <= 0.0) return vec3(0.0);
    vec3 H = normalize(V + L);
    float NDF = distributionGGX(N, H, roughness);
    float G = geometrySmith(N, V, L, roughness);
    vec3 F = fresnelSchlick(max(dot(H, V), 0.0), F0);

    vec3 num = NDF * G * F;
    float denom = 4.0 * max(dot(N, V), 0.0) * NdotL + 1e-4;
    vec3 specularBRDF = num / denom;

    vec3 kS = F;
    vec3 kD = (vec3(1.0) - kS) * (1.0 - metallic);
    return (kD * albedo / PI + specularBRDF) * radiance * NdotL;
}

void main() {
    vec3 N = normalize(vNormal);
    if (!gl_FrontFacing) N = -N;
    vec3 V = normalize(uCamPos - vWorldPos);

    vec4 baseSample = vec4(1.0);
    if (uUseSrcTex == 1) {
        baseSample = texture(uSrcTex, vUv);
    }
    vec3 diffLin = toLinear(uDiffuseColor.rgb * baseSample.rgb);
    if (vBevel > 0.5 && uBevelColor.a > 0.01) {
        vec3 bevLin = toLinear(uBevelColor.rgb);
        diffLin = mix(diffLin, bevLin, uBevelColor.a);
    }

    vec3 specLin = toLinear(uSpecularColor.rgb);
    float metallic = clamp(uMetallic, 0.0, 1.0);
    float glossFactor = mix(1.35, 0.40, clamp(uShininess * 0.5, 0.0, 1.0));
    float rough = clamp(uRoughness * glossFactor, 0.045, 1.0);
    float specStrength = clamp(uSpecular, 0.0, 4.0);
    float reflStrength = clamp(uReflectivity, 0.0, 2.0);

    vec3 F0 = mix(vec3(0.04) * specLin * specStrength,
                  diffLin * mix(vec3(1.0), specLin, 0.25),
                  metallic);

    vec3 Lo = vec3(0.0);
    float lightGain = max(0.0, uLightBrightness * 0.01);
    vec3 lightTint = toLinear(uLightColor.rgb);

    // Preset light rig matching Element 3D lighting styles
    vec3 keyDir = normalize(rotateY(normalize(vec3(0.45, 0.65, 0.85)), uLightAngle));
    vec3 fillDir = normalize(rotateY(normalize(vec3(-0.75, -0.15, 0.55)), uLightAngle));
    vec3 rimDir = normalize(rotateY(normalize(vec3(-0.15, 0.85, -0.65)), uLightAngle));

    vec3 keyCol = vec3(2.2, 2.15, 2.1);
    vec3 fillCol = vec3(0.55, 0.62, 0.72);
    vec3 rimCol = vec3(0.85, 0.90, 1.00);
    float ambScale = 0.22;

    if (uLightingPreset == 0) {
        // None: gentle default studio front light so geometry stays readable
        keyCol = vec3(0.95);
        fillCol = vec3(0.35);
        rimCol = vec3(0.30);
        ambScale = 0.35;
    } else if (uLightingPreset == 2 || uLightingPreset == 5) {
        // Clean Blue / Spot Blue
        keyCol = vec3(1.8, 2.2, 2.8);
        fillCol = vec3(0.4, 0.7, 1.1);
        rimCol = vec3(0.9, 1.4, 2.2);
    } else if (uLightingPreset == 3 || uLightingPreset == 6 || uLightingPreset == 7) {
        // Warm / Sun / Sun Set
        keyCol = vec3(2.7, 2.0, 1.35);
        fillCol = vec3(0.5, 0.55, 0.78);
        rimCol = vec3(1.6, 1.0, 0.6);
    } else if (uLightingPreset == 9 || uLightingPreset == 10 || uLightingPreset == 17) {
        // Dramatic / Cinema / Dark
        keyCol = vec3(2.8, 2.6, 2.4);
        fillCol = vec3(0.18, 0.24, 0.38);
        rimCol = vec3(1.8, 1.9, 2.2);
        ambScale = 0.10;
    } else if (uLightingPreset == 18) {
        // Red
        keyCol = vec3(2.8, 0.45, 0.35);
        fillCol = vec3(0.45, 0.12, 0.18);
        rimCol = vec3(1.8, 0.35, 0.35);
    } else if (uLightingPreset == 19) {
        // 100 Ambient
        keyCol = vec3(1.2);
        fillCol = vec3(0.9);
        rimCol = vec3(0.6);
        ambScale = 0.75;
    } else if (uLightingPreset == 13 || uLightingPreset == 12) {
        // Product / 360
        keyCol = vec3(2.3, 2.3, 2.3);
        fillCol = vec3(0.95, 0.98, 1.05);
        rimCol = vec3(1.3, 1.35, 1.4);
        ambScale = 0.32;
    }

    Lo += evalDirectLight(N, V, keyDir, keyCol * lightTint * lightGain, diffLin, metallic, rough, F0);
    Lo += evalDirectLight(N, V, fillDir, fillCol * lightTint * lightGain, diffLin, metallic, rough, F0);
    Lo += evalDirectLight(N, V, rimDir, rimCol * lightTint * lightGain, diffLin, metallic, rough, F0);

    // Composition lights
    if (uCompLightsOn == 1) {
        for (int i = 0; i < 4; ++i) {
            if (i >= uCompLightCount) break;
            vec4 ld = uCompLightDir[i];
            vec4 lc = uCompLightColor[i];
            int ltype = int(ld.w + 0.5);
            vec3 lCol = toLinear(lc.rgb) * lc.a * 2.0;
            if (ltype == 0) {
                Lo += diffLin * (1.0 - metallic) * lCol * 0.45;
            } else {
                vec3 L = ltype == 2 ? normalize(ld.xyz - vWorldPos) : normalize(-ld.xyz);
                Lo += evalDirectLight(N, V, L, lCol, diffLin, metallic, rough, F0);
            }
        }
    }

    // Studio IBL diffuse + specular
    vec3 R = reflect(-V, N);
    float NdotV = max(dot(N, V), 0.0);
    vec3 F_ibl = fresnelSchlickRoughness(NdotV, F0, rough);
    vec3 kD_ibl = (1.0 - F_ibl) * (1.0 - metallic);

    vec3 irradiance = evalEnv(N, 0.95);
    vec3 diffuseIBL = irradiance * diffLin * kD_ibl * ambScale * uAmbientLevel;

    vec3 prefiltered = evalEnv(R, rough);
    float envScale = reflStrength * mix(0.45, 1.25, metallic) * (0.6 + 0.4 * specStrength);
    vec3 specIBL = prefiltered * F_ibl * envScale;

    // Self-illumination
    vec3 emissive = diffLin * max(0.0, uIllumination);

    vec3 hdr = Lo + diffuseIBL + specIBL + emissive;

    // Filmic ACES-inspired soft shoulder tone map
    vec3 mapped = (hdr * (2.51 * hdr + 0.03)) / (hdr * (2.43 * hdr + 0.59) + 0.14);
    mapped = clamp(mapped, 0.0, 1.0);

    float invGamma = 1.0 / max(uGamma, 0.1);
    vec3 srgb = pow(max(mapped, vec3(0.0)), vec3(invGamma));
    float outAlpha = clamp(uDiffuseColor.a * (uUseSrcTex == 1 ? baseSample.a : 1.0), 0.0, 1.0);
    fragColor = vec4(clamp(srgb, 0.0, 1.0) * outAlpha, outAlpha);
}
)";

GLuint CompileShader(GLenum type, const char* src) {
    GLuint sh = glCreateShader(type);
    if (!sh) return 0;
    glShaderSource(sh, 1, &src, nullptr);
    glCompileShader(sh);
    GLint ok = 0;
    glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char logBuf[512];
        glGetShaderInfoLog(sh, sizeof(logBuf), nullptr, logBuf);
        E3D_LOGE("Shader compile failed: %s", logBuf);
        glDeleteShader(sh);
        return 0;
    }
    return sh;
}

GLuint BuildPbrProgram() {
    GLuint vs = CompileShader(GL_VERTEX_SHADER, kElement3dVert);
    GLuint fs = CompileShader(GL_FRAGMENT_SHADER, kElement3dFrag);
    if (!vs || !fs) {
        if (vs) glDeleteShader(vs);
        if (fs) glDeleteShader(fs);
        return 0;
    }
    GLuint prog = glCreateProgram();
    glAttachShader(prog, vs);
    glAttachShader(prog, fs);
    glLinkProgram(prog);
    glDeleteShader(vs);
    glDeleteShader(fs);
    GLint ok = 0;
    glGetProgramiv(prog, GL_LINK_STATUS, &ok);
    if (!ok) {
        char logBuf[512];
        glGetProgramInfoLog(prog, sizeof(logBuf), nullptr, logBuf);
        E3D_LOGE("Program link failed: %s", logBuf);
        glDeleteProgram(prog);
        return 0;
    }
    return prog;
}

// ---------- Per-EGLContext GL Cache ----------

struct CachedGpuMesh {
    std::unique_ptr<BaseMesh> base;
    GLuint vao = 0;
    GLuint vbo = 0;
    GLuint ibo = 0;
    uint64_t lastUsedSeq = 0;
};

struct Element3dContextState {
    std::mutex mutex;
    GLuint prog = 0;
    GLint locModel = -1;
    GLint locViewProj = -1;
    GLint locNormalMat = -1;
    GLint locCamPos = -1;
    GLint locSrcTex = -1;
    GLint locUseSrcTex = -1;
    GLint locEnvTex = -1;
    GLint locHasEnvTex = -1;
    GLint locDiffuseColor = -1;
    GLint locSpecularColor = -1;
    GLint locBevelColor = -1;
    GLint locMetallic = -1;
    GLint locRoughness = -1;
    GLint locShininess = -1;
    GLint locSpecular = -1;
    GLint locReflectivity = -1;
    GLint locIllumination = -1;
    GLint locEnvPreset = -1;
    GLint locEnvTint = -1;
    GLint locEnvExposure = -1;
    GLint locEnvRotation = -1;
    GLint locLightingPreset = -1;
    GLint locLightBrightness = -1;
    GLint locLightColor = -1;
    GLint locLightAngle = -1;
    GLint locAmbientLevel = -1;
    GLint locGamma = -1;
    GLint locCompLightsOn = -1;
    GLint locCompLightCount = -1;
    GLint locCompLightDir = -1;
    GLint locCompLightColor = -1;

    // Render FBO with GL_DEPTH_COMPONENT24 (MSAA when supported)
    GLuint msaaFbo = 0;
    GLuint msaaColorRbo = 0;
    GLuint msaaDepthRbo = 0;
    int fboW = 0;
    int fboH = 0;
    int fboSamples = 0;

    // Dynamic deform VAO/VBO/IBO
    GLuint dynVao = 0;
    GLuint dynVbo = 0;
    GLuint dynIbo = 0;

    std::unordered_map<uint64_t, CachedGpuMesh> meshCache;
    uint64_t meshSeq = 0;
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

void DeleteGpuMesh(CachedGpuMesh& gm) {
    if (gm.vao) { glDeleteVertexArrays(1, &gm.vao); gm.vao = 0; }
    if (gm.vbo) { glDeleteBuffers(1, &gm.vbo); gm.vbo = 0; }
    if (gm.ibo) { glDeleteBuffers(1, &gm.ibo); gm.ibo = 0; }
}

void ReleaseRenderFbo(Element3dContextState& st) {
    if (st.msaaFbo) { glDeleteFramebuffers(1, &st.msaaFbo); st.msaaFbo = 0; }
    if (st.msaaColorRbo) { glDeleteRenderbuffers(1, &st.msaaColorRbo); st.msaaColorRbo = 0; }
    if (st.msaaDepthRbo) { glDeleteRenderbuffers(1, &st.msaaDepthRbo); st.msaaDepthRbo = 0; }
    st.fboW = 0;
    st.fboH = 0;
    st.fboSamples = 0;
}

void DestroyContextState(Element3dContextState& st, bool purgePrograms) {
    std::lock_guard<std::mutex> lock(st.mutex);
    ReleaseRenderFbo(st);
    for (auto& kv : st.meshCache) {
        DeleteGpuMesh(kv.second);
    }
    st.meshCache.clear();
    if (st.dynVao) { glDeleteVertexArrays(1, &st.dynVao); st.dynVao = 0; }
    if (st.dynVbo) { glDeleteBuffers(1, &st.dynVbo); st.dynVbo = 0; }
    if (st.dynIbo) { glDeleteBuffers(1, &st.dynIbo); st.dynIbo = 0; }
    if (purgePrograms && st.prog) {
        glDeleteProgram(st.prog);
        st.prog = 0;
    }
}

void BindVertexAttribs() {
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex3D), reinterpret_cast<const void*>(offsetof(Vertex3D, px)));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex3D), reinterpret_cast<const void*>(offsetof(Vertex3D, nx)));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, sizeof(Vertex3D), reinterpret_cast<const void*>(offsetof(Vertex3D, u)));
    glEnableVertexAttribArray(3);
    glVertexAttribPointer(3, 1, GL_FLOAT, GL_FALSE, sizeof(Vertex3D), reinterpret_cast<const void*>(offsetof(Vertex3D, isBevel)));
}

bool EnsureProgram(Element3dContextState& st) {
    if (st.prog) return true;
    st.prog = BuildPbrProgram();
    if (!st.prog) return false;
    st.locModel = glGetUniformLocation(st.prog, "uModel");
    st.locViewProj = glGetUniformLocation(st.prog, "uViewProj");
    st.locNormalMat = glGetUniformLocation(st.prog, "uNormalMat");
    st.locCamPos = glGetUniformLocation(st.prog, "uCamPos");
    st.locSrcTex = glGetUniformLocation(st.prog, "uSrcTex");
    st.locUseSrcTex = glGetUniformLocation(st.prog, "uUseSrcTex");
    st.locEnvTex = glGetUniformLocation(st.prog, "uEnvTex");
    st.locHasEnvTex = glGetUniformLocation(st.prog, "uHasEnvTex");
    st.locDiffuseColor = glGetUniformLocation(st.prog, "uDiffuseColor");
    st.locSpecularColor = glGetUniformLocation(st.prog, "uSpecularColor");
    st.locBevelColor = glGetUniformLocation(st.prog, "uBevelColor");
    st.locMetallic = glGetUniformLocation(st.prog, "uMetallic");
    st.locRoughness = glGetUniformLocation(st.prog, "uRoughness");
    st.locShininess = glGetUniformLocation(st.prog, "uShininess");
    st.locSpecular = glGetUniformLocation(st.prog, "uSpecular");
    st.locReflectivity = glGetUniformLocation(st.prog, "uReflectivity");
    st.locIllumination = glGetUniformLocation(st.prog, "uIllumination");
    st.locEnvPreset = glGetUniformLocation(st.prog, "uEnvPreset");
    st.locEnvTint = glGetUniformLocation(st.prog, "uEnvTint");
    st.locEnvExposure = glGetUniformLocation(st.prog, "uEnvExposure");
    st.locEnvRotation = glGetUniformLocation(st.prog, "uEnvRotation");
    st.locLightingPreset = glGetUniformLocation(st.prog, "uLightingPreset");
    st.locLightBrightness = glGetUniformLocation(st.prog, "uLightBrightness");
    st.locLightColor = glGetUniformLocation(st.prog, "uLightColor");
    st.locLightAngle = glGetUniformLocation(st.prog, "uLightAngle");
    st.locAmbientLevel = glGetUniformLocation(st.prog, "uAmbientLevel");
    st.locGamma = glGetUniformLocation(st.prog, "uGamma");
    st.locCompLightsOn = glGetUniformLocation(st.prog, "uCompLightsOn");
    st.locCompLightCount = glGetUniformLocation(st.prog, "uCompLightCount");
    st.locCompLightDir = glGetUniformLocation(st.prog, "uCompLightDir[0]");
    st.locCompLightColor = glGetUniformLocation(st.prog, "uCompLightColor[0]");
    return true;
}

bool EnsureRenderFbo(Element3dContextState& st, int w, int h) {
    if (st.msaaFbo && st.fboW == w && st.fboH == h) return true;
    ReleaseRenderFbo(st);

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
        ReleaseRenderFbo(st);
        if (s == 0) break;
    }
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    return false;
}

uint64_t ComputeMeshKey(
    uint64_t outlineHash,
    bool hasOutlines,
    float aspect,
    float extrude,
    float expand,
    float bevelSize,
    float bevelDepth,
    float bevelCurve,
    int bevelSegs) {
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
    mixF(extrude);
    mixF(expand);
    mixF(bevelSize);
    mixF(bevelDepth);
    mixF(bevelCurve);
    mixVal(static_cast<uint64_t>(bevelSegs));
    return h;
}

CachedGpuMesh* GetOrBuildGpuMesh(
    Element3dContextState& st,
    const Element3dGeometryInput& input,
    float aspect,
    float extrude,
    float expand,
    float bevelSize,
    float bevelDepth,
    float bevelCurve,
    int bevelSegs) {
    const uint64_t key = ComputeMeshKey(
        input.outlineHash, input.hasOutlines && !input.glyphs.empty(),
        aspect, extrude, expand, bevelSize, bevelDepth, bevelCurve, bevelSegs);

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
        DeleteGpuMesh(vic->second);
        st.meshCache.erase(vic);
    }

    std::unique_ptr<BaseMesh> base = BuildBaseMesh(
        input, aspect, extrude, expand, bevelSize, bevelDepth, bevelCurve, bevelSegs);
    if (!base || base->verts.empty() || base->indices.empty()) return nullptr;

    CachedGpuMesh gm;
    gm.base = std::move(base);
    gm.lastUsedSeq = ++st.meshSeq;

    glGenVertexArrays(1, &gm.vao);
    glGenBuffers(1, &gm.vbo);
    glGenBuffers(1, &gm.ibo);

    glBindVertexArray(gm.vao);
    glBindBuffer(GL_ARRAY_BUFFER, gm.vbo);
    glBufferData(GL_ARRAY_BUFFER,
                 static_cast<GLsizeiptr>(gm.base->verts.size() * sizeof(Vertex3D)),
                 gm.base->verts.data(), GL_STATIC_DRAW);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, gm.ibo);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER,
                 static_cast<GLsizeiptr>(gm.base->indices.size() * sizeof(uint32_t)),
                 gm.base->indices.data(), GL_STATIC_DRAW);
    BindVertexAttribs();
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);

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

    auto hasParam = [&](const char* name) -> bool {
        if (def.defaults.find(name) != def.defaults.end()) return true;
        for (const Property& prop : layerEffect.props) {
            if (prop.name == name) return true;
        }
        return false;
    };

    auto evalColor = [&](const char* name, float defR, float defG, float defB, float defA, float out[4]) {
        // Color Anim stores {A, R, G, B}
        out[0] = std::clamp(evalParam(name, 1, defR), 0.0f, 1.0f);
        out[1] = std::clamp(evalParam(name, 2, defG), 0.0f, 1.0f);
        out[2] = std::clamp(evalParam(name, 3, defB), 0.0f, 1.0f);
        out[3] = std::clamp(evalParam(name, 0, defA), 0.0f, 1.0f);
    };

    const float extrude = std::clamp(evalParam("extrude", 0, 1.0f), 0.0f, 100.0f);
    const float expand = std::clamp(evalParam("expand", 0, 0.0f), -20.0f, 40.0f);
    const float bevelSize = std::clamp(evalParam("bevelSize", 0, 0.5f), 0.0f, 100.0f);
    const float bevelDepth = std::clamp(evalParam("bevelDepth", 0, 1.0f), -100.0f, 100.0f);
    const float bevelCurve = std::clamp(evalParam("bevelCurve", 0, 1.0f), -1.0f, 1.0f);
    const int bevelSegs = std::clamp(static_cast<int>(std::lround(evalParam("bevelSegments", 0, 3.0f))), 0, 16);

    const float aspect = static_cast<float>(width) / static_cast<float>(height);

    Element3dContextState& st = GetContextState();
    std::lock_guard<std::mutex> lock(st.mutex);

    if (!EnsureProgram(st) || !EnsureRenderFbo(st, width, height)) {
        if (grContext) grContext->resetContext(kAll_GrBackendState);
        return false;
    }

    CachedGpuMesh* gpuMesh = GetOrBuildGpuMesh(
        st, frame.element3d, aspect, extrude, expand, bevelSize, bevelDepth, bevelCurve, bevelSegs);
    if (!gpuMesh || !gpuMesh->base || gpuMesh->base->slices.empty()) {
        if (grContext) grContext->resetContext(kAll_GrBackendState);
        return false;
    }
    const BaseMesh& base = *gpuMesh->base;

    // World & group transform parameters
    const float groupSize = std::max(0.0f, evalParam("groupSize", 0, 10.0f));
    const float worldScale = std::max(0.0f, evalParam("worldScale", 0, 1.0f));
    const float totalScale = worldScale * (groupSize * 0.1f);
    const float worldPosX = evalParam("worldPosX", 0, 0.0f);
    const float worldPosY = evalParam("worldPosY", 0, 0.0f);
    const float worldPosZ = evalParam("worldPosZ", 0, 0.0f);
    const float worldRotX = evalParam("worldRotX", 0, 0.0f);
    const float worldRotY = evalParam("worldRotY", 0, 0.0f);
    const float worldRotZ = evalParam("worldRotZ", 0, 0.0f);
    const int worldRotOrder = std::clamp(static_cast<int>(std::lround(evalParam("worldRotOrder", 0, 0.0f))), 0, 5);

    const float unitPerPx = 2.0f / static_cast<float>(std::max(1, height));
    const Vec3 worldOffset{worldPosX * unitPerPx, -worldPosY * unitPerPx, worldPosZ * unitPerPx};
    const Mat4 matWorldRot = EulerMat4(worldRotX, worldRotY, worldRotZ, worldRotOrder);
    const Mat4 matWorldNoPos =
        Mat4::Translate(base.groupCenter) *
        matWorldRot *
        Mat4::Scale(totalScale) *
        Mat4::Translate(base.groupCenter * -1.0f);
    const Mat4 matWorldFull = Mat4::Translate(worldOffset) * matWorldNoPos;

    // Multi-Object parameters
    const bool moEnable = evalParam("moEnable", 0, 1.0f) > 0.5f;
    const float moSize = std::max(0.0f, evalParam("moSize", 0, 1.0f));
    const float moSizeRandom = std::max(0.0f, evalParam("moSizeRandom", 0, 0.0f));
    const float moRotX = evalParam("moRotX", 0, 0.0f);
    const float moRotY = evalParam("moRotY", 0, 0.0f);
    const float moRotZ = evalParam("moRotZ", 0, 0.0f);
    const int moRotOrder = std::clamp(static_cast<int>(std::lround(evalParam("moRotOrder", 0, 0.0f))), 0, 5);
    const float moRotRandom = evalParam("moRotRandom", 0, 0.0f);
    const float moDisplace = evalParam("moDisplace", 0, 0.0f);
    const float moDisplaceRandom = std::max(0.0f, evalParam("moDisplaceRandom", 0, 0.0f));
    const float moScatter = std::max(0.0f, evalParam("moScatter", 0, 0.0f));
    const float moNoise = evalParam("moNoise", 0, 0.0f);
    const float moNoiseScale = std::max(0.0f, evalParam("moNoiseScale", 0, 1.0f));
    const float moNoiseEvolution = evalParam("moNoiseEvolution", 0, 0.0f);
    const float moSeedRaw = hasParam("moSeed") ? evalParam("moSeed", 0, 5000.0f) : evalParam("aeSeed", 0, 5000.0f);
    const uint32_t moSeed = static_cast<uint32_t>(std::max<int64_t>(0, std::llround(moSeedRaw)));

    const size_t glyphCount = base.slices.size();
    std::vector<Mat4> moMats(glyphCount, Mat4::Identity());
    const Vec3 G = base.groupCenter;

    if (moEnable) {
        const float noisePhase = moNoiseEvolution * kDegToRad;
        for (size_t gi = 0; gi < glyphCount; ++gi) {
            const uint32_t ugi = static_cast<uint32_t>(gi);
            const Vec3 Ci = base.slices[gi].centroid;

            const float gScale = std::max(0.0f, moSize * (1.0f + moSizeRandom * 0.01f * RandSigned(moSeed, ugi, 3u)));
            const float rx = moRotX + (moRotRandom != 0.0f ? moRotRandom * RandSigned(moSeed, ugi, 0u) : 0.0f);
            const float ry = moRotY + (moRotRandom != 0.0f ? moRotRandom * RandSigned(moSeed, ugi, 1u) : 0.0f);
            const float rz = moRotZ + (moRotRandom != 0.0f ? moRotRandom * RandSigned(moSeed, ugi, 2u) : 0.0f);

            const float dispFactor = 1.0f + moDisplace + (moDisplaceRandom * 0.01f) * RandSigned(moSeed, ugi, 4u);
            Vec3 newCenter = G + (Ci - G) * dispFactor;

            if (moScatter > 1e-5f) {
                const float scAmp = moScatter * 0.008f * base.refGlyphH;
                newCenter.x += RandSigned(moSeed, ugi, 5u) * scAmp;
                newCenter.y += RandSigned(moSeed, ugi, 6u) * scAmp;
                newCenter.z += RandSigned(moSeed, ugi, 7u) * scAmp;
            }
            if (std::fabs(moNoise) > 1e-5f) {
                const Vec3 nv = EvalSmoothNoise3D(Ci * (2.5f * std::max(0.05f, moNoiseScale)), noisePhase);
                const float nAmp = moNoise * 0.004f * base.refGlyphH;
                newCenter = newCenter + nv * nAmp;
            }
            // Tiny deterministic Z micro-offset prevents coplanar Z-fighting when letters collapse to center
            if (std::fabs(moDisplace) > 1e-3f || moDisplaceRandom > 1e-3f) {
                newCenter.z += static_cast<float>(gi % 16) * 2e-5f;
            }

            moMats[gi] =
                Mat4::Translate(newCenter) *
                EulerMat4(rx, ry, rz, moRotOrder) *
                Mat4::Scale(gScale) *
                Mat4::Translate(Ci * -1.0f);
        }
    }

    // Deform parameters: strictly guarded by master toggle AND individual sub-toggles
    DeformParams dp;
    const bool deformMaster = evalParam("deform", 0, 0.0f) > 0.5f;
    if (deformMaster) {
        dp.useTwist = evalParam("twist", 0, 0.0f) > 0.5f;
        dp.useBend = evalParam("bend", 0, 0.0f) > 0.5f;
        dp.useTaper = evalParam("taper", 0, 0.0f) > 0.5f;
        dp.useNoise = evalParam("noise", 0, 0.0f) > 0.5f;
        dp.enabled = dp.useTwist || dp.useBend || dp.useTaper || dp.useNoise;
    }

    // Pre-deform group bounding box (after MO) for camera framing and deform normalization
    Vec3 minPreWorld{1e9f, 1e9f, 1e9f};
    Vec3 maxPreWorld{-1e9f, -1e9f, -1e9f};
    for (size_t gi = 0; gi < glyphCount; ++gi) {
        const auto& sl = base.slices[gi];
        const Mat4 mMo = moMats[gi];
        for (int cx = 0; cx < 2; ++cx) {
            for (int cy = 0; cy < 2; ++cy) {
                for (int cz = 0; cz < 2; ++cz) {
                    const Vec3 corner{
                        cx ? sl.maxLocal.x : sl.minLocal.x,
                        cy ? sl.maxLocal.y : sl.minLocal.y,
                        cz ? sl.maxLocal.z : sl.minLocal.z};
                    const Vec3 p = mMo.TransformPoint(corner);
                    minPreWorld.x = std::min(minPreWorld.x, p.x);
                    minPreWorld.y = std::min(minPreWorld.y, p.y);
                    minPreWorld.z = std::min(minPreWorld.z, p.z);
                    maxPreWorld.x = std::max(maxPreWorld.x, p.x);
                    maxPreWorld.y = std::max(maxPreWorld.y, p.y);
                    maxPreWorld.z = std::max(maxPreWorld.z, p.z);
                }
            }
        }
    }

    std::vector<Vertex3D> dynVerts;
    std::vector<uint32_t> dynIndices;
    Vec3 minCamSpace{1e9f, 1e9f, 1e9f};
    Vec3 maxCamSpace{-1e9f, -1e9f, -1e9f};

    if (dp.enabled) {
        dp.twistX = evalParam("twistX", 0, 0.0f);
        dp.twistY = evalParam("twistY", 0, 0.0f);
        dp.twistZ = evalParam("twistZ", 0, 0.0f);
        dp.bendAxis = std::clamp(static_cast<int>(std::lround(evalParam("bendAxis", 0, 0.0f))), 0, 2);
        dp.bendAngle = evalParam("bendAngle", 0, 0.0f);
        dp.bendDir = evalParam("bendDirection", 0, 0.0f);
        dp.bendCenter = evalParam("bendCenter", 0, 0.0f) > 0.5f;
        dp.taperAmount = evalParam("taperAmount", 0, 0.0f);
        dp.taperCurve = evalParam("taperCurve", 0, 0.0f);
        dp.taperSym = evalParam("taperSymmetrical", 0, 0.0f) > 0.5f;
        dp.noiseMethod = std::clamp(static_cast<int>(std::lround(evalParam("noiseMethod", 0, 0.0f))), 0, 2);
        dp.noiseIntensity = evalParam("noiseIntensity", 0, 0.0f);
        dp.noiseScale = evalParam("noiseScale", 0, 100.0f);
        dp.noiseEvol = evalParam("noiseEvolution", 0, 0.0f);
        dp.halfExtents = {
            std::max(0.05f, (maxPreWorld.x - minPreWorld.x) * 0.5f),
            std::max(0.05f, (maxPreWorld.y - minPreWorld.y) * 0.5f),
            std::max(0.02f, (maxPreWorld.z - minPreWorld.z) * 0.5f)};
        dp.refGlyphH = base.refGlyphH;

        dynVerts.resize(base.verts.size());
        dynIndices = base.indices;
        for (size_t gi = 0; gi < glyphCount; ++gi) {
            const auto& sl = base.slices[gi];
            const Mat4& mMo = moMats[gi];
            float nMo[9];
            ComputeNormalMat3(mMo, nMo);
            for (uint32_t vi = 0; vi < sl.vertCount; ++vi) {
                const Vertex3D& src = base.verts[sl.vertOffset + vi];
                const Vec3 pMo = mMo.TransformPoint({src.px, src.py, src.pz});
                const Vec3 nMoVec = Norm3({
                    nMo[0] * src.nx + nMo[3] * src.ny + nMo[6] * src.nz,
                    nMo[1] * src.nx + nMo[4] * src.ny + nMo[7] * src.nz,
                    nMo[2] * src.nx + nMo[5] * src.ny + nMo[8] * src.nz});
                Vertex3D dst = src;
                dst.px = pMo.x; dst.py = pMo.y; dst.pz = pMo.z;
                dst.nx = nMoVec.x; dst.ny = nMoVec.y; dst.nz = nMoVec.z;
                dynVerts[sl.vertOffset + vi] = dst;
            }
        }
        SubdivideMeshForDeform(dynVerts, dynIndices, base.refGlyphH * 0.14f);
        for (Vertex3D& v : dynVerts) {
            const Vec3 p0{v.px, v.py, v.pz};
            const Vec3 pd = ApplyDeformPoint(p0, dp);
            const Vec3 nd = ApplyDeformNormal(p0, {v.nx, v.ny, v.nz}, dp);
            v.px = pd.x; v.py = pd.y; v.pz = pd.z;
            v.nx = nd.x; v.ny = nd.y; v.nz = nd.z;
            const Vec3 pw = matWorldNoPos.TransformPoint(pd);
            minCamSpace.x = std::min(minCamSpace.x, pw.x);
            minCamSpace.y = std::min(minCamSpace.y, pw.y);
            minCamSpace.z = std::min(minCamSpace.z, pw.z);
            maxCamSpace.x = std::max(maxCamSpace.x, pw.x);
            maxCamSpace.y = std::max(maxCamSpace.y, pw.y);
            maxCamSpace.z = std::max(maxCamSpace.z, pw.z);
        }
    } else {
        for (size_t gi = 0; gi < glyphCount; ++gi) {
            const auto& sl = base.slices[gi];
            const Mat4 mFullNoPos = matWorldNoPos * moMats[gi];
            for (int cx = 0; cx < 2; ++cx) {
                for (int cy = 0; cy < 2; ++cy) {
                    for (int cz = 0; cz < 2; ++cz) {
                        const Vec3 corner{
                            cx ? sl.maxLocal.x : sl.minLocal.x,
                            cy ? sl.maxLocal.y : sl.minLocal.y,
                            cz ? sl.maxLocal.z : sl.minLocal.z};
                        const Vec3 pw = mFullNoPos.TransformPoint(corner);
                        minCamSpace.x = std::min(minCamSpace.x, pw.x);
                        minCamSpace.y = std::min(minCamSpace.y, pw.y);
                        minCamSpace.z = std::min(minCamSpace.z, pw.z);
                        maxCamSpace.x = std::max(maxCamSpace.x, pw.x);
                        maxCamSpace.y = std::max(maxCamSpace.y, pw.y);
                        maxCamSpace.z = std::max(maxCamSpace.z, pw.z);
                    }
                }
            }
        }
    }

    // Perspective Camera (FOV 45 deg) dynamically framed from 3D bounds so rotated/extruded glyphs never clip
    constexpr float kFovY = 45.0f;
    const float tanHalfY = std::tan(kFovY * 0.5f * kDegToRad);
    const float tanHalfX = tanHalfY * std::max(0.1f, aspect);
    const float halfW = std::max(std::fabs(minCamSpace.x), std::fabs(maxCamSpace.x));
    const float halfH = std::max(std::fabs(minCamSpace.y), std::fabs(maxCamSpace.y));
    const float frontZ = maxCamSpace.z + std::max(0.0f, worldOffset.z);
    const float backZ = minCamSpace.z + std::min(0.0f, worldOffset.z);

    const float camDistBase = 1.0f / tanHalfY;
    const float fitDistY = frontZ + (halfH * 1.12f) / tanHalfY;
    const float fitDistX = frontZ + (halfW * 1.12f) / tanHalfX;
    const float camDist = std::max({camDistBase, fitDistY, fitDistX});
    const float nearZ = std::max(0.01f, (camDist - frontZ) * 0.2f);
    const float farZ = std::max(nearZ + 12.0f, (camDist - backZ) * 2.5f + 12.0f);

    const Mat4 view = Mat4::Translate({0.0f, 0.0f, -camDist});
    const Mat4 proj = Mat4::Perspective(kFovY, aspect, nearZ, farZ);
    const Mat4 viewProj = proj * view;

    // Upload dynamic deform mesh if active
    if (dp.enabled) {
        if (!st.dynVao) {
            glGenVertexArrays(1, &st.dynVao);
            glGenBuffers(1, &st.dynVbo);
            glGenBuffers(1, &st.dynIbo);
        }
        glBindVertexArray(st.dynVao);
        glBindBuffer(GL_ARRAY_BUFFER, st.dynVbo);
        glBufferData(GL_ARRAY_BUFFER,
                     static_cast<GLsizeiptr>(dynVerts.size() * sizeof(Vertex3D)),
                     dynVerts.data(), GL_STREAM_DRAW);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, st.dynIbo);
        glBufferData(GL_ELEMENT_ARRAY_BUFFER,
                     static_cast<GLsizeiptr>(dynIndices.size() * sizeof(uint32_t)),
                     dynIndices.data(), GL_STREAM_DRAW);
        BindVertexAttribs();
        glBindVertexArray(0);
        glBindBuffer(GL_ARRAY_BUFFER, 0);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
    }

    // Read Material, Environment, & Lighting parameters
    float diffCol[4], specCol[4], bevCol[4], envTint[4], lightCol[4];
    evalColor("diffuseColor", 1.0f, 1.0f, 1.0f, 1.0f, diffCol);
    if (hasParam("specularColor")) {
        evalColor("specularColor", 1.0f, 1.0f, 1.0f, 1.0f, specCol);
    } else {
        evalColor("reflectColor", 1.0f, 1.0f, 1.0f, 1.0f, specCol);
    }
    evalColor("bevelColor", 0.0f, 0.0f, 0.0f, 0.0f, bevCol);
    evalColor("envTint", 1.0f, 1.0f, 1.0f, 1.0f, envTint);
    evalColor("lightColor", 1.0f, 1.0f, 1.0f, 1.0f, lightCol);

    const float metallic = std::clamp(evalParam("metallic", 0, 0.0f), 0.0f, 1.0f);
    const float roughness = std::clamp(evalParam("roughness", 0, 0.25f), 0.0f, 1.0f);
    const float shininess = std::clamp(evalParam("shininess", 0, 0.5f), 0.0f, 10.0f);
    const float specular = std::clamp(evalParam("specular", 0, 1.0f), 0.0f, 10.0f);
    const float reflectivity = std::clamp(evalParam("reflectivity", 0, 0.5f), 0.0f, 2.0f);
    const float illumination = std::clamp(evalParam("illumination", 0, 0.0f), 0.0f, 5.0f);

    const int envPreset = std::clamp(static_cast<int>(std::lround(evalParam("envPreset", 0, 0.0f))), 0, 4);
    const float envExposure = std::clamp(evalParam("envExposure", 0, 1.0f), 0.0f, 5.0f);
    const float envRotation = evalParam("envRotation", 0, 0.0f) * kDegToRad;

    const int lightingPreset = std::clamp(static_cast<int>(std::lround(evalParam("lighting", 0, 1.0f))), 0, 20);
    const float lightBrightness = std::max(0.0f, evalParam("lightBrightness", 0, 100.0f));
    const float lightAngle = evalParam("lightAngle", 0, 0.0f) * kDegToRad;
    const float ambientLevel = std::max(0.0f, evalParam("ambientLevel", 0, 1.0f));
    const float gamma = std::clamp(evalParam("gamma", 0, 2.2f), 0.1f, 5.0f);
    const bool compLightsOn = evalParam("compLights", 0, 1.0f) > 0.5f;

    // Bind FBO and render 3D pass with GL_DEPTH_TEST
    glBindFramebuffer(GL_FRAMEBUFFER, st.msaaFbo);
    glViewport(0, 0, width, height);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_BLEND);
    glDisable(GL_STENCIL_TEST);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);
    glDepthMask(GL_TRUE);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    glFrontFace(GL_CCW);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);

    glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
    glClearDepthf(1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    glUseProgram(st.prog);
    glUniformMatrix4fv(st.locViewProj, 1, GL_FALSE, viewProj.m);
    glUniform3f(st.locCamPos, 0.0f, 0.0f, camDist);

    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(srcTex));
    glUniform1i(st.locSrcTex, 0);
    glUniform1i(st.locUseSrcTex, (base.isRasterSlab && srcTex != 0) ? 1 : 0);

    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(envLayerTex));
    glUniform1i(st.locEnvTex, 1);
    glUniform1i(st.locHasEnvTex, envLayerTex != 0 ? 1 : 0);

    glUniform4fv(st.locDiffuseColor, 1, diffCol);
    glUniform4fv(st.locSpecularColor, 1, specCol);
    glUniform4fv(st.locBevelColor, 1, bevCol);
    glUniform1f(st.locMetallic, metallic);
    glUniform1f(st.locRoughness, roughness);
    glUniform1f(st.locShininess, shininess);
    glUniform1f(st.locSpecular, specular);
    glUniform1f(st.locReflectivity, reflectivity);
    glUniform1f(st.locIllumination, illumination);

    glUniform1i(st.locEnvPreset, envPreset);
    glUniform4fv(st.locEnvTint, 1, envTint);
    glUniform1f(st.locEnvExposure, envExposure);
    glUniform1f(st.locEnvRotation, envRotation);

    glUniform1i(st.locLightingPreset, lightingPreset);
    glUniform1f(st.locLightBrightness, lightBrightness);
    glUniform4fv(st.locLightColor, 1, lightCol);
    glUniform1f(st.locLightAngle, lightAngle);
    glUniform1f(st.locAmbientLevel, ambientLevel);
    glUniform1f(st.locGamma, gamma);

    const int nCompLights = std::clamp(frame.compLightCount, 0, 4);
    glUniform1i(st.locCompLightsOn, (compLightsOn && nCompLights > 0) ? 1 : 0);
    glUniform1i(st.locCompLightCount, nCompLights);
    if (nCompLights > 0) {
        float dirArr[16] = {};
        float colArr[16] = {};
        for (int i = 0; i < nCompLights; ++i) {
            dirArr[i * 4 + 0] = frame.compLightData[i * 8 + 0];
            dirArr[i * 4 + 1] = frame.compLightData[i * 8 + 1];
            dirArr[i * 4 + 2] = frame.compLightData[i * 8 + 2];
            dirArr[i * 4 + 3] = frame.compLightData[i * 8 + 3];
            colArr[i * 4 + 0] = frame.compLightData[i * 8 + 4];
            colArr[i * 4 + 1] = frame.compLightData[i * 8 + 5];
            colArr[i * 4 + 2] = frame.compLightData[i * 8 + 6];
            colArr[i * 4 + 3] = frame.compLightData[i * 8 + 7];
        }
        glUniform4fv(st.locCompLightDir, 4, dirArr);
        glUniform4fv(st.locCompLightColor, 4, colArr);
    }

    if (dp.enabled) {
        glBindVertexArray(st.dynVao);
        float normalMat[9];
        ComputeNormalMat3(matWorldFull, normalMat);
        glUniformMatrix4fv(st.locModel, 1, GL_FALSE, matWorldFull.m);
        glUniformMatrix3fv(st.locNormalMat, 1, GL_FALSE, normalMat);
        glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(dynIndices.size()), GL_UNSIGNED_INT, nullptr);
    } else {
        glBindVertexArray(gpuMesh->vao);
        for (size_t gi = 0; gi < glyphCount; ++gi) {
            const auto& sl = base.slices[gi];
            const Mat4 model = matWorldFull * moMats[gi];
            float normalMat[9];
            ComputeNormalMat3(model, normalMat);
            glUniformMatrix4fv(st.locModel, 1, GL_FALSE, model.m);
            glUniformMatrix3fv(st.locNormalMat, 1, GL_FALSE, normalMat);
            const void* offsetPtr = reinterpret_cast<const void*>(static_cast<uintptr_t>(sl.indexOffset) * sizeof(uint32_t));
            glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(sl.indexCount), GL_UNSIGNED_INT, offsetPtr);
        }
    }

    // Blit MSAA/depth-tested FBO color into destination FBO
    glBindFramebuffer(GL_READ_FRAMEBUFFER, st.msaaFbo);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(dstFbo));
    glBlitFramebuffer(0, 0, width, height, 0, 0, width, height, GL_COLOR_BUFFER_BIT, GL_NEAREST);

    // Restore clean GL state for Skia / downstream XML effects
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, 0);
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glUseProgram(0);
    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glDisable(GL_CULL_FACE);
    glDisable(GL_BLEND);
    glDisable(GL_SCISSOR_TEST);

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
    for (auto& kv : st->meshCache) {
        DeleteGpuMesh(kv.second);
    }
    st->meshCache.clear();
    if (purgePrograms && st->prog) {
        glDeleteProgram(st->prog);
        st->prog = 0;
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

} // namespace am
