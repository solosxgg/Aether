#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <iosfwd>
#include <vector>

struct ANativeWindow;
struct AHardwareBuffer;

namespace am {

enum class Backend : int { kGraphite = 0, kGanesh = 1, kGaneshGL = 2 };

struct SnapGuide {
    bool vertical;
    float at;
    bool wide;
};

struct PreviewOptions {
    bool pixels = false;
    int pixelDivisor = 1;
    float gridSpacing = 0;
    int solo = 0;
    std::vector<int64_t> ids;
    std::vector<SnapGuide> guides;
    float refPx = 0;
    int surfaceWidth = 0;
    float renderScale = 1.0f;
};

struct Target;

struct FrameCrop {
    int left = 0, top = 0, right = 0, bottom = 0;
};

struct InterpolationParams {
    int divisor = 4, levels = 5, iterations = 6, warps = 1;
    float alpha = 0.15f;
    int fuse = 4;
    bool operator==(const InterpolationParams&) const = default;
};

enum class SmoothMode { Off = 0, Blend = 1, Flow = 2, Ai = 3 };

// Prepared (Optical Flow) cells: forward x, y then backward x, y per cell, in quarter pixels.
struct FlowCells {
    const int16_t* values = nullptr;
    int width = 0, height = 0;
    bool ok() const { return values && width > 0 && height > 0; }
};

struct SmoothRequest {
    int64_t before = 0, a = 0, b = 0, after = 0;
    float t = 0;
    SmoothMode mode = SmoothMode::Off;
    bool soft = false;
    float blur = 0;
    const void* pixels = nullptr;
    int width = 0, height = 0;
    size_t rowBytes = 0;
    FlowCells cells;
};

struct MoshParams {
    float intensity = 1, block = 16, decay = 0.05f, glitch = 0.1f, bloom = 0.3f, source = 0;
    InterpolationParams flow;
    bool operator==(const MoshParams&) const = default;
};

void SetPipelineDir(const std::string& dir);

class Engine {
public:
    static std::unique_ptr<Engine> Make(Backend backend, std::string* error);
    virtual ~Engine() = default;

    virtual std::string info() const = 0;
    virtual bool failed() const = 0;

    virtual Target* attach(ANativeWindow* window, bool forEncoder) = 0;
    virtual void detach(Target* target) = 0;

    virtual std::string timing(Target* target) = 0;

    virtual bool setScene(const std::string& xml, std::string* error, bool keepHeld = false) = 0;
    virtual bool setScene(std::istream& source, std::string* error, bool keepHeld = false) = 0;

    virtual std::string loadEffect(const std::string& xml) = 0;

    virtual std::string testXmlEffect(const std::string& id, const std::string& xml) = 0;

    virtual void forgetHeld() = 0;

    virtual int maxPictureSize() const = 0;
    virtual bool setPicture(const std::string& uri, int64_t layerId, AHardwareBuffer* buffer,
                            const void* pixels, int width, int height, size_t rowBytes, bool opaque, int colorStandard = 0, int colorRange = 0, const FrameCrop& crop = {}) = 0;
    virtual bool setAnimatedPicture(const std::string& uri, const void* bytes, size_t size, int maxSide, bool raw) = 0;
    virtual bool setVideoFrame(const std::string& uri, int64_t layerId, int64_t pts, AHardwareBuffer* buffer, int colorStandard = 0, int colorRange = 0, const FrameCrop& crop = {}) = 0;
    // Imports a decoded frame that is already in memory, for the Prepare Optical Flow job.
    virtual bool setVideoPixels(const std::string& uri, int64_t layerId, int64_t pts, const void* pixels, int width, int height, size_t rowBytes) = 0;
    virtual void forgetVideoFrames(const std::string& uri, int64_t layerId) = 0;
    virtual bool interpolateVideo(const std::string& uri, int64_t layerId, const SmoothRequest& request, const InterpolationParams& params) = 0;

    // The dense flow of a pair of imported frames, quantised into cells, for the prepared (Optical Flow) cache.
    virtual std::vector<int16_t> videoFlowCells(const std::string& uri, int64_t layerId, int64_t a, int64_t b,
                                                int cell, const InterpolationParams& params, int* width, int* height) = 0;
    virtual int moshStart(const std::string& uri, int64_t layerId, const std::vector<int64_t>& pts, const MoshParams& params) = 0;
    virtual bool moshFrame(const std::string& uri, int64_t layerId, int step, AHardwareBuffer* buffer, int colorStandard, int colorRange,
                           const FrameCrop& crop) = 0;
    virtual std::vector<int64_t> videoTrail(const std::string& uri, int64_t layerId, int64_t shown, const std::vector<int64_t>& tags, float step) = 0;
    virtual void setTrailBudget(int layerMb) = 0;
    virtual bool videoTrailFrame(const std::string& uri, int64_t layerId, int64_t tag, AHardwareBuffer* buffer, int colorStandard, int colorRange,
                                 const FrameCrop& crop) = 0;

    virtual int renderScene(Target* target, double timeMs, float scale, float dx, float dy,
                            uint32_t background, int64_t selectedId, int handles, const PreviewOptions& view) = 0;

    virtual void setCameraView(bool on) = 0;

    virtual void setAccurateBlur(bool on) = 0;

    virtual int renderFrame(Target* target, double timeMs, uint32_t background, int64_t presentTimeNs) = 0;

    virtual int renderBuffer(AHardwareBuffer* buffer, double timeMs, uint32_t background) = 0;

    virtual void releaseBuffers() = 0;
    virtual void trim(bool purgePrograms = false) = 0;
    virtual void clearScene() = 0;

    virtual bool layerQuad(int64_t layerId, double timeMs, float xy[8]) = 0;

    virtual bool propertyNumbers(int64_t layerId, int effect, const std::string& name, double timeMs, float values[3]) = 0;

    virtual bool layerMatrix(int64_t layerId, double timeMs, float m[18]) = 0;

    virtual bool layerBounds(int64_t layerId, double timeMs, float ltrb[4]) = 0;

    virtual std::vector<float> modelJoints(int64_t layerId, double timeMs) = 0;

    virtual int64_t hitTest(float x, float y, double timeMs) = 0;

    virtual bool still(double timeMs, int width, int height, std::vector<uint8_t>* rgba) = 0;

    virtual bool previewStill(double timeMs, int width, int height, bool accurateBlur, std::vector<uint8_t>* rgba) = 0;

    virtual bool shapeIcon(const std::string& xml, int size, uint32_t color, std::vector<uint8_t>* rgba) = 0;

    virtual bool layerOutline(int64_t layerId, double timeMs, std::string* svg) = 0;
};

}
