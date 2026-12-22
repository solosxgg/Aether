package app.absentmotion.library

import app.absentmotion.ai.AiKind
import app.absentmotion.ai.aiMarks
import app.absentmotion.model.Layer
import app.absentmotion.model.MediaDeclaration
import app.absentmotion.model.MotionRecord
import app.absentmotion.model.MotionSlot
import app.absentmotion.model.Scene
import app.absentmotion.model.TimeInterpolation
import app.absentmotion.model.XmlNode
import app.absentmotion.model.copyLayers
import app.absentmotion.model.effects
import app.absentmotion.model.finiteFloat
import app.absentmotion.model.isKeyframed
import app.absentmotion.model.mapMediaUris
import app.absentmotion.model.mediaName
import app.absentmotion.model.remapped
import app.absentmotion.model.storedMediaUris
import app.absentmotion.model.timeInterpolation
import app.absentmotion.platform.Context
import app.absentmotion.platform.Uri
import org.json.JSONArray
import org.json.JSONObject
import java.io.File
import java.io.FileNotFoundException
import java.io.IOException
import java.io.InputStream
import java.net.URI
import java.util.Locale
import java.util.UUID

enum class SavedClipCategory(val key: String) {
    CLIP("clip"),
    TWIXTOR("twixtor"),
    OVERLAY("overlay"),
    ELEMENT("element");

    companion object {
        fun fromKey(key: String?): SavedClipCategory =
            entries.firstOrNull { it.key.equals(key, ignoreCase = true) } ?: CLIP
    }
}

enum class SavedClipSort {
    RECENT,
    NAME,
    DURATION,
    MOST_USED,
}

data class SavedClipItem(
    val id: String,
    val name: String,
    val category: SavedClipCategory,
    val favorite: Boolean,
    val tags: List<String>,
    val durationUs: Long,
    val width: Int,
    val height: Int,
    val fps: Float,
    val hasTwixtorOrSpeedRemap: Boolean,
    val mediaFileName: String?,
    val elementXmlFileName: String,
    val thumbFileName: String?,
    val createdAtMs: Long,
    val lastUsedAtMs: Long,
    val sourceKind: String,
    val useCount: Int = 0,
)

data class InsertableClip(
    val layer: Layer,
    val media: List<MediaDeclaration>,
)

sealed interface ClipBuildResult {
    data class Ready(val clip: InsertableClip) : ClipBuildResult
    data class MissingMedia(val fileName: String) : ClipBuildResult
    data class InvalidClip(val reason: String) : ClipBuildResult
}

class InsufficientClipStorageException(val neededBytes: Long) : IOException("Not enough storage space")

fun detectTwixtorOrSpeedRemap(layer: Layer): Boolean {
    if (layer.timeInterpolation != TimeInterpolation.Off) return true
    if (layer.remapped) return true
    val speedMap = layer.node.child("speedMap")
    if (speedMap != null) {
        if (speedMap.isKeyframed) return true
        val speedValue = speedMap["value"]?.finiteFloat()
        if (speedValue != null && kotlin.math.abs(speedValue - 1f) > 1e-4f) return true
    }
    val layerSpeed = layer.node["speed"]?.finiteFloat()
    if (layerSpeed != null && kotlin.math.abs(layerSpeed - 1f) > 1e-4f) return true
    if (layer.aiMarks.any { it.kind == AiKind.Smooth }) return true
    val hasSpeedEffect = layer.effects.any { fx ->
        val id = fx["id"]?.lowercase(Locale.ROOT).orEmpty()
        "twixtor" in id || "optical" in id || "timewarp" in id || "timequant" in id || "slowmo" in id
    }
    if (hasSpeedEffect) return true
    return layer.nested?.layers?.any(::detectTwixtorOrSpeedRemap) == true
}

class ClipLibrary(
    val root: File,
    private val openUri: (String) -> InputStream? = { uri ->
        runCatching { File(URI(uri)).takeIf { it.isFile }?.inputStream() }.getOrNull()
    },
    private val freeSpace: (File) -> Long = { it.usableSpace },
    private val clock: () -> Long = System::currentTimeMillis,
) {
    constructor(context: Context) : this(
        File(context.filesDir, "clip_library"),
        { uri -> context.applicationContext.contentResolver.openInputStream(Uri.parse(uri)) },
    )

    private val lock = Any()
    private val mediaDir = File(root, "media")
    private val elementsDir = File(root, "elements")
    private val thumbsDir = File(root, "thumbs")
    private val indexFile = File(root, "index.json")
    private val backupIndexFile = File(root, "index.json.bak")
    private val corruptIndexFile = File(root, "index.json.corrupt")

    fun mediaFile(item: SavedClipItem): File? =
        item.mediaFileName?.takeIf(::safeSegment)?.let { File(mediaDir, it) }

    fun elementFile(item: SavedClipItem): File? =
        item.elementXmlFileName.takeIf(::safeSegment)?.let { File(elementsDir, it) }

    fun thumbFile(item: SavedClipItem): File? =
        item.thumbFileName?.takeIf(::safeSegment)?.let { File(thumbsDir, it) }

    fun get(id: String): SavedClipItem? = synchronized(lock) {
        loadItemsLocked().firstOrNull { it.id == id }
    }

    fun list(
        category: SavedClipCategory? = null,
        query: String = "",
        favoritesOnly: Boolean = false,
        sortOrder: SavedClipSort = SavedClipSort.RECENT,
    ): List<SavedClipItem> {
        val items = synchronized(lock) { loadItemsLocked() }
        val trimmed = query.trim()
        val filtered = items.filter { item ->
            (category == null || item.category == category) &&
                (!favoritesOnly || item.favorite) &&
                (trimmed.isEmpty() ||
                    item.name.contains(trimmed, ignoreCase = true) ||
                    item.tags.any { it.contains(trimmed, ignoreCase = true) })
        }
        return when (sortOrder) {
            SavedClipSort.RECENT -> filtered.sortedWith(
                compareByDescending<SavedClipItem> { maxOf(it.lastUsedAtMs, it.createdAtMs) }
                    .thenByDescending { it.createdAtMs }
                    .thenBy { it.name.lowercase(Locale.ROOT) },
            )
            SavedClipSort.NAME -> filtered.sortedWith(
                compareBy<SavedClipItem> { it.name.lowercase(Locale.ROOT) }
                    .thenByDescending { it.createdAtMs },
            )
            SavedClipSort.DURATION -> filtered.sortedWith(
                compareByDescending<SavedClipItem> { it.durationUs }
                    .thenBy { it.name.lowercase(Locale.ROOT) },
            )
            SavedClipSort.MOST_USED -> filtered.sortedWith(
                compareByDescending<SavedClipItem> { it.useCount }
                    .thenByDescending { it.lastUsedAtMs }
                    .thenBy { it.name.lowercase(Locale.ROOT) },
            )
        }
    }

    fun saveFromLayer(
        layer: Layer,
        hostScene: Scene? = null,
        sourceMediaPath: String? = null,
        name: String = layer.label,
        category: SavedClipCategory = defaultCategoryFor(layer),
        tags: List<String> = emptyList(),
        thumbBytes: ByteArray? = null,
    ): SavedClipItem {
        val id = UUID.randomUUID().toString()
        val shortId = id.substringBefore('-')
        val cleanName = cleanClipName(name, layer.label.ifBlank { "Clip" })
        val cleanTags = normalizeTags(tags)
        val hasTwx = detectTwixtorOrSpeedRemap(layer)
        val createdFiles = ArrayList<File>()
        try {
            val baseLayer = prepareLayerForStorage(layer)
            val primaryUri = layer.mediaFill?.uri ?: layer.node["src"]
            val uris = baseLayer.node.storedMediaUris()
            val moved = LinkedHashMap<String, String>()
            var primaryMediaFileName: String? = null
            var primaryDecl: MediaDeclaration? = primaryUri?.let { hostScene?.media(it) ?: layer.nested?.media(it) }

            for (uri in uris) {
                val mediaDecl = hostScene?.media(uri) ?: layer.nested?.media(uri)
                val preferred = mediaDecl?.filename?.ifBlank { null }
                    ?: hostScene?.mediaName(uri)
                    ?: fallbackNameFromAddress(uri)
                val source = if (uri == primaryUri && sourceMediaPath != null) {
                    listOf(sourceMediaPath, uri)
                } else {
                    listOf(uri)
                }
                val copiedName = copyFirstReadable(source, preferred, shortId, mediaDecl?.size ?: -1L)
                if (copiedName != null) {
                    createdFiles += mediaDir.child(copiedName)
                    moved[uri] = CLIP_MEDIA_PREFIX + copiedName
                    if (uri == primaryUri || primaryMediaFileName == null) {
                        primaryMediaFileName = copiedName
                        if (mediaDecl != null) primaryDecl = mediaDecl
                    }
                }
            }

            if (primaryMediaFileName == null && sourceMediaPath != null) {
                val copiedName = copyFirstReadable(listOf(sourceMediaPath), fallbackNameFromAddress(sourceMediaPath), shortId, -1L)
                if (copiedName != null) {
                    createdFiles += mediaDir.child(copiedName)
                    primaryMediaFileName = copiedName
                    if (primaryUri != null) moved[primaryUri] = CLIP_MEDIA_PREFIX + copiedName
                }
            }

            val localizedLayerNode = baseLayer.node.mapMediaUris { moved[it] ?: it }
            val sceneW = (primaryDecl?.width?.takeIf { it > 0 } ?: hostScene?.width ?: 1080).coerceAtLeast(1)
            val sceneH = (primaryDecl?.height?.takeIf { it > 0 } ?: hostScene?.height ?: 1920).coerceAtLeast(1)
            val sceneFps = (hostScene?.fps ?: primaryDecl?.fps?.toInt()?.takeIf { it > 0 } ?: 30).coerceAtLeast(1)
            val decls = uris.mapNotNull { uri ->
                val targetUri = moved[uri] ?: uri
                val old = hostScene?.media(uri) ?: layer.nested?.media(uri)
                if (old != null) MediaDeclaration(old.node.with("uri", targetUri))
                else moved[uri]?.let { MediaDeclaration(XmlNode("media", linkedMapOf("uri" to targetUri, "filename" to it.removePrefix(CLIP_MEDIA_PREFIX)))) }
            }.distinctBy { it.uri }

            val baseScene = Scene.create(cleanName, sceneW, sceneH, sceneFps, 0)
            val elementScene = Scene(
                baseScene.node.with("type", "clip").with("totalTime", "${Layer(localizedLayerNode).endTime}"),
            ).let { s -> decls.fold(s) { acc, m -> acc.withMedia(m) } }.add(Layer(localizedLayerNode))

            val elementFileName = "e_$id.xml"
            val elementOut = elementsDir.child(elementFileName)
            writeAtomically(elementOut, write = elementScene::writeXml)
            createdFiles += elementOut

            val thumbFileName = if (thumbBytes != null && thumbBytes.isNotEmpty()) {
                val tName = "t_$id.png"
                val tFile = thumbsDir.child(tName)
                writeFileAtomically(tFile) { it.write(thumbBytes) }
                createdFiles += tFile
                tName
            } else null

            val layerDurationUs = (baseLayer.endTime - baseLayer.startTime).coerceAtLeast(0).toLong() * 1000L
            val durationUs = if (layerDurationUs > 0L) layerDurationUs else primaryDecl?.duration?.coerceAtLeast(0L) ?: 0L
            val fps = primaryDecl?.fps ?: hostScene?.fps?.toFloat() ?: 30f
            val now = clock()
            val item = SavedClipItem(
                id = id,
                name = cleanName,
                category = category,
                favorite = false,
                tags = cleanTags,
                durationUs = durationUs,
                width = primaryDecl?.width?.takeIf { it > 0 } ?: hostScene?.width ?: 0,
                height = primaryDecl?.height?.takeIf { it > 0 } ?: hostScene?.height ?: 0,
                fps = fps,
                hasTwixtorOrSpeedRemap = hasTwx,
                mediaFileName = primaryMediaFileName,
                elementXmlFileName = elementFileName,
                thumbFileName = thumbFileName,
                createdAtMs = now,
                lastUsedAtMs = now,
                sourceKind = if (layer.kind == "embedScene") "group" else "layer",
                useCount = 0,
            )
            synchronized(lock) {
                val items = loadItemsLocked()
                saveItemsLocked(items + item)
            }
            return item
        } catch (t: Throwable) {
            createdFiles.forEach { runCatching { it.delete() } }
            throw t
        }
    }

    fun importMediaClip(
        sourcePath: String,
        name: String,
        category: SavedClipCategory = SavedClipCategory.CLIP,
        tags: List<String> = emptyList(),
        durationUs: Long = 0L,
        width: Int = 0,
        height: Int = 0,
        fps: Float = 30f,
        isVideo: Boolean = true,
        orientation: Int = 0,
        mimeType: String? = null,
        thumbBytes: ByteArray? = null,
    ): SavedClipItem {
        val id = UUID.randomUUID().toString()
        val shortId = id.substringBefore('-')
        val cleanName = cleanClipName(name, fallbackNameFromAddress(sourcePath).substringBeforeLast('.').ifBlank { "Clip" })
        val cleanTags = normalizeTags(tags)
        val createdFiles = ArrayList<File>()
        try {
            val preferred = fallbackNameFromAddress(sourcePath)
            val mediaFileName = copyManagedMedia(sourcePath, preferred, shortId, -1L)
            createdFiles += mediaDir.child(mediaFileName)

            val clipUri = CLIP_MEDIA_PREFIX + mediaFileName
            val safeW = width.takeIf { it > 0 } ?: 1080
            val safeH = height.takeIf { it > 0 } ?: 1920
            val safeFps = fps.takeIf { it > 0f && it.isFinite() } ?: 30f
            val durationMs = if (isVideo) {
                (durationUs / 1000L).coerceIn(100L, Int.MAX_VALUE.toLong()).toInt()
            } else {
                5000
            }
            val mediaAttrs = linkedMapOf(
                "uri" to clipUri,
                "filename" to mediaFileName,
                "title" to cleanName,
                "type" to (mimeType ?: if (isVideo) "video/mp4" else "image/png"),
                "orientation" to "$orientation",
                "width" to "$safeW",
                "height" to "$safeH",
            )
            if (isVideo) {
                mediaAttrs["duration"] = "${durationUs.coerceAtLeast(durationMs * 1000L)}"
                mediaAttrs["fps"] = String.format(Locale.US, "%.2f", safeFps)
            }
            val mediaDecl = MediaDeclaration(XmlNode("media", mediaAttrs))

            val layerAttrs = linkedMapOf(
                "id" to "${Layer.newId()}",
                "label" to cleanName,
                "startTime" to "0",
                "endTime" to "$durationMs",
                "fillType" to "media",
                "mediaFillMode" to "fill",
                "s" to ".rect",
            )
            if (isVideo) {
                layerAttrs["fillVideo"] = clipUri
                layerAttrs["outTime"] = "$durationMs"
            } else {
                layerAttrs["fillImage"] = clipUri
            }
            var layer = Layer(XmlNode("shape", layerAttrs))
                .withTransform("location", safeW / 2f, safeH / 2f, 0f)
                .withProp("size", "vec2", safeW / 2f, safeH / 2f)
            if (orientation != 0) layer = layer.withTransform("rotation", orientation.toFloat())

            val baseScene = Scene.create(cleanName, safeW, safeH, safeFps.toInt().coerceAtLeast(1), 0)
            val elementScene = Scene(baseScene.node.with("type", "clip").with("totalTime", "$durationMs"))
                .withMedia(mediaDecl)
                .add(layer, listOf(mediaDecl))

            val elementFileName = "e_$id.xml"
            val elementOut = elementsDir.child(elementFileName)
            writeAtomically(elementOut, write = elementScene::writeXml)
            createdFiles += elementOut

            val thumbFileName = if (thumbBytes != null && thumbBytes.isNotEmpty()) {
                val tName = "t_$id.png"
                val tFile = thumbsDir.child(tName)
                writeFileAtomically(tFile) { it.write(thumbBytes) }
                createdFiles += tFile
                tName
            } else null

            val now = clock()
            val item = SavedClipItem(
                id = id,
                name = cleanName,
                category = category,
                favorite = false,
                tags = cleanTags,
                durationUs = if (isVideo) durationUs.coerceAtLeast(durationMs * 1000L) else durationMs * 1000L,
                width = width,
                height = height,
                fps = safeFps,
                hasTwixtorOrSpeedRemap = false,
                mediaFileName = mediaFileName,
                elementXmlFileName = elementFileName,
                thumbFileName = thumbFileName,
                createdAtMs = now,
                lastUsedAtMs = now,
                sourceKind = "media",
                useCount = 0,
            )
            synchronized(lock) {
                val items = loadItemsLocked()
                saveItemsLocked(items + item)
            }
            return item
        } catch (t: Throwable) {
            createdFiles.forEach { runCatching { it.delete() } }
            throw t
        }
    }

    fun rename(id: String, newName: String): SavedClipItem? {
        val clean = newName.replace('\n', ' ').trim().take(MAX_NAME_LENGTH)
        if (clean.isEmpty()) return null
        return updateItem(id) { it.copy(name = clean) }
    }

    fun setCategory(id: String, category: SavedClipCategory): SavedClipItem? =
        updateItem(id) { it.copy(category = category) }

    fun setTags(id: String, tags: List<String>): SavedClipItem? =
        updateItem(id) { it.copy(tags = normalizeTags(tags)) }

    fun toggleFavorite(id: String): SavedClipItem? =
        updateItem(id) { it.copy(favorite = !it.favorite) }

    fun markUsed(id: String): SavedClipItem? =
        updateItem(id) { it.copy(lastUsedAtMs = clock(), useCount = it.useCount + 1) }

    fun duplicate(id: String): SavedClipItem? = synchronized(lock) {
        val items = loadItemsLocked()
        val original = items.firstOrNull { it.id == id } ?: return null
        val sourceXml = elementFile(original)?.takeIf { it.isFile } ?: return null
        val newId = UUID.randomUUID().toString()
        val newElementName = "e_$newId.xml"
        val newElementFile = elementsDir.child(newElementName)
        val created = ArrayList<File>()
        try {
            val scene = Scene.parse(sourceXml.readText())
            val copyName = cleanClipName("${original.name} Copy", original.name)
            writeAtomically(newElementFile, write = scene.withTitle(copyName)::writeXml)
            created += newElementFile
            val now = clock()
            val copyItem = original.copy(
                id = newId,
                name = copyName,
                elementXmlFileName = newElementName,
                createdAtMs = now,
                lastUsedAtMs = now,
                useCount = 0,
            )
            saveItemsLocked(items + copyItem)
            return copyItem
        } catch (t: Throwable) {
            created.forEach { runCatching { it.delete() } }
            throw t
        }
    }

    fun delete(id: String): Boolean = synchronized(lock) {
        val items = loadItemsLocked()
        val target = items.firstOrNull { it.id == id } ?: return false
        val remaining = items.filterNot { it.id == id }
        val targetMediaNames = referencedMediaNames(target)
        saveItemsLocked(remaining)

        val keptElements = remaining.mapTo(HashSet()) { it.elementXmlFileName }
        val keptThumbs = remaining.mapNotNullTo(HashSet()) { it.thumbFileName }
        val keptMedia = HashSet<String>()
        for (item in remaining) {
            keptMedia += referencedMediaNames(item)
        }

        if (target.elementXmlFileName !in keptElements) {
            elementFile(target)?.let { runCatching { it.delete() } }
        }
        target.thumbFileName?.takeIf { it !in keptThumbs }?.let { thumb ->
            if (safeSegment(thumb)) runCatching { File(thumbsDir, thumb).delete() }
        }
        for (mediaName in targetMediaNames) {
            if (mediaName !in keptMedia && safeSegment(mediaName)) {
                runCatching { File(mediaDir, mediaName).delete() }
            }
        }
        true
    }

    fun buildInsertableLayer(
        item: SavedClipItem,
        insertAtUs: Long,
        existingLayerIds: Set<Long>,
        targetScene: Scene? = null,
    ): ClipBuildResult {
        val xmlFile = elementFile(item)
        if (xmlFile == null || !xmlFile.isFile) {
            return ClipBuildResult.InvalidClip("Missing element definition for ${item.id}")
        }
        val parsed = runCatching { Scene.parse(xmlFile.readText()) }.getOrNull()
            ?: return ClipBuildResult.InvalidClip("Corrupted element XML for ${item.id}")
        val rawLayer = parsed.layers.firstOrNull()
            ?: return ClipBuildResult.InvalidClip("No layer found in ${item.id}")

        val primaryName = item.mediaFileName
        if (primaryName != null) {
            if (!safeSegment(primaryName)) return ClipBuildResult.MissingMedia(primaryName)
            val file = File(mediaDir, primaryName)
            if (!file.isFile) return ClipBuildResult.MissingMedia(primaryName)
        }

        val clipRefs = parsed.node.storedMediaUris()
            .filter { it.startsWith(CLIP_MEDIA_PREFIX) }
            .map { it.removePrefix(CLIP_MEDIA_PREFIX) }
        for (name in clipRefs) {
            if (!safeSegment(name) || !File(mediaDir, name).isFile) {
                return ClipBuildResult.MissingMedia(name)
            }
        }

        val resolvedSceneNode = parsed.node.mapMediaUris { uri ->
            when {
                uri.startsWith(CLIP_MEDIA_PREFIX) -> {
                    val fileName = uri.removePrefix(CLIP_MEDIA_PREFIX)
                    File(mediaDir, fileName).toURI().toString()
                }
                primaryName != null && uri == (rawLayer.mediaFill?.uri ?: rawLayer.node["src"]) -> {
                    File(mediaDir, primaryName).toURI().toString()
                }
                else -> uri
            }
        }
        val resolvedScene = Scene(resolvedSceneNode)
        var baseLayer = resolvedScene.layers.firstOrNull()
            ?: return ClipBuildResult.InvalidClip("No resolved layer in ${item.id}")

        if (item.sourceKind == "media" && targetScene != null) {
            baseLayer = fitMediaLayerToScene(baseLayer, resolvedScene.media, targetScene, item.name)
        }

        val insertAtMs = (insertAtUs.coerceAtLeast(0L) / 1000L).coerceAtMost(Int.MAX_VALUE.toLong()).toInt()
        val used = existingLayerIds.toHashSet()
        val nextId: () -> Long = { generateSequence { Layer.newId() }.first { used.add(it) } }
        val copied = copyLayers(
            listOf(baseLayer),
            startTime = insertAtMs,
            preserveOutsideParents = false,
            newId = nextId,
        ).single()
        val guaranteedUnique = Layer(ensureLayerIds(copied.node, used, nextId))
        val usedUris = guaranteedUnique.node.storedMediaUris()
        val mediaDecls = resolvedScene.media.filter { it.uri in usedUris }
        return ClipBuildResult.Ready(InsertableClip(guaranteedUnique, mediaDecls))
    }

    private fun ensureLayerIds(node: XmlNode, used: MutableSet<Long>, nextId: () -> Long): XmlNode {
        var current = node
        if (current.name in Scene.LAYER_TAGS) {
            val id = current["id"]?.toLongOrNull()?.takeIf { it > 0L }
            if (id == null) {
                current = current.with("id", "${nextId()}")
            } else {
                used.add(id)
            }
        }
        return if (current.children.isEmpty()) current
        else current.copy(children = current.children.map { ensureLayerIds(it, used, nextId) })
    }

    private fun fitMediaLayerToScene(
        layer: Layer,
        mediaList: List<MediaDeclaration>,
        scene: Scene,
        title: String,
    ): Layer {
        val fill = layer.mediaFill ?: return layer.withLabel(title)
        val decl = mediaList.firstOrNull { it.uri == fill.uri } ?: return layer.withLabel(title)
        if (decl.width <= 0 || decl.height <= 0) return layer.withLabel(title)
        val turned = decl.orientation == 90 || decl.orientation == 270
        val w = if (turned) decl.height else decl.width
        val h = if (turned) decl.width else decl.height
        val atWidth = h.toLong() * scene.width / w
        val fitted = if (atWidth <= scene.height) scene.width to atWidth.toInt()
        else (w.toLong() * scene.height / h).toInt() to scene.height
        val raw = if (turned) fitted.second to fitted.first else fitted
        return layer.withLabel(title)
            .withTransform("location", scene.width / 2f, scene.height / 2f, 0f)
            .withProp("size", "vec2", raw.first / 2f, raw.second / 2f)
    }

    private fun updateItem(id: String, transform: (SavedClipItem) -> SavedClipItem): SavedClipItem? =
        synchronized(lock) {
            val items = loadItemsLocked()
            var updated: SavedClipItem? = null
            val next = items.map { item ->
                if (item.id == id) transform(item).also { updated = it } else item
            }
            if (updated == null) return null
            saveItemsLocked(next)
            updated
        }

    private fun referencedMediaNames(item: SavedClipItem): Set<String> {
        val out = LinkedHashSet<String>()
        item.mediaFileName?.takeIf(::safeSegment)?.let { out += it }
        val xml = elementFile(item)?.takeIf { it.isFile }
        if (xml != null) {
            runCatching {
                val parsed = Scene.parse(xml.readText())
                parsed.node.storedMediaUris()
                    .filter { it.startsWith(CLIP_MEDIA_PREFIX) }
                    .map { it.removePrefix(CLIP_MEDIA_PREFIX) }
                    .filter(::safeSegment)
                    .forEach(out::add)
            }
        }
        return out
    }

    private fun prepareLayerForStorage(layer: Layer): Layer {
        var node = layer.node.with("parent", null).with("link", null)
        for (slot in MotionSlot.entries) {
            val record = MotionRecord.parse(node[slot.attr])
            if (record?.transition == true) {
                node = node.with(slot.attr, null)
            }
        }
        return Layer(node).movedTo(0)
    }

    private fun defaultCategoryFor(layer: Layer): SavedClipCategory = when {
        detectTwixtorOrSpeedRemap(layer) -> SavedClipCategory.TWIXTOR
        layer.kind == "embedScene" -> SavedClipCategory.ELEMENT
        else -> SavedClipCategory.CLIP
    }

    private fun copyFirstReadable(
        sources: List<String>,
        preferredName: String,
        shortId: String,
        expectedBytes: Long,
    ): String? {
        for (source in sources) {
            val copied = runCatching { copyManagedMedia(source, preferredName, shortId, expectedBytes) }.getOrNull()
            if (copied != null) return copied
        }
        return null
    }

    private fun copyManagedMedia(
        source: String,
        preferredName: String,
        shortId: String,
        expectedBytes: Long,
    ): String {
        mediaDir.mkdirs()
        val needed = maxOf(expectedBytes, 0L) + MIN_FREE_BYTES
        if (freeSpace(mediaDir) < needed) throw InsufficientClipStorageException(needed)
        val input = openStream(source) ?: throw FileNotFoundException("Cannot open $source")
        val cleanName = sanitizeClipFileName(preferredName)
        val temp = File.createTempFile("clip-", ".part", mediaDir)
        try {
            input.use { src ->
                temp.outputStream().use { out ->
                    val buffer = ByteArray(1 shl 16)
                    while (true) {
                        val read = src.read(buffer)
                        if (read < 0) break
                        out.write(buffer, 0, read)
                    }
                    out.fd.sync()
                }
            }
            if (temp.length() <= 0L) throw IOException("Empty media file: $source")
            val base = "m_${shortId}_$cleanName"
            val target = uniqueFile(mediaDir, base)
            if (!temp.renameTo(target)) throw IOException("Cannot finalize managed media ${target.name}")
            return target.name
        } finally {
            temp.delete()
        }
    }

    private fun openStream(source: String): InputStream? {
        if (source.startsWith("content:") || source.startsWith("file:")) {
            return openUri(source) ?: runCatching {
                if (source.startsWith("file:")) File(URI(source)).takeIf { it.isFile }?.inputStream() else null
            }.getOrNull()
        }
        return File(source).takeIf { it.isFile }?.inputStream()
    }

    private fun uniqueFile(dir: File, name: String): File {
        val dot = name.lastIndexOf('.').takeIf { it > 0 } ?: name.length
        val stem = name.substring(0, dot)
        val ext = name.substring(dot)
        var n = 1
        while (true) {
            val candidateName = if (n == 1) name else "${stem}_$n$ext"
            val candidate = File(dir, candidateName)
            if (!candidate.exists()) return candidate
            n++
        }
    }

    private fun loadItemsLocked(): List<SavedClipItem> {
        if (indexFile.isFile) {
            val primary = runCatching { parseIndex(indexFile.readText()) }.getOrNull()
            if (primary != null) return primary
            if (corruptIndexFile.exists()) corruptIndexFile.delete()
            indexFile.renameTo(corruptIndexFile)
        }
        if (backupIndexFile.isFile) {
            val recovered = runCatching { parseIndex(backupIndexFile.readText()) }.getOrNull()
            if (recovered != null) {
                runCatching { writeAtomically(indexFile, serializeIndex(recovered)) }
                return recovered
            }
        }
        return emptyList()
    }

    private fun saveItemsLocked(items: List<SavedClipItem>) {
        root.mkdirs()
        if (indexFile.isFile) {
            val existing = runCatching { indexFile.readText() }.getOrNull()
            if (existing != null && runCatching { parseIndex(existing) }.isSuccess) {
                runCatching { writeAtomically(backupIndexFile, existing) }
            }
        }
        val json = serializeIndex(items)
        writeAtomically(indexFile, json)
        runCatching { writeAtomically(backupIndexFile, json) }
    }

    private fun parseIndex(text: String): List<SavedClipItem> {
        val obj = JSONObject(text)
        val array = obj.optJSONArray("items") ?: JSONArray()
        val out = ArrayList<SavedClipItem>(array.length())
        val seen = HashSet<String>()
        for (i in 0 until array.length()) {
            val entry = array.optJSONObject(i) ?: continue
            val id = entry.optString("id").takeIf { it.isNotBlank() && safeSegment(it) && seen.add(it) } ?: continue
            val elementXml = entry.optString("elementXmlFileName").takeIf(::safeSegment) ?: continue
            val tagsArr = entry.optJSONArray("tags") ?: JSONArray()
            val tags = ArrayList<String>(tagsArr.length())
            for (t in 0 until tagsArr.length()) {
                val tag = tagsArr.optString(t).trim()
                if (tag.isNotEmpty()) tags += tag
            }
            val mediaName = if (entry.isNull("mediaFileName")) null else entry.optString("mediaFileName").takeIf { it.isNotBlank() && safeSegment(it) }
            val thumbName = if (entry.isNull("thumbFileName")) null else entry.optString("thumbFileName").takeIf { it.isNotBlank() && safeSegment(it) }
            out += SavedClipItem(
                id = id,
                name = entry.optString("name").ifBlank { "Clip" },
                category = SavedClipCategory.fromKey(entry.optString("category")),
                favorite = entry.optBoolean("favorite", false),
                tags = tags.distinct(),
                durationUs = entry.optLong("durationUs", 0L).coerceAtLeast(0L),
                width = entry.optInt("width", 0).coerceAtLeast(0),
                height = entry.optInt("height", 0).coerceAtLeast(0),
                fps = entry.optDouble("fps", 30.0).toFloat().takeIf { it > 0f && it.isFinite() } ?: 30f,
                hasTwixtorOrSpeedRemap = entry.optBoolean("hasTwixtorOrSpeedRemap", false),
                mediaFileName = mediaName,
                elementXmlFileName = elementXml,
                thumbFileName = thumbName,
                createdAtMs = entry.optLong("createdAtMs", 0L),
                lastUsedAtMs = entry.optLong("lastUsedAtMs", 0L),
                sourceKind = entry.optString("sourceKind", "layer").ifBlank { "layer" },
                useCount = entry.optInt("useCount", 0).coerceAtLeast(0),
            )
        }
        return out
    }

    private fun serializeIndex(items: List<SavedClipItem>): String {
        val array = JSONArray()
        for (item in items) {
            val obj = JSONObject()
                .put("id", item.id)
                .put("name", item.name)
                .put("category", item.category.key)
                .put("favorite", item.favorite)
                .put("tags", JSONArray(item.tags))
                .put("durationUs", item.durationUs)
                .put("width", item.width)
                .put("height", item.height)
                .put("fps", item.fps.toDouble())
                .put("hasTwixtorOrSpeedRemap", item.hasTwixtorOrSpeedRemap)
                .put("mediaFileName", item.mediaFileName ?: JSONObject.NULL)
                .put("elementXmlFileName", item.elementXmlFileName)
                .put("thumbFileName", item.thumbFileName ?: JSONObject.NULL)
                .put("createdAtMs", item.createdAtMs)
                .put("lastUsedAtMs", item.lastUsedAtMs)
                .put("sourceKind", item.sourceKind)
                .put("useCount", item.useCount)
            array.put(obj)
        }
        return JSONObject().put("version", INDEX_VERSION).put("items", array).toString(2)
    }

    companion object {
        const val CLIP_MEDIA_PREFIX = "clipmedia://"
        private const val INDEX_VERSION = 1
        private const val MAX_NAME_LENGTH = 80
        private const val MIN_FREE_BYTES = 1L shl 20
    }
}

private fun cleanClipName(raw: String, fallback: String): String =
    raw.replace('\n', ' ').trim().take(80).ifEmpty { fallback.replace('\n', ' ').trim().take(80).ifEmpty { "Clip" } }

private fun normalizeTags(tags: List<String>): List<String> =
    tags.map { it.trim() }.filter { it.isNotEmpty() }.distinctBy { it.lowercase(Locale.ROOT) }

private fun fallbackNameFromAddress(address: String): String {
    val last = address.substringAfterLast('/').substringAfterLast('\\').substringBefore('?')
    return last.ifBlank { "clip.bin" }
}

private fun sanitizeClipFileName(raw: String): String {
    val base = raw.substringAfterLast('/').substringAfterLast('\\').substringBefore('?')
    val cleaned = base.replace(Regex("[^A-Za-z0-9._-]"), "_").trim('.')
    if (cleaned.isEmpty() || cleaned == "." || cleaned == "..") return "clip.bin"
    if (cleaned.length <= 64) return cleaned
    val dot = cleaned.lastIndexOf('.').takeIf { it > 0 && cleaned.length - it <= 8 }
    return if (dot != null) cleaned.substring(0, 64 - (cleaned.length - dot)) + cleaned.substring(dot) else cleaned.take(64)
}
