package app.absentmotion.lyrics

import app.absentmotion.library.BuiltInTextAnimatorPreset
import app.absentmotion.library.UserTextAnimatorPreset
import app.absentmotion.library.withTextAnimPresetApplied
import app.absentmotion.model.Layer
import app.absentmotion.model.PropRef
import app.absentmotion.model.Scene
import app.absentmotion.model.StyleColors
import app.absentmotion.model.XmlNode
import app.absentmotion.model.content
import app.absentmotion.model.font
import app.absentmotion.model.formatFloats
import app.absentmotion.model.textAlign
import app.absentmotion.model.textSize
import app.absentmotion.model.withContent
import kotlin.math.max
import kotlin.math.min

internal sealed interface LyricAnimatorChoice {
    val label: String

    data class BuiltIn(val preset: BuiltInTextAnimatorPreset) : LyricAnimatorChoice {
        override val label: String get() = preset.name
    }

    data class User(val preset: UserTextAnimatorPreset) : LyricAnimatorChoice {
        override val label: String get() = preset.name
    }
}

internal object LyricsLayerBuilder {

    fun buildLayers(
        scene: Scene,
        lines: List<LyricLine>,
        template: Layer? = null,
        animator: LyricAnimatorChoice? = null,
        audioEndMs: Int? = null,
    ): List<Layer> {
        if (lines.isEmpty()) return emptyList()
        val blankTemplate = template != null && template.content.isBlank()
        val font = template?.font?.takeIf { it.isNotBlank() } ?: "googlefonts?name=Roboto&weight=700"
        val size = template?.textSize?.takeIf { it > 0f } ?: 36f
        val rawColor = if (
            template != null &&
            template.fillType == "color" &&
            template.element(PropRef.FillColor) != null &&
            !(blankTemplate && template.fillColor == 0xFF7F7F7F.toInt())
        ) {
            template.fillColor
        } else {
            StyleColors.White
        }
        val color = if ((rawColor ushr 24) == 0) StyleColors.White else rawColor
        val align = if (
            template != null &&
            template.node["align"] != null &&
            !(blankTemplate && template.textAlign == "left")
        ) {
            template.textAlign
        } else {
            "center"
        }
        val wrap = template?.node?.get("wrapWidth")?.takeUnless { blankTemplate && it == "512" }
            ?: "${max(256, (scene.width * 0.84f).toInt())}"
        val loc = if (template?.node?.child("transform")?.child("location") != null) template.location else null
        val locX = loc?.getOrNull(0) ?: (scene.width / 2f)
        val locY = loc?.getOrNull(1) ?: (scene.height / 2f)
        val locZ = loc?.getOrNull(2) ?: 0f
        val opacity = if (template?.node?.child("transform")?.child("opacity") != null) {
            template.opacity.coerceIn(0f, 1f)
        } else {
            1f
        }

        var validLines = lines.filter { it.startMs != null && it.text.isNotBlank() }
        val audioCap = audioEndMs
        if (audioCap != null) {
            validLines = validLines.mapNotNull { line ->
                val startMs = line.startMs
                if (startMs == null || startMs >= audioCap) null
                else {
                    val rawEnd = (line.endMs ?: (startMs + 2000)).coerceAtLeast(startMs + 100)
                    val endMs = min(rawEnd, audioCap).coerceAtLeast(startMs + 100)
                    line.copy(endMs = endMs)
                }
            }
        }
        if (validLines.isEmpty()) return emptyList()

        val starts = validLines.map { scene.frameAt(it.startMs!!) }
        return validLines.mapIndexed { idx, line ->
            val startFrame = starts[idx]
            val rawEndMs = (line.endMs ?: (line.startMs!! + 2000)).coerceAtLeast(line.startMs!! + 100)
            val nextStartFrame = starts.getOrNull(idx + 1) ?: Int.MAX_VALUE
            val endFrame = max(startFrame, min(scene.frameAt(rawEndMs - 1), nextStartFrame - 1))
            val startTime = scene.frameStart(startFrame)
            val endTime = scene.frameEnd(endFrame)
            val durMs = max(120, endTime - startTime)

            val labelText = line.text.replace('\n', ' ').trim().take(28)
            var layer = Layer(
                XmlNode(
                    "text",
                    linkedMapOf(
                        "id" to "${Layer.newId()}",
                        "label" to labelText,
                        "startTime" to "$startTime",
                        "endTime" to "$endTime",
                        "fillType" to "color",
                        "mediaFillMode" to "fill",
                        "size" to formatFloats(floatArrayOf(size)),
                        "font" to font,
                        "wrapWidth" to wrap,
                        "align" to align,
                        "textMetrics" to "pixel",
                    ),
                ),
            )
                .withTransform("location", locX, locY, locZ)
                .withTransform("opacity", opacity)
                .withFill("color", color)
                .withContent(line.text)

            if (template != null) {
                val styleChildren = template.node.children.filter { it.name == "border" || it.name == "shadow" }
                if (styleChildren.isNotEmpty()) {
                    layer = layer.copy(node = layer.node.copy(children = layer.node.children + styleChildren))
                }
            }

            if (animator != null) {
                val cfg = when (animator) {
                    is LyricAnimatorChoice.BuiltIn -> animator.preset.buildConfig(durMs)
                    is LyricAnimatorChoice.User -> animator.preset.config
                }
                layer = layer.withTextAnimPresetApplied(cfg)
            }
            layer
        }
    }

    fun applyToScene(
        scene: Scene,
        layers: List<Layer>,
        replaceLayerId: Long? = null,
    ): Scene {
        var next = if (replaceLayerId != null) scene.remove(replaceLayerId) else scene
        for (layer in layers) {
            next = next.add(layer)
        }
        return next
    }
}
