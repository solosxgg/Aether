package app.absentmotion.ui.editor.panels

import android.content.Context
import app.absentmotion.R
import app.absentmotion.model.Easing
import org.json.JSONArray
import org.json.JSONObject
import java.util.Locale
import java.util.UUID
import kotlin.math.abs

internal data class NamedCurve(
    val id: String,
    val name: String,
    val x1: Float,
    val y1: Float,
    val x2: Float,
    val y2: Float,
    val labelRes: Int = 0,
) {
    val isOvershoot: Boolean get() = y1 < 0f || y1 > 1f || y2 < 0f || y2 > 1f

    fun toEasing(): Easing =
        if (abs(x1) <= 1e-5f && abs(y1) <= 1e-5f && abs(x2 - 1f) <= 1e-5f && abs(y2 - 1f) <= 1e-5f) {
            Easing.Linear
        } else {
            Easing("cubicBezier", listOf(x1, y1, x2, y2))
        }
}

internal val ProCurvePresets: List<NamedCurve> = listOf(
    NamedCurve("preset.linear", "", 0f, 0f, 1f, 1f, R.string.easing_linear),
    NamedCurve("preset.smooth", "", 0.42f, 0f, 0.58f, 1f, R.string.easing_preset_smooth),
    NamedCurve("preset.steep_s", "", 0.85f, 0f, 0.15f, 1f, R.string.easing_preset_steep_s),
    NamedCurve("preset.whip", "", 0.95f, 0f, 0.05f, 1f, R.string.easing_preset_extreme_whip),
    NamedCurve("preset.ease_out", "", 0f, 0f, 0.2f, 1f, R.string.easing_ease_out),
    NamedCurve("preset.expo_out", "", 0.16f, 1f, 0.3f, 1f, R.string.easing_preset_expo_out),
    NamedCurve("preset.ease_in", "", 0.8f, 0f, 1f, 1f, R.string.easing_ease_in),
    NamedCurve("preset.expo_in", "", 0.7f, 0f, 0.84f, 0f, R.string.easing_preset_expo_in),
    NamedCurve("preset.back_out", "", 0.34f, 1.45f, 0.64f, 1f, R.string.easing_preset_back_out),
    NamedCurve("preset.back_in", "", 0.36f, 0f, 0.66f, -0.45f, R.string.easing_preset_back_in),
    NamedCurve("preset.overshoot_s", "", 0.68f, -0.45f, 0.32f, 1.45f, R.string.easing_preset_overshoot_s),
)

internal class SpeedSample(
    val xs: FloatArray,
    val vs: FloatArray,
    val minV: Float,
    val maxV: Float,
    val peakAbs: Float,
)

internal object CurveMath {
    const val Y_MIN = -1.5f
    const val Y_MAX = 2.5f
    const val MODEL_Y_MIN = -2f
    const val MODEL_Y_MAX = 3f
    const val MAX_SPEED = 12f

    private fun bezierAt(a: Double, b: Double, s: Double): Double {
        val c1 = 3.0 * a
        val c2 = 3.0 * (b - a) - c1
        val c3 = 1.0 - c1 - c2
        return ((c3 * s + c2) * s + c1) * s
    }

    private fun bezierDeriv(a: Double, b: Double, s: Double): Double {
        val c1 = 3.0 * a
        val c2 = 3.0 * (b - a) - c1
        val c3 = 1.0 - c1 - c2
        return (3.0 * c3 * s + 2.0 * c2) * s + c1
    }

    fun normalizeBezier(easing: Easing): FloatArray {
        if (easing.type == "linear") return floatArrayOf(0f, 0f, 1f, 1f)
        var x1 = (easing.p.getOrNull(0)?.takeIf { it.isFinite() } ?: 0f).coerceIn(0f, 1f)
        var y1 = (easing.p.getOrNull(1)?.takeIf { it.isFinite() } ?: 0f).coerceIn(MODEL_Y_MIN, MODEL_Y_MAX)
        var x2 = (easing.p.getOrNull(2)?.takeIf { it.isFinite() } ?: 1f).coerceIn(0f, 1f)
        var y2 = (easing.p.getOrNull(3)?.takeIf { it.isFinite() } ?: 1f).coerceIn(MODEL_Y_MIN, MODEL_Y_MAX)
        if (easing.prefixes.count { it == "reverse" } % 2 == 1) {
            val rx1 = (1f - x2).coerceIn(0f, 1f)
            val ry1 = (1f - y2).coerceIn(MODEL_Y_MIN, MODEL_Y_MAX)
            val rx2 = (1f - x1).coerceIn(0f, 1f)
            val ry2 = (1f - y1).coerceIn(MODEL_Y_MIN, MODEL_Y_MAX)
            x1 = rx1; y1 = ry1; x2 = rx2; y2 = ry2
        }
        return floatArrayOf(x1, y1, x2, y2)
    }

    fun matchesBezier(a: FloatArray, b: NamedCurve): Boolean =
        abs(a[0] - b.x1) <= 1e-3f &&
            abs(a[1] - b.y1) <= 1e-3f &&
            abs(a[2] - b.x2) <= 1e-3f &&
            abs(a[3] - b.y2) <= 1e-3f

    fun sampleSpeed(x1: Float, y1: Float, x2: Float, y2: Float, count: Int = 121): SpeedSample {
        val n = count.coerceAtLeast(2)
        val xs = FloatArray(n)
        val vs = FloatArray(n)
        val cx1 = x1.toDouble().coerceIn(0.0, 1.0)
        val cy1 = y1.toDouble().coerceIn(MODEL_Y_MIN.toDouble(), MODEL_Y_MAX.toDouble())
        val cx2 = x2.toDouble().coerceIn(0.0, 1.0)
        val cy2 = y2.toDouble().coerceIn(MODEL_Y_MIN.toDouble(), MODEL_Y_MAX.toDouble())
        var minV = 0f
        var maxV = 0f
        var peakAbs = 0f
        for (i in 0 until n) {
            val rawS = i.toDouble() / (n - 1).toDouble()
            val x = bezierAt(cx1, cx2, rawS).toFloat().coerceIn(0f, 1f)
            xs[i] = if (i > 0 && x < xs[i - 1]) xs[i - 1] else x
            var s = rawS
            var dx = bezierDeriv(cx1, cx2, s)
            var dy = bezierDeriv(cy1, cy2, s)
            if (abs(dx) < 1e-4 && abs(dy) < 1e-4) {
                s = when {
                    i == 0 -> 0.002
                    i == n - 1 -> 0.998
                    else -> rawS
                }
                dx = bezierDeriv(cx1, cx2, s)
                dy = bezierDeriv(cy1, cy2, s)
            }
            val speed = when {
                abs(dx) < 1e-4 -> {
                    if (abs(dy) < 1e-4) 0.0
                    else if (dy >= 0.0) MAX_SPEED.toDouble() else -MAX_SPEED.toDouble()
                }
                else -> {
                    val ratio = dy / dx
                    if (ratio.isFinite()) ratio.coerceIn(-MAX_SPEED.toDouble(), MAX_SPEED.toDouble())
                    else if (dy >= 0.0) MAX_SPEED.toDouble() else -MAX_SPEED.toDouble()
                }
            }.toFloat()
            val safeV = if (speed.isFinite()) speed else 0f
            vs[i] = safeV
            if (i == 0 || safeV < minV) minV = safeV
            if (i == 0 || safeV > maxV) maxV = safeV
            val mag = abs(safeV)
            if (mag > peakAbs) peakAbs = mag
        }
        return SpeedSample(xs, vs, minV, maxV, peakAbs)
    }

    fun formatCoord(value: Float, decimals: Int = 2): String {
        val safe = if (value.isFinite()) value else 0f
        val clean = if (abs(safe) < 0.0005f) 0f else safe
        return String.format(Locale.US, "%.${decimals}f", clean)
    }

    fun formatSpeed(value: Float): String {
        val safe = if (value.isFinite()) value.coerceIn(0f, MAX_SPEED) else 0f
        return if (safe >= 10f) String.format(Locale.US, "%.0f", safe) else String.format(Locale.US, "%.1f", safe)
    }

    fun parseFinite(text: String): Float? =
        text.trim().replace(',', '.').toFloatOrNull()?.takeIf { it.isFinite() }
}

internal object SavedCurveStore {
    private const val PREFS = "easing_curves"
    private const val KEY = "saved"
    private const val MAX_NAME = 40

    fun load(context: Context): List<NamedCurve> {
        val raw = runCatching { context.getSharedPreferences(PREFS, Context.MODE_PRIVATE).getString(KEY, null) }.getOrNull()
        if (raw.isNullOrBlank()) return emptyList()
        return runCatching {
            val array = JSONArray(raw)
            buildList {
                for (i in 0 until array.length()) {
                    val obj = array.optJSONObject(i) ?: continue
                    val id = obj.optString("id").takeIf { it.isNotBlank() } ?: continue
                    val name = obj.optString("name").trim().take(MAX_NAME).ifEmpty { continue }
                    val x1 = obj.optDouble("x1", Double.NaN).toFloat()
                    val y1 = obj.optDouble("y1", Double.NaN).toFloat()
                    val x2 = obj.optDouble("x2", Double.NaN).toFloat()
                    val y2 = obj.optDouble("y2", Double.NaN).toFloat()
                    if (!x1.isFinite() || !y1.isFinite() || !x2.isFinite() || !y2.isFinite()) continue
                    add(
                        NamedCurve(
                            id = id,
                            name = name,
                            x1 = x1.coerceIn(0f, 1f),
                            y1 = y1.coerceIn(CurveMath.Y_MIN, CurveMath.Y_MAX),
                            x2 = x2.coerceIn(0f, 1f),
                            y2 = y2.coerceIn(CurveMath.Y_MIN, CurveMath.Y_MAX),
                        ),
                    )
                }
            }
        }.getOrDefault(emptyList())
    }

    fun save(context: Context, curves: List<NamedCurve>) {
        runCatching {
            val array = JSONArray()
            for (c in curves) {
                array.put(
                    JSONObject()
                        .put("id", c.id)
                        .put("name", c.name.trim().take(MAX_NAME))
                        .put("x1", c.x1.coerceIn(0f, 1f).toDouble())
                        .put("y1", c.y1.coerceIn(CurveMath.Y_MIN, CurveMath.Y_MAX).toDouble())
                        .put("x2", c.x2.coerceIn(0f, 1f).toDouble())
                        .put("y2", c.y2.coerceIn(CurveMath.Y_MIN, CurveMath.Y_MAX).toDouble()),
                )
            }
            context.getSharedPreferences(PREFS, Context.MODE_PRIVATE).edit().putString(KEY, array.toString()).apply()
        }
    }

    fun add(context: Context, current: List<NamedCurve>, name: String, x1: Float, y1: Float, x2: Float, y2: Float): List<NamedCurve> {
        val clean = name.replace('\n', ' ').trim().take(MAX_NAME)
        if (clean.isEmpty()) return current
        val created = NamedCurve(
            id = UUID.randomUUID().toString(),
            name = clean,
            x1 = x1.coerceIn(0f, 1f),
            y1 = y1.coerceIn(CurveMath.Y_MIN, CurveMath.Y_MAX),
            x2 = x2.coerceIn(0f, 1f),
            y2 = y2.coerceIn(CurveMath.Y_MIN, CurveMath.Y_MAX),
        )
        val next = listOf(created) + current
        save(context, next)
        return next
    }

    fun rename(context: Context, current: List<NamedCurve>, id: String, name: String): List<NamedCurve> {
        val clean = name.replace('\n', ' ').trim().take(MAX_NAME)
        if (clean.isEmpty()) return current
        val next = current.map { if (it.id == id) it.copy(name = clean) else it }
        save(context, next)
        return next
    }

    fun delete(context: Context, current: List<NamedCurve>, id: String): List<NamedCurve> {
        val next = current.filterNot { it.id == id }
        save(context, next)
        return next
    }

    fun nextDefaultIndex(current: List<NamedCurve>, format: (Int) -> String): Int {
        val used = current.mapTo(HashSet()) { it.name }
        var index = 1
        while (format(index) in used) index++
        return index
    }
}
