#include "interpolation.h"

#ifndef AM_DESKTOP
#include <android/log.h>
#endif

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "include/core/SkCanvas.h"
#include "include/core/SkColorSpace.h"
#include "include/core/SkImage.h"
#include "include/core/SkM44.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPixmap.h"
#include "include/core/SkShader.h"
#include "include/core/SkSurface.h"
#include "include/effects/SkRuntimeEffect.h"
#include "include/gpu/graphite/Context.h"
#include "include/gpu/graphite/Image.h"
#include "include/gpu/graphite/Recorder.h"
#include "include/gpu/graphite/Recording.h"
#include "include/gpu/graphite/Surface.h"
#include "include/gpu/ganesh/GrDirectContext.h"
#include "include/gpu/ganesh/SkImageGanesh.h"
#include "include/gpu/ganesh/SkSurfaceGanesh.h"

#ifdef AM_DESKTOP
#define LOGE(...) ((void)0)
#else
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "AMInterp", __VA_ARGS__)
#endif

namespace am {
namespace {

using Clock = std::chrono::steady_clock;

const char* const kGrey = R"(
uniform shader a;
uniform shader b;
uniform float d;
float ga(float2 q) { return dot(a.eval(q).rgb, half3(0.2126, 0.7152, 0.0722)); }
float gb(float2 q) { return dot(b.eval(q).rgb, half3(0.2126, 0.7152, 0.0722)); }
half4 main(float2 p) {
    float2 c = p * d;
    float o = d * 0.25;
    float x = ga(c + float2(-o, -o)) + ga(c + float2(o, -o)) + ga(c + float2(-o, o)) + ga(c + float2(o, o));
    float y = gb(c + float2(-o, -o)) + gb(c + float2(o, -o)) + gb(c + float2(-o, o)) + gb(c + float2(o, o));
    return half4(half(x * 0.25), half(y * 0.25), 0, 1);
}
)";

const char* const kDown = R"(
uniform shader src;
half4 main(float2 p) { return src.eval(p * 2); }
)";

const char* const kDerivatives = R"(
uniform shader pyramid;
uniform shader flow;
uniform float scale;
uniform float gain;
uniform float2 size;
float first(float2 q, float dir) { half2 v = pyramid.eval(q).rg; return mix(v.r, v.g, dir); }
float second(float2 q, float dir) { half2 v = pyramid.eval(q).rg; return mix(v.g, v.r, dir); }
half4 main(float2 c) {
    float dir = step(size.x, c.x);
    float2 p = float2(c.x - size.x * dir, c.y);
    float4 v = flow.eval(p * scale) * gain;
    float2 w = mix(v.xy, v.zw, dir);
    float2 q = p + w;
    float2 dx = float2(1, 0);
    float2 dy = float2(0, 1);
    float ix = 0.25 * (second(q + dx, dir) - second(q - dx, dir) + first(p + dx, dir) - first(p - dx, dir));
    float iy = 0.25 * (second(q + dy, dir) - second(q - dy, dir) + first(p + dy, dir) - first(p - dy, dir));
    float it = second(q, dir) - first(p, dir);
    float seen = step(0, q.x) * step(0, q.y) * step(q.x, size.x) * step(q.y, size.y);
    return half4(half3(ix, iy, it - ix * w.x - iy * w.y) * half(seen), 1);
}
)";

const char* const kJacobiHead = R"(
uniform shader flow;
uniform shader terms;
uniform float scale;
uniform float gain;
uniform float alpha2;
uniform float2 size;
float4 source(float2 q) { return flow.eval(q * scale) * gain; }
float4 relax(float2 q, float4 m) {
    float2 c = clamp(q, float2(0.5), size - float2(0.5));
    float3 f = terms.eval(c).rgb;
    float3 g = terms.eval(c + float2(size.x, 0)).rgb;
    float gradF = f.x * f.x + f.y * f.y;
    float gradG = g.x * g.x + g.y * g.y;
    float kf = (f.x * m.x + f.y * m.y + f.z) / (alpha2 + gradF);
    float kb = (g.x * m.z + g.y * m.w + g.z) / (alpha2 + gradG);
    float df = mix(0.88, 1.0, smoothstep(0.0, 1e-4, gradF + f.z * f.z));
    float db = mix(0.88, 1.0, smoothstep(0.0, 1e-4, gradG + g.z * g.z));
    float2 limit = size * 0.4;
    return float4(clamp((m.xy - f.xy * kf) * df, -limit, limit), clamp((m.zw - g.xy * kb) * db, -limit, limit));
}
half4 main(float2 p) {
)";

const char* const kSharp = R"(
half4 sharpNAME(float2 x) {
    float2 c = floor(x - 0.5) + 0.5;
    float2 f = x - c;
    float2 w0 = f * (-0.5 + f * (1.0 - 0.5 * f));
    float2 w1 = 1.0 + f * f * (-2.5 + 1.5 * f);
    float2 w2 = f * (0.5 + f * (2.0 - 1.5 * f));
    float2 w3 = f * f * (-0.5 + 0.5 * f);
    float2 w12 = w1 + w2;
    float2 m = c + w2 / w12;
    float2 lo = c - 1.0;
    float2 hi = c + 2.0;
    float4 sum = float4(NAME.eval(m)) * w12.x * w12.y
        + float4(NAME.eval(float2(lo.x, m.y))) * w0.x * w12.y + float4(NAME.eval(float2(hi.x, m.y))) * w3.x * w12.y
        + float4(NAME.eval(float2(m.x, lo.y))) * w12.x * w0.y + float4(NAME.eval(float2(m.x, hi.y))) * w12.x * w3.y;
    float4 v = sum / (w12.x * w12.y + (w0.x + w3.x) * w12.y + w12.x * (w0.y + w3.y));
    float alpha = clamp(v.a, 0.0, 1.0);
    return half4(half3(clamp(v.rgb, float3(0.0), float3(alpha))), half(alpha));
}
)";

const char* const kWarpHead = R"(
uniform shader a;
uniform shader b;
uniform shader flow;
uniform float t;
uniform float d;
uniform float2 size;
)";

const char* const kWarp = R"(
float2 maxFlow() { return size * 0.4; }
float2 fwd(float2 x) {
    float2 q = clamp(x / d, float2(0.5), max(size / d - float2(0.5), float2(0.5)));
    return clamp(flow.eval(q).rg * d, -maxFlow(), maxFlow());
}
float2 bwd(float2 x) {
    float2 q = clamp(x / d, float2(0.5), max(size / d - float2(0.5), float2(0.5)));
    return clamp(flow.eval(q).ba * d, -maxFlow(), maxFlow());
}
float inside(float2 x) { return step(0, x.x) * step(0, x.y) * step(x.x, size.x) * step(x.y, size.y); }
half4 main(float2 p) {
    float2 pa = p - t * fwd(p);
    pa = p - t * fwd(pa);
    pa = p - t * fwd(pa);
    float2 pb = p - (1 - t) * bwd(p);
    pb = p - (1 - t) * bwd(pb);
    pb = p - (1 - t) * bwd(pb);
    float2 fa = fwd(pa);
    float2 gb = bwd(pb);
    float2 ga = bwd(pa + fa);
    float2 fb = fwd(pb + gb);
    float2 ra = pa + t * fa - p;
    float2 rb = pb + (1 - t) * gb - p;
    float la = dot(fa + ga, fa + ga) * inside(pa + fa) + dot(ra, ra);
    float lb = dot(gb + fb, gb + fb) * inside(pb + gb) + dot(rb, rb);
    float ka = 0.01 * (dot(fa, fa) + dot(ga, ga)) + 0.5 * d * d;
    float kb = 0.01 * (dot(gb, gb) + dot(fb, fb)) + 0.5 * d * d;
    float ca = (1 - smoothstep(ka, 4 * ka, la)) * inside(pa);
    float cb = (1 - smoothstep(kb, 4 * kb, lb)) * inside(pb);
    half4 blend = mix(a.eval(p), b.eval(p), half(t));
    float wa = max(1 - t, 0.01) * ca;
    float wb = max(t, 0.01) * cb;
    if (wa + wb <= 1e-5) { return blend; }
    float inv = 1 / (wa + wb);
    float2 ca_p = clamp(pa, float2(0.5), size - float2(0.5));
    float2 cb_p = clamp(pb, float2(0.5), size - float2(0.5));
    half4 warped = sharpa(ca_p) * half(wa * inv) + sharpb(cb_p) * half(wb * inv);
    return mix(blend, warped, half(max(ca, cb)));
}
)";

const char* const kBlend = R"(
uniform shader a;
uniform shader b;
uniform float t;
half4 main(float2 p) { return mix(a.eval(p), b.eval(p), half(t)); }
)";

// Averages the dense field over one cell, for the prepared (Optical Flow) cache.
const char* const kCellsDown = R"(
uniform shader field;
uniform float2 gridSize;
uniform float2 size;
half4 main(float2 p) {
    float2 cellSize = size / max(gridSize, float2(1.0));
    float2 base = (p - 0.5) * cellSize;
    float4 sum = float4(0);
    for (int y = 0; y < 2; y++) {
        for (int x = 0; x < 2; x++) {
            float2 q = clamp(base + (float2(x, y) + 0.5) * 0.5 * cellSize, float2(0.5), size - float2(0.5));
            sum += float4(field.eval(q));
        }
    }
    return half4(sum * 0.25);
}
)";

// Expands normalized cells back into a dense field scaled for the target frame size.
const char* const kCellsUp = R"(
uniform shader cells;
uniform float2 srcSize;
uniform float2 dstSize;
uniform float2 gain;
half4 main(float2 p) {
    float2 q = clamp((p / max(dstSize, float2(1.0))) * srcSize, float2(0.5), max(srcSize - float2(0.5), float2(0.5)));
    float4 v = float4(cells.eval(q));
    return half4(v.x * gain.x, v.y * gain.y, v.z * gain.x, v.w * gain.y);
}
)";

const char* const kSoft = R"(
uniform shader p;
uniform shader a;
uniform shader b;
uniform shader n;
uniform float4 w;
half4 main(float2 q) { return p.eval(q) * half(w.x) + a.eval(q) * half(w.y) + b.eval(q) * half(w.z) + n.eval(q) * half(w.w); }
)";

std::string MotionBlurSource(int taps) {
    return std::string(R"(
uniform shader image;
uniform shader flow;
uniform float t;
uniform float k;
uniform float d;
uniform float2 size;
uniform float2 flowSize;
half4 main(float2 p) {
    float2 c = clamp(p, float2(0.5), max(size - float2(0.5), float2(0.5)));
    float2 fc = clamp(c / max(d, 1.0), float2(0.5), max(flowSize - float2(0.5), float2(0.5)));
    float4 f = float4(flow.eval(fc));
    float2 v = mix(f.rg, -f.ba, clamp(t, 0.0, 1.0)) * d * k;
    float len = length(v);
    if (!(len >= 0.5)) {
        float4 base = float4(image.eval(c));
        float ba = clamp(base.a, 0.0, 1.0);
        return half4(half3(clamp(base.rgb, float3(0.0), float3(ba))), half(ba));
    }
    float maxSpan = max(min(size.x, size.y) * 0.25, 16.0);
    if (len > maxSpan) {
        v *= maxSpan / len;
    }
    float4 sum = float4(0);
    float wsum = 0.0;
    const int TAPS = )") + std::to_string(taps) + R"(;
    for (int i = 0; i < TAPS; i++) {
        float u = (float(i) / float(TAPS - 1)) * 2.0 - 1.0;
        float w = exp(-2.2 * u * u);
        float2 q = clamp(c + v * (0.5 * u), float2(0.5), max(size - float2(0.5), float2(0.5)));
        float4 s = float4(image.eval(q));
        float sa = clamp(s.a, 0.0, 1.0);
        sum += float4(clamp(s.rgb, float3(0.0), float3(sa)), sa) * w;
        wsum += w;
    }
    float4 outColor = sum / max(wsum, 1e-5);
    float alpha = clamp(outColor.a, 0.0, 1.0);
    return half4(half3(clamp(outColor.rgb, float3(0.0), float3(alpha))), half(alpha));
}
)";
}

const char* const kMoshMotion = R"(
uniform shader flow;
uniform shader prior;
uniform float intensity;
uniform float bloom;
uniform float glitch;
uniform float cell;
uniform float salt;
float hash(float2 p) { return fract(sin(dot(p, float2(12.9898, 78.233))) * 43758.5453); }
half4 main(float2 p) {
    float2 id = floor(p / cell);
    float2 c = (id + 0.5) * cell;
    float2 m = float2(flow.eval(c).ba) * intensity + float2(prior.eval(c).rg) * bloom;
    float h = hash(id + salt);
    if (h < glitch * 0.15) { m += (float2(hash(id + salt + 17.0), hash(id + salt + 41.0)) - 0.5) * cell * 6.0; }
    return half4(half2(m), 0, 1);
}
)";

const char* const kMoshImage = R"(
uniform shader state;
uniform shader frame;
uniform shader motion;
uniform float d;
uniform float decay;
half4 main(float2 p) {
    float2 m = floor(float2(motion.eval(p / d).rg) * d + 0.5);
    return mix(state.eval(p + m), frame.eval(p), half(decay));
}
)";

constexpr int kFused[] = {1, 2, 4};

std::string Name(int step, int x, int y) {
    auto number = [](int v) { return v < 0 ? "m" + std::to_string(-v) : std::to_string(v); };
    return "v" + std::to_string(step) + "_" + number(x) + "_" + number(y);
}

std::string Named(std::string source, const std::string& name) {
    for (size_t at = source.find("NAME"); at != std::string::npos; at = source.find("NAME", at)) source.replace(at, 4, name);
    return source;
}

std::string WarpSource() { return std::string(kWarpHead) + Named(kSharp, "a") + Named(kSharp, "b") + kWarp; }

std::string JacobiSource(int steps) {
    std::string s = kJacobiHead;
    for (int step = 0; step <= steps; step++) {
        const int reach = steps - step;
        for (int y = -reach; y <= reach; y++) {
            for (int x = -reach; x <= reach; x++) {
                const int distance = std::abs(x) + std::abs(y);
                if (distance > reach || (reach - distance) % 2) continue;
                const std::string at = "p + float2(" + std::to_string(x) + ", " + std::to_string(y) + ")";
                s += "    float4 " + Name(step, x, y) + " = ";
                if (step == 0) {
                    s += "source(" + at + ");\n";
                } else {
                    s += "relax(" + at + ", 0.25 * (" + Name(step - 1, x + 1, y) + " + " + Name(step - 1, x - 1, y) + " + " +
                         Name(step - 1, x, y + 1) + " + " + Name(step - 1, x, y - 1) + "));\n";
                }
            }
        }
    }
    return s + "    return half4(" + Name(steps, 0, 0) + ");\n}\n";
}

struct Effects {
    sk_sp<SkRuntimeEffect> grey, down, derivatives, warp, blend, cellsDown, cellsUp;
    sk_sp<SkRuntimeEffect> jacobi[3];
    bool ok() const { return grey && down && derivatives && warp && blend && jacobi[0] && jacobi[1] && jacobi[2]; }
    bool cells() const { return cellsDown && cellsUp; }
};

sk_sp<SkRuntimeEffect> Compile(const std::string& sksl) {
    auto result = SkRuntimeEffect::MakeForShader(SkString(sksl.c_str()));
    if (!result.effect) LOGE("%s", result.errorText.c_str());
    return result.effect;
}

const Effects& Shaders() {
    static const Effects effects{Compile(kGrey), Compile(kDown), Compile(kDerivatives), Compile(WarpSource()), Compile(kBlend),
                                 Compile(kCellsDown), Compile(kCellsUp),
                                 {Compile(JacobiSource(kFused[0])), Compile(JacobiSource(kFused[1])), Compile(JacobiSource(kFused[2]))}};
    return effects;
}

sk_sp<SkShader> Sample(const sk_sp<SkImage>& image, SkFilterMode filter = SkFilterMode::kLinear) {
    return image->makeShader(SkTileMode::kClamp, SkTileMode::kClamp, SkSamplingOptions(filter));
}

double Since(Clock::time_point start) { return std::chrono::duration<double, std::milli>(Clock::now() - start).count(); }

class Gpu {
public:
    explicit Gpu(const GpuContext& context) : fContext(context) {}

    sk_sp<SkSurface> field(int w, int h) {
        return this->surface(SkImageInfo::Make(w, h, kRGBA_F16_SkColorType, kPremul_SkAlphaType, nullptr));
    }

    sk_sp<SkSurface> picture(int w, int h) {
        return this->surface(SkImageInfo::Make(w, h, kRGBA_8888_SkColorType, kPremul_SkAlphaType, SkColorSpace::MakeSRGB()));
    }

    sk_sp<SkImage> draw(const sk_sp<SkSurface>& target, const SkRuntimeShaderBuilder& builder) {
        if (!target || fFailed) { fFailed = true; return nullptr; }
        SkPaint paint;
        paint.setShader(builder.makeShader());
        paint.setBlendMode(SkBlendMode::kSrc);
        target->getCanvas()->drawPaint(paint);
        fPasses++;
#ifdef AM_DESKTOP
        return target->makeImageSnapshot();
#else
        return fContext.ganesh ? target->makeImageSnapshot() : SkSurfaces::AsImage(target);
#endif
    }

    bool submit() {
        if (fFailed) return false;
        if (fContext.ganesh) {
            fContext.ganesh->flushAndSubmit(GrSyncCpu::kYes);
            fFailed = fContext.ganesh->abandoned();
            return !fFailed;
        }
#ifdef AM_DESKTOP
        return true;
#else
        auto recording = fContext.recorder->snap();
        if (!recording || !fContext.graphite->insertRecording({recording.get()}) ||
            !fContext.graphite->submit(skgpu::graphite::SyncToCpu::kYes)) {
            fFailed = true;
        }
        return !fFailed;
#endif
    }

    bool failed() const { return fFailed; }
    int passes() const { return fPasses; }

private:
    sk_sp<SkSurface> surface(const SkImageInfo& info) {
#ifdef AM_DESKTOP
        return fContext.ganesh ? SkSurfaces::RenderTarget(fContext.ganesh, skgpu::Budgeted::kYes, info) : SkSurfaces::Raster(info);
#else
        return fContext.ganesh ? SkSurfaces::RenderTarget(fContext.ganesh, skgpu::Budgeted::kYes, info)
                               : SkSurfaces::RenderTarget(fContext.recorder, info);
#endif
    }

    GpuContext fContext;
    bool fFailed = false;
    int fPasses = 0;
};

std::vector<sk_sp<SkImage>> Pyramid(Gpu& gpu, const Effects& fx, const sk_sp<SkImage>& a, const sk_sp<SkImage>& b,
                                    int divisor, int levels) {
    int w = (a->width() + divisor - 1) / divisor, h = (a->height() + divisor - 1) / divisor;
    SkRuntimeShaderBuilder grey(fx.grey);
    grey.child("a") = Sample(a);
    grey.child("b") = Sample(b);
    grey.uniform("d") = (float)divisor;
    std::vector<sk_sp<SkImage>> pyramid{gpu.draw(gpu.field(w, h), grey)};
    while ((int)pyramid.size() < levels && std::min(w, h) >= 32 && pyramid.back()) {
        w = (w + 1) / 2;
        h = (h + 1) / 2;
        SkRuntimeShaderBuilder down(fx.down);
        down.child("src") = Sample(pyramid.back());
        pyramid.push_back(gpu.draw(gpu.field(w, h), down));
    }
    return pyramid;
}

int FusedIndex(int remaining, int most) {
    for (int i = 2; i > 0; i--) {
        if (kFused[i] <= std::min(remaining, most)) return i;
    }
    return 0;
}

}

FlowQuality FlowQualityOf(int value) {
    if (value <= static_cast<int>(FlowQuality::Low)) return FlowQuality::Low;
    if (value >= static_cast<int>(FlowQuality::High)) return FlowQuality::High;
    return FlowQuality::Medium;
}

InterpolationParams FlowQualityParams(FlowQuality quality) {
    switch (quality) {
        case FlowQuality::Low:
            return {8, 4, 4, 1, 0.15f, 4};
        case FlowQuality::High:
            return {2, 6, 8, 2, 0.15f, 4};
        case FlowQuality::Medium:
        default:
            return {4, 5, 6, 2, 0.15f, 4};
    }
}

const char* FlowQualityCacheTag(FlowQuality quality) {
    switch (quality) {
        case FlowQuality::Low:
            return "low";
        case FlowQuality::High:
            return "high";
        case FlowQuality::Medium:
        default:
            return "medium";
    }
}

sk_sp<SkImage> EstimateFlow(const GpuContext& context, const sk_sp<SkImage>& a,
                            const sk_sp<SkImage>& b, const InterpolationParams& params, FlowStats* stats) {
    const Effects& fx = Shaders();
    if (!fx.ok() || !a || !b) return nullptr;
    if (context.ganesh) context.ganesh->flushAndSubmit(GrSyncCpu::kYes);
#ifndef AM_DESKTOP
    else context.graphite->submit(skgpu::graphite::SyncToCpu::kYes);
#endif
    const auto start = Clock::now();
    const float alpha = (std::isfinite(params.alpha) && params.alpha > 0.0f) ? params.alpha : 0.15f;
    const int fuse = std::max(params.fuse, 1);
    Gpu gpu(context);
    const auto pyramid = Pyramid(gpu, fx, a, b, std::max(params.divisor, 1), std::max(params.levels, 1));
    sk_sp<SkImage> flow;
    for (int level = (int)pyramid.size() - 1; level >= 0 && !gpu.failed() && pyramid[level]; level--) {
        const sk_sp<SkImage>& grey = pyramid[level];
        const int w = grey->width(), h = grey->height();
        const SkV2 size{(float)w, (float)h};
        sk_sp<SkSurface> terms = gpu.field(2 * w, h), ping = gpu.field(w, h), pong = gpu.field(w, h);
        float scale = flow ? 0.5f : 1.0f, gain = flow ? 2.0f : 0.0f;
        sk_sp<SkImage> current = flow ? flow : grey;
        const int iterations = std::clamp(std::max(params.iterations, 1) << level, 1, 64);
        for (int warp = 0; warp < std::max(params.warps, 1) && current; warp++) {
            SkRuntimeShaderBuilder d(fx.derivatives);
            d.child("pyramid") = Sample(grey);
            d.child("flow") = Sample(current);
            d.uniform("scale") = scale;
            d.uniform("gain") = gain;
            d.uniform("size") = size;
            const sk_sp<SkImage> derivatives = gpu.draw(terms, d);
            for (int done = 0; done < iterations && derivatives && current;) {
                const int fused = FusedIndex(iterations - done, fuse);
                SkRuntimeShaderBuilder j(fx.jacobi[fused]);
                j.child("flow") = Sample(current, scale == 1.0f ? SkFilterMode::kNearest : SkFilterMode::kLinear);
                j.child("terms") = Sample(derivatives, SkFilterMode::kNearest);
                j.uniform("scale") = scale;
                j.uniform("gain") = gain;
                j.uniform("alpha2") = alpha * alpha;
                j.uniform("size") = size;
                current = gpu.draw(ping, j);
                std::swap(ping, pong);
                scale = 1.0f;
                gain = 1.0f;
                done += kFused[fused];
            }
        }
        flow = current;
    }
    const bool ok = gpu.submit() && flow;
    if (stats) *stats = {gpu.passes(), (int)pyramid.size(), Since(start)};
    if (!ok) LOGE("flow estimation failed");
    return ok ? flow : nullptr;
}

sk_sp<SkImage> SynthesizeFrame(const GpuContext& context, const sk_sp<SkImage>& a,
                               const sk_sp<SkImage>& b, const sk_sp<SkImage>& flow, float t, int divisor, double* ms,
                               const sk_sp<SkImage>& before, const sk_sp<SkImage>& after) {
    static const sk_sp<SkRuntimeEffect> soft = Compile(kSoft);
    const Effects& fx = Shaders();
    if (!fx.ok() || !a || !b) return nullptr;
    const float clampedT = std::isfinite(t) ? std::clamp(t, 0.0f, 1.0f) : 0.0f;
    const bool four = !flow && before && after;
    if (four && !soft) return nullptr;
    const auto start = Clock::now();
    Gpu gpu(context);
    SkRuntimeShaderBuilder builder(four ? soft : flow ? fx.warp : fx.blend);
    builder.child("a") = Sample(a);
    builder.child("b") = Sample(b);
    if (four) {
        const float u = 1.0f - clampedT;
        builder.child("p") = Sample(before);
        builder.child("n") = Sample(after);
        builder.uniform("w") = SkV4{
            u * u * u / 6,
            (3 * clampedT * clampedT * clampedT - 6 * clampedT * clampedT + 4) / 6,
            (-3 * clampedT * clampedT * clampedT + 3 * clampedT * clampedT + 3 * clampedT + 1) / 6,
            clampedT * clampedT * clampedT / 6,
        };
    } else {
        builder.uniform("t") = clampedT;
    }
    if (flow) {
        builder.child("flow") = Sample(flow);
        builder.uniform("d") = (float)std::max(divisor, 1);
        builder.uniform("size") = SkV2{(float)a->width(), (float)a->height()};
    }
    sk_sp<SkImage> out = gpu.draw(gpu.picture(a->width(), a->height()), builder);
    if (!gpu.submit() || !out) {
        LOGE("frame synthesis failed");
        return nullptr;
    }
    if (ms) *ms = Since(start);
    return out;
}

float HalfToFloat(uint16_t h) {
    const uint32_t sign = (uint32_t)(h >> 15) << 31;
    const int exp = (h >> 10) & 31;
    const uint32_t frac = h & 1023;
    if (exp == 0) {
        if (frac == 0) {
            float zero;
            std::memcpy(&zero, &sign, sizeof(zero));
            return zero;
        }
        const float mag = std::ldexp((float)frac, -24);
        return sign ? -mag : mag;
    }
    uint32_t bits;
    if (exp == 31) bits = sign | (0xFFu << 23) | (frac << 13);
    else bits = sign | ((uint32_t)(exp + 112) << 23) | (frac << 13);
    float out;
    std::memcpy(&out, &bits, sizeof(out));
    return out;
}

uint16_t FloatToHalf(float value) {
    uint32_t bits;
    std::memcpy(&bits, &value, sizeof(bits));
    const uint32_t sign = (bits >> 16) & 0x8000u;
    const int exp = (int)((bits >> 23) & 255) - 112;
    const uint32_t frac = bits & 0x7FFFFFu;
    if (exp >= 31) return (uint16_t)(sign | 0x7C00u | (frac != 0 ? 0x200u : 0));
    if (exp <= 0) return (uint16_t)sign;
    return (uint16_t)(sign | ((uint32_t)exp << 10) | (frac >> 13));
}

constexpr float kFlowCellScale = 16384.0f;

// Cell values travel as fixed point normalized by flow dimensions so preview/export resolutions match cleanly.
std::vector<int16_t> ReadFlowCells(const GpuContext& context, const sk_sp<SkImage>& flow, int divisor, int cell,
                                   int* width, int* height) {
    (void)divisor;
    const Effects& fx = Shaders();
    if (!flow || !fx.cells() || cell <= 0) return {};
    if (context.ganesh) context.ganesh->flushAndSubmit(GrSyncCpu::kYes);
#ifndef AM_DESKTOP
    else if (context.graphite) context.graphite->submit(skgpu::graphite::SyncToCpu::kYes);
#endif
    Gpu gpu(context);
    const int fw = flow->width(), fh = flow->height();
    const int cw = std::max(1, (fw + cell - 1) / cell), ch = std::max(1, (fh + cell - 1) / cell);
    SkRuntimeShaderBuilder down(fx.cellsDown);
    down.child("field") = Sample(flow);
    down.uniform("gridSize") = SkV2{(float)cw, (float)ch};
    down.uniform("size") = SkV2{(float)fw, (float)fh};
    const sk_sp<SkImage> cells = gpu.draw(gpu.field(cw, ch), down);
    if (!cells || !gpu.submit()) {
        LOGE("flow cells failed");
        return {};
    }
    const SkImageInfo info = SkImageInfo::Make(cw, ch, kRGBA_F16_SkColorType, kPremul_SkAlphaType, nullptr);
    std::vector<uint16_t> pixels((size_t)cw * ch * 4);
    if (!cells->readPixels(info, pixels.data(), (size_t)cw * 8, 0, 0)) {
        LOGE("flow cells could not be read");
        return {};
    }
    std::vector<int16_t> out(pixels.size());
    const float invW = 1.0f / (float)std::max(fw, 1);
    const float invH = 1.0f / (float)std::max(fh, 1);
    for (size_t i = 0; i < pixels.size(); i++) {
        const float raw = HalfToFloat(pixels[i]);
        if (!std::isfinite(raw)) {
            out[i] = 0;
            continue;
        }
        const float norm = std::clamp(raw * ((i & 1u) ? invH : invW), -1.0f, 1.0f);
        out[i] = (int16_t)std::clamp((int)std::lround(norm * kFlowCellScale), -32768, 32767);
    }
    *width = cw;
    *height = ch;
    return out;
}

sk_sp<SkImage> FlowFromCells(const GpuContext& context, const int16_t* values, int width, int height, int cell,
                             int frameWidth, int frameHeight, int divisor) {
    (void)cell;
    const Effects& fx = Shaders();
    if (!values || width <= 0 || height <= 0 || frameWidth <= 0 || frameHeight <= 0 || divisor <= 0 || !fx.cells()) return nullptr;
    std::vector<uint16_t> pixels((size_t)width * height * 4);
    for (size_t i = 0; i < pixels.size(); i++) pixels[i] = FloatToHalf((float)values[i] / kFlowCellScale);
    const SkImageInfo info = SkImageInfo::Make(width, height, kRGBA_F16_SkColorType, kPremul_SkAlphaType, nullptr);
    sk_sp<SkImage> held = SkImages::RasterFromPixmapCopy(SkPixmap(info, pixels.data(), (size_t)width * 8));
    Gpu gpu(context);
    if (held && context.ganesh) held = SkImages::TextureFromImage(context.ganesh, held.get(), {});
#ifndef AM_DESKTOP
    else if (held && context.recorder) held = SkImages::TextureFromImage(context.recorder, held.get(), {});
#endif
    if (!held) return nullptr;
    const int fw = std::max(1, (frameWidth + divisor - 1) / divisor);
    const int fh = std::max(1, (frameHeight + divisor - 1) / divisor);
    const SkV2 dstSize{(float)frameWidth / (float)divisor, (float)frameHeight / (float)divisor};
    SkRuntimeShaderBuilder up(fx.cellsUp);
    up.child("cells") = Sample(held, SkFilterMode::kLinear);
    up.uniform("srcSize") = SkV2{(float)width, (float)height};
    up.uniform("dstSize") = dstSize;
    up.uniform("gain") = dstSize;
    sk_sp<SkImage> flow = gpu.draw(gpu.field(fw, fh), up);
    if (!flow || !gpu.submit()) {
        LOGE("flow cells could not be expanded");
        return nullptr;
    }
    return flow;
}

int MotionBlurTapCount(float length) {
    if (!std::isfinite(length) || length <= 0.0f) return 0;
    if (length <= 0.35f) return 7;
    if (length <= 0.70f) return 11;
    return 15;
}

float MotionBlurMaxSpan(int width, int height) {
    return std::max(std::min((float)std::max(width, 1), (float)std::max(height, 1)) * 0.25f, 16.0f);
}

float MotionBlurTapWeight(int index, int taps) {
    if (taps <= 1) return 1.0f;
    const float u = (2.0f * (float)index / (float)(taps - 1)) - 1.0f;
    return std::exp(-2.2f * u * u);
}

void ClampMotionBlurVector(float vx, float vy, int width, int height, float* outX, float* outY) {
    if (!outX || !outY) return;
    if (!std::isfinite(vx) || !std::isfinite(vy)) {
        *outX = 0.0f;
        *outY = 0.0f;
        return;
    }
    const float len = std::hypot(vx, vy);
    if (!(len >= 0.5f)) {
        *outX = 0.0f;
        *outY = 0.0f;
        return;
    }
    const float maxSpan = MotionBlurMaxSpan(width, height);
    const float scale = len > maxSpan ? (maxSpan / len) : 1.0f;
    *outX = vx * scale;
    *outY = vy * scale;
}

namespace {

void SampleBilinearRgba(const uint8_t* src, int width, int height, size_t rowBytes, float px, float py, bool premul, float out[4]) {
    const float cx = std::clamp(px, 0.5f, std::max((float)width - 0.5f, 0.5f)) - 0.5f;
    const float cy = std::clamp(py, 0.5f, std::max((float)height - 0.5f, 0.5f)) - 0.5f;
    const int x0 = std::clamp((int)std::floor(cx), 0, width - 1);
    const int y0 = std::clamp((int)std::floor(cy), 0, height - 1);
    const int x1 = std::min(x0 + 1, width - 1);
    const int y1 = std::min(y0 + 1, height - 1);
    const float fx = cx - (float)x0;
    const float fy = cy - (float)y0;
    const float wx[4] = {(1.0f - fx) * (1.0f - fy), fx * (1.0f - fy), (1.0f - fx) * fy, fx * fy};
    const uint8_t* p[4] = {
        src + (size_t)y0 * rowBytes + (size_t)x0 * 4,
        src + (size_t)y0 * rowBytes + (size_t)x1 * 4,
        src + (size_t)y1 * rowBytes + (size_t)x0 * 4,
        src + (size_t)y1 * rowBytes + (size_t)x1 * 4,
    };
    out[0] = out[1] = out[2] = out[3] = 0.0f;
    for (int i = 0; i < 4; i++) {
        const float a = std::clamp(p[i][3] / 255.0f, 0.0f, 1.0f);
        const float rgbScale = premul ? (1.0f / 255.0f) : (a / 255.0f);
        out[0] += std::min((float)p[i][0] * rgbScale, a) * wx[i];
        out[1] += std::min((float)p[i][1] * rgbScale, a) * wx[i];
        out[2] += std::min((float)p[i][2] * rgbScale, a) * wx[i];
        out[3] += a * wx[i];
    }
}

void SampleBilinearFlow(const float* flow, int width, int height, float px, float py, float out[4]) {
    const float cx = std::clamp(px, 0.5f, std::max((float)width - 0.5f, 0.5f)) - 0.5f;
    const float cy = std::clamp(py, 0.5f, std::max((float)height - 0.5f, 0.5f)) - 0.5f;
    const int x0 = std::clamp((int)std::floor(cx), 0, width - 1);
    const int y0 = std::clamp((int)std::floor(cy), 0, height - 1);
    const int x1 = std::min(x0 + 1, width - 1);
    const int y1 = std::min(y0 + 1, height - 1);
    const float fx = cx - (float)x0;
    const float fy = cy - (float)y0;
    const float wx[4] = {(1.0f - fx) * (1.0f - fy), fx * (1.0f - fy), (1.0f - fx) * fy, fx * fy};
    const int idx[4] = {(y0 * width + x0) * 4, (y0 * width + x1) * 4, (y1 * width + x0) * 4, (y1 * width + x1) * 4};
    out[0] = out[1] = out[2] = out[3] = 0.0f;
    for (int i = 0; i < 4; i++) {
        for (int c = 0; c < 4; c++) out[c] += flow[idx[i] + c] * wx[i];
    }
}

}

void MotionBlurRgbaCpu(const uint8_t* src, uint8_t* dst, int width, int height, size_t rowBytes,
                       const float* flowRgba, int flowWidth, int flowHeight, float t, float length, int divisor, bool premul) {
    if (!src || !dst || width <= 0 || height <= 0 || rowBytes < (size_t)width * 4) return;
    const int taps = MotionBlurTapCount(length);
    if (taps == 0 || !flowRgba || flowWidth <= 0 || flowHeight <= 0) {
        for (int y = 0; y < height; y++) std::memcpy(dst + (size_t)y * rowBytes, src + (size_t)y * rowBytes, (size_t)width * 4);
        return;
    }
    const float tc = std::clamp(t, 0.0f, 1.0f);
    const float d = (float)std::max(divisor, 1);
    for (int y = 0; y < height; y++) {
        const float py = (float)y + 0.5f;
        uint8_t* rowDst = dst + (size_t)y * rowBytes;
        const uint8_t* rowSrc = src + (size_t)y * rowBytes;
        for (int x = 0; x < width; x++) {
            const float px = (float)x + 0.5f;
            float f[4];
            SampleBilinearFlow(flowRgba, flowWidth, flowHeight, px / d, py / d, f);
            const float rawVx = (f[0] + (-f[2] - f[0]) * tc) * d * length;
            const float rawVy = (f[1] + (-f[3] - f[1]) * tc) * d * length;
            float vx = 0.0f, vy = 0.0f;
            ClampMotionBlurVector(rawVx, rawVy, width, height, &vx, &vy);
            if (vx == 0.0f && vy == 0.0f) {
                std::memcpy(rowDst + (size_t)x * 4, rowSrc + (size_t)x * 4, 4);
                continue;
            }
            float sum[4] = {0.0f, 0.0f, 0.0f, 0.0f};
            float wsum = 0.0f;
            for (int i = 0; i < taps; i++) {
                const float u = (2.0f * (float)i / (float)(taps - 1)) - 1.0f;
                const float w = MotionBlurTapWeight(i, taps);
                float sample[4];
                SampleBilinearRgba(src, width, height, rowBytes, px + vx * (0.5f * u), py + vy * (0.5f * u), premul, sample);
                for (int c = 0; c < 4; c++) sum[c] += sample[c] * w;
                wsum += w;
            }
            const float inv = 1.0f / std::max(wsum, 1e-5f);
            const float a = std::clamp(sum[3] * inv, 0.0f, 1.0f);
            uint8_t* outPx = rowDst + (size_t)x * 4;
            for (int c = 0; c < 3; c++) {
                const float premulC = std::clamp(sum[c] * inv, 0.0f, a);
                const float finalC = premul ? premulC : (a > 1e-5f ? std::clamp(premulC / a, 0.0f, 1.0f) : 0.0f);
                outPx[c] = (uint8_t)std::lround(finalC * 255.0f);
            }
            outPx[3] = (uint8_t)std::lround(a * 255.0f);
        }
    }
}

sk_sp<SkImage> MotionBlur(const GpuContext& context, const sk_sp<SkImage>& image,
                          const sk_sp<SkImage>& flow, float t, float length, int divisor) {
    if (!image) return nullptr;
    const int taps = MotionBlurTapCount(length);
    if (taps == 0 || !flow) return image;
    static const sk_sp<SkRuntimeEffect> blur[3] = {
        Compile(MotionBlurSource(7)),
        Compile(MotionBlurSource(11)),
        Compile(MotionBlurSource(15)),
    };
    const sk_sp<SkRuntimeEffect>& effect = taps <= 7 ? blur[0] : taps <= 11 ? blur[1] : blur[2];
    if (!effect) return image;
    Gpu gpu(context);
    SkRuntimeShaderBuilder builder(effect);
    builder.child("image") = Sample(image);
    builder.child("flow") = Sample(flow);
    builder.uniform("t") = std::clamp(t, 0.0f, 1.0f);
    builder.uniform("k") = length;
    builder.uniform("d") = (float)std::max(divisor, 1);
    builder.uniform("size") = SkV2{(float)image->width(), (float)image->height()};
    builder.uniform("flowSize") = SkV2{(float)flow->width(), (float)flow->height()};
    sk_sp<SkImage> out = gpu.draw(gpu.picture(image->width(), image->height()), builder);
    if (!gpu.submit() || !out) {
        LOGE("motion blur failed");
        return nullptr;
    }
    return out;
}

sk_sp<SkImage> MoshStep(const GpuContext& context, const sk_sp<SkImage>& state,
                        const sk_sp<SkImage>& prior, const sk_sp<SkImage>& frame, const sk_sp<SkImage>& flow, const MoshParams& params,
                        float salt, sk_sp<SkImage>* motion) {
    static const sk_sp<SkRuntimeEffect> moshMotion = Compile(kMoshMotion), moshImage = Compile(kMoshImage);
    if (!moshMotion || !moshImage || !state || !frame) return nullptr;
    const int divisor = std::max(params.flow.divisor, 1);
    const int fw = flow ? flow->width() : (frame->width() + divisor - 1) / divisor;
    const int fh = flow ? flow->height() : (frame->height() + divisor - 1) / divisor;
    const sk_sp<SkShader> none = SkShaders::Color(SK_ColorTRANSPARENT);
    Gpu gpu(context);
    SkRuntimeShaderBuilder field(moshMotion);
    field.child("flow") = flow ? Sample(flow) : none;
    field.child("prior") = prior ? Sample(prior, SkFilterMode::kNearest) : none;
    field.uniform("intensity") = params.intensity;
    field.uniform("bloom") = params.bloom;
    field.uniform("glitch") = params.glitch;
    field.uniform("cell") = std::max(params.block / divisor, 1.0f);
    field.uniform("salt") = salt;
    sk_sp<SkImage> moved = gpu.draw(gpu.field(fw, fh), field);
    SkRuntimeShaderBuilder image(moshImage);
    image.child("state") = Sample(state);
    image.child("frame") = Sample(frame);
    image.child("motion") = moved ? Sample(moved, params.block >= 2 * divisor ? SkFilterMode::kNearest : SkFilterMode::kLinear) : none;
    image.uniform("d") = (float)divisor;
    image.uniform("decay") = std::clamp(params.decay, 0.0f, 1.0f);
    sk_sp<SkImage> out = gpu.draw(gpu.picture(state->width(), state->height()), image);
    if (!gpu.submit() || !out || !moved) {
        LOGE("datamosh step failed");
        return nullptr;
    }
    *motion = moved;
    return out;
}

}
