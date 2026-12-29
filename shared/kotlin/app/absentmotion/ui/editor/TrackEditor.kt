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
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.TextAutoSize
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
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.PathEffect
import androidx.compose.ui.graphics.drawscope.DrawScope
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.layout.onSizeChanged
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.IntSize
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import app.absentmotion.R
import app.absentmotion.editor.EditorState
import app.absentmotion.editor.TrackMode
import app.absentmotion.editor.applyTrackToNull
import app.absentmotion.editor.clearTracking
import app.absentmotion.editor.leaveDrawing
import app.absentmotion.editor.runTrackDirection
import app.absentmotion.editor.setTrackPointCount
import app.absentmotion.editor.stopTracking
import app.absentmotion.editor.syncTrackUiToFrame
import app.absentmotion.editor.trackTargets
import app.absentmotion.editor.updateTrackBoxCenter
import app.absentmotion.editor.updateTrackBoxSize
import app.absentmotion.editor.videoToScene
import app.absentmotion.media.TrackBoxConfig
import app.absentmotion.model.Pt
import app.absentmotion.model.shownName
import app.absentmotion.platform.LocalContext
import app.absentmotion.ui.theme.Am
import app.absentmotion.ui.theme.Presence
import kotlin.math.abs

private val ConfidenceGreen = Color(0xFF34D399)
private val ConfidenceAmber = Color(0xFFFBBF24)
private val ConfidenceRed = Color(0xFFEF4444)

private fun confidenceColor(confidence: Float): Color = when {
    confidence >= 0.75f -> ConfidenceGreen
    confidence >= 0.45f -> ConfidenceAmber
    else -> ConfidenceRed
}

@Composable
internal fun TrackOverlay(state: EditorState, mode: TrackMode, modifier: Modifier) {
    var size by remember { mutableStateOf(IntSize.Zero) }
    val scene = state.scene
    val video = scene.layer(mode.layerId)
    val media = video?.mediaFill?.uri?.let(scene::media)

    LaunchedEffect(state.frame, mode.running, media?.width, media?.height) {
        val m = media ?: return@LaunchedEffect
        if (m.width > 0 && m.height > 0) {
            syncTrackUiToFrame(mode, state.frame, m.width, m.height)
        }
    }

    val viewFrame = {
        previewFrame(
            size.width.toFloat(), size.height.toFloat(), 0f,
            scene.width.toFloat(), scene.height.toFloat(),
            state.canvasZoom, state.canvasPan,
        )
    }
    val toScene = if (video != null && media != null && media.width > 0 && media.height > 0) {
        scene.videoToScene(video, state.frame, media.width, media.height)
    } else {
        null
    }

    val currentToScene by rememberUpdatedState(toScene)
    val currentView by rememberUpdatedState(viewFrame())
    val currentMedia by rememberUpdatedState(media)
    val currentFrame by rememberUpdatedState(state.frame)

    Canvas(
        modifier
            .onSizeChanged { size = it }
            .canvasNavigation(state, viewFrame)
            .pointerInput(mode) {
                awaitEachGesture {
                    val down = awaitFirstDown(requireUnconsumed = false)
                    if (mode.running) return@awaitEachGesture
                    val m = currentToScene ?: return@awaitEachGesture
                    val inverse = m.inverse() ?: return@awaitEachGesture
                    val frameInfo = currentMedia ?: return@awaitEachGesture
                    if (frameInfo.width <= 0 || frameInfo.height <= 0) return@awaitEachGesture
                    val (s, ox, oy) = currentView

                    fun uvToScreen(u: Float, v: Float): Offset {
                        val px = Pt(u * frameInfo.width - 0.5f, v * frameInfo.height - 0.5f)
                        return m.map(px).let { Offset(it.x * s + ox, it.y * s + oy) }
                    }

                    fun screenToUv(pt: Offset): Pair<Float, Float> {
                        val mp = inverse.map(Pt((pt.x - ox) / s, (pt.y - oy) / s))
                        val u = ((mp.x + 0.5f) / frameInfo.width).coerceIn(0f, 1f)
                        val v = ((mp.y + 0.5f) / frameInfo.height).coerceIn(0f, 1f)
                        return u to v
                    }

                    val boxes = if (mode.pointCount == 2) listOf(mode.boxA, mode.boxB) else listOf(mode.boxA)
                    val cornerReach = 26.dp.toPx()
                    val centerReach = 48.dp.toPx()

                    var resizeIndex = -1
                    var bestCornerDist = cornerReach
                    for (i in boxes.indices) {
                        val b = boxes[i]
                        val cornerScreen = uvToScreen((b.x + b.boxW * 0.5f).coerceIn(0f, 1f), (b.y + b.boxH * 0.5f).coerceIn(0f, 1f))
                        val d = (cornerScreen - down.position).getDistance()
                        if (d < bestCornerDist) {
                            bestCornerDist = d
                            resizeIndex = i
                        }
                    }

                    if (resizeIndex >= 0) {
                        down.consume()
                        while (true) {
                            val change = awaitPointerEvent().changes.firstOrNull { it.id == down.id } ?: break
                            if (!change.pressed || mode.running) break
                            val activeBox = if (resizeIndex == 0) mode.boxA else mode.boxB
                            val (cu, cv) = screenToUv(change.position)
                            val newW = abs(cu - activeBox.x) * 2f
                            val newH = abs(cv - activeBox.y) * 2f
                            updateTrackBoxSize(mode, resizeIndex, newW, newH)
                            change.consume()
                        }
                        return@awaitEachGesture
                    }

                    var dragIndex = -1
                    var bestCenterDist = centerReach
                    var grab = Offset.Zero
                    for (i in boxes.indices) {
                        val b = boxes[i]
                        val centerScreen = uvToScreen(b.x, b.y)
                        val delta = centerScreen - down.position
                        val d = delta.getDistance()
                        if (d < bestCenterDist) {
                            bestCenterDist = d
                            dragIndex = i
                            grab = delta
                        }
                    }

                    if (dragIndex < 0) return@awaitEachGesture
                    down.consume()

                    while (true) {
                        val change = awaitPointerEvent().changes.firstOrNull { it.id == down.id } ?: break
                        if (!change.pressed || mode.running) break
                        val (u, v) = screenToUv(change.position + grab)
                        updateTrackBoxCenter(mode, dragIndex, u, v, currentFrame, frameInfo.width, frameInfo.height)
                        change.consume()
                    }
                }
            },
    ) {
        val m = toScene ?: return@Canvas
        val frameInfo = media ?: return@Canvas
        if (frameInfo.width <= 0 || frameInfo.height <= 0) return@Canvas
        val (scale, dx, dy) = viewFrame()

        fun uvToScreen(u: Float, v: Float): Offset {
            val mp = Pt(u * frameInfo.width - 0.5f, v * frameInfo.height - 0.5f)
            return m.map(mp).let { Offset(it.x * scale + dx, it.y * scale + dy) }
        }

        // Draw subtle tracked path trail across sampled frames.
        if (mode.samples.size >= 2) {
            val sorted = mode.samples.values.sortedBy { it.frame }
            val pathA = Path()
            sorted.forEachIndexed { idx, s ->
                val p = uvToScreen(s.ax, s.ay)
                if (idx == 0) pathA.moveTo(p.x, p.y) else pathA.lineTo(p.x, p.y)
            }
            drawPath(pathA, Color.White.copy(alpha = 0.45f), style = Stroke(width = 1.5.dp.toPx()))
            if (mode.pointCount == 2) {
                val pathB = Path()
                sorted.forEachIndexed { idx, s ->
                    val p = uvToScreen(s.bx, s.by)
                    if (idx == 0) pathB.moveTo(p.x, p.y) else pathB.lineTo(p.x, p.y)
                }
                drawPath(pathB, Color.White.copy(alpha = 0.45f), style = Stroke(width = 1.5.dp.toPx()))
            }
        }

        val boxes = if (mode.pointCount == 2) {
            listOf(mode.boxA to mode.confidenceA, mode.boxB to mode.confidenceB)
        } else {
            listOf(mode.boxA to mode.confidenceA)
        }

        if (boxes.size == 2) {
            val a = uvToScreen(boxes[0].first.x, boxes[0].first.y)
            val b = uvToScreen(boxes[1].first.x, boxes[1].first.y)
            drawLine(Color.Black.copy(alpha = 0.65f), a, b, 3.dp.toPx())
            drawLine(Color.White.copy(alpha = 0.85f), a, b, 1.25.dp.toPx())
        }

        for ((box, conf) in boxes) {
            drawTrackerTarget(box, confidenceColor(conf), ::uvToScreen)
        }
    }
}

private fun DrawScope.drawTrackerTarget(
    box: TrackBoxConfig,
    tint: Color,
    uvToScreen: (Float, Float) -> Offset,
) {
    fun drawQuad(halfW: Float, halfH: Float, color: Color, widthPx: Float, dashed: Boolean = false) {
        val corners = listOf(
            uvToScreen((box.x - halfW).coerceIn(0f, 1f), (box.y - halfH).coerceIn(0f, 1f)),
            uvToScreen((box.x + halfW).coerceIn(0f, 1f), (box.y - halfH).coerceIn(0f, 1f)),
            uvToScreen((box.x + halfW).coerceIn(0f, 1f), (box.y + halfH).coerceIn(0f, 1f)),
            uvToScreen((box.x - halfW).coerceIn(0f, 1f), (box.y + halfH).coerceIn(0f, 1f)),
        )
        val path = Path().apply {
            moveTo(corners[0].x, corners[0].y)
            lineTo(corners[1].x, corners[1].y)
            lineTo(corners[2].x, corners[2].y)
            lineTo(corners[3].x, corners[3].y)
            close()
        }
        val effect = if (dashed) PathEffect.dashPathEffect(floatArrayOf(10f, 8f), 0f) else null
        drawPath(path, color, style = Stroke(width = widthPx, pathEffect = effect))
    }

    // Outer search region box
    drawQuad(box.searchW * 0.5f, box.searchH * 0.5f, Color.Black.copy(alpha = 0.45f), 2.5.dp.toPx(), dashed = true)
    drawQuad(box.searchW * 0.5f, box.searchH * 0.5f, tint.copy(alpha = 0.6f), 1.2.dp.toPx(), dashed = true)

    // Inner pattern box
    drawQuad(box.boxW * 0.5f, box.boxH * 0.5f, Color.Black.copy(alpha = 0.75f), 3.2.dp.toPx())
    drawQuad(box.boxW * 0.5f, box.boxH * 0.5f, tint, 1.6.dp.toPx())

    // Corner resize handle on bottom-right of pattern box
    val handle = uvToScreen((box.x + box.boxW * 0.5f).coerceIn(0f, 1f), (box.y + box.boxH * 0.5f).coerceIn(0f, 1f))
    drawCircle(Color.Black, 6.dp.toPx(), handle)
    drawCircle(tint, 4.2.dp.toPx(), handle)

    // Center crosshair
    val c = uvToScreen(box.x, box.y)
    val arm = 9.dp.toPx()
    drawLine(Color.Black, c - Offset(arm, 0f), c + Offset(arm, 0f), 3.dp.toPx())
    drawLine(Color.Black, c - Offset(0f, arm), c + Offset(0f, arm), 3.dp.toPx())
    drawLine(Color.White, c - Offset(arm, 0f), c + Offset(arm, 0f), 1.4.dp.toPx())
    drawLine(Color.White, c - Offset(0f, arm), c + Offset(0f, arm), 1.4.dp.toPx())
    drawCircle(tint, 3.dp.toPx(), c)
}

@Composable
internal fun TrackPanel(state: EditorState, mode: TrackMode) {
    app.absentmotion.ui.theme.ThemeFade.Hold(mode.running)
    val context = LocalContext.current
    val scope = rememberCoroutineScope()
    DisposableEffect(mode) {
        onDispose {
            mode.cancelFlag.set(true)
            mode.job?.cancel()
            mode.releaseSession()
        }
    }
    val idle = !mode.running

    Column(
        Modifier.fillMaxSize().padding(horizontal = 10.dp, vertical = 6.dp),
        verticalArrangement = Arrangement.spacedBy(5.dp),
    ) {
        // Row 1: Mode (1-Pt / 2-Pt) + Smooth Path toggle
        Row(Modifier.fillMaxWidth().height(34.dp), horizontalArrangement = Arrangement.spacedBy(6.dp), verticalAlignment = Alignment.CenterVertically) {
            Row(Modifier.weight(1f).fillMaxHeight().clip(RoundedCornerShape(6.dp)).background(Am.PanelInset).alpha(if (idle) 1f else DimAlpha)) {
                val oneOn = mode.pointCount == 1
                ModeSegment(stringResource(R.string.track_one_point), oneOn, idle && !oneOn, Modifier.weight(1f)) { state.setTrackPointCount(mode, 1) }
                ModeSegment(stringResource(R.string.track_two_point), !oneOn, idle && oneOn, Modifier.weight(1f)) { state.setTrackPointCount(mode, 2) }
            }
            val smoothOn = mode.smoothPath
            Box(
                Modifier
                    .fillMaxHeight()
                    .clip(RoundedCornerShape(6.dp))
                    .background(if (smoothOn) Am.FieldHi else Am.PanelInset)
                    .then(if (smoothOn) Modifier.border(1.dp, Am.Accent.copy(alpha = 0.7f), RoundedCornerShape(6.dp)) else Modifier)
                    .alpha(if (idle) 1f else DimAlpha)
                    .clickable(enabled = idle) { mode.smoothPath = !mode.smoothPath }
                    .padding(horizontal = 10.dp),
                contentAlignment = Alignment.Center,
            ) {
                Text(
                    stringResource(R.string.track_smooth_path),
                    color = if (smoothOn) Am.Accent else Am.OnDark,
                    fontSize = 11.sp,
                    maxLines = 1,
                )
            }
        }

        // Row 2: Target Null selector
        TargetChoice(state, mode, idle)

        // Row 3: Transport Controls (Track Back, Step -1, Step +1, Track Forward, Stop / Clear)
        Row(Modifier.fillMaxWidth().height(38.dp), horizontalArrangement = Arrangement.spacedBy(5.dp), verticalAlignment = Alignment.CenterVertically) {
            TransportButton("|<", idle, Modifier.weight(1f)) { state.runTrackDirection(context, mode, scope, forward = false, singleStep = false) }
            TransportButton(stringResource(R.string.track_step_back), idle, Modifier.weight(1.1f)) { state.runTrackDirection(context, mode, scope, forward = false, singleStep = true) }
            TransportButton(stringResource(R.string.track_step_forward), idle, Modifier.weight(1.1f)) { state.runTrackDirection(context, mode, scope, forward = true, singleStep = true) }
            TransportButton(">|", idle, Modifier.weight(1f)) { state.runTrackDirection(context, mode, scope, forward = true, singleStep = false) }
            if (mode.running) {
                TransportButton(stringResource(R.string.track_stop), true, Modifier.weight(1f), highlight = true) { state.stopTracking(mode) }
            } else {
                TransportButton(stringResource(R.string.track_clear), mode.samples.isNotEmpty(), Modifier.weight(1f)) { state.clearTracking(mode) }
            }
        }

        // Row 4: Live status / progress + Apply to Null + Done
        Row(Modifier.fillMaxWidth().weight(1f), verticalAlignment = Alignment.CenterVertically) {
            Box(Modifier.weight(1f).fillMaxHeight(), Alignment.CenterStart) {
                if (mode.running) {
                    Column {
                        Text(
                            stringResource(R.string.track_progress_frames, mode.doneFrames.toString(), mode.totalFrames.toString()),
                            color = Am.OnDark,
                            fontSize = 11.sp,
                            maxLines = 1,
                        )
                        LinearProgressIndicator(
                            progress = { mode.progress },
                            modifier = Modifier.fillMaxWidth().padding(top = 4.dp),
                            color = Am.Accent,
                        )
                    }
                } else {
                    Text(
                        mode.message.ifEmpty {
                            stringResource(if (mode.pointCount > 1) R.string.track_hint_two else R.string.track_hint_one)
                        },
                        color = if (mode.lostFrame != null) Am.Warning else Am.Caption,
                        fontSize = 11.sp,
                        lineHeight = 14.sp,
                        maxLines = 3,
                    )
                }
            }
            val canApply = idle && mode.samples.size >= 2
            Box(
                Modifier
                    .padding(start = 8.dp)
                    .height(36.dp)
                    .clip(RoundedCornerShape(6.dp))
                    .background(if (canApply) Am.Accent else Am.Button)
                    .alpha(if (canApply) 1f else DimAlpha)
                    .clickable(enabled = canApply) { state.applyTrackToNull(context, mode) }
                    .padding(horizontal = 12.dp),
                contentAlignment = Alignment.Center,
            ) {
                Text(
                    stringResource(R.string.track_apply_to_null),
                    color = if (canApply) Am.OnAccent else Am.OnDarkDim,
                    fontSize = 12.sp,
                    fontWeight = FontWeight.SemiBold,
                    maxLines = 1,
                )
            }
            ActionChip(stringResource(R.string.done), idle) { state.leaveDrawing() }
        }
    }
}

@Composable
private fun ModeSegment(text: String, active: Boolean, enabled: Boolean, modifier: Modifier, onClick: () -> Unit) {
    Box(
        modifier
            .fillMaxHeight()
            .padding(2.dp)
            .clip(RoundedCornerShape(5.dp))
            .background(if (active) Am.FieldHi else Color.Transparent)
            .clickable(enabled = enabled, onClick = onClick),
        contentAlignment = Alignment.Center,
    ) {
        Text(
            text,
            Modifier.padding(horizontal = 4.dp),
            color = if (active) Am.Accent else Am.OnDark,
            maxLines = 1,
            textAlign = TextAlign.Center,
            autoSize = TextAutoSize.StepBased(8.sp, 11.5.sp, 0.5.sp),
        )
    }
}

@Composable
private fun TransportButton(label: String, enabled: Boolean, modifier: Modifier, highlight: Boolean = false, onClick: () -> Unit) {
    Box(
        modifier
            .fillMaxHeight()
            .clip(RoundedCornerShape(6.dp))
            .background(if (highlight) Am.Warning.copy(alpha = 0.22f) else Am.Button)
            .alpha(if (enabled) 1f else DimAlpha)
            .clickable(enabled = enabled, onClick = onClick),
        contentAlignment = Alignment.Center,
    ) {
        Text(
            label,
            Modifier.padding(horizontal = 4.dp),
            color = if (highlight) Am.Warning else Am.OnDark,
            fontWeight = FontWeight.Medium,
            maxLines = 1,
            textAlign = TextAlign.Center,
            autoSize = TextAutoSize.StepBased(8.sp, 12.sp, 0.5.sp),
        )
    }
}

@Composable
internal fun <T> Choices(label: String, options: List<Pair<String, T>>, chosen: T, enabled: Boolean, onPick: (T) -> Unit) {
    Row(Modifier.fillMaxWidth().height(34.dp).alpha(if (enabled) 1f else DimAlpha), verticalAlignment = Alignment.CenterVertically) {
        Text(label, Modifier.width(72.dp).padding(end = 4.dp), color = Am.Caption, maxLines = 1, autoSize = TextAutoSize.StepBased(8.sp, 12.sp, 0.5.sp))
        Row(Modifier.weight(1f).fillMaxHeight().clip(RoundedCornerShape(6.dp)).background(Am.PanelInset)) {
            for ((text, value) in options) {
                val on = value == chosen
                Box(
                    Modifier.weight(1f).fillMaxHeight().padding(2.dp).clip(RoundedCornerShape(5.dp)).background(if (on) Am.FieldHi else Color.Transparent)
                        .clickable(enabled = enabled && !on) { onPick(value) },
                    Alignment.Center,
                ) { Text(text, Modifier.padding(horizontal = 2.dp), color = if (on) Am.Accent else Am.OnDark, maxLines = 1, textAlign = TextAlign.Center, autoSize = TextAutoSize.StepBased(8.sp, 12.sp, 0.5.sp)) }
            }
        }
    }
}

@Composable
private fun TargetChoice(state: EditorState, mode: TrackMode, enabled: Boolean) {
    var open by remember { mutableStateOf(false) }
    val video = state.scene.layer(mode.layerId)
    val targets = video?.let(state.scene::trackTargets).orEmpty()
    val chosen = mode.target?.let { id -> targets.firstOrNull { it.id == id } }
    Row(Modifier.fillMaxWidth().height(30.dp).alpha(if (enabled) 1f else DimAlpha), verticalAlignment = Alignment.CenterVertically) {
        Text(stringResource(R.string.apply_to), Modifier.width(64.dp).padding(end = 4.dp), color = Am.Caption, maxLines = 1, autoSize = TextAutoSize.StepBased(8.sp, 11.sp, 0.5.sp))
        Box(Modifier.weight(1f).fillMaxHeight().clip(RoundedCornerShape(6.dp)).background(Am.PanelInset).clickable(enabled = enabled) { open = true }.padding(horizontal = 10.dp), Alignment.CenterStart) {
            Text(chosen?.shownName() ?: stringResource(R.string.track_new_null), color = Am.OnDark, fontSize = 11.5.sp, maxLines = 1)
            Presence(open) {
                MenuPopup(DropOrRise, { open = false }) {
                    MenuRow(stringResource(R.string.track_new_null)) { mode.target = null; open = false }
                    for (layer in targets) MenuRow(layer.shownName()) { mode.target = layer.id; open = false }
                }
            }
        }
    }
}

@Composable
internal fun ActionChip(text: String, enabled: Boolean, onClick: () -> Unit) {
    Box(
        Modifier.padding(start = 8.dp).width(72.dp).height(36.dp).clip(RoundedCornerShape(6.dp)).background(Am.Button)
            .alpha(if (enabled) 1f else DimAlpha).clickable(enabled = enabled, onClick = onClick),
        Alignment.Center,
    ) { Text(text, Modifier.padding(horizontal = 4.dp), color = Am.Accent, maxLines = 1, autoSize = TextAutoSize.StepBased(9.sp, 13.sp, 0.5.sp)) }
}
