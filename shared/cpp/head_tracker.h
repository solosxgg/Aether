#ifndef AM_HEAD_TRACKER_H
#define AM_HEAD_TRACKER_H

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace am::headtrack {

struct Vec2 {
    float x = 0.0f;
    float y = 0.0f;
};

struct FaceDetection {
    float x = 0.0f;
    float y = 0.0f;
    float w = 0.0f;
    float h = 0.0f;
    Vec2 headCenter{};
    float headSize = 0.0f;
    float rollDeg = 0.0f;
    float confidence = 0.0f;
    Vec2 landmarks[5]{};
    bool hasLandmarks = false;
};

enum class TrackSource : int {
    Lost = 0,
    FaceLocked = 1,
    FlowBridge = 2,
    Coasting = 3,
};

struct HeadTrackSample {
    int frameIndex = 0;
    std::int64_t ptsUs = 0;
    Vec2 headCenter{};
    float headSize = 0.0f;
    float rollDeg = 0.0f;
    float confidence = 0.0f;
    TrackSource source = TrackSource::Lost;
    FaceDetection box{};
};

struct HeadTrackerConfig {
    float smoothness = 0.35f;
    float detectConfidence = 0.45f;
    float roiDetectConfidence = 0.36f;
    float minZncc = 0.28f;
    int maxWorkingSide = 640;
    int detectSide = 320;
};

struct HeadLockOptions {
    float anchorX = 0.5f;
    float anchorY = 0.5f;
    float smoothness = 0.35f;
    bool lockPosition = true;
    bool lockScale = true;
    bool lockRotation = true;
    bool autoZoom = true;
    float videoFitWidth = 1.0f;
    float videoFitHeight = 1.0f;
    float compWidth = 1.0f;
    float compHeight = 1.0f;
    float baseLocX = 0.5f;
    float baseLocY = 0.5f;
    float basePivotX = 0.0f;
    float basePivotY = 0.0f;
    float baseScaleX = 1.0f;
    float baseScaleY = 1.0f;
    float baseRotationDeg = 0.0f;
    float fps = 30.0f;
};

struct HeadLockKeyframe {
    int frameIndex = 0;
    std::int64_t ptsUs = 0;
    float posX = 0.5f;
    float posY = 0.5f;
    float scaleX = 1.0f;
    float scaleY = 1.0f;
    float rotationDeg = 0.0f;
};

class HeadDetector {
public:
    HeadDetector();
    ~HeadDetector();
    HeadDetector(const HeadDetector&) = delete;
    HeadDetector& operator=(const HeadDetector&) = delete;

    // Loads YuNet-compatible ONNX graph (including 5-landmark kps_* outputs) without exceptions.
    bool loadOnnx(const std::uint8_t* data, std::size_t size);

    // Optional ncnn .param/.bin loader when compiled with AM_HEAD_TRACKER_NCNN.
    bool loadNcnn(const std::uint8_t* paramData, std::size_t paramSize,
                  const std::uint8_t* binData, std::size_t binSize);

    bool ready() const;

    // Detects faces in RGB888 buffer, applying display turn (0/90/180/270) before inference
    // and returning normalized [0..1] raw-frame coordinates + upright head roll.
    std::vector<FaceDetection> detectRgb(const std::uint8_t* rgb, int width, int height,
                                         int turnDeg = 0, float threshold = 0.50f) const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

class HeadTrackerSession {
public:
    explicit HeadTrackerSession(const HeadTrackerConfig& config = {});
    ~HeadTrackerSession();
    HeadTrackerSession(const HeadTrackerSession&) = delete;
    HeadTrackerSession& operator=(const HeadTrackerSession&) = delete;

    void start(const FaceDetection& target, const std::uint8_t* luma, int width, int height);

    HeadTrackSample step(int frameIndex, std::int64_t ptsUs,
                         const std::uint8_t* luma, const std::uint8_t* rgb,
                         int width, int height, int turnDeg,
                         const HeadDetector* detector,
                         const std::vector<FaceDetection>* externalDetections = nullptr);

    bool active() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

float unwrapAngleDeg(float prevDeg, float rawDeg);

std::vector<HeadTrackSample> smoothHeadSamples(const std::vector<HeadTrackSample>& samples,
                                               float smoothness, float fps = 30.0f);

std::vector<HeadLockKeyframe> solveHeadLock(const std::vector<HeadTrackSample>& samples,
                                            const HeadLockOptions& options);

}  // namespace am::headtrack

#endif
