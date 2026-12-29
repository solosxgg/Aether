#include <jni.h>
#include <cstdint>
#include <new>
#include <vector>
#include "head_tracker.h"

namespace {

am::headtrack::HeadDetector* detectorOf(jlong handle) {
    return reinterpret_cast<am::headtrack::HeadDetector*>(static_cast<intptr_t>(handle));
}

am::headtrack::HeadTrackerSession* sessionOf(jlong handle) {
    return reinterpret_cast<am::headtrack::HeadTrackerSession*>(static_cast<intptr_t>(handle));
}

am::headtrack::TrackSource sourceOf(jint code) {
    switch (code) {
        case 1: return am::headtrack::TrackSource::FaceLocked;
        case 2: return am::headtrack::TrackSource::FlowBridge;
        case 3: return am::headtrack::TrackSource::Coasting;
        default: return am::headtrack::TrackSource::Lost;
    }
}

}  // namespace

extern "C" JNIEXPORT jlong JNICALL
Java_app_absentmotion_media_HeadTrackerEngine_nativeHeadDetectorInit(
    JNIEnv* env, jclass, jbyteArray modelBytes) {
    if (!modelBytes) return 0;
    const jsize len = env->GetArrayLength(modelBytes);
    if (len < 16) return 0;
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(len));
    env->GetByteArrayRegion(modelBytes, 0, len, reinterpret_cast<jbyte*>(bytes.data()));
    if (env->ExceptionCheck()) return 0;

    auto* det = new (std::nothrow) am::headtrack::HeadDetector();
    if (!det) return 0;
    if (!det->loadOnnx(bytes.data(), bytes.size())) {
        delete det;
        return 0;
    }
    return reinterpret_cast<jlong>(det);
}

extern "C" JNIEXPORT jlong JNICALL
Java_app_absentmotion_media_HeadTrackerEngine_nativeHeadDetectorInitNcnn(
    JNIEnv* env, jclass, jbyteArray paramBytes, jbyteArray binBytes) {
    if (!paramBytes || !binBytes) return 0;
    const jsize pLen = env->GetArrayLength(paramBytes);
    const jsize bLen = env->GetArrayLength(binBytes);
    if (pLen <= 0 || bLen <= 0) return 0;
    std::vector<std::uint8_t> param(static_cast<std::size_t>(pLen));
    std::vector<std::uint8_t> bin(static_cast<std::size_t>(bLen));
    env->GetByteArrayRegion(paramBytes, 0, pLen, reinterpret_cast<jbyte*>(param.data()));
    if (env->ExceptionCheck()) return 0;
    env->GetByteArrayRegion(binBytes, 0, bLen, reinterpret_cast<jbyte*>(bin.data()));
    if (env->ExceptionCheck()) return 0;

    auto* det = new (std::nothrow) am::headtrack::HeadDetector();
    if (!det) return 0;
    if (!det->loadNcnn(param.data(), param.size(), bin.data(), bin.size())) {
        delete det;
        return 0;
    }
    return reinterpret_cast<jlong>(det);
}

extern "C" JNIEXPORT void JNICALL
Java_app_absentmotion_media_HeadTrackerEngine_nativeHeadDetectorRelease(
    JNIEnv*, jclass, jlong detectorHandle) {
    delete detectorOf(detectorHandle);
}

extern "C" JNIEXPORT jfloatArray JNICALL
Java_app_absentmotion_media_HeadTrackerEngine_nativeHeadDetectFrame(
    JNIEnv* env, jclass, jlong detectorHandle, jbyteArray rgb,
    jint width, jint height, jint turnDeg, jfloat threshold) {
    am::headtrack::HeadDetector* det = detectorOf(detectorHandle);
    if (!det || !det->ready() || !rgb || width < 4 || height < 4) {
        return env->NewFloatArray(0);
    }
    const jsize rgbLen = env->GetArrayLength(rgb);
    if (rgbLen < static_cast<jlong>(width) * height * 3) {
        return env->NewFloatArray(0);
    }
    jbyte* pixels = env->GetByteArrayElements(rgb, nullptr);
    if (!pixels) return env->NewFloatArray(0);

    std::vector<am::headtrack::FaceDetection> faces = det->detectRgb(
        reinterpret_cast<const std::uint8_t*>(pixels), width, height, turnDeg, threshold);
    env->ReleaseByteArrayElements(rgb, pixels, JNI_ABORT);

    constexpr int kStride = 19;
    std::vector<jfloat> flat(faces.size() * kStride);
    for (std::size_t i = 0; i < faces.size(); ++i) {
        const auto& f = faces[i];
        jfloat* dst = flat.data() + i * kStride;
        dst[0] = f.x;
        dst[1] = f.y;
        dst[2] = f.w;
        dst[3] = f.h;
        dst[4] = f.headCenter.x;
        dst[5] = f.headCenter.y;
        dst[6] = f.headSize;
        dst[7] = f.rollDeg;
        dst[8] = f.confidence;
        for (int k = 0; k < 5; ++k) {
            dst[9 + 2 * k] = f.landmarks[k].x;
            dst[9 + 2 * k + 1] = f.landmarks[k].y;
        }
    }
    jfloatArray out = env->NewFloatArray(static_cast<jsize>(flat.size()));
    if (out && !flat.empty()) {
        env->SetFloatArrayRegion(out, 0, static_cast<jsize>(flat.size()), flat.data());
    }
    return out;
}

extern "C" JNIEXPORT jlong JNICALL
Java_app_absentmotion_media_HeadTrackerEngine_nativeHeadTrackStart(
    JNIEnv* env, jclass,
    jfloat targetX, jfloat targetY, jfloat targetW, jfloat targetH,
    jfloat headX, jfloat headY, jfloat headSize, jfloat rollDeg, jboolean hasLandmarks,
    jbyteArray luma, jint width, jint height, jfloat smoothness) {
    am::headtrack::HeadTrackerConfig cfg;
    cfg.smoothness = smoothness;
    auto* sess = new (std::nothrow) am::headtrack::HeadTrackerSession(cfg);
    if (!sess) return 0;

    am::headtrack::FaceDetection target;
    target.x = targetX;
    target.y = targetY;
    target.w = targetW;
    target.h = targetH;
    target.headCenter = {headX, headY};
    target.headSize = headSize;
    target.rollDeg = rollDeg;
    target.confidence = 1.0f;
    target.hasLandmarks = (hasLandmarks == JNI_TRUE);

    const std::uint8_t* lumaPtr = nullptr;
    jbyte* lockedLuma = nullptr;
    if (luma && width >= 8 && height >= 8 &&
        env->GetArrayLength(luma) >= static_cast<jlong>(width) * height) {
        lockedLuma = env->GetByteArrayElements(luma, nullptr);
        lumaPtr = reinterpret_cast<const std::uint8_t*>(lockedLuma);
    }
    sess->start(target, lumaPtr, width, height);
    if (lockedLuma) env->ReleaseByteArrayElements(luma, lockedLuma, JNI_ABORT);
    return reinterpret_cast<jlong>(sess);
}

extern "C" JNIEXPORT jfloatArray JNICALL
Java_app_absentmotion_media_HeadTrackerEngine_nativeHeadTrackStep(
    JNIEnv* env, jclass,
    jlong sessionHandle, jlong detectorHandle,
    jint frameIndex, jlong ptsUs,
    jbyteArray luma, jbyteArray rgb,
    jint width, jint height, jint turnDeg,
    jfloatArray externalDetections) {
    am::headtrack::HeadTrackerSession* sess = sessionOf(sessionHandle);
    if (!sess || !luma || width < 8 || height < 8 ||
        env->GetArrayLength(luma) < static_cast<jlong>(width) * height) {
        return nullptr;
    }

    std::vector<am::headtrack::FaceDetection> ext;
    const std::vector<am::headtrack::FaceDetection>* extPtr = nullptr;
    if (externalDetections) {
        const jsize len = env->GetArrayLength(externalDetections);
        constexpr int kExtStride = 9;
        if (len >= 0 && len % kExtStride == 0) {
            std::vector<jfloat> buf(static_cast<std::size_t>(len));
            if (len > 0) env->GetFloatArrayRegion(externalDetections, 0, len, buf.data());
            const int count = len / kExtStride;
            ext.resize(static_cast<std::size_t>(count));
            for (int i = 0; i < count; ++i) {
                const jfloat* p = buf.data() + static_cast<std::size_t>(i) * kExtStride;
                ext[static_cast<std::size_t>(i)].x = p[0];
                ext[static_cast<std::size_t>(i)].y = p[1];
                ext[static_cast<std::size_t>(i)].w = p[2];
                ext[static_cast<std::size_t>(i)].h = p[3];
                ext[static_cast<std::size_t>(i)].headCenter = {p[4], p[5]};
                ext[static_cast<std::size_t>(i)].headSize = p[6];
                ext[static_cast<std::size_t>(i)].rollDeg = p[7];
                ext[static_cast<std::size_t>(i)].confidence = p[8];
                ext[static_cast<std::size_t>(i)].hasLandmarks = true;
            }
            extPtr = &ext;
        }
    }

    jbyte* lumaPtr = env->GetByteArrayElements(luma, nullptr);
    if (!lumaPtr) return nullptr;

    jbyte* rgbPtr = nullptr;
    if (rgb && env->GetArrayLength(rgb) >= static_cast<jlong>(width) * height * 3) {
        rgbPtr = env->GetByteArrayElements(rgb, nullptr);
    }

    const am::headtrack::HeadDetector* det = detectorOf(detectorHandle);
    const am::headtrack::HeadTrackSample sample = sess->step(
        frameIndex, ptsUs,
        reinterpret_cast<const std::uint8_t*>(lumaPtr),
        reinterpret_cast<const std::uint8_t*>(rgbPtr),
        width, height, turnDeg, det, extPtr);

    env->ReleaseByteArrayElements(luma, lumaPtr, JNI_ABORT);
    if (rgbPtr) env->ReleaseByteArrayElements(rgb, rgbPtr, JNI_ABORT);

    const jfloat result[10] = {
        sample.headCenter.x,
        sample.headCenter.y,
        sample.headSize,
        sample.rollDeg,
        sample.confidence,
        static_cast<jfloat>(static_cast<int>(sample.source)),
        sample.box.x,
        sample.box.y,
        sample.box.w,
        sample.box.h,
    };
    jfloatArray out = env->NewFloatArray(10);
    if (out) env->SetFloatArrayRegion(out, 0, 10, result);
    return out;
}

extern "C" JNIEXPORT jfloatArray JNICALL
Java_app_absentmotion_media_HeadTrackerEngine_nativeHeadSmoothSamples(
    JNIEnv* env, jclass,
    jintArray frameIndices, jlongArray ptsUs, jfloatArray samplesFlat, jintArray sources,
    jfloat smoothness, jfloat fps) {
    if (!frameIndices || !ptsUs || !samplesFlat || !sources) return env->NewFloatArray(0);
    const jsize count = env->GetArrayLength(frameIndices);
    if (count <= 0 || env->GetArrayLength(ptsUs) != count ||
        env->GetArrayLength(samplesFlat) != count * 5 ||
        env->GetArrayLength(sources) != count) {
        return env->NewFloatArray(0);
    }
    std::vector<jint> fIdx(static_cast<std::size_t>(count));
    std::vector<jlong> pts(static_cast<std::size_t>(count));
    std::vector<jfloat> raw(static_cast<std::size_t>(count) * 5);
    std::vector<jint> src(static_cast<std::size_t>(count));
    env->GetIntArrayRegion(frameIndices, 0, count, fIdx.data());
    env->GetLongArrayRegion(ptsUs, 0, count, pts.data());
    env->GetFloatArrayRegion(samplesFlat, 0, count * 5, raw.data());
    env->GetIntArrayRegion(sources, 0, count, src.data());

    std::vector<am::headtrack::HeadTrackSample> samples(static_cast<std::size_t>(count));
    for (jsize i = 0; i < count; ++i) {
        auto& s = samples[static_cast<std::size_t>(i)];
        const jfloat* p = raw.data() + static_cast<std::size_t>(i) * 5;
        s.frameIndex = fIdx[static_cast<std::size_t>(i)];
        s.ptsUs = pts[static_cast<std::size_t>(i)];
        s.headCenter = {p[0], p[1]};
        s.headSize = p[2];
        s.rollDeg = p[3];
        s.confidence = p[4];
        s.source = sourceOf(src[static_cast<std::size_t>(i)]);
    }

    const auto smoothed = am::headtrack::smoothHeadSamples(samples, smoothness, fps);
    std::vector<jfloat> outFlat(smoothed.size() * 4);
    for (std::size_t i = 0; i < smoothed.size(); ++i) {
        outFlat[4 * i] = smoothed[i].headCenter.x;
        outFlat[4 * i + 1] = smoothed[i].headCenter.y;
        outFlat[4 * i + 2] = smoothed[i].headSize;
        outFlat[4 * i + 3] = smoothed[i].rollDeg;
    }
    jfloatArray out = env->NewFloatArray(static_cast<jsize>(outFlat.size()));
    if (out && !outFlat.empty()) {
        env->SetFloatArrayRegion(out, 0, static_cast<jsize>(outFlat.size()), outFlat.data());
    }
    return out;
}

extern "C" JNIEXPORT jfloatArray JNICALL
Java_app_absentmotion_media_HeadTrackerEngine_nativeHeadSolveLock(
    JNIEnv* env, jclass,
    jintArray frameIndices, jlongArray ptsUs, jfloatArray samplesFlat, jintArray sources,
    jfloat anchorX, jfloat anchorY, jfloat smoothness,
    jboolean lockPos, jboolean lockScale, jboolean lockRot, jboolean autoZoom,
    jfloat videoFitW, jfloat videoFitH, jfloat compW, jfloat compH,
    jfloat baseLocX, jfloat baseLocY, jfloat basePivotX, jfloat basePivotY,
    jfloat baseScaleX, jfloat baseScaleY, jfloat baseRotDeg, jfloat fps) {
    if (!frameIndices || !ptsUs || !samplesFlat || !sources) return env->NewFloatArray(0);
    const jsize count = env->GetArrayLength(frameIndices);
    if (count <= 0 || env->GetArrayLength(ptsUs) != count ||
        env->GetArrayLength(samplesFlat) != count * 5 ||
        env->GetArrayLength(sources) != count) {
        return env->NewFloatArray(0);
    }
    std::vector<jint> fIdx(static_cast<std::size_t>(count));
    std::vector<jlong> pts(static_cast<std::size_t>(count));
    std::vector<jfloat> raw(static_cast<std::size_t>(count) * 5);
    std::vector<jint> src(static_cast<std::size_t>(count));
    env->GetIntArrayRegion(frameIndices, 0, count, fIdx.data());
    env->GetLongArrayRegion(ptsUs, 0, count, pts.data());
    env->GetFloatArrayRegion(samplesFlat, 0, count * 5, raw.data());
    env->GetIntArrayRegion(sources, 0, count, src.data());

    std::vector<am::headtrack::HeadTrackSample> samples(static_cast<std::size_t>(count));
    for (jsize i = 0; i < count; ++i) {
        auto& s = samples[static_cast<std::size_t>(i)];
        const jfloat* p = raw.data() + static_cast<std::size_t>(i) * 5;
        s.frameIndex = fIdx[static_cast<std::size_t>(i)];
        s.ptsUs = pts[static_cast<std::size_t>(i)];
        s.headCenter = {p[0], p[1]};
        s.headSize = p[2];
        s.rollDeg = p[3];
        s.confidence = p[4];
        s.source = sourceOf(src[static_cast<std::size_t>(i)]);
    }

    am::headtrack::HeadLockOptions opt;
    opt.anchorX = anchorX;
    opt.anchorY = anchorY;
    opt.smoothness = smoothness;
    opt.lockPosition = (lockPos == JNI_TRUE);
    opt.lockScale = (lockScale == JNI_TRUE);
    opt.lockRotation = (lockRot == JNI_TRUE);
    opt.autoZoom = (autoZoom == JNI_TRUE);
    opt.videoFitWidth = videoFitW;
    opt.videoFitHeight = videoFitH;
    opt.compWidth = compW;
    opt.compHeight = compH;
    opt.baseLocX = baseLocX;
    opt.baseLocY = baseLocY;
    opt.basePivotX = basePivotX;
    opt.basePivotY = basePivotY;
    opt.baseScaleX = baseScaleX;
    opt.baseScaleY = baseScaleY;
    opt.baseRotationDeg = baseRotDeg;
    opt.fps = fps;

    const auto keys = am::headtrack::solveHeadLock(samples, opt);
    std::vector<jfloat> outFlat(keys.size() * 5);
    for (std::size_t i = 0; i < keys.size(); ++i) {
        outFlat[5 * i] = keys[i].posX;
        outFlat[5 * i + 1] = keys[i].posY;
        outFlat[5 * i + 2] = keys[i].scaleX;
        outFlat[5 * i + 3] = keys[i].scaleY;
        outFlat[5 * i + 4] = keys[i].rotationDeg;
    }
    jfloatArray out = env->NewFloatArray(static_cast<jsize>(outFlat.size()));
    if (out && !outFlat.empty()) {
        env->SetFloatArrayRegion(out, 0, static_cast<jsize>(outFlat.size()), outFlat.data());
    }
    return out;
}

extern "C" JNIEXPORT void JNICALL
Java_app_absentmotion_media_HeadTrackerEngine_nativeHeadTrackDestroy(
    JNIEnv*, jclass, jlong sessionHandle) {
    delete sessionOf(sessionHandle);
}
