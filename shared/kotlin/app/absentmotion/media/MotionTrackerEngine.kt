package app.absentmotion.media

import android.content.Context
import app.absentmotion.editor.framePts
import app.absentmotion.editor.sourceOrder
import app.absentmotion.model.Layer
import app.absentmotion.model.Scene
import kotlinx.coroutines.ensureActive
import java.io.Closeable
import java.util.concurrent.atomic.AtomicBoolean
import kotlin.coroutines.coroutineContext
import kotlin.math.max

internal data class TrackBoxConfig(
    val x: Float = 0.5f,
    val y: Float = 0.5f,
    val boxW: Float = 0.08f,
    val boxH: Float = 0.12f,
    val searchW: Float = 0.24f,
    val searchH: Float = 0.32f,
)

internal data class TrackedSample(
    val frame: Int,
    val ax: Float,
    val ay: Float,
    val confA: Float,
    val bx: Float,
    val by: Float,
    val confB: Float,
    val scale: Float,
    val rotDeg: Float,
    val valid: Boolean,
)

internal class MotionTrackerSessionHandle(
    val width: Int,
    val height: Int,
    val mode: Int,
    pointA: TrackBoxConfig,
    pointB: TrackBoxConfig,
) : Closeable {
    private val closed = AtomicBoolean(false)
    private var handle: Long = MotionTrackerEngine.nativeTrackerCreate(
        width, height, mode,
        pointA.x, pointA.y, pointA.boxW, pointA.boxH, pointA.searchW, pointA.searchH,
        pointB.x, pointB.y, pointB.boxW, pointB.boxH, pointB.searchW, pointB.searchH,
    )
    private val out = FloatArray(9)

    val isOpen: Boolean get() = !closed.get() && handle != 0L

    @Synchronized
    fun setReferenceFrame(luma: ByteArray, stride: Int) {
        val h = handle
        if (closed.get() || h == 0L) return
        MotionTrackerEngine.nativeTrackerSetReferenceFrame(h, luma, stride)
    }

    @Synchronized
    fun stepFrame(frame: Int, luma: ByteArray, stride: Int): TrackedSample {
        val h = handle
        if (closed.get() || h == 0L) {
            return TrackedSample(frame, 0.5f, 0.5f, 0f, 0.5f, 0.5f, 0f, 1f, 0f, false)
        }
        MotionTrackerEngine.nativeTrackerStepFrame(h, luma, stride, out)
        return TrackedSample(
            frame = frame,
            ax = out[0],
            ay = out[1],
            confA = out[2],
            bx = out[3],
            by = out[4],
            confB = out[5],
            scale = out[6],
            rotDeg = out[7],
            valid = out[8] >= 0.5f,
        )
    }

    @Synchronized
    fun resetPoint(pointIndex: Int, x: Float, y: Float, luma: ByteArray?, stride: Int) {
        val h = handle
        if (closed.get() || h == 0L) return
        MotionTrackerEngine.nativeTrackerResetPoint(h, pointIndex, x, y, luma, stride)
    }

    @Synchronized
    override fun close() {
        if (closed.compareAndSet(false, true)) {
            val h = handle
            handle = 0L
            if (h != 0L) MotionTrackerEngine.nativeTrackerDestroy(h)
        }
    }
}

internal class CachedLumaFrame(
    val frame: Int,
    val width: Int,
    val height: Int,
    val pixels: ByteArray,
)

internal class MotionTrackerRunner(
    private val context: Context,
    private val scene: Scene,
    private val video: Layer,
    private val uri: String,
) {
    private var reusableLuma: ByteArray = ByteArray(0)
    private var rowScratch: IntArray = IntArray(0)

    private fun extractLuma(yuv: Yuv): Triple<ByteArray, Int, Int> {
        val factor = if (max(yuv.width, yuv.height) > 1280) 2 else 1
        val w = max(1, yuv.width / factor)
        val h = max(1, yuv.height / factor)
        val needed = w * h
        if (reusableLuma.size != needed) reusableLuma = ByteArray(needed)
        if (rowScratch.size < w) rowScratch = IntArray(w)
        yuv.copyLumaTo(reusableLuma, w, h, factor, rowScratch)
        return Triple(reusableLuma, w, h)
    }

    suspend fun trackSequence(
        frames: List<Int>,
        mode: Int,
        pointA: TrackBoxConfig,
        pointB: TrackBoxConfig,
        cancel: AtomicBoolean,
        existingSession: MotionTrackerSessionHandle?,
        existingCache: CachedLumaFrame?,
        dirtyAnchor: Boolean,
        onAnchor: suspend (TrackedSample, CachedLumaFrame) -> Unit,
        onStep: suspend (TrackedSample, Int, Int, CachedLumaFrame) -> Unit,
    ): Pair<MotionTrackerSessionHandle?, CachedLumaFrame?> {
        if (frames.size < 2) return existingSession to existingCache

        var session = existingSession
        var cache = existingCache
        var ownNewSession = false

        try {
            FrameReader(context, uri).use { reader ->
                val pts = scene.framePts(video, frames, reader.timestamps)
                val startFrame = frames.first()
                val startPts = pts.first()

                val s = session
                val c = cache
                if (s != null && c != null && s.isOpen && s.mode == mode && c.frame == startFrame && c.width == s.width && c.height == s.height) {
                    if (dirtyAnchor) {
                        s.resetPoint(0, pointA.x, pointA.y, c.pixels, c.width)
                        if (mode == 2) {
                            s.resetPoint(1, pointB.x, pointB.y, c.pixels, c.width)
                        }
                        onAnchor(
                            TrackedSample(startFrame, pointA.x, pointA.y, 1f, pointB.x, pointB.y, 1f, 1f, 0f, true),
                            c,
                        )
                    }
                } else {
                    session?.close()
                    session = null
                    var anchorLuma: ByteArray? = null
                    var anchorW = 0
                    var anchorH = 0
                    reader.read(listOf(startPts)) { _, yuv ->
                        val (bytes, w, h) = extractLuma(yuv)
                        anchorLuma = bytes.copyOf()
                        anchorW = w
                        anchorH = h
                    }
                    val luma = anchorLuma ?: return null to null
                    val created = MotionTrackerSessionHandle(anchorW, anchorH, mode, pointA, pointB)
                    if (!created.isOpen) {
                        created.close()
                        return null to null
                    }
                    created.setReferenceFrame(luma, anchorW)
                    session = created
                    ownNewSession = true
                    cache = CachedLumaFrame(startFrame, anchorW, anchorH, luma)
                    onAnchor(
                        TrackedSample(startFrame, pointA.x, pointA.y, 1f, pointB.x, pointB.y, 1f, 1f, 0f, true),
                        cache,
                    )
                }

                val activeSession = session ?: return null to null
                val stepFrames = frames.drop(1)
                val stepPts = pts.drop(1)
                val ptsOrder = sourceOrder(stepPts, reader.timestamps)
                val samplesByPts = HashMap<Long, TrackedSample>(stepPts.size)
                samplesByPts[startPts] = TrackedSample(startFrame, pointA.x, pointA.y, 1f, pointB.x, pointB.y, 1f, 1f, 0f, true)

                val frameByPts = HashMap<Long, Int>(stepPts.size)
                for (i in stepFrames.indices) {
                    frameByPts.putIfAbsent(stepPts[i], stepFrames[i])
                }

                var lastKnown = samplesByPts.getValue(startPts)
                var doneSteps = 0
                val totalSteps = stepFrames.size

                for (chunk in ptsOrder.chunked(BATCH_SIZE)) {
                    coroutineContext.ensureActive()
                    if (cancel.get()) break

                    val decoded = HashMap<Long, ByteArray>(chunk.size)
                    reader.read(chunk.distinct().sorted()) { p, yuv ->
                        coroutineContext.ensureActive()
                        if (cancel.get()) return@read
                        val (bytes, w, h) = extractLuma(yuv)
                        if (w == activeSession.width && h == activeSession.height) {
                            decoded[p] = bytes.copyOf()
                        }
                    }

                    for (p in chunk) {
                        coroutineContext.ensureActive()
                        if (cancel.get()) break
                        val existing = samplesByPts[p]
                        if (existing != null) {
                            lastKnown = existing
                            continue
                        }
                        val bytes = decoded[p] ?: continue
                        val fIdx = frameByPts[p] ?: lastKnown.frame
                        val stepped = activeSession.stepFrame(fIdx, bytes, activeSession.width)
                        samplesByPts[p] = stepped
                        lastKnown = stepped
                        cache = CachedLumaFrame(fIdx, activeSession.width, activeSession.height, bytes)
                        val mappedFrame = frameByPts[p]
                        if (mappedFrame != null) {
                            doneSteps++
                            onStep(stepped, doneSteps, totalSteps, cache)
                        }
                    }
                    if (cancel.get()) break
                }

                // Emit any duplicate-PTS timeline frames in exact order.
                val latestCache = cache
                if (latestCache != null) {
                    for (i in stepFrames.indices) {
                        if (cancel.get()) break
                        val fIdx = stepFrames[i]
                        val p = stepPts[i]
                        if (p == startPts || (i > 0 && p == stepPts[i - 1])) {
                            val base = samplesByPts[p] ?: continue
                            doneSteps++
                            onStep(base.copy(frame = fIdx), doneSteps.coerceAtMost(totalSteps), totalSteps, latestCache)
                        }
                    }
                }
            }
            return session to cache
        } catch (t: Throwable) {
            if (ownNewSession) {
                session?.close()
                session = null
            }
            throw t
        }
    }

    companion object {
        private const val BATCH_SIZE = 24
    }
}

internal object MotionTrackerEngine {
    init {
        runCatching { app.absentmotion.platform.loadNoiseLibrary() }
    }

    fun postProcess(samples: List<TrackedSample>, smooth: Boolean, minConfidence: Float = 0.45f): List<TrackedSample> {
        if (samples.size < 2) return samples
        val n = samples.size
        val ax = FloatArray(n) { samples[it].ax }
        val ay = FloatArray(n) { samples[it].ay }
        val confA = FloatArray(n) { samples[it].confA }
        val bx = FloatArray(n) { samples[it].bx }
        val by = FloatArray(n) { samples[it].by }
        val confB = FloatArray(n) { samples[it].confB }
        val scale = FloatArray(n) { samples[it].scale }
        val rotDeg = FloatArray(n) { samples[it].rotDeg }
        val valid = FloatArray(n) { if (samples[it].valid) 1f else 0f }

        nativeTrackerPostProcess(n, ax, ay, confA, bx, by, confB, scale, rotDeg, valid, smooth, minConfidence)
        return List(n) { i ->
            samples[i].copy(
                ax = ax[i],
                ay = ay[i],
                bx = bx[i],
                by = by[i],
                scale = scale[i],
                rotDeg = rotDeg[i],
            )
        }
    }

    @JvmStatic
    external fun nativeTrackerCreate(
        width: Int,
        height: Int,
        mode: Int,
        ax: Float,
        ay: Float,
        aBoxW: Float,
        aBoxH: Float,
        aSearchW: Float,
        aSearchH: Float,
        bx: Float,
        by: Float,
        bBoxW: Float,
        bBoxH: Float,
        bSearchW: Float,
        bSearchH: Float,
    ): Long

    @JvmStatic
    external fun nativeTrackerSetReferenceFrame(handle: Long, lumaBytes: ByteArray, stride: Int)

    @JvmStatic
    external fun nativeTrackerStepFrame(handle: Long, lumaBytes: ByteArray, stride: Int, outFloatArray: FloatArray)

    @JvmStatic
    external fun nativeTrackerResetPoint(handle: Long, pointIndex: Int, x: Float, y: Float, lumaBytes: ByteArray?, stride: Int)

    @JvmStatic
    external fun nativeTrackerDestroy(handle: Long)

    @JvmStatic
    external fun nativeTrackerPostProcess(
        count: Int,
        ax: FloatArray,
        ay: FloatArray,
        confA: FloatArray,
        bx: FloatArray,
        by: FloatArray,
        confB: FloatArray,
        scale: FloatArray,
        rotDeg: FloatArray,
        valid: FloatArray,
        smooth: Boolean,
        minConfidence: Float,
    )
}
