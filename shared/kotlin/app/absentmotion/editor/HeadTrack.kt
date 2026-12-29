package app.absentmotion.editor

import android.content.Context
import android.widget.Toast
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import app.absentmotion.R
import app.absentmotion.ai.displayTurn
import app.absentmotion.i18n.AppText
import app.absentmotion.media.FrameReader
import app.absentmotion.media.HeadFace
import app.absentmotion.media.HeadSample
import app.absentmotion.media.HeadTrackSource
import app.absentmotion.media.HeadTrackerEngine
import app.absentmotion.media.HeadWorkFrame
import app.absentmotion.model.Keyframe
import app.absentmotion.model.Layer
import app.absentmotion.model.Pt
import app.absentmotion.model.XmlNode
import app.absentmotion.model.formatFloats
import app.absentmotion.model.keyframes
import app.absentmotion.model.withKeyframes
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.ensureActive
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import java.util.concurrent.atomic.AtomicBoolean
import kotlin.math.hypot

enum class HeadTrackModeKind { HeadLock, BakeToNull }

enum class HeadLockStatus { Idle, FaceLocked, FlowBridge, Lost }

class HeadTrackMode(layerId: Long) : DrawingMode(layerId, created = false) {
    var kind by mutableStateOf(HeadTrackModeKind.HeadLock)
    internal var faces by mutableStateOf<List<HeadFace>>(emptyList())
    var facesFrame by mutableIntStateOf(-1)
    internal var selectedBox by mutableStateOf<HeadFace?>(null)
    var looking by mutableStateOf(false)
    var running by mutableStateOf(false)
    var progress by mutableFloatStateOf(0f)
    var status by mutableStateOf(HeadLockStatus.Idle)
    var message by mutableStateOf("")
    var smoothness by mutableFloatStateOf(0.35f)
    var lockScale by mutableStateOf(true)
    var lockRotation by mutableStateOf(true)
    var autoZoom by mutableStateOf(true)
    internal var liveBox by mutableStateOf<HeadFace?>(null)
    internal val samples = HashMap<Int, HeadSample>()
    var trackedCount by mutableIntStateOf(0)
    internal val cancelFlag = AtomicBoolean(false)
    internal var job: Job? = null
    internal var appliedTargetId: Long? = null

    override val handlesCode: Int get() = -11
}

fun EditorState.startHeadTracking() {
    val layer = selected?.takeIf { it.mediaFill?.video == true } ?: return
    val fill = layer.mediaFill ?: return
    scene.media(fill.uri)?.takeIf { it.width > 0 && it.height > 0 && it.duration > 0 } ?: return
    if (sampleMs !in layer.startTime..layer.endTime) frame = scene.firstShownFrame(layer.startTime)
    selectedId = layer.id
    playing = false
    panel = EditorPanel.Tools
    drawing = HeadTrackMode(layer.id)
}

internal suspend fun EditorState.detectHeadsAtFrame(
    context: Context,
    mode: HeadTrackMode,
    targetFrame: Int,
    keepSelection: Boolean = false,
) {
    val document = scene
    val video = document.layer(mode.layerId) ?: return
    val uri = video.mediaFill?.takeIf { it.video }?.uri ?: return
    val media = document.media(uri)?.takeIf { it.width > 0 && it.height > 0 } ?: return
    if (document.frameStart(targetFrame) !in video.startTime..video.endTime) {
        mode.faces = emptyList()
        mode.facesFrame = -1
        mode.message = AppText.get(R.string.head_track_hint_outside)
        return
    }
    mode.looking = true
    try {
        val turn = displayTurn(media.orientation)
        val found = withContext(Dispatchers.IO) {
            FrameReader(context, uri).use { reader ->
                HeadTrackerEngine.open(context).use { engine ->
                    val pts = document.framePts(video, listOf(targetFrame), reader.timestamps).single()
                    var detected = emptyList<HeadFace>()
                    reader.read(listOf(pts)) { _, yuv ->
                        detected = engine.detectFaces(yuv, turn)
                    }
                    detected
                }
            }
        }
        mode.faces = found
        mode.facesFrame = targetFrame
        if (!keepSelection && mode.samples.isEmpty()) {
            val best = found.maxByOrNull { it.confidence }
            mode.selectedBox = best
            mode.status = if (best != null) HeadLockStatus.FaceLocked else HeadLockStatus.Idle
        }
        if (!mode.running) {
            mode.message = AppText.get(if (found.isEmpty()) R.string.head_track_hint_none else R.string.head_track_hint_tap)
        }
    } catch (e: CancellationException) {
        throw e
    } catch (_: LinkageError) {
        mode.message = AppText.get(R.string.head_track_unavailable)
    } catch (e: Exception) {
        mode.message = app.absentmotion.i18n.failureText(AppText.get(R.string.head_track_failed), e)
    } finally {
        mode.looking = false
    }
}

internal fun EditorState.stopHeadTracking(mode: HeadTrackMode) {
    mode.cancelFlag.set(true)
    mode.job?.cancel()
}

private fun statusFor(source: HeadTrackSource): HeadLockStatus = when (source) {
    HeadTrackSource.FaceLocked -> HeadLockStatus.FaceLocked
    HeadTrackSource.FlowBridge -> HeadLockStatus.FlowBridge
    HeadTrackSource.Lost -> HeadLockStatus.Lost
}

internal fun EditorState.runHeadTracking(
    context: Context,
    mode: HeadTrackMode,
    forward: Boolean,
    scope: CoroutineScope,
) {
    if (mode.running) return
    val document = scene
    val video = document.layer(mode.layerId) ?: return
    val uri = video.mediaFill?.takeIf { it.video }?.uri ?: return
    val media = document.media(uri)?.takeIf { it.width > 0 && it.height > 0 } ?: return
    val first = document.firstShownFrame(video.startTime)
    val last = document.lastShownFrame(video.endTime)
    if (first > last) return

    val startFrame = frame.coerceIn(first, last)
    val anchorFace = mode.samples[startFrame]?.box
        ?: mode.selectedBox
        ?: mode.faces.maxByOrNull { it.confidence }
    if (anchorFace == null) {
        mode.message = AppText.get(R.string.head_track_hint_none)
        return
    }
    mode.selectedBox = anchorFace

    val frames = if (forward) (startFrame..last).toList() else (startFrame downTo first).toList()
    if (frames.isEmpty()) return

    mode.cancelFlag.set(false)
    mode.running = true
    mode.progress = 0f
    mode.message = ""
    val turn = displayTurn(media.orientation)

    mode.job = scope.launch {
        var session = 0L
        var engine: HeadTrackerEngine? = null
        val collected = ArrayList<HeadSample>(frames.size)
        try {
            withContext(Dispatchers.IO) {
                FrameReader(context, uri).use { reader ->
                    val opened = HeadTrackerEngine.open(context)
                    engine = opened
                    val allPts = document.framePts(video, frames, reader.timestamps)
                    reader.read(listOf(allPts.first())) { _, yuv ->
                        session = opened.startSession(anchorFace, yuv)
                    }
                    if (session == 0L) return@use

                    var lastUiNs = 0L
                    val batchSize = if (forward) FORWARD_BATCH else BACKWARD_BATCH
                    val pool = if (forward) emptyList() else List(BACKWARD_BATCH) { HeadWorkFrame() }
                    var done = 0
                    val total = frames.size.coerceAtLeast(1)

                    suspend fun publishProgress(sample: HeadSample, force: Boolean) {
                        val now = System.nanoTime()
                        if (!force && now - lastUiNs < UI_THROTTLE_NS) return
                        lastUiNs = now
                        val fraction = done.toFloat() / total
                        withContext(Dispatchers.Main) {
                            mode.liveBox = sample.box
                            mode.status = statusFor(sample.source)
                            frame = sample.frameIndex
                            mode.progress = fraction
                        }
                    }

                    for (offset in frames.indices step batchSize) {
                        coroutineContext.ensureActive()
                        if (mode.cancelFlag.get()) break
                        val end = minOf(frames.size, offset + batchSize)
                        val chunkIndices = offset until end
                        val uniqueSortedPts = chunkIndices.map { allPts[it] }.distinct().sorted()

                        if (forward) {
                            val ptsToFrames = HashMap<Long, MutableList<Int>>()
                            for (i in chunkIndices) {
                                ptsToFrames.getOrPut(allPts[i]) { ArrayList(2) }.add(frames[i])
                            }
                            reader.read(uniqueSortedPts) { p, yuv ->
                                coroutineContext.ensureActive()
                                if (mode.cancelFlag.get()) return@read
                                val targetFrames = ptsToFrames[p] ?: return@read
                                for (f in targetFrames) {
                                    if (mode.cancelFlag.get()) break
                                    val sample = opened.stepSession(session, f, p, yuv, turn)
                                    collected += sample
                                    done++
                                    publishProgress(sample, done == total || sample.source == HeadTrackSource.Lost)
                                    if (sample.source == HeadTrackSource.Lost) {
                                        mode.cancelFlag.set(true)
                                        break
                                    }
                                }
                            }
                        } else {
                            val slotByPts = HashMap<Long, HeadWorkFrame>(uniqueSortedPts.size)
                            var slotIdx = 0
                            reader.read(uniqueSortedPts) { p, yuv ->
                                coroutineContext.ensureActive()
                                if (mode.cancelFlag.get() || slotIdx >= pool.size) return@read
                                val slot = pool[slotIdx++]
                                opened.captureFrame(yuv, slot)
                                slotByPts[p] = slot
                            }
                            for (i in chunkIndices) {
                                coroutineContext.ensureActive()
                                if (mode.cancelFlag.get()) break
                                val f = frames[i]
                                val p = allPts[i]
                                val slot = slotByPts[p] ?: continue
                                val sample = opened.stepCaptured(session, f, p, slot, turn)
                                collected += sample
                                done++
                                publishProgress(sample, done == total || sample.source == HeadTrackSource.Lost)
                                if (sample.source == HeadTrackSource.Lost) {
                                    mode.cancelFlag.set(true)
                                    break
                                }
                            }
                        }
                        if (mode.cancelFlag.get()) break
                    }
                }
            }
            for (sample in collected) mode.samples[sample.frameIndex] = sample
            mode.trackedCount = mode.samples.size
            val lastSample = collected.lastOrNull()
            if (lastSample != null) {
                mode.status = statusFor(lastSample.source)
                mode.selectedBox = lastSample.box
                frame = lastSample.frameIndex
            }
            if (mode.cancelFlag.get() && lastSample?.source == HeadTrackSource.Lost) {
                mode.message = AppText.get(R.string.head_track_status_lost)
            }
        } catch (_: CancellationException) {
            for (sample in collected) mode.samples[sample.frameIndex] = sample
            mode.trackedCount = mode.samples.size
        } catch (_: LinkageError) {
            mode.message = AppText.get(R.string.head_track_unavailable)
        } catch (e: Exception) {
            mode.message = app.absentmotion.i18n.failureText(AppText.get(R.string.head_track_failed), e)
        } finally {
            if (session != 0L) engine?.destroySession(session)
            engine?.close()
            mode.running = false
            mode.liveBox = null
        }
    }
}

internal fun EditorState.applyHeadTracking(context: Context, mode: HeadTrackMode) {
    if (mode.running) return
    val document = scene
    val video = document.layer(mode.layerId) ?: return
    val uri = video.mediaFill?.takeIf { it.video }?.uri ?: return
    val media = document.media(uri)?.takeIf { it.width > 0 && it.height > 0 } ?: return
    val valid = mode.samples.values
        .filter { it.source != HeadTrackSource.Lost && document.frameStart(it.frameIndex) in video.startTime..video.endTime }
        .sortedBy { it.frameIndex }
    if (valid.isEmpty()) {
        mode.message = AppText.get(R.string.head_track_no_samples)
        return
    }

    val appliedCount: Int
    val nullLabel: String?
    HeadTrackerEngine.open(context).use { engine ->
        when (mode.kind) {
            HeadTrackModeKind.HeadLock -> {
                val f0 = valid.first().frameIndex
                val ms0 = document.frameStart(f0)
                val rect = video.at(ms0, document.fps).mediaRect(media.width, media.height) ?: return
                val fitW = (rect[2] - rect[0]).coerceAtLeast(1f)
                val fitH = (rect[3] - rect[1]).coerceAtLeast(1f)
                val rcx = 0.5f * (rect[0] + rect[2])
                val rcy = 0.5f * (rect[1] + rect[3])
                val basePlace = document.place(video, ms0)
                val solved = engine.solveLock(
                    samples = valid,
                    anchorX = 0.5f,
                    anchorY = 0.5f,
                    smoothness = mode.smoothness,
                    lockPos = true,
                    lockScale = mode.lockScale,
                    lockRot = mode.lockRotation,
                    autoZoom = mode.autoZoom,
                    videoFitW = fitW,
                    videoFitH = fitH,
                    compW = document.width.toFloat(),
                    compH = document.height.toFloat(),
                    baseLocX = basePlace.x,
                    baseLocY = basePlace.y,
                    basePivotX = basePlace.px - rcx,
                    basePivotY = basePlace.py - rcy,
                    baseScaleX = basePlace.sx,
                    baseScaleY = basePlace.sy,
                    baseRotDeg = basePlace.rot,
                    fps = document.fps.toFloat(),
                )
                if (solved.isEmpty()) return
                val parent = document.chain(video).getOrNull(1)
                val turns = unwrapDegrees(solved.map { it.rotationDeg.toDouble() })
                val placed = valid.indices.mapNotNull { i ->
                    val f = valid[i].frameIndex
                    val k = solved[i]
                    val world = Place(k.posX, k.posY, basePlace.px, basePlace.py, k.scaleX, k.scaleY, turns[i].toFloat(), basePlace.z)
                    val ms = document.frameStart(f)
                    val local = if (parent == null) world else decompose(world, document.place(parent, ms), video.pull(ms, document.fps))
                    local?.let { f to it }
                }
                if (placed.isEmpty()) return
                val length = (video.endTime - video.startTime).coerceAtLeast(1)
                val times = FloatArray(placed.size) { (document.frameStart(placed[it].first) - video.startTime).toFloat() / length }
                val parts = buildList {
                    add(Triple("location", HEAD_LOC_TOLERANCE, placed.map { it.second.part("location") }))
                    if (mode.lockScale || mode.autoZoom) {
                        add(Triple("scale", HEAD_SCALE_TOLERANCE, placed.map { it.second.part("scale") }))
                    }
                    if (mode.lockRotation) {
                        add(Triple("rotation", HEAD_ROT_TOLERANCE, placed.map { it.second.part("rotation") }))
                    }
                }
                val snap = 250f / document.fps / length
                val firstKeys = simplifyKeys(times, parts.first().third, parts.first().second).size
                edit { s ->
                    if (s.layer(video.id) == null) return@edit s
                    s.update(video.id) { layer -> writeTransformKeyframes(layer, times, snap, parts) }
                }
                mode.appliedTargetId = video.id
                appliedCount = firstKeys
                nullLabel = null
            }

            HeadTrackModeKind.BakeToNull -> {
                val smoothed = engine.smoothSamples(valid, mode.smoothness, document.fps.toFloat())
                if (smoothed.isEmpty()) return
                val refSize = smoothed.first().headSize.coerceAtLeast(1e-4f)
                val refRoll = smoothed.first().rollDeg
                val turns = unwrapDegrees(smoothed.map { (it.rollDeg - refRoll).toDouble() })
                val f0 = smoothed.first().frameIndex
                val baseToScene = document.videoToScene(video, f0, media.width, media.height) ?: return
                val baseScale = hypot(baseToScene.a, baseToScene.b).toFloat().coerceAtLeast(1e-4f)

                val placed = ArrayList<Pair<Int, Place>>(smoothed.size)
                for (i in smoothed.indices) {
                    val s = smoothed[i]
                    val toScene = document.videoToScene(video, s.frameIndex, media.width, media.height) ?: continue
                    val pt = toScene.map(Pt(s.headX * media.width, s.headY * media.height))
                    val layerScaleFactor = (hypot(toScene.a, toScene.b).toFloat() / baseScale).coerceIn(0.1f, 10f)
                    val kScale = if (mode.lockScale) (s.headSize / refSize).coerceIn(0.1f, 10f) * layerScaleFactor else 1f
                    val rot = if (mode.lockRotation) turns[i].toFloat() else 0f
                    placed += s.frameIndex to Place(pt.x, pt.y, 0f, 0f, kScale, kScale, rot, 0f)
                }
                if (placed.isEmpty()) return

                val baseName = AppText.get(R.string.head_track_null_name)
                val existingNumbers = document.layers.mapNotNull { l ->
                    if (l.kind == "nullobj" && l.label.startsWith("$baseName ")) l.label.removePrefix("$baseName ").toIntOrNull() else null
                }
                val label = "$baseName ${(existingNumbers.maxOrNull() ?: 0) + 1}"
                val nullId = document.freeLayerId()
                val rawNull = trackNull(nullId, video, Pt(placed.first().second.x, placed.first().second.y), label)

                val length = (rawNull.endTime - rawNull.startTime).coerceAtLeast(1)
                val times = FloatArray(placed.size) { (document.frameStart(placed[it].first) - rawNull.startTime).toFloat() / length }
                val parts = buildList {
                    add(Triple("location", HEAD_LOC_TOLERANCE, placed.map { it.second.part("location") }))
                    if (mode.lockScale) add(Triple("scale", HEAD_SCALE_TOLERANCE, placed.map { it.second.part("scale") }))
                    if (mode.lockRotation) add(Triple("rotation", HEAD_ROT_TOLERANCE, placed.map { it.second.part("rotation") }))
                }
                val snap = 250f / document.fps / length
                val firstKeys = simplifyKeys(times, parts.first().third, parts.first().second).size
                val finalNull = writeTransformKeyframes(rawNull, times, snap, parts)
                edit { s ->
                    if (s.layer(video.id) == null) return@edit s
                    s.addAbove(finalNull, video.id)
                }
                mode.appliedTargetId = nullId
                appliedCount = firstKeys
                nullLabel = label
            }
        }
    }

    leaveDrawing()
    val toastText = if (nullLabel != null) {
        AppText.get(R.string.head_track_applied_null, appliedCount.toString(), nullLabel)
    } else {
        AppText.get(R.string.head_track_applied_lock, appliedCount.toString())
    }
    Toast.makeText(context, toastText, Toast.LENGTH_SHORT).show()
}

private fun writeTransformKeyframes(
    layer: Layer,
    times: FloatArray,
    snap: Float,
    parts: List<Triple<String, Float, List<FloatArray>>>,
): Layer = parts.fold(layer) { acc, (name, tolerance, values) ->
    val kept = simplifyKeys(times, values, tolerance)
    val transform = acc.node.child("transform") ?: XmlNode("transform")
    val element = transform.child(name) ?: XmlNode(name)
    val outside = element.keyframes.filter { it.t < times.first() - snap || it.t > times.last() + snap }
    val keys = outside + kept.map { Keyframe(times[it], formatFloats(values[it])) }
    acc.copy(node = acc.node.withChild("transform", transform.withChild(name, element.withKeyframes(keys))))
}

private const val FORWARD_BATCH = 24
private const val BACKWARD_BATCH = 12
private const val UI_THROTTLE_NS = 75_000_000L
private const val HEAD_LOC_TOLERANCE = 0.25f
private const val HEAD_ROT_TOLERANCE = 0.05f
private const val HEAD_SCALE_TOLERANCE = 0.0005f
