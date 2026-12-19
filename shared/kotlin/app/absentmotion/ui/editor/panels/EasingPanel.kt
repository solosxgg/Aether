package app.absentmotion.ui.editor.panels

import android.widget.Toast
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.combinedClickable
import androidx.compose.foundation.gestures.awaitEachGesture
import androidx.compose.foundation.gestures.awaitFirstDown
import androidx.compose.foundation.gestures.drag
import androidx.compose.foundation.interaction.MutableInteractionSource
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxScope
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ColumnScope
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.BasicTextField
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.alpha
import androidx.compose.ui.draw.clip
import androidx.compose.ui.draw.clipToBounds
import androidx.compose.ui.draw.drawBehind
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.PathEffect
import androidx.compose.ui.graphics.SolidColor
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.StrokeJoin
import androidx.compose.ui.graphics.TransformOrigin
import androidx.compose.ui.graphics.drawscope.DrawScope
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.graphics.drawscope.scale
import androidx.compose.ui.hapticfeedback.HapticFeedbackType
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.layout.onSizeChanged
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalHapticFeedback
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.IntOffset
import androidx.compose.ui.unit.IntRect
import androidx.compose.ui.unit.IntSize
import androidx.compose.ui.unit.LayoutDirection
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.compose.ui.window.Popup
import androidx.compose.ui.window.PopupPositionProvider
import androidx.compose.ui.window.PopupProperties
import app.absentmotion.R
import app.absentmotion.editor.EditorPanel
import app.absentmotion.editor.EditorState
import app.absentmotion.editor.applyCurrentCurveToAll
import app.absentmotion.editor.canApplyCurveToAll
import app.absentmotion.editor.canPasteCurve
import app.absentmotion.editor.copyCurve
import app.absentmotion.editor.easing
import app.absentmotion.editor.gotoStretch
import app.absentmotion.editor.hasStretch
import app.absentmotion.editor.keyLayer
import app.absentmotion.editor.pasteCurve
import app.absentmotion.editor.setEasing
import app.absentmotion.engine.NativeEngine
import app.absentmotion.model.Easing
import app.absentmotion.model.EasingCatalog
import app.absentmotion.model.EasingHandle
import app.absentmotion.model.handles
import app.absentmotion.model.reversed
import app.absentmotion.ui.AppDialog
import app.absentmotion.ui.HoldName
import app.absentmotion.ui.adaptive.deskLayout
import app.absentmotion.ui.editor.PanelIcons
import app.absentmotion.ui.editor.deskSp
import app.absentmotion.ui.home.DialogPill
import app.absentmotion.ui.theme.Am
import app.absentmotion.ui.theme.Presence
import app.absentmotion.ui.theme.pressShape
import app.absentmotion.ui.theme.presence
import app.absentmotion.ui.theme.withUiFont
import app.absentmotion.ui.tutorial.tutorialTarget
import kotlin.math.abs
import kotlin.math.ceil
import kotlin.math.hypot
import kotlin.math.roundToInt

private val GraphBg get() = Am.Chosen
private val PresetTile get() = Am.Button
private val NavButton get() = Am.Field
private val CaptionColour get() = Am.Caption
private val Yellow get() = Am.Gold
private val TileShape = RoundedCornerShape(6.dp)
private val PillShape = RoundedCornerShape(5.dp)
private const val HANDLE_KEY = "easing-handle"
private const val SAMPLES = 201
private const val SPACING_DOTS = 18
private const val DIM = 0.35f
private const val MAX_PAUSE = 0.85f
private const val SNAP_X = 0.028f
private const val SNAP_MIRROR = 0.042f

@Composable
internal fun EasingPanel(state: EditorState, modifier: Modifier = Modifier) {
    val easing = state.easing
    if (easing == null) {
        LaunchedEffect(Unit) { state.easingOpen = false }
        Box(modifier)
        return
    }
    val context = LocalContext.current
    val family = EasingCatalog.familyOf(easing)
    val basic = easing.type == "linear" || easing.type == "cubicBezier"
    val isSpeedPanel = state.panel == EditorPanel.Speed
    var lockOvershoot by remember { mutableStateOf(false) }
    var disableOvershoot by remember(easing.type) { mutableStateOf(false) }
    var loopControls by remember(easing.type) { mutableStateOf(false) }
    var speedMode by remember { mutableStateOf(false) }
    var mirrorHandles by remember { mutableStateOf(false) }
    var savedTab by remember { mutableStateOf(false) }
    var showNumericDialog by remember { mutableStateOf(false) }
    var showSaveDialog by remember { mutableStateOf(false) }
    var editingSaved by remember { mutableStateOf<NamedCurve?>(null) }
    var savedCurves by remember { mutableStateOf(SavedCurveStore.load(context)) }
    val requiresOvershoot = easing.type == "cubicBezier" && (
        (easing.p.getOrNull(1) ?: 0f) < 0f || (easing.p.getOrNull(1) ?: 0f) > 1f ||
            (easing.p.getOrNull(3) ?: 1f) < 0f || (easing.p.getOrNull(3) ?: 1f) > 1f
        )
    val overshoot = !isSpeedPanel && basic && !disableOvershoot && (state.overshoot || requiresOvershoot || lockOvershoot)
    LaunchedEffect(overshoot) { lockOvershoot = overshoot }
    LaunchedEffect(basic) { if (!basic && speedMode) speedMode = false }

    val bezier = remember(easing, basic) { if (basic) CurveMath.normalizeBezier(easing) else null }

    Row(modifier.background(Am.Field)) {
        LeftColumn(
            state = state,
            easing = easing,
            basic = basic,
            isSpeedPanel = isSpeedPanel,
            overshoot = overshoot,
            mirrorHandles = mirrorHandles,
            loopControls = loopControls,
            toggleLoopControls = { loopControls = !loopControls },
            toggleMirror = { mirrorHandles = !mirrorHandles },
            toggleOvershoot = {
                state.overshoot = !overshoot
                disableOvershoot = overshoot
                lockOvershoot = !overshoot
            },
            openSave = { showSaveDialog = true },
            modifier = Modifier.weight(168f).fillMaxHeight(),
        )
        Graph(
            state = state,
            easing = easing,
            basic = basic,
            bezier = bezier,
            isSpeedPanel = isSpeedPanel,
            overshoot = overshoot,
            speedMode = speedMode && basic,
            mirrorHandles = mirrorHandles && basic,
            loopControls = loopControls,
            onToggleSpeed = { speedMode = it },
            onOpenNumeric = { showNumericDialog = true },
            openLoopControls = { loopControls = true },
            modifier = Modifier.weight(575f).fillMaxHeight().tutorialTarget("easing_graph".takeIf { deskLayout }),
        )
        Presets(
            state = state,
            easing = easing,
            bezier = bezier,
            family = family,
            isSpeedPanel = isSpeedPanel,
            savedTab = savedTab,
            savedCurves = savedCurves,
            onSelectTab = { savedTab = it },
            onOpenSave = { showSaveDialog = true },
            onEditSaved = { editingSaved = it },
            modifier = Modifier.weight(169f).fillMaxHeight(),
        )
        Families(state, family, Modifier.weight(168f).fillMaxHeight())
    }

    if (showNumericDialog && bezier != null) {
        CurveNumericDialog(
            initial = bezier,
            allowOvershoot = !isSpeedPanel,
            onDismiss = { showNumericDialog = false },
            onApply = { x1, y1, x2, y2 ->
                val yLo = if (isSpeedPanel) 0f else CurveMath.Y_MIN
                val yHi = if (isSpeedPanel) 1f else CurveMath.Y_MAX
                val next = Easing(
                    "cubicBezier",
                    listOf(x1.coerceIn(0f, 1f), y1.coerceIn(yLo, yHi), x2.coerceIn(0f, 1f), y2.coerceIn(yLo, yHi)),
                    easing.prefixes,
                )
                state.setEasing(next)
                showNumericDialog = false
            },
        )
    }

    if (showSaveDialog && bezier != null) {
        val defaultName = stringResource(
            R.string.easing_curve_default_name,
            SavedCurveStore.nextDefaultIndex(savedCurves) { context.getString(R.string.easing_curve_default_name, it) },
        )
        SaveCurveDialog(
            initialName = defaultName,
            preview = NamedCurve("preview", defaultName, bezier[0], bezier[1], bezier[2], bezier[3]).toEasing(),
            onDismiss = { showSaveDialog = false },
            onConfirm = { name ->
                val yLo = if (isSpeedPanel) 0f else CurveMath.Y_MIN
                val yHi = if (isSpeedPanel) 1f else CurveMath.Y_MAX
                savedCurves = SavedCurveStore.add(
                    context,
                    savedCurves,
                    name,
                    bezier[0],
                    bezier[1].coerceIn(yLo, yHi),
                    bezier[2],
                    bezier[3].coerceIn(yLo, yHi),
                )
                savedTab = true
                showSaveDialog = false
                Toast.makeText(context, context.getString(R.string.easing_saved_toast, name.trim()), Toast.LENGTH_SHORT).show()
            },
        )
    }

    editingSaved?.let { target ->
        ManageSavedCurveDialog(
            curve = target,
            onDismiss = { editingSaved = null },
            onRename = { name ->
                savedCurves = SavedCurveStore.rename(context, savedCurves, target.id, name)
                editingSaved = null
            },
            onDelete = {
                savedCurves = SavedCurveStore.delete(context, savedCurves, target.id)
                editingSaved = null
            },
        )
    }
}

@Composable
private fun ColumnScope.Cell(enabled: Boolean = true, modifier: Modifier = Modifier, onClick: () -> Unit = {}, content: @Composable BoxScope.() -> Unit) {
    Box(
        modifier.weight(1f).fillMaxWidth().then(if (enabled) Modifier.clickable(onClick = onClick) else Modifier),
        Alignment.Center, content = content,
    )
}

@Composable
private fun LeftColumn(
    state: EditorState,
    easing: Easing,
    basic: Boolean,
    isSpeedPanel: Boolean,
    overshoot: Boolean,
    mirrorHandles: Boolean,
    loopControls: Boolean,
    toggleLoopControls: () -> Unit,
    toggleMirror: () -> Unit,
    toggleOvershoot: () -> Unit,
    openSave: () -> Unit,
    modifier: Modifier,
) {
    var menu by remember { mutableStateOf(false) }
    Column(modifier) {
        Cell(modifier = Modifier.tutorialTarget("back".takeIf { deskLayout }), onClick = { state.easingOpen = false }) {
            PanelIcon(PanelIcons.Back, Am.OnDark, size = 26.dp, description = stringResource(R.string.topbar_back))
            HoldName(stringResource(R.string.topbar_back))
        }
        when {
            easing.type == "cyclic" -> {
                val label = stringResource(R.string.easing_loop_controls)
                Cell(onClick = toggleLoopControls) {
                    LoopStepIcon(loopControls, if (loopControls) Am.Accent else Am.OnDark, Modifier.semantics { contentDescription = label })
                    HoldName(label)
                }
            }
            basic -> {
                val label = stringResource(R.string.easing_mirror_handles)
                Cell(onClick = toggleMirror) {
                    PanelIcon(
                        if (mirrorHandles) PanelIcons.Link else PanelIcons.Unlink,
                        if (mirrorHandles) Am.Accent else Am.OnDark.copy(alpha = 0.65f),
                        size = 22.dp,
                        description = label,
                    )
                    HoldName(label)
                }
            }
            else -> Cell(enabled = false) {}
        }
        val reversed = easing.reversed()
        Cell(enabled = reversed != null, onClick = { reversed?.let { state.setEasing(it) } }) {
            val reverse = stringResource(R.string.a11y_reverse_curve)
            ReverseIcon(Am.OnDark, (if (reversed != null) Modifier else Modifier.dimmed()).semantics { contentDescription = reverse })
            HoldName(reverse)
        }
        Cell(onClick = { menu = true }) {
            PanelIcon(PanelIcons.More, Am.OnDark, size = 26.dp, description = stringResource(R.string.effects_more))
            HoldName(stringResource(R.string.effects_more))
            Presence(menu) {
                OverflowMenu(
                    state = state,
                    easing = easing,
                    bezier = basic,
                    isSpeedPanel = isSpeedPanel,
                    overshoot = overshoot,
                    toggleOvershoot = toggleOvershoot,
                    onSave = openSave,
                ) { menu = false }
            }
        }
    }
}

private class Geo(val k: Float, val h: Float, val s: Float, val c: Float, val vMin: Float, val vMax: Float) {
    fun x(u: Float) = 42f + 491f * u
    fun y(v: Float) = h / 2f - (v - c) * s
}

private fun geoOf(
    size: IntSize,
    easing: Easing,
    overshoot: Boolean,
    samples: FloatArray?,
    dragBounds: Pair<Float, Float>?,
): Geo? {
    if (size.width == 0 || size.height == 0) return null
    val k = size.width / 575f
    val h = size.height / k
    if (h <= 84f) return null
    val reverseCount = easing.prefixes.count { it == "reverse" }
    var lo = when (easing.type) { "elastic" -> -0.3f; "cyclic" -> -0.5f; else -> -0.25f }
    var hi = when (easing.type) { "elastic" -> 2.05f; "cyclic" -> 1.5f; else -> 1.25f }
    repeat(reverseCount) { i ->
        val origin = if (easing.type == "elastic" && i == 0) 0.6f else 1f
        val bottom = origin - hi
        hi = origin - lo
        lo = bottom
    }
    val basic = easing.type == "linear" || easing.type == "cubicBezier"
    if (basic) {
        if (dragBounds != null) {
            lo = dragBounds.first
            hi = dragBounds.second
        } else {
            val bz = CurveMath.normalizeBezier(easing)
            var minV = minOf(0f, bz[1], bz[3])
            var maxV = maxOf(1f, bz[1], bz[3])
            if (samples != null) {
                for (v in samples) {
                    if (v.isFinite()) {
                        if (v < minV) minV = v
                        if (v > maxV) maxV = v
                    }
                }
            }
            if (minV < -0.001f || maxV > 1.001f) {
                val span = (maxV - minV).coerceAtLeast(1f)
                val pad = span * 0.16f
                lo = minOf(-0.25f, minV - pad).coerceAtLeast(-1.85f)
                hi = maxOf(1.25f, maxV + pad).coerceAtMost(2.85f)
            } else if (overshoot) {
                lo = -0.75f
                hi = 1.75f
            }
        }
    }
    return Geo(k, h, (h - 84f) / (hi - lo), (lo + hi) / 2f, lo, hi)
}

private fun Easing.withCyclic(crest: Float? = null, pause: Float? = null, alt: Boolean? = null): Easing {
    val a = p.getOrNull(0) ?: 0.2857143f
    val b = p.getOrNull(1) ?: 0f
    val c = crest ?: (p.getOrNull(2) ?: 0.5f)
    val d = p.getOrNull(3) ?: 0f
    val unused = p.getOrNull(4)?.takeIf { it.isFinite() } ?: 0f
    val hold = (pause ?: (p.getOrNull(5) ?: 0f)).coerceIn(0f, MAX_PAUSE)
    val inv = alt ?: ((p.getOrNull(6) ?: 0f) >= 0.5f)
    return copy(p = when {
        inv -> listOf(a, b, c, d, unused, hold, 1f)
        hold > 0f -> listOf(a, b, c, d, unused, hold)
        else -> listOf(a, b, c, d, unused)
    })
}

@Composable
private fun Graph(
    state: EditorState,
    easing: Easing,
    basic: Boolean,
    bezier: FloatArray?,
    isSpeedPanel: Boolean,
    overshoot: Boolean,
    speedMode: Boolean,
    mirrorHandles: Boolean,
    loopControls: Boolean,
    onToggleSpeed: (Boolean) -> Unit,
    onOpenNumeric: () -> Unit,
    openLoopControls: () -> Unit,
    modifier: Modifier,
) {
    val haptics = LocalHapticFeedback.current
    val samples = remember(easing, basic, bezier) {
        if (basic && bezier != null) {
            val curve = Easing("cubicBezier", listOf(bezier[0], bezier[1], bezier[2], bezier[3]))
            FloatArray(SAMPLES) { curve.at(it / (SAMPLES - 1f)) }
        } else {
            NativeEngine.ease(easing.toString(), FloatArray(SAMPLES) { it / (SAMPLES - 1f) })
        }
    }
    val speedSample = remember(bezier, speedMode) {
        if (speedMode && bezier != null) CurveMath.sampleSpeed(bezier[0], bezier[1], bezier[2], bezier[3]) else null
    }
    val handles = remember(easing) { easing.handles() }
    val progress = state.keyTarget?.ref?.let { state.keyLayer?.stretchProgress(it) }
    var size by remember { mutableStateOf(IntSize.Zero) }
    var activeHandle by remember { mutableIntStateOf(-1) }
    var dragBounds by remember { mutableStateOf<Pair<Float, Float>?>(null) }
    val geo = geoOf(size, easing, overshoot, samples, dragBounds)

    val liveGeo by rememberUpdatedState(geo)
    val liveEasing by rememberUpdatedState(easing)
    val liveBasic by rememberUpdatedState(basic)
    val liveIsSpeedPanel by rememberUpdatedState(isSpeedPanel)
    val liveHandles by rememberUpdatedState(handles)
    val liveOvershoot by rememberUpdatedState(overshoot)
    val liveMirror by rememberUpdatedState(mirrorHandles)

    Column(modifier.background(GraphBg)) {
        Box(Modifier.weight(1f).fillMaxWidth()) {
            Canvas(
                Modifier.fillMaxSize().clipToBounds().onSizeChanged { size = it }
                    .then(app.absentmotion.platform.dragPastEdge())
                    .pointerInput(Unit) {
                        awaitEachGesture {
                            val down = awaitFirstDown(requireUnconsumed = false)
                            val g = liveGeo ?: return@awaitEachGesture
                            val hs = liveHandles
                            val grabbed = hs.indices.minByOrNull { hypot(down.position.x - g.x(hs[it].x) * g.k, down.position.y - g.y(hs[it].y) * g.k) }
                                ?.takeIf { (Offset(g.x(hs[it].x) * g.k, g.y(hs[it].y) * g.k) - down.position).getDistance() <= 30.dp.toPx() }
                                ?: return@awaitEachGesture
                            down.consume()
                            activeHandle = grabbed
                            val startEasing = liveEasing
                            val startBasic = liveBasic
                            val isSpeed = liveIsSpeedPanel
                            val position = Offset(hs[grabbed].x, hs[grabbed].y)
                            val damping = hs[grabbed].dampingFactor
                            val startLo = g.vMin
                            val startHi = g.vMax
                            if (startBasic && !isSpeed) {
                                dragBounds = startLo to startHi
                            }
                            var lastSnap = ""
                            try {
                                drag(down.id) { change ->
                                    val now = liveGeo ?: return@drag
                                    val live = liveHandles
                                    if (grabbed >= live.size) return@drag
                                    change.consume()
                                    val delta = (change.position - down.position) * damping
                                    var u = (position.x + delta.x / (491f * now.k)).coerceIn(0f, 1f)
                                    val vRaw = position.y - delta.y / (now.s * now.k)
                                    val allowOver = !isSpeed && (startBasic || liveOvershoot || live[grabbed].allowOvershoot)
                                    val vMinAllowed = if (startBasic) {
                                        if (isSpeed) 0f else CurveMath.Y_MIN
                                    } else if (allowOver) now.vMin else 0f
                                    val vMaxAllowed = if (startBasic) {
                                        if (isSpeed) 1f else CurveMath.Y_MAX
                                    } else if (allowOver) now.vMax else 1f
                                    var v = vRaw.coerceIn(vMinAllowed, vMaxAllowed)

                                    if (startBasic && !isSpeed) {
                                        val cur = dragBounds ?: (now.vMin to now.vMax)
                                        var nextLo = cur.first
                                        var nextHi = cur.second
                                        if (v < nextLo + 0.14f) nextLo = (v - 0.25f).coerceAtLeast(-1.85f)
                                        if (v > nextHi - 0.14f) nextHi = (v + 0.25f).coerceAtMost(2.85f)
                                        if (nextLo != cur.first || nextHi != cur.second) {
                                            dragBounds = nextLo to nextHi
                                        }
                                    }

                                    var snapTag = ""
                                    if (startBasic) {
                                        val snapY = (0.032f * (now.vMax - now.vMin) / 1.5f).coerceIn(0.028f, 0.085f)
                                        val otherIdx = if (grabbed == 0) 1 else 0
                                        val other = live.getOrNull(otherIdx)
                                        if (!liveMirror && other != null && hypot(u - (1f - other.x), v - (1f - other.y)) <= SNAP_MIRROR) {
                                            u = (1f - other.x).coerceIn(0f, 1f)
                                            v = (1f - other.y).coerceIn(vMinAllowed, vMaxAllowed)
                                            snapTag = "m"
                                        } else {
                                            val sx = when {
                                                abs(u - 0f) <= SNAP_X -> 0f
                                                abs(u - 0.5f) <= SNAP_X -> 0.5f
                                                abs(u - 1f) <= SNAP_X -> 1f
                                                else -> null
                                            }
                                            val sy = when {
                                                abs(v - 0f) <= snapY -> 0f
                                                abs(v - 0.5f) <= snapY -> 0.5f
                                                abs(v - 1f) <= snapY -> 1f
                                                else -> null
                                            }
                                            if (sx != null) { u = sx; snapTag += "x$sx" }
                                            if (sy != null) { v = sy; snapTag += "y$sy" }
                                        }
                                        if (snapTag.isNotEmpty() && snapTag != lastSnap) {
                                            if (state.settings.vibration) haptics.performHapticFeedback(HapticFeedbackType.SegmentTick)
                                        }
                                        lastSnap = snapTag
                                    }

                                    if (startBasic && liveMirror && live.size == 2) {
                                        val mx = (1f - u).coerceIn(0f, 1f)
                                        val my = (1f - v).coerceIn(vMinAllowed, vMaxAllowed)
                                        val nextParams = if (grabbed == 0) listOf(u, v, mx, my) else listOf(mx, my, u, v)
                                        state.setEasing(Easing("cubicBezier", nextParams, startEasing.prefixes), HANDLE_KEY)
                                    } else {
                                        state.setEasing(live[grabbed].moved(u, v), HANDLE_KEY)
                                    }
                                }
                            } finally {
                                activeHandle = -1
                                dragBounds = null
                                state.endGesture()
                            }
                        }
                    },
            ) {
                if (geo != null) {
                    scale(geo.k, geo.k, Offset.Zero) {
                        drawGraph(
                            g = geo,
                            samples = samples,
                            speedSample = speedSample,
                            handles = handles,
                            progress = progress,
                            random = easing.type == "random" && "reverse" !in easing.prefixes,
                            activeHandle = activeHandle,
                            mirrorHandles = mirrorHandles && handles.size == 2,
                        )
                    }
                }
            }

            if (basic && bezier != null) {
                Row(
                    Modifier.align(Alignment.TopCenter).fillMaxWidth().padding(horizontal = 5.dp, vertical = 3.dp),
                    horizontalArrangement = Arrangement.SpaceBetween,
                    verticalAlignment = Alignment.CenterVertically,
                ) {
                    Row(
                        Modifier.clip(PillShape).background(Am.Field.copy(alpha = 0.88f)).padding(1.5.dp),
                        horizontalArrangement = Arrangement.spacedBy(1.dp),
                    ) {
                        ModeChip(stringResource(R.string.easing_graph_value), !speedMode) { onToggleSpeed(false) }
                        ModeChip(stringResource(R.string.easing_graph_speed), speedMode) { onToggleSpeed(true) }
                    }
                    val readoutText = if (activeHandle in handles.indices) {
                        val h = handles[activeHandle]
                        "${CurveMath.formatCoord(h.x)}, ${CurveMath.formatCoord(h.y)}"
                    } else {
                        val outPct = (bezier[0] * 100f).roundToInt().coerceIn(0, 100)
                        val inPct = ((1f - bezier[2]) * 100f).roundToInt().coerceIn(0, 100)
                        "${stringResource(R.string.easing_influence_out, outPct)} · ${stringResource(R.string.easing_influence_in, inPct)}"
                    }
                    Box(
                        Modifier.clip(PillShape)
                            .background(if (activeHandle >= 0) Am.Accent.copy(alpha = 0.2f) else Am.Field.copy(alpha = 0.88f))
                            .clickable(onClick = onOpenNumeric)
                            .padding(horizontal = 6.dp, vertical = 2.dp),
                        Alignment.Center,
                    ) {
                        Text(
                            readoutText,
                            color = if (activeHandle >= 0) Am.Accent else Am.OnDark,
                            fontSize = deskSp(7.5f),
                            fontWeight = FontWeight.Medium,
                            maxLines = 1,
                            softWrap = false,
                        )
                    }
                }
            }

            if (speedMode && speedSample != null) {
                Box(
                    Modifier.align(Alignment.BottomEnd)
                        .padding(end = 6.dp, bottom = 98.px + 3.dp)
                        .clip(PillShape)
                        .background(Am.Field.copy(alpha = 0.86f))
                        .padding(horizontal = 5.dp, vertical = 1.5.dp),
                ) {
                    Text(
                        stringResource(R.string.easing_peak_speed, CurveMath.formatSpeed(speedSample.peakAbs)),
                        color = Am.Accent,
                        fontSize = deskSp(7f),
                        fontWeight = FontWeight.Medium,
                        maxLines = 1,
                        softWrap = false,
                    )
                }
            }

            Row(Modifier.align(Alignment.BottomCenter).fillMaxWidth().height(98.px), verticalAlignment = Alignment.CenterVertically) {
                StretchButton(state, -1)
                Column(Modifier.weight(1f).padding(horizontal = 4.dp), horizontalAlignment = Alignment.CenterHorizontally, verticalArrangement = Arrangement.Center) {
                    SpacingDotsRail(samples, Modifier.fillMaxWidth().height(12.dp))
                    val caption = if (basic && bezier != null) {
                        ProCurvePresets.firstOrNull { CurveMath.matchesBezier(bezier, it) }?.labelRes?.let { stringResource(it) }
                            ?: stringResource(EasingCatalog.presetOf(easing).label)
                    } else {
                        stringResource(EasingCatalog.presetOf(easing).label)
                    }
                    Text(caption, color = CaptionColour, fontSize = deskSp(8f), maxLines = 1, softWrap = false, overflow = TextOverflow.Ellipsis)
                }
                StretchButton(state, 1)
            }
        }
        if (easing.type == "cyclic") {
            if (loopControls) CyclicBar(state, easing) else CyclicRow(easing, openLoopControls)
        }
    }
}

@Composable
private fun ModeChip(label: String, active: Boolean, onClick: () -> Unit) {
    Box(
        Modifier.clip(RoundedCornerShape(3.5.dp))
            .background(if (active) Am.Accent else Color.Transparent)
            .clickable(onClick = onClick)
            .padding(horizontal = 5.dp, vertical = 1.5.dp),
        Alignment.Center,
    ) {
        Text(
            label,
            color = if (active) Am.OnAccent else Am.OnDarkDim,
            fontSize = deskSp(7.5f),
            fontWeight = if (active) FontWeight.SemiBold else FontWeight.Normal,
            maxLines = 1,
            softWrap = false,
        )
    }
}

@Composable
private fun SpacingDotsRail(samples: FloatArray, modifier: Modifier) {
    Canvas(modifier) {
        val pad = 4.dp.toPx()
        val span = (size.width - 2f * pad).coerceAtLeast(1f)
        val cy = size.height / 2f
        drawLine(Am.OnDark.copy(alpha = 0.14f), Offset(pad, cy), Offset(size.width - pad, cy), 1.dp.toPx(), StrokeCap.Round)
        if (samples.size < 2) return@Canvas
        val last = samples.size - 1
        for (i in 0 until SPACING_DOTS) {
            val t = i / (SPACING_DOTS - 1f)
            val idx = (t * last).roundToInt().coerceIn(0, last)
            val raw = samples[idx]
            val value = if (raw.isFinite()) raw else t
            val over = value < -0.005f || value > 1.005f
            val x = pad + span * value.coerceIn(0f, 1f)
            val dotColor = if (over) Yellow else Am.Accent
            val edgeAlpha = if (i == 0 || i == SPACING_DOTS - 1) 0.95f else 0.78f
            drawCircle(dotColor.copy(alpha = 0.22f), 3.4.dp.toPx(), Offset(x, cy))
            drawCircle(dotColor.copy(alpha = edgeAlpha), 1.7.dp.toPx(), Offset(x, cy))
        }
    }
}

@Composable
private fun CyclicBar(state: EditorState, easing: Easing) {
    val crest = easing.p.getOrNull(2) ?: 0.5f
    val pause = (easing.p.getOrNull(5) ?: 0f).coerceIn(0f, MAX_PAUSE)
    val alt = (easing.p.getOrNull(6) ?: 0f) >= 0.5f
    val latest by rememberUpdatedState(easing)
    Column(Modifier.fillMaxWidth().background(Am.Field).padding(horizontal = 6.dp, vertical = 4.dp), verticalArrangement = Arrangement.spacedBy(4.dp)) {
        Row(Modifier.fillMaxWidth().height(24.dp), horizontalArrangement = Arrangement.spacedBy(4.dp)) {
            CyclicModeChip(stringResource(R.string.loop_repeat), !alt && crest >= 0.9f, Modifier.weight(1f).fillMaxHeight()) {
                state.setEasing(latest.withCyclic(crest = 1f, alt = false))
            }
            CyclicModeChip(stringResource(R.string.loop_ping_pong), !alt && crest < 0.9f, Modifier.weight(1f).fillMaxHeight()) {
                state.setEasing(latest.withCyclic(crest = 0.5f, alt = false))
            }
            CyclicModeChip(stringResource(R.string.loop_alternating), alt, Modifier.weight(1f).fillMaxHeight()) {
                state.setEasing(latest.withCyclic(crest = 1f, alt = true))
            }
        }
        Row(Modifier.fillMaxWidth().height(22.dp), verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(6.dp)) {
            Text(stringResource(R.string.loop_pause), color = Am.OnDarkDim, fontSize = 10.sp, maxLines = 1, softWrap = false)
            Canvas(
                Modifier.weight(1f).fillMaxHeight().pointerInput(Unit) {
                    awaitEachGesture {
                        val down = awaitFirstDown()
                        fun apply(x: Float) {
                            val pad = 6.dp.toPx()
                            val f = ((x - pad) / (size.width - 2 * pad).coerceAtLeast(1f)).coerceIn(0f, 1f)
                            val p = ((f * MAX_PAUSE * 100f).roundToInt() / 100f).coerceIn(0f, MAX_PAUSE)
                            state.setEasing(latest.withCyclic(pause = p), HANDLE_KEY)
                        }
                        down.consume()
                        apply(down.position.x)
                        drag(down.id) { change -> change.consume(); apply(change.position.x) }
                        state.endGesture()
                    }
                },
            ) {
                val pad = 6.dp.toPx()
                val cy = size.height / 2f
                val fillX = pad + (size.width - 2 * pad) * (pause / MAX_PAUSE).coerceIn(0f, 1f)
                val thick = 2.5.dp.toPx()
                drawLine(Am.Well, Offset(pad, cy), Offset(size.width - pad, cy), thick, StrokeCap.Round)
                drawLine(Am.Accent, Offset(pad, cy), Offset(fillX, cy), thick, StrokeCap.Round)
                drawCircle(Am.Accent, 4.5.dp.toPx(), Offset(fillX, cy))
            }
            Text("${(pause * 100f).roundToInt()}%", color = Am.OnDark, fontSize = 10.sp, maxLines = 1, softWrap = false)
        }
    }
}

@Composable
private fun CyclicRow(easing: Easing, onOpen: () -> Unit) {
    val crest = easing.p.getOrNull(2) ?: 0.5f
    val pause = (easing.p.getOrNull(5) ?: 0f).coerceIn(0f, MAX_PAUSE)
    val mode = when {
        (easing.p.getOrNull(6) ?: 0f) >= 0.5f -> R.string.loop_alternating
        crest >= 0.9f -> R.string.loop_repeat
        else -> R.string.loop_ping_pong
    }
    Row(
        Modifier.fillMaxWidth().height(22.dp).background(Am.Field).clickable(onClick = onOpen).padding(horizontal = 8.dp),
        Arrangement.spacedBy(6.dp), Alignment.CenterVertically,
    ) {
        Text(stringResource(mode), Modifier.weight(1f), color = Am.Accent, fontSize = 10.sp, maxLines = 1, softWrap = false)
        Text("${stringResource(R.string.loop_pause)} ${(pause * 100f).roundToInt()}%", color = Am.OnDarkDim, fontSize = 10.sp, maxLines = 1, softWrap = false)
    }
}

@Composable
private fun CyclicModeChip(label: String, active: Boolean, modifier: Modifier, onClick: () -> Unit) {
    Box(
        modifier.clip(RoundedCornerShape(4.dp)).background(if (active) Am.Accent else Am.Button).clickable(onClick = onClick).padding(horizontal = 4.dp),
        Alignment.Center,
    ) {
        Text(label, color = if (active) Am.OnAccent else Am.OnDark, fontSize = 10.sp, maxLines = 1, softWrap = false)
    }
}

@Composable
private fun StretchButton(state: EditorState, direction: Int) {
    val enabled = state.hasStretch(direction)
    val press = remember { MutableInteractionSource() }
    Box(
        Modifier.size(98.px).buttonLabel(stringResource(if (direction > 0) R.string.export_next else R.string.export_previous)).then(if (enabled) Modifier.clickable(press, null) { state.gotoStretch(direction) } else Modifier),
        Alignment.Center,
    ) {
        Box(Modifier.size(70.px).pressShape(press, RoundedCornerShape(14.px)).background(NavButton), Alignment.Center) {
            ChevronIcon(next = direction > 0, tint = Am.OnDark.copy(alpha = if (enabled) 0.6f else 0.1f))
        }
        HoldName(stringResource(if (direction > 0) R.string.export_next else R.string.export_previous))
    }
}

private fun DrawScope.drawGraph(
    g: Geo,
    samples: FloatArray,
    speedSample: SpeedSample?,
    handles: List<EasingHandle>,
    progress: Float?,
    random: Boolean,
    activeHandle: Int,
    mirrorHandles: Boolean,
) {
    val left = g.x(0f)
    val right = g.x(1f)
    val top = g.y(1f)
    val bottom = g.y(0f)

    val step = (right - left) / 32f
    for (i in 0..32) {
        val x = left + i * step
        val inside = if (i % 8 == 0) 0.13f else 0.07f
        drawLine(Am.OnDark.copy(alpha = 0.035f), Offset(x, 0f), Offset(x, g.h), 2f)
        drawLine(Am.OnDark.copy(alpha = inside), Offset(x, top), Offset(x, bottom), 2f)
    }
    var y = bottom - ceil(bottom / step) * step
    while (y <= g.h) {
        if (y >= 0f) {
            drawLine(Am.OnDark.copy(alpha = 0.035f), Offset(left, y), Offset(right, y), 2f)
            if (y >= top - 1f && y <= bottom + 1f) drawLine(Am.OnDark.copy(alpha = 0.07f), Offset(left, y), Offset(right, y), 2f)
        }
        y += step
    }

    val dashes = PathEffect.dashPathEffect(floatArrayOf(8f, 4f))
    for (edge in listOf(top, bottom)) drawLine(Am.OnDark.copy(alpha = 0.45f), Offset(left, edge), Offset(right, edge), 3.5f, pathEffect = dashes)
    if (progress != null) {
        val x = g.x(progress.coerceIn(0f, 1f))
        drawLine(Am.OnDark, Offset(x, top), Offset(x, bottom), 4f, pathEffect = PathEffect.dashPathEffect(floatArrayOf(10f, 5f)))
    }

    if (speedSample != null) {
        val sLo = minOf(0f, speedSample.minV)
        val sHi = maxOf(2f, speedSample.maxV)
        val sSpan = (sHi - sLo).coerceAtLeast(1f)
        val sPad = sSpan * 0.12f
        val plotTop = 64f
        val plotBottom = (g.h - 108f).coerceAtLeast(plotTop + 60f)
        val vMin = sLo - if (sLo < 0f) sPad else 0f
        val vMax = sHi + sPad
        fun sy(v: Float): Float = plotBottom - (plotBottom - plotTop) * ((v - vMin) / (vMax - vMin).coerceAtLeast(1e-3f))

        val zeroY = sy(0f)
        val oneY = sy(1f)
        drawLine(Am.OnDark.copy(alpha = 0.25f), Offset(left, zeroY), Offset(right, zeroY), 2.5f)
        drawLine(Yellow.copy(alpha = 0.45f), Offset(left, oneY), Offset(right, oneY), 2.5f, pathEffect = dashes)

        val valuePath = Path()
        for (i in samples.indices) {
            val p = Offset(g.x(i / (samples.size - 1f)), g.y(samples[i]))
            if (i == 0) valuePath.moveTo(p.x, p.y) else valuePath.lineTo(p.x, p.y)
        }
        drawPath(valuePath, Am.OnDark.copy(alpha = 0.18f), style = Stroke(4f, cap = StrokeCap.Round, join = StrokeJoin.Round))

        val speedPath = Path()
        val fillPath = Path()
        for (i in speedSample.xs.indices) {
            val px = g.x(speedSample.xs[i])
            val py = sy(speedSample.vs[i])
            if (i == 0) {
                speedPath.moveTo(px, py)
                fillPath.moveTo(px, zeroY)
                fillPath.lineTo(px, py)
            } else {
                speedPath.lineTo(px, py)
                fillPath.lineTo(px, py)
            }
        }
        if (speedSample.xs.isNotEmpty()) {
            fillPath.lineTo(g.x(speedSample.xs.last()), zeroY)
            fillPath.close()
        }
        drawPath(fillPath, Am.Accent.copy(alpha = 0.18f))
        drawPath(speedPath, Am.Accent, style = Stroke(7f, cap = StrokeCap.Round, join = StrokeJoin.Round))
    } else {
        val path = Path()
        for (i in samples.indices) {
            val p = Offset(g.x(i / (samples.size - 1f)), g.y(samples[i]))
            if (i == 0) path.moveTo(p.x, p.y) else path.lineTo(p.x, p.y)
        }
        drawPath(path, Am.Accent, style = Stroke(8f, cap = StrokeCap.Round, join = StrokeJoin.Round))
    }

    if (mirrorHandles && handles.size == 2) {
        drawLine(
            Am.Accent.copy(alpha = 0.35f),
            Offset(g.x(handles[0].x), g.y(handles[0].y)),
            Offset(g.x(handles[1].x), g.y(handles[1].y)),
            2.5f,
            pathEffect = PathEffect.dashPathEffect(floatArrayOf(6f, 6f)),
        )
    }

    if (activeHandle in handles.indices) {
        val ah = handles[activeHandle]
        val ax = g.x(ah.x)
        val ay = g.y(ah.y)
        val guideEffect = PathEffect.dashPathEffect(floatArrayOf(7f, 6f))
        drawLine(Am.OnDark.copy(alpha = 0.32f), Offset(ax, 0f), Offset(ax, g.h), 2f, pathEffect = guideEffect)
        drawLine(Am.OnDark.copy(alpha = 0.32f), Offset(left, ay), Offset(right, ay), 2f, pathEffect = guideEffect)
    }

    for (h in handles) {
        val from = Offset(g.x(h.fromX ?: continue), g.y(h.fromY ?: continue))
        val colour = when { h.lineAccent -> Am.Accent; h.lineParam -> Yellow; else -> Am.OnDark }
        if (!h.dashed) drawLine(colour, from, Offset(g.x(h.x), g.y(h.y)), 8f, StrokeCap.Round)
        else if (random) drawLine(colour, from, Offset(g.x(h.x), g.y(0f)), 3.5f, pathEffect = PathEffect.dashPathEffect(floatArrayOf(7f, 7f)))
    }
    drawCircle(Am.Accent, 8f, Offset(left, bottom))
    drawCircle(Am.Accent, 8f, Offset(right, top))
    val handleRadius = minOf(19f, 6.5.dp.toPx() / g.k)
    handles.forEachIndexed { i, h ->
        val center = Offset(g.x(h.x), g.y(h.y))
        if (i == activeHandle) {
            drawCircle(Am.Accent.copy(alpha = 0.28f), handleRadius * 1.9f, center)
            drawCircle(Am.Accent, handleRadius * 1.28f, center, style = Stroke(3.5f))
        }
        drawCircle(if (h.param) Yellow else Am.OnDark, handleRadius, center)
    }
}

@Composable
private fun Presets(
    state: EditorState,
    easing: Easing,
    bezier: FloatArray?,
    family: Int,
    isSpeedPanel: Boolean,
    savedTab: Boolean,
    savedCurves: List<NamedCurve>,
    onSelectTab: (Boolean) -> Unit,
    onOpenSave: () -> Unit,
    onEditSaved: (NamedCurve) -> Unit,
    modifier: Modifier,
) {
    if (family != 0) {
        Column(modifier.background(Am.Field)) {
            EasingCatalog.families[family].forEach { preset ->
                val lit = EasingCatalog.matches(preset.easing, easing.copy(prefixes = emptyList())) ||
                    (easing.type != "cubicBezier" && preset.easing.type == easing.type)
                val press = remember { MutableInteractionSource() }
                val name = stringResource(preset.label)
                Box(
                    Modifier.weight(1f).fillMaxWidth().buttonLabel(name).clickable(press, null) { state.setEasing(preset.easing) }
                        .padding(start = 22.px, end = 22.px, top = 11.px, bottom = 12.px)
                        .pressShape(press, TileShape).then(if (lit) Modifier.background(PresetTile) else Modifier),
                    Alignment.Center,
                ) {
                    CurveThumb(preset.easing, if (lit) Am.Accent else Am.OnDark)
                    HoldName(name)
                }
            }
        }
        return
    }

    val builtIns = remember(isSpeedPanel) {
        if (isSpeedPanel) ProCurvePresets.filterNot { it.isOvershoot } else ProCurvePresets
    }
    val visibleSaved = remember(savedCurves, isSpeedPanel) {
        if (isSpeedPanel) savedCurves.filterNot { it.isOvershoot } else savedCurves
    }

    Column(modifier.background(Am.Field)) {
        Row(
            Modifier.fillMaxWidth().padding(horizontal = 3.dp, vertical = 3.dp)
                .clip(RoundedCornerShape(4.dp)).background(Am.Panel).padding(1.5.dp),
            horizontalArrangement = Arrangement.spacedBy(1.dp),
        ) {
            PresetTabChip(stringResource(R.string.easing_tab_presets), !savedTab, Modifier.weight(1f)) { onSelectTab(false) }
            PresetTabChip(stringResource(R.string.easing_tab_saved), savedTab, Modifier.weight(1f)) { onSelectTab(true) }
        }
        if (!savedTab) {
            LazyColumn(
                Modifier.weight(1f).fillMaxWidth(),
                verticalArrangement = Arrangement.spacedBy(2.dp),
            ) {
                items(builtIns, key = { it.id }) { curve ->
                    val name = stringResource(curve.labelRes)
                    val lit = bezier != null && CurveMath.matchesBezier(bezier, curve)
                    CurveTile(
                        name = name,
                        preview = if (curve.id == "preset.linear") Easing("cubicBezier", listOf(0.25f, 0.25f, 0.75f, 0.75f)) else curve.toEasing(),
                        lit = lit,
                        vibrate = state.settings.vibration,
                        onClick = { state.setEasing(curve.toEasing()) },
                    )
                }
            }
        } else {
            Box(
                Modifier.fillMaxWidth().padding(horizontal = 4.dp, vertical = 2.dp)
                    .height(24.dp).clip(RoundedCornerShape(4.dp))
                    .background(Am.Accent.copy(alpha = 0.16f))
                    .clickable(onClick = onOpenSave),
                Alignment.Center,
            ) {
                Text(
                    stringResource(R.string.easing_save_short),
                    color = Am.Accent,
                    fontSize = deskSp(7.5f),
                    fontWeight = FontWeight.SemiBold,
                    maxLines = 1,
                    softWrap = false,
                )
            }
            if (visibleSaved.isEmpty()) {
                Box(Modifier.weight(1f).fillMaxWidth().padding(horizontal = 4.dp), Alignment.Center) {
                    Text(
                        stringResource(R.string.easing_saved_empty),
                        color = Am.OnDarkDim,
                        fontSize = deskSp(7f),
                        maxLines = 2,
                        overflow = TextOverflow.Ellipsis,
                    )
                }
            } else {
                LazyColumn(
                    Modifier.weight(1f).fillMaxWidth(),
                    verticalArrangement = Arrangement.spacedBy(2.dp),
                ) {
                    items(visibleSaved, key = { it.id }) { curve ->
                        val lit = bezier != null && CurveMath.matchesBezier(bezier, curve)
                        CurveTile(
                            name = curve.name,
                            preview = curve.toEasing(),
                            lit = lit,
                            vibrate = state.settings.vibration,
                            onClick = { state.setEasing(curve.toEasing()) },
                            onLongClick = { onEditSaved(curve) },
                        )
                    }
                }
            }
        }
    }
}

@Composable
private fun PresetTabChip(label: String, active: Boolean, modifier: Modifier, onClick: () -> Unit) {
    Box(
        modifier.clip(RoundedCornerShape(3.dp))
            .background(if (active) Am.Button else Color.Transparent)
            .clickable(onClick = onClick)
            .padding(vertical = 2.5.dp, horizontal = 1.dp),
        Alignment.Center,
    ) {
        Text(
            label,
            color = if (active) Am.Accent else Am.OnDarkDim,
            fontSize = deskSp(6.5f),
            fontWeight = if (active) FontWeight.SemiBold else FontWeight.Normal,
            maxLines = 1,
            softWrap = false,
            overflow = TextOverflow.Ellipsis,
        )
    }
}

@Composable
private fun CurveTile(
    name: String,
    preview: Easing,
    lit: Boolean,
    vibrate: Boolean,
    onClick: () -> Unit,
    onLongClick: (() -> Unit)? = null,
) {
    val press = remember { MutableInteractionSource() }
    Box(
        Modifier.fillMaxWidth().padding(horizontal = 4.dp, vertical = 1.dp)
            .buttonLabel(name)
            .pressShape(press, TileShape)
            .then(if (lit) Modifier.background(PresetTile) else Modifier)
            .then(
                if (onLongClick != null) {
                    Modifier.combinedClickable(
                        interactionSource = press,
                        indication = null,
                        hapticFeedbackEnabled = vibrate,
                        onLongClick = onLongClick,
                        onClick = onClick,
                    )
                } else {
                    Modifier.clickable(press, null, onClick = onClick)
                },
            )
            .padding(horizontal = 3.dp, vertical = 4.dp),
        contentAlignment = Alignment.Center,
    ) {
        Column(
            horizontalAlignment = Alignment.CenterHorizontally,
            verticalArrangement = Arrangement.spacedBy(2.dp),
        ) {
            CurveThumb(preview, if (lit) Am.Accent else Am.OnDark, thumbSize = 84.px)
            Text(
                name,
                color = if (lit) Am.Accent else CaptionColour,
                fontSize = deskSp(6.8f),
                maxLines = 1,
                softWrap = false,
                overflow = TextOverflow.Ellipsis,
            )
        }
        HoldName(name)
    }
}

private val FamilyNames = listOf(R.string.easing_family_curves, R.string.easing_family_bounce, R.string.easing_family_steps)

@Composable
private fun Families(state: EditorState, family: Int, modifier: Modifier) {
    Column(
        modifier.background(Am.Panel).drawBehind {
            val k = size.width / 168f
            val cy = (family + 0.5f) * size.height / 3f
            drawPath(
                Path().apply { moveTo(0f, cy - 17f * k); lineTo(0f, cy + 17f * k); lineTo(18f * k, cy); close() },
                Am.Field,
            )
        },
        verticalArrangement = Arrangement.Top,
    ) {
        for (i in 0..2) {
            val chosen = i == family
            val press = remember { MutableInteractionSource() }
            val name = stringResource(FamilyNames[i])
            Box(
                Modifier.weight(1f).fillMaxWidth().buttonLabel(name).alpha(if (state.panel == EditorPanel.Speed && i != 0) 0.35f else 1f).clickable(press, null, enabled = state.panel != EditorPanel.Speed || i == 0) { if (!chosen) state.setEasing(EasingCatalog.families[i][0].easing) }
                    .padding(start = 22.px, end = 22.px, top = 11.px, bottom = 12.px)
                    .pressShape(press, TileShape).then(if (chosen) Modifier.background(PanelDark) else Modifier),
                Alignment.Center,
            ) {
                val icon = EasingCatalog.families[i].let { it[if (i == 0) 3 else 0] }.easing
                CurveThumb(icon, if (chosen) Am.Accent else Am.OnDark)
                HoldName(name)
            }
        }
    }
}

private val MenuBg get() = Am.Field
private val MenuLine get() = Am.MenuLine

private object AboveAnchor : PopupPositionProvider {
    override fun calculatePosition(anchorBounds: IntRect, windowSize: IntSize, layoutDirection: LayoutDirection, popupContentSize: IntSize) =
        IntOffset(anchorBounds.left, anchorBounds.top - popupContentSize.height)
}

@Composable
private fun OverflowMenu(
    state: EditorState,
    easing: Easing,
    bezier: Boolean,
    isSpeedPanel: Boolean,
    overshoot: Boolean,
    toggleOvershoot: () -> Unit,
    onSave: () -> Unit,
    onDismiss: () -> Unit,
) {
    val context = LocalContext.current
    Popup(AboveAnchor, onDismiss, PopupProperties(focusable = true)) {
        NativeOverlayLayer {
            Column(Modifier.presence(scaleFrom = 0.92f, origin = TransformOrigin(0f, 1f)).width(250.dp).clip(RoundedCornerShape(8.dp)).background(MenuBg)) {
                MenuRow(stringResource(R.string.easing_copy_curve), true, false) {
                    state.copyCurve()
                    Toast.makeText(context, context.getString(R.string.easing_copied), Toast.LENGTH_SHORT).show()
                    onDismiss()
                }
                MenuRow(stringResource(R.string.easing_paste_curve), state.canPasteCurve, true) {
                    state.pasteCurve()
                    onDismiss()
                }
                MenuRow(stringResource(R.string.easing_apply_to_all), state.canApplyCurveToAll, true) {
                    val count = state.applyCurrentCurveToAll()
                    if (count > 0) {
                        Toast.makeText(
                            context,
                            context.resources.getQuantityString(R.plurals.easing_applied_segments, count, count.toString()),
                            Toast.LENGTH_SHORT,
                        ).show()
                    }
                    onDismiss()
                }
                if (bezier) {
                    MenuRow(stringResource(R.string.easing_save_curve), true, true) {
                        onDismiss()
                        onSave()
                    }
                }
                if (bezier && !isSpeedPanel) {
                    MenuRow(stringResource(if (overshoot) R.string.easing_disable_overshoot else R.string.easing_enable_overshoot), true, true) {
                        toggleOvershoot()
                        onDismiss()
                    }
                }
                if (!easing.isLinear) {
                    MenuRow(stringResource(R.string.easing_reset_linear), true, true) {
                        state.setEasing(Easing.Linear)
                        onDismiss()
                    }
                }
            }
        }
    }
}

@Composable
private fun MenuRow(text: String, enabled: Boolean, divider: Boolean, onClick: () -> Unit) {
    Box(
        Modifier.fillMaxWidth().height(38.dp)
            .then(if (enabled) Modifier.clickable(onClick = onClick) else Modifier)
            .drawBehind { if (divider) drawRect(MenuLine, size = Size(size.width, 1.dp.toPx())) },
    ) {
        Text(
            text, color = Am.OnDark, fontSize = 14.sp, maxLines = 1,
            modifier = Modifier.align(Alignment.CenterStart).padding(start = 14.dp).alpha(if (enabled) 1f else DIM),
        )
    }
}

@Composable
private fun CurveNumericDialog(
    initial: FloatArray,
    allowOvershoot: Boolean,
    onDismiss: () -> Unit,
    onApply: (Float, Float, Float, Float) -> Unit,
) {
    val yLo = if (allowOvershoot) CurveMath.Y_MIN else 0f
    val yHi = if (allowOvershoot) CurveMath.Y_MAX else 1f
    var x1Text by remember { mutableStateOf(CurveMath.formatCoord(initial[0], 3)) }
    var y1Text by remember { mutableStateOf(CurveMath.formatCoord(initial[1].coerceIn(yLo, yHi), 3)) }
    var x2Text by remember { mutableStateOf(CurveMath.formatCoord(initial[2], 3)) }
    var y2Text by remember { mutableStateOf(CurveMath.formatCoord(initial[3].coerceIn(yLo, yHi), 3)) }
    var outText by remember { mutableStateOf((initial[0] * 100f).roundToInt().toString()) }
    var inText by remember { mutableStateOf(((1f - initial[2]) * 100f).roundToInt().toString()) }

    val x1 = (CurveMath.parseFinite(x1Text) ?: initial[0]).coerceIn(0f, 1f)
    val y1 = (CurveMath.parseFinite(y1Text) ?: initial[1]).coerceIn(yLo, yHi)
    val x2 = (CurveMath.parseFinite(x2Text) ?: initial[2]).coerceIn(0f, 1f)
    val y2 = (CurveMath.parseFinite(y2Text) ?: initial[3]).coerceIn(yLo, yHi)
    val preview = Easing("cubicBezier", listOf(x1, y1, x2, y2))

    AppDialog(
        onDismissRequest = onDismiss,
        title = { Text(stringResource(R.string.easing_edit_curve), color = Am.OnDark) },
        text = {
            Column(verticalArrangement = Arrangement.spacedBy(10.dp), horizontalAlignment = Alignment.CenterHorizontally) {
                Box(
                    Modifier.clip(RoundedCornerShape(8.dp)).background(Am.Panel).padding(10.dp),
                    Alignment.Center,
                ) {
                    CurveThumb(preview, Am.Accent, thumbSize = 60.dp)
                }
                Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    NumericInput("x1", x1Text, Modifier.weight(1f)) { raw ->
                        x1Text = raw
                        CurveMath.parseFinite(raw)?.let { outText = (it.coerceIn(0f, 1f) * 100f).roundToInt().toString() }
                    }
                    NumericInput("y1", y1Text, Modifier.weight(1f)) { y1Text = it }
                }
                Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    NumericInput("x2", x2Text, Modifier.weight(1f)) { raw ->
                        x2Text = raw
                        CurveMath.parseFinite(raw)?.let { inText = ((1f - it.coerceIn(0f, 1f)) * 100f).roundToInt().toString() }
                    }
                    NumericInput("y2", y2Text, Modifier.weight(1f)) { y2Text = it }
                }
                Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    NumericInput(stringResource(R.string.easing_influence_out_label), outText, Modifier.weight(1f)) { raw ->
                        outText = raw
                        CurveMath.parseFinite(raw)?.let { x1Text = CurveMath.formatCoord((it / 100f).coerceIn(0f, 1f), 3) }
                    }
                    NumericInput(stringResource(R.string.easing_influence_in_label), inText, Modifier.weight(1f)) { raw ->
                        inText = raw
                        CurveMath.parseFinite(raw)?.let { x2Text = CurveMath.formatCoord((1f - it / 100f).coerceIn(0f, 1f), 3) }
                    }
                }
            }
        },
        confirmButton = { DialogPill(stringResource(R.string.easing_apply_curve), editor = true) { onApply(x1, y1, x2, y2) } },
        dismissButton = { DialogPill(stringResource(R.string.cancel), primary = false, editor = true, onClick = onDismiss) },
        containerColor = Am.Field,
        titleContentColor = Am.OnDark,
        textContentColor = Am.OnDark,
    )
}

@Composable
private fun NumericInput(label: String, value: String, modifier: Modifier, onChange: (String) -> Unit) {
    Column(modifier, verticalArrangement = Arrangement.spacedBy(3.dp)) {
        Text(label, color = Am.OnDarkDim, fontSize = 11.sp, maxLines = 1)
        BasicTextField(
            value = value,
            onValueChange = { next ->
                val filtered = next.filter { ch -> ch.isDigit() || ch == '.' || ch == ',' || ch == '-' }.take(8)
                onChange(filtered)
            },
            modifier = Modifier.fillMaxWidth().clip(RoundedCornerShape(6.dp)).background(Am.Panel).padding(horizontal = 10.dp, vertical = 8.dp),
            textStyle = TextStyle(color = Am.OnDark, fontSize = 14.sp).withUiFont(),
            singleLine = true,
            cursorBrush = SolidColor(Am.Accent),
            keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Text),
        )
    }
}

@Composable
private fun SaveCurveDialog(
    initialName: String,
    preview: Easing,
    onDismiss: () -> Unit,
    onConfirm: (String) -> Unit,
) {
    var name by remember(initialName) { mutableStateOf(initialName) }
    val hint = stringResource(R.string.easing_curve_name_hint)
    AppDialog(
        onDismissRequest = onDismiss,
        title = { Text(stringResource(R.string.easing_save_curve), color = Am.OnDark) },
        text = {
            Column(verticalArrangement = Arrangement.spacedBy(10.dp), horizontalAlignment = Alignment.CenterHorizontally) {
                Box(
                    Modifier.clip(RoundedCornerShape(8.dp)).background(Am.Panel).padding(10.dp),
                    Alignment.Center,
                ) {
                    CurveThumb(preview, Am.Accent, thumbSize = 56.dp)
                }
                BasicTextField(
                    value = name,
                    onValueChange = { name = it.replace('\n', ' ').take(40) },
                    modifier = Modifier.fillMaxWidth().clip(RoundedCornerShape(6.dp)).background(Am.Panel).padding(12.dp),
                    textStyle = TextStyle(color = Am.OnDark, fontSize = 15.sp).withUiFont(),
                    singleLine = true,
                    cursorBrush = SolidColor(Am.Accent),
                    decorationBox = { field ->
                        Box {
                            if (name.isEmpty()) Text(hint, color = Am.OnDarkDim, fontSize = 15.sp)
                            field()
                        }
                    },
                )
            }
        },
        confirmButton = {
            DialogPill(stringResource(R.string.easing_save_curve), enabled = name.isNotBlank(), editor = true) {
                onConfirm(name.trim())
            }
        },
        dismissButton = { DialogPill(stringResource(R.string.cancel), primary = false, editor = true, onClick = onDismiss) },
        containerColor = Am.Field,
        titleContentColor = Am.OnDark,
        textContentColor = Am.OnDark,
    )
}

@Composable
private fun ManageSavedCurveDialog(
    curve: NamedCurve,
    onDismiss: () -> Unit,
    onRename: (String) -> Unit,
    onDelete: () -> Unit,
) {
    var name by remember(curve.id) { mutableStateOf(curve.name) }
    val hint = stringResource(R.string.easing_curve_name_hint)
    AppDialog(
        onDismissRequest = onDismiss,
        title = { Text(stringResource(R.string.easing_rename_curve), color = Am.OnDark) },
        text = {
            Column(verticalArrangement = Arrangement.spacedBy(10.dp), horizontalAlignment = Alignment.CenterHorizontally) {
                Box(
                    Modifier.clip(RoundedCornerShape(8.dp)).background(Am.Panel).padding(10.dp),
                    Alignment.Center,
                ) {
                    CurveThumb(curve.toEasing(), Am.Accent, thumbSize = 52.dp)
                }
                BasicTextField(
                    value = name,
                    onValueChange = { name = it.replace('\n', ' ').take(40) },
                    modifier = Modifier.fillMaxWidth().clip(RoundedCornerShape(6.dp)).background(Am.Panel).padding(12.dp),
                    textStyle = TextStyle(color = Am.OnDark, fontSize = 15.sp).withUiFont(),
                    singleLine = true,
                    cursorBrush = SolidColor(Am.Accent),
                    decorationBox = { field ->
                        Box {
                            if (name.isEmpty()) Text(hint, color = Am.OnDarkDim, fontSize = 15.sp)
                            field()
                        }
                    },
                )
                Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.End) {
                    Text(
                        stringResource(R.string.easing_delete_curve),
                        color = Am.Warning,
                        fontSize = 13.sp,
                        fontWeight = FontWeight.Medium,
                        modifier = Modifier.clip(RoundedCornerShape(4.dp)).clickable(onClick = onDelete).padding(horizontal = 8.dp, vertical = 4.dp),
                    )
                }
            }
        },
        confirmButton = {
            DialogPill(stringResource(R.string.easing_rename_curve), enabled = name.isNotBlank(), editor = true) {
                onRename(name.trim())
            }
        },
        dismissButton = { DialogPill(stringResource(R.string.cancel), primary = false, editor = true, onClick = onDismiss) },
        containerColor = Am.Field,
        titleContentColor = Am.OnDark,
        textContentColor = Am.OnDark,
    )
}
