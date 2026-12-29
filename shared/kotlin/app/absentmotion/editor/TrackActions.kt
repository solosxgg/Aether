package app.absentmotion.editor

import android.content.Context
import android.widget.Toast
import app.absentmotion.R
import app.absentmotion.i18n.AppText
import app.absentmotion.media.MotionTrackerEngine
import app.absentmotion.media.MotionTrackerRunner
import app.absentmotion.media.TrackBoxConfig
import app.absentmotion.model.Layer
import app.absentmotion.model.Pt
import app.absentmotion.model.keyframes
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import kotlin.math.max

val Layer.canTrack: Boolean get() = mediaFill?.video == true

private fun TrackBoxConfig.toMediaPt(width: Int, height: Int): Pt =
    Pt(x * width - 0.5f, y * height - 0.5f)

private fun TrackMode.syncLegacyPoints(width: Int, height: Int) {
    points.clear()
    points += boxA.toMediaPt(width, height)
    if (pointCount == 2) points += boxB.toMediaPt(width, height)
}

fun EditorState.startTracking() {
    val layer = selected?.takeIf { it.canTrack } ?: return
    val media = scene.media(layer.mediaFill!!.uri)?.takeIf { it.width > 0 && it.height > 0 } ?: return
    if (sampleMs !in layer.startTime..layer.endTime) frame = scene.firstShownFrame(layer.startTime)
    selectedId = layer.id
    playing = false
    panel = EditorPanel.Tools
    drawing = TrackMode(layer.id).apply {
        pointCount = 1
        boxA = TrackBoxConfig(x = 0.5f, y = 0.5f)
        boxB = TrackBoxConfig(x = 0.65f, y = 0.5f)
        syncLegacyPoints(media.width, media.height)
    }
}

fun EditorState.setTrackPointCount(mode: TrackMode, count: Int) {
    val clamped = if (count >= 2) 2 else 1
    if (mode.running || mode.pointCount == clamped) return
    val media = scene.layer(mode.layerId)?.mediaFill?.uri?.let(scene::media) ?: return
    mode.releaseSession()
    mode.samples.clear()
    mode.motion.clear()
    mode.lostFrame = null
    mode.message = ""
    mode.pointCount = clamped
    if (clamped == 1) {
        mode.boxA = mode.boxA.copy(x = 0.5f, y = 0.5f)
    } else {
        mode.boxA = mode.boxA.copy(x = 0.35f, y = 0.5f)
        mode.boxB = mode.boxB.copy(x = 0.65f, y = 0.5f, boxW = mode.boxA.boxW, boxH = mode.boxA.boxH, searchW = mode.boxA.searchW, searchH = mode.boxA.searchH)
    }
    mode.confidenceA = 1f
    mode.confidenceB = 1f
    mode.syncLegacyPoints(media.width, media.height)
}

internal fun updateTrackBoxCenter(mode: TrackMode, pointIndex: Int, u: Float, v: Float, currentFrame: Int, mediaWidth: Int, mediaHeight: Int) {
    val cu = u.coerceIn(0f, 1f)
    val cv = v.coerceIn(0f, 1f)
    if (pointIndex == 0) {
        mode.boxA = mode.boxA.copy(x = cu, y = cv)
        mode.confidenceA = 1f
    } else {
        mode.boxB = mode.boxB.copy(x = cu, y = cv)
        mode.confidenceB = 1f
    }
    mode.syncLegacyPoints(mediaWidth, mediaHeight)

    mode.samples[currentFrame]?.let { existing ->
        mode.samples[currentFrame] = if (pointIndex == 0) {
            existing.copy(ax = cu, ay = cv, confA = 1f, valid = true)
        } else {
            existing.copy(bx = cu, by = cv, confB = 1f, valid = true)
        }
    }

    val session = mode.sessionHandle
    val cache = mode.sessionCache
    if (session != null && session.isOpen && cache != null && cache.frame == currentFrame) {
        session.resetPoint(pointIndex, cu, cv, cache.pixels, cache.width)
        mode.dirtyAnchor = false
    } else {
        mode.dirtyAnchor = true
    }
}

internal fun updateTrackBoxSize(mode: TrackMode, pointIndex: Int, boxW: Float, boxH: Float) {
    val bw = boxW.coerceIn(0.03f, 0.35f)
    val bh = boxH.coerceIn(0.03f, 0.45f)
    val sw = max(bw * 2.2f, 0.20f).coerceAtMost(0.65f)
    val sh = max(bh * 2.2f, 0.24f).coerceAtMost(0.75f)
    if (pointIndex == 0) {
        mode.boxA = mode.boxA.copy(boxW = bw, boxH = bh, searchW = sw, searchH = sh)
    } else {
        mode.boxB = mode.boxB.copy(boxW = bw, boxH = bh, searchW = sw, searchH = sh)
    }
    mode.releaseSession()
}

internal fun syncTrackUiToFrame(mode: TrackMode, targetFrame: Int, mediaWidth: Int, mediaHeight: Int) {
    if (mode.running) return
    val sample = mode.samples[targetFrame] ?: return
    mode.boxA = mode.boxA.copy(x = sample.ax, y = sample.ay)
    mode.confidenceA = sample.confA
    if (mode.pointCount == 2) {
        mode.boxB = mode.boxB.copy(x = sample.bx, y = sample.by)
        mode.confidenceB = sample.confB
    }
    mode.syncLegacyPoints(mediaWidth, mediaHeight)
}

fun EditorState.stopTracking(mode: TrackMode) {
    mode.cancelFlag.set(true)
    mode.job?.cancel()
}

fun EditorState.clearTracking(mode: TrackMode) {
    stopTracking(mode)
    mode.samples.clear()
    mode.motion.clear()
    mode.lostFrame = null
    mode.confidenceA = 1f
    mode.confidenceB = 1f
    mode.progress = 0f
    mode.doneFrames = 0
    mode.totalFrames = 0
    mode.message = ""
    mode.releaseSession()
}

fun EditorState.runTrackDirection(
    context: Context,
    mode: TrackMode,
    scope: CoroutineScope,
    forward: Boolean,
    singleStep: Boolean,
) {
    if (mode.running) return
    val document = scene
    val video = document.layer(mode.layerId) ?: return
    val uri = video.mediaFill?.uri ?: return
    val media = document.media(uri) ?: return
    if (media.width <= 0 || media.height <= 0) return

    val first = document.firstShownFrame(video.startTime)
    val last = document.lastShownFrame(video.endTime)
    if (first > last || frame !in first..last) {
        mode.message = AppText.get(R.string.track_motion_playhead_outside)
        return
    }

    val frames = when {
        singleStep && forward -> if (frame < last) listOf(frame, frame + 1) else emptyList()
        singleStep && !forward -> if (frame > first) listOf(frame, frame - 1) else emptyList()
        forward -> (frame..last).toList()
        else -> (frame downTo first).toList()
    }
    if (frames.size < 2) return

    mode.cancelFlag.set(false)
    mode.lostFrame = null
    mode.running = true
    mode.progress = 0f
    mode.doneFrames = 0
    mode.totalFrames = frames.size - 1
    mode.message = ""

    val startBoxA = mode.boxA
    val startBoxB = mode.boxB
    val pointCount = mode.pointCount
    val prevSession = mode.sessionHandle
    val prevCache = mode.sessionCache
    val dirtyAnchor = mode.dirtyAnchor

    mode.job = scope.launch {
        try {
            var lastUiNs = 0L
            val resultPair = withContext(Dispatchers.Default) {
                val runner = MotionTrackerRunner(context.applicationContext, document, video, uri)
                runner.trackSequence(
                    frames = frames,
                    mode = pointCount,
                    pointA = startBoxA,
                    pointB = startBoxB,
                    cancel = mode.cancelFlag,
                    existingSession = prevSession,
                    existingCache = prevCache,
                    dirtyAnchor = dirtyAnchor,
                    onAnchor = { anchor, _ ->
                        withContext(Dispatchers.Main) {
                            mode.samples.putIfAbsent(anchor.frame, anchor)
                        }
                    },
                    onStep = { sample, done, total, _ ->
                        val now = System.nanoTime()
                        val updateUi = singleStep || done == total || now - lastUiNs >= LIVE_NS
                        withContext(Dispatchers.Main) {
                            mode.samples[sample.frame] = sample
                            if (updateUi) {
                                lastUiNs = now
                                mode.boxA = mode.boxA.copy(x = sample.ax, y = sample.ay)
                                mode.confidenceA = sample.confA
                                if (pointCount == 2) {
                                    mode.boxB = mode.boxB.copy(x = sample.bx, y = sample.by)
                                    mode.confidenceB = sample.confB
                                }
                                mode.syncLegacyPoints(media.width, media.height)
                                frame = sample.frame
                                mode.doneFrames = done
                                mode.totalFrames = total
                                mode.progress = done.toFloat() / total.coerceAtLeast(1)
                                if (!sample.valid) mode.lostFrame = sample.frame
                            }
                        }
                    },
                )
            }
            mode.sessionHandle = resultPair.first
            mode.sessionCache = resultPair.second
            mode.dirtyAnchor = false
            mode.progress = 1f
            if (mode.samples.isNotEmpty()) {
                val latest = mode.samples[frame]
                if (latest != null && !latest.valid) {
                    mode.message = AppText.get(R.string.track_motion_lost_at_frame, (latest.frame + 1).toString())
                } else {
                    mode.message = AppText.get(R.string.track_samples_ready, mode.samples.size.toString())
                }
            }
        } catch (_: CancellationException) {
            mode.message = AppText.get(R.string.track_motion_cancelled)
        } catch (_: LinkageError) {
            mode.message = AppText.get(R.string.track_motion_unavailable)
        } catch (e: Exception) {
            mode.message = app.absentmotion.i18n.failureText(AppText.get(R.string.track_motion_failed), e)
        } finally {
            mode.running = false
            mode.live = null
        }
    }
}

fun EditorState.applyTrackToNull(context: Context, mode: TrackMode) {
    if (mode.running || mode.samples.size < 2) return
    val document = scene
    val video = document.layer(mode.layerId) ?: return
    val media = video.mediaFill?.uri?.let(document::media) ?: return
    if (media.width <= 0 || media.height <= 0) return

    val rawSamples = mode.samples.values.sortedBy { it.frame }
    val processed = MotionTrackerEngine.postProcess(rawSamples, smooth = mode.smoothPath, minConfidence = 0.45f)
    val steps = processed.map { s ->
        val pts = if (mode.pointCount == 2) {
            listOf(Pt(s.ax * media.width - 0.5f, s.ay * media.height - 0.5f), Pt(s.bx * media.width - 0.5f, s.by * media.height - 0.5f))
        } else {
            listOf(Pt(s.ax * media.width - 0.5f, s.ay * media.height - 0.5f))
        }
        TrackStep(s.frame, pts)
    }

    val motion = document.motionOf(video, steps, media.width, media.height, Sim())
    if (motion.isEmpty()) {
        mode.message = AppText.get(R.string.track_motion_no_area)
        return
    }

    val f0 = steps.first().frame
    val anchorMediaPt = if (mode.pointCount == 2) {
        Pt(0.5f * (steps.first().points[0].x + steps.first().points[1].x), 0.5f * (steps.first().points[0].y + steps.first().points[1].y))
    } else {
        steps.first().points[0]
    }
    val anchor = document.videoToScene(video, f0, media.width, media.height)?.map(anchorMediaPt)
    if (anchor == null) {
        mode.message = AppText.get(R.string.track_motion_no_area)
        return
    }

    val existingTarget = mode.target?.let(document::layer)
    val targetId = existingTarget?.id ?: Layer.newId()
    val origin = existingTarget?.let { document.place(it, document.frameStart(f0)) }
        ?: Place(anchor.x, anchor.y, 0f, 0f, 1f, 1f, 0f)
    val apply = TrackApply(targetId, origin, rotateScale = mode.pointCount == 2)

    val prefix = AppText.get(R.string.track_null_prefix)
    val nextNum = (document.layers.mapNotNull { l ->
        if (l.kind == "nullobj" && l.label.startsWith("$prefix ")) l.label.removePrefix("$prefix ").toIntOrNull() else null
    }.maxOrNull() ?: 0) + 1
    val defaultLabel = "$prefix $nextNum"
    val targetLabel = existingTarget?.label?.ifEmpty { null } ?: defaultLabel

    var bakedKeyCount = 0
    edit { s ->
        if (s.layer(video.id) == null) return@edit s
        var next = s
        if (next.layer(targetId) == null) {
            next = next.add(trackNull(targetId, video, anchor, targetLabel))
        }
        next = next.withTrack(apply, motion)
        val bakedLayer = next.layer(targetId)
        val locKeys = bakedLayer?.node?.child("transform")?.child("location")?.keyframes?.size ?: 0
        bakedKeyCount = max(locKeys, motion.size)
        next
    }

    mode.apply = apply
    leaveDrawing()
    selectedId = targetId
    Toast.makeText(
        context,
        AppText.get(R.string.track_baked_toast, bakedKeyCount.toString(), targetLabel),
        Toast.LENGTH_SHORT,
    ).show()
}

private const val LIVE_NS = 50_000_000L
