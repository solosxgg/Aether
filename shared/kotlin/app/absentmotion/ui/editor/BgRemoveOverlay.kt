package app.absentmotion.ui.editor

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.PathEffect
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.StrokeJoin
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.unit.dp
import app.absentmotion.editor.EditorPanel
import app.absentmotion.editor.EditorState
import app.absentmotion.model.Layer
import app.absentmotion.model.XmlNode
import app.absentmotion.model.effectProperty
import app.absentmotion.model.effects
import app.absentmotion.model.finiteFloat
import app.absentmotion.model.formatFloats
import app.absentmotion.model.valueAt
import app.absentmotion.model.withEffect
import app.absentmotion.model.withEffectProperty
import kotlin.math.PI
import kotlin.math.abs
import kotlin.math.cos
import kotlin.math.max
import kotlin.math.min
import kotlin.math.roundToInt
import kotlin.math.sin

internal const val BG_REMOVE_ID = "absent.bgremove"

internal data class BgRemoveObjectGuide(
    val effectIndex: Int,
    val shape: Int,
    val x: Float,
    val y: Float,
    val width: Float,
    val height: Float,
    val rotationDeg: Float,
    val path: String,
)

private fun XmlNode.bgFloat(name: String, t: Float, fallback: Float): Float =
    effectProperty(name)?.valueAt(t)?.finiteFloat() ?: fallback

internal fun Layer.activeBgRemoveObject(effectIndex: Int): BgRemoveObjectGuide? {
    val effect = effects.getOrNull(effectIndex) ?: return null
    if (effect["id"] != BG_REMOVE_ID || effect["hidden"] == "true") return null
    val mode = effect.bgFloat("mode", t, 0f).roundToInt()
    if (mode != 1) return null
    return BgRemoveObjectGuide(
        effectIndex = effectIndex,
        shape = effect.bgFloat("objShape", t, 0f).roundToInt().coerceIn(0, 2),
        x = effect.bgFloat("objX", t, 0.50f).coerceIn(0f, 1f),
        y = effect.bgFloat("objY", t, 0.50f).coerceIn(0f, 1f),
        width = effect.bgFloat("objWidth", t, 0.18f).coerceIn(0.01f, 0.95f),
        height = effect.bgFloat("objHeight", t, 0.18f).coerceIn(0.01f, 0.95f),
        rotationDeg = effect.bgFloat("objRotation", t, 0f),
        path = effect.effectProperty("objPath")?.get("value") ?: "",
    )
}

internal fun parseBgRemoveStrokes(pathStr: String): List<List<Pair<Float, Float>>> {
    if (pathStr.isBlank()) return emptyList()
    return pathStr.split('|').mapNotNull { stroke ->
        val pts = stroke.trim().split(' ').mapNotNull { token ->
            val parts = token.split(',')
            if (parts.size != 2) return@mapNotNull null
            val u = parts[0].toFloatOrNull()
            val v = parts[1].toFloatOrNull()
            if (u != null && v != null && u.isFinite() && v.isFinite()) u.coerceIn(0f, 1f) to v.coerceIn(0f, 1f) else null
        }
        pts.takeIf { it.isNotEmpty() }
    }
}

internal fun formatBgRemoveStrokes(strokes: List<List<Pair<Float, Float>>>): String =
    strokes.filter { it.isNotEmpty() }.joinToString("|") { stroke ->
        stroke.joinToString(" ") { (u, v) -> "${formatFloats(floatArrayOf(u))},${formatFloats(floatArrayOf(v))}" }
    }

internal fun hitBgRemoveGuide(guide: BgRemoveObjectGuide, q: List<Offset>, at: Offset, touchReach: Float): Boolean {
    if (guide.shape == 2) {
        val uv = boxFraction(q, at)
        return uv.x in -0.05f..1.05f && uv.y in -0.05f..1.05f
    }
    val center = boxPoint(q, guide.x, guide.y)
    if ((center - at).getDistance() <= touchReach) return true
    val uv = boxFraction(q, at)
    val ex = (q[1] - q[0]).getDistance().coerceAtLeast(1f)
    val ey = (q[3] - q[0]).getDistance().coerceAtLeast(1f)
    val dx = (uv.x - guide.x) * ex
    val dy = (uv.y - guide.y) * ey
    val rad = guide.rotationDeg * (PI / 180.0)
    val cosA = cos(rad).toFloat()
    val sinA = sin(rad).toFloat()
    val lx = dx * cosA + dy * sinA
    val ly = -dx * sinA + dy * cosA
    val hx = max(guide.width * ex * 0.5f, touchReach * 0.7f)
    val hy = max(guide.height * ey * 0.5f, touchReach * 0.7f)
    return abs(lx) <= hx && abs(ly) <= hy
}

internal fun EditorState.moveBgRemoveObject(effectIndex: Int, u: Float, v: Float) {
    val nu = formatFloats(floatArrayOf(u.coerceIn(0f, 1f)))
    val nv = formatFloats(floatArrayOf(v.coerceIn(0f, 1f)))
    editSelected("bgremove-object") { layer ->
        layer.withEffect(effectIndex) { node ->
            node.withEffectProperty("objX", "float", nu, layer.t, layer.snap)
                .withEffectProperty("objY", "float", nv, layer.t, layer.snap)
        }
    }
}

internal fun EditorState.setBgRemovePath(effectIndex: Int, pathStr: String, key: Any? = "bgremove-path") {
    editSelected(key) { layer ->
        layer.withEffect(effectIndex) { node ->
            node.withEffectProperty("objPath", "string", pathStr, layer.t, layer.snap)
        }
    }
}

@Composable
internal fun BgRemoveOverlay(state: EditorState, quad: FloatArray?, scale: Float, origin: Offset) {
    if (state.livePanel != EditorPanel.Effects || quad == null) return
    val layer = state.selected ?: return
    val guide = layer.activeBgRemoveObject(state.effectIndex) ?: return
    val q = List(4) { Offset(quad[2 * it], quad[2 * it + 1]) * scale + origin }
    val red = Color(0xFFFF3B30)
    Canvas(Modifier.fillMaxSize()) {
        val strokePx = 1.6.dp.toPx()
        val dash = PathEffect.dashPathEffect(floatArrayOf(7.dp.toPx(), 5.dp.toPx()), 0f)
        if (guide.shape == 2) {
            val strokes = parseBgRemoveStrokes(guide.path)
            val widthPx = min((q[1] - q[0]).getDistance(), (q[3] - q[0]).getDistance())
            val brushPx = (guide.width * 0.36f * widthPx).coerceIn(6f, 220f)
            for (s in strokes) {
                if (s.size == 1) {
                    drawCircle(red.copy(alpha = 0.35f), brushPx * 0.5f, boxPoint(q, s[0].first, s[0].second))
                } else {
                    val p = Path()
                    s.forEachIndexed { i, (u, v) ->
                        val pt = boxPoint(q, u, v)
                        if (i == 0) p.moveTo(pt.x, pt.y) else p.lineTo(pt.x, pt.y)
                    }
                    drawPath(p, red.copy(alpha = 0.35f), style = Stroke(width = brushPx, cap = StrokeCap.Round, join = StrokeJoin.Round))
                    drawPath(p, red.copy(alpha = 0.85f), style = Stroke(width = strokePx, cap = StrokeCap.Round, join = StrokeJoin.Round, pathEffect = dash))
                }
            }
            return@Canvas
        }
        val rad = guide.rotationDeg * (PI / 180.0)
        val cosA = cos(rad).toFloat()
        val sinA = sin(rad).toFloat()
        val steps = 40
        val outline = Path()
        val hx = guide.width * 0.5f
        val hy = guide.height * 0.5f
        val layerW = (q[1] - q[0]).getDistance().coerceAtLeast(1f)
        val layerH = (q[3] - q[0]).getDistance().coerceAtLeast(1f)
        for (i in 0..steps) {
            val a = (2.0 * PI * i / steps).toFloat()
            val ca = cos(a)
            val sa = sin(a)
            val (lx, ly) = if (guide.shape == 0) {
                ca * hx to sa * hy
            } else {
                val r = 0.22f
                val sx = if (ca >= 0f) 1f else -1f
                val sy = if (sa >= 0f) 1f else -1f
                val px = sx * (1f - r + r * abs(ca))
                val py = sy * (1f - r + r * abs(sa))
                px * hx to py * hy
            }
            val px = lx * layerW
            val py = ly * layerH
            val rx = px * cosA - py * sinA
            val ry = px * sinA + py * cosA
            val pt = boxPoint(q, guide.x + rx / layerW, guide.y + ry / layerH)
            if (i == 0) outline.moveTo(pt.x, pt.y) else outline.lineTo(pt.x, pt.y)
        }
        outline.close()
        drawPath(outline, Color.Black.copy(alpha = 0.45f), style = Stroke(width = strokePx * 2f, pathEffect = dash))
        drawPath(outline, red, style = Stroke(width = strokePx, pathEffect = dash))
        val center = boxPoint(q, guide.x, guide.y)
        val r = 7.dp.toPx()
        val rOut = r + 1.5.dp.toPx()
        drawCircle(Color.Black.copy(alpha = 0.55f), rOut, center)
        drawCircle(red, r, center)
        drawCircle(Color.White, r * 0.38f, center)
    }
}
