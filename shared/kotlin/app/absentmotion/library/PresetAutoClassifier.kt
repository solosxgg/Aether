package app.absentmotion.library

import app.absentmotion.model.Keyframe
import app.absentmotion.model.Layer
import app.absentmotion.model.MotionSlot
import app.absentmotion.model.SELECTIVE_TEXT_FILL_ID
import app.absentmotion.model.Scene
import app.absentmotion.model.TEXT_ANIMATOR_TAG
import app.absentmotion.model.TEXT_ANIM_CONFIG
import app.absentmotion.model.XmlNode
import app.absentmotion.model.effects
import app.absentmotion.model.finiteFloat
import app.absentmotion.model.keyframes
import app.absentmotion.model.motion
import kotlin.math.abs
import kotlin.math.hypot
import kotlin.math.max
import kotlin.math.min

/**
 * Deterministic, rule-based auto-categorizer for saved and imported presets.
 * Inspects effects, transform/keyframe curves, layer type, and (only as a low-weight tiebreaker)
 * preset name and tags.
 */
object PresetAutoClassifier {
    private const val CONFIDENCE_THRESHOLD = 1.5f

    private val CORE_CC_EFFECTS = setOf(
        "exposure", "gamma", "hue", "saturation", "huesaturation", "hueshift",
        "saturationvibrance", "hsl", "curves", "lut", "colorbalance", "color_balance",
        "coloradjust", "colorwheels", "colortune", "colortune2", "temperature",
        "colortemperature", "tint", "vibrance", "channelremap", "channel_remap",
        "channelmap", "channelremaphsv", "channelmaphsv", "channelmixer", "colorize",
        "liftgammagain", "lift_gamma_gain", "brightnesscontrast", "brightness_contrast",
        "highlightshadow", "highlights_shadows", "levels", "gradientmap", "duotone",
        "sepia", "splittone", "spotcolor", "replacecolor", "palettemap", "spectralmap",
        "posterize", "threshold", "invert", "retrodither",
    )

    private val SUPPORT_CC_EFFECTS = setOf(
        "vignette", "glow", "softglow", "warmglow", "darkglow", "deepglow",
        "lightglow", "gradientoverlay", "gradientoverlay2", "fourcolor",
        "filmgrain", "sharpen", "unsharpmask", "denoise",
    )

    private val SHAKE_EFFECTS = setOf(
        "shake", "s_shake", "autoshake", "beatshake", "oscillate", "oscillate2",
        "oscillate3", "swing", "randomjitter", "random_jitter", "randomdisplace",
        "wiggle", "beatrotate",
    )

    private val TILE_TRANSITION_EFFECTS = setOf(
        "tiles", "tile", "motiontile", "motion_tile", "tilerotate", "tileshift",
        "hexagontiling", "hexagontileshift", "hexagontilerotate", "mirror",
    )

    private val BLUR_TRANSITION_EFFECTS = setOf(
        "directionalblur", "motionblur", "motionblur2", "motionblur3", "motionblur4",
        "shutterblur", "radialblur", "zoomstreaks", "linearstreaks", "spinblur",
        "spinstreaks", "vortexblur", "warpblur", "chromaticzoomblur", "smear",
    )

    private val DISPLACE_TRANSITION_EFFECTS = setOf(
        "glitch", "beatglitch", "rgbsplit", "beatrgbsplit", "displacementmap",
        "displacemap2", "displacemap3", "polardisplacement", "noisedisplace",
        "wavewarp", "fractalwarp", "datamosh", "pixelsort", "stretch", "stretchaxis",
        "spin", "whip", "pagecurl", "wipe", "radialwipe", "dissolve", "blockdissolve",
        "fade", "squeeze",
    )

    private val ZOOM_EFFECTS = setOf(
        "beatzoom", "scaleassist", "pulsesize",
    )

    private val TEXT_EFFECTS = setOf(
        "selective_text_fill", "textspacing", "texttransform", "textprogress",
        "textrandomizer", "textshake", "textblips", "textexplosion", "textpath",
        "textpresets", "fontweight", "countupdown", "ransomnote", "timecode",
    )

    fun classify(
        scene: Scene,
        tags: List<String> = emptyList(),
    ): PresetClassificationResult {
        val layers = collectInspectableLayers(scene)
        if (layers.isEmpty()) {
            return classifyByNameFallback(scene.title, tags)
        }
        val primary = layers.firstOrNull { it.effects.isNotEmpty() || hasTransformKeyframes(it) } ?: layers.first()
        return classifyLayer(
            layer = primary,
            allLayers = layers,
            sceneTitle = scene.title,
            sceneWidth = scene.width.toFloat().coerceAtLeast(1f),
            sceneHeight = scene.height.toFloat().coerceAtLeast(1f),
            tags = tags,
        )
    }

    fun classify(
        layer: Layer,
        presetName: String = layer.label,
        sceneWidth: Int = 1080,
        sceneHeight: Int = 1920,
        tags: List<String> = emptyList(),
    ): PresetClassificationResult {
        return classifyLayer(
            layer = layer,
            allLayers = listOf(layer),
            sceneTitle = presetName,
            sceneWidth = sceneWidth.toFloat().coerceAtLeast(1f),
            sceneHeight = sceneHeight.toFloat().coerceAtLeast(1f),
            tags = tags,
        )
    }

    private fun classifyLayer(
        layer: Layer,
        allLayers: List<Layer>,
        sceneTitle: String,
        sceneWidth: Float,
        sceneHeight: Float,
        tags: List<String>,
    ): PresetClassificationResult {
        val scores = linkedMapOf(
            PresetCategory.SHAKE to 0f,
            PresetCategory.ZOOM to 0f,
            PresetCategory.TRANSITION to 0f,
            PresetCategory.CC to 0f,
            PresetCategory.TEXT to 0f,
        )
        val reasons = linkedMapOf<PresetCategory, String>()

        val effectNodes = allLayers.flatMap { it.effects }
        val normalizedEffects = effectNodes.mapNotNull { it["id"]?.let(::normalizeEffectId) }
        val effectSet = normalizedEffects.toSet()

        // 1. Effects inspection
        var coreCcCount = 0
        var supportCcCount = 0
        for (fx in normalizedEffects) {
            when {
                fx in CORE_CC_EFFECTS -> {
                    coreCcCount++
                    addScore(scores, PresetCategory.CC, 3.2f)
                }
                fx in SUPPORT_CC_EFFECTS -> {
                    supportCcCount++
                    addScore(scores, PresetCategory.CC, 1.8f)
                }
                fx in SHAKE_EFFECTS -> {
                    addScore(scores, PresetCategory.SHAKE, 4.2f)
                    reasons.putIfAbsent(PresetCategory.SHAKE, "Shake/oscillation effect ($fx)")
                }
                fx == "turbulentdisplace" || fx == "turbulent_displace" -> {
                    val hasMotion = effectNodes.any { normalizeEffectId(it["id"].orEmpty()) == fx && it.children.any { p -> p.children.any { kf -> kf.name == "kf" } } }
                    val shakeHint = hasShakeKeyword(sceneTitle, tags)
                    if (shakeHint || hasMotion) {
                        addScore(scores, PresetCategory.SHAKE, if (shakeHint) 3.8f else 2.2f)
                        reasons.putIfAbsent(PresetCategory.SHAKE, "Turbulent shake displacement")
                    } else {
                        addScore(scores, PresetCategory.TRANSITION, 1.8f)
                    }
                }
                fx in ZOOM_EFFECTS -> {
                    addScore(scores, PresetCategory.ZOOM, 3.5f)
                    reasons.putIfAbsent(PresetCategory.ZOOM, "Zoom effect ($fx)")
                }
                fx in TEXT_EFFECTS -> {
                    val w = if (fx == "textshake") 3.6f else 4.8f
                    addScore(scores, PresetCategory.TEXT, w)
                    if (fx == "textshake") addScore(scores, PresetCategory.SHAKE, 1.6f)
                    reasons.putIfAbsent(PresetCategory.TEXT, "Text preset effect ($fx)")
                }
                fx in BLUR_TRANSITION_EFFECTS -> {
                    addScore(scores, PresetCategory.TRANSITION, 2.8f)
                    reasons.putIfAbsent(PresetCategory.TRANSITION, "Motion/directional blur transition")
                }
                fx in DISPLACE_TRANSITION_EFFECTS -> {
                    val w = if (fx == "fade") 1.8f else 3.2f
                    addScore(scores, PresetCategory.TRANSITION, w)
                    reasons.putIfAbsent(PresetCategory.TRANSITION, "Transition effect ($fx)")
                }
            }
        }

        if (coreCcCount > 0 || supportCcCount >= 2 || (supportCcCount == 1 && !hasStrongMotion(layer, sceneWidth, sceneHeight))) {
            reasons.putIfAbsent(
                PresetCategory.CC,
                if (coreCcCount > 0) "Color grading effects" else "Grading glow & look",
            )
        }

        // 2. Transform & keyframe curve inspection
        val transform = layer.node.child("transform")
        val locKeys = transform?.child("location")?.keyframes.orEmpty()
        val rotKeys = transform?.child("rotation")?.keyframes.orEmpty()
        val tiltKeys = transform?.child("tilt")?.keyframes.orEmpty()
        val scaleKeys = transform?.child("scale")?.keyframes.orEmpty()
        val opacityKeys = transform?.child("opacity")?.keyframes.orEmpty()

        val durationMs = (layer.endTime - layer.startTime).coerceAtLeast(1)

        val locMotion = analyzeVecMotion(locKeys, durationMs)
        val rotMotion = analyzeScalarMotion(rotKeys, durationMs)
        val tiltMotion = analyzeVecMotion(tiltKeys, durationMs)
        val scaleMotion = analyzeScaleMotion(scaleKeys)
        val zDepthDelta = analyzeZDepthDelta(locKeys)

        val hasTileEffect = effectSet.any { it in TILE_TRANSITION_EFFECTS }
        val hasBlurTransition = effectSet.any { it in BLUR_TRANSITION_EFFECTS }
        val hasLargeSweep = locMotion.maxSpan >= max(140f, min(sceneWidth, sceneHeight) * 0.22f) ||
            rotMotion.maxSpan >= 35f ||
            scaleMotion.ratio >= 1.65f ||
            scaleMotion.minVal <= 0.45f && scaleMotion.maxVal >= 0.9f

        // Shake oscillation keyframes (high-frequency alternating direction reversals or cyclic/random easing)
        val shakeOscillation = locMotion.reversals >= 2 ||
            rotMotion.reversals >= 2 ||
            tiltMotion.reversals >= 2 ||
            hasOscillatingEasing(locKeys) ||
            hasOscillatingEasing(rotKeys) ||
            (locMotion.rapidCount >= 4 && locMotion.reversals >= 1) ||
            (rotMotion.rapidCount >= 4 && rotMotion.reversals >= 1)

        if (shakeOscillation) {
            val strength = if (locMotion.reversals >= 3 || rotMotion.reversals >= 3) 4.6f else 3.6f
            addScore(scores, PresetCategory.SHAKE, strength)
            reasons.putIfAbsent(PresetCategory.SHAKE, "Oscillating position/rotation keyframes")
        }

        // Transition: tiles + large sweep, blur + sweep, clip in/out structures, or whip pan
        val hasInOutStructure = layer.node["genIn"] != null ||
            layer.node["genOut"] != null ||
            layer.motion(MotionSlot.In) != null ||
            layer.motion(MotionSlot.Out) != null ||
            effectNodes.any { it["gen"] == "in" || it["gen"] == "out" }

        if (hasTileEffect && (hasLargeSweep || hasBlurTransition || locMotion.keyCount >= 2 || rotMotion.keyCount >= 2 || scaleMotion.keyCount >= 2)) {
            addScore(scores, PresetCategory.TRANSITION, 5.2f)
            reasons[PresetCategory.TRANSITION] = "Motion tile + sweep transition"
        } else if (hasTileEffect) {
            addScore(scores, PresetCategory.TRANSITION, 2.5f)
            reasons.putIfAbsent(PresetCategory.TRANSITION, "Tile transition setup")
        }

        if (hasBlurTransition && hasLargeSweep) {
            addScore(scores, PresetCategory.TRANSITION, 3.0f)
            reasons.putIfAbsent(PresetCategory.TRANSITION, "Sweep + directional blur transition")
        }

        if (hasInOutStructure) {
            addScore(scores, PresetCategory.TRANSITION, 3.0f)
            reasons.putIfAbsent(PresetCategory.TRANSITION, "Clip in/out transition")
        }

        if (opacityKeys.size >= 2 && (hasLargeSweep || hasBlurTransition) && (opacityKeys.first().v.finiteFloat() == 0f || opacityKeys.last().v.finiteFloat() == 0f)) {
            addScore(scores, PresetCategory.TRANSITION, 1.8f)
        }

        // Zoom: significant scale / Z-depth curve without tile/whip transition dominance
        val hasZoomCurve = scaleMotion.ratio >= 1.18f || scaleMotion.delta >= 0.18f || zDepthDelta >= 40f
        if (hasZoomCurve) {
            var zoomScore = if (scaleMotion.ratio >= 1.35f || zDepthDelta >= 80f) 3.8f else 2.9f
            if (scaleMotion.hasOvershootOrBounce) zoomScore += 1.0f
            // If tiles + huge positional/rotational whip exist, transition stays ahead
            if (hasTileEffect && (locMotion.maxSpan >= 140f || rotMotion.maxSpan >= 35f || hasBlurTransition)) {
                zoomScore *= 0.45f
            }
            addScore(scores, PresetCategory.ZOOM, zoomScore)
            reasons.putIfAbsent(
                PresetCategory.ZOOM,
                if (scaleMotion.hasOvershootOrBounce) "Bounce/overshoot scale zoom curve"
                else if (zDepthDelta >= 40f) "Z-depth zoom curve"
                else "Scale zoom keyframe curve",
            )
        }

        // 3. Text layer inspection
        val isTextLayer = layer.kind == "text"
        val hasTextAnim = layer.node.child(TEXT_ANIM_CONFIG)?.let { cfg ->
            cfg["perCharacter3D"] == "true" || cfg.children.any { it.name == TEXT_ANIMATOR_TAG }
        } == true
        val hasSelectiveTextFill = effectSet.any { it == "selective_text_fill" || it == normalizeEffectId(SELECTIVE_TEXT_FILL_ID) }
        val hasTextStyling = isTextLayer && (
            !layer.node["font"].isNullOrBlank() ||
                (layer.node["size"]?.finiteFloat() ?: 18f) != 18f ||
                !layer.node["_letterSpacing"].isNullOrBlank() ||
                !layer.node["_lineSpacing"].isNullOrBlank() ||
                layer.node.child("border") != null ||
                layer.node.child("shadow") != null ||
                layer.node["threeD"] == "true"
            )

        if (hasSelectiveTextFill || hasTextAnim) {
            addScore(scores, PresetCategory.TEXT, 5.2f)
            reasons[PresetCategory.TEXT] = if (hasSelectiveTextFill) "Selective Text Fill preset" else "Text animator / 3D text preset"
        } else if (isTextLayer) {
            val motionDominates = scores.getValue(PresetCategory.SHAKE) >= 3.0f ||
                scores.getValue(PresetCategory.TRANSITION) >= 3.0f ||
                scores.getValue(PresetCategory.ZOOM) >= 3.0f ||
                scores.getValue(PresetCategory.CC) >= 3.0f
            if (!motionDominates) {
                addScore(scores, PresetCategory.TEXT, if (hasTextStyling) 2.8f else 2.0f)
                reasons.putIfAbsent(PresetCategory.TEXT, "Text styling preset")
            }
        }

        // 4. Low-weight name & tags tiebreaker (cannot clear threshold alone)
        applyNameTiebreaker(scores, sceneTitle, tags)

        // Pick winner
        val ranked = scores.entries.sortedByDescending { it.value }
        val top = ranked.first()
        val secondScore = ranked.getOrNull(1)?.value ?: 0f

        if (top.value < CONFIDENCE_THRESHOLD) {
            return PresetClassificationResult(
                category = PresetCategory.CUSTOM,
                reason = "Custom layer preset",
                confidence = (top.value / CONFIDENCE_THRESHOLD).coerceIn(0.1f, 0.49f),
            )
        }

        // If CC is present with grading effects alongside minor motion, ensure dominant CC wins;
        // if motion is dominant, motion wins naturally via higher score.
        val margin = (top.value - secondScore).coerceAtLeast(0f)
        val confidence = ((0.55f + (top.value / 10f) + (margin / 6f))).coerceIn(0.55f, 0.99f)
        return PresetClassificationResult(
            category = top.key,
            reason = reasons[top.key] ?: "Detected ${top.key.badgeLabel} preset",
            confidence = confidence,
        )
    }

    private fun classifyByNameFallback(title: String, tags: List<String>): PresetClassificationResult {
        val scores = linkedMapOf(
            PresetCategory.SHAKE to 0f,
            PresetCategory.ZOOM to 0f,
            PresetCategory.TRANSITION to 0f,
            PresetCategory.CC to 0f,
            PresetCategory.TEXT to 0f,
        )
        applyNameTiebreaker(scores, title, tags)
        val top = scores.maxByOrNull { it.value }
        return if (top != null && top.value >= CONFIDENCE_THRESHOLD) {
            PresetClassificationResult(top.key, "Matched preset metadata", 0.55f)
        } else {
            PresetClassificationResult(PresetCategory.CUSTOM, "Custom layer preset", 0.35f)
        }
    }

    private fun applyNameTiebreaker(
        scores: MutableMap<PresetCategory, Float>,
        title: String,
        tags: List<String>,
    ) {
        val corpus = (listOf(title) + tags).joinToString(" ").lowercase()
        if (corpus.isBlank()) return
        fun matchesAny(vararg words: String) = words.any { w -> Regex("\\b${Regex.escape(w)}\\b").containsMatchIn(corpus) }
        if (matchesAny("cc", "grade", "grading", "lut", "color", "colour", "hdr", "cine", "teal", "warm", "film")) {
            addScore(scores, PresetCategory.CC, 0.85f)
        }
        if (matchesAny("shake", "wiggle", "jitter", "oscillate", "impact", "quake", "vibrate")) {
            addScore(scores, PresetCategory.SHAKE, 0.85f)
        }
        if (matchesAny("zoom", "punch", "dolly", "bounce")) {
            addScore(scores, PresetCategory.ZOOM, 0.85f)
        }
        if (matchesAny("transition", "trans", "whip", "swipe", "slide", "glitch", "warp")) {
            addScore(scores, PresetCategory.TRANSITION, 0.85f)
        }
        if (matchesAny("text", "title", "lyric", "lyrics", "typewriter", "typography", "caption")) {
            addScore(scores, PresetCategory.TEXT, 0.85f)
        }
    }

    private fun hasShakeKeyword(title: String, tags: List<String>): Boolean {
        val corpus = (listOf(title) + tags).joinToString(" ").lowercase()
        return listOf("shake", "wiggle", "jitter", "quake", "oscillat").any { it in corpus }
    }

    private fun addScore(scores: MutableMap<PresetCategory, Float>, category: PresetCategory, delta: Float) {
        scores[category] = (scores[category] ?: 0f) + delta
    }

    private fun collectInspectableLayers(scene: Scene): List<Layer> {
        val out = ArrayList<Layer>()
        fun walk(s: Scene) {
            for (layer in s.layers) {
                out += layer
                layer.nested?.let(::walk)
            }
        }
        walk(scene)
        return out
    }

    private fun hasTransformKeyframes(layer: Layer): Boolean {
        val t = layer.node.child("transform") ?: return false
        return listOf("location", "scale", "rotation", "tilt", "skew", "opacity").any {
            t.child(it)?.children?.any { c -> c.name == "kf" } == true
        }
    }

    private fun hasStrongMotion(layer: Layer, sceneWidth: Float, sceneHeight: Float): Boolean {
        val t = layer.node.child("transform") ?: return false
        val loc = analyzeVecMotion(t.child("location")?.keyframes.orEmpty(), (layer.endTime - layer.startTime).coerceAtLeast(1))
        val rot = analyzeScalarMotion(t.child("rotation")?.keyframes.orEmpty(), (layer.endTime - layer.startTime).coerceAtLeast(1))
        val scale = analyzeScaleMotion(t.child("scale")?.keyframes.orEmpty())
        return loc.reversals >= 2 || rot.reversals >= 2 || loc.maxSpan >= min(sceneWidth, sceneHeight) * 0.2f || rot.maxSpan >= 30f || scale.ratio >= 1.25f
    }

    private fun hasOscillatingEasing(keys: List<Keyframe>): Boolean = keys.any { kf ->
        val e = kf.e?.lowercase() ?: return@any false
        "cyclic" in e || "random" in e || "elastic" in e
    }

    private data class MotionMetrics(
        val keyCount: Int,
        val maxSpan: Float,
        val reversals: Int,
        val rapidCount: Int,
    )

    private data class ScaleMetrics(
        val keyCount: Int,
        val minVal: Float,
        val maxVal: Float,
        val ratio: Float,
        val delta: Float,
        val hasOvershootOrBounce: Boolean,
    )

    private fun analyzeVecMotion(keys: List<Keyframe>, durationMs: Int): MotionMetrics {
        if (keys.size < 2) return MotionMetrics(keys.size, 0f, 0, 0)
        val pts = keys.map { kf ->
            val parts = kf.v.split(',')
            floatArrayOf(
                parts.getOrNull(0)?.trim()?.finiteFloat() ?: 0f,
                parts.getOrNull(1)?.trim()?.finiteFloat() ?: 0f,
            )
        }
        var maxSpan = 0f
        for (i in pts.indices) {
            for (j in i + 1 until pts.size) {
                maxSpan = max(maxSpan, hypot(pts[j][0] - pts[i][0], pts[j][1] - pts[i][1]))
            }
        }
        var reversalsX = 0
        var reversalsY = 0
        var prevDx = 0f
        var prevDy = 0f
        var rapid = 0
        for (i in 1 until pts.size) {
            val dx = pts[i][0] - pts[i - 1][0]
            val dy = pts[i][1] - pts[i - 1][1]
            if (abs(dx) > 1.5f) {
                if (prevDx != 0f && dx * prevDx < 0f) reversalsX++
                prevDx = dx
            }
            if (abs(dy) > 1.5f) {
                if (prevDy != 0f && dy * prevDy < 0f) reversalsY++
                prevDy = dy
            }
            val dtMs = (keys[i].t - keys[i - 1].t) * durationMs
            if (dtMs <= 350f) rapid++
        }
        return MotionMetrics(keys.size, maxSpan, max(reversalsX, reversalsY), rapid)
    }

    private fun analyzeScalarMotion(keys: List<Keyframe>, durationMs: Int): MotionMetrics {
        if (keys.size < 2) return MotionMetrics(keys.size, 0f, 0, 0)
        val vals = keys.map { it.v.trim().finiteFloat() ?: 0f }
        val maxSpan = (vals.maxOrNull() ?: 0f) - (vals.minOrNull() ?: 0f)
        var reversals = 0
        var prevD = 0f
        var rapid = 0
        for (i in 1 until vals.size) {
            val d = vals[i] - vals[i - 1]
            if (abs(d) > 0.5f) {
                if (prevD != 0f && d * prevD < 0f) reversals++
                prevD = d
            }
            val dtMs = (keys[i].t - keys[i - 1].t) * durationMs
            if (dtMs <= 350f) rapid++
        }
        return MotionMetrics(keys.size, maxSpan, reversals, rapid)
    }

    private fun analyzeScaleMotion(keys: List<Keyframe>): ScaleMetrics {
        if (keys.size < 2) return ScaleMetrics(keys.size, 1f, 1f, 1f, 0f, false)
        val mags = keys.map { kf ->
            val parts = kf.v.split(',')
            val sx = abs(parts.getOrNull(0)?.trim()?.finiteFloat() ?: 1f)
            val sy = abs(parts.getOrNull(1)?.trim()?.finiteFloat() ?: sx)
            (sx + sy) * 0.5f
        }
        val minVal = mags.minOrNull() ?: 1f
        val maxVal = mags.maxOrNull() ?: 1f
        val delta = maxVal - minVal
        val ratio = maxVal / minVal.coerceAtLeast(0.05f)
        var dirChanges = 0
        var prevD = 0f
        for (i in 1 until mags.size) {
            val d = mags[i] - mags[i - 1]
            if (abs(d) > 0.03f) {
                if (prevD != 0f && d * prevD < 0f) dirChanges++
                prevD = d
            }
        }
        val easingOvershoot = keys.any { kf ->
            val e = kf.e?.lowercase() ?: return@any false
            if ("bounce" in e || "elastic" in e) return@any true
            if (e.startsWith("cubicbezier")) {
                val nums = e.removePrefix("cubicbezier").trim().split(Regex("\\s+")).mapNotNull { it.finiteFloat() }
                nums.size >= 4 && (nums[1] < -0.02f || nums[1] > 1.02f || nums[3] < -0.02f || nums[3] > 1.02f)
            } else false
        }
        return ScaleMetrics(keys.size, minVal, maxVal, ratio, delta, dirChanges >= 1 || easingOvershoot)
    }

    private fun analyzeZDepthDelta(locKeys: List<Keyframe>): Float {
        if (locKeys.size < 2) return 0f
        val zs = locKeys.map { kf -> kf.v.split(',').getOrNull(2)?.trim()?.finiteFloat() ?: 0f }
        return (zs.maxOrNull() ?: 0f) - (zs.minOrNull() ?: 0f)
    }

    internal fun normalizeEffectId(raw: String): String {
        var s = raw.trim().lowercase()
        for (prefix in listOf("absent.", "com.alightcreative.effects.", "com.alightcreative.", "am.")) {
            if (s.startsWith(prefix)) {
                s = s.removePrefix(prefix)
                break
            }
        }
        return s
    }
}
