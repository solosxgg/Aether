package app.absentmotion.ui.editor

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.offset
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Icon
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.drawscope.DrawScope
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.layout.onSizeChanged
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.selected
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.TextMeasurer
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.drawText
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.rememberTextMeasurer
import androidx.compose.ui.unit.IntOffset
import androidx.compose.ui.unit.IntSize
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import app.absentmotion.R
import app.absentmotion.editor.Gizmo3dAxis
import app.absentmotion.editor.Gizmo3dMode
import app.absentmotion.editor.GizmoMoveLayout
import app.absentmotion.editor.GizmoRotateLayout
import app.absentmotion.editor.View3d
import app.absentmotion.editor.buildGizmoMoveLayout
import app.absentmotion.editor.buildGizmoRotateLayout
import app.absentmotion.model.Layer
import app.absentmotion.model.Scene
import app.absentmotion.ui.theme.Am
import kotlin.math.cos
import kotlin.math.roundToInt
import kotlin.math.sin

internal const val GIZMO_3D_KEY = "gizmo-3d"

internal data class GizmoHudState(
    val axis: Gizmo3dAxis,
    val text: String,
)

private val AxisRed = Color(0xFFFF453A)
private val AxisGreen = Color(0xFF32D74B)
private val AxisBlue = Color(0xFF0A84FF)
private val PivotYellow = Color(0xFFFFD60A)
private val ShadowStroke = Color.Black.copy(alpha = 0.65f)

private fun axisColor(axis: Gizmo3dAxis): Color = when (axis) {
    Gizmo3dAxis.X -> AxisRed
    Gizmo3dAxis.Y -> AxisGreen
    Gizmo3dAxis.Z -> AxisBlue
    Gizmo3dAxis.XY -> PivotYellow
}

private fun axisLabel(axis: Gizmo3dAxis): String = when (axis) {
    Gizmo3dAxis.X -> "X"
    Gizmo3dAxis.Y -> "Y"
    Gizmo3dAxis.Z -> "Z"
    Gizmo3dAxis.XY -> "XY"
}

@Composable
internal fun Gizmo3dCanvas(
    scene: Scene,
    layer: Layer,
    timeMs: Int,
    view: View3d,
    mode: Gizmo3dMode,
    scale: Float,
    offset: Offset,
    hud: GizmoHudState?,
    modifier: Modifier = Modifier,
) {
    val density = LocalDensity.current
    val arrowLenPx = with(density) { 64.dp.toPx() }
    val minArrowPx = with(density) { 18.dp.toPx() }
    val ringRadiusPx = with(density) { 58.dp.toPx() }
    val measurer = rememberTextMeasurer()
    val labelStyle = remember { TextStyle(color = Color.White, fontSize = 11.sp, fontWeight = FontWeight.Bold) }
    var canvasSize by remember { mutableStateOf(IntSize.Zero) }

    val moveLayout = if (mode == Gizmo3dMode.Move) {
        scene.buildGizmoMoveLayout(layer, timeMs, view, scale, offset, arrowLenPx, minArrowPx)
    } else null
    val rotateLayout = if (mode == Gizmo3dMode.Rotate) {
        scene.buildGizmoRotateLayout(layer, timeMs, view, scale, offset, ringRadiusPx)
    } else null

    val pivot = moveLayout?.pivotCanvas ?: rotateLayout?.pivotCanvas

    Box(modifier.fillMaxSize().onSizeChanged { canvasSize = it }) {
        Canvas(Modifier.fillMaxSize()) {
            if (moveLayout != null) {
                drawMoveGizmo(moveLayout, hud?.axis, measurer, labelStyle)
            } else if (rotateLayout != null) {
                drawRotateGizmo(rotateLayout, hud?.axis, measurer, labelStyle)
            }
        }
        if (hud != null && hud.text.isNotEmpty() && pivot != null) {
            val pillX = (pivot.x - with(density) { 48.dp.toPx() })
                .coerceIn(with(density) { 8.dp.toPx() }, (canvasSize.width - with(density) { 120.dp.toPx() }).coerceAtLeast(with(density) { 8.dp.toPx() }))
            val pillY = (pivot.y - with(density) { 94.dp.toPx() })
                .coerceIn(with(density) { 12.dp.toPx() }, (canvasSize.height - with(density) { 42.dp.toPx() }).coerceAtLeast(with(density) { 12.dp.toPx() }))
            val pillColor = axisColor(hud.axis)
            Box(
                Modifier
                    .offset { IntOffset(pillX.roundToInt(), pillY.roundToInt()) }
                    .clip(RoundedCornerShape(8.dp))
                    .background(Color(0xD914161B))
                    .border(1.dp, pillColor.copy(alpha = 0.85f), RoundedCornerShape(8.dp))
                    .padding(horizontal = 10.dp, vertical = 4.dp),
            ) {
                Text(hud.text, color = Color.White, fontSize = 12.sp, fontWeight = FontWeight.SemiBold, maxLines = 1, softWrap = false)
            }
        }
    }
}

private fun DrawScope.drawMoveGizmo(
    layout: GizmoMoveLayout,
    activeAxis: Gizmo3dAxis?,
    measurer: TextMeasurer,
    labelStyle: TextStyle,
) {
    val pivot = layout.pivotCanvas
    val shaftWidth = 2.6.dp.toPx()
    val activeShaftWidth = 3.8.dp.toPx()
    val coneLength = 12.dp.toPx()
    val coneHalfWidth = 5.2.dp.toPx()
    val labelOffset = 13.dp.toPx()

    for (arrow in layout.arrows) {
        val isActive = activeAxis == arrow.axis
        val alpha = when {
            activeAxis == null -> 0.95f
            isActive -> 1f
            else -> 0.35f
        }
        val color = axisColor(arrow.axis)
        val width = if (isActive) activeShaftWidth else shaftWidth
        val tip = arrow.tipCanvas
        val shaftEnd = tip - arrow.unitDir * (coneLength * 0.72f)

        drawLine(ShadowStroke.copy(alpha = 0.55f * alpha), pivot, shaftEnd, width + 2.dp.toPx(), StrokeCap.Round)
        drawLine(color.copy(alpha = alpha), pivot, shaftEnd, width, StrokeCap.Round)

        val perp = Offset(-arrow.unitDir.y, arrow.unitDir.x)
        val baseCenter = tip - arrow.unitDir * coneLength
        val cone = Path().apply {
            moveTo(tip.x, tip.y)
            lineTo(baseCenter.x + perp.x * coneHalfWidth, baseCenter.y + perp.y * coneHalfWidth)
            lineTo(baseCenter.x - perp.x * coneHalfWidth, baseCenter.y - perp.y * coneHalfWidth)
            close()
        }
        drawPath(cone, ShadowStroke.copy(alpha = 0.55f * alpha), style = Stroke(1.8.dp.toPx()))
        drawPath(cone, color.copy(alpha = alpha))

        val labelCenter = tip + arrow.unitDir * labelOffset
        drawAxisLabel(measurer, axisLabel(arrow.axis), labelStyle, color, alpha, labelCenter)
    }

    val pivotActive = activeAxis == Gizmo3dAxis.XY
    val pivotRadius = if (pivotActive) 10.dp.toPx() else 8.dp.toPx()
    drawCircle(Color(0x66FFFFFF), pivotRadius, pivot)
    drawCircle(ShadowStroke, pivotRadius, pivot, style = Stroke(3.dp.toPx()))
    drawCircle(if (pivotActive) PivotYellow else Color.White, pivotRadius, pivot, style = Stroke(1.8.dp.toPx()))
    drawCircle(if (pivotActive) PivotYellow else Am.Accent, 2.8.dp.toPx(), pivot)
}

private fun DrawScope.drawRotateGizmo(
    layout: GizmoRotateLayout,
    activeAxis: Gizmo3dAxis?,
    measurer: TextMeasurer,
    labelStyle: TextStyle,
) {
    val pivot = layout.pivotCanvas
    drawCircle(Color.White.copy(alpha = 0.14f), layout.ringRadiusPx, pivot, style = Stroke(1.dp.toPx()))

    val frontStroke = 2.4.dp.toPx()
    val backStroke = 1.4.dp.toPx()
    val activeFrontStroke = 3.8.dp.toPx()

    for (ring in layout.rings) {
        val isActive = activeAxis == ring.axis
        val hasActive = activeAxis != null
        val color = axisColor(ring.axis)
        val n = ring.points.size
        for (i in 0 until n) {
            val j = (i + 1) % n
            if (!ring.visible[i] || !ring.visible[j]) continue
            val isFront = (ring.depths[i] + ring.depths[j]) * 0.5f <= layout.pivotDepth + 1e-2f
            val alpha = when {
                isActive -> if (isFront) 1f else 0.42f
                hasActive -> if (isFront) 0.34f else 0.12f
                isFront -> 0.94f
                else -> 0.25f
            }
            val w = when {
                isActive && isFront -> activeFrontStroke
                isFront -> frontStroke
                else -> backStroke
            }
            val a = ring.points[i]
            val b = ring.points[j]
            if (isFront) {
                drawLine(ShadowStroke.copy(alpha = 0.5f * alpha), a, b, w + 1.8.dp.toPx(), StrokeCap.Round)
            }
            drawLine(color.copy(alpha = alpha), a, b, w, StrokeCap.Round)
        }
        ring.labelAt?.let { peak ->
            val dir = peak - pivot
            val dist = dir.getDistance()
            val outDir = if (dist > 1e-3f) dir / dist else {
                val fallbackAngle = when (ring.axis) {
                    Gizmo3dAxis.X -> -0.7f
                    Gizmo3dAxis.Y -> 0.7f
                    else -> -2.2f
                }
                Offset(cos(fallbackAngle), sin(fallbackAngle))
            }
            val labelAlpha = if (activeAxis == null || isActive) 0.95f else 0.4f
            drawAxisLabel(measurer, axisLabel(ring.axis), labelStyle, color, labelAlpha, peak + outDir * 11.dp.toPx())
        }
    }

    drawCircle(ShadowStroke, 4.5.dp.toPx(), pivot)
    drawCircle(Color.White, 3.2.dp.toPx(), pivot)
}

private fun DrawScope.drawAxisLabel(
    measurer: TextMeasurer,
    text: String,
    style: TextStyle,
    accent: Color,
    alpha: Float,
    center: Offset,
) {
    val measured = measurer.measure(text, style.copy(color = accent.copy(alpha = alpha)), maxLines = 1)
    val shadowMeasured = measurer.measure(text, style.copy(color = ShadowStroke.copy(alpha = alpha)), maxLines = 1)
    val topLeft = Offset(center.x - measured.size.width / 2f, center.y - measured.size.height / 2f)
    val pad = 1.dp.toPx()
    drawText(shadowMeasured, topLeft = topLeft + Offset(pad, pad))
    drawText(measured, topLeft = topLeft)
}

@Composable
internal fun GizmoModePill(
    mode: Gizmo3dMode,
    onSelect: (Gizmo3dMode) -> Unit,
    modifier: Modifier = Modifier,
) {
    val shape = RoundedCornerShape(10.dp)
    Row(
        modifier
            .clip(shape)
            .background(Color(0xBF16181D))
            .border(1.dp, Color.White.copy(alpha = 0.14f), shape)
            .padding(3.dp),
        horizontalArrangement = Arrangement.spacedBy(2.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        val items = listOf(
            Triple(Gizmo3dMode.Move, PanelIcons.TabMove, stringResource(R.string.gizmo_move)),
            Triple(Gizmo3dMode.Rotate, PanelIcons.TabRotate, stringResource(R.string.gizmo_rotate)),
        )
        for ((itemMode, icon, label) in items) {
            val chosen = mode == itemMode
            val itemShape = RoundedCornerShape(7.dp)
            Box(
                Modifier
                    .size(28.dp)
                    .clip(itemShape)
                    .background(if (chosen) Am.Accent.copy(alpha = 0.24f) else Color.Transparent)
                    .semantics {
                        contentDescription = label
                        selected = chosen
                    }
                    .clickable(role = Role.Tab) { onSelect(itemMode) },
                contentAlignment = Alignment.Center,
            ) {
                Icon(icon, label, Modifier.size(16.dp), tint = if (chosen) Am.Accent else Am.OnDark)
            }
        }
    }
}
