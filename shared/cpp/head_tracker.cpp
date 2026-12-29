#include "head_tracker.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <map>
#include <string>
#include <utility>
#include <vector>

#if defined(AM_HEAD_TRACKER_NCNN) && __has_include("net.h")
#include "net.h"
#endif

namespace am::headtrack {
namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kDegToRad = kPi / 180.0f;
constexpr float kRadToDeg = 180.0f / kPi;
constexpr std::int64_t kMaxTensorElements = 1 << 23;
constexpr int kMaxDetectSide = 2048;
constexpr int kMaxFaces = 32;
constexpr int kPyramidLevels = 4;
constexpr int kLkRadius = 4;
constexpr int kLkIterations = 6;
constexpr int kPatchRadius = 8;  // 17x17 ZNCC patch

float clampf(float v, float lo, float hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

// ============================================================================
// Pure C++20 (-fno-exceptions, -fno-rtti) ONNX / YuNet 5-Landmark Inference
// ============================================================================

struct ByteReader {
    const std::uint8_t* p = nullptr;
    const std::uint8_t* end = nullptr;
    bool ok = true;

    bool more() const { return ok && p < end; }

    std::uint64_t varint() {
        std::uint64_t value = 0;
        for (int shift = 0; shift < 64; shift += 7) {
            if (p >= end) {
                ok = false;
                return 0;
            }
            const std::uint8_t b = *p++;
            value |= static_cast<std::uint64_t>(b & 0x7fu) << shift;
            if ((b & 0x80u) == 0) return value;
        }
        ok = false;
        return 0;
    }

    void advance(std::uint64_t n) {
        if (!ok || n > static_cast<std::uint64_t>(end - p)) {
            ok = false;
            return;
        }
        p += n;
    }

    ByteReader bytes() {
        const std::uint64_t n = varint();
        if (!ok || n > static_cast<std::uint64_t>(end - p)) {
            ok = false;
            return {end, end, false};
        }
        ByteReader inner{p, p + n, true};
        p += n;
        return inner;
    }

    std::string text() {
        ByteReader r = bytes();
        if (!r.ok) return {};
        return std::string(reinterpret_cast<const char*>(r.p), static_cast<std::size_t>(r.end - r.p));
    }

    void skip(int wire) {
        if (wire == 0) {
            (void)varint();
        } else if (wire == 1) {
            advance(8);
        } else if (wire == 2) {
            (void)bytes();
        } else if (wire == 5) {
            advance(4);
        } else {
            ok = false;
        }
    }
};

struct OnnxTensor {
    int c = 0;
    int h = 0;
    int w = 0;
    std::vector<float> data;

    bool allocate(int channels, int height, int width) {
        if (channels < 1 || height < 1 || width < 1) return false;
        const std::int64_t total = static_cast<std::int64_t>(channels) * height * width;
        if (total <= 0 || total > kMaxTensorElements) return false;
        c = channels;
        h = height;
        w = width;
        data.assign(static_cast<std::size_t>(total), 0.0f);
        return true;
    }

    float* plane(int k) { return data.data() + static_cast<std::size_t>(k) * h * w; }
    const float* plane(int k) const { return data.data() + static_cast<std::size_t>(k) * h * w; }
};

struct OnnxWeights {
    std::vector<std::int64_t> dims;
    std::vector<float> values;
    std::vector<std::int64_t> ints;
};

struct OnnxNode {
    std::string op;
    std::vector<std::string> in;
    std::vector<std::string> out;
    std::map<std::string, std::vector<std::int64_t>> ints;
    std::map<std::string, float> floats;

    std::int64_t get(const char* name, std::int64_t fallback, std::size_t i = 0) const {
        auto found = ints.find(name);
        return (found == ints.end() || found->second.size() <= i) ? fallback : found->second[i];
    }
};

struct OnnxGraph {
    std::string input;
    std::vector<OnnxNode> nodes;
    std::map<std::string, OnnxWeights> weights;
};

void parseInts(ByteReader& r, int wire, std::vector<std::int64_t>* out) {
    if (wire == 0) {
        out->push_back(static_cast<std::int64_t>(r.varint()));
        return;
    }
    ByteReader inner = r.bytes();
    while (inner.more()) {
        out->push_back(static_cast<std::int64_t>(inner.varint()));
    }
    if (!inner.ok) r.ok = false;
}

bool parseTensor(ByteReader r, std::string& outName, OnnxWeights& outW) {
    std::int64_t type = 1;
    const std::uint8_t* raw = nullptr;
    std::size_t rawSize = 0;
    std::vector<float> floats;
    while (r.more()) {
        const std::uint64_t key = r.varint();
        const int field = static_cast<int>(key >> 3);
        const int wire = static_cast<int>(key & 7u);
        if (field == 1) {
            parseInts(r, wire, &outW.dims);
        } else if (field == 2 && wire == 0) {
            type = static_cast<std::int64_t>(r.varint());
        } else if (field == 8 && wire == 2) {
            outName = r.text();
        } else if (field == 9 && wire == 2) {
            ByteReader inner = r.bytes();
            raw = inner.p;
            rawSize = static_cast<std::size_t>(inner.end - inner.p);
        } else if (field == 4 && wire == 2) {
            ByteReader inner = r.bytes();
            const std::size_t n = static_cast<std::size_t>(inner.end - inner.p) / 4;
            floats.resize(n);
            if (n > 0) std::memcpy(floats.data(), inner.p, n * 4);
        } else if (field == 7) {
            parseInts(r, wire, &outW.ints);
        } else {
            r.skip(wire);
        }
    }
    if (!r.ok) return false;
    std::int64_t count = 1;
    for (std::int64_t d : outW.dims) {
        if (d < 0 || d > kMaxTensorElements) return false;
        count *= d;
        if (count > kMaxTensorElements) return false;
    }
    if (type == 1) {
        if (raw) {
            if (rawSize != static_cast<std::size_t>(count) * 4) return false;
            outW.values.resize(static_cast<std::size_t>(count));
            if (count > 0) std::memcpy(outW.values.data(), raw, rawSize);
        } else if (static_cast<std::int64_t>(floats.size()) == count) {
            outW.values = std::move(floats);
        } else {
            return false;
        }
        for (float v : outW.values) {
            if (!std::isfinite(v)) return false;
        }
    } else if (type == 7 && raw) {
        if (rawSize != static_cast<std::size_t>(count) * 8) return false;
        outW.ints.resize(static_cast<std::size_t>(count));
        if (count > 0) std::memcpy(outW.ints.data(), raw, rawSize);
    }
    return true;
}

bool parseNode(ByteReader r, OnnxNode& n) {
    while (r.more()) {
        const std::uint64_t key = r.varint();
        const int field = static_cast<int>(key >> 3);
        const int wire = static_cast<int>(key & 7u);
        if (field == 1 && wire == 2) {
            n.in.push_back(r.text());
        } else if (field == 2 && wire == 2) {
            n.out.push_back(r.text());
        } else if (field == 4 && wire == 2) {
            n.op = r.text();
        } else if (field == 5 && wire == 2) {
            ByteReader a = r.bytes();
            std::string name;
            std::vector<std::int64_t> values;
            bool real = false;
            float f = 0.0f;
            while (a.more()) {
                const std::uint64_t k = a.varint();
                const int fa = static_cast<int>(k >> 3);
                const int wa = static_cast<int>(k & 7u);
                if (fa == 1 && wa == 2) {
                    name = a.text();
                } else if (fa == 2 && wa == 5) {
                    if (a.end - a.p < 4) {
                        a.ok = false;
                        break;
                    }
                    std::memcpy(&f, a.p, 4);
                    a.advance(4);
                    real = true;
                } else if (fa == 3 && wa == 0) {
                    values.push_back(static_cast<std::int64_t>(a.varint()));
                } else if (fa == 8) {
                    parseInts(a, wa, &values);
                } else {
                    a.skip(wa);
                }
            }
            if (!a.ok) return false;
            if (real) n.floats[name] = f;
            n.ints[name] = std::move(values);
        } else {
            r.skip(wire);
        }
    }
    return r.ok;
}

bool parseOnnxGraph(const std::uint8_t* onnx, std::size_t size, OnnxGraph& out) {
    if (!onnx || size < 16) return false;
    ByteReader model{onnx, onnx + size, true};
    bool found = false;
    std::vector<std::string> inputs;
    while (model.more()) {
        const std::uint64_t key = model.varint();
        const int field = static_cast<int>(key >> 3);
        const int wire = static_cast<int>(key & 7u);
        if (field != 7 || wire != 2) {
            model.skip(wire);
            continue;
        }
        found = true;
        ByteReader graph = model.bytes();
        while (graph.more()) {
            const std::uint64_t k = graph.varint();
            const int f = static_cast<int>(k >> 3);
            const int w = static_cast<int>(k & 7u);
            if (f == 1 && w == 2) {
                OnnxNode node;
                if (!parseNode(graph.bytes(), node)) return false;
                out.nodes.push_back(std::move(node));
            } else if (f == 5 && w == 2) {
                std::string name;
                OnnxWeights wt;
                if (!parseTensor(graph.bytes(), name, wt)) return false;
                out.weights.emplace(std::move(name), std::move(wt));
            } else if (f == 11 && w == 2) {
                ByteReader info = graph.bytes();
                while (info.more()) {
                    const std::uint64_t ik = info.varint();
                    if (static_cast<int>(ik >> 3) == 1 && static_cast<int>(ik & 7u) == 2) {
                        inputs.push_back(info.text());
                    } else {
                        info.skip(static_cast<int>(ik & 7u));
                    }
                }
                if (!info.ok) return false;
            } else {
                graph.skip(w);
            }
        }
        if (!graph.ok) return false;
    }
    if (!model.ok || !found || out.nodes.empty()) return false;
    for (const std::string& name : inputs) {
        if (!out.weights.count(name)) {
            out.input = name;
            break;
        }
    }
    if (out.input.empty()) return false;
    static const char* const kSupportedOps[] = {
        "Conv", "Relu", "MaxPool", "Resize", "Add", "Sigmoid", "Transpose", "Reshape",
    };
    for (const OnnxNode& n : out.nodes) {
        if (std::none_of(std::begin(kSupportedOps), std::end(kSupportedOps),
                         [&](const char* op) { return n.op == op; })) {
            return false;
        }
        if (n.in.empty() || n.out.size() != 1) return false;
    }
    return true;
}

bool convolve(const OnnxTensor& x, const OnnxWeights& w, const OnnxWeights* bias,
              int stride, int pad, int group, OnnxTensor& out) {
    if (w.dims.size() != 4 || w.dims[2] != w.dims[3]) return false;
    const int co = static_cast<int>(w.dims[0]);
    const int cig = static_cast<int>(w.dims[1]);
    const int k = static_cast<int>(w.dims[2]);
    if (group < 1 || stride < 1 || pad < 0 || co < 1 || cig < 1 || k < 1 ||
        co % group != 0 || x.c != cig * group ||
        (bias && static_cast<int>(bias->values.size()) != co) ||
        x.h + 2 * pad < k || x.w + 2 * pad < k ||
        w.values.size() != static_cast<std::size_t>(co) * cig * k * k) {
        return false;
    }
    const int oh = (x.h + 2 * pad - k) / stride + 1;
    const int ow = (x.w + 2 * pad - k) / stride + 1;
    if (!out.allocate(co, oh, ow)) return false;
    const int cog = co / group;
    const bool pointwise = (k == 1 && stride == 1 && pad == 0);
    for (int o = 0; o < co; ++o) {
        float* dst = out.plane(o);
        std::fill(dst, dst + static_cast<std::size_t>(oh) * ow, bias ? bias->values[o] : 0.0f);
        const int g = o / cog;
        for (int ic = 0; ic < cig; ++ic) {
            const float* src = x.plane(g * cig + ic);
            const float* wk = w.values.data() + (static_cast<std::size_t>(o) * cig + ic) * k * k;
            if (pointwise) {
                const float wt = wk[0];
                const std::size_t n = static_cast<std::size_t>(oh) * ow;
                for (std::size_t j = 0; j < n; ++j) dst[j] += src[j] * wt;
                continue;
            }
            for (int ky = 0; ky < k; ++ky) {
                for (int kx = 0; kx < k; ++kx) {
                    const float wt = wk[ky * k + kx];
                    const int first = std::max(0, (pad - kx + stride - 1) / stride);
                    const int reach = x.w - 1 - kx + pad;
                    const int last = reach < 0 ? 0 : std::min(ow, reach / stride + 1);
                    const int shift = kx - pad;
                    for (int y = 0; y < oh; ++y) {
                        const int iy = y * stride + ky - pad;
                        if (iy < 0 || iy >= x.h) continue;
                        float* row = dst + static_cast<std::size_t>(y) * ow;
                        const float* in = src + static_cast<std::size_t>(iy) * x.w;
                        if (stride == 1) {
                            for (int j = first; j < last; ++j) row[j] += in[j + shift] * wt;
                        } else {
                            for (int j = first; j < last; ++j) row[j] += in[j * stride + shift] * wt;
                        }
                    }
                }
            }
        }
    }
    return true;
}

float boxIou(float ax, float ay, float aw, float ah, float bx, float by, float bw, float bh) {
    const float x0 = std::max(ax, bx);
    const float y0 = std::max(ay, by);
    const float x1 = std::min(ax + aw, bx + bw);
    const float y1 = std::min(ay + ah, by + bh);
    const float inter = std::max(0.0f, x1 - x0) * std::max(0.0f, y1 - y0);
    const float uni = aw * ah + bw * bh - inter;
    return uni > 1e-8f ? inter / uni : 0.0f;
}

void uprightToRawNorm(float ux, float uy, int turnDeg, float& rx, float& ry) {
    switch (turnDeg) {
        case 90:
            rx = uy;
            ry = 1.0f - ux;
            break;
        case 180:
            rx = 1.0f - ux;
            ry = 1.0f - uy;
            break;
        case 270:
            rx = 1.0f - uy;
            ry = ux;
            break;
        default:
            rx = ux;
            ry = uy;
            break;
    }
}

void buildDetectRgb(const std::uint8_t* srcRgb, int srcW, int srcH, int turnDeg, int targetMaxSide,
                    std::vector<std::uint8_t>& outRgb, int& outW, int& outH) {
    const int rotW = (turnDeg == 90 || turnDeg == 270) ? srcH : srcW;
    const int rotH = (turnDeg == 90 || turnDeg == 270) ? srcW : srcH;
    const int maxDim = std::max(rotW, rotH);
    const float scale = maxDim > targetMaxSide ? static_cast<float>(targetMaxSide) / maxDim : 1.0f;
    outW = std::max(16, static_cast<int>(std::round(rotW * scale)));
    outH = std::max(16, static_cast<int>(std::round(rotH * scale)));
    outRgb.resize(static_cast<std::size_t>(outW) * outH * 3);
    for (int uy = 0; uy < outH; ++uy) {
        const float uyn = (uy + 0.5f) / outH;
        for (int ux = 0; ux < outW; ++ux) {
            const float uxn = (ux + 0.5f) / outW;
            float rxn = 0.0f;
            float ryn = 0.0f;
            uprightToRawNorm(uxn, uyn, turnDeg, rxn, ryn);
            const int sx = std::clamp(static_cast<int>(rxn * srcW), 0, srcW - 1);
            const int sy = std::clamp(static_cast<int>(ryn * srcH), 0, srcH - 1);
            const std::uint8_t* s = srcRgb + (static_cast<std::size_t>(sy) * srcW + sx) * 3;
            std::uint8_t* d = outRgb.data() + (static_cast<std::size_t>(uy) * outW + ux) * 3;
            d[0] = s[0];
            d[1] = s[1];
            d[2] = s[2];
        }
    }
}

std::vector<FaceDetection> runYunetOnnx(const OnnxGraph& graph, const std::uint8_t* rgb,
                                        int width, int height, float threshold) {
    std::vector<FaceDetection> kept;
    if (!rgb || width < 1 || height < 1 || width > kMaxDetectSide || height > kMaxDetectSide) {
        return kept;
    }
    const int padW = (width + 31) / 32 * 32;
    const int padH = (height + 31) / 32 * 32;
    std::map<std::string, OnnxTensor> values;
    std::map<std::string, int> uses;
    for (const OnnxNode& n : graph.nodes) {
        for (const std::string& name : n.in) uses[name]++;
    }
    OnnxTensor& input = values[graph.input];
    if (!input.allocate(3, padH, padW)) return kept;
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const std::uint8_t* px = rgb + (static_cast<std::size_t>(y) * width + x) * 3;
            const std::size_t dstIdx = static_cast<std::size_t>(y) * padW + x;
            input.plane(0)[dstIdx] = static_cast<float>(px[2]);
            input.plane(1)[dstIdx] = static_cast<float>(px[1]);
            input.plane(2)[dstIdx] = static_cast<float>(px[0]);
        }
    }
    static const char* const kKeptOutputs[] = {
        "cls_8", "cls_16", "cls_32",
        "obj_8", "obj_16", "obj_32",
        "bbox_8", "bbox_16", "bbox_32",
        "kps_8", "kps_16", "kps_32",
    };
    for (const char* name : kKeptOutputs) uses[name]++;

    for (const OnnxNode& n : graph.nodes) {
        auto in = values.find(n.in[0]);
        if (in == values.end()) return kept;
        OnnxTensor out;
        if (n.op == "Conv") {
            auto w = graph.weights.find(n.in.size() > 1 ? n.in[1] : "");
            auto b = graph.weights.find(n.in.size() > 2 ? n.in[2] : "");
            if (w == graph.weights.end() || n.get("dilations", 1) != 1) return kept;
            if (n.get("pads", 0, 0) != n.get("pads", 0, 2) ||
                n.get("pads", 0, 0) != n.get("pads", 0, 1) ||
                n.get("strides", 1, 0) != n.get("strides", 1, 1)) {
                return kept;
            }
            if (!convolve(in->second, w->second, b == graph.weights.end() ? nullptr : &b->second,
                          static_cast<int>(n.get("strides", 1)),
                          static_cast<int>(n.get("pads", 0)),
                          static_cast<int>(n.get("group", 1)), out)) {
                return kept;
            }
        } else if (n.op == "Relu" || n.op == "Sigmoid") {
            out = in->second;
            if (n.op == "Relu") {
                for (float& v : out.data) v = v > 0.0f ? v : 0.0f;
            } else {
                for (float& v : out.data) v = 1.0f / (1.0f + std::exp(-v));
            }
        } else if (n.op == "MaxPool") {
            if (n.get("kernel_shape", 0) != 2 || n.get("strides", 0) != 2 || n.get("pads", 0) != 0) {
                return kept;
            }
            const OnnxTensor& x = in->second;
            if (!out.allocate(x.c, x.h / 2, x.w / 2)) return kept;
            for (int c = 0; c < x.c; ++c) {
                for (int y = 0; y < out.h; ++y) {
                    const float* a = x.plane(c) + static_cast<std::size_t>(2 * y) * x.w;
                    const float* b = a + x.w;
                    float* dst = out.plane(c) + static_cast<std::size_t>(y) * out.w;
                    for (int j = 0; j < out.w; ++j) {
                        dst[j] = std::max(std::max(a[2 * j], a[2 * j + 1]),
                                          std::max(b[2 * j], b[2 * j + 1]));
                    }
                }
            }
        } else if (n.op == "Resize") {
            auto scales = graph.weights.find(n.in.size() > 2 ? n.in[2] : "");
            if (scales == graph.weights.end() || scales->second.values.size() != 4) return kept;
            const float sy = scales->second.values[2];
            const float sx = scales->second.values[3];
            if (!(sy >= 1.0f && sy <= 8.0f && sx >= 1.0f && sx <= 8.0f)) return kept;
            const OnnxTensor& x = in->second;
            if (!out.allocate(x.c, static_cast<int>(std::floor(x.h * sy)),
                              static_cast<int>(std::floor(x.w * sx)))) {
                return kept;
            }
            for (int c = 0; c < x.c; ++c) {
                for (int y = 0; y < out.h; ++y) {
                    const int iy = std::min(x.h - 1, static_cast<int>(std::floor(y / sy)));
                    const float* src = x.plane(c) + static_cast<std::size_t>(iy) * x.w;
                    float* dst = out.plane(c) + static_cast<std::size_t>(y) * out.w;
                    for (int j = 0; j < out.w; ++j) {
                        dst[j] = src[std::min(x.w - 1, static_cast<int>(std::floor(j / sx)))];
                    }
                }
            }
        } else if (n.op == "Add") {
            auto other = values.find(n.in.size() > 1 ? n.in[1] : "");
            if (other == values.end() || other->second.c != in->second.c ||
                other->second.h != in->second.h || other->second.w != in->second.w) {
                return kept;
            }
            out = in->second;
            for (std::size_t j = 0; j < out.data.size(); ++j) out.data[j] += other->second.data[j];
        } else {
            out = in->second;
        }
        for (const std::string& name : n.in) {
            if (--uses[name] <= 0) values.erase(name);
        }
        values[n.out[0]] = std::move(out);
    }

    struct RawFace {
        FaceDetection det;
        float px = 0.0f, py = 0.0f, pw = 0.0f, ph = 0.0f;
    };
    std::vector<RawFace> found;
    for (int stride : {8, 16, 32}) {
        const std::string s = std::to_string(stride);
        auto cls = values.find("cls_" + s);
        auto obj = values.find("obj_" + s);
        auto box = values.find("bbox_" + s);
        auto kps = values.find("kps_" + s);
        if (cls == values.end() || obj == values.end() || box == values.end() || box->second.c != 4) {
            return kept;
        }
        const OnnxTensor& c = cls->second;
        if (c.c < 1 || obj->second.c < 1 || obj->second.h != c.h || obj->second.w != c.w ||
            box->second.h != c.h || box->second.w != c.w) {
            return kept;
        }
        const bool hasKps = (kps != values.end() && kps->second.c == 10 &&
                             kps->second.h == c.h && kps->second.w == c.w);
        for (int r = 0; r < c.h; ++r) {
            for (int col = 0; col < c.w; ++col) {
                const std::size_t at = static_cast<std::size_t>(r) * c.w + col;
                const float score = std::sqrt(clampf(c.data[at], 0.0f, 1.0f) *
                                              clampf(obj->second.data[at], 0.0f, 1.0f));
                if (!(score >= threshold)) continue;
                const float cx = (col + box->second.plane(0)[at]) * stride;
                const float cy = (r + box->second.plane(1)[at]) * stride;
                const float bw = std::exp(std::min(box->second.plane(2)[at], 8.0f)) * stride;
                const float bh = std::exp(std::min(box->second.plane(3)[at], 8.0f)) * stride;
                if (!(bw > 1.0f && bh > 1.0f)) continue;

                RawFace rf;
                rf.px = cx - 0.5f * bw;
                rf.py = cy - 0.5f * bh;
                rf.pw = bw;
                rf.ph = bh;
                rf.det.x = rf.px / width;
                rf.det.y = rf.py / height;
                rf.det.w = bw / width;
                rf.det.h = bh / height;
                rf.det.confidence = score;
                rf.det.headSize = std::sqrt(rf.det.w * rf.det.h);
                rf.det.headCenter = {cx / width, cy / height};
                if (hasKps) {
                    rf.det.hasLandmarks = true;
                    for (int k = 0; k < 5; ++k) {
                        const float kx = (col + kps->second.plane(2 * k)[at]) * stride;
                        const float ky = (r + kps->second.plane(2 * k + 1)[at]) * stride;
                        rf.det.landmarks[k] = {kx / width, ky / height};
                    }
                    const float ex = (rf.det.landmarks[0].x + rf.det.landmarks[1].x) * 0.5f;
                    const float ey = (rf.det.landmarks[0].y + rf.det.landmarks[1].y) * 0.5f;
                    // Anchor slightly above geometric box center toward eye bridge for stable head lock
                    rf.det.headCenter = {0.35f * ex + 0.65f * (cx / width),
                                         0.35f * ey + 0.65f * (cy / height)};
                    const float dxEye = (rf.det.landmarks[1].x - rf.det.landmarks[0].x) * width;
                    const float dyEye = (rf.det.landmarks[1].y - rf.det.landmarks[0].y) * height;
                    if (std::hypot(dxEye, dyEye) > 2.0f) {
                        rf.det.rollDeg = std::atan2(dyEye, dxEye) * kRadToDeg;
                    }
                }
                found.push_back(rf);
            }
        }
    }
    std::sort(found.begin(), found.end(), [](const RawFace& a, const RawFace& b) {
        return a.det.confidence > b.det.confidence;
    });
    std::vector<RawFace> nms;
    for (const RawFace& f : found) {
        if (static_cast<int>(nms.size()) >= kMaxFaces) break;
        const bool keep = std::all_of(nms.begin(), nms.end(), [&](const RawFace& k) {
            return boxIou(f.px, f.py, f.pw, f.ph, k.px, k.py, k.pw, k.ph) < 0.30f;
        });
        if (keep) {
            nms.push_back(f);
            kept.push_back(f.det);
        }
    }
    return kept;
}

// ============================================================================
// Self-Contained 4-Level Pyramidal Lucas-Kanade Flow + ZNCC Verification
// ============================================================================

struct GrayLevel {
    int width = 0;
    int height = 0;
    std::vector<float> pixels;
};

struct GrayPyramid {
    int levels = 0;
    int sourceWidth = 0;
    int sourceHeight = 0;
    std::array<GrayLevel, kPyramidLevels> img;
};

float sampleBilinear(const GrayLevel& img, float x, float y) {
    const float cx = clampf(x, 0.0f, static_cast<float>(img.width - 1));
    const float cy = clampf(y, 0.0f, static_cast<float>(img.height - 1));
    const int x0 = std::min(static_cast<int>(cx), img.width - 2);
    const int y0 = std::min(static_cast<int>(cy), img.height - 2);
    const float fx = cx - x0;
    const float fy = cy - y0;
    const float* row0 = img.pixels.data() + static_cast<std::size_t>(y0) * img.width + x0;
    const float* row1 = row0 + img.width;
    const float a = row0[0] + fx * (row0[1] - row0[0]);
    const float b = row1[0] + fx * (row1[1] - row1[0]);
    return a + fy * (b - a);
}

void sampleGrad(const GrayLevel& img, float x, float y, float& val, float& gx, float& gy) {
    const float cx = clampf(x, 1.0f, static_cast<float>(img.width - 2));
    const float cy = clampf(y, 1.0f, static_cast<float>(img.height - 2));
    val = sampleBilinear(img, cx, cy);
    gx = 0.5f * (sampleBilinear(img, cx + 1.0f, cy) - sampleBilinear(img, cx - 1.0f, cy));
    gy = 0.5f * (sampleBilinear(img, cx, cy + 1.0f) - sampleBilinear(img, cx, cy - 1.0f));
}

bool buildPyramid(const std::uint8_t* luma, int width, int height, int maxWorkingSide, GrayPyramid& pyr) {
    pyr.levels = 0;
    if (!luma || width < 8 || height < 8) return false;
    pyr.sourceWidth = width;
    pyr.sourceHeight = height;

    const int maxDim = std::max(width, height);
    const float scale = maxDim > maxWorkingSide ? static_cast<float>(maxWorkingSide) / maxDim : 1.0f;
    const int w0 = std::max(16, static_cast<int>(std::round(width * scale)));
    const int h0 = std::max(16, static_cast<int>(std::round(height * scale)));
    pyr.img[0].width = w0;
    pyr.img[0].height = h0;
    pyr.img[0].pixels.resize(static_cast<std::size_t>(w0) * h0);
    if (w0 == width && h0 == height) {
        for (int i = 0; i < w0 * h0; ++i) {
            pyr.img[0].pixels[static_cast<std::size_t>(i)] = static_cast<float>(luma[i]);
        }
    } else {
        const float sx = static_cast<float>(width) / w0;
        const float sy = static_cast<float>(height) / h0;
        for (int y = 0; y < h0; ++y) {
            const float fy = clampf((y + 0.5f) * sy - 0.5f, 0.0f, static_cast<float>(height - 1));
            const int y0 = std::min(static_cast<int>(fy), height - 2);
            const float wy = fy - y0;
            const std::uint8_t* r0 = luma + static_cast<std::size_t>(y0) * width;
            const std::uint8_t* r1 = r0 + width;
            float* dst = pyr.img[0].pixels.data() + static_cast<std::size_t>(y) * w0;
            for (int x = 0; x < w0; ++x) {
                const float fx = clampf((x + 0.5f) * sx - 0.5f, 0.0f, static_cast<float>(width - 1));
                const int x0 = std::min(static_cast<int>(fx), width - 2);
                const float wx = fx - x0;
                const float top = r0[x0] + wx * (r0[x0 + 1] - r0[x0]);
                const float bot = r1[x0] + wx * (r1[x0 + 1] - r1[x0]);
                dst[x] = top + wy * (bot - top);
            }
        }
    }
    pyr.levels = 1;
    std::vector<float> tmp;
    for (int lvl = 1; lvl < kPyramidLevels; ++lvl) {
        const GrayLevel& prev = pyr.img[lvl - 1];
        const int nw = prev.width / 2;
        const int nh = prev.height / 2;
        if (nw < 16 || nh < 16) break;
        tmp.resize(prev.pixels.size());
        // Separable 5-tap Gaussian blur [1, 4, 6, 4, 1] / 16
        for (int y = 0; y < prev.height; ++y) {
            const float* row = prev.pixels.data() + static_cast<std::size_t>(y) * prev.width;
            float* out = tmp.data() + static_cast<std::size_t>(y) * prev.width;
            for (int x = 0; x < prev.width; ++x) {
                const float p0 = row[std::max(0, x - 2)];
                const float p1 = row[std::max(0, x - 1)];
                const float p2 = row[x];
                const float p3 = row[std::min(prev.width - 1, x + 1)];
                const float p4 = row[std::min(prev.width - 1, x + 2)];
                out[x] = (p0 + 4.0f * p1 + 6.0f * p2 + 4.0f * p3 + p4) * 0.0625f;
            }
        }
        GrayLevel& next = pyr.img[lvl];
        next.width = nw;
        next.height = nh;
        next.pixels.resize(static_cast<std::size_t>(nw) * nh);
        for (int y = 0; y < nh; ++y) {
            const int sy = std::min(prev.height - 1, 2 * y);
            const float* r0 = tmp.data() + static_cast<std::size_t>(std::max(0, sy - 2)) * prev.width;
            const float* r1 = tmp.data() + static_cast<std::size_t>(std::max(0, sy - 1)) * prev.width;
            const float* r2 = tmp.data() + static_cast<std::size_t>(sy) * prev.width;
            const float* r3 = tmp.data() + static_cast<std::size_t>(std::min(prev.height - 1, sy + 1)) * prev.width;
            const float* r4 = tmp.data() + static_cast<std::size_t>(std::min(prev.height - 1, sy + 2)) * prev.width;
            float* dst = next.pixels.data() + static_cast<std::size_t>(y) * nw;
            for (int x = 0; x < nw; ++x) {
                const int sx = std::min(prev.width - 1, 2 * x);
                dst[x] = (r0[sx] + 4.0f * r1[sx] + 6.0f * r2[sx] + 4.0f * r3[sx] + r4[sx]) * 0.0625f;
            }
        }
        pyr.levels++;
    }
    return true;
}

bool trackPointLkSingleDirection(const GrayPyramid& prevPyr, const GrayPyramid& currPyr,
                                 Vec2 pPrev, Vec2& pCurr) {
    const int levels = std::min(prevPyr.levels, currPyr.levels);
    if (levels <= 0) return false;
    Vec2 guess{pPrev.x, pPrev.y};
    for (int lvl = levels - 1; lvl >= 0; --lvl) {
        const float scale = 1.0f / static_cast<float>(1 << lvl);
        const GrayLevel& imgA = prevPyr.img[lvl];
        const GrayLevel& imgB = currPyr.img[lvl];
        const float ax = pPrev.x * scale;
        const float ay = pPrev.y * scale;
        if (ax < 2.0f || ay < 2.0f || ax > imgA.width - 3.0f || ay > imgA.height - 3.0f) {
            return false;
        }
        float bx = guess.x * scale;
        float by = guess.y * scale;

        float gxx = 0.0f, gxy = 0.0f, gyy = 0.0f;
        constexpr int N = (2 * kLkRadius + 1) * (2 * kLkRadius + 1);
        float patchA[N];
        float gxA[N];
        float gyA[N];
        int idx = 0;
        for (int dy = -kLkRadius; dy <= kLkRadius; ++dy) {
            for (int dx = -kLkRadius; dx <= kLkRadius; ++dx) {
                float v = 0.0f, gx = 0.0f, gy = 0.0f;
                sampleGrad(imgA, ax + dx, ay + dy, v, gx, gy);
                patchA[idx] = v;
                gxA[idx] = gx;
                gyA[idx] = gy;
                gxx += gx * gx;
                gxy += gx * gy;
                gyy += gy * gy;
                ++idx;
            }
        }
        const float det = gxx * gyy - gxy * gxy;
        if (det < 1e-3f) return false;
        const float invDet = 1.0f / det;

        for (int it = 0; it < kLkIterations; ++it) {
            if (bx < 1.0f || by < 1.0f || bx > imgB.width - 2.0f || by > imgB.height - 2.0f) {
                break;
            }
            float b0 = 0.0f, b1 = 0.0f;
            idx = 0;
            for (int dy = -kLkRadius; dy <= kLkRadius; ++dy) {
                for (int dx = -kLkRadius; dx <= kLkRadius; ++dx) {
                    const float vb = sampleBilinear(imgB, bx + dx, by + dy);
                    const float diff = patchA[idx] - vb;
                    b0 += diff * gxA[idx];
                    b1 += diff * gyA[idx];
                    ++idx;
                }
            }
            const float stepX = (gyy * b0 - gxy * b1) * invDet;
            const float stepY = (gxx * b1 - gxy * b0) * invDet;
            bx += stepX;
            by += stepY;
            if (!std::isfinite(bx) || !std::isfinite(by)) return false;
            if (stepX * stepX + stepY * stepY < 1e-4f) break;
        }
        guess = {bx / scale, by / scale};
    }
    pCurr = guess;
    return pCurr.x >= 0.0f && pCurr.y >= 0.0f &&
           pCurr.x <= static_cast<float>(currPyr.img[0].width - 1) &&
           pCurr.y <= static_cast<float>(currPyr.img[0].height - 1);
}

struct ZPatch {
    static constexpr int Side = 2 * kPatchRadius + 1;
    std::array<float, Side * Side> values{};
    float norm = 0.0f;
    bool valid = false;
};

void extractZPatch(const GrayLevel& img, Vec2 centerPx, float stepPx, ZPatch& out) {
    out.valid = false;
    out.norm = 0.0f;
    if (img.width < 8 || img.height < 8 || !(stepPx > 0.25f)) return;
    double sum = 0.0;
    int idx = 0;
    for (int y = -kPatchRadius; y <= kPatchRadius; ++y) {
        for (int x = -kPatchRadius; x <= kPatchRadius; ++x) {
            const float v = sampleBilinear(img, centerPx.x + x * stepPx, centerPx.y + y * stepPx);
            out.values[static_cast<std::size_t>(idx++)] = v;
            sum += v;
        }
    }
    const float mean = static_cast<float>(sum / out.values.size());
    double energy = 0.0;
    for (float& v : out.values) {
        v -= mean;
        energy += static_cast<double>(v) * v;
    }
    if (energy < 1e-3) return;
    out.norm = static_cast<float>(std::sqrt(energy));
    out.valid = true;
}

float computeZncc(const ZPatch& a, const ZPatch& b) {
    if (!a.valid || !b.valid || a.norm <= 1e-6f || b.norm <= 1e-6f) return -1.0f;
    double dot = 0.0;
    for (std::size_t i = 0; i < a.values.size(); ++i) {
        dot += static_cast<double>(a.values[i]) * b.values[i];
    }
    return static_cast<float>(dot / (static_cast<double>(a.norm) * b.norm));
}

struct SimilarityStep {
    float dx = 0.0f;
    float dy = 0.0f;
    float scale = 1.0f;
    float dRollDeg = 0.0f;
    int validPoints = 0;
    bool ok = false;
};

bool fitSimilarity(const std::vector<Vec2>& src, const std::vector<Vec2>& dst,
                   Vec2 origin, SimilarityStep& out) {
    const std::size_t n = src.size();
    if (n == 0 || n != dst.size()) return false;
    if (n == 1) {
        out.dx = dst[0].x - src[0].x;
        out.dy = dst[0].y - src[0].y;
        out.scale = 1.0f;
        out.dRollDeg = 0.0f;
        out.validPoints = 1;
        out.ok = true;
        return true;
    }
    if (n == 2) {
        const float px = src[1].x - src[0].x;
        const float py = src[1].y - src[0].y;
        const float qx = dst[1].x - dst[0].x;
        const float qy = dst[1].y - dst[0].y;
        const float d = px * px + py * py;
        if (d < 1e-4f) {
            out.dx = 0.5f * ((dst[0].x - src[0].x) + (dst[1].x - src[1].x));
            out.dy = 0.5f * ((dst[0].y - src[0].y) + (dst[1].y - src[1].y));
            out.scale = 1.0f;
            out.dRollDeg = 0.0f;
        } else {
            const float a = (qx * px + qy * py) / d;
            const float b = (qy * px - qx * py) / d;
            const float cx = 0.5f * (src[0].x + src[1].x) - origin.x;
            const float cy = 0.5f * (src[0].y + src[1].y) - origin.y;
            const float dcx = 0.5f * (dst[0].x + dst[1].x) - origin.x;
            const float dcy = 0.5f * (dst[0].y + dst[1].y) - origin.y;
            out.dx = dcx - (a * cx - b * cy);
            out.dy = dcy - (b * cx + a * cy);
            out.scale = clampf(std::hypot(a, b), 0.85f, 1.15f);
            out.dRollDeg = clampf(std::atan2(b, a) * kRadToDeg, -20.0f, 20.0f);
        }
        out.validPoints = 2;
        out.ok = true;
        return true;
    }

    auto solveSubset = [&](const std::vector<bool>& mask, float& a, float& b, float& tx, float& ty) -> bool {
        double sx = 0.0, sy = 0.0, dxm = 0.0, dym = 0.0;
        int cnt = 0;
        for (std::size_t i = 0; i < n; ++i) {
            if (!mask[i]) continue;
            sx += src[i].x - origin.x;
            sy += src[i].y - origin.y;
            dxm += dst[i].x - origin.x;
            dym += dst[i].y - origin.y;
            cnt++;
        }
        if (cnt < 2) return false;
        sx /= cnt;
        sy /= cnt;
        dxm /= cnt;
        dym /= cnt;
        double numA = 0.0, numB = 0.0, den = 0.0;
        for (std::size_t i = 0; i < n; ++i) {
            if (!mask[i]) continue;
            const double px = (src[i].x - origin.x) - sx;
            const double py = (src[i].y - origin.y) - sy;
            const double qx = (dst[i].x - origin.x) - dxm;
            const double qy = (dst[i].y - origin.y) - dym;
            numA += px * qx + py * qy;
            numB += px * qy - py * qx;
            den += px * px + py * py;
        }
        if (den < 1e-4) {
            a = 1.0f;
            b = 0.0f;
            tx = static_cast<float>(dxm - sx);
            ty = static_cast<float>(dym - sy);
            return true;
        }
        a = static_cast<float>(numA / den);
        b = static_cast<float>(numB / den);
        tx = static_cast<float>(dxm - (a * sx - b * sy));
        ty = static_cast<float>(dym - (b * sx + a * sy));
        return true;
    };

    std::vector<bool> mask(n, true);
    float a = 1.0f, b = 0.0f, tx = 0.0f, ty = 0.0f;
    if (!solveSubset(mask, a, b, tx, ty)) return false;

    // 1-pass MAD outlier rejection
    std::vector<float> res(n, 0.0f);
    for (std::size_t i = 0; i < n; ++i) {
        const float px = src[i].x - origin.x;
        const float py = src[i].y - origin.y;
        const float predX = origin.x + (a * px - b * py + tx);
        const float predY = origin.y + (b * px + a * py + ty);
        res[i] = std::hypot(dst[i].x - predX, dst[i].y - predY);
    }
    std::vector<float> sortedRes = res;
    std::sort(sortedRes.begin(), sortedRes.end());
    const float med = sortedRes[sortedRes.size() / 2];
    const float gate = std::max(2.0f, 2.5f * med);
    int keptCount = 0;
    for (std::size_t i = 0; i < n; ++i) {
        mask[i] = res[i] <= gate;
        if (mask[i]) keptCount++;
    }
    if (keptCount >= 3) {
        solveSubset(mask, a, b, tx, ty);
        out.validPoints = keptCount;
    } else {
        out.validPoints = static_cast<int>(n);
    }
    out.dx = tx;
    out.dy = ty;
    out.scale = clampf(std::hypot(a, b), 0.85f, 1.15f);
    out.dRollDeg = clampf(std::atan2(b, a) * kRadToDeg, -20.0f, 20.0f);
    out.ok = std::isfinite(out.dx) && std::isfinite(out.dy) &&
             std::isfinite(out.scale) && std::isfinite(out.dRollDeg);
    return out.ok;
}

// ============================================================================
// One-Euro Adaptive Filter
// ============================================================================

struct OneEuroState {
    bool hasPrev = false;
    float xPrev = 0.0f;
    float dxPrev = 0.0f;

    static float alpha(float cutoff, float dt) {
        const float tau = 1.0f / (2.0f * kPi * std::max(cutoff, 1e-4f));
        return 1.0f / (1.0f + tau / std::max(dt, 1e-4f));
    }

    float filter(float value, float dt, float minCutoff, float beta, float dCutoff = 1.5f) {
        if (!hasPrev) {
            hasPrev = true;
            xPrev = value;
            dxPrev = 0.0f;
            return value;
        }
        const float safeDt = std::max(dt, 1e-4f);
        const float dx = (value - xPrev) / safeDt;
        const float aD = alpha(dCutoff, safeDt);
        const float dxHat = aD * dx + (1.0f - aD) * dxPrev;
        const float cutoff = minCutoff + beta * std::fabs(dxHat);
        const float a = alpha(cutoff, safeDt);
        const float xHat = a * value + (1.0f - a) * xPrev;
        xPrev = xHat;
        dxPrev = dxHat;
        return xHat;
    }
};

}  // namespace

// ============================================================================
// HeadDetector Implementation
// ============================================================================

struct HeadDetector::Impl {
    OnnxGraph onnx;
    bool onnxLoaded = false;
#if defined(AM_HEAD_TRACKER_NCNN) && __has_include("net.h")
    ncnn::Net ncnnNet;
    bool ncnnLoaded = false;
#endif
};

HeadDetector::HeadDetector() : impl_(std::make_unique<Impl>()) {}
HeadDetector::~HeadDetector() = default;

bool HeadDetector::loadOnnx(const std::uint8_t* data, std::size_t size) {
    OnnxGraph parsed;
    if (!parseOnnxGraph(data, size, parsed)) return false;
    impl_->onnx = std::move(parsed);
    impl_->onnxLoaded = true;
    return true;
}

bool HeadDetector::loadNcnn(const std::uint8_t* paramData, std::size_t paramSize,
                            const std::uint8_t* binData, std::size_t binSize) {
#if defined(AM_HEAD_TRACKER_NCNN) && __has_include("net.h")
    if (!paramData || paramSize == 0 || !binData || binSize == 0) return false;
    std::string paramText(reinterpret_cast<const char*>(paramData), paramSize);
    if (impl_->ncnnNet.load_param_mem(paramText.c_str()) != 0) return false;
    ncnn::DataReaderFromMemory binReader(binData);
    if (impl_->ncnnNet.load_model(binReader) != 0) return false;
    impl_->ncnnLoaded = true;
    return true;
#else
    (void)paramData;
    (void)paramSize;
    (void)binData;
    (void)binSize;
    return false;
#endif
}

bool HeadDetector::ready() const {
#if defined(AM_HEAD_TRACKER_NCNN) && __has_include("net.h")
    if (impl_->ncnnLoaded) return true;
#endif
    return impl_->onnxLoaded;
}

std::vector<FaceDetection> HeadDetector::detectRgb(const std::uint8_t* rgb, int width, int height,
                                                   int turnDeg, float threshold) const {
    if (!ready() || !rgb || width < 4 || height < 4) return {};
    const int normalizedTurn = ((turnDeg % 360) + 360) % 360 / 90 * 90;
    std::vector<std::uint8_t> workRgb;
    int workW = 0;
    int workH = 0;
    buildDetectRgb(rgb, width, height, normalizedTurn, 320, workRgb, workW, workH);

    std::vector<FaceDetection> detections;
    if (impl_->onnxLoaded) {
        detections = runYunetOnnx(impl_->onnx, workRgb.data(), workW, workH, threshold);
    }
    if (normalizedTurn == 0) return detections;

    for (FaceDetection& d : detections) {
        float x0 = 0.0f, y0 = 0.0f, x1 = 0.0f, y1 = 0.0f;
        uprightToRawNorm(d.x, d.y, normalizedTurn, x0, y0);
        uprightToRawNorm(d.x + d.w, d.y + d.h, normalizedTurn, x1, y1);
        d.x = std::min(x0, x1);
        d.y = std::min(y0, y1);
        d.w = std::fabs(x1 - x0);
        d.h = std::fabs(y1 - y0);
        float cx = 0.0f, cy = 0.0f;
        uprightToRawNorm(d.headCenter.x, d.headCenter.y, normalizedTurn, cx, cy);
        d.headCenter = {cx, cy};
        if (d.hasLandmarks) {
            for (int k = 0; k < 5; ++k) {
                float lx = 0.0f, ly = 0.0f;
                uprightToRawNorm(d.landmarks[k].x, d.landmarks[k].y, normalizedTurn, lx, ly);
                d.landmarks[k] = {lx, ly};
            }
        }
    }
    return detections;
}

// ============================================================================
// HeadTrackerSession Implementation
// ============================================================================

struct HeadTrackerSession::Impl {
    HeadTrackerConfig config;
    bool initialized = false;
    bool lost = false;
    bool manualTarget = false;
    FaceDetection lastBox{};
    Vec2 lastCenter{};
    Vec2 velocity{};
    float lastSize = 0.0f;
    float unwrappedRollDeg = 0.0f;
    bool hasRawRoll = false;
    float prevRawRollDeg = 0.0f;
    int missedAiFrames = 0;
    std::int64_t prevPtsUs = 0;
    bool hasPrevPts = false;

    GrayPyramid prevPyr;
    bool hasPrevPyr = false;
    ZPatch anchorPatch;
    ZPatch prevPatch;
    std::vector<Vec2> constellation;

    void seedConstellation(const FaceDetection& box, int workW, int workH) {
        constellation.clear();
        const float cx = box.headCenter.x * workW;
        const float cy = box.headCenter.y * workH;
        const float rx = std::max(6.0f, box.w * workW * 0.28f);
        const float ry = std::max(6.0f, box.h * workH * 0.28f);
        for (int iy = -1; iy <= 1; ++iy) {
            for (int ix = -1; ix <= 1; ++ix) {
                const float px = clampf(cx + ix * rx, 4.0f, static_cast<float>(workW - 5));
                const float py = clampf(cy + iy * ry, 4.0f, static_cast<float>(workH - 5));
                constellation.push_back({px, py});
            }
        }
    }
};

HeadTrackerSession::HeadTrackerSession(const HeadTrackerConfig& config)
    : impl_(std::make_unique<Impl>()) {
    impl_->config = config;
}

HeadTrackerSession::~HeadTrackerSession() = default;

bool HeadTrackerSession::active() const {
    return impl_->initialized && !impl_->lost;
}

void HeadTrackerSession::start(const FaceDetection& target, const std::uint8_t* luma, int width, int height) {
    impl_->initialized = true;
    impl_->lost = false;
    impl_->manualTarget = !target.hasLandmarks;
    impl_->lastBox = target;
    impl_->lastCenter = target.headCenter;
    if (target.headSize > 1e-4f) {
        impl_->lastSize = target.headSize;
    } else {
        impl_->lastSize = std::sqrt(std::max(1e-6f, target.w * target.h));
    }
    impl_->velocity = {0.0f, 0.0f};
    impl_->unwrappedRollDeg = target.rollDeg;
    impl_->prevRawRollDeg = target.rollDeg;
    impl_->hasRawRoll = true;
    impl_->missedAiFrames = 0;
    impl_->hasPrevPts = false;
    impl_->hasPrevPyr = false;
    impl_->anchorPatch.valid = false;
    impl_->prevPatch.valid = false;
    impl_->constellation.clear();

    if (luma && width >= 8 && height >= 8) {
        if (buildPyramid(luma, width, height, impl_->config.maxWorkingSide, impl_->prevPyr)) {
            impl_->hasPrevPyr = true;
            const int workW = impl_->prevPyr.img[0].width;
            const int workH = impl_->prevPyr.img[0].height;
            const Vec2 centerPx{target.headCenter.x * workW, target.headCenter.y * workH};
            const float step = std::max(0.6f, (impl_->lastSize * std::min(workW, workH) * 0.6f) / ZPatch::Side);
            extractZPatch(impl_->prevPyr.img[0], centerPx, step, impl_->anchorPatch);
            impl_->prevPatch = impl_->anchorPatch;
            impl_->seedConstellation(target, workW, workH);
        }
    }
}

HeadTrackSample HeadTrackerSession::step(int frameIndex, std::int64_t ptsUs,
                                         const std::uint8_t* luma, const std::uint8_t* rgb,
                                         int width, int height, int turnDeg,
                                         const HeadDetector* detector,
                                         const std::vector<FaceDetection>* externalDetections) {
    HeadTrackSample out;
    out.frameIndex = frameIndex;
    out.ptsUs = ptsUs;
    if (!impl_->initialized || !luma || width < 8 || height < 8) {
        out.source = TrackSource::Lost;
        return out;
    }

    GrayPyramid currPyr;
    if (!buildPyramid(luma, width, height, impl_->config.maxWorkingSide, currPyr)) {
        out.source = TrackSource::Lost;
        impl_->lost = true;
        return out;
    }
    const int workW = currPyr.img[0].width;
    const int workH = currPyr.img[0].height;

    if (!impl_->hasPrevPyr) {
        impl_->prevPyr = currPyr;
        impl_->hasPrevPyr = true;
        const Vec2 centerPx{impl_->lastCenter.x * workW, impl_->lastCenter.y * workH};
        const float step = std::max(0.6f, (impl_->lastSize * std::min(workW, workH) * 0.6f) / ZPatch::Side);
        extractZPatch(currPyr.img[0], centerPx, step, impl_->anchorPatch);
        impl_->prevPatch = impl_->anchorPatch;
        impl_->seedConstellation(impl_->lastBox, workW, workH);
    }

    float dt = 1.0f / 30.0f;
    if (impl_->hasPrevPts && ptsUs != impl_->prevPtsUs) {
        dt = clampf(std::fabs(static_cast<double>(ptsUs - impl_->prevPtsUs)) * 1e-6f, 0.002f, 0.25f);
    }
    impl_->prevPtsUs = ptsUs;
    impl_->hasPrevPts = true;

    // 1. Run internal pyramidal LK flow bridge from previous frame
    SimilarityStep lkStep{};
    if (!impl_->constellation.empty()) {
        std::vector<Vec2> srcPts;
        std::vector<Vec2> dstPts;
        for (const Vec2& pt : impl_->constellation) {
            Vec2 fwd{};
            if (!trackPointLkSingleDirection(impl_->prevPyr, currPyr, pt, fwd)) continue;
            Vec2 bwd{};
            if (!trackPointLkSingleDirection(currPyr, impl_->prevPyr, fwd, bwd)) continue;
            if (std::hypot(bwd.x - pt.x, bwd.y - pt.y) <= 2.5f) {
                srcPts.push_back(pt);
                dstPts.push_back(fwd);
            }
        }
        const Vec2 originPx{impl_->lastCenter.x * workW, impl_->lastCenter.y * workH};
        fitSimilarity(srcPts, dstPts, originPx, lkStep);
    }

    Vec2 flowCenter{
        clampf(impl_->lastCenter.x + (lkStep.ok ? lkStep.dx / workW : impl_->velocity.x * dt), 0.0f, 1.0f),
        clampf(impl_->lastCenter.y + (lkStep.ok ? lkStep.dy / workH : impl_->velocity.y * dt), 0.0f, 1.0f),
    };
    float flowSize = impl_->lastSize * (lkStep.ok ? lkStep.scale : 1.0f);
    float flowRoll = impl_->unwrappedRollDeg + (lkStep.ok ? lkStep.dRollDeg : 0.0f);

    // Check ZNCC reliability at flow-predicted pose
    ZPatch flowPatch;
    const float patchStep = std::max(0.6f, (flowSize * std::min(workW, workH) * 0.6f) / ZPatch::Side);
    extractZPatch(currPyr.img[0], {flowCenter.x * workW, flowCenter.y * workH}, patchStep, flowPatch);
    const float anchorZncc = impl_->anchorPatch.valid ? computeZncc(impl_->anchorPatch, flowPatch) : 1.0f;
    const float prevZncc = impl_->prevPatch.valid ? computeZncc(impl_->prevPatch, flowPatch) : 1.0f;
    const bool lkReliable = lkStep.ok && lkStep.validPoints >= 2 &&
                            (anchorZncc >= impl_->config.minZncc || prevZncc >= 0.45f);

    // 2. Gather AI face detections (external or internal YuNet)
    std::vector<FaceDetection> detections;
    if (externalDetections != nullptr) {
        detections = *externalDetections;
    } else if (detector && detector->ready() && rgb) {
        detections = detector->detectRgb(rgb, width, height, turnDeg, impl_->config.detectConfidence);
    }

    // 3. Multi-Face ID Lock: match best candidate against predicted head + appearance ZNCC
    const Vec2 predCenter = lkReliable
        ? flowCenter
        : Vec2{clampf(impl_->lastCenter.x + impl_->velocity.x * dt, 0.0f, 1.0f),
               clampf(impl_->lastCenter.y + impl_->velocity.y * dt, 0.0f, 1.0f)};
    const float predHalfW = std::max(0.02f, impl_->lastBox.w * 0.5f);
    const float predHalfH = std::max(0.02f, impl_->lastBox.h * 0.5f);
    const float predBoxX = predCenter.x - predHalfW;
    const float predBoxY = predCenter.y - predHalfH;

    int bestIdx = -1;
    float bestCost = 1e9f;
    const float maxDist = std::min(2.8f, 1.35f + 0.25f * static_cast<float>(impl_->missedAiFrames));
    for (int i = 0; i < static_cast<int>(detections.size()); ++i) {
        const FaceDetection& d = detections[static_cast<std::size_t>(i)];
        if (d.confidence < impl_->config.detectConfidence) continue;
        const float candSize = d.headSize > 1e-4f ? d.headSize : std::sqrt(std::max(1e-6f, d.w * d.h));
        const float distNorm = std::hypot(d.headCenter.x - predCenter.x, d.headCenter.y - predCenter.y) /
                               std::max(impl_->lastSize, 0.04f);
        const float sizeRatio = std::max(candSize / std::max(impl_->lastSize, 1e-4f),
                                         impl_->lastSize / std::max(candSize, 1e-4f));
        if (distNorm > maxDist || sizeRatio > 2.2f) continue;

        float candZncc = 0.5f;
        if (impl_->anchorPatch.valid) {
            ZPatch candPatch;
            const float cStep = std::max(0.6f, (candSize * std::min(workW, workH) * 0.6f) / ZPatch::Side);
            extractZPatch(currPyr.img[0], {d.headCenter.x * workW, d.headCenter.y * workH}, cStep, candPatch);
            candZncc = computeZncc(impl_->anchorPatch, candPatch);
            if ((detections.size() > 1 || distNorm > 0.65f) && candZncc < 0.15f) {
                continue;
            }
        }
        const float iou = boxIou(predBoxX, predBoxY, 2.0f * predHalfW, 2.0f * predHalfH,
                                 d.x, d.y, d.w, d.h);
        const float cost = 1.2f * distNorm + 0.8f * std::fabs(std::log(sizeRatio)) -
                           0.9f * iou - 0.6f * candZncc;
        if (cost < bestCost) {
            bestCost = cost;
            bestIdx = i;
        }
    }

    if (bestIdx >= 0) {
        const FaceDetection& matched = detections[static_cast<std::size_t>(bestIdx)];
        const float candSize = matched.headSize > 1e-4f
            ? matched.headSize
            : std::sqrt(std::max(1e-6f, matched.w * matched.h));
        if (matched.hasLandmarks) {
            impl_->unwrappedRollDeg = unwrapAngleDeg(impl_->unwrappedRollDeg, matched.rollDeg);
            impl_->prevRawRollDeg = matched.rollDeg;
            impl_->hasRawRoll = true;
        } else if (lkReliable) {
            impl_->unwrappedRollDeg = flowRoll;
        }
        const Vec2 newVel{
            (matched.headCenter.x - impl_->lastCenter.x) / dt,
            (matched.headCenter.y - impl_->lastCenter.y) / dt,
        };
        impl_->velocity = {
            0.5f * impl_->velocity.x + 0.5f * newVel.x,
            0.5f * impl_->velocity.y + 0.5f * newVel.y,
        };
        impl_->lastCenter = matched.headCenter;
        impl_->lastSize = candSize;
        impl_->lastBox = matched;
        impl_->missedAiFrames = 0;
        impl_->lost = false;

        extractZPatch(currPyr.img[0], {matched.headCenter.x * workW, matched.headCenter.y * workH},
                      std::max(0.6f, (candSize * std::min(workW, workH) * 0.6f) / ZPatch::Side),
                      impl_->prevPatch);
        if (!impl_->anchorPatch.valid) impl_->anchorPatch = impl_->prevPatch;
        impl_->seedConstellation(matched, workW, workH);
        impl_->prevPyr = std::move(currPyr);
        impl_->hasPrevPyr = true;

        out.headCenter = matched.headCenter;
        out.headSize = candSize;
        out.rollDeg = impl_->unwrappedRollDeg;
        out.confidence = matched.confidence;
        out.source = TrackSource::FaceLocked;
        out.box = matched;
        return out;
    }

    // 4. Fallback to internal Pyramidal LK Flow Bridge
    impl_->missedAiFrames++;
    if (lkReliable) {
        const Vec2 newVel{
            (flowCenter.x - impl_->lastCenter.x) / dt,
            (flowCenter.y - impl_->lastCenter.y) / dt,
        };
        impl_->velocity = {
            0.5f * impl_->velocity.x + 0.5f * newVel.x,
            0.5f * impl_->velocity.y + 0.5f * newVel.y,
        };
        const float dxNorm = flowCenter.x - impl_->lastCenter.x;
        const float dyNorm = flowCenter.y - impl_->lastCenter.y;
        const float scaleRatio = flowSize / std::max(impl_->lastSize, 1e-4f);
        impl_->lastCenter = flowCenter;
        impl_->lastSize = flowSize;
        impl_->unwrappedRollDeg = flowRoll;
        impl_->lastBox.w *= scaleRatio;
        impl_->lastBox.h *= scaleRatio;
        impl_->lastBox.x = flowCenter.x - 0.5f * impl_->lastBox.w;
        impl_->lastBox.y = flowCenter.y - 0.5f * impl_->lastBox.h;
        impl_->lastBox.headCenter = flowCenter;
        impl_->lastBox.headSize = flowSize;
        impl_->lastBox.rollDeg = impl_->unwrappedRollDeg;
        impl_->lastBox.hasLandmarks = false;
        (void)dxNorm;
        (void)dyNorm;
        impl_->lost = false;

        impl_->prevPatch = flowPatch;
        impl_->seedConstellation(impl_->lastBox, workW, workH);
        impl_->prevPyr = std::move(currPyr);
        impl_->hasPrevPyr = true;

        out.headCenter = flowCenter;
        out.headSize = flowSize;
        out.rollDeg = impl_->unwrappedRollDeg;
        out.confidence = clampf(std::max(anchorZncc, prevZncc), 0.1f, 0.99f);
        out.source = TrackSource::FlowBridge;
        out.box = impl_->lastBox;
        return out;
    }

    // 5. Lost
    impl_->lost = true;
    impl_->prevPyr = std::move(currPyr);
    impl_->hasPrevPyr = true;
    out.headCenter = impl_->lastCenter;
    out.headSize = impl_->lastSize;
    out.rollDeg = impl_->unwrappedRollDeg;
    out.confidence = 0.0f;
    out.source = TrackSource::Lost;
    out.box = impl_->lastBox;
    return out;
}

// ============================================================================
// Angle Unwrap, One-Euro Smoothing, & Tracket Head Lock + Auto-Zoom Solver
// ============================================================================

float unwrapAngleDeg(float prevDeg, float rawDeg) {
    return rawDeg + 360.0f * std::round((prevDeg - rawDeg) / 360.0f);
}

std::vector<HeadTrackSample> smoothHeadSamples(const std::vector<HeadTrackSample>& samples,
                                               float smoothness, float fps) {
    if (samples.empty()) return {};
    std::vector<HeadTrackSample> out = samples;
    // Always ensure continuous roll unwrap
    for (std::size_t i = 1; i < out.size(); ++i) {
        out[i].rollDeg = unwrapAngleDeg(out[i - 1].rollDeg, out[i].rollDeg);
    }
    const float s = clampf(smoothness, 0.0f, 1.0f);
    if (s <= 1e-4f) return out;

    const float minCutoff = 6.0f * std::pow(0.04f, s);
    const float beta = 0.8f * (1.0f - 0.7f * s);
    const float defaultDt = 1.0f / std::max(fps, 1.0f);

    OneEuroState fx, fy, fs, fr;
    for (std::size_t i = 0; i < out.size(); ++i) {
        float dt = defaultDt;
        if (i > 0) {
            const float deltaUs = static_cast<float>(std::fabs(static_cast<double>(out[i].ptsUs - out[i - 1].ptsUs)));
            if (deltaUs > 500.0f) dt = clampf(deltaUs * 1e-6f, 0.002f, 0.25f);
        }
        out[i].headCenter.x = fx.filter(out[i].headCenter.x, dt, minCutoff, beta);
        out[i].headCenter.y = fy.filter(out[i].headCenter.y, dt, minCutoff, beta);
        out[i].headSize = std::max(1e-4f, fs.filter(out[i].headSize, dt, minCutoff, beta));
        out[i].rollDeg = fr.filter(out[i].rollDeg, dt, minCutoff, beta);
    }
    return out;
}

namespace {

bool quadCoversViewport(float locX, float locY, float pivX, float pivY,
                        float sx, float sy, float rotDeg,
                        float halfW, float halfH,
                        float compW, float compH, float eps) {
    const float rad = rotDeg * kDegToRad;
    const float c = std::cos(rad);
    const float s = std::sin(rad);
    auto mapCorner = [&](float lx, float ly) -> Vec2 {
        const float ux = sx * (lx - pivX);
        const float uy = sy * (ly - pivY);
        return {locX + c * ux - s * uy, locY + s * ux + c * uy};
    };
    const Vec2 c0 = mapCorner(-halfW, -halfH);
    const Vec2 c1 = mapCorner(halfW, -halfH);
    const Vec2 c2 = mapCorner(halfW, halfH);
    const Vec2 c3 = mapCorner(-halfW, halfH);
    const Vec2 mid{0.5f * (c0.x + c2.x), 0.5f * (c0.y + c2.y)};
    const float ex = c1.x - c0.x;
    const float ey = c1.y - c0.y;
    const float fx = c3.x - c0.x;
    const float fy = c3.y - c0.y;
    const float lenU = std::hypot(ex, ey);
    const float lenV = std::hypot(fx, fy);
    if (lenU < 1e-6f || lenV < 1e-6f) return false;
    const Vec2 u{ex / lenU, ey / lenU};
    const Vec2 v{fx / lenV, fy / lenV};
    const float hw = 0.5f * lenU;
    const float hh = 0.5f * lenV;
    const Vec2 vp[4] = {{0.0f, 0.0f}, {compW, 0.0f}, {compW, compH}, {0.0f, compH}};
    for (int i = 0; i < 4; ++i) {
        const float dx = vp[i].x - mid.x;
        const float dy = vp[i].y - mid.y;
        const float pu = std::fabs(dx * u.x + dy * u.y);
        const float pv = std::fabs(dx * v.x + dy * v.y);
        if (pu > hw - eps || pv > hh - eps) return false;
    }
    return true;
}

}  // namespace

std::vector<HeadLockKeyframe> solveHeadLock(const std::vector<HeadTrackSample>& samples,
                                            const HeadLockOptions& options) {
    if (samples.empty()) return {};
    const std::vector<HeadTrackSample> smoothed = smoothHeadSamples(samples, options.smoothness, options.fps);
    const float refSize = std::max(1e-4f, smoothed.front().headSize);
    const float refRoll = smoothed.front().rollDeg;
    const float halfW = 0.5f * options.videoFitWidth;
    const float halfH = 0.5f * options.videoFitHeight;
    const float baseRad = options.baseRotationDeg * kDegToRad;
    const float baseCos = std::cos(baseRad);
    const float baseSin = std::sin(baseRad);
    const float targetAnchorX = options.anchorX * options.compWidth;
    const float targetAnchorY = options.anchorY * options.compHeight;

    struct FramePose {
        int frameIndex = 0;
        std::int64_t ptsUs = 0;
        float hxLocal = 0.0f;
        float hyLocal = 0.0f;
        float targetX = 0.0f;
        float targetY = 0.0f;
        float sx = 1.0f;
        float sy = 1.0f;
        float rotDeg = 0.0f;
    };

    std::vector<FramePose> poses(smoothed.size());
    float globalZoom = 1.0f;
    const float eps = 1.5e-3f * std::min(options.compWidth, options.compHeight);

    for (std::size_t i = 0; i < smoothed.size(); ++i) {
        const HeadTrackSample& s = smoothed[i];
        FramePose& p = poses[i];
        p.frameIndex = s.frameIndex;
        p.ptsUs = s.ptsUs;
        p.hxLocal = (s.headCenter.x - 0.5f) * options.videoFitWidth;
        p.hyLocal = (s.headCenter.y - 0.5f) * options.videoFitHeight;
        const float relScale = options.lockScale ? clampf(refSize / std::max(s.headSize, 1e-4f), 0.25f, 4.0f) : 1.0f;
        p.sx = options.baseScaleX * relScale;
        p.sy = options.baseScaleY * relScale;
        p.rotDeg = options.baseRotationDeg + (options.lockRotation ? (refRoll - s.rollDeg) : 0.0f);

        if (options.lockPosition) {
            p.targetX = targetAnchorX;
            p.targetY = targetAnchorY;
        } else {
            const float ux = options.baseScaleX * (p.hxLocal - options.basePivotX);
            const float uy = options.baseScaleY * (p.hyLocal - options.basePivotY);
            p.targetX = options.baseLocX + baseCos * ux - baseSin * uy;
            p.targetY = options.baseLocY + baseSin * ux + baseCos * uy;
        }

        if (options.autoZoom) {
            auto coveredAt = [&](float z) -> bool {
                const float sxz = p.sx * z;
                const float syz = p.sy * z;
                const float rad = p.rotDeg * kDegToRad;
                const float c = std::cos(rad);
                const float sn = std::sin(rad);
                const float vx = sxz * (p.hxLocal - options.basePivotX);
                const float vy = syz * (p.hyLocal - options.basePivotY);
                const float lx = p.targetX - (c * vx - sn * vy);
                const float ly = p.targetY - (sn * vx + c * vy);
                return quadCoversViewport(lx, ly, options.basePivotX, options.basePivotY,
                                          sxz, syz, p.rotDeg, halfW, halfH,
                                          options.compWidth, options.compHeight, eps);
            };
            if (!coveredAt(globalZoom)) {
                float lo = globalZoom;
                float hi = 8.0f;
                if (coveredAt(hi)) {
                    for (int it = 0; it < 28; ++it) {
                        const float mid = 0.5f * (lo + hi);
                        if (coveredAt(mid)) hi = mid;
                        else lo = mid;
                    }
                    globalZoom = hi;
                } else {
                    globalZoom = hi;
                }
            }
        }
    }

    if (options.autoZoom && globalZoom > 1.0f) {
        globalZoom *= 1.002f;
    }

    std::vector<HeadLockKeyframe> out(poses.size());
    for (std::size_t i = 0; i < poses.size(); ++i) {
        const FramePose& p = poses[i];
        const float sx = p.sx * globalZoom;
        const float sy = p.sy * globalZoom;
        const float rad = p.rotDeg * kDegToRad;
        const float c = std::cos(rad);
        const float sn = std::sin(rad);
        const float vx = sx * (p.hxLocal - options.basePivotX);
        const float vy = sy * (p.hyLocal - options.basePivotY);
        out[i].frameIndex = p.frameIndex;
        out[i].ptsUs = p.ptsUs;
        out[i].posX = p.targetX - (c * vx - sn * vy);
        out[i].posY = p.targetY - (sn * vx + c * vy);
        out[i].scaleX = sx;
        out[i].scaleY = sy;
        out[i].rotationDeg = p.rotDeg;
    }
    return out;
}

}  // namespace am::headtrack
