package app.absentmotion.media

import android.content.Context
import android.graphics.Bitmap
import android.graphics.Matrix
import android.graphics.PointF
import app.absentmotion.ai.uprightToFrame
import java.io.Closeable
import kotlin.math.ceil
import kotlin.math.roundToInt
import kotlin.math.sqrt

internal class HeadFace(
    val x: Float,
    val y: Float,
    val w: Float,
    val h: Float,
    val headX: Float,
    val headY: Float,
    val headSize: Float,
    val rollDeg: Float,
    val confidence: Float,
    val hasLandmarks: Boolean = true,
)

internal enum class HeadTrackSource(val code: Int) {
    Lost(0),
    FaceLocked(1),
    FlowBridge(2),
    Coasting(3);

    companion object {
        fun fromCode(code: Int): HeadTrackSource = when (code) {
            1 -> FaceLocked
            2 -> FlowBridge
            3 -> Coasting
            else -> Lost
        }
    }
}

internal class HeadSample(
    val frameIndex: Int,
    val ptsUs: Long,
    val headX: Float,
    val headY: Float,
    val headSize: Float,
    val rollDeg: Float,
    val confidence: Float,
    val source: HeadTrackSource,
    val box: HeadFace,
)

internal class HeadLockKey(
    val posX: Float,
    val posY: Float,
    val scaleX: Float,
    val scaleY: Float,
    val rotationDeg: Float,
)

internal class HeadWorkFrame {
    var width = 0
    var height = 0
    var luma = ByteArray(0)
    var rgb = ByteArray(0)
}

internal class HeadTrackerEngine private constructor(private var detectorHandle: Long) : Closeable {
    private var workW = 0
    private var workH = 0
    private var lumaBuf = ByteArray(0)
    private var rgbBuf = ByteArray(0)
    private var argbBuf = IntArray(0)

    private fun prepareBuffers(yuv: Yuv) {
        val factor = maxOf(1, ceil(maxOf(yuv.width, yuv.height) / WORK_MAX_SIDE.toDouble()).toInt())
        val w = maxOf(8, yuv.width / factor)
        val h = maxOf(8, yuv.height / factor)
        val lumaSize = w * h
        val rgbSize = lumaSize * 3
        if (lumaBuf.size < lumaSize) lumaBuf = ByteArray(lumaSize)
        if (rgbBuf.size < rgbSize) rgbBuf = ByteArray(rgbSize)
        workW = w
        workH = h

        val area = factor * factor
        val yBuf = yuv.y
        val uBuf = yuv.u
        val vBuf = yuv.v
        val yRow = yuv.yRow
        val yPix = yuv.yPixel
        val uvRow = yuv.uvRow
        val uvPix = yuv.uvPixel
        val left = yuv.left
        val top = yuv.top
        val maxX = yuv.width - 1
        val maxY = yuv.height - 1

        var rgbIdx = 0
        for (j in 0 until h) {
            val cy = (minOf(maxY, j * factor + factor / 2) + top) / 2
            val uvBase = cy * uvRow
            for (i in 0 until w) {
                var sum = 0
                for (dy in 0 until factor) {
                    val sy = minOf(maxY, j * factor + dy) + top
                    val yBase = sy * yRow + left * yPix
                    for (dx in 0 until factor) {
                        val sx = minOf(maxX, i * factor + dx)
                        sum += yBuf.get(yBase + sx * yPix).toInt() and 0xFF
                    }
                }
                val luma = (sum + area / 2) / area
                lumaBuf[j * w + i] = luma.toByte()

                val cx = (minOf(maxX, i * factor + factor / 2) + left) / 2
                val uvIdx = uvBase + cx * uvPix
                val c = 1.164f * (luma - 16f)
                val d = (uBuf.get(uvIdx).toInt() and 0xFF) - 128f
                val e = (vBuf.get(uvIdx).toInt() and 0xFF) - 128f
                rgbBuf[rgbIdx++] = (c + 1.596f * e).toInt().coerceIn(0, 255).toByte()
                rgbBuf[rgbIdx++] = (c - 0.392f * d - 0.813f * e).toInt().coerceIn(0, 255).toByte()
                rgbBuf[rgbIdx++] = (c + 2.017f * d).toInt().coerceIn(0, 255).toByte()
            }
        }
    }

    private fun androidFaceDetectorFallback(turnDeg: Int): FloatArray? {
        if (app.absentmotion.platform.PlatformFeatures.desktop) return null
        val w = workW
        val h = workH
        if (w < 8 || h < 8) return null
        val countPx = w * h
        if (argbBuf.size < countPx) argbBuf = IntArray(countPx)
        for (i in 0 until countPx) {
            val r = rgbBuf[3 * i].toInt() and 0xFF
            val g = rgbBuf[3 * i + 1].toInt() and 0xFF
            val b = rgbBuf[3 * i + 2].toInt() and 0xFF
            argbBuf[i] = (0xFF shl 24) or (r shl 16) or (g shl 8) or b
        }
        val rawBitmap = Bitmap.createBitmap(argbBuf, w, h, Bitmap.Config.ARGB_8888)
        val upright = if (turnDeg == 0) rawBitmap else {
            Bitmap.createBitmap(rawBitmap, 0, 0, w, h, Matrix().apply { postRotate(turnDeg.toFloat()) }, true).also {
                rawBitmap.recycle()
            }
        }
        val rgb565 = upright.copy(Bitmap.Config.RGB_565, false)
        upright.recycle()
        return try {
            val uw = rgb565.width
            val uh = rgb565.height
            val faces = arrayOfNulls<android.media.FaceDetector.Face>(MAX_ANDROID_FACES)
            val found = android.media.FaceDetector(uw, uh, MAX_ANDROID_FACES).findFaces(rgb565, faces)
            if (found <= 0) return FloatArray(0)
            val mid = PointF()
            val list = ArrayList<Float>(found * 9)
            for (i in 0 until found) {
                val f = faces[i] ?: continue
                if (f.confidence() < 0.30f) continue
                f.getMidPoint(mid)
                val eyes = f.eyesDistance().coerceAtLeast(4f)
                val boxSize = eyes * 2.6f
                val uCx = mid.x
                val uCy = mid.y + eyes * 0.25f
                val (rx0, ry0) = uprightToFrame(uCx - boxSize * 0.5f, uCy - boxSize * 0.5f, w.toFloat(), h.toFloat(), turnDeg)
                val (rx1, ry1) = uprightToFrame(uCx + boxSize * 0.5f, uCy + boxSize * 0.5f, w.toFloat(), h.toFloat(), turnDeg)
                val (rcx, rcy) = uprightToFrame(uCx, uCy, w.toFloat(), h.toFloat(), turnDeg)
                val bx = minOf(rx0, rx1) / w
                val by = minOf(ry0, ry1) / h
                val bw = kotlin.math.abs(rx1 - rx0) / w
                val bh = kotlin.math.abs(ry1 - ry0) / h
                list += bx
                list += by
                list += bw
                list += bh
                list += (rcx / w).coerceIn(0f, 1f)
                list += (rcy / h).coerceIn(0f, 1f)
                list += sqrt(bw * bh)
                list += 0f
                list += f.confidence()
            }
            list.toFloatArray()
        } finally {
            rgb565.recycle()
        }
    }

    @Synchronized fun detectFaces(yuv: Yuv, turnDeg: Int, threshold: Float = DETECT_THRESHOLD): List<HeadFace> {
        prepareBuffers(yuv)
        if (detectorHandle != 0L) {
            val raw = nativeHeadDetectFrame(detectorHandle, rgbBuf, workW, workH, turnDeg, threshold)
            val count = raw.size / DETECT_STRIDE
            if (count > 0) {
                return List(count) { i ->
                    val o = i * DETECT_STRIDE
                    HeadFace(
                        x = raw[o], y = raw[o + 1], w = raw[o + 2], h = raw[o + 3],
                        headX = raw[o + 4], headY = raw[o + 5], headSize = raw[o + 6],
                        rollDeg = raw[o + 7], confidence = raw[o + 8], hasLandmarks = true,
                    )
                }
            }
        }
        val ext = androidFaceDetectorFallback(turnDeg) ?: return emptyList()
        val count = ext.size / 9
        return List(count) { i ->
            val o = i * 9
            HeadFace(
                x = ext[o], y = ext[o + 1], w = ext[o + 2], h = ext[o + 3],
                headX = ext[o + 4], headY = ext[o + 5], headSize = ext[o + 6],
                rollDeg = ext[o + 7], confidence = ext[o + 8], hasLandmarks = true,
            )
        }
    }

    @Synchronized fun startSession(target: HeadFace, yuv: Yuv?): Long {
        if (yuv != null) prepareBuffers(yuv)
        val luma = if (yuv != null) lumaBuf else null
        return nativeHeadTrackStart(
            target.x, target.y, target.w, target.h,
            target.headX, target.headY, target.headSize, target.rollDeg, target.hasLandmarks,
            luma, workW, workH, 0f,
        )
    }

    @Synchronized fun captureFrame(yuv: Yuv, slot: HeadWorkFrame) {
        prepareBuffers(yuv)
        val lumaSize = workW * workH
        val rgbSize = lumaSize * 3
        if (slot.luma.size < lumaSize) slot.luma = ByteArray(lumaSize)
        if (slot.rgb.size < rgbSize) slot.rgb = ByteArray(rgbSize)
        System.arraycopy(lumaBuf, 0, slot.luma, 0, lumaSize)
        System.arraycopy(rgbBuf, 0, slot.rgb, 0, rgbSize)
        slot.width = workW
        slot.height = workH
    }

    @Synchronized fun stepCaptured(sessionHandle: Long, frameIndex: Int, ptsUs: Long, slot: HeadWorkFrame, turnDeg: Int): HeadSample {
        if (slot.width < 8 || slot.height < 8) {
            return sampleFromNative(frameIndex, ptsUs, null)
        }
        val ext = if (detectorHandle == 0L) {
            workW = slot.width
            workH = slot.height
            val rgbSize = slot.width * slot.height * 3
            if (rgbBuf.size < rgbSize) rgbBuf = ByteArray(rgbSize)
            System.arraycopy(slot.rgb, 0, rgbBuf, 0, rgbSize)
            androidFaceDetectorFallback(turnDeg)
        } else null
        val out = nativeHeadTrackStep(sessionHandle, detectorHandle, frameIndex, ptsUs, slot.luma, slot.rgb, slot.width, slot.height, turnDeg, ext)
        return sampleFromNative(frameIndex, ptsUs, out)
    }

    @Synchronized fun stepSession(sessionHandle: Long, frameIndex: Int, ptsUs: Long, yuv: Yuv, turnDeg: Int): HeadSample {
        prepareBuffers(yuv)
        val ext = if (detectorHandle == 0L) androidFaceDetectorFallback(turnDeg) else null
        val out = nativeHeadTrackStep(sessionHandle, detectorHandle, frameIndex, ptsUs, lumaBuf, rgbBuf, workW, workH, turnDeg, ext)
        return sampleFromNative(frameIndex, ptsUs, out)
    }

    private fun sampleFromNative(frameIndex: Int, ptsUs: Long, out: FloatArray?): HeadSample {
        if (out == null || out.size < 10) {
            return HeadSample(
                frameIndex, ptsUs, 0.5f, 0.5f, 0.1f, 0f, 0f,
                HeadTrackSource.Lost, HeadFace(0.4f, 0.4f, 0.2f, 0.2f, 0.5f, 0.5f, 0.2f, 0f, 0f, false),
            )
        }
        val box = HeadFace(out[6], out[7], out[8], out[9], out[0], out[1], out[2], out[3], out[4], out[5].roundToInt() == 1)
        return HeadSample(
            frameIndex = frameIndex,
            ptsUs = ptsUs,
            headX = out[0],
            headY = out[1],
            headSize = out[2],
            rollDeg = out[3],
            confidence = out[4],
            source = HeadTrackSource.fromCode(out[5].roundToInt()),
            box = box,
        )
    }

    fun destroySession(sessionHandle: Long) {
        if (sessionHandle != 0L) nativeHeadTrackDestroy(sessionHandle)
    }

    fun smoothSamples(samples: List<HeadSample>, smoothness: Float, fps: Float): List<HeadSample> {
        if (samples.isEmpty()) return emptyList()
        val fIdx = IntArray(samples.size) { samples[it].frameIndex }
        val pts = LongArray(samples.size) { samples[it].ptsUs }
        val sources = IntArray(samples.size) { samples[it].source.code }
        val flat = FloatArray(samples.size * 5)
        for (i in samples.indices) {
            val s = samples[i]
            flat[5 * i] = s.headX
            flat[5 * i + 1] = s.headY
            flat[5 * i + 2] = s.headSize
            flat[5 * i + 3] = s.rollDeg
            flat[5 * i + 4] = s.confidence
        }
        val out = nativeHeadSmoothSamples(fIdx, pts, flat, sources, smoothness, fps)
        if (out.size < samples.size * 4) return samples
        return List(samples.size) { i ->
            val s = samples[i]
            val hx = out[4 * i]
            val hy = out[4 * i + 1]
            val hs = out[4 * i + 2]
            val hr = out[4 * i + 3]
            HeadSample(s.frameIndex, s.ptsUs, hx, hy, hs, hr, s.confidence, s.source, s.box)
        }
    }

    fun solveLock(
        samples: List<HeadSample>,
        anchorX: Float, anchorY: Float, smoothness: Float,
        lockPos: Boolean, lockScale: Boolean, lockRot: Boolean, autoZoom: Boolean,
        videoFitW: Float, videoFitH: Float, compW: Float, compH: Float,
        baseLocX: Float, baseLocY: Float, basePivotX: Float, basePivotY: Float,
        baseScaleX: Float, baseScaleY: Float, baseRotDeg: Float, fps: Float,
    ): List<HeadLockKey> {
        if (samples.isEmpty()) return emptyList()
        val fIdx = IntArray(samples.size) { samples[it].frameIndex }
        val pts = LongArray(samples.size) { samples[it].ptsUs }
        val sources = IntArray(samples.size) { samples[it].source.code }
        val flat = FloatArray(samples.size * 5)
        for (i in samples.indices) {
            val s = samples[i]
            flat[5 * i] = s.headX
            flat[5 * i + 1] = s.headY
            flat[5 * i + 2] = s.headSize
            flat[5 * i + 3] = s.rollDeg
            flat[5 * i + 4] = s.confidence
        }
        val solved = nativeHeadSolveLock(
            fIdx, pts, flat, sources,
            anchorX, anchorY, smoothness, lockPos, lockScale, lockRot, autoZoom,
            videoFitW, videoFitH, compW, compH,
            baseLocX, baseLocY, basePivotX, basePivotY, baseScaleX, baseScaleY, baseRotDeg, fps,
        )
        if (solved.size < samples.size * 5) return emptyList()
        return List(samples.size) { i ->
            HeadLockKey(
                posX = solved[5 * i],
                posY = solved[5 * i + 1],
                scaleX = solved[5 * i + 2],
                scaleY = solved[5 * i + 3],
                rotationDeg = solved[5 * i + 4],
            )
        }
    }

    @Synchronized override fun close() {
        if (detectorHandle != 0L) nativeHeadDetectorRelease(detectorHandle)
        detectorHandle = 0L
    }

    companion object {
        private const val NCNN_PARAM = "faces/head_yunet.param"
        private const val NCNN_BIN = "faces/head_yunet.bin"
        private const val MODEL = "faces/face_detection_yunet_2023mar.onnx"
        private const val WORK_MAX_SIDE = 640
        private const val DETECT_STRIDE = 19
        private const val DETECT_THRESHOLD = 0.50f
        private const val MAX_ANDROID_FACES = 6

        init { runCatching { app.absentmotion.platform.loadNoiseLibrary() } }

        fun open(context: Context): HeadTrackerEngine {
            val param = runCatching { context.assets.open(NCNN_PARAM).use { it.readBytes() } }.getOrNull()
            val bin = if (param != null) runCatching { context.assets.open(NCNN_BIN).use { it.readBytes() } }.getOrNull() else null
            val ncnnHandle = if (param != null && bin != null) nativeHeadDetectorInitNcnn(param, bin) else 0L
            if (ncnnHandle != 0L) return HeadTrackerEngine(ncnnHandle)
            val modelBytes = runCatching { context.assets.open(MODEL).use { it.readBytes() } }.getOrNull()
            val handle = if (modelBytes != null) nativeHeadDetectorInit(modelBytes) else 0L
            return HeadTrackerEngine(handle)
        }

        @JvmStatic private external fun nativeHeadDetectorInit(modelBytes: ByteArray): Long
        @JvmStatic private external fun nativeHeadDetectorInitNcnn(paramBytes: ByteArray, binBytes: ByteArray): Long
        @JvmStatic private external fun nativeHeadDetectorRelease(detectorHandle: Long)
        @JvmStatic private external fun nativeHeadDetectFrame(detectorHandle: Long, rgb: ByteArray, width: Int, height: Int, turnDeg: Int, threshold: Float): FloatArray
        @JvmStatic private external fun nativeHeadTrackStart(
            targetX: Float, targetY: Float, targetW: Float, targetH: Float,
            headX: Float, headY: Float, headSize: Float, rollDeg: Float, hasLandmarks: Boolean,
            luma: ByteArray?, width: Int, height: Int, smoothness: Float,
        ): Long
        @JvmStatic private external fun nativeHeadTrackStep(
            sessionHandle: Long, detectorHandle: Long, frameIndex: Int, ptsUs: Long,
            luma: ByteArray, rgb: ByteArray?, width: Int, height: Int, turnDeg: Int, externalDetections: FloatArray?,
        ): FloatArray?
        @JvmStatic private external fun nativeHeadSmoothSamples(
            frameIndices: IntArray, ptsUs: LongArray, samplesFlat: FloatArray, sources: IntArray, smoothness: Float, fps: Float,
        ): FloatArray
        @JvmStatic private external fun nativeHeadSolveLock(
            frameIndices: IntArray, ptsUs: LongArray, samplesFlat: FloatArray, sources: IntArray,
            anchorX: Float, anchorY: Float, smoothness: Float,
            lockPos: Boolean, lockScale: Boolean, lockRot: Boolean, autoZoom: Boolean,
            videoFitW: Float, videoFitH: Float, compW: Float, compH: Float,
            baseLocX: Float, baseLocY: Float, basePivotX: Float, basePivotY: Float,
            baseScaleX: Float, baseScaleY: Float, baseRotDeg: Float, fps: Float,
        ): FloatArray
        @JvmStatic private external fun nativeHeadTrackDestroy(sessionHandle: Long)
    }
}
