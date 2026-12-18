package app.absentmotion.library

import android.graphics.BitmapFactory
import android.media.MediaMetadataRetriever
import androidx.exifinterface.media.ExifInterface
import app.absentmotion.R
import app.absentmotion.effects.EffectDefinition
import app.absentmotion.effects.EffectParam
import app.absentmotion.fonts.FontCatalog
import app.absentmotion.fonts.FontName
import app.absentmotion.fonts.GoogleFamily
import app.absentmotion.fonts.googleFontFor
import app.absentmotion.i18n.txt
import app.absentmotion.model.Easing
import app.absentmotion.model.Keyframe
import app.absentmotion.model.Layer
import app.absentmotion.model.NATIVE_AMVER
import app.absentmotion.model.Scene
import app.absentmotion.model.TimeInterpolation
import app.absentmotion.model.XmlNode
import app.absentmotion.model.cameraFovOf
import app.absentmotion.model.cameraZoomOf
import app.absentmotion.model.exifOrientation
import app.absentmotion.model.formatColor
import app.absentmotion.model.formatFloats
import app.absentmotion.model.withKeyframes
import app.absentmotion.model.withPlainLineBreaks
import app.absentmotion.platform.readAtMost
import org.json.JSONArray
import org.json.JSONObject
import java.io.File
import java.io.InputStream
import java.net.URLDecoder
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.security.MessageDigest
import java.util.Base64
import java.util.Locale
import kotlin.math.abs
import kotlin.math.cos
import kotlin.math.max
import kotlin.math.min
import kotlin.math.roundToInt
import kotlin.math.sin

internal object NovaImporter {
    private val BlendModes = arrayOf(
        "normal", "darken", "multiply", "color-burn", "linear-burn", "lighten",
        "screen", "color-dodge", "linear-dodge", "overlay", "soft-light", "hard-light",
        "vivid-light", "linear-light", "pin-light", "diff", "exclusion", "subtract",
        "divide", "lighter-color", "darker-color", "soft-overlay", "hue", "saturation",
        "color", "luminance",
    )

    private val EffectAliases = mapOf(
        "com.alightcreative.effects.gaussianblurplus" to "absent.gaussianblur",
        "com.alightcreative.effects.solid_color_wipe" to "absent.wipe",
        "nova.effect.ransomnote" to "absent.ransomnote",
        "nova.effect.notaderesgate" to "absent.ransomnote",
    )

    private val VideoExtensions = setOf("mp4", "m4v", "mov", "mkv", "webm", "3gp", "avi", "ts")
    private val ImageExtensions = setOf("jpg", "jpeg", "png", "webp", "gif", "bmp", "heic", "heif")
    private val NonVisualKinds = setOf("audio", "camera", "null", "light")

    private val CatalogFamilies: List<GoogleFamily> by lazy {
        FontCatalog.entries.groupBy { it.name.family }.map { (family, entries) ->
            GoogleFamily(
                family = family,
                category = entries.first().category,
                weights = entries.filter { !it.name.italic }.map { it.name.weight }.toSet(),
                italics = entries.filter { it.name.italic }.map { it.name.weight }.toSet(),
            )
        }
    }

    private data class MediaProbe(
        val width: Int,
        val height: Int,
        val orientation: Int,
        val durationUs: Long,
        val mime: String,
    ) {
        val displayWidth: Int get() = if (orientation == 90 || orientation == 270) height else width
        val displayHeight: Int get() = if (orientation == 90 || orientation == 270) width else height
    }

    private data class NovaKey(val t: Float, val v: FloatArray, val outgoingEase: String?)

    fun import(
        importer: Importer,
        open: () -> InputStream,
        files: Set<String>,
        onProgress: (Float) -> Unit,
    ): List<ImportReport> {
        val projectEntry = pickEntry(files, "projeto.json") ?: pickEntry(files, "projeto-reserva.json")
            ?: throw ImportFailed(txt(R.string.library_err_no_project))
        val prefix = projectEntry.substringBeforeLast('/', "").let { if (it.isEmpty()) "" else "$it/" }
        val manifestEntry = pickEntry(files, "manifesto.json", prefix) ?: pickEntry(files, "manifesto-reserva.json", prefix)
        val capaEntry = pickEntry(files, "capa.png", prefix)
        val midiaPrefix = "${prefix}midia/"

        var projectText: String? = null
        var manifestText: String? = null
        var capaBytes: ByteArray? = null
        val id = importer.store.newId()
        val mediaDir = importer.store.mediaDir(id)
        val marker = File(mediaDir, ImportMarker)
        val written = ArrayList<File>()
        val extracted = HashMap<String, File>()
        val usedNames = hashSetOf(ImportMarker)
        var budget = importer.limits.unpacked

        fun freeName(raw: String): String {
            val clean = Importer.portable(raw)
            return (sequenceOf(clean) + generateSequence(2) { it + 1 }.map { "${it}_$clean" }).first {
                usedNames.add(it.lowercase(Locale.ROOT))
            }
        }

        try {
            marker.parentFile?.mkdirs()
            marker.createNewFile()
            val mediaCount = files.count { it.startsWith(midiaPrefix) || it.startsWith("midia/") }
            val totalSteps = (mediaCount + 2).coerceAtLeast(1)
            var done = 0
            onProgress(0.15f)
            Importer.eachEntry(open, importer.limits) { name, input ->
                when {
                    name == projectEntry -> {
                        projectText = Importer.readText(input, Importer.OwnXml)
                        done++
                        onProgress(0.15f + 0.55f * done / totalSteps)
                    }
                    name == manifestEntry -> {
                        manifestText = Importer.readText(input, Importer.MaxXml)
                        done++
                        onProgress(0.15f + 0.55f * done / totalSteps)
                    }
                    name == capaEntry -> {
                        capaBytes = input.readAtMost(Importer.MaxThumb + 1).takeIf { it.size <= Importer.MaxThumb && isImageBytes(it) }
                    }
                    name.startsWith(midiaPrefix) || name.startsWith("midia/") -> {
                        val rel = if (name.startsWith(prefix)) name.removePrefix(prefix) else name
                        val leaf = Importer.leaf(name) ?: return@eachEntry
                        val target = File(mediaDir, freeName(leaf))
                        written += target
                        val copied = Importer.copy(input, target, budget)
                        budget -= copied
                        extracted[name] = target
                        extracted[rel] = target
                        done++
                        onProgress(0.15f + 0.55f * done / totalSteps)
                    }
                }
            }

            val rawProject = projectText ?: throw ImportFailed(txt(R.string.library_err_no_project))
            val project = JSONObject(rawProject)
            val manifesto = manifestText?.let { runCatching { JSONObject(it) }.getOrNull() }

            val uriToFile = HashMap<String, File>()
            val leafToFile = HashMap<String, File>()
            for ((path, file) in extracted) {
                Importer.leaf(path)?.let { leafToFile.putIfAbsent(it, file) }
            }
            manifesto?.optJSONArray("midias")?.let { arr ->
                for (i in 0 until arr.length()) {
                    val item = arr.optJSONObject(i) ?: continue
                    val caminho = item.optStr("caminho").trimStart('/')
                    val uriOriginal = item.optStr("uriOriginal")
                    val file = extracted[caminho] ?: extracted["$prefix$caminho"]
                    if (file != null && uriOriginal.isNotEmpty()) {
                        uriToFile[uriOriginal] = file
                        val decoded = decodeUrlSafe(uriOriginal)
                        if (decoded != uriOriginal) uriToFile[decoded] = file
                    }
                }
            }

            val moved = HashMap<String, String>()
            val probed = HashMap<File, MediaProbe>()
            val mediaDecls = LinkedHashMap<String, XmlNode>()

            fun resolveMedia(rawUri: String, isVideoHint: Boolean?): Pair<String, MediaProbe?> {
                if (rawUri.isEmpty()) return "" to null
                val direct = uriToFile[rawUri] ?: uriToFile[decodeUrlSafe(rawUri)] ?: extracted[rawUri.trimStart('/')]
                val byLeaf = if (direct == null && !rawUri.startsWith("content://")) {
                    Importer.leaf(decodeUrlSafe(rawUri))?.let { leafToFile[it] }
                } else null
                val file = direct ?: byLeaf
                if (file != null) {
                    val fileUri = file.toURI().toString()
                    moved[rawUri] = fileUri
                    val info = probed.getOrPut(file) { probeMedia(file, isVideoHint ?: (file.extension.lowercase(Locale.ROOT) in VideoExtensions)) }
                    mediaDecls.putIfAbsent(fileUri, buildMediaNode(fileUri, file.name, file.length(), info))
                    return rawUri to info
                }
                return rawUri to null
            }

            val sceneW = project.optInt("width", 1080).coerceIn(1, 16384)
            val sceneH = project.optInt("height", 1920).coerceIn(1, 16384)
            val fpsNum = project.optInt("fpsNumerator", 60)
            val fpsDen = project.optInt("fpsDenominator", 1).coerceAtLeast(1)
            val fps = (fpsNum.toDouble() / fpsDen).roundToInt().coerceIn(1, 240)
            val durationUs = project.optLong("durationUs", 0L).coerceAtLeast(0L)
            val totalTime = (durationUs / 1000L).toInt().coerceAtLeast(1)
            val bgHex = novaColorHex(project.optJSONArray("background")) ?: "#ff000000"
            val rawTitle = project.optStr("name").ifBlank { manifesto?.optStr("nome").orEmpty() }
            val title = decodeUrlSafe(rawTitle).trim().ifBlank { "Nova Project" }

            onProgress(0.75f)

            val rawLayers = project.optJSONArray("layers") ?: JSONArray()
            val allLayers = (0 until rawLayers.length()).mapNotNull { rawLayers.optJSONObject(it) }
            val uuidToId = HashMap<String, Long>(allLayers.size * 2)
            val takenIds = HashSet<Long>(allLayers.size * 2)
            val layersByUuid = HashMap<String, JSONObject>(allLayers.size * 2)
            for (layer in allLayers) {
                val uuid = layer.optStr("id")
                val nid = generateSequence { Layer.newId() }.first { takenIds.add(it) }
                if (uuid.isNotEmpty()) {
                    uuidToId[uuid] = nid
                    layersByUuid[uuid] = layer
                }
            }
            val groupUuids = allLayers.filter { it.optJSONObject("content")?.optStr("kind") == "group" }
                .mapNotNull { it.optStr("id").takeIf(String::isNotEmpty) }
                .toHashSet()
            val byGroup = LinkedHashMap<String?, MutableList<JSONObject>>()
            for (layer in allLayers) {
                val gid = layer.optStr("groupId").takeIf { it.isNotEmpty() && it in groupUuids }
                byGroup.getOrPut(gid) { ArrayList() }.add(layer)
            }

            fun resolveFont(rawFont: String): String {
                if (rawFont.isBlank()) return FontName.Default.xml
                val cleaned = when {
                    rawFont.startsWith("galeria:") -> rawFont.removePrefix("galeria:")
                    rawFont.startsWith("arquivo:") -> rawFont.removePrefix("arquivo:")
                    else -> rawFont
                }
                val fileName = Importer.leaf(cleaned) ?: cleaned
                if (fileName.isBlank()) return FontName.Default.xml
                val importedXml = FontName("imported", fileName).xml
                if (importer.hasFont(importedXml)) return importedXml
                importer.googleFont(importedXml)?.let { return it }
                googleFontFor(fileName, CatalogFamilies)?.let { return it.xml }
                return importedXml
            }

            val lutFiles = HashMap<String, File>()
            fun extractLut(lutObj: JSONObject): String? {
                val rawB64 = lutObj.optStr("dados").trim()
                if (rawB64.isEmpty()) return null
                val bytes = runCatching { Base64.getDecoder().decode(rawB64) }.getOrNull() ?: return null
                if (bytes.size < 16) return null
                val digest = MessageDigest.getInstance("SHA-256").digest(bytes)
                val hex = digest.take(8).joinToString("") { "%02x".format(it) }
                val isNlut = bytes.size >= 44 && bytes[0] == 'N'.code.toByte() && bytes[1] == 'L'.code.toByte() &&
                    bytes[2] == 'U'.code.toByte() && bytes[3] == 'T'.code.toByte()
                val ext = if (isNlut) "nlut" else "cube"
                val cacheKey = "$hex.$ext"
                val file = lutFiles.getOrPut(cacheKey) {
                    val target = File(mediaDir, freeName("lut_$hex.$ext"))
                    target.parentFile?.mkdirs()
                    target.writeBytes(bytes)
                    written += target
                    target
                }
                return file.absolutePath
            }

            fun convertLayers(items: List<JSONObject>, timeOffsetMs: Int, maskGroup: Boolean): List<XmlNode> {
                val siblingIds = HashMap<String, Long>()
                for (item in items) {
                    val uuid = item.optStr("id")
                    val nid = uuidToId[uuid]
                    if (uuid.isNotEmpty() && nid != null) siblingIds[uuid] = nid
                }
                val maskTargetIndex = if (maskGroup) {
                    val visualIndices = items.indices.filter { idx ->
                        val k = items[idx].optJSONObject("content")?.optStr("kind").orEmpty()
                        k !in NonVisualKinds
                    }
                    if (visualIndices.size >= 2) visualIndices.last() else -1
                } else -1

                val out = ArrayList<XmlNode>(items.size)
                items.forEachIndexed { idx, layer ->
                    val uuid = layer.optStr("id")
                    val layerId = uuidToId[uuid] ?: Layer.newId()
                    val label = layer.optStr("name")
                    val startUs = layer.optLong("startUs", 0L)
                    val endUs = layer.optLong("endUs", 0L).coerceAtLeast(startUs)
                    val startMs = (startUs / 1000L).toInt() - timeOffsetMs
                    val endMs = (endUs / 1000L).toInt().coerceAtLeast((startUs / 1000L).toInt()) - timeOffsetMs
                    val durUs = (endUs - startUs).coerceAtLeast(1L)
                    val visible = layer.optBoolean("visible", true)
                    val locked = layer.optBoolean("locked", false)
                    val parentUuid = layer.optStr("parentId").takeIf { it.isNotEmpty() && it != uuid && it in siblingIds }
                    val hasParent = parentUuid != null
                    val rawBlend = layer.optInt("blendMode", 0)
                    val isMaskTarget = idx == maskTargetIndex
                    val blendStr = when {
                        isMaskTarget && rawBlend == 0 -> "mask"
                        else -> BlendModes.getOrNull(rawBlend)?.takeIf { it != "normal" }
                    }
                    val clipMask = (isMaskTarget && rawBlend != 0) || layer.optBoolean("recortada", false)
                    val content = layer.optJSONObject("content") ?: JSONObject()
                    val kind = content.optStr("kind")

                    val transformNode = buildTransformNode(
                        layer.optJSONObject("transform"),
                        durUs,
                        if (hasParent) 0f else sceneW / 2f,
                        if (hasParent) 0f else sceneH / 2f,
                    )

                    val convertedEffects = convertEffects(layer.optJSONArray("effects"), durUs, importer.catalog, layersByUuid, uuidToId) { obj -> extractLut(obj) }

                    val attrs = linkedMapOf(
                        "id" to "$layerId",
                        "label" to label,
                        "startTime" to "$startMs",
                        "endTime" to "$endMs",
                    )
                    if (!visible) attrs["hidden"] = "true"
                    if (locked) attrs["lock"] = "all"
                    if (parentUuid != null) attrs["parent"] = "${siblingIds.getValue(parentUuid)}"
                    if (clipMask && kind != "audio" && kind != "camera" && kind != "null") attrs["clippingMask"] = "true"
                    if (blendStr != null && kind != "audio" && kind != "camera" && kind != "null") attrs["blending"] = blendStr

                    val node = when (kind) {
                        "group" -> {
                            val groupKids = byGroup[uuid].orEmpty()
                            val groupStartMs = (startUs / 1000L).toInt()
                            val groupDurMs = (endMs - startMs).coerceAtLeast(1)
                            val isMask = layer.optStr("mascaraDoGrupo") == "MASCARA"
                            val innerNodes = convertLayers(groupKids, groupStartMs, isMask)
                            val innerScene = XmlNode(
                                "scene",
                                linkedMapOf(
                                    "title" to "",
                                    "width" to "$sceneW",
                                    "height" to "$sceneH",
                                    "exportWidth" to "$sceneW",
                                    "exportHeight" to "$sceneH",
                                    "bgcolor" to "#00000000",
                                    "totalTime" to "$groupDurMs",
                                    "fps" to "$fps",
                                    "retime" to "off",
                                ),
                                innerNodes,
                            )
                            XmlNode("embedScene", attrs, listOf(transformNode, innerScene) + convertedEffects)
                        }
                        "media" -> {
                            val rawUri = content.optStr("uri")
                            val mediaKind = content.optStr("mediaKind")
                            val isVideo = mediaKind.equals("VIDEO", ignoreCase = true) ||
                                (!mediaKind.equals("IMAGE", ignoreCase = true) && isVideoUri(rawUri))
                            val (uri, probe) = resolveMedia(rawUri, isVideo)
                            attrs["s"] = ".rect"
                            attrs["fillType"] = "media"
                            attrs["mediaFillMode"] = "fill"
                            if (uri.isNotEmpty()) {
                                if (isVideo) attrs["fillVideo"] = uri else attrs["fillImage"] = uri
                            }
                            val inMs = (content.optLong("sourceInPointUs", 0L) / 1000L).toInt().coerceAtLeast(0)
                            val srcDurMs = (content.optLong("sourceDurationUs", 0L) / 1000L).toInt()
                            if (inMs > 0 || isVideo) attrs["inTime"] = "$inMs"
                            if (srcDurMs > 0) attrs["outTime"] = "$srcDurMs"
                            val speedObj = content.optJSONObject("speed")
                            val speedVal = staticFloat(speedObj, 0, 1f)
                            if (abs(speedVal - 1f) > 1e-4f) attrs["speed"] = formatFloats(floatArrayOf(speedVal))
                            val timeInterp = TimeInterpolation.of(
                                content.optStr("timeInterpolation").ifBlank { content.optStr("time_interpolation") })
                            if (timeInterp.active) attrs["timeInterp"] = timeInterp.xml

                            val hw = if (probe != null && probe.displayWidth > 0) probe.displayWidth / 2f else sceneW / 2f
                            val hh = if (probe != null && probe.displayHeight > 0) probe.displayHeight / 2f else sceneH / 2f
                            val children = ArrayList<XmlNode>()
                            children += transformNode
                            gainNode(content.optBoolean("muted", false), content.optJSONObject("gain"), durUs)?.let { children += it }
                            children += XmlNode("property", linkedMapOf("name" to "size", "type" to "vec2", "value" to formatFloats(floatArrayOf(hw, hh))))
                            children += convertedEffects
                            XmlNode("shape", attrs, children)
                        }
                        "text" -> {
                            val fontSize = staticFloat(content.optJSONObject("fontSize"), 0, 48f)
                            val align = when (content.optStr("alignment").uppercase(Locale.ROOT)) {
                                "CENTER" -> "center"
                                "RIGHT" -> "right"
                                else -> "left"
                            }
                            val ransomObj = content.optJSONObject("notaDeResgate")
                            val letterSpacingObj = content.optJSONObject("letterSpacing")
                            val letterSpacing = staticFloat(letterSpacingObj, 0, if (ransomObj != null) 0.25f else 0f)
                            val lineHeight = staticFloat(content.optJSONObject("lineHeight"), 0, 1f)
                            attrs["fillType"] = "color"
                            attrs["mediaFillMode"] = "fill"
                            attrs["textMetrics"] = "pixel"
                            attrs["size"] = formatFloats(floatArrayOf((fontSize / 3f).coerceAtLeast(1f)))
                            attrs["font"] = resolveFont(content.optStr("fontFamily"))
                            attrs["align"] = align
                            attrs["wrapWidth"] = "${sceneW.coerceAtLeast(512)}"
                            if (ransomObj == null && abs(letterSpacing) > 1e-4f) attrs["_letterSpacing"] = formatFloats(floatArrayOf(letterSpacing))
                            if (abs(lineHeight - 1f) > 1e-4f) attrs["_lineSpacing"] = formatFloats(floatArrayOf(lineHeight))

                            val children = ArrayList<XmlNode>()
                            children += transformNode
                            children += XmlNode("content", text = content.optStr("text").withPlainLineBreaks())
                            children += convertColorNode("fillColor", content.optJSONObject("color"), durUs, "#ffffffff")
                            val strokeWObj = content.optJSONObject("strokeWidth")
                            val strokeW = staticFloat(strokeWObj, 0, 0f)
                            if (strokeW > 0f || hasKeys(strokeWObj)) {
                                children += XmlNode(
                                    "border",
                                    linkedMapOf("direction" to "outside"),
                                    listOf(
                                        convertColorNode("color", content.optJSONObject("strokeColor"), durUs, "#ff000000"),
                                        convertScalarNode("size", strokeWObj, durUs, 0f),
                                    ),
                                )
                            }
                            if (ransomObj != null && convertedEffects.none { it["id"] == "absent.ransomnote" }) {
                                children += convertRansomNoteEffect(ransomObj, letterSpacingObj, durUs)
                            }
                            val animatorsArr = content.optJSONArray("animadoresDeTexto")
                            if (animatorsArr != null && animatorsArr.length() > 0) {
                                for (ai in 0 until animatorsArr.length()) {
                                    val animObj = animatorsArr.optJSONObject(ai) ?: continue
                                    children += convertTextAnimatorEffect(animObj, durUs)
                                }
                            } else {
                                val textAnimObj = content.optJSONObject("textAnimation")
                                if (textAnimObj != null) {
                                    children += convertNovaTextAnimationEffect(textAnimObj, (fontSize / 3f).coerceAtLeast(1f), durUs)
                                }
                            }
                            val needLineSpacing = abs(lineHeight - 1f) > 1e-4f
                            val needLetterSpacing = ransomObj == null && abs(letterSpacing) > 1e-4f
                            if ((needLetterSpacing || needLineSpacing) &&
                                convertedEffects.none { it["id"] in setOf("absent.textspacing", "com.alightcreative.effects.textspacing") }
                            ) {
                                children += XmlNode(
                                    "effect",
                                    linkedMapOf("id" to "absent.textspacing"),
                                    listOf(
                                        XmlNode("property", linkedMapOf("name" to "letterspacing", "type" to "float", "value" to formatFloats(floatArrayOf(if (ransomObj == null) letterSpacing else 0f)))),
                                        XmlNode("property", linkedMapOf("name" to "linespacing", "type" to "float", "value" to formatFloats(floatArrayOf(lineHeight)))),
                                    ),
                                )
                            }
                            children += convertedEffects
                            XmlNode("text", attrs, children)
                        }
                        "adjustment" -> {
                            attrs["s"] = ".rect"
                            attrs["fillType"] = "color"
                            val backdrop = XmlNode(
                                "effect",
                                linkedMapOf("id" to "absent.backdrop"),
                                listOf(
                                    XmlNode("property", linkedMapOf("name" to "mix", "type" to "float", "value" to "0.000000")),
                                    XmlNode("property", linkedMapOf("name" to "mask", "type" to "bool", "value" to "false")),
                                    XmlNode("property", linkedMapOf("name" to "spill", "type" to "bool", "value" to "false")),
                                ),
                            )
                            val children = ArrayList<XmlNode>()
                            children += transformNode
                            children += XmlNode("fillColor", linkedMapOf("value" to "#ffffffff"))
                            children += XmlNode("property", linkedMapOf("name" to "size", "type" to "vec2", "value" to formatFloats(floatArrayOf(sceneW / 2f, sceneH / 2f))))
                            children += backdrop
                            children += convertedEffects
                            XmlNode("shape", attrs, children)
                        }
                        "solid" -> {
                            attrs["s"] = ".rect"
                            attrs["fillType"] = "color"
                            val sw = content.optDouble("larguraDoSolido", 0.0).toFloat().takeIf { it > 0f } ?: sceneW.toFloat()
                            val sh = content.optDouble("alturaDoSolido", 0.0).toFloat().takeIf { it > 0f } ?: sceneH.toFloat()
                            val children = ArrayList<XmlNode>()
                            children += transformNode
                            children += convertColorNode("fillColor", content.optJSONObject("color"), durUs, "#ffffffff")
                            children += XmlNode("property", linkedMapOf("name" to "size", "type" to "vec2", "value" to formatFloats(floatArrayOf(sw / 2f, sh / 2f))))
                            children += convertedEffects
                            XmlNode("shape", attrs, children)
                        }
                        "shape" -> convertShapeLayer(attrs, content, transformNode, convertedEffects, durUs, sceneW, sceneH)
                        "audio" -> {
                            val rawUri = content.optStr("uri")
                            val (uri, _) = resolveMedia(rawUri, true)
                            if (uri.isNotEmpty()) attrs["src"] = uri
                            val inMs = (content.optLong("sourceInPointUs", 0L) / 1000L).toInt().coerceAtLeast(0)
                            val srcDurMs = (content.optLong("sourceDurationUs", 0L) / 1000L).toInt()
                            if (inMs > 0) attrs["inTime"] = "$inMs"
                            if (srcDurMs > 0) attrs["outTime"] = "$srcDurMs"
                            val speedVal = staticFloat(content.optJSONObject("speed"), 0, 1f)
                            if (abs(speedVal - 1f) > 1e-4f) attrs["speed"] = formatFloats(floatArrayOf(speedVal))
                            val children = ArrayList<XmlNode>()
                            gainNode(content.optBoolean("muted", false), content.optJSONObject("gain"), durUs)?.let { children += it }
                            XmlNode("audio", attrs, children)
                        }
                        "null" -> XmlNode("nullobj", attrs, listOf(transformNode) + convertedEffects)
                        else -> {
                            attrs["s"] = ".rect"
                            attrs["fillType"] = "none"
                            XmlNode("shape", attrs, listOf(transformNode) + convertedEffects)
                        }
                    }
                    out += node
                }
                return out
            }

            val rootChildren = ArrayList<XmlNode>()
            rootChildren += mediaDecls.values
            rootChildren += convertLayers(byGroup[null].orEmpty(), 0, false)

            if (project.optBoolean("usaCamera", false)) {
                project.optJSONObject("camera")?.let { camObj ->
                    val camId = generateSequence { Layer.newId() }.first { takenIds.add(it) }
                    rootChildren += convertCameraLayer(camId, camObj, sceneW, sceneH, totalTime, durationUs.coerceAtLeast(1L))
                }
            }

            val sceneNode = XmlNode(
                "scene",
                linkedMapOf(
                    "title" to title,
                    "width" to "$sceneW",
                    "height" to "$sceneH",
                    "exportWidth" to "$sceneW",
                    "exportHeight" to "$sceneH",
                    "precompose" to "dynamicResolution",
                    "bgcolor" to bgHex,
                    "totalTime" to "$totalTime",
                    "fps" to "$fps",
                    "depthOrder" to "true",
                    "amver" to NATIVE_AMVER,
                    "ffver" to "106",
                    "am" to "app.absentmotion",
                    "amplatform" to Scene.platform,
                    "retime" to "freeze",
                    "retimeAdaptFPS" to "false",
                ),
                rootChildren,
            )

            Importer.checkScene(sceneNode)?.let { throw ImportFailed(it) }
            onProgress(0.90f)
            val report = importer.add(id, sceneNode, moved).copy(template = false)
            capaBytes?.let { bytes ->
                runCatching { importer.store.thumbnailFile(id).writeBytes(bytes) }
            }
            marker.delete()
            if (written.isEmpty()) mediaDir.delete()
            onProgress(1f)
            return listOf(report)
        } catch (t: Throwable) {
            written.forEach { it.delete() }
            marker.delete()
            mediaDir.deleteRecursively()
            if (t is java.io.IOException || t is org.json.JSONException) {
                throw ImportFailed(txt(R.string.library_err_malformed_package, t.message.toString()))
            }
            throw t
        }
    }

    private fun convertRansomNoteEffect(nota: JSONObject, letterSpacingObj: JSONObject?, durUs: Long): XmlNode {
        val seedObj = nota.optJSONObject("sementeAnimada") ?: nota.optJSONObject("semente")
        val seedFallback = nota.optDouble("semente", 0.0).toFloat().takeIf { it.isFinite() } ?: 0f
        val maxRot = nota.optDouble("rotacaoMaxGraus", 12.0).toFloat().takeIf { it.isFinite() } ?: 12f
        val scaleVar = nota.optDouble("escalaVariacao", 0.15).toFloat().takeIf { it.isFinite() } ?: 0.15f
        val maxOff = nota.optDouble("deslocamentoMaxPx", 6.0).toFloat().takeIf { it.isFinite() } ?: 6f
        val paperScraps = nota.optBoolean("mostrarRetalho", true)
        val stopMotion = nota.optBoolean("animado", true)
        val intervalSec = nota.optLong("intervaloUs", 200_000L).coerceAtLeast(10_000L) / 1_000_000f
        return XmlNode(
            "effect",
            linkedMapOf("id" to "absent.ransomnote", "hidden" to "false"),
            listOf(
                convertScalarProperty("seed", "float", seedObj, durUs, seedFallback),
                convertScalarProperty("letterSpacing", "float", letterSpacingObj, durUs, 0.25f),
                XmlNode("property", linkedMapOf("name" to "maxRotation", "type" to "float", "value" to formatFloats(floatArrayOf(maxRot)))),
                XmlNode("property", linkedMapOf("name" to "scaleVariation", "type" to "float", "value" to formatFloats(floatArrayOf(scaleVar)))),
                XmlNode("property", linkedMapOf("name" to "maxOffset", "type" to "float", "value" to formatFloats(floatArrayOf(maxOff)))),
                XmlNode("property", linkedMapOf("name" to "paperScraps", "type" to "bool", "value" to paperScraps.toString())),
                XmlNode("property", linkedMapOf("name" to "stopMotion", "type" to "bool", "value" to stopMotion.toString())),
                XmlNode("property", linkedMapOf("name" to "interval", "type" to "float", "value" to formatFloats(floatArrayOf(intervalSec)))),
            ),
        )
    }

    private fun convertTextAnimatorEffect(anim: JSONObject, durUs: Long): XmlNode {
        val enabled = anim.optBoolean("ligado", true)
        val seletores = anim.optJSONArray("seletores")
        var faixa: JSONObject? = null
        var anySel: JSONObject? = null
        if (seletores != null) {
            for (i in 0 until seletores.length()) {
                val s = seletores.optJSONObject(i) ?: continue
                if (anySel == null) anySel = s
                if (s.optStr("tipo").equals("faixa", ignoreCase = true) || s.has("inicio") || s.has("forma")) {
                    faixa = s
                    break
                }
            }
        }
        val sel = faixa ?: anySel
        val basedOn = when ((sel?.optStr("base") ?: "LETRAS").uppercase(Locale.ROOT)) {
            "LETRAS_SEM_ESPACO" -> 1
            "PALAVRAS" -> 2
            "LINHAS" -> 3
            else -> 0
        }
        val isIndex = (sel?.optStr("unidade") ?: "PORCENTAGEM").equals("INDICE", ignoreCase = true)
        val mode = when ((sel?.optStr("modo") ?: "SOMAR").uppercase(Locale.ROOT)) {
            "SUBTRAIR" -> 1
            "CRUZAR" -> 2
            "MINIMO" -> 3
            "MAXIMO" -> 4
            "DIFERENCA" -> 5
            else -> 0
        }
        val shape = when ((sel?.optStr("forma") ?: "QUADRADO").uppercase(Locale.ROOT)) {
            "RAMPA_SOBE" -> 1
            "RAMPA_DESCE" -> 2
            "TRIANGULO" -> 3
            "REDONDO" -> 4
            "SUAVE" -> 5
            else -> 0
        }
        val randomOrder = sel?.optBoolean("aleatorio", false) ?: false

        val props = ArrayList<XmlNode>()
        fun addChoice(name: String, value: Int) {
            props += XmlNode("property", linkedMapOf("name" to name, "type" to "float", "value" to value.toString()))
        }
        fun addBool(name: String, value: Boolean) {
            props += XmlNode("property", linkedMapOf("name" to name, "type" to "bool", "value" to value.toString()))
        }

        addChoice("basedOn", basedOn)
        addChoice("units", if (isIndex) 1 else 0)
        if (isIndex) {
            props += convertScalarProperty("start", "float", null, durUs, 0f)
            props += convertScalarProperty("end", "float", null, durUs, 1f)
            props += convertScalarProperty("offset", "float", null, durUs, 0f)
            props += convertScalarProperty("startIndex", "float", sel?.optJSONObject("inicio"), durUs, 0f)
            props += convertScalarProperty("endIndex", "float", sel?.optJSONObject("fim"), durUs, 100f)
            props += convertScalarProperty("offsetIndex", "float", sel?.optJSONObject("deslocamento"), durUs, 0f)
        } else {
            props += convertScalarProperty("start", "float", sel?.optJSONObject("inicio"), durUs, 0f, 0.01f)
            props += convertScalarProperty("end", "float", sel?.optJSONObject("fim"), durUs, 100f, 0.01f)
            props += convertScalarProperty("offset", "float", sel?.optJSONObject("deslocamento"), durUs, 0f, 0.01f)
            props += convertScalarProperty("startIndex", "float", null, durUs, 0f)
            props += convertScalarProperty("endIndex", "float", null, durUs, 100f)
            props += convertScalarProperty("offsetIndex", "float", null, durUs, 0f)
        }
        addChoice("mode", mode)
        addChoice("shape", shape)
        props += convertScalarProperty("easeHigh", "float", sel?.optJSONObject("facilidadeAlta"), durUs, 0f, 0.01f)
        props += convertScalarProperty("easeLow", "float", sel?.optJSONObject("facilidadeBaixa"), durUs, 0f, 0.01f)
        props += convertScalarProperty("smoothness", "float", sel?.optJSONObject("suavidade"), durUs, 100f, 0.01f)
        props += convertScalarProperty("amount", "float", sel?.optJSONObject("quantidade"), durUs, 100f, 0.01f)
        addBool("randomOrder", randomOrder)
        props += convertScalarProperty("seed", "float", sel?.optJSONObject("semente"), durUs, 0f)
        addChoice("motionCurve", 0)

        val posObj = anim.optJSONObject("posicao")
        props += convertComponentProperty("positionX", posObj, 0, durUs, 0f)
        props += convertComponentProperty("positionY", posObj, 1, durUs, 0f)
        val hasPosZ = (posObj?.optJSONArray("staticValue")?.length() ?: 0) >= 3
        props += if (hasPosZ) convertComponentProperty("positionZ", posObj, 2, durUs, 0f) else convertScalarProperty("positionZ", "float", null, durUs, 0f)

        val anchorObj = anim.optJSONObject("ancora")
        props += convertComponentProperty("anchorX", anchorObj, 0, durUs, 0f)
        props += convertComponentProperty("anchorY", anchorObj, 1, durUs, 0f)

        val scaleObj = anim.optJSONObject("escala")
        props += convertComponentProperty("scaleX", scaleObj, 0, durUs, 100f, 0.01f)
        props += convertComponentProperty("scaleY", scaleObj, 1, durUs, 100f, 0.01f)

        props += convertScalarProperty("rotateX", "angle", anim.optJSONObject("rotacaoX"), durUs, 0f)
        props += convertScalarProperty("rotateY", "angle", anim.optJSONObject("rotacaoY"), durUs, 0f)
        props += convertScalarProperty("rotateZ", "angle", anim.optJSONObject("rotacao"), durUs, 0f)
        props += convertScalarProperty("skew", "angle", anim.optJSONObject("inclinacao"), durUs, 0f)
        props += convertScalarProperty("skewAxis", "angle", anim.optJSONObject("eixoDaInclinacao"), durUs, 0f)
        props += convertScalarProperty("opacity", "float", anim.optJSONObject("opacidade"), durUs, 100f, 0.01f)

        val blurObj = anim.optJSONObject("desfoque")
        props += convertComponentProperty("blurX", blurObj, 0, durUs, 0f)
        props += convertComponentProperty("blurY", blurObj, 1, durUs, 0f)
        props += convertScalarProperty("tracking", "float", anim.optJSONObject("tracking"), durUs, 0f)
        val spacingObj = anim.optJSONObject("espacamentoDasLinhas")
        val spacingIdx = if ((spacingObj?.optJSONArray("staticValue")?.length() ?: 0) >= 2) 1 else 0
        props += convertComponentProperty("lineSpacing", spacingObj, spacingIdx, durUs, 0f)

        val fillColorObj = anim.optJSONObject("corDoPreenchimento")
        val fillColorNode = convertColorNode("property", fillColorObj, durUs, "#ffffffff")
        props += fillColorNode.copy(attrs = LinkedHashMap(fillColorNode.attrs).apply {
            put("name", "tintColor")
            put("type", "color")
        })
        val fillOpacityObj = anim.optJSONObject("opacidadeDoPreenchimento")
        props += when {
            fillOpacityObj != null -> convertScalarProperty("tintAmount", "float", fillOpacityObj, durUs, if (fillColorObj != null) 100f else 0f, 0.01f)
            fillColorObj != null -> convertScalarProperty("tintAmount", "float", null, durUs, 1f)
            else -> convertScalarProperty("tintAmount", "float", null, durUs, 0f)
        }
        props += convertScalarProperty("hue", "angle", anim.optJSONObject("matizDoPreenchimento"), durUs, 0f)
        props += convertScalarProperty("saturation", "float", anim.optJSONObject("saturacaoDoPreenchimento"), durUs, 0f, 0.01f)
        props += convertScalarProperty("brightness", "float", anim.optJSONObject("brilhoDoPreenchimento"), durUs, 0f, 0.01f)

        return XmlNode(
            "effect",
            linkedMapOf("id" to "absent.textanimator", "hidden" to (!enabled).toString()),
            props,
        )
    }

    private fun convertNovaTextAnimationEffect(ta: JSONObject, textSize: Float, durUs: Long): XmlNode {
        val kind = ta.optStr("animator").uppercase(Locale.ROOT)
        val basedOn = when (ta.optStr("unit").uppercase(Locale.ROOT)) {
            "WORD" -> 2
            "LINE" -> 3
            else -> 0
        }
        val durationUs = ta.optLong("durationUs", 400_000L).coerceAtLeast(10_000L)
        val staggerUs = ta.optLong("staggerUs", 60_000L).coerceAtLeast(0L)
        val delayUs = ta.optLong("delayUs", 0L).coerceAtLeast(0L)
        val speed = ta.optDouble("velocidade", 1.0).toFloat().coerceIn(0.1f, 8.0f)
        val extraBlur = ta.optDouble("blur", 0.0).toFloat().coerceAtLeast(0f) * 18f

        val clipSec = durUs.coerceAtLeast(1L) / 1_000_000f
        val startSec = (delayUs / 1_000_000f) / speed
        val spanSec = ((durationUs + staggerUs * 6L) / 1_000_000f / speed).coerceIn(0.2f, max(0.2f, clipSec))
        val t0 = (startSec / clipSec).coerceIn(0f, 0.98f)
        val t1 = ((startSec + spanSec) / clipSec).coerceIn(t0 + 0.02f, 1f)

        var shape = 1
        var smoothness = 1f
        var motionCurve = 0
        var easeHigh = 0.6f
        var posY = 0f
        var scaleX = 1f
        var scaleY = 1f
        var rotateZ = 0f
        var blur = extraBlur
        when (kind) {
            "FADE" -> easeHigh = 0.5f
            "SLIDE_UP" -> posY = 1.2f * textSize
            "SLIDE_DOWN" -> posY = -1.2f * textSize
            "SCALE" -> { scaleX = 0f; scaleY = 0f }
            "POP" -> { scaleX = 0f; scaleY = 0f; motionCurve = 2; easeHigh = 0f }
            "TYPEWRITER" -> { shape = 0; smoothness = 0f; easeHigh = 0f }
            "SPIN" -> { scaleX = 0f; scaleY = 0f; rotateZ = 180f }
            "HERO_REVEAL" -> { scaleX = 0.6f; scaleY = 0.6f; blur += 14f }
            "RISE" -> { posY = 0.85f * textSize; blur += 18f }
            "BURST" -> { scaleX = 0.65f; scaleY = 0.65f; posY = 0.15f * textSize; blur += 6f }
            "BOUNCE_UP" -> { posY = 0.6f * textSize; motionCurve = 3; easeHigh = 0f }
            "BOUNCE_ROTATE" -> { rotateZ = 35f; motionCurve = 3; easeHigh = 0f }
            "SOFT_BOUNCE" -> { posY = 0.8f * textSize; motionCurve = 4; easeHigh = 0f }
            "IRIS" -> { scaleX = 1.4f; scaleY = 1.4f; blur += 12f }
        }

        val props = ArrayList<XmlNode>()
        fun addFloat(name: String, v: Float) {
            props += XmlNode("property", linkedMapOf("name" to name, "type" to "float", "value" to formatFloats(floatArrayOf(v))))
        }
        fun addAngle(name: String, v: Float) {
            props += XmlNode("property", linkedMapOf("name" to name, "type" to "angle", "value" to formatFloats(floatArrayOf(v))))
        }

        props += XmlNode("property", linkedMapOf("name" to "basedOn", "type" to "float", "value" to basedOn.toString()))
        props += XmlNode("property", linkedMapOf("name" to "units", "type" to "float", "value" to "0"))
        if (kind == "TYPEWRITER") {
            props += XmlNode("property", linkedMapOf("name" to "start", "type" to "float")).withKeyframes(
                listOf(Keyframe(t0, formatFloats(floatArrayOf(0f))), Keyframe(t1, formatFloats(floatArrayOf(1f)))),
            )
            addFloat("end", 1f)
            addFloat("offset", 0f)
        } else {
            val endEase = if (motionCurve == 0) "cubicBezier 0 0 0.58 1" else null
            addFloat("start", 0f)
            addFloat("end", 0.5f)
            props += XmlNode("property", linkedMapOf("name" to "offset", "type" to "float")).withKeyframes(
                listOf(Keyframe(t0, formatFloats(floatArrayOf(-0.5f))), Keyframe(t1, formatFloats(floatArrayOf(1f)), endEase)),
            )
        }
        props += XmlNode("property", linkedMapOf("name" to "mode", "type" to "float", "value" to "0"))
        props += XmlNode("property", linkedMapOf("name" to "shape", "type" to "float", "value" to shape.toString()))
        addFloat("easeHigh", easeHigh)
        addFloat("easeLow", 0f)
        addFloat("smoothness", smoothness)
        addFloat("amount", 1f)
        props += XmlNode("property", linkedMapOf("name" to "randomOrder", "type" to "bool", "value" to "false"))
        addFloat("seed", 0f)
        props += XmlNode("property", linkedMapOf("name" to "motionCurve", "type" to "float", "value" to motionCurve.toString()))
        addFloat("positionY", posY)
        addFloat("scaleX", scaleX)
        addFloat("scaleY", scaleY)
        addAngle("rotateZ", rotateZ)
        addFloat("opacity", 0f)
        addFloat("blurX", blur)
        addFloat("blurY", blur)

        return XmlNode("effect", linkedMapOf("id" to "absent.textanimator", "hidden" to "false"), props)
    }

    private fun convertComponentProperty(
        name: String,
        paramObj: JSONObject?,
        idx: Int,
        durUs: Long,
        fallback: Float,
        scale: Float = 1f,
    ): XmlNode {
        val keys = parseKeys(paramObj, durUs, 1) { arr ->
            floatArrayOf(arr.optDouble(idx, fallback.toDouble()).toFloat() * scale)
        }
        val staticArr = floatArrayOf(staticFloat(paramObj, idx, fallback) * scale)
        val base = buildAnimNode("property", keys, staticArr)
        return base.copy(attrs = LinkedHashMap(base.attrs).apply {
            val old = remove("value")
            put("name", name)
            put("type", "float")
            if (old != null) put("value", old)
        })
    }

    private fun convertShapeLayer(
        attrs: LinkedHashMap<String, String>,
        content: JSONObject,
        transformNode: XmlNode,
        effects: List<XmlNode>,
        durUs: Long,
        sceneW: Int,
        sceneH: Int,
    ): XmlNode {
        val params = content.optJSONObject("params")
        val widthObj = params?.optJSONObject("width")
        val heightObj = params?.optJSONObject("height")
        val radiusObj = params?.optJSONObject("cornerRadius")
        val sidesObj = params?.optJSONObject("sides")
        val innerRatioObj = params?.optJSONObject("innerRatio")
        val angleObj = params?.optJSONObject("angle")

        val shapeId = content.optStr("shapeId")
        val hasRadius = staticFloat(radiusObj, 0, 0f) > 0f || hasKeys(radiusObj)
        val s = when (shapeId) {
            "nova.shape.circle", "nova.shape.ellipse" -> ".circle"
            "nova.shape.polygon", "nova.shape.poly" -> ".poly"
            "nova.shape.star" -> ".star"
            "nova.shape.triangle" -> ".triangle"
            else -> if (hasRadius) ".roundrect" else ".rect"
        }
        attrs["s"] = s

        val children = ArrayList<XmlNode>()
        children += transformNode

        val formaModo = content.optStr("formaModo").uppercase(Locale.ROOT)
        val fillObj = content.optJSONObject("fill")
        if ("GRAD" in formaModo) {
            attrs["fillType"] = "gradient"
            val gradType = if (content.optStr("formaGradTipo").equals("RADIAL", ignoreCase = true)) "radial" else "linear"
            val c1 = novaColorHex(content.optJSONObject("formaGradCor1")?.optJSONArray("staticValue")) ?: "#ffffffff"
            val c2 = novaColorHex(content.optJSONObject("formaGradCor2")?.optJSONArray("staticValue")) ?: "#ff000000"
            val gradAngle = staticFloat(content.optJSONObject("formaGradAngulo"), 0, 90f)
            val gradScale = staticFloat(content.optJSONObject("formaGradEscala"), 0, 1f).coerceAtLeast(0.05f)
            val rad = Math.toRadians(gradAngle.toDouble())
            val dx = (cos(rad) * 0.5 * gradScale).toFloat()
            val dy = (sin(rad) * 0.5 * gradScale).toFloat()
            children += XmlNode(
                "gradient",
                linkedMapOf(
                    "type" to gradType,
                    "startColor" to c1,
                    "endColor" to c2,
                    "start" to formatFloats(floatArrayOf(0.5f - dx, 0.5f - dy)),
                    "end" to formatFloats(floatArrayOf(0.5f + dx, 0.5f + dy)),
                ),
            )
        } else if (formaModo == "NENHUM" || formaModo == "NONE") {
            attrs["fillType"] = "none"
        } else if (fillObj != null) {
            attrs["fillType"] = "color"
            children += convertColorNode("fillColor", fillObj, durUs, "#ffffffff")
        } else {
            attrs["fillType"] = "none"
        }

        val wDefault = (sceneW / 4f).coerceAtLeast(100f)
        val hDefault = (sceneH / 4f).coerceAtLeast(100f)
        children += convertPairProperty("size", widthObj, heightObj, durUs, wDefault, hDefault, 0.5f)
        if (s == ".roundrect" && radiusObj != null) {
            children += convertScalarProperty("cornerRadius", "float", radiusObj, durUs, 0f)
        }
        if (s == ".poly") {
            val wVal = staticFloat(widthObj, 0, 200f)
            val hVal = staticFloat(heightObj, 0, 200f)
            children += convertScalarProperty("sideCount", "float", sidesObj, durUs, 6f)
            children += XmlNode("property", linkedMapOf("name" to "radius", "type" to "float", "value" to formatFloats(floatArrayOf(min(wVal, hVal) / 2f))))
            if (angleObj != null) children += convertScalarProperty("offsetAngle", "float", angleObj, durUs, 0f)
        } else if (s == ".star") {
            val wVal = staticFloat(widthObj, 0, 200f)
            val hVal = staticFloat(heightObj, 0, 200f)
            val outer = min(wVal, hVal) / 2f
            val ratio = staticFloat(innerRatioObj, 0, 0.5f).coerceIn(0.05f, 1f)
            children += convertScalarProperty("pointCount", "float", sidesObj, durUs, 5f)
            children += XmlNode("property", linkedMapOf("name" to "outerRadius", "type" to "float", "value" to formatFloats(floatArrayOf(outer))))
            children += XmlNode("property", linkedMapOf("name" to "innerRadius", "type" to "float", "value" to formatFloats(floatArrayOf(outer * ratio))))
            if (angleObj != null) children += convertScalarProperty("offsetAngle", "float", angleObj, durUs, 0f)
        }

        val strokeWObj = content.optJSONObject("strokeWidth")
        val strokeW = staticFloat(strokeWObj, 0, 0f)
        if (strokeW > 0f || hasKeys(strokeWObj)) {
            children += XmlNode(
                "path-stroke",
                linkedMapOf("cap" to "round", "join" to "bevel"),
                listOf(
                    convertColorNode("color", content.optJSONObject("strokeColor"), durUs, "#ffffffff"),
                    convertScalarNode("size", strokeWObj, durUs, 0f),
                ),
            )
        }

        if (content.optBoolean("sombraLigada", false)) {
            val dist = staticFloat(content.optJSONObject("sombraDistancia"), 0, 12f)
            val ang = staticFloat(content.optJSONObject("sombraAngulo"), 0, 30f)
            val rad = Math.toRadians(ang.toDouble())
            val sx = (cos(rad) * dist).toFloat()
            val sy = (sin(rad) * dist).toFloat()
            children += XmlNode(
                "shadow",
                linkedMapOf("direction" to "outside"),
                listOf(
                    convertColorNode("color", content.optJSONObject("sombraCor"), durUs, "#80000000"),
                    convertScalarNode("size", content.optJSONObject("sombraSuavidade"), durUs, 4f),
                    XmlNode("offset", linkedMapOf("value" to formatFloats(floatArrayOf(sx, sy)))),
                ),
            )
        }

        children += effects
        return XmlNode("shape", attrs, children)
    }

    private fun convertCameraLayer(
        camId: Long,
        cam: JSONObject,
        sceneW: Int,
        sceneH: Int,
        totalTime: Int,
        durUs: Long,
    ): XmlNode {
        val focalObj = cam.optJSONObject("focalLength")
        val zoomObj = cam.optJSONObject("zoom")
        val focalStatic = staticFloat(focalObj, 0, 0f).let { if (it > 0f) it else staticFloat(zoomObj, 0, 0f) }
        val maxSide = max(sceneW, sceneH)
        val fov = if (focalStatic > 0f) cameraFovOf(focalStatic, maxSide).coerceIn(1f, 175f) else 60f
        val defaultZ = -cameraZoomOf(fov, maxSide)

        val posObj = cam.optJSONObject("position")
        val posKeys = parseKeys(posObj, durUs, 3) { arr ->
            val x = arr.optDouble(0, 0.0).toFloat() + sceneW / 2f
            val y = arr.optDouble(1, 0.0).toFloat() + sceneH / 2f
            val zRaw = arr.optDouble(2, 0.0).toFloat()
            floatArrayOf(x, y, if (abs(zRaw) < 1e-4f) defaultZ else zRaw)
        }
        val posStatic = posObj?.optJSONArray("staticValue")?.let { arr ->
            val zRaw = arr.optDouble(2, 0.0).toFloat()
            floatArrayOf(
                arr.optDouble(0, 0.0).toFloat() + sceneW / 2f,
                arr.optDouble(1, 0.0).toFloat() + sceneH / 2f,
                if (abs(zRaw) < 1e-4f) defaultZ else zRaw,
            )
        } ?: floatArrayOf(sceneW / 2f, sceneH / 2f, defaultZ)

        val rotObj = cam.optJSONObject("rotation")
        val rotZKeys = parseKeys(rotObj, durUs, 3) { arr -> floatArrayOf(arr.optDouble(2, 0.0).toFloat()) }
        val rotZStatic = floatArrayOf(rotObj?.optJSONArray("staticValue")?.optDouble(2, 0.0)?.toFloat() ?: 0f)
        val tiltKeys = parseKeys(rotObj, durUs, 3) { arr -> floatArrayOf(arr.optDouble(0, 0.0).toFloat(), arr.optDouble(1, 0.0).toFloat()) }
        val tiltStatic = rotObj?.optJSONArray("staticValue")?.let {
            floatArrayOf(it.optDouble(0, 0.0).toFloat(), it.optDouble(1, 0.0).toFloat())
        } ?: floatArrayOf(0f, 0f)

        val tChildren = ArrayList<XmlNode>()
        tChildren += buildAnimNode("location", posKeys, posStatic)
        if (rotZKeys.isNotEmpty() || abs(rotZStatic[0]) > 1e-5f) tChildren += buildAnimNode("rotation", rotZKeys, rotZStatic)
        if (tiltKeys.isNotEmpty() || abs(tiltStatic[0]) > 1e-5f || abs(tiltStatic[1]) > 1e-5f) {
            tChildren += buildAnimNode("tilt", tiltKeys, tiltStatic)
        }

        return XmlNode(
            "camera",
            linkedMapOf("id" to "$camId", "label" to "Camera", "startTime" to "0", "endTime" to "$totalTime", "type" to "perspective"),
            listOf(
                XmlNode("transform", children = tChildren),
                XmlNode("fov", linkedMapOf("value" to formatFloats(floatArrayOf(fov)))),
            ),
        )
    }

    private fun buildTransformNode(tr: JSONObject?, durUs: Long, offsetX: Float, offsetY: Float): XmlNode {
        val children = ArrayList<XmlNode>()
        val posObj = tr?.optJSONObject("position")
        val posZObj = tr?.optJSONObject("positionZ")
        children += mergeLocationNode(posObj, posZObj, durUs, offsetX, offsetY)

        val anchorObj = tr?.optJSONObject("anchor")
        val anchorKeys = parseVecKeys(anchorObj, durUs, 2, floatArrayOf(0f, 0f))
        val anchorVal = staticFloats(anchorObj, 2, floatArrayOf(0f, 0f))
        if (anchorKeys.isNotEmpty() || abs(anchorVal[0]) > 1e-5f || abs(anchorVal[1]) > 1e-5f) {
            children += buildAnimNode("pivot", anchorKeys, anchorVal)
        }

        val scaleObj = tr?.optJSONObject("scale")
        val scaleKeys = parseVecKeys(scaleObj, durUs, 2, floatArrayOf(1f, 1f))
        val scaleVal = staticFloats(scaleObj, 2, floatArrayOf(1f, 1f))
        children += buildAnimNode("scale", scaleKeys, scaleVal)

        val rotObj = tr?.optJSONObject("rotation")
        val rotKeys = parseVecKeys(rotObj, durUs, 1, floatArrayOf(0f))
        val rotVal = staticFloats(rotObj, 1, floatArrayOf(0f))
        children += buildAnimNode("rotation", rotKeys, rotVal)

        val rotXObj = tr?.optJSONObject("rotationX")
        val rotYObj = tr?.optJSONObject("rotationY")
        val tiltNode = mergePairNode("tilt", rotXObj, rotYObj, durUs, 0f, 0f, 1f)
        if (tiltNode.children.isNotEmpty() || staticFloat(rotXObj, 0, 0f) != 0f || staticFloat(rotYObj, 0, 0f) != 0f) {
            children += tiltNode
        }

        val skewObj = tr?.optJSONObject("skew")
        val skewKeys = parseKeys(skewObj, durUs, 2) { arr ->
            floatArrayOf(
                Math.toRadians(arr.optDouble(0, 0.0)).toFloat(),
                Math.toRadians(arr.optDouble(1, 0.0)).toFloat(),
            )
        }
        val skewVal = skewObj?.optJSONArray("staticValue")?.let { arr ->
            floatArrayOf(
                Math.toRadians(arr.optDouble(0, 0.0)).toFloat(),
                Math.toRadians(arr.optDouble(1, 0.0)).toFloat(),
            )
        } ?: floatArrayOf(0f, 0f)
        if (skewKeys.isNotEmpty() || abs(skewVal[0]) > 1e-6f || abs(skewVal[1]) > 1e-6f) {
            children += buildAnimNode("skew", skewKeys, skewVal)
        }

        val opObj = tr?.optJSONObject("opacity")
        val opKeys = parseVecKeys(opObj, durUs, 1, floatArrayOf(1f))
        val opVal = staticFloats(opObj, 1, floatArrayOf(1f))
        children += buildAnimNode("opacity", opKeys, opVal)

        return XmlNode("transform", children = children)
    }

    private fun mergeLocationNode(posObj: JSONObject?, posZObj: JSONObject?, durUs: Long, offsetX: Float, offsetY: Float): XmlNode {
        val xyKeys = parseKeys(posObj, durUs, 2) { arr ->
            floatArrayOf(arr.optDouble(0, 0.0).toFloat() + offsetX, arr.optDouble(1, 0.0).toFloat() + offsetY)
        }
        val zKeys = parseVecKeys(posZObj, durUs, 1, floatArrayOf(0f))
        val xyStatic = posObj?.optJSONArray("staticValue")?.let { arr ->
            floatArrayOf(arr.optDouble(0, 0.0).toFloat() + offsetX, arr.optDouble(1, 0.0).toFloat() + offsetY)
        } ?: floatArrayOf(offsetX, offsetY)
        val zStatic = staticFloat(posZObj, 0, 0f)

        if (xyKeys.isEmpty() && zKeys.isEmpty()) {
            return XmlNode("location", linkedMapOf("value" to formatFloats(floatArrayOf(xyStatic[0], xyStatic[1], zStatic))))
        }
        if (zKeys.isEmpty()) {
            val combined = xyKeys.map { k -> NovaKey(k.t, floatArrayOf(k.v[0], k.v[1], zStatic), k.outgoingEase) }
            return buildAnimNode("location", combined, floatArrayOf(xyStatic[0], xyStatic[1], zStatic))
        }
        if (xyKeys.isEmpty()) {
            val combined = zKeys.map { k -> NovaKey(k.t, floatArrayOf(xyStatic[0], xyStatic[1], k.v[0]), k.outgoingEase) }
            return buildAnimNode("location", combined, floatArrayOf(xyStatic[0], xyStatic[1], zStatic))
        }
        val times = (xyKeys.map { it.t } + zKeys.map { it.t }).distinct().sorted()
        val merged = times.mapIndexed { idx, t ->
            val xy = evalNovaKeys(xyKeys, t, xyStatic)
            val z = evalNovaKeys(zKeys, t, floatArrayOf(zStatic))[0]
            val ease = if (idx + 1 < times.size) {
                xyKeys.lastOrNull { abs(it.t - t) < 1e-5f }?.outgoingEase
                    ?: zKeys.lastOrNull { abs(it.t - t) < 1e-5f }?.outgoingEase
            } else null
            NovaKey(t, floatArrayOf(xy[0], xy[1], z), ease)
        }
        return buildAnimNode("location", merged, floatArrayOf(xyStatic[0], xyStatic[1], zStatic))
    }

    private fun mergePairNode(
        name: String,
        xObj: JSONObject?,
        yObj: JSONObject?,
        durUs: Long,
        defX: Float,
        defY: Float,
        scale: Float,
    ): XmlNode {
        val xKeys = parseVecKeys(xObj, durUs, 1, floatArrayOf(defX), scale)
        val yKeys = parseVecKeys(yObj, durUs, 1, floatArrayOf(defY), scale)
        val xStatic = staticFloat(xObj, 0, defX) * scale
        val yStatic = staticFloat(yObj, 0, defY) * scale
        if (xKeys.isEmpty() && yKeys.isEmpty()) {
            return XmlNode(name, linkedMapOf("value" to formatFloats(floatArrayOf(xStatic, yStatic))))
        }
        val times = (xKeys.map { it.t } + yKeys.map { it.t }).distinct().sorted()
        val merged = times.mapIndexed { idx, t ->
            val xv = if (xKeys.isEmpty()) xStatic else evalNovaKeys(xKeys, t, floatArrayOf(xStatic))[0]
            val yv = if (yKeys.isEmpty()) yStatic else evalNovaKeys(yKeys, t, floatArrayOf(yStatic))[0]
            val ease = if (idx + 1 < times.size) {
                xKeys.lastOrNull { abs(it.t - t) < 1e-5f }?.outgoingEase
                    ?: yKeys.lastOrNull { abs(it.t - t) < 1e-5f }?.outgoingEase
            } else null
            NovaKey(t, floatArrayOf(xv, yv), ease)
        }
        return buildAnimNode(name, merged, floatArrayOf(xStatic, yStatic))
    }

    private fun convertPairProperty(
        name: String,
        xObj: JSONObject?,
        yObj: JSONObject?,
        durUs: Long,
        defX: Float,
        defY: Float,
        scale: Float,
    ): XmlNode {
        val base = mergePairNode("property", xObj, yObj, durUs, defX, defY, scale)
        return base.copy(attrs = LinkedHashMap(base.attrs).apply {
            val old = remove("value")
            put("name", name)
            put("type", "vec2")
            if (old != null) put("value", old)
        })
    }

    private fun convertEffects(
        arr: JSONArray?,
        durUs: Long,
        catalog: app.absentmotion.effects.EffectCatalog?,
        layersByUuid: Map<String, JSONObject> = emptyMap(),
        uuidToId: Map<String, Long> = emptyMap(),
        extractLut: (JSONObject) -> String? = { null },
    ): List<XmlNode> {
        if (arr == null || arr.length() == 0) return emptyList()
        val out = ArrayList<XmlNode>(arr.length())
        for (i in 0 until arr.length()) {
            val ef = arr.optJSONObject(i) ?: continue
            val rawId = ef.optStr("manifestId").ifBlank { ef.optStr("id") }
            if (rawId.isBlank()) continue
            val mappedId = when {
                catalog?.find(rawId) != null -> rawId
                rawId in EffectAliases -> EffectAliases.getValue(rawId)
                else -> rawId
            }
            val def: EffectDefinition? = catalog?.find(mappedId)
            val attrs = linkedMapOf("id" to mappedId)
            if (!ef.optBoolean("enabled", true)) attrs["hidden"] = "true"

            val props = ArrayList<XmlNode>()
            val values = ef.optJSONObject("values")
            if (values != null) {
                val isLegacyPuddle = rawId == "nova.effect.swarppuddle" && !values.has("amplitude") && values.has("rippleAmount")
                val keysIter = values.keys()
                while (keysIter.hasNext()) {
                    val key = keysIter.next()
                    val paramObj = values.optJSONObject(key) ?: continue
                    if (isLegacyPuddle) {
                        convertLegacyPuddleParam(key, paramObj, durUs)?.let { props += it }
                        continue
                    }
                    val defParam = def?.params?.firstOrNull { it.id == key }
                    if (def != null && defParam == null && (key in setOf("fxBlendMode", "fxMix") || rawId != mappedId)) continue
                    props += convertEffectParam(key, paramObj, defParam, durUs)
                }
            }

            ef.optJSONObject("luts")?.let { lutsObj ->
                val lutKeys = lutsObj.keys()
                while (lutKeys.hasNext()) {
                    val lutKey = lutKeys.next()
                    val lutObj = lutsObj.optJSONObject(lutKey) ?: continue
                    val path = extractLut(lutObj) ?: continue
                    props += XmlNode("property", linkedMapOf("name" to "${lutKey}File", "type" to "string", "value" to path))
                }
            }

            ef.optJSONObject("curves")?.let { curvesObj ->
                appendNovaCurveProps(curvesObj, props)
            }

            if (mappedId == "nova.effect.aeelement") {
                appendElement3dSceneProps(ef, layersByUuid, uuidToId, props)
            }

            out += XmlNode("effect", attrs, props)
        }
        return out
    }

    private data class EmsMaterial(
        var stdDiffuseHex: String? = null,
        var stdSpecular: Float? = null,
        var stdShininess: Float? = null,
        var illumination: Float? = null,
        var physActive: Boolean = false,
        var physDiffuseHex: String? = null,
        var physSpecHex: String? = null,
        var physRoughness: Float? = null,
        var physReflectivity: Float? = null,
        var physMetallic: Float? = null,
        var physTintHex: String? = null,
    )

    private fun appendElement3dSceneProps(
        ef: JSONObject,
        layersByUuid: Map<String, JSONObject>,
        uuidToId: Map<String, Long>,
        props: MutableList<XmlNode>,
    ) {
        fun hasValKeys(name: String): Boolean =
            ef.optJSONObject("values")?.optJSONObject(name)?.optJSONArray("keys")?.let { it.length() > 0 } == true
        fun setProp(name: String, type: String, value: String, overrideExisting: Boolean = false) {
            val idx = props.indexOfFirst { it["name"] == name }
            if (idx >= 0) {
                if (!overrideExisting) return
                props[idx] = XmlNode("property", linkedMapOf("name" to name, "type" to type, "value" to value))
            } else {
                props += XmlNode("property", linkedMapOf("name" to name, "type" to type, "value" to value))
            }
        }

        fun floatVal(name: String): Float? =
            props.firstOrNull { it["name"] == name }?.get("value")?.toFloatOrNull()

        fun rgbaBytesToHex(bytes: ByteArray, offset: Int = 0): String? {
            if (offset + 4 > bytes.size) return null
            val r = bytes[offset].toInt() and 0xFF
            val g = bytes[offset + 1].toInt() and 0xFF
            val b = bytes[offset + 2].toInt() and 0xFF
            val a = bytes[offset + 3].toInt() and 0xFF
            return formatColor((a shl 24) or (r shl 16) or (g shl 8) or b)
        }

        var headerEnvExposure: Float? = null
        var headerEnvTintHex: String? = null

        val cenas = ef.optJSONObject("cenas")
        if (cenas != null) {
            val sceneB64 = cenas.optStr("scene")
            if (sceneB64.isNotEmpty()) {
                val raw = runCatching { Base64.getDecoder().decode(sceneB64) }.getOrNull()
                if (raw != null && raw.size >= 8 &&
                    raw[0] == 'E'.code.toByte() && raw[1] == 'M'.code.toByte() &&
                    raw[2] == 'S'.code.toByte() && raw[3] == 4.toByte()
                ) {
                    val bb = ByteBuffer.wrap(raw).order(ByteOrder.LITTLE_ENDIAN)
                    var pos = 4
                    val materials = ArrayList<EmsMaterial>()
                    var curMat: EmsMaterial? = null
                    var inObjects = false
                    var curObjIsExtrusion = false
                    var curBevelLayer = -1
                    var slot0MatIdx: Int? = null
                    var slot1MatIdx: Int? = null
                    var bevel0Extrude: Float? = null
                    var bevel0Depth: Float? = null
                    var bevel0Size: Float? = null
                    var bevel0Curve: Float? = null
                    var bevel0Segments: Float? = null

                    while (pos + 4 <= raw.size) {
                        val tag = bb.getShort(pos).toInt() and 0xFFFF
                        val len = bb.getShort(pos + 2).toInt() and 0xFFFF
                        pos += 4
                        if (pos + len > raw.size) break
                        when {
                            tag == 500 -> {
                                curMat = EmsMaterial()
                                materials += curMat
                                inObjects = false
                            }
                            tag == 100 -> {
                                inObjects = true
                                curMat = null
                                curObjIsExtrusion = false
                                curBevelLayer = -1
                            }
                            !inObjects && curMat == null -> {
                                if (tag == 52 && len == 4) {
                                    val v = bb.getFloat(pos)
                                    if (v.isFinite()) headerEnvExposure = v.coerceIn(0f, 5f)
                                } else if (tag == 63 && len == 12) {
                                    val r = (bb.getFloat(pos).coerceIn(0f, 1f) * 255f).roundToInt().coerceIn(0, 255)
                                    val g = (bb.getFloat(pos + 4).coerceIn(0f, 1f) * 255f).roundToInt().coerceIn(0, 255)
                                    val b = (bb.getFloat(pos + 8).coerceIn(0f, 1f) * 255f).roundToInt().coerceIn(0, 255)
                                    headerEnvTintHex = formatColor((0xFF shl 24) or (r shl 16) or (g shl 8) or b)
                                }
                            }
                            curMat != null -> {
                                when (tag) {
                                    510 -> if (len == 4) curMat.stdDiffuseHex = rgbaBytesToHex(raw, pos)
                                    513 -> if (len == 4) bb.getFloat(pos).takeIf { it.isFinite() }?.let { curMat.stdSpecular = it }
                                    514 -> if (len == 4) bb.getFloat(pos).takeIf { it.isFinite() }?.let { curMat.stdShininess = it }
                                    516 -> if (len == 4) bb.getFloat(pos).takeIf { it.isFinite() }?.let { curMat.illumination = it }
                                    650 -> if (len == 4) curMat.physActive = bb.getFloat(pos) > 0.5f
                                    652 -> if (len == 4) curMat.physDiffuseHex = rgbaBytesToHex(raw, pos)
                                    653 -> if (len == 4) curMat.physSpecHex = rgbaBytesToHex(raw, pos)
                                    654 -> if (len == 4) bb.getFloat(pos).takeIf { it.isFinite() }?.let { curMat.physRoughness = it }
                                    655 -> if (len == 4) bb.getFloat(pos).takeIf { it.isFinite() }?.let { curMat.physReflectivity = it }
                                    656 -> if (len == 4) bb.getFloat(pos).takeIf { it.isFinite() }?.let { curMat.physMetallic = it }
                                    658 -> if (len == 4) curMat.physTintHex = rgbaBytesToHex(raw, pos)
                                }
                            }
                            inObjects -> {
                                if ((tag == 101 || tag == 102) && len > 0) {
                                    val end = (pos + len).let { if (raw[it - 1] == 0.toByte()) it - 1 else it }
                                    val name = String(raw, pos, (end - pos).coerceAtLeast(0), Charsets.US_ASCII)
                                    if (name.startsWith("Extrusion Model")) curObjIsExtrusion = true
                                } else if (curObjIsExtrusion) {
                                    when (tag) {
                                        160 -> if (len == 4) curBevelLayer = bb.getInt(pos)
                                        161 -> if (len == 4 && curBevelLayer == 0) bb.getFloat(pos).takeIf { it.isFinite() }?.let { bevel0Extrude = it }
                                        163 -> if (len == 4 && curBevelLayer == 0) bb.getFloat(pos).takeIf { it.isFinite() }?.let { bevel0Depth = it }
                                        164 -> if (len == 4 && curBevelLayer == 0) bb.getFloat(pos).takeIf { it.isFinite() }?.let { bevel0Size = it }
                                        165 -> if (len == 4 && curBevelLayer == 0) bb.getFloat(pos).takeIf { it.isFinite() }?.let { bevel0Curve = it }
                                        167 -> if (len == 4 && curBevelLayer == 0) bb.getFloat(pos).takeIf { it.isFinite() }?.let { bevel0Segments = it }
                                        200 -> if (len == 4) {
                                            val matIdx = bb.getInt(pos)
                                            if (slot0MatIdx == null) slot0MatIdx = matIdx
                                            else if (slot1MatIdx == null) slot1MatIdx = matIdx
                                        }
                                    }
                                }
                            }
                        }
                        pos += len
                    }

                    slot0MatIdx?.let { materials.getOrNull(it) }?.let { m ->
                        val resolvedDiffuse = if (m.physActive) {
                            when {
                                m.physTintHex != null && m.physTintHex != "#ffffffff" -> m.physTintHex
                                m.physDiffuseHex != null && m.physDiffuseHex != "#ff000000" -> m.physDiffuseHex
                                m.physSpecHex != null -> m.physSpecHex
                                else -> m.stdDiffuseHex
                            }
                        } else {
                            m.stdDiffuseHex
                        }
                        if (resolvedDiffuse != null) {
                            setProp("diffuseColor", "color", resolvedDiffuse, overrideExisting = true)
                        }
                        m.physSpecHex?.let { setProp("specularColor", "color", it, overrideExisting = true) }
                        m.stdSpecular?.let { setProp("specular", "float", formatFloats(floatArrayOf(it.coerceIn(0f, 10f)))) }
                        m.stdShininess?.let { setProp("shininess", "float", formatFloats(floatArrayOf(it.coerceIn(0f, 10f)))) }
                        m.illumination?.let { setProp("illumination", "float", formatFloats(floatArrayOf(it.coerceIn(0f, 5f)))) }
                        if (m.physActive) {
                            m.physMetallic?.let { setProp("metallic", "float", formatFloats(floatArrayOf(it.coerceIn(0f, 1f))), overrideExisting = true) }
                            m.physRoughness?.let { setProp("roughness", "float", formatFloats(floatArrayOf(it.coerceIn(0f, 1f))), overrideExisting = true) }
                            m.physReflectivity?.let { setProp("reflectivity", "float", formatFloats(floatArrayOf(it.coerceIn(0f, 2f))), overrideExisting = true) }
                        }
                    }
                    slot1MatIdx?.takeIf { it != slot0MatIdx }?.let { materials.getOrNull(it) }?.let { m1 ->
                        val trimHex = when {
                            m1.physActive && m1.physDiffuseHex != null -> m1.physDiffuseHex
                            m1.physActive && m1.physTintHex != null && m1.physTintHex != "#ffffffff" -> m1.physTintHex
                            else -> m1.stdDiffuseHex
                        }
                        if (trimHex != null) {
                            setProp("bevelColor", "color", trimHex, overrideExisting = true)
                        }
                    }

                    bevel0Extrude?.let { setProp("extrude", "float", formatFloats(floatArrayOf(it)), overrideExisting = !hasValKeys("extrude")) }
                    bevel0Size?.let { setProp("bevelSize", "float", formatFloats(floatArrayOf(it)), overrideExisting = !hasValKeys("bevelSize")) }
                    bevel0Depth?.let { setProp("bevelDepth", "float", formatFloats(floatArrayOf(it)), overrideExisting = !hasValKeys("bevelDepth")) }
                    bevel0Curve?.let { setProp("bevelCurve", "float", formatFloats(floatArrayOf(it)), overrideExisting = !hasValKeys("bevelCurve")) }
                    bevel0Segments?.let { setProp("bevelSegments", "float", formatFloats(floatArrayOf(it)), overrideExisting = !hasValKeys("bevelSegments")) }
                }
            }

            val paramsB64 = cenas.optStr("parametros")
            if (paramsB64.isNotEmpty()) {
                val paramsText = runCatching { Base64.getDecoder().decode(paramsB64).toString(Charsets.UTF_8) }.getOrNull()
                if (!paramsText.isNullOrEmpty()) {
                    for (rawLine in paramsText.lineSequence()) {
                        val line = rawLine.trim()
                        if (line.isEmpty()) continue
                        val parts = line.split(' ')
                        if (parts.size < 3) continue
                        val tag = parts[0].toIntOrNull() ?: continue
                        val v0 = parts[2].toFloatOrNull()?.takeIf { it.isFinite() } ?: continue
                        when (tag) {
                            185 -> setProp("groupSize", "float", formatFloats(floatArrayOf(v0)))
                            1702 -> {
                                val v1 = parts.getOrNull(3)?.toFloatOrNull()?.takeIf { it.isFinite() }
                                if (abs(v0) > 1e-4f) setProp("worldPosX", "float", formatFloats(floatArrayOf(v0)))
                                if (v1 != null && abs(v1) > 1e-4f) setProp("worldPosY", "float", formatFloats(floatArrayOf(v1)))
                            }
                            1703 -> if (abs(v0) > 1e-4f) setProp("worldPosZ", "float", formatFloats(floatArrayOf(v0)))
                            1706 -> setProp("worldRotX", "float", formatFloats(floatArrayOf(v0)))
                            1707 -> setProp("worldRotY", "float", formatFloats(floatArrayOf(v0)))
                            1708 -> setProp("worldRotZ", "float", formatFloats(floatArrayOf(v0)))
                            1709 -> setProp("worldScale", "float", formatFloats(floatArrayOf(v0)))
                            1254 -> {
                                val cur = floatVal("lighting")?.roundToInt() ?: 0
                                val parsed = v0.roundToInt().coerceIn(0, 20)
                                if (cur == 0 && parsed > 0) setProp("lighting", "float", "$parsed", overrideExisting = true)
                            }
                            1257 -> setProp("lightBrightness", "float", formatFloats(floatArrayOf(v0)))
                            1268 -> setProp("compLights", "bool", (v0 >= 0.5f).toString())
                            1277 -> setProp("gamma", "float", formatFloats(floatArrayOf(v0)))
                        }
                    }
                }
            }
        }

        headerEnvExposure?.let { setProp("envExposure", "float", formatFloats(floatArrayOf(it))) }

        val ambRefUuid = ef.optJSONObject("layerRefs")?.optStr("ambiente").orEmpty()
        val ambLayerId = ambRefUuid.takeIf { it.isNotEmpty() }?.let { uuidToId[it] }
        ambLayerId?.let { setProp("ambiente", "string", "$it", overrideExisting = true) }
        val ambLayer = ambRefUuid.takeIf { it.isNotEmpty() }?.let { layersByUuid[it] }
        val ambHasEffects = (ambLayer?.optJSONArray("effects")?.length() ?: 0) > 0
        val ambColorHex = ambLayer?.optJSONObject("content")?.let { c ->
            novaColorHex(c.optJSONObject("color")?.optJSONArray("staticValue") ?: c.optJSONArray("color"))
                ?: novaColorHex(c.optJSONObject("fill")?.optJSONArray("staticValue") ?: c.optJSONArray("fill"))
        }
        val resolvedEnvTint = when {
            ambLayerId != null && ambHasEffects -> headerEnvTintHex ?: "#ffffffff"
            else -> headerEnvTintHex ?: ambColorHex
        }
        resolvedEnvTint?.let { setProp("envTint", "color", it, overrideExisting = true) }
    }

    private fun convertLegacyPuddleParam(key: String, paramObj: JSONObject, durUs: Long): XmlNode? = when (key) {
        "center" -> convertEffectParam("center", paramObj, null, durUs)
        "rippleAmount" -> convertScalarProperty("amplitude", "float", paramObj, durUs, 0.1f, 0.25f)
        "rippleCount" -> convertScalarProperty("frequency", "float", paramObj, durUs, 8f, 1f)
        "radius" -> convertScalarProperty("outerRadius", "float", paramObj, durUs, 1344f, 1500f)
        "speed" -> convertScalarProperty("phaseSpeed", "float", paramObj, durUs, 1f, 1f)
        else -> null
    }

    private fun appendNovaCurveProps(curvesObj: JSONObject, out: MutableList<XmlNode>) {
        val group = curvesObj.optJSONObject("curve") ?: run {
            val it = curvesObj.keys()
            var found: JSONObject? = null
            while (it.hasNext() && found == null) found = curvesObj.optJSONObject(it.next())
            found
        } ?: return

        val channels = listOf(
            "master" to "novaCurveMaster",
            "red" to "novaCurveRed",
            "green" to "novaCurveGreen",
            "blue" to "novaCurveBlue",
        )
        for ((jsonKey, propName) in channels) {
            val arr = group.optJSONArray(jsonKey) ?: continue
            if (arr.length() < 4) continue
            val sb = StringBuilder()
            var k = 0
            while (k + 1 < arr.length()) {
                if (sb.isNotEmpty()) sb.append(';')
                val x = arr.optDouble(k, 0.0).toFloat().coerceIn(0f, 1f)
                val y = arr.optDouble(k + 1, 0.0).toFloat().coerceIn(0f, 1f)
                sb.append(formatFloats(floatArrayOf(x, y)))
                k += 2
            }
            if (sb.isNotEmpty()) {
                out += XmlNode("property", linkedMapOf("name" to propName, "type" to "string", "value" to sb.toString()))
            }
        }

        fun midDelta(arr: JSONArray?): Float {
            if (arr == null || arr.length() < 4) return 0f
            var bestX = 0f
            var bestY = 0f
            var bestDist = Float.MAX_VALUE
            var k = 0
            while (k + 1 < arr.length()) {
                val x = arr.optDouble(k, 0.0).toFloat()
                val y = arr.optDouble(k + 1, 0.0).toFloat()
                val d = abs(x - 0.5f)
                if (d < bestDist && x in 0.1f..0.9f) {
                    bestDist = d
                    bestX = x
                    bestY = y
                }
                k += 2
            }
            return if (bestDist < Float.MAX_VALUE) ((bestY - bestX) * 2f).coerceIn(-1f, 1f) else 0f
        }
        val existing = out.mapNotNull { it["name"] }.toSet()
        if ("curveMidtones" !in existing) {
            val md = midDelta(group.optJSONArray("master"))
            if (abs(md) > 1e-3f) out += XmlNode("property", linkedMapOf("name" to "curveMidtones", "type" to "float", "value" to formatFloats(floatArrayOf(md))))
        }
        for ((jsonKey, propName) in listOf("red" to "curveRed", "green" to "curveGreen", "blue" to "curveBlue")) {
            if (propName !in existing) {
                val d = midDelta(group.optJSONArray(jsonKey))
                if (abs(d) > 1e-3f) out += XmlNode("property", linkedMapOf("name" to propName, "type" to "float", "value" to formatFloats(floatArrayOf(d))))
            }
        }
    }

    private fun convertEffectParam(
        id: String,
        paramObj: JSONObject,
        defParam: EffectParam?,
        durUs: Long,
    ): XmlNode {
        val novaKind = paramObj.optStr("kind").uppercase(Locale.ROOT)
        val type = defParam?.type ?: when (novaKind) {
            "COLOR" -> "color"
            "BOOL" -> "bool"
            "VEC2" -> "vec2"
            "VEC3" -> "vec3"
            else -> "float"
        }
        val paramKind = defParam?.kind ?: when (novaKind) {
            "COLOR" -> "color"
            "BOOL" -> "switch"
            "VEC2" -> "point"
            "VEC3" -> "xyz"
            else -> "float"
        }

        fun formatValue(arr: JSONArray?): String = when (type) {
            "color" -> novaColorHex(arr) ?: (defParam?.default ?: "#ffffffff")
            "bool" -> ((arr?.optDouble(0, 0.0) ?: 0.0) >= 0.5).toString()
            "vec2" -> formatFloats(floatArrayOf(arr?.optDouble(0, 0.0)?.toFloat() ?: 0f, arr?.optDouble(1, 0.0)?.toFloat() ?: 0f))
            "vec3" -> {
                val x = arr?.optDouble(0, 0.0)?.toFloat() ?: 0f
                val y = arr?.optDouble(1, 0.0)?.toFloat() ?: 0f
                val z = arr?.optDouble(2, 0.0)?.toFloat() ?: 0f
                formatFloats(floatArrayOf(x, y, z))
            }
            else -> {
                val raw = arr?.optDouble(0, 0.0)?.toFloat() ?: 0f
                if (paramKind == "choice") raw.roundToInt().toString() else formatFloats(floatArrayOf(raw))
            }
        }

        val rawKeys = paramObj.optJSONArray("keys")
        val attrs = linkedMapOf("name" to id, "type" to type)
        if (rawKeys == null || rawKeys.length() == 0) {
            attrs["value"] = formatValue(paramObj.optJSONArray("staticValue") ?: paramObj.optJSONArray("value"))
            return XmlNode("property", attrs)
        }
        val converted = ArrayList<Keyframe>(rawKeys.length())
        val eases = ArrayList<String?>(rawKeys.length())
        for (i in 0 until rawKeys.length()) {
            val k = rawKeys.optJSONObject(i) ?: continue
            val t = (k.optLong("timeUs", 0L).toDouble() / durUs).toFloat().coerceIn(0f, 1f)
            val v = formatValue(k.optJSONArray("value"))
            val inEase = if (i > 0) eases.lastOrNull() else null
            eases += easingString(k.optJSONObject("easing"))
            converted += Keyframe(t, v, inEase)
        }
        return XmlNode("property", attrs).withKeyframes(converted)
    }

    private fun convertScalarProperty(
        name: String,
        type: String,
        paramObj: JSONObject?,
        durUs: Long,
        fallback: Float,
        scale: Float = 1f,
    ): XmlNode {
        val base = convertScalarNode("property", paramObj, durUs, fallback, scale)
        return base.copy(attrs = LinkedHashMap(base.attrs).apply {
            val old = remove("value")
            put("name", name)
            put("type", type)
            if (old != null) put("value", old)
        })
    }

    private fun convertScalarNode(
        tag: String,
        paramObj: JSONObject?,
        durUs: Long,
        fallback: Float,
        scale: Float = 1f,
    ): XmlNode {
        val keys = parseVecKeys(paramObj, durUs, 1, floatArrayOf(fallback), scale)
        val valArr = floatArrayOf(staticFloat(paramObj, 0, fallback) * scale)
        return buildAnimNode(tag, keys, valArr)
    }

    private fun convertColorNode(tag: String, paramObj: JSONObject?, durUs: Long, fallbackHex: String): XmlNode {
        val rawKeys = paramObj?.optJSONArray("keys")
        if (rawKeys == null || rawKeys.length() == 0) {
            val hex = novaColorHex(paramObj?.optJSONArray("staticValue") ?: paramObj?.optJSONArray("value")) ?: fallbackHex
            return XmlNode(tag, linkedMapOf("value" to hex))
        }
        val converted = ArrayList<Keyframe>(rawKeys.length())
        val eases = ArrayList<String?>(rawKeys.length())
        for (i in 0 until rawKeys.length()) {
            val k = rawKeys.optJSONObject(i) ?: continue
            val t = (k.optLong("timeUs", 0L).toDouble() / durUs).toFloat().coerceIn(0f, 1f)
            val v = novaColorHex(k.optJSONArray("value")) ?: fallbackHex
            val inEase = if (i > 0) eases.lastOrNull() else null
            eases += easingString(k.optJSONObject("easing"))
            converted += Keyframe(t, v, inEase)
        }
        return XmlNode(tag).withKeyframes(converted)
    }

    private fun gainNode(muted: Boolean, gainObj: JSONObject?, durUs: Long): XmlNode? {
        if (muted) return XmlNode("gain", linkedMapOf("value" to formatFloats(floatArrayOf(0f))))
        if (gainObj == null) return null
        val gainVal = staticFloat(gainObj, 0, 1f)
        if (!hasKeys(gainObj) && abs(gainVal - 1f) < 1e-4f) return null
        return convertScalarNode("gain", gainObj, durUs, 1f)
    }

    private fun buildAnimNode(tag: String, keys: List<NovaKey>, staticVal: FloatArray): XmlNode {
        if (keys.isEmpty()) return XmlNode(tag, linkedMapOf("value" to formatFloats(staticVal)))
        val out = ArrayList<Keyframe>(keys.size)
        for (i in keys.indices) {
            val inEase = if (i > 0) keys[i - 1].outgoingEase else null
            out += Keyframe(keys[i].t, formatFloats(keys[i].v), inEase)
        }
        return XmlNode(tag).withKeyframes(out)
    }

    private inline fun parseKeys(
        paramObj: JSONObject?,
        durUs: Long,
        dim: Int,
        map: (JSONArray) -> FloatArray,
    ): List<NovaKey> {
        val arr = paramObj?.optJSONArray("keys") ?: return emptyList()
        if (arr.length() == 0) return emptyList()
        val out = ArrayList<NovaKey>(arr.length())
        for (i in 0 until arr.length()) {
            val k = arr.optJSONObject(i) ?: continue
            val t = (k.optLong("timeUs", 0L).toDouble() / durUs).toFloat().coerceIn(0f, 1f)
            val valArr = k.optJSONArray("value") ?: JSONArray()
            val mapped = map(valArr)
            val sized = if (mapped.size >= dim) mapped else FloatArray(dim) { mapped.getOrElse(it) { 0f } }
            out += NovaKey(t, sized, easingString(k.optJSONObject("easing")))
        }
        return out.sortedBy { it.t }
    }

    private fun parseVecKeys(
        paramObj: JSONObject?,
        durUs: Long,
        dim: Int,
        defaults: FloatArray,
        scale: Float = 1f,
    ): List<NovaKey> = parseKeys(paramObj, durUs, dim) { arr ->
        FloatArray(dim) { idx -> arr.optDouble(idx, defaults.getOrElse(idx) { 0f }.toDouble()).toFloat() * scale }
    }

    private fun evalNovaKeys(keys: List<NovaKey>, t: Float, fallback: FloatArray): FloatArray {
        if (keys.isEmpty()) return fallback
        if (t <= keys.first().t) return keys.first().v
        if (t >= keys.last().t) return keys.last().v
        val nextIdx = keys.indexOfFirst { it.t > t }
        if (nextIdx <= 0) return keys.last().v
        val a = keys[nextIdx - 1]
        val b = keys[nextIdx]
        val span = (b.t - a.t).coerceAtLeast(1e-6f)
        val u = ((t - a.t) / span).coerceIn(0f, 1f)
        val factor = a.outgoingEase?.let { Easing.parse(it).at(u) } ?: u
        return FloatArray(min(a.v.size, b.v.size)) { i -> a.v[i] + (b.v[i] - a.v[i]) * factor }
    }

    private fun easingString(easing: JSONObject?): String? {
        if (easing == null) return null
        if (!easing.optStr("kind").equals("bezier", ignoreCase = true)) return null
        val x1 = easing.optDouble("x1", 0.0).toFloat()
        val y1 = easing.optDouble("y1", 0.0).toFloat()
        val x2 = easing.optDouble("x2", 1.0).toFloat()
        val y2 = easing.optDouble("y2", 1.0).toFloat()
        if (abs(x1) < 1e-4f && abs(y1) < 1e-4f && abs(x2 - 1f) < 1e-4f && abs(y2 - 1f) < 1e-4f) return null
        return String.format(Locale.US, "cubicBezier %.6f %.6f %.6f %.6f", x1, y1, x2, y2)
    }

    private fun staticFloats(paramObj: JSONObject?, dim: Int, defaults: FloatArray): FloatArray {
        val arr = paramObj?.optJSONArray("staticValue") ?: paramObj?.optJSONArray("value")
        return FloatArray(dim) { idx ->
            arr?.optDouble(idx, defaults.getOrElse(idx) { 0f }.toDouble())?.toFloat() ?: defaults.getOrElse(idx) { 0f }
        }
    }

    private fun staticFloat(paramObj: JSONObject?, idx: Int, fallback: Float): Float {
        val arr = paramObj?.optJSONArray("staticValue") ?: paramObj?.optJSONArray("value")
        val v = arr?.optDouble(idx, fallback.toDouble())?.toFloat() ?: fallback
        return if (v.isFinite()) v else fallback
    }

    private fun hasKeys(paramObj: JSONObject?): Boolean = (paramObj?.optJSONArray("keys")?.length() ?: 0) > 0

    private fun novaColorHex(arr: JSONArray?): String? {
        if (arr == null || arr.length() < 3) return null
        val r = (arr.optDouble(0, 1.0).toFloat().coerceIn(0f, 1f) * 255f).roundToInt().coerceIn(0, 255)
        val g = (arr.optDouble(1, 1.0).toFloat().coerceIn(0f, 1f) * 255f).roundToInt().coerceIn(0, 255)
        val b = (arr.optDouble(2, 1.0).toFloat().coerceIn(0f, 1f) * 255f).roundToInt().coerceIn(0, 255)
        val a = (arr.optDouble(3, 1.0).toFloat().coerceIn(0f, 1f) * 255f).roundToInt().coerceIn(0, 255)
        return formatColor((a shl 24) or (r shl 16) or (g shl 8) or b)
    }

    private fun JSONObject.optStr(key: String): String = if (isNull(key)) "" else optString(key, "")

    private fun pickEntry(files: Set<String>, targetLeaf: String, prefix: String = ""): String? =
        files.firstOrNull { it == "$prefix$targetLeaf" }
            ?: files.firstOrNull { Importer.leaf(it) == targetLeaf }

    private fun decodeUrlSafe(raw: String): String =
        if ('%' !in raw) raw else runCatching { URLDecoder.decode(raw.replace("+", "%2B"), "UTF-8") }.getOrDefault(raw)

    private fun isVideoUri(uri: String): Boolean {
        val clean = decodeUrlSafe(uri).substringBefore('?').substringBefore('#')
        val ext = clean.substringAfterLast('.', "").lowercase(Locale.ROOT)
        return ext in VideoExtensions || "/video/" in uri
    }

    private fun isImageBytes(bytes: ByteArray): Boolean {
        if (bytes.size >= 8 && bytes[0] == 0x89.toByte() && bytes[1] == 'P'.code.toByte() && bytes[2] == 'N'.code.toByte() && bytes[3] == 'G'.code.toByte()) return true
        if (bytes.size >= 2 && bytes[0] == 0xFF.toByte() && bytes[1] == 0xD8.toByte()) return true
        if (bytes.size >= 12 && bytes.copyOfRange(0, 4).contentEquals("RIFF".toByteArray()) && bytes.copyOfRange(8, 12).contentEquals("WEBP".toByteArray())) return true
        return false
    }

    private fun probeMedia(file: File, isVideo: Boolean): MediaProbe {
        val ext = file.extension.lowercase(Locale.ROOT)
        if (isVideo || ext in VideoExtensions) {
            val retriever = MediaMetadataRetriever()
            try {
                retriever.setDataSource(file.path)
                val w = retriever.extractMetadata(MediaMetadataRetriever.METADATA_KEY_VIDEO_WIDTH)?.toIntOrNull() ?: 0
                val h = retriever.extractMetadata(MediaMetadataRetriever.METADATA_KEY_VIDEO_HEIGHT)?.toIntOrNull() ?: 0
                val rot = retriever.extractMetadata(MediaMetadataRetriever.METADATA_KEY_VIDEO_ROTATION)?.toIntOrNull() ?: 0
                val durMs = retriever.extractMetadata(MediaMetadataRetriever.METADATA_KEY_DURATION)?.toLongOrNull() ?: 0L
                val mime = retriever.extractMetadata(MediaMetadataRetriever.METADATA_KEY_MIMETYPE) ?: "video/mp4"
                return MediaProbe(w, h, rot, durMs * 1000L, mime)
            } catch (_: Throwable) {
            } finally {
                runCatching { retriever.release() }
            }
        }
        val opts = BitmapFactory.Options().apply { inJustDecodeBounds = true }
        runCatching { BitmapFactory.decodeFile(file.path, opts) }
        val orientation = runCatching {
            val tag = ExifInterface(file).getAttributeInt(ExifInterface.TAG_ORIENTATION, ExifInterface.ORIENTATION_NORMAL)
            exifOrientation(tag).first
        }.getOrDefault(0)
        val mime = opts.outMimeType ?: when (ext) {
            "png" -> "image/png"
            "webp" -> "image/webp"
            in ImageExtensions -> "image/jpeg"
            else -> "application/octet-stream"
        }
        return MediaProbe(opts.outWidth.coerceAtLeast(0), opts.outHeight.coerceAtLeast(0), orientation, -1L, mime)
    }

    private fun buildMediaNode(uri: String, filename: String, sizeBytes: Long, info: MediaProbe): XmlNode {
        val attrs = linkedMapOf(
            "uri" to uri,
            "filename" to filename,
            "title" to filename,
            "type" to info.mime,
            "size" to "$sizeBytes",
            "orientation" to "${info.orientation}",
            "infoUpdated" to "${System.currentTimeMillis()}",
        )
        if (info.width > 0 && info.height > 0) {
            attrs["width"] = "${info.width}"
            attrs["height"] = "${info.height}"
        }
        if (info.durationUs > 0L) attrs["duration"] = "${info.durationUs}"
        return XmlNode("media", attrs)
    }
}
