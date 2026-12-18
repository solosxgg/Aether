package app.absentmotion.library

import app.absentmotion.model.Keyframe
import app.absentmotion.model.Layer
import app.absentmotion.model.TEXT_ANIMATOR_TAG
import app.absentmotion.model.TEXT_ANIM_CONFIG
import app.absentmotion.model.TEXT_PROPS_TAG
import app.absentmotion.model.TEXT_SELECTOR_TAG
import app.absentmotion.model.TextAnimProp
import app.absentmotion.model.XmlNode
import app.absentmotion.model.defaultRangeSelectorNode
import app.absentmotion.model.defaultTextAnimConfigNode
import app.absentmotion.model.formatNumberLocale
import app.absentmotion.model.withChild
import app.absentmotion.model.withKeyframes
import app.absentmotion.platform.Context
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import org.json.JSONArray
import org.json.JSONObject
import java.io.File
import java.util.UUID
import kotlin.math.min

data class UserTextAnimatorPreset(
    val id: String,
    val name: String,
    val config: XmlNode,
    val createdAtMs: Long,
)

data class BuiltInTextAnimatorPreset(
    val id: String,
    val name: String,
    val buildConfig: (durationMs: Int) -> XmlNode,
)

val BuiltInTextAnimatorPresets: List<BuiltInTextAnimatorPreset> = listOf(
    BuiltInTextAnimatorPreset("fade_in", "Fade In") { durMs ->
        offsetRampPreset(durMs, end = 0.45f, durationSec = 1.5f, easeHigh = 0.5f, easing = "cubicBezier 0 0 0.58 1", props = listOf(opacityZero()))
    },
    BuiltInTextAnimatorPreset("slide_up", "Slide Up") { durMs ->
        offsetRampPreset(durMs, end = 0.45f, durationSec = 1.5f, easeHigh = 0.6f, easing = "cubicBezier 0 0 0.58 1", props = listOf(posProp(0f, 64f), opacityZero()))
    },
    BuiltInTextAnimatorPreset("slide_down", "Slide Down") { durMs ->
        offsetRampPreset(durMs, end = 0.45f, durationSec = 1.5f, easeHigh = 0.6f, easing = "cubicBezier 0 0 0.58 1", props = listOf(posProp(0f, -64f), opacityZero()))
    },
    BuiltInTextAnimatorPreset("grow", "Grow") { durMs ->
        offsetRampPreset(durMs, end = 0.45f, durationSec = 1.5f, easeHigh = 0.6f, easing = "cubicBezier 0 0 0.58 1", props = listOf(scaleProp(0f, 0f), opacityZero()))
    },
    BuiltInTextAnimatorPreset("pop", "Pop") { durMs ->
        offsetRampPreset(durMs, end = 0.45f, durationSec = 1.5f, easeHigh = 0f, motionCurve = 2, easing = null, props = listOf(scaleProp(0f, 0f), opacityZero()))
    },
    BuiltInTextAnimatorPreset("typewriter", "Typewriter") { durMs ->
        val endT = min(1f, 1500f / durMs.coerceAtLeast(1))
        val sel = defaultRangeSelectorNode()
            .with("shape", "0")
            .withChild("smoothness", XmlNode("smoothness", mapOf("value" to "0.000000")))
            .withChild("start", XmlNode("start").withKeyframes(listOf(Keyframe(0f, "0.000000"), Keyframe(endT, "1.000000"))))
        val anim = XmlNode(
            TEXT_ANIMATOR_TAG,
            linkedMapOf("id" to "${Layer.newId()}", "name" to "Animator 1", "enabled" to "true"),
            listOf(sel, XmlNode(TEXT_PROPS_TAG, children = listOf(opacityZero()))),
        )
        defaultTextAnimConfigNode().let { it.copy(children = it.children + anim) }
    },
    BuiltInTextAnimatorPreset("rotate", "Rotate") { durMs ->
        offsetRampPreset(durMs, end = 0.45f, durationSec = 1.5f, easeHigh = 0.6f, easing = "cubicBezier 0 0 0.58 1", props = listOf(scaleProp(0f, 0f), zRotProp(180f), opacityZero()))
    },
    BuiltInTextAnimatorPreset("hero", "Hero") { durMs ->
        offsetRampPreset(durMs, end = 0.5f, durationSec = 1.5f, easeHigh = 0.6f, easing = "cubicBezier 0 0 0.58 1", props = listOf(scaleProp(0.6f, 0.6f), blurProp(14f, 14f), opacityZero()))
    },
    BuiltInTextAnimatorPreset("lift", "Lift") { durMs ->
        offsetRampPreset(durMs, end = 0.5f, durationSec = 1.5f, easeHigh = 0.6f, easing = "cubicBezier 0 0 0.58 1", props = listOf(posProp(0f, 46f), blurProp(18f, 18f), opacityZero()))
    },
    BuiltInTextAnimatorPreset("burst", "Burst") { durMs ->
        offsetRampPreset(durMs, end = 0.45f, durationSec = 1.5f, easeHigh = 0.6f, easing = "cubicBezier 0 0 0.58 1", props = listOf(posProp(0f, 8f), scaleProp(0.65f, 0.65f), blurProp(6f, 6f), opacityZero()))
    },
    BuiltInTextAnimatorPreset("bounce_up", "Bounce Up") { durMs ->
        offsetRampPreset(durMs, end = 0.45f, durationSec = 1.6f, easeHigh = 0f, motionCurve = 3, easing = null, props = listOf(posProp(0f, 36f), opacityZero()))
    },
    BuiltInTextAnimatorPreset("bounce_rotate", "Bounce Rotate") { durMs ->
        offsetRampPreset(durMs, end = 0.45f, durationSec = 1.6f, easeHigh = 0f, motionCurve = 3, easing = null, props = listOf(zRotProp(35f), opacityZero()))
    },
    BuiltInTextAnimatorPreset("soft_bounce", "Soft Bounce") { durMs ->
        offsetRampPreset(durMs, end = 0.5f, durationSec = 1.7f, easeHigh = 0f, motionCurve = 4, easing = null, props = listOf(posProp(0f, 44f), opacityZero()))
    },
    BuiltInTextAnimatorPreset("iris", "Iris") { durMs ->
        offsetRampPreset(durMs, end = 0.5f, durationSec = 1.5f, easeHigh = 0.6f, easing = "cubicBezier 0 0 0.58 1", props = listOf(scaleProp(1.4f, 1.4f), blurProp(12f, 12f), opacityZero()))
    },
)

private fun opacityZero(): XmlNode = XmlNode(TextAnimProp.Opacity.key, mapOf("value" to "0.000000"))
private fun posProp(x: Float, y: Float): XmlNode = XmlNode(TextAnimProp.Position.key, mapOf("value" to "${formatNumberLocale(x)},${formatNumberLocale(y)},0.000000"))
private fun scaleProp(x: Float, y: Float): XmlNode = XmlNode(TextAnimProp.Scale.key, mapOf("value" to "${formatNumberLocale(x)},${formatNumberLocale(y)},1.000000"))
private fun zRotProp(deg: Float): XmlNode = XmlNode(TextAnimProp.ZRotation.key, mapOf("value" to formatNumberLocale(deg)))
private fun blurProp(x: Float, y: Float): XmlNode = XmlNode(TextAnimProp.Blur.key, mapOf("value" to "${formatNumberLocale(x)},${formatNumberLocale(y)}"))

private fun offsetRampPreset(
    durMs: Int,
    end: Float,
    durationSec: Float,
    easeHigh: Float,
    motionCurve: Int = 0,
    easing: String?,
    props: List<XmlNode>,
): XmlNode {
    val endT = min(1f, (durationSec * 1000f) / durMs.coerceAtLeast(1))
    val sel = defaultRangeSelectorNode(motionCurve)
        .with("shape", "1")
        .withChild("end", XmlNode("end", mapOf("value" to formatNumberLocale(end))))
        .withChild("easeHigh", XmlNode("easeHigh", mapOf("value" to formatNumberLocale(easeHigh))))
        .withChild(
            "offset",
            XmlNode("offset").withKeyframes(
                listOf(
                    Keyframe(0f, formatNumberLocale(-end)),
                    Keyframe(endT, "1.000000", easing),
                ),
            ),
        )
    val anim = XmlNode(
        TEXT_ANIMATOR_TAG,
        linkedMapOf("id" to "${Layer.newId()}", "name" to "Animator 1", "enabled" to "true"),
        listOf(sel, XmlNode(TEXT_PROPS_TAG, children = props)),
    )
    return defaultTextAnimConfigNode().let { it.copy(children = it.children + anim) }
}

fun Layer.withTextAnimPresetApplied(presetConfig: XmlNode): Layer {
    val refreshed = presetConfig.copy(
        name = TEXT_ANIM_CONFIG,
        children = presetConfig.children.map { child ->
            if (child.name == TEXT_ANIMATOR_TAG) child.with("id", "${Layer.newId()}") else child
        },
    )
    return copy(node = node.withChild(TEXT_ANIM_CONFIG, refreshed))
}

object TextAnimatorPresetStore {
    private const val FILE_NAME = "text-animator-presets.json"

    private fun storeFile(context: Context): File = File(context.filesDir, FILE_NAME)

    suspend fun load(context: Context): List<UserTextAnimatorPreset> = withContext(Dispatchers.IO) {
        readPresets(storeFile(context))
    }

    suspend fun save(context: Context, name: String, config: XmlNode): List<UserTextAnimatorPreset> = withContext(Dispatchers.IO) {
        saveSync(storeFile(context), name, config)
    }

    suspend fun rename(context: Context, id: String, newName: String): List<UserTextAnimatorPreset> = withContext(Dispatchers.IO) {
        renameSync(storeFile(context), id, newName)
    }

    suspend fun delete(context: Context, id: String): List<UserTextAnimatorPreset> = withContext(Dispatchers.IO) {
        deleteSync(storeFile(context), id)
    }

    fun readPresets(file: File): List<UserTextAnimatorPreset> {
        if (!file.isFile) return emptyList()
        return runCatching {
            val arr = JSONArray(file.readText(Charsets.UTF_8))
            buildList {
                for (i in 0 until arr.length()) {
                    val obj = arr.optJSONObject(i) ?: continue
                    val id = obj.optString("id").takeIf { it.isNotBlank() } ?: continue
                    val name = obj.optString("name").takeIf { it.isNotBlank() } ?: continue
                    val cfgObj = obj.optJSONObject("config") ?: continue
                    val cfg = jsonToXmlNode(cfgObj) ?: continue
                    if (cfg.name != TEXT_ANIM_CONFIG) continue
                    add(UserTextAnimatorPreset(id, name, cfg, obj.optLong("createdAtMs", 0L)))
                }
            }
        }.getOrDefault(emptyList())
    }

    fun saveSync(file: File, name: String, config: XmlNode): List<UserTextAnimatorPreset> {
        val cleanName = name.trim().ifEmpty { return readPresets(file) }
        val normalizedConfig = normalizeConfigForPreset(config)
        val entry = UserTextAnimatorPreset(
            id = UUID.randomUUID().toString(),
            name = cleanName,
            config = normalizedConfig,
            createdAtMs = System.currentTimeMillis(),
        )
        val updated = listOf(entry) + readPresets(file)
        writePresets(file, updated)
        return updated
    }

    fun renameSync(file: File, id: String, newName: String): List<UserTextAnimatorPreset> {
        val clean = newName.trim().ifEmpty { return readPresets(file) }
        val updated = readPresets(file).map { if (it.id == id) it.copy(name = clean) else it }
        writePresets(file, updated)
        return updated
    }

    fun deleteSync(file: File, id: String): List<UserTextAnimatorPreset> {
        val updated = readPresets(file).filterNot { it.id == id }
        writePresets(file, updated)
        return updated
    }

    fun writePresets(file: File, presets: List<UserTextAnimatorPreset>) {
        file.parentFile?.mkdirs()
        val arr = JSONArray()
        for (p in presets) {
            arr.put(
                JSONObject()
                    .put("id", p.id)
                    .put("name", p.name)
                    .put("createdAtMs", p.createdAtMs)
                    .put("config", xmlNodeToJson(p.config)),
            )
        }
        val part = File(file.parentFile, "${file.name}.part")
        part.writeText(arr.toString(), Charsets.UTF_8)
        if (!part.renameTo(file)) {
            file.writeText(arr.toString(), Charsets.UTF_8)
            part.delete()
        }
    }

    private fun normalizeConfigForPreset(config: XmlNode): XmlNode {
        val children = config.children.mapNotNull { child ->
            when (child.name) {
                TEXT_ANIMATOR_TAG -> child
                "groupingAlignment" -> child
                TEXT_SELECTOR_TAG, TEXT_PROPS_TAG -> child
                else -> null
            }
        }
        return config.copy(name = TEXT_ANIM_CONFIG, children = children)
    }

    private fun xmlNodeToJson(node: XmlNode): JSONObject {
        val obj = JSONObject().put("tag", node.name)
        if (node.attrs.isNotEmpty()) {
            val attrsObj = JSONObject()
            for ((k, v) in node.attrs) attrsObj.put(k, v)
            obj.put("attrs", attrsObj)
        }
        if (node.children.isNotEmpty()) {
            val ch = JSONArray()
            for (c in node.children) ch.put(xmlNodeToJson(c))
            obj.put("children", ch)
        }
        return obj
    }

    private fun jsonToXmlNode(obj: JSONObject): XmlNode? {
        val tag = obj.optString("tag").takeIf { it.isNotBlank() } ?: return null
        val attrs = linkedMapOf<String, String>()
        obj.optJSONObject("attrs")?.let { attrsObj ->
            val keys = attrsObj.keys()
            while (keys.hasNext()) {
                val k = keys.next()
                attrs[k] = attrsObj.optString(k)
            }
        }
        val children = ArrayList<XmlNode>()
        obj.optJSONArray("children")?.let { ch ->
            for (i in 0 until ch.length()) {
                ch.optJSONObject(i)?.let(::jsonToXmlNode)?.let { children += it }
            }
        }
        return XmlNode(tag, attrs, children)
    }
}
