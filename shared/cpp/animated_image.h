#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <list>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "include/core/SkData.h"
#include "include/core/SkImage.h"

class SkCodec;

namespace am {

int AnimatedFrameIndexAtTime(const std::vector<int64_t>& startsMs, int64_t totalDurationMs, double localTimeMs);

class AnimatedImageCache {
public:
    static constexpr size_t kDefaultMaxDecodedBytes = 64u << 20;

    explicit AnimatedImageCache(size_t maxDecodedBytes = kDefaultMaxDecodedBytes)
        : fMaxDecodedBytes(maxDecodedBytes) {}

    bool install(const std::string& uri, const sk_sp<SkData>& data, int maxSide, bool raw,
                 sk_sp<SkImage>* outFrame0, bool* outIsAnimated);

    sk_sp<SkImage> frameAt(const std::string& uri, double localTimeMs,
                           const std::function<sk_sp<SkImage>(const sk_sp<SkImage>&)>& upload);

    bool contains(const std::string& uri) const;
    void erase(const std::string& uri);
    void trim();
    void dropGpu();
    void clear();
    size_t cacheBytes() const { return fTotalBytes; }

private:
    struct FrameMeta {
        int requiredFrame = -1;
        int durationMs = 100;
    };

    struct Entry {
        sk_sp<SkData> encoded;
        std::unique_ptr<SkCodec> codec;
        int nativeWidth = 0;
        int nativeHeight = 0;
        int outWidth = 0;
        int outHeight = 0;
        bool raw = false;
        std::vector<FrameMeta> frames;
        std::vector<int64_t> startsMs;
        int64_t totalDurationMs = 0;
        std::vector<uint8_t> nativeBuffer;
        int nativeBufferIndex = -1;
    };

    struct FrameKey {
        std::string uri;
        int index = 0;
        bool operator==(const FrameKey& other) const = default;
    };

    struct FrameKeyHash {
        size_t operator()(const FrameKey& k) const {
            const size_t h1 = std::hash<std::string>{}(k.uri);
            const size_t h2 = std::hash<int>{}(k.index);
            return h1 ^ (h2 + 0x9e3779b97f4a7c15ull + (h1 << 6) + (h1 >> 2));
        }
    };

    struct CachedFrame {
        sk_sp<SkImage> raster;
        sk_sp<SkImage> gpu;
        size_t bytes = 0;
        std::list<FrameKey>::iterator lruIt;
    };

    sk_sp<SkImage> getOrDecodeFrame(Entry& entry, const std::string& uri, int targetIndex,
                                    const std::function<sk_sp<SkImage>(const sk_sp<SkImage>&)>& upload);
    bool decodeIntoNativeBuffer(Entry& entry, const std::string& uri, int targetIndex);
    void storeFrame(const FrameKey& key, sk_sp<SkImage> raster, size_t bytes);
    void evictIfNeeded(size_t incomingBytes);

    size_t fMaxDecodedBytes;
    size_t fTotalBytes = 0;
    std::unordered_map<std::string, std::shared_ptr<Entry>> fEntries;
    std::list<FrameKey> fLru;
    std::unordered_map<FrameKey, CachedFrame, FrameKeyHash> fFrames;
};

}
