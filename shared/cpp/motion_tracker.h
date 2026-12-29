#ifndef AM_MOTION_TRACKER_H
#define AM_MOTION_TRACKER_H

#include <array>
#include <cstdint>
#include <vector>

namespace am::track {

enum class TrackerMode : int {
    OnePoint = 1,
    TwoPoint = 2,
};

struct TrackerPointConfig {
    float x = 0.5f;
    float y = 0.5f;
    float boxW = 0.08f;
    float boxH = 0.08f;
    float searchW = 0.24f;
    float searchH = 0.24f;
};

struct TrackerStepOutput {
    float ax = 0.5f;
    float ay = 0.5f;
    float confA = 0.0f;
    float bx = 0.5f;
    float by = 0.5f;
    float confB = 0.0f;
    float scale = 1.0f;
    float rotDeg = 0.0f;
    bool valid = false;
};

struct TrackSample {
    int frame = 0;
    float ax = 0.5f;
    float ay = 0.5f;
    float confA = 0.0f;
    float bx = 0.5f;
    float by = 0.5f;
    float confB = 0.0f;
    float scale = 1.0f;
    float rotDeg = 0.0f;
    bool valid = false;
};

class MotionTrackerSession {
public:
    static constexpr int kPyramidLevels = 4;
    static constexpr int kMaxWorkDim = 640;
    static constexpr int kMaxLkIterations = 12;
    static constexpr float kLkEpsilon = 0.01f;
    static constexpr float kAdaptConfidence = 0.88f;

    MotionTrackerSession(
        int width,
        int height,
        TrackerMode mode,
        const TrackerPointConfig& pointA,
        const TrackerPointConfig& pointB) noexcept;

    ~MotionTrackerSession() = default;
    MotionTrackerSession(MotionTrackerSession&&) noexcept = default;
    MotionTrackerSession& operator=(MotionTrackerSession&&) noexcept = default;
    MotionTrackerSession(const MotionTrackerSession&) = delete;
    MotionTrackerSession& operator=(const MotionTrackerSession&) = delete;

    bool isValid() const noexcept { return valid_; }
    bool hasReference() const noexcept { return hasReference_; }
    TrackerMode mode() const noexcept { return mode_; }
    int sourceWidth() const noexcept { return srcW_; }
    int sourceHeight() const noexcept { return srcH_; }
    int workWidth() const noexcept { return workW_; }
    int workHeight() const noexcept { return workH_; }

    bool setReferenceFrame(const std::uint8_t* luma, int stride) noexcept;
    TrackerStepOutput stepFrame(const std::uint8_t* luma, int stride) noexcept;
    bool resetPoint(int pointIndex, float normX, float normY, const std::uint8_t* luma, int stride) noexcept;

private:
    struct PyramidLevel {
        int width = 0;
        int height = 0;
        std::vector<float> pixels;
        std::vector<float> gx;
        std::vector<float> gy;
    };

    using Pyramid = std::array<PyramidLevel, kPyramidLevels>;

    struct ReferencePatch {
        int halfW = 0;
        int halfH = 0;
        std::vector<float> zeroMean;
        float energy = 0.0f;
        float texture = 0.0f;
        bool valid = false;
    };

    struct PointState {
        float initNormX = 0.5f;
        float initNormY = 0.5f;
        float currX = 0.0f;
        float currY = 0.0f;
        float velX = 0.0f;
        float velY = 0.0f;
        int boxHalfW = 8;
        int boxHalfH = 8;
        int searchHalfW = 32;
        int searchHalfH = 32;
        float confidence = 0.0f;
        ReferencePatch initialPatch;
        ReferencePatch softPatch;
    };

    void allocatePyramid(Pyramid& pyr) noexcept;
    bool buildPyramid(const std::uint8_t* luma, int stride, Pyramid& pyr) noexcept;
    bool trackSinglePoint(PointState& pt, float predScale, float predCos, float predSin) noexcept;
    void refreshInitialAnchorTransform() noexcept;

    int srcW_ = 0;
    int srcH_ = 0;
    int workW_ = 0;
    int workH_ = 0;
    TrackerMode mode_ = TrackerMode::OnePoint;
    bool valid_ = false;
    bool hasReference_ = false;

    std::array<PointState, 2> points_{};
    Pyramid prevPyr_{};
    Pyramid currPyr_{};
    std::vector<float> scratchRow_;
    std::vector<float> scratchPatch_;

    float initVecX_ = 1.0f;
    float initVecY_ = 0.0f;
    float initDistPx_ = 1.0f;
    float initAngleRad_ = 0.0f;
    float lastScale_ = 1.0f;
    float lastRotDeg_ = 0.0f;
};

void interpolateOcclusionGaps(std::vector<TrackSample>& samples, float minConfidence = 0.45f) noexcept;
void smoothTrackSamples(std::vector<TrackSample>& samples, int taps = 5) noexcept;

} // namespace am::track

#endif
