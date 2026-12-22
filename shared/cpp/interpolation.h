#pragma once

#include <cstddef>
#include <cstdint>

#include "engine.h"
#include "include/core/SkImage.h"

namespace skgpu::graphite {
class Context;
class Recorder;
}
class GrDirectContext;

namespace am {

struct GpuContext {
    skgpu::graphite::Context* graphite = nullptr;
    skgpu::graphite::Recorder* recorder = nullptr;
    GrDirectContext* ganesh = nullptr;
};

// Stats of one estimate: passes, pyramid levels and the time it took.
struct FlowStats {
    int passes = 0;
    int levels = 0;
    double ms = 0;
};

enum class FlowQuality : int { Low = 0, Medium = 1, High = 2 };

FlowQuality FlowQualityOf(int value);
InterpolationParams FlowQualityParams(FlowQuality quality);
const char* FlowQualityCacheTag(FlowQuality quality);

sk_sp<SkImage> EstimateFlow(const GpuContext& context, const sk_sp<SkImage>& a,
                            const sk_sp<SkImage>& b, const InterpolationParams& params, FlowStats* stats);

// The dense field of a pair cut into cells, normalized to frame size, for the prepared (Optical Flow) cache.
std::vector<int16_t> ReadFlowCells(const GpuContext& context, const sk_sp<SkImage>& flow, int divisor, int cell,
                                   int* width, int* height);

// The prepared cells back into a field the warping shader reads at the target frame size and divisor.
sk_sp<SkImage> FlowFromCells(const GpuContext& context, const int16_t* values, int width, int height, int cell,
                             int frameWidth, int frameHeight, int divisor);

sk_sp<SkImage> MoshStep(const GpuContext& context, const sk_sp<SkImage>& state,
                        const sk_sp<SkImage>& prior, const sk_sp<SkImage>& frame, const sk_sp<SkImage>& flow, const MoshParams& params,
                        float salt, sk_sp<SkImage>* motion);

sk_sp<SkImage> SynthesizeFrame(const GpuContext& context, const sk_sp<SkImage>& a,
                               const sk_sp<SkImage>& b, const sk_sp<SkImage>& flow, float t, int divisor, double* ms,
                               const sk_sp<SkImage>& before = nullptr, const sk_sp<SkImage>& after = nullptr);

sk_sp<SkImage> MotionBlur(const GpuContext& context, const sk_sp<SkImage>& image,
                          const sk_sp<SkImage>& flow, float t, float length, int divisor);

int MotionBlurTapCount(float length);
float MotionBlurMaxSpan(int width, int height);
float MotionBlurTapWeight(int index, int taps);
void ClampMotionBlurVector(float vx, float vy, int width, int height, float* outX, float* outY);
void MotionBlurRgbaCpu(const uint8_t* src, uint8_t* dst, int width, int height, size_t rowBytes,
                       const float* flowRgba, int flowWidth, int flowHeight, float t, float length, int divisor, bool premul);

}
