package app.absentmotion.ui.editor.panels

import app.absentmotion.audio.keepPitch
import app.absentmotion.audio.soundUri
import app.absentmotion.platform.PlatformFeatures
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.horizontalScroll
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
import androidx.compose.foundation.text.TextAutoSize
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Icon
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.alpha
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.selected
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import app.absentmotion.Feature
import app.absentmotion.R
import app.absentmotion.Risk
import app.absentmotion.RiskAsk
import app.absentmotion.Tier
import app.absentmotion.ai.AiAction
import app.absentmotion.ai.AiTools
import app.absentmotion.ai.reverseMark
import app.absentmotion.editor.EditorState
import app.absentmotion.editor.FlowPrepare
import app.absentmotion.editor.FlowPrepares
import app.absentmotion.editor.freezeFrame
import app.absentmotion.editor.retimeVideo
import app.absentmotion.editor.reverseRemap
import app.absentmotion.editor.turnOffRemap
import app.absentmotion.editor.turnOnRemap
import app.absentmotion.editor.setVideoSpeed
import app.absentmotion.editor.stretchEndToPlayhead
import app.absentmotion.export.Choice
import app.absentmotion.export.SmoothLevel
import app.absentmotion.model.FASTEST_SPEED
import app.absentmotion.model.FlowMotionBlur
import app.absentmotion.model.Layer
import app.absentmotion.model.RemapRef
import app.absentmotion.model.VideoTiming
import app.absentmotion.model.remapped
import app.absentmotion.model.SLOWEST_SPEED
import app.absentmotion.model.SpeedTicks
import app.absentmotion.model.TimeInterpolation
import app.absentmotion.model.flowMotionBlur
import app.absentmotion.model.flowQuality
import app.absentmotion.model.timeInterpolation
import app.absentmotion.model.withTimeInterpolationSettings
import app.absentmotion.model.isKeyframed
import app.absentmotion.model.normalSpeed
import app.absentmotion.model.layerSpeed
import app.absentmotion.model.mediaTimed
import app.absentmotion.model.rulerTick
import app.absentmotion.model.steppedSpeed
import app.absentmotion.model.tickSpeed
import app.absentmotion.platform.BackHandler
import app.absentmotion.ui.AppDialog
import app.absentmotion.ui.RiskDialog
import app.absentmotion.ui.editor.LocalEditorScope
import app.absentmotion.ui.editor.PanelIcons
import app.absentmotion.ui.export.ExportIcons
import app.absentmotion.ui.home.DialogPill
import kotlinx.coroutines.CoroutineScope
import app.absentmotion.ui.editor.effects.AiProgressDialog
import app.absentmotion.ui.theme.Am
import app.absentmotion.ui.theme.Swap
import app.absentmotion.ui.theme.animatedColor
import app.absentmotion.ui.theme.fadeBackground
import kotlin.math.roundToInt
import androidx.compose.runtime.SideEffect
import app.absentmotion.ui.HoldName

@Composable
fun SpeedPanel(state: EditorState, layer: Layer, modifier: Modifier = Modifier) {
    val context = LocalContext.current
    val scope = rememberCoroutineScope()
    val ai = remember(state, context, scope) { AiTools(context.applicationContext, state, scope) }
    val prepare = remember(context, state.engine) { FlowPrepares.forEngine(context.applicationContext, state.engine) }
    val video = layer.mediaFill?.video == true
    var tab by remember(layer.id) { mutableIntStateOf(if (layer.remapped && video) 2 else if (layer.node.child("speedMap")?.isKeyframed == true) 1 else 0) }
    var editing by remember(layer.id) { mutableStateOf<CurveEditTarget?>(null) }
    if (!layer.mediaTimed) {
        NormalSpeed(state, layer, ai, prepare, modifier)
        return
    }
    BackHandler(editing != null) { editing = null }
    Swap(editing != null, modifier, rise = 0.dp) {
        val target = editing
        if (target != null) SpeedCurveEditor(state, layer, target, { editing = null }, Modifier.fillMaxSize())
        else Column(Modifier.fillMaxSize()) {
            val locked = layer.remapped && video
            if (locked && tab != 2) SideEffect { tab = 2 }
            SpeedTabs(tab, if (video) 3 else 2, Modifier.padding(top = 8.dp).align(Alignment.CenterHorizontally), locked) { tab = it }
            Swap(tab, Modifier.fillMaxWidth().weight(1f), rise = 0.dp) {
                when (tab) {
                    1 -> CurvePresets(state, layer, prepare, Modifier.fillMaxSize()) { editing = it }
                    2 -> RemapTime(state, layer, prepare, Modifier.fillMaxSize())
                    else -> NormalSpeed(state, layer, ai, prepare, Modifier.fillMaxSize())
                }
            }
        }
    }
    AiProgressDialog(ai)
}

@Composable
private fun SpeedTabs(current: Int, count: Int, modifier: Modifier, locked: Boolean, choose: (Int) -> Unit) {
    Row(modifier.height(28.dp).clip(PanelShape).background(Am.Field)) {
        for (option in 0 until count) {
            val chosen = option == current
            val usable = !locked || option == 2
            Box(
                Modifier.width(92.dp).fillMaxHeight().alpha(if (usable) 1f else 0.35f).clip(PanelShape).fadeBackground(chosen, PanelDark)
                    .semantics { selected = chosen }.clickable(enabled = usable, role = Role.Tab) { choose(option) },
                Alignment.Center,
            ) {
                Text(stringResource(SpeedTabNames[option]), Modifier.padding(horizontal = 3.dp), color = animatedColor(if (chosen) Am.Accent else Am.OnDark),
                    maxLines = 1, softWrap = false, autoSize = TextAutoSize.StepBased(8.sp, 12.5.sp, 0.5.sp))
            }
        }
    }
}

private val SpeedTabNames = listOf(R.string.speed_normal, R.string.speed_curve, R.string.speed_remap)

@Composable
private fun RemapTime(state: EditorState, layer: Layer, prepare: FlowPrepare, modifier: Modifier) {
    if (!layer.remapped) {
        Column(modifier.padding(horizontal = 24.dp, vertical = 12.dp), Arrangement.spacedBy(12.dp), Alignment.CenterHorizontally) {
            Text(stringResource(R.string.remap_about), Modifier.weight(1f, fill = false), color = Am.OnDarkDim, textAlign = TextAlign.Center, autoSize = TextAutoSize.StepBased(9.sp, 13.sp, 0.5.sp))
            RampChip(stringResource(R.string.remap_turn_on), true, modifier = Modifier.height(36.dp)) { state.turnOnRemap() }
            SmoothChip(state, layer, prepare, Modifier.height(36.dp))
        }
        return
    }
    val local = (state.sampleMs - layer.startTime).coerceIn(0, (layer.endTime - layer.startTime).coerceAtLeast(0))
    val seconds = remember(layer.node, local) { (VideoTiming(layer).mediaMs(local.toDouble()) / 1000).toFloat() }
    val longest = ((layer.mediaFill?.let { state.scene.media(it.uri)?.duration } ?: 0L) / 1_000_000f).coerceAtLeast(seconds)
    val label = stringResource(R.string.remap_clip_time)
    Column(modifier.padding(top = 8.dp), Arrangement.spacedBy(8.dp)) {
        Text(label, Modifier.padding(horizontal = 15.dp), color = Am.OnDarkDim, fontSize = 12.sp)
        Row(Modifier.padding(horizontal = 15.dp).fillMaxWidth().height(48.dp), verticalAlignment = Alignment.CenterVertically) {
            EffectRuler(seconds, 1f / state.scene.fps, 0f, longest, true, {}, { v -> state.setNumber(RemapRef, v.coerceIn(0f, longest), "remap") }, state::endGesture,
                Modifier.weight(1f).fillMaxHeight(), null, state.settings.vibration)
            Box(
                Modifier.padding(start = 8.dp).width(88.dp).height(40.dp).clip(PanelShape).background(Am.Field)
                    .typeOnDoubleTap(role = Role.Button) { state.askNumber(label, seconds, "s", 0f, longest) { state.setNumber(RemapRef, it); state.endGesture() } }
                    .padding(horizontal = 8.dp),
                Alignment.CenterEnd,
            ) { Text(formatFixed(seconds, 2) + "s", color = Am.OnDark, fontSize = 13.sp, maxLines = 1) }
        }
        Row(Modifier.fillMaxWidth().height(34.dp).padding(horizontal = 15.dp), Arrangement.spacedBy(6.dp)) {
            RampChip(stringResource(R.string.remap_reverse), true) { state.reverseRemap() }
            RampChip(stringResource(R.string.remap_turn_off), true) { state.turnOffRemap() }
            SmoothChip(state, layer, prepare)
        }
    }
}

@Composable
private fun NormalSpeed(state: EditorState, layer: Layer, ai: AiTools, prepare: FlowPrepare, modifier: Modifier) {
    val timed = layer.mediaTimed
    val speed = remember(layer.node) { (if (timed) layer.normalSpeed() else layer.layerSpeed()).coerceIn(SLOWEST_SPEED, FASTEST_SPEED) }
    val inside = state.sampleMs in (layer.startTime + 1) until layer.endTime
    val before = state.sampleMs < layer.startTime
    val past = state.sampleMs > layer.endTime
    val usable = listOf(before, inside, inside, past)
    val held = remember { arrayOfNulls<Layer>(1) }
    val speedLabel = stringResource(R.string.a11y_speed)
    val secondsLabel = stringResource(R.string.speed_seconds)
    val video = layer.mediaFill?.video == true && ai.running == null
    Column(modifier.padding(top = 8.dp), Arrangement.spacedBy(8.dp)) {
        if (timed) RetimeButtons(state, usable, Modifier.padding(horizontal = 15.dp).fillMaxWidth().height(36.dp))
        Row(Modifier.padding(horizontal = 15.dp).fillMaxWidth().height(48.dp), verticalAlignment = Alignment.CenterVertically) {
            EffectRuler(rulerTick(speed).toFloat(), 1f, 1f, SpeedTicks.size.toFloat(), true,
                { held[0] = state.selected }, { tick -> held[0]?.let { state.setVideoSpeed(tickSpeed(tick.roundToInt()), it) } }, state::endGesture,
                Modifier.weight(1f).fillMaxHeight(), rulerTick(1f).toFloat(), state.settings.vibration)
            SpeedValue(speed, Modifier.padding(start = 8.dp).width(88.dp).height(40.dp)) {
                state.askNumber(speedLabel, speed, "x", SLOWEST_SPEED, FASTEST_SPEED) { v -> if (v != speed) state.selected?.let { state.setVideoSpeed(steppedSpeed(v), it); state.endGesture() } }
            }
        }
        StretchRow(state, layer, Modifier.padding(horizontal = 15.dp).fillMaxWidth().height(34.dp))
        if (timed) Row(Modifier.fillMaxWidth().height(34.dp).horizontalScroll(rememberScrollState()).padding(horizontal = 15.dp), Arrangement.spacedBy(6.dp)) {
            RampChip(stringResource(R.string.speed_reverse), video, layer.reverseMark != null) { state.playing = false; ai.apply(AiAction.Reverse) }
            RampChip(stringResource(R.string.speed_freeze_frame), inside, typed = true) { state.askNumber(secondsLabel, 2f, if (PlatformFeatures.desktop) "s" else "", 0.1f, 30f, confirm = true) { state.freezeFrame(it) } }
            RampChip(stringResource(R.string.speed_keep_pitch), layer.soundUri != null, layer.keepPitch) {
                state.editSelected { it.copy(node = it.node.with("keepPitch", if (it.keepPitch) null else "true")) }
            }
            SmoothChip(state, layer, prepare)
        }
    }
}

@Composable
internal fun SpeedValue(speed: Float, modifier: Modifier, onClick: (() -> Unit)?) {
    Row(
        modifier.clip(PanelShape).background(Am.Field).then(if (onClick != null) Modifier.typeOnDoubleTap(role = Role.Button, onType = onClick) else Modifier)
            .padding(horizontal = 8.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        PanelIcon(paceIcon(speed), Am.OnDark, size = 18.dp)
        Text(formatFixed(speed, 2) + "x", Modifier.weight(1f), color = Am.OnDark, fontSize = 13.sp, maxLines = 1, softWrap = false, textAlign = TextAlign.End)
    }
}

@Composable
internal fun RampChip(label: String, enabled: Boolean, active: Boolean = false, modifier: Modifier = Modifier, typed: Boolean = false, onClick: () -> Unit) {
    Box(modifier.fillMaxHeight().alpha(if (enabled) 1f else 0.35f).clip(RoundedCornerShape(4.dp)).background(if (active) Am.Accent else Am.Button)
        .then(if (typed && PlatformFeatures.desktop) Modifier.typeOnDoubleTap(enabled, onSelect = onClick, onType = onClick) else Modifier.clickable(enabled = enabled, onClick = onClick))
        .padding(horizontal = 8.dp), Alignment.Center) {
        Text(label, color = if (active) Am.OnAccent else Am.OnDark, maxLines = 1, softWrap = false, autoSize = TextAutoSize.StepBased(8.sp, 12.sp, 0.5.sp))
    }
}

@Composable
private fun RetimeButtons(state: EditorState, usable: List<Boolean>, modifier: Modifier) {
    Row(modifier, Arrangement.spacedBy(1.5.dp)) {
        val shown = (0..3).filter { usable[it] }.ifEmpty { (0..3).toList() }
        for (i in shown) {
            val first = i == shown.first()
            val last = i == shown.last()
            val shape = RoundedCornerShape(topStart = if (first) 4.dp else 0.dp, bottomStart = if (first) 4.dp else 0.dp, topEnd = if (last) 4.dp else 0.dp, bottomEnd = if (last) 4.dp else 0.dp)
            val name = stringResource(RetimeNames[i])
            Box(Modifier.weight(1f).fillMaxHeight().alpha(if (usable[i]) 1f else 0.35f)
                .clip(shape).background(Am.Button).clickable(enabled = usable[i], role = Role.Button) { state.retimeVideo(i < 2) }.semantics { contentDescription = name }, Alignment.Center) {
                RetimeGlyph(i, Modifier.size(23.dp))
                HoldName(name)
            }
        }
    }
}

private val RetimeNames = listOf(R.string.a11y_extend_start, R.string.a11y_trim_start, R.string.a11y_trim_end, R.string.a11y_extend_end)

internal fun paceIcon(speed: Float) = when {
    speed < 0.3f -> PanelIcons.Snail
    speed < 0.75f -> PanelIcons.Turtle
    speed < 1.5f -> PanelIcons.Walk
    speed < 4f -> PanelIcons.Rabbit
    speed < 20f -> PanelIcons.Horse
    else -> PanelIcons.Cheetah
}

@Composable
private fun RetimeGlyph(index: Int, modifier: Modifier) {
    Canvas(modifier) {
        val k = size.width / 24
        val start = index < 2
        val extend = index == 0 || index == 3
        fun p(x: Float, y: Float) = Offset((if (start) x else 24 - x) * k, y * k)
        val edge = if (extend) 1f else 12f
        drawLine(Am.OnDark, p(edge, 1f), p(edge, 23f), k, StrokeCap.Round)
        val left = if (extend) 4f else 1f
        val right = if (extend) 23f else 10f
        val box = Path().apply {
            moveTo(p(left, 6f).x, p(left, 6f).y); lineTo(p(right, 6f).x, p(right, 6f).y)
            lineTo(p(right, 18f).x, p(right, 18f).y); lineTo(p(left, 18f).x, p(left, 18f).y); close()
        }
        drawPath(box, Am.OnDark, style = Stroke(k))
        val dx = if (extend) 19f else 18f
        val diamond = Path().apply {
            val points = listOf(p(dx, 9f), p(dx + 1.7f, 12f), p(dx, 15f), p(dx - 1.7f, 12f))
            moveTo(points[0].x, points[0].y); points.drop(1).forEach { lineTo(it.x, it.y) }; close()
        }
        drawPath(diamond, Am.OnDark)
        val ax = if (extend) 8f else 6f
        drawLine(Am.OnDark, p(ax - 3f, 12f), p(ax + 2f, 12f), k)
        val tip = if (extend) ax - 3 else ax + 2
        drawLine(Am.OnDark, p(tip, 12f), p(tip + if (extend) 2 else -2, 10f), k)
        drawLine(Am.OnDark, p(tip, 12f), p(tip + if (extend) 2 else -2, 14f), k)
    }
}

@Composable
internal fun SmoothChip(state: EditorState, layer: Layer, prepare: FlowPrepare, modifier: Modifier = Modifier) {
    val mode = layer.timeInterpolation
    val blur = layer.flowMotionBlur
    var open by remember(layer.id) { mutableStateOf(false) }
    val scope = LocalEditorScope.current
    val video = layer.mediaFill?.video == true
    val label = when {
        mode == TimeInterpolation.OpticalFlow && blur != FlowMotionBlur.Off ->
            stringResource(R.string.speed_smooth_active_blur, stringResource(mode.shortLabel), stringResource(blur.shortLabel))
        mode.active -> stringResource(R.string.speed_smooth_active, stringResource(mode.shortLabel))
        else -> stringResource(R.string.speed_smooth)
    }
    RampChip(label, video, mode.active, modifier) { open = true }
    if (open) TimeInterpolationPicker(state, layer, prepare, scope) { open = false }
}

@Composable
private fun TimeInterpolationPicker(state: EditorState, layer: Layer, prepare: FlowPrepare, scope: CoroutineScope, close: () -> Unit) {
    var picked by remember(layer.id) { mutableStateOf(layer.timeInterpolation) }
    var quality by remember(layer.id) { mutableStateOf(layer.flowQuality) }
    var blur by remember(layer.id) { mutableStateOf(layer.flowMotionBlur) }
    var blurHelp by remember { mutableStateOf(false) }
    var riskAsk by remember { mutableStateOf<RiskAsk?>(null) }
    val qualityChoices = SmoothLevel.entries.map { level ->
        if (level == SmoothLevel.High) Tier.choice(level, Feature.FlowHigh) else Choice(level)
    }
    AppDialog(
        onDismissRequest = close,
        title = { Text(stringResource(R.string.time_interp_title), color = Am.OnDark, fontSize = 16.sp) },
        text = {
            Column(Modifier.fillMaxWidth().verticalScroll(rememberScrollState()), verticalArrangement = Arrangement.spacedBy(6.dp)) {
                Text(stringResource(R.string.time_interp_about), color = Am.OnDarkDim, fontSize = 12.sp)
                for (option in TimeInterpolation.entries) {
                    val chosen = option == picked
                    Box(
                        Modifier.fillMaxWidth().clip(RoundedCornerShape(4.dp)).background(if (chosen) Am.Accent else Am.Field)
                            .clickable { picked = option }
                            .padding(horizontal = 10.dp, vertical = 8.dp),
                    ) {
                        Column {
                            Text(stringResource(option.label), color = if (chosen) Am.OnAccent else Am.OnDark, fontSize = 13.sp)
                            Text(stringResource(option.help), color = if (chosen) Am.OnAccent else Am.OnDarkDim, fontSize = 11.sp)
                        }
                    }
                    if (option == TimeInterpolation.OpticalFlow && picked == TimeInterpolation.OpticalFlow) {
                        Column(
                            Modifier.fillMaxWidth().padding(top = 2.dp),
                            verticalArrangement = Arrangement.spacedBy(6.dp),
                        ) {
                            Text(
                                stringResource(R.string.export_quality),
                                color = Am.OnDark,
                                fontSize = 12.5.sp,
                                fontWeight = FontWeight.Medium,
                            )
                            Row(
                                Modifier.fillMaxWidth().height(34.dp).clip(RoundedCornerShape(8.dp))
                                    .background(Am.PreviewBg).padding(3.dp),
                                horizontalArrangement = Arrangement.spacedBy(2.dp),
                            ) {
                                for (choice in qualityChoices) {
                                    val level = choice.value
                                    val selected = level == quality
                                    val reason = choice.reason
                                    Box(
                                        Modifier.weight(1f).fillMaxHeight().clip(RoundedCornerShape(6.dp))
                                            .background(if (selected) Color.White else Color.Transparent)
                                            .semantics { this.selected = selected }
                                            .clickable(role = Role.RadioButton) {
                                                if (choice.risky && reason != null) {
                                                    if (!selected) {
                                                        riskAsk = RiskAsk(listOf(Risk(Feature.FlowHigh, reason))) {
                                                            quality = level
                                                        }
                                                    }
                                                } else {
                                                    quality = level
                                                }
                                            },
                                        Alignment.Center,
                                    ) {
                                        Row(
                                            Modifier.padding(horizontal = 4.dp),
                                            verticalAlignment = Alignment.CenterVertically,
                                            horizontalArrangement = Arrangement.spacedBy(3.dp),
                                        ) {
                                            if (choice.risky) {
                                                Icon(
                                                    ExportIcons.Warning,
                                                    null,
                                                    Modifier.size(13.dp),
                                                    tint = if (selected) Am.Accent else Am.Warning,
                                                )
                                            }
                                            Text(
                                                stringResource(level.label),
                                                color = if (selected) Am.Accent else Am.OnDark,
                                                fontSize = 12.sp,
                                                fontWeight = if (selected) FontWeight.SemiBold else FontWeight.Medium,
                                                maxLines = 1,
                                                softWrap = false,
                                                autoSize = TextAutoSize.StepBased(8.sp, 12.sp, 0.5.sp),
                                            )
                                        }
                                    }
                                }
                            }
                            Text(
                                stringResource(R.string.time_interp_quality_hint),
                                color = Am.OnDarkDim,
                                fontSize = 11.sp,
                                lineHeight = 14.sp,
                            )
                            Row(
                                Modifier.fillMaxWidth().padding(top = 2.dp),
                                horizontalArrangement = Arrangement.SpaceBetween,
                                verticalAlignment = Alignment.CenterVertically,
                            ) {
                                Text(
                                    stringResource(R.string.time_interp_motion_blur),
                                    color = Am.OnDark,
                                    fontSize = 12.5.sp,
                                    fontWeight = FontWeight.Medium,
                                )
                                Box(
                                    Modifier.size(22.dp).clip(CircleShape).background(Am.Panel)
                                        .clickable(role = Role.Button) { blurHelp = !blurHelp },
                                    Alignment.Center,
                                ) {
                                    Icon(
                                        ExportIcons.Help,
                                        stringResource(R.string.time_interp_motion_blur_a11y),
                                        Modifier.size(16.dp),
                                        tint = if (blurHelp) Am.Accent else Am.OnDarkDim,
                                    )
                                }
                            }
                            if (blurHelp) {
                                Box(
                                    Modifier.fillMaxWidth().clip(RoundedCornerShape(6.dp)).background(Am.PreviewBg)
                                        .padding(horizontal = 10.dp, vertical = 8.dp),
                                ) {
                                    Text(
                                        stringResource(R.string.time_interp_motion_blur_help),
                                        color = Am.OnDarkDim,
                                        fontSize = 11.sp,
                                        lineHeight = 15.sp,
                                    )
                                }
                            }
                            Row(
                                Modifier.fillMaxWidth().height(34.dp).clip(RoundedCornerShape(8.dp))
                                    .background(Am.PreviewBg).padding(3.dp),
                                horizontalArrangement = Arrangement.spacedBy(2.dp),
                            ) {
                                for (level in FlowMotionBlur.entries) {
                                    val selected = level == blur
                                    Box(
                                        Modifier.weight(1f).fillMaxHeight().clip(RoundedCornerShape(6.dp))
                                            .background(if (selected) Color.White else Color.Transparent)
                                            .semantics { this.selected = selected }
                                            .clickable(role = Role.RadioButton) { blur = level },
                                        Alignment.Center,
                                    ) {
                                        Text(
                                            stringResource(level.label),
                                            color = if (selected) Am.Accent else Am.OnDark,
                                            fontSize = 12.sp,
                                            fontWeight = if (selected) FontWeight.SemiBold else FontWeight.Medium,
                                            maxLines = 1,
                                            softWrap = false,
                                            autoSize = TextAutoSize.StepBased(8.sp, 12.sp, 0.5.sp),
                                        )
                                    }
                                }
                            }
                        }
                    }
                }
            }
        },
        confirmButton = {
            DialogPill(stringResource(R.string.ok), editor = true) {
                val updated = layer.withTimeInterpolationSettings(picked, quality, blur)
                if (picked != layer.timeInterpolation || quality != layer.flowQuality || blur != layer.flowMotionBlur) {
                    state.editSelected { it.withTimeInterpolationSettings(picked, quality, blur) }
                }
                close()
                if (picked == TimeInterpolation.OpticalFlow) {
                    if (!prepare.isReady(updated) && !prepare.isPreparing(updated)) {
                        prepare.start(updated, scope)
                    }
                } else if (prepare.running && prepare.layerId == layer.id) {
                    prepare.cancel()
                }
            }
        },
        dismissButton = { DialogPill(stringResource(R.string.cancel), primary = false, editor = true, onClick = close) },
        containerColor = Am.Field,
    )
    RiskDialog(riskAsk, Am.OnDark, Am.Warning, Am.Field) { chosen ->
        riskAsk = null
        chosen?.proceed?.invoke()
    }
}

@Composable
private fun StretchRow(state: EditorState, layer: Layer, modifier: Modifier) {
    val inside = state.sampleMs > layer.startTime && state.sampleMs < layer.endTime
    val past = state.sampleMs > layer.endTime
    val shrink = stringResource(R.string.a11y_shrink_end_to_playhead)
    val stretch = stringResource(R.string.a11y_stretch_end_to_playhead)
    Row(modifier, Arrangement.spacedBy(1.5.dp)) {
        StretchButton(shrink, inside, true, Modifier.weight(1f).fillMaxHeight()) { state.stretchEndToPlayhead() }
        StretchButton(stretch, past, false, Modifier.weight(1f).fillMaxHeight()) { state.stretchEndToPlayhead() }
    }
}

@Composable
private fun StretchButton(name: String, enabled: Boolean, inward: Boolean, modifier: Modifier, onClick: () -> Unit) {
    Box(modifier.alpha(if (enabled) 1f else 0.35f).clip(RoundedCornerShape(4.dp)).background(Am.Button)
        .clickable(enabled = enabled, role = Role.Button, onClick = onClick).semantics { contentDescription = name }, Alignment.Center) {
        Canvas(Modifier.size(23.dp)) {
            val k = size.width / 24
            fun p(x: Float, y: Float) = Offset(x * k, y * k)
            fun line(a: Offset, b: Offset) = drawLine(Am.OnDark, a, b, k, StrokeCap.Round)
            line(p(12f, 1f), p(12f, 23f))
            if (inward) {
                line(p(21f, 12f), p(15f, 12f))
                line(p(15f, 12f), p(17f, 10f))
                line(p(15f, 12f), p(17f, 14f))
            } else {
                line(p(3f, 12f), p(9f, 12f))
                line(p(9f, 12f), p(7f, 10f))
                line(p(9f, 12f), p(7f, 14f))
            }
        }
        HoldName(name)
    }
}
