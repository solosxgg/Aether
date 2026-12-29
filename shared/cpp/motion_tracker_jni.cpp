#include <jni.h>

#include <algorithm>
#include <cstdint>
#include <new>
#include <vector>

#include "motion_tracker.h"

namespace {

am::track::MotionTrackerSession* sessionOf(jlong handle) noexcept {
    return reinterpret_cast<am::track::MotionTrackerSession*>(static_cast<std::intptr_t>(handle));
}

} // namespace

extern "C" JNIEXPORT jlong JNICALL
Java_app_absentmotion_media_MotionTrackerEngine_nativeTrackerCreate(
    JNIEnv*,
    jclass,
    jint width,
    jint height,
    jint mode,
    jfloat ax,
    jfloat ay,
    jfloat aBoxW,
    jfloat aBoxH,
    jfloat aSearchW,
    jfloat aSearchH,
    jfloat bx,
    jfloat by,
    jfloat bBoxW,
    jfloat bBoxH,
    jfloat bSearchW,
    jfloat bSearchH) {
    if (width < 16 || height < 16 || width > 16384 || height > 16384) {
        return 0;
    }
    const auto trackerMode = (mode == 2) ? am::track::TrackerMode::TwoPoint : am::track::TrackerMode::OnePoint;
    const am::track::TrackerPointConfig ptA{ax, ay, aBoxW, aBoxH, aSearchW, aSearchH};
    const am::track::TrackerPointConfig ptB{bx, by, bBoxW, bBoxH, bSearchW, bSearchH};

    auto* session = new (std::nothrow) am::track::MotionTrackerSession(width, height, trackerMode, ptA, ptB);
    if (!session || !session->isValid()) {
        delete session;
        return 0;
    }
    return static_cast<jlong>(reinterpret_cast<std::intptr_t>(session));
}

extern "C" JNIEXPORT void JNICALL
Java_app_absentmotion_media_MotionTrackerEngine_nativeTrackerSetReferenceFrame(
    JNIEnv* env,
    jclass,
    jlong handle,
    jbyteArray lumaBytes,
    jint stride) {
    auto* session = sessionOf(handle);
    if (!session || !lumaBytes) return;
    const jsize len = env->GetArrayLength(lumaBytes);
    const int needed = stride * session->sourceHeight();
    if (stride < session->sourceWidth() || len < needed) return;

    jbyte* pixels = env->GetByteArrayElements(lumaBytes, nullptr);
    if (!pixels) return;
    session->setReferenceFrame(reinterpret_cast<const std::uint8_t*>(pixels), stride);
    env->ReleaseByteArrayElements(lumaBytes, pixels, JNI_ABORT);
}

extern "C" JNIEXPORT void JNICALL
Java_app_absentmotion_media_MotionTrackerEngine_nativeTrackerStepFrame(
    JNIEnv* env,
    jclass,
    jlong handle,
    jbyteArray lumaBytes,
    jint stride,
    jfloatArray outFloatArray) {
    auto* session = sessionOf(handle);
    if (!outFloatArray || env->GetArrayLength(outFloatArray) < 9) return;
    jfloat out[9]{0.5f, 0.5f, 0.0f, 0.5f, 0.5f, 0.0f, 1.0f, 0.0f, 0.0f};
    if (!session || !lumaBytes) {
        env->SetFloatArrayRegion(outFloatArray, 0, 9, out);
        return;
    }
    const jsize len = env->GetArrayLength(lumaBytes);
    const int needed = stride * session->sourceHeight();
    if (stride < session->sourceWidth() || len < needed) {
        env->SetFloatArrayRegion(outFloatArray, 0, 9, out);
        return;
    }

    jbyte* pixels = env->GetByteArrayElements(lumaBytes, nullptr);
    if (!pixels) {
        env->SetFloatArrayRegion(outFloatArray, 0, 9, out);
        return;
    }
    const auto res = session->stepFrame(reinterpret_cast<const std::uint8_t*>(pixels), stride);
    env->ReleaseByteArrayElements(lumaBytes, pixels, JNI_ABORT);

    out[0] = res.ax;
    out[1] = res.ay;
    out[2] = res.confA;
    out[3] = res.bx;
    out[4] = res.by;
    out[5] = res.confB;
    out[6] = res.scale;
    out[7] = res.rotDeg;
    out[8] = res.valid ? 1.0f : 0.0f;
    env->SetFloatArrayRegion(outFloatArray, 0, 9, out);
}

extern "C" JNIEXPORT void JNICALL
Java_app_absentmotion_media_MotionTrackerEngine_nativeTrackerResetPoint(
    JNIEnv* env,
    jclass,
    jlong handle,
    jint pointIndex,
    jfloat x,
    jfloat y,
    jbyteArray lumaBytes,
    jint stride) {
    auto* session = sessionOf(handle);
    if (!session) return;
    if (!lumaBytes) {
        session->resetPoint(pointIndex, x, y, nullptr, 0);
        return;
    }
    const jsize len = env->GetArrayLength(lumaBytes);
    const int needed = stride * session->sourceHeight();
    if (stride < session->sourceWidth() || len < needed) return;

    jbyte* pixels = env->GetByteArrayElements(lumaBytes, nullptr);
    if (!pixels) return;
    session->resetPoint(pointIndex, x, y, reinterpret_cast<const std::uint8_t*>(pixels), stride);
    env->ReleaseByteArrayElements(lumaBytes, pixels, JNI_ABORT);
}

extern "C" JNIEXPORT void JNICALL
Java_app_absentmotion_media_MotionTrackerEngine_nativeTrackerDestroy(
    JNIEnv*,
    jclass,
    jlong handle) {
    delete sessionOf(handle);
}

extern "C" JNIEXPORT void JNICALL
Java_app_absentmotion_media_MotionTrackerEngine_nativeTrackerPostProcess(
    JNIEnv* env,
    jclass,
    jint count,
    jfloatArray axArr,
    jfloatArray ayArr,
    jfloatArray confAArr,
    jfloatArray bxArr,
    jfloatArray byArr,
    jfloatArray confBArr,
    jfloatArray scaleArr,
    jfloatArray rotArr,
    jfloatArray validArr,
    jboolean smooth,
    jfloat minConfidence) {
    if (count < 2 || !axArr || !ayArr || !confAArr || !bxArr || !byArr || !confBArr || !scaleArr || !rotArr || !validArr) {
        return;
    }
    const jsize n = count;
    if (env->GetArrayLength(axArr) < n || env->GetArrayLength(ayArr) < n || env->GetArrayLength(confAArr) < n ||
        env->GetArrayLength(bxArr) < n || env->GetArrayLength(byArr) < n || env->GetArrayLength(confBArr) < n ||
        env->GetArrayLength(scaleArr) < n || env->GetArrayLength(rotArr) < n || env->GetArrayLength(validArr) < n) {
        return;
    }

    std::vector<am::track::TrackSample> samples(static_cast<std::size_t>(n));
    std::vector<jfloat> tmp(static_cast<std::size_t>(n));

    const auto readArr = [&](jfloatArray arr, auto setter) {
        env->GetFloatArrayRegion(arr, 0, n, tmp.data());
        for (jsize i = 0; i < n; ++i) {
            setter(samples[static_cast<std::size_t>(i)], tmp[static_cast<std::size_t>(i)]);
        }
    };
    readArr(axArr, [](am::track::TrackSample& s, float v) { s.ax = v; });
    readArr(ayArr, [](am::track::TrackSample& s, float v) { s.ay = v; });
    readArr(confAArr, [](am::track::TrackSample& s, float v) { s.confA = v; });
    readArr(bxArr, [](am::track::TrackSample& s, float v) { s.bx = v; });
    readArr(byArr, [](am::track::TrackSample& s, float v) { s.by = v; });
    readArr(confBArr, [](am::track::TrackSample& s, float v) { s.confB = v; });
    readArr(scaleArr, [](am::track::TrackSample& s, float v) { s.scale = v; });
    readArr(rotArr, [](am::track::TrackSample& s, float v) { s.rotDeg = v; });
    readArr(validArr, [](am::track::TrackSample& s, float v) { s.valid = v >= 0.5f; });

    am::track::interpolateOcclusionGaps(samples, minConfidence);
    if (smooth == JNI_TRUE) {
        am::track::smoothTrackSamples(samples, 5);
    }

    const auto writeArr = [&](jfloatArray arr, auto getter) {
        for (jsize i = 0; i < n; ++i) {
            tmp[static_cast<std::size_t>(i)] = getter(samples[static_cast<std::size_t>(i)]);
        }
        env->SetFloatArrayRegion(arr, 0, n, tmp.data());
    };
    writeArr(axArr, [](const am::track::TrackSample& s) { return s.ax; });
    writeArr(ayArr, [](const am::track::TrackSample& s) { return s.ay; });
    writeArr(bxArr, [](const am::track::TrackSample& s) { return s.bx; });
    writeArr(byArr, [](const am::track::TrackSample& s) { return s.by; });
    writeArr(scaleArr, [](const am::track::TrackSample& s) { return s.scale; });
    writeArr(rotArr, [](const am::track::TrackSample& s) { return s.rotDeg; });
}
