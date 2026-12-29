package app.absentmotion.ui.editor

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.gestures.awaitEachGesture
import androidx.compose.foundation.gestures.awaitFirstDown
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.alpha
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.drawscope.DrawScope
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.layout.onSizeChanged
import androidx.compose.ui.platform.LocalViewConfiguration
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.IntSize
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import app.absentmotion.R
import app.absentmotion.editor.EditorState
import app.absentmotion.editor.HeadLockStatus
import app.absentmotion.editor.HeadTrackMode
import app.absentmotion.editor.HeadTrackModeKind
import app.absentmotion.editor.applyHeadTracking
import app.absentmotion.editor.detectHeadsAtFrame
import app.absentmotion.editor.runHeadTracking
import app.absentmotion.editor.stopHeadTracking
import app.absentmotion.editor.videoToScene
import app.absentmotion.media.HeadFace
import app.absentmotion.model.Pt
import app.absentmotion.platform.LocalContext
import app.absentmotion.ui.editor.panels.ThinSlider
import app.absentmotion.ui.theme.Am
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import kotlin.math.max
import kotlin.math.min
import kotlin.math.roundToInt
import kotlin.math.sqrt

private val ColorLocked = Color(0xFF2EE58A)
private val ColorBridge = Color(0xFF22D3EE)
private val ColorCoasting = Color(0xFFF59E0B)
private val ColorLost = Color(0xFFEF4444)

private fun statusColor(status: HeadLockStatus): Color = when (status) {
    HeadLockStatus.FaceLocked -> ColorLocked
    HeadLockStatus.FlowBridge -> ColorBridge
    HeadLockStatus.Coasting -> ColorCoasting
    HeadLockStatus.Lost -> ColorLost
    HeadLockStatus.Idle -> Color.White
}

@Composable
internal fun HeadTrackOverlay(state: EditorState, mode: HeadTrackMode, modifier: Modifier) {
    val context = LocalContext.current
    val viewConfig = LocalViewConfiguration.current
    var size by remember { mutableStateOf(IntSize.Zero) }
    val scene = state.scene
    val scale = if (size.width == 0) 1f else min(size.width.toFloat() / scene.width, size.height.toFloat() / scene.height)
    val dx = (size.width - scene.width * scale) / 2f
    val dy = (size.height - scene.height * scale) / 2f
    val video = scene.layer(mode.layerId)
    val media = video?.mediaFill?.uri?.let(scene::media)
    val toScene = if (video != null && media != null) scene.videoToScene(video, state.frame, media.width, media.height) else null
    val current by rememberUpdatedState(toScene)
    val view by rememberUpdatedState(Triple(scale, dx, dy))
    val mediaSize by rememberUpdatedState((media?.width ?: 1) to (media?.height ?: 1))
    var dragBox by remember { mutableStateOf<Pair<Offset, Offset>?>(null) }

    LaunchedEffect(mode, state.frame, mode.running) {
        if (mode.running || mode.trackedCount > 0 || mode.facesFrame == state.frame) return@LaunchedEffect
        delay(120)
        state.detectHeadsAtFrame(context, mode, state.frame)
    }

    Canvas(
        modifier.onSizeChanged { size = it }.pointerInput(mode) {
            awaitEachGesture {
                val down = awaitFirstDown(requireUnconsumed = false)
                if (mode.running) return@awaitEachGesture
                down.consume()
                val start = down.position
                var last = start
                var dragging = false
                val slop = viewConfig.touchSlop
                while (true) {
                    val event = awaitPointerEvent()
                    val change = event.changes.firstOrNull { it.id == down.id } ?: break
                    if (!change.pressed) break
                    last = change.position
                    if (!dragging && (last - start).getDistance() > slop) dragging = true
                    if (dragging) dragBox = start to last
                    change.consume()
                }
                dragBox = null
                val inverse = current?.inverse() ?: return@awaitEachGesture
                val (s, ox, oy) = view
                val (mw, mh) = mediaSize
                if (mw <= 0 || mh <= 0) return@awaitEachGesture

                if (!dragging) {
                    val pt = inverse.map(Pt((start.x - ox) / s, (start.y - oy) / s))
                    val nx = pt.x / mw
                    val ny = pt.y / mh
                    val picked = mode.faces.filter {
                        nx in (it.x - it.w * 0.15f)..(it.x + it.w * 1.15f) &&
                            ny in (it.y - it.h * 0.15f)..(it.y + it.h * 1.15f)
                    }.minByOrNull { (it.headX - nx) * (it.headX - nx) + (it.headY - ny) * (it.headY - ny) }
                    if (picked != null) {
                        mode.selectedBox = picked
                        mode.status = HeadLockStatus.FaceLocked
                        mode.samples.clear()
                        mode.trackedCount = 0
                        mode.message = ""
                    }
                } else {
                    val corners = listOf(start, last, Offset(start.x, last.y), Offset(last.x, start.y)).map {
                        val p = inverse.map(Pt((it.x - ox) / s, (it.y - oy) / s))
                        Pt((p.x / mw).coerceIn(0f, 1f), (p.y / mh).coerceIn(0f, 1f))
                    }
                    val left = corners.minOf { it.x }
                    val top = corners.minOf { it.y }
                    val right = corners.maxOf { it.x }
                    val bottom = corners.maxOf { it.y }
                    val bw = right - left
                    val bh = bottom - top
                    if (bw * mw >= 8f && bh * mh >= 8f) {
                        mode.selectedBox = HeadFace(
                            x = left, y = top, w = bw, h = bh,
                            headX = left + bw * 0.5f, headY = top + bh * 0.5f,
                            headSize = sqrt(bw * bh), rollDeg = 0f, confidence = 1f,
                            hasLandmarks = false,
                        )
                        mode.status = HeadLockStatus.FlowBridge
                        mode.samples.clear()
                        mode.trackedCount = 0
                        mode.message = ""
                    }
                }
            }
        },
    ) {
        val m = toScene ?: return@Canvas
        val frameMedia = media ?: return@Canvas
        val mw = frameMedia.width.toFloat()
        val mh = frameMedia.height.toFloat()
        fun screen(nx: Float, ny: Float): Offset =
            m.map(Pt(nx * mw, ny * mh)).let { Offset(it.x * scale + dx, it.y * scale + dy) }

        val activeSample = if (!mode.running) mode.samples[state.frame] else null
        val activeBox = mode.liveBox ?: activeSample?.box ?: mode.selectedBox
        val activeStatus = when {
            mode.liveBox != null -> mode.status
            activeSample != null -> when (activeSample.source) {
                app.absentmotion.media.HeadTrackSource.FaceLocked -> HeadLockStatus.FaceLocked
                app.absentmotion.media.HeadTrackSource.FlowBridge -> HeadLockStatus.FlowBridge
                app.absentmotion.media.HeadTrackSource.Coasting -> HeadLockStatus.Coasting
                app.absentmotion.media.HeadTrackSource.Lost -> HeadLockStatus.Lost
            }
            mode.selectedBox != null -> mode.status
            else -> HeadLockStatus.Idle
        }

        if (!mode.running && mode.trackedCount == 0 && mode.facesFrame == state.frame) {
            for (face in mode.faces) {
                if (face === activeBox) continue
                val pts = listOf(
                    screen(face.x, face.y),
                    screen(face.x + face.w, face.y),
                    screen(face.x + face.w, face.y + face.h),
                    screen(face.x, face.y + face.h),
                )
                drawCornerBrackets(pts, Color.White.copy(alpha = 0.72f), 2.dp.toPx())
            }
        }

        if (activeBox != null) {
            val pts = listOf(
                screen(activeBox.x, activeBox.y),
                screen(activeBox.x + activeBox.w, activeBox.y),
                screen(activeBox.x + activeBox.w, activeBox.y + activeBox.h),
                screen(activeBox.x, activeBox.y + activeBox.h),
            )
            val tint = statusColor(activeStatus)
            drawCornerBrackets(pts, tint, 2.6.dp.toPx())
            val center = screen(activeBox.headX, activeBox.headY)
            val arm = 8.dp.toPx()
            drawLine(Color.Black, center - Offset(arm, 0f), center + Offset(arm, 0f), 3.6.dp.toPx(), StrokeCap.Round)
            drawLine(Color.Black, center - Offset(0f, arm), center + Offset(0f, arm), 3.6.dp.toPx(), StrokeCap.Round)
            drawLine(tint, center - Offset(arm, 0f), center + Offset(arm, 0f), 1.8.dp.toPx(), StrokeCap.Round)
            drawLine(tint, center - Offset(0f, arm), center + Offset(0f, arm), 1.8.dp.toPx(), StrokeCap.Round)
        }

        dragBox?.let { (a, b) ->
            val l = min(a.x, b.x)
            val t = min(a.y, b.y)
            val r = max(a.x, b.x)
            val bt = max(a.y, b.y)
            drawCornerBrackets(listOf(Offset(l, t), Offset(r, t), Offset(r, bt), Offset(l, bt)), ColorBridge, 2.4.dp.toPx())
        }
    }
}

private fun DrawScope.drawCornerBrackets(corners: List<Offset>, color: Color, strokePx: Float) {
    if (corners.size != 4) return
    val frac = 0.26f
    for (i in 0..3) {
        val c = corners[i]
        val prev = corners[(i + 3) % 4]
        val next = corners[(i + 1) % 4]
        val p1 = c + (prev - c) * frac
        val p2 = c + (next - c) * frac
        drawLine(Color.Black.copy(alpha = 0.7f), p1, c, strokePx + 2.dp.toPx(), StrokeCap.Round)
        drawLine(Color.Black.copy(alpha = 0.7f), c, p2, strokePx + 2.dp.toPx(), StrokeCap.Round)
        drawLine(color, p1, c, strokePx, StrokeCap.Round)
        drawLine(color, c, p2, strokePx, StrokeCap.Round)
    }
}

@Composable
internal fun HeadTrackPanel(state: EditorState, mode: HeadTrackMode) {
    app.absentmotion.ui.theme.ThemeFade.Hold(mode.running)
    val context = LocalContext.current
    val scope = rememberCoroutineScope()
    DisposableEffect(mode) { onDispose { state.stopHeadTracking(mode) } }
    val idle = !mode.running

    Column(
        Modifier.fillMaxSize().verticalScroll(rememberScrollState()).padding(horizontal = 12.dp, vertical = 8.dp),
        verticalArrangement = Arrangement.spacedBy(7.dp),
    ) {
        // Mode tabs: Head Lock | Bake to Null
        Row(Modifier.fillMaxWidth().height(32.dp).clip(RoundedCornerShape(7.dp)).background(Am.PanelInset).padding(2.dp)) {
            ModeTab(
                stringResource(R.string.head_track_mode_lock),
                mode.kind == HeadTrackModeKind.HeadLock,
                idle,
                Modifier.weight(1f),
            ) { mode.kind = HeadTrackModeKind.HeadLock }
            ModeTab(
                stringResource(R.string.head_track_mode_null),
                mode.kind == HeadTrackModeKind.BakeToNull,
                idle,
                Modifier.weight(1f),
            ) { mode.kind = HeadTrackModeKind.BakeToNull }
        }

        // Controls row: Track Back / Track Forward / Re-detect / Apply (or Stop + progress)
        if (mode.running) {
            Row(Modifier.fillMaxWidth().height(40.dp), verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                StatusDot(mode.status)
                Column(Modifier.weight(1f)) {
                    Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.SpaceBetween) {
                        Text(statusLabel(mode.status), color = statusColor(mode.status), fontSize = 11.5.sp, maxLines = 1)
                        Text(stringResource(R.string.head_track_tracking, (mode.progress * 100).roundToInt().toString()), color = Am.OnDark, fontSize = 11.5.sp, maxLines = 1)
                    }
                    LinearProgressIndicator(progress = { mode.progress }, Modifier.fillMaxWidth().padding(top = 5.dp), color = statusColor(mode.status))
                }
                HeadActionPill(stringResource(R.string.head_track_stop), true, accent = false) { state.stopHeadTracking(mode) }
            }
        } else {
            Row(Modifier.fillMaxWidth().height(36.dp), horizontalArrangement = Arrangement.spacedBy(6.dp), verticalAlignment = Alignment.CenterVertically) {
                val canTrack = mode.selectedBox != null || mode.faces.isNotEmpty()
                HeadActionPill(stringResource(R.string.head_track_back), canTrack, Modifier.weight(1f)) {
                    state.runHeadTracking(context, mode, forward = false, scope = scope)
                }
                HeadActionPill(stringResource(R.string.head_track_forward), canTrack, Modifier.weight(1f)) {
                    state.runHeadTracking(context, mode, forward = true, scope = scope)
                }
                HeadActionPill(stringResource(R.string.head_track_redetect), !mode.looking, Modifier.weight(0.95f)) {
                    scope.launch {
                        mode.samples.clear()
                        mode.trackedCount = 0
                        state.detectHeadsAtFrame(context, mode, state.frame)
                    }
                }
                HeadActionPill(stringResource(R.string.head_track_apply), mode.trackedCount > 0, Modifier.weight(0.9f), accent = true) {
                    state.applyHeadTracking(context, mode)
                }
            }
        }

        // Smoothness slider
        Row(Modifier.fillMaxWidth().height(30.dp), verticalAlignment = Alignment.CenterVertically) {
            Text(stringResource(R.string.head_track_smoothness), Modifier.width(82.dp), color = Am.Caption, fontSize = 11.5.sp, maxLines = 1)
            ThinSlider(mode.smoothness, { mode.smoothness = it }, Modifier.weight(1f), enabled = idle)
            Text("${(mode.smoothness * 100).roundToInt()}%", Modifier.width(38.dp), color = Am.OnDark, fontSize = 11.5.sp, textAlign = TextAlign.End, maxLines = 1)
        }

        // Option toggles
        Row(Modifier.fillMaxWidth().height(30.dp), horizontalArrangement = Arrangement.spacedBy(6.dp), verticalAlignment = Alignment.CenterVertically) {
            OptionChip(stringResource(R.string.head_track_scale_lock), mode.lockScale, idle, Modifier.weight(1f)) {
                mode.lockScale = !mode.lockScale
            }
            OptionChip(stringResource(R.string.head_track_tilt_lock), mode.lockRotation, idle, Modifier.weight(1f)) {
                mode.lockRotation = !mode.lockRotation
            }
            if (mode.kind == HeadTrackModeKind.HeadLock) {
                OptionChip(stringResource(R.string.head_track_auto_zoom), mode.autoZoom, idle, Modifier.weight(1.45f)) {
                    mode.autoZoom = !mode.autoZoom
                }
            }
        }

        // Status / Hint line
        Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(6.dp)) {
            if (mode.selectedBox != null || mode.trackedCount > 0) StatusDot(mode.status)
            val statusText = when {
                mode.looking -> stringResource(R.string.face_tracking_looking)
                mode.message.isNotEmpty() -> mode.message
                mode.trackedCount > 0 -> "${statusLabel(mode.status)} • ${mode.trackedCount}f"
                mode.faces.isEmpty() && mode.facesFrame == state.frame -> stringResource(R.string.head_track_hint_none)
                else -> stringResource(R.string.head_track_hint_tap)
            }
            val statusColorText = when (mode.status) {
                HeadLockStatus.Lost -> ColorLost
                HeadLockStatus.Coasting -> ColorCoasting
                else -> Am.Caption
            }
            Text(statusText, color = statusColorText, fontSize = 11.sp, maxLines = 2, lineHeight = 14.sp)
        }
    }
}

@Composable
private fun ModeTab(label: String, selected: Boolean, enabled: Boolean, modifier: Modifier, onClick: () -> Unit) {
    Box(
        modifier.fillMaxHeight().clip(RoundedCornerShape(5.dp))
            .background(if (selected) Am.FieldHi else Color.Transparent)
            .alpha(if (enabled) 1f else DimAlpha)
            .clickable(enabled = enabled && !selected, onClick = onClick),
        Alignment.Center,
    ) {
        Text(label, color = if (selected) Am.Accent else Am.OnDark, fontSize = 12.sp, maxLines = 1)
    }
}

@Composable
private fun HeadActionPill(label: String, enabled: Boolean, modifier: Modifier = Modifier, accent: Boolean = false, onClick: () -> Unit) {
    Box(
        modifier.fillMaxHeight().clip(RoundedCornerShape(6.dp))
            .background(if (accent && enabled) Am.Accent else Am.Button)
            .alpha(if (enabled) 1f else DimAlpha)
            .clickable(enabled = enabled, onClick = onClick)
            .padding(horizontal = 6.dp),
        Alignment.Center,
    ) {
        Text(
            label,
            color = if (accent && enabled) Color.Black else Am.Accent,
            fontSize = 11.5.sp,
            maxLines = 1,
            autoSize = androidx.compose.foundation.text.TextAutoSize.StepBased(8.sp, 11.5.sp, 0.5.sp),
        )
    }
}

@Composable
private fun OptionChip(label: String, active: Boolean, enabled: Boolean, modifier: Modifier, onClick: () -> Unit) {
    val shape = RoundedCornerShape(6.dp)
    Box(
        modifier.fillMaxHeight().clip(shape)
            .background(if (active) Am.FieldHi else Am.PanelInset)
            .then(if (active) Modifier.border(1.dp, Am.Accent.copy(alpha = 0.65f), shape) else Modifier)
            .alpha(if (enabled) 1f else DimAlpha)
            .clickable(enabled = enabled, onClick = onClick)
            .padding(horizontal = 6.dp),
        Alignment.Center,
    ) {
        Text(
            label,
            color = if (active) Am.Accent else Am.Caption,
            fontSize = 10.5.sp,
            maxLines = 1,
            autoSize = androidx.compose.foundation.text.TextAutoSize.StepBased(7.5.sp, 10.5.sp, 0.5.sp),
        )
    }
}

@Composable
private fun StatusDot(status: HeadLockStatus) {
    Box(Modifier.size(8.dp).clip(CircleShape).background(statusColor(status)))
}

@Composable
private fun statusLabel(status: HeadLockStatus): String = when (status) {
    HeadLockStatus.FaceLocked -> stringResource(R.string.head_track_status_locked)
    HeadLockStatus.FlowBridge -> stringResource(R.string.head_track_status_bridge)
    HeadLockStatus.Coasting -> stringResource(R.string.head_track_status_coasting)
    HeadLockStatus.Lost -> stringResource(R.string.head_track_status_lost)
    HeadLockStatus.Idle -> stringResource(R.string.head_track_title)
}
