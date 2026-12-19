#include "animated_image.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "include/codec/SkCodec.h"
#include "include/codec/SkCodecAnimation.h"
#include "include/codec/SkEncodedImageFormat.h"
#include "include/core/SkColorSpace.h"
#include "include/core/SkImageInfo.h"
#include "include/core/SkPixmap.h"
#include "include/core/SkSamplingOptions.h"

namespace am {

namespace {

constexpr int kDefaultAnimatedMaxSide = 1024;
constexpr size_t kMaxFrameBytes = 16u << 20;

int SanitizeFrameDurationMs(int rawDurationMs, bool isGif) {
    if (isGif) {
        return rawDurationMs <= 10 ? 100 : rawDurationMs;
    }
    return rawDurationMs <= 0 ? 100 : rawDurationMs;
}

std::pair<int, int> FitDimensions(int nativeW, int nativeH, int maxSide) {
    const int cap = maxSide > 0 ? std::min(maxSide, kDefaultAnimatedMaxSide) : kDefaultAnimatedMaxSide;
    const int longest = std::max(nativeW, nativeH);
    if (longest <= cap || cap <= 0) {
        return {nativeW, nativeH};
    }
    const double scale = static_cast<double>(cap) / static_cast<double>(longest);
    const int w = std::max(1, static_cast<int>(std::lround(static_cast<double>(nativeW) * scale)));
    const int h = std::max(1, static_cast<int>(std::lround(static_cast<double>(nativeH) * scale)));
    return {w, h};
}

sk_sp<SkImage> ImageFromNativeBuffer(const std::vector<uint8_t>& buffer, int nativeW, int nativeH,
                                     int outW, int outH, bool raw) {
    if (nativeW <= 0 || nativeH <= 0 || outW <= 0 || outH <= 0) return nullptr;
    const size_t nativeRow = static_cast<size_t>(nativeW) * 4u;
    if (buffer.size() < nativeRow * static_cast<size_t>(nativeH)) return nullptr;
    const sk_sp<SkColorSpace> cs = raw ? nullptr : SkColorSpace::MakeSRGB();
    const SkImageInfo nativeInfo = SkImageInfo::Make(nativeW, nativeH, kRGBA_8888_SkColorType, kPremul_SkAlphaType, cs);
    const SkPixmap src(nativeInfo, buffer.data(), nativeRow);
    if (outW == nativeW && outH == nativeH) {
        return SkImages::RasterFromPixmapCopy(src);
    }
    const size_t outRow = static_cast<size_t>(outW) * 4u;
    const size_t outBytes = outRow * static_cast<size_t>(outH);
    sk_sp<SkData> outData = SkData::MakeUninitialized(outBytes);
    if (!outData) return nullptr;
    const SkImageInfo outInfo = SkImageInfo::Make(outW, outH, kRGBA_8888_SkColorType, kPremul_SkAlphaType, cs);
    const SkPixmap dst(outInfo, outData->writable_data(), outRow);
    if (!src.scalePixels(dst, SkSamplingOptions(SkFilterMode::kLinear))) {
        return nullptr;
    }
    return SkImages::RasterFromData(outInfo, std::move(outData), outRow);
}

bool CopyRasterImageToNativeBuffer(const SkImage& image, int nativeW, int nativeH, std::vector<uint8_t>& out) {
    SkPixmap pm;
    if (!image.peekPixels(&pm)) return false;
    if (pm.width() != nativeW || pm.height() != nativeH || pm.info().colorType() != kRGBA_8888_SkColorType) {
        return false;
    }
    const size_t rowBytes = static_cast<size_t>(nativeW) * 4u;
    const size_t total = rowBytes * static_cast<size_t>(nativeH);
    out.resize(total);
    for (int y = 0; y < nativeH; ++y) {
        std::memcpy(out.data() + static_cast<size_t>(y) * rowBytes,
                    static_cast<const uint8_t*>(pm.addr()) + static_cast<size_t>(y) * pm.rowBytes(),
                    rowBytes);
    }
    return true;
}

}

int AnimatedFrameIndexAtTime(const std::vector<int64_t>& startsMs, int64_t totalDurationMs, double localTimeMs) {
    if (startsMs.empty() || totalDurationMs <= 0 || !std::isfinite(localTimeMs)) {
        return 0;
    }
    double wrapped = std::fmod(localTimeMs, static_cast<double>(totalDurationMs));
    if (wrapped < 0.0) {
        wrapped += static_cast<double>(totalDurationMs);
    }
    const int64_t t = static_cast<int64_t>(wrapped);
    const auto it = std::upper_bound(startsMs.begin(), startsMs.end(), t);
    if (it == startsMs.begin()) {
        return 0;
    }
    const ptrdiff_t idx = std::distance(startsMs.begin(), it) - 1;
    return static_cast<int>(std::clamp<ptrdiff_t>(idx, 0, static_cast<ptrdiff_t>(startsMs.size()) - 1));
}

bool AnimatedImageCache::install(const std::string& uri, const sk_sp<SkData>& data, int maxSide, bool raw,
                                 sk_sp<SkImage>* outFrame0, bool* outIsAnimated) {
    if (outFrame0) *outFrame0 = nullptr;
    if (outIsAnimated) *outIsAnimated = false;
    if (!data || data->size() == 0) return false;

    std::unique_ptr<SkCodec> codec = SkCodec::MakeFromData(data);
    if (!codec) return false;

    const SkImageInfo info = codec->getInfo();
    const int nativeW = info.width();
    const int nativeH = info.height();
    if (nativeW <= 0 || nativeH <= 0 || nativeW > 8192 || nativeH > 8192) return false;

    const size_t nativePixelsBytes = static_cast<size_t>(nativeW) * static_cast<size_t>(nativeH) * 4u;
    if (nativePixelsBytes == 0 || nativePixelsBytes > kMaxFrameBytes * 4u) return false;

    const int frameCount = codec->getFrameCount();
    const auto [outW, outH] = FitDimensions(nativeW, nativeH, frameCount > 1 ? maxSide : (maxSide > 0 ? maxSide : 4096));

    if (frameCount <= 1) {
        std::vector<uint8_t> buf(nativePixelsBytes, 0);
        const sk_sp<SkColorSpace> cs = raw ? nullptr : SkColorSpace::MakeSRGB();
        const SkImageInfo dstInfo = SkImageInfo::Make(nativeW, nativeH, kRGBA_8888_SkColorType, kPremul_SkAlphaType, cs);
        SkCodec::Options opts;
        opts.fZeroInitialized = SkCodec::kYes_ZeroInitialized;
        const SkCodec::Result res = codec->getPixels(dstInfo, buf.data(), static_cast<size_t>(nativeW) * 4u, &opts);
        if (res != SkCodec::kSuccess && res != SkCodec::kIncompleteInput) return false;
        sk_sp<SkImage> img = ImageFromNativeBuffer(buf, nativeW, nativeH, outW, outH, raw);
        if (!img) return false;
        erase(uri);
        if (outFrame0) *outFrame0 = std::move(img);
        return true;
    }

    const std::vector<SkCodec::FrameInfo> codecFrames = codec->getFrameInfo();
    if (codecFrames.empty()) return false;

    const bool isGif = codec->getEncodedFormat() == SkEncodedImageFormat::kGIF;
    auto entry = std::make_shared<Entry>();
    entry->encoded = data;
    entry->codec = std::move(codec);
    entry->nativeWidth = nativeW;
    entry->nativeHeight = nativeH;
    entry->outWidth = outW;
    entry->outHeight = outH;
    entry->raw = raw;
    entry->frames.reserve(codecFrames.size());
    entry->startsMs.reserve(codecFrames.size());

    int64_t accumMs = 0;
    for (size_t i = 0; i < codecFrames.size(); ++i) {
        const SkCodec::FrameInfo& fi = codecFrames[i];
        int req = fi.fRequiredFrame;
        if (req < 0 || req >= static_cast<int>(i)) {
            req = SkCodec::kNoFrame;
        }
        const int dur = SanitizeFrameDurationMs(fi.fDuration, isGif);
        entry->frames.push_back({req, dur});
        entry->startsMs.push_back(accumMs);
        accumMs += dur;
    }
    entry->totalDurationMs = std::max<int64_t>(1, accumMs);

    erase(uri);
    fEntries[uri] = entry;

    sk_sp<SkImage> frame0 = getOrDecodeFrame(*entry, uri, 0, {});
    if (!frame0) {
        erase(uri);
        return false;
    }
    if (outFrame0) *outFrame0 = std::move(frame0);
    if (outIsAnimated) *outIsAnimated = true;
    return true;
}

sk_sp<SkImage> AnimatedImageCache::frameAt(const std::string& uri, double localTimeMs,
                                           const std::function<sk_sp<SkImage>(const sk_sp<SkImage>&)>& upload) {
    auto found = fEntries.find(uri);
    if (found == fEntries.end() || !found->second) return nullptr;
    Entry& entry = *found->second;
    const int idx = AnimatedFrameIndexAtTime(entry.startsMs, entry.totalDurationMs, localTimeMs);
    return getOrDecodeFrame(entry, uri, idx, upload);
}

sk_sp<SkImage> AnimatedImageCache::getOrDecodeFrame(Entry& entry, const std::string& uri, int targetIndex,
                                                    const std::function<sk_sp<SkImage>(const sk_sp<SkImage>&)>& upload) {
    if (targetIndex < 0 || targetIndex >= static_cast<int>(entry.frames.size())) return nullptr;
    const FrameKey key{uri, targetIndex};
    auto hit = fFrames.find(key);
    if (hit != fFrames.end() && hit->second.raster) {
        fLru.splice(fLru.begin(), fLru, hit->second.lruIt);
        if (upload) {
            if (!hit->second.gpu) {
                hit->second.gpu = upload(hit->second.raster);
            }
            if (hit->second.gpu) return hit->second.gpu;
        }
        return hit->second.raster;
    }

    if (!decodeIntoNativeBuffer(entry, uri, targetIndex)) {
        return nullptr;
    }
    sk_sp<SkImage> raster = ImageFromNativeBuffer(entry.nativeBuffer, entry.nativeWidth, entry.nativeHeight,
                                                  entry.outWidth, entry.outHeight, entry.raw);
    if (!raster) return nullptr;

    const size_t bytes = static_cast<size_t>(entry.outWidth) * static_cast<size_t>(entry.outHeight) * 4u;
    storeFrame(key, raster, bytes);
    if (upload) {
        auto it = fFrames.find(key);
        if (it != fFrames.end()) {
            it->second.gpu = upload(raster);
            if (it->second.gpu) return it->second.gpu;
        } else if (sk_sp<SkImage> uploaded = upload(raster)) {
            return uploaded;
        }
    }
    return raster;
}

bool AnimatedImageCache::decodeIntoNativeBuffer(Entry& entry, const std::string& uri, int targetIndex) {
    const int frameCount = static_cast<int>(entry.frames.size());
    if (targetIndex < 0 || targetIndex >= frameCount) return false;
    if (!entry.codec && entry.encoded) {
        entry.codec = SkCodec::MakeFromData(entry.encoded);
    }
    if (!entry.codec) return false;

    if (entry.nativeBufferIndex == targetIndex && !entry.nativeBuffer.empty()) {
        return true;
    }

    const size_t nativeRow = static_cast<size_t>(entry.nativeWidth) * 4u;
    const size_t nativeTotal = nativeRow * static_cast<size_t>(entry.nativeHeight);

    std::vector<int> chain;
    int cur = targetIndex;
    while (cur >= 0 && cur < frameCount && static_cast<int>(chain.size()) <= frameCount) {
        if (cur == entry.nativeBufferIndex && entry.nativeBuffer.size() == nativeTotal) {
            break;
        }
        if (entry.outWidth == entry.nativeWidth && entry.outHeight == entry.nativeHeight) {
            auto hit = fFrames.find({uri, cur});
            if (hit != fFrames.end() && hit->second.raster &&
                CopyRasterImageToNativeBuffer(*hit->second.raster, entry.nativeWidth, entry.nativeHeight, entry.nativeBuffer)) {
                entry.nativeBufferIndex = cur;
                break;
            }
        }
        chain.push_back(cur);
        cur = entry.frames[static_cast<size_t>(cur)].requiredFrame;
    }

    if (chain.empty()) {
        return entry.nativeBufferIndex == targetIndex && entry.nativeBuffer.size() == nativeTotal;
    }

    const sk_sp<SkColorSpace> cs = entry.raw ? nullptr : SkColorSpace::MakeSRGB();
    const SkImageInfo nativeInfo = SkImageInfo::Make(entry.nativeWidth, entry.nativeHeight, kRGBA_8888_SkColorType, kPremul_SkAlphaType, cs);
    if (entry.nativeBuffer.size() != nativeTotal) {
        entry.nativeBuffer.resize(nativeTotal);
        entry.nativeBufferIndex = -1;
    }

    for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
        const int idx = *it;
        int prior = entry.frames[static_cast<size_t>(idx)].requiredFrame;
        if (prior == SkCodec::kNoFrame || prior != entry.nativeBufferIndex) {
            std::memset(entry.nativeBuffer.data(), 0, nativeTotal);
            prior = SkCodec::kNoFrame;
        }
        SkCodec::Options opts;
        opts.fFrameIndex = idx;
        opts.fPriorFrame = prior;
        opts.fZeroInitialized = prior == SkCodec::kNoFrame ? SkCodec::kYes_ZeroInitialized : SkCodec::kNo_ZeroInitialized;
        SkCodec::Result res = entry.codec->getPixels(nativeInfo, entry.nativeBuffer.data(), nativeRow, &opts);
        if (res != SkCodec::kSuccess && res != SkCodec::kIncompleteInput && prior != SkCodec::kNoFrame) {
            std::memset(entry.nativeBuffer.data(), 0, nativeTotal);
            opts.fPriorFrame = SkCodec::kNoFrame;
            opts.fZeroInitialized = SkCodec::kYes_ZeroInitialized;
            res = entry.codec->getPixels(nativeInfo, entry.nativeBuffer.data(), nativeRow, &opts);
        }
        if (res != SkCodec::kSuccess && res != SkCodec::kIncompleteInput) {
            entry.nativeBufferIndex = -1;
            return false;
        }
        entry.nativeBufferIndex = idx;
    }
    return true;
}

void AnimatedImageCache::storeFrame(const FrameKey& key, sk_sp<SkImage> raster, size_t bytes) {
    if (!raster || bytes > kMaxFrameBytes) return;
    evictIfNeeded(bytes);
    auto existing = fFrames.find(key);
    if (existing != fFrames.end()) {
        fTotalBytes -= std::min(fTotalBytes, existing->second.bytes);
        fLru.erase(existing->second.lruIt);
        fFrames.erase(existing);
    }
    fLru.push_front(key);
    CachedFrame frame;
    frame.raster = std::move(raster);
    frame.bytes = bytes;
    frame.lruIt = fLru.begin();
    fFrames.emplace(key, std::move(frame));
    fTotalBytes += bytes;
}

void AnimatedImageCache::evictIfNeeded(size_t incomingBytes) {
    while (!fLru.empty() && fTotalBytes + incomingBytes > fMaxDecodedBytes) {
        const FrameKey victim = fLru.back();
        fLru.pop_back();
        auto it = fFrames.find(victim);
        if (it != fFrames.end()) {
            fTotalBytes -= std::min(fTotalBytes, it->second.bytes);
            fFrames.erase(it);
        }
    }
}

bool AnimatedImageCache::contains(const std::string& uri) const {
    return fEntries.find(uri) != fEntries.end();
}

void AnimatedImageCache::erase(const std::string& uri) {
    fEntries.erase(uri);
    for (auto it = fLru.begin(); it != fLru.end();) {
        if (it->uri == uri) {
            auto f = fFrames.find(*it);
            if (f != fFrames.end()) {
                fTotalBytes -= std::min(fTotalBytes, f->second.bytes);
                fFrames.erase(f);
            }
            it = fLru.erase(it);
        } else {
            ++it;
        }
    }
}

void AnimatedImageCache::trim() {
    fFrames.clear();
    fLru.clear();
    fTotalBytes = 0;
    for (auto& [uri, entry] : fEntries) {
        if (!entry) continue;
        std::vector<uint8_t>().swap(entry->nativeBuffer);
        entry->nativeBufferIndex = -1;
        entry->codec.reset();
    }
}

void AnimatedImageCache::dropGpu() {
    for (auto& [key, frame] : fFrames) {
        frame.gpu.reset();
    }
}

void AnimatedImageCache::clear() {
    fFrames.clear();
    fLru.clear();
    fTotalBytes = 0;
    fEntries.clear();
}

}
