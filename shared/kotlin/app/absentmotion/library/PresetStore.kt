package app.absentmotion.library

import app.absentmotion.editor.applyPreset
import app.absentmotion.editor.imageLayer
import app.absentmotion.editor.presetScene
import app.absentmotion.editor.videoLayer
import app.absentmotion.engine.EngineThread
import app.absentmotion.media.imageDeclaration
import app.absentmotion.model.Layer
import app.absentmotion.model.MediaDeclaration
import app.absentmotion.model.Scene
import app.absentmotion.model.XmlNode
import app.absentmotion.model.effects
import app.absentmotion.model.mapMediaUris
import app.absentmotion.model.storedMediaUris
import app.absentmotion.platform.Context
import app.absentmotion.platform.Uri
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.withContext
import org.json.JSONArray
import org.json.JSONObject
import java.io.File
import java.io.IOException
import java.io.InputStream
import java.io.OutputStream
import java.net.URI
import java.util.Locale
import java.util.UUID
import java.util.zip.ZipEntry
import java.util.zip.ZipOutputStream

data class SavedPreset(
    val id: String,
    val scene: Scene,
    val metadata: PresetMetadata = PresetStore.deriveMetadata(id, scene),
) {
    val title: String get() = scene.title
    val category: PresetCategory get() = metadata.category
    val durationMs: Int get() = metadata.durationMs
    val effectIds: List<String> get() = metadata.effectIds
    val layer: Layer? get() = scene.layers.firstOrNull()

    fun layerFor(kind: String?): Layer? {
        val all = scene.layers
        if (all.size <= 1) return all.firstOrNull()
        val match = kind?.let { k -> all.firstOrNull { it.kind == k && it.effects.isNotEmpty() } }
        return match ?: all.firstOrNull { it.effects.isNotEmpty() } ?: all.firstOrNull()
    }

    val ownLook: Boolean get() = layer?.let { it.kind != "audio" && it.node.storedMediaUris().isEmpty() } == true
    val pictureIndex: Int get() = Math.floorMod(id.hashCode(), PresetPictures.size)

    val placeholder: PresetPlaceholder
        get() {
            val tag = scene.node.child("placeholder")
            tag?.get("asset")?.let(PresetPictures::indexOf)?.takeIf { it >= 0 }?.let { return PresetPlaceholder.Picture(it) }
            (tag?.get("fillVideo") ?: tag?.get("fillImage"))?.let { uri -> scene.media(uri)?.let { return PresetPlaceholder.Media(it) } }
            return if (ownLook) PresetPlaceholder.Own else PresetPlaceholder.Picture(pictureIndex)
        }
}

sealed interface PresetPlaceholder {
    data object Own : PresetPlaceholder
    data class Picture(val index: Int) : PresetPlaceholder
    data class Media(val media: MediaDeclaration) : PresetPlaceholder
}

val PresetPictures = listOf(
    "tutorial/picture.jpg", "tutorial/picture2.jpg", "presets/placeholders/hills.webp",
    "presets/placeholders/city.webp", "presets/placeholders/shapes.webp", "presets/placeholders/ocean.webp",
)

fun placeholderScene(preset: SavedPreset, media: MediaDeclaration?): Scene? {
    val layer = preset.layer ?: return null
    val node = preset.scene.node
    val base = Scene(node.copy(children = node.children.filter { it.name !in Scene.LAYER_TAGS && it.name != "media" && it.name != "placeholder" }))
    if (media == null) return if (preset.ownLook) base.add(layer) else null
    val frame = base.frameAt(layer.startTime)
    val made = (if (media.duration > 0) base.videoLayer(media, frame) else base.imageLayer(media, frame, 1)) ?: return null
    val timed = made.copy(node = made.node.with("id", "${layer.id}").with("startTime", "${layer.startTime}").with("endTime", "${layer.endTime}"))
    return base.add(applyPreset(timed, layer), listOf(media))
}

internal fun Scene.withPlaceholder(choice: PresetPlaceholder): Scene {
    val tag = when (choice) {
        PresetPlaceholder.Own -> null
        is PresetPlaceholder.Picture -> XmlNode("placeholder", mapOf("asset" to PresetPictures[choice.index]))
        is PresetPlaceholder.Media -> XmlNode("placeholder", mapOf((if (choice.media.duration > 0) "fillVideo" else "fillImage") to choice.media.uri))
    }
    val placed = Scene(node.copy(children = node.children.filter { it.name != "placeholder" } + listOfNotNull(tag)))
    return if (choice is PresetPlaceholder.Media) placed.withMedia(choice.media) else placed
}

suspend fun placeholderScene(context: Context, preset: SavedPreset, choice: PresetPlaceholder): Scene? = withContext(Dispatchers.IO) {
    val media = when (choice) {
        PresetPlaceholder.Own -> null
        is PresetPlaceholder.Media -> choice.media
        is PresetPlaceholder.Picture -> presetPicture(context, choice.index) ?: return@withContext null
    }
    placeholderScene(preset, media)
}

private suspend fun presetPicture(context: Context, index: Int): MediaDeclaration? {
    val asset = PresetPictures[index]
    val file = File(context.filesDir, "media/preset-pictures/${asset.substringAfterLast('/')}")
    if (!file.isFile) runCatching {
        file.parentFile?.mkdirs()
        val part = File(file.parentFile, "${file.name}.part")
        context.assets.open(asset).use { input -> part.outputStream().use { input.copyTo(it) } }
        if (!part.renameTo(file)) part.delete()
    }
    return if (file.isFile) imageDeclaration(context, Uri.fromFile(file)) else null
}

suspend fun presetCardPicture(context: Context, preset: SavedPreset, engine: EngineThread): ByteArray? = withContext(Dispatchers.IO) {
    val thumbFile = preset.metadata.thumbnailPath?.let(::File)?.takeIf { it.isFile && it.length() > 0L }
    if (thumbFile != null) {
        runCatching { thumbFile.readBytes() }.getOrNull()?.let { return@withContext it }
    }
    val choice = preset.placeholder
    val key = sha256String(preset.scene.node.toXml() + choice)
    val cached = File(context.cacheDir, "presets/$key.png")
    if (cached.isFile && cached.length() > 0) runCatching { cached.readBytes() }.getOrNull()?.let { return@withContext it }
    val picture = listOf(choice, PresetPlaceholder.Picture(preset.pictureIndex)).distinct().firstNotNullOfOrNull { c ->
        placeholderScene(context, preset, c)?.let { renderPresetPicture(engine, it) }
    } ?: return@withContext null
    keepCached(cached, picture)
    picture
}

fun addPresetBundle(context: Context, file: File): String {
    val projects = ProjectStore(context)
    return PresetStore(context).addBundle(projects, Importer.forApp(context, projects), TemplateStore(context)::localize) { file.inputStream() }
}

internal suspend fun addPresetBundle(context: Context, file: File, review: suspend (List<ImportReport>, ProjectStore) -> Unit): String {
    val projects = ProjectStore(context)
    val reports = withContext(Dispatchers.IO) { Importer.forApp(context, projects).import { file.inputStream() } }
    try {
        val report = reports.singleOrNull() ?: throw IOException("Cannot add the preset")
        review(reports, projects)
        return withContext(Dispatchers.IO) { PresetStore(context).adopt(projects, report.id, TemplateStore(context)::localize) }
            ?: throw IOException("Cannot add the preset")
    } catch (failure: Exception) {
        withContext(kotlinx.coroutines.NonCancellable + Dispatchers.IO) { reports.forEach { projects.delete(it.id) } }
        throw failure
    }
}

class PresetStore private constructor(
    private val baseFilesDir: File?,
    initialDir: File,
    initialNamespace: String,
    private val followActiveWorkspace: Boolean,
) {
    constructor(dir: File) : this(
        baseFilesDir = null,
        initialDir = dir,
        initialNamespace = LOCAL_GUEST_ACCOUNT_ID,
        followActiveWorkspace = false,
    )

    constructor(context: Context) : this(
        baseFilesDir = context.applicationContext.filesDir,
        initialDir = WorkspacePaths.presetDir(context.applicationContext.filesDir, AccountWorkspace.currentNamespace),
        initialNamespace = AccountWorkspace.currentNamespace,
        followActiveWorkspace = true,
    )

    constructor(context: Context, workspaceNamespace: String) : this(
        baseFilesDir = context.applicationContext.filesDir,
        initialDir = WorkspacePaths.presetDir(context.applicationContext.filesDir, workspaceNamespace),
        initialNamespace = workspaceNamespace,
        followActiveWorkspace = false,
    )

    private val mutableNamespace = MutableStateFlow(WorkspacePaths.normalizeNamespace(initialNamespace))
    val workspaceNamespace: StateFlow<String> = mutableNamespace.asStateFlow()

    @Volatile private var dir: File = initialDir

    private fun activeDir(): File {
        if (followActiveWorkspace && baseFilesDir != null) {
            val active = AccountWorkspace.currentNamespace
            if (active != mutableNamespace.value) {
                setWorkspaceNamespace(active)
            }
        }
        return dir
    }

    @Synchronized
    fun setWorkspaceNamespace(namespace: String) {
        val base = baseFilesDir ?: return
        val normalized = WorkspacePaths.normalizeNamespace(namespace)
        if (normalized == mutableNamespace.value) return
        dir = WorkspacePaths.presetDir(base, normalized)
        mutableNamespace.value = normalized
    }

    fun list(migration: app.absentmotion.compat.EffectMigration? = null): List<SavedPreset> =
        activeDir().listFiles { f -> f.isFile && f.extension == "xml" && safeSegment(f.nameWithoutExtension) }
            .orEmpty()
            .sortedByDescending { it.savedTime() }
            .mapNotNull { load(it.nameWithoutExtension, migration) }

    fun listByCategory(
        category: PresetCategory,
        migration: app.absentmotion.compat.EffectMigration? = null,
    ): List<SavedPreset> {
        val all = list(migration)
        return if (category == PresetCategory.ALL) all else all.filter { it.category == category }
    }

    fun categoryCounts(migration: app.absentmotion.compat.EffectMigration? = null): Map<PresetCategory, Int> {
        val all = list(migration)
        val counts = LinkedHashMap<PresetCategory, Int>(PresetCategory.entries.size)
        counts[PresetCategory.ALL] = all.size
        for (cat in PresetCategory.assignable) {
            counts[cat] = all.count { it.category == cat }
        }
        return counts
    }

    fun search(
        query: String,
        category: PresetCategory = PresetCategory.ALL,
        importedOnly: Boolean = false,
        sort: PresetSortOrder = PresetSortOrder.Newest,
        migration: app.absentmotion.compat.EffectMigration? = null,
        effectNameResolver: ((String) -> String?)? = null,
    ): List<SavedPreset> {
        val terms = query.trim().lowercase(Locale.ROOT).split(Regex("\\s+")).filter { it.isNotEmpty() }
        val filtered = list(migration).filter { preset ->
            if (category != PresetCategory.ALL && preset.category != category) return@filter false
            if (importedOnly && !preset.metadata.imported) return@filter false
            if (terms.isEmpty()) return@filter true
            val haystack = buildList {
                add(preset.title.lowercase(Locale.ROOT))
                add(preset.category.badgeLabel.lowercase(Locale.ROOT))
                preset.metadata.autoSortNote?.let { add(it.lowercase(Locale.ROOT)) }
                for (fxId in preset.effectIds) {
                    add(fxId.lowercase(Locale.ROOT))
                    add(PresetAutoClassifier.normalizeEffectId(fxId))
                    effectNameResolver?.invoke(fxId)?.let { add(it.lowercase(Locale.ROOT)) }
                }
            }
            terms.all { term -> haystack.any { field -> term in field } }
        }
        return when (sort) {
            PresetSortOrder.Newest -> filtered.sortedByDescending { maxOf(it.metadata.updatedAtMs, it.metadata.createdAtMs) }
            PresetSortOrder.NameAZ -> filtered.sortedWith(compareBy<SavedPreset> { it.title.lowercase(Locale.ROOT) }.thenBy { it.id })
            PresetSortOrder.ImportedOnly -> filtered.filter { it.metadata.imported }
                .sortedByDescending { maxOf(it.metadata.updatedAtMs, it.metadata.createdAtMs) }
        }
    }

    fun findByNameOrId(
        query: String,
        migration: app.absentmotion.compat.EffectMigration? = null,
    ): SavedPreset? {
        val clean = query.trim()
        if (clean.isEmpty()) return null
        val all = list(migration)
        all.firstOrNull { it.id == clean }?.let { return it }
        all.firstOrNull { it.title.equals(clean, ignoreCase = true) }?.let { return it }
        return all.firstOrNull { it.title.contains(clean, ignoreCase = true) }
    }

    fun applyPresetToLayer(
        layer: Layer,
        presetId: String,
        migration: app.absentmotion.compat.EffectMigration? = null,
    ): Layer? {
        val preset = load(presetId, migration) ?: return null
        val sourceLayer = preset.layerFor(layer.kind) ?: preset.layer ?: return null
        return applyPreset(layer, sourceLayer, preset.id)
    }

    fun applyPresetToScene(
        scene: Scene,
        layerId: Long,
        presetId: String,
        migration: app.absentmotion.compat.EffectMigration? = null,
    ): Scene? {
        val preset = load(presetId, migration) ?: return null
        val target = scene.layer(layerId) ?: return null
        val sourceLayer = preset.layerFor(target.kind) ?: preset.layer ?: return null
        return scene.update(layerId) { applyPreset(it, sourceLayer, preset.id) }
    }

    fun load(id: String, migration: app.absentmotion.compat.EffectMigration? = null): SavedPreset? {
        if (!safeSegment(id)) return null
        val xmlFile = file(id)
        if (!xmlFile.isFile) return null
        return runCatching {
            val parsed = Scene.parse(xmlFile.readText())
            val scene = migration?.migrate(parsed)?.scene ?: parsed
            val thumb = thumbFile(id).takeIf { it.isFile && it.length() > 0L }?.absolutePath
            val metadata = deriveMetadata(id, scene, xmlFile, thumb)
            SavedPreset(id, scene, metadata)
        }.getOrNull()?.takeIf { it.layer != null }
    }

    fun save(scene: Scene): String {
        val now = System.currentTimeMillis()
        val hasCategory = PresetCategory.fromKey(scene.node[ATTR_CATEGORY])?.isAssignable == true
        val prepared = if (hasCategory) {
            withTimestamps(scene, createdAtMs = now, updatedAtMs = now)
        } else {
            val classified = PresetAutoClassifier.classify(scene)
            applyMetadataAttrs(
                scene = scene,
                category = classified.category,
                autoCategorized = classified.category != PresetCategory.CUSTOM,
                autoSortNote = if (classified.category != PresetCategory.CUSTOM) "Auto-added to ${classified.category.badgeLabel}" else null,
                imported = false,
                createdAtMs = now,
                updatedAtMs = now,
                favorite = scene.node[ATTR_FAVORITE] == "true",
            )
        }
        val id = UUID.randomUUID().toString()
        write(id, prepared)
        bumpRevision()
        return id
    }

    fun saveFromLayer(
        scene: Scene,
        layer: Layer,
        name: String,
        category: PresetCategory? = null,
        autoCategorized: Boolean? = null,
        autoSortNote: String? = null,
        thumbnailBytes: ByteArray? = null,
        nowMs: Long = System.currentTimeMillis(),
    ): SavedPreset {
        val cleanName = name.trim().ifEmpty { layer.label.ifBlank { "Preset" } }
        val built = presetScene(scene, layer, cleanName)
        val resolvedCategory = category?.takeIf { it.isAssignable }
        val classification = if (resolvedCategory == null) PresetAutoClassifier.classify(built) else null
        val finalCategory = resolvedCategory ?: classification!!.category
        val isAuto = autoCategorized ?: (resolvedCategory == null && finalCategory != PresetCategory.CUSTOM)
        val finalNote = autoSortNote ?: if (isAuto && finalCategory != PresetCategory.CUSTOM) "Auto-added to ${finalCategory.badgeLabel}" else null
        return saveWithMetadata(
            scene = built,
            category = finalCategory,
            autoCategorized = isAuto,
            autoSortNote = finalNote,
            imported = false,
            thumbnailBytes = thumbnailBytes,
            nowMs = nowMs,
        )
    }

    fun saveWithMetadata(
        scene: Scene,
        category: PresetCategory? = null,
        autoCategorized: Boolean = false,
        autoSortNote: String? = null,
        imported: Boolean = false,
        thumbnailBytes: ByteArray? = null,
        bundledMedia: Map<String, Pair<String, ByteArray>> = emptyMap(),
        nowMs: Long = System.currentTimeMillis(),
    ): SavedPreset {
        val id = UUID.randomUUID().toString()
        val localizedScene = localizeBundledMediaForPreset(id, scene, bundledMedia)
        val chosenCategory = category?.takeIf { it.isAssignable } ?: PresetAutoClassifier.classify(localizedScene).category
        val prepared = applyMetadataAttrs(
            scene = Scene(localizedScene.node.with("type", "preset")),
            category = chosenCategory,
            autoCategorized = autoCategorized,
            autoSortNote = autoSortNote,
            imported = imported,
            createdAtMs = nowMs,
            updatedAtMs = nowMs,
            favorite = localizedScene.node[ATTR_FAVORITE] == "true",
        )
        write(id, prepared)
        if (thumbnailBytes != null && thumbnailBytes.isNotEmpty()) {
            saveThumbnail(id, thumbnailBytes)
        }
        bumpRevision()
        return checkNotNull(load(id)) { "Saved preset $id could not be reloaded" }
    }

    private fun localizeBundledMediaForPreset(
        id: String,
        scene: Scene,
        bundledMedia: Map<String, Pair<String, ByteArray>>,
    ): Scene {
        if (bundledMedia.isEmpty()) return scene
        val used = scene.node.storedMediaUris().filter { it in bundledMedia }
        if (used.isEmpty()) return scene
        val targetDir = mediaDir(id).apply { mkdirs() }
        val remap = HashMap<String, String>()
        for ((idx, uri) in used.withIndex()) {
            val (name, bytes) = bundledMedia[uri] ?: continue
            val clean = Importer.portable(name.ifBlank { "media_$idx" })
            val target = File(targetDir, "${idx + 1}_$clean")
            writeFileAtomically(target, sync = false) { it.write(bytes) }
            remap[uri] = target.toURI().toString()
        }
        if (remap.isEmpty()) return scene
        return Scene(scene.node.mapMediaUris { remap[it] ?: it })
    }

    fun saveThumbnail(id: String, pngBytes: ByteArray) {
        if (!safeSegment(id) || pngBytes.isEmpty()) return
        val target = thumbFile(id)
        writeFileAtomically(target, sync = false) { it.write(pngBytes) }
    }

    fun updateCategory(
        id: String,
        newCategory: PresetCategory,
        nowMs: Long = System.currentTimeMillis(),
    ): SavedPreset? {
        if (!newCategory.isAssignable) return null
        val preset = load(id) ?: return null
        val updated = applyMetadataAttrs(
            scene = preset.scene,
            category = newCategory,
            autoCategorized = false,
            autoSortNote = if (preset.metadata.imported) "Imported" else null,
            imported = preset.metadata.imported,
            createdAtMs = preset.metadata.createdAtMs.takeIf { it > 0L } ?: nowMs,
            updatedAtMs = nowMs,
            favorite = preset.metadata.isFavorite,
        )
        write(id, updated)
        bumpRevision()
        return load(id)
    }

    fun setFavorite(
        id: String,
        favorite: Boolean,
        nowMs: Long = System.currentTimeMillis(),
    ): SavedPreset? {
        val preset = load(id) ?: return null
        val updated = applyMetadataAttrs(
            scene = preset.scene,
            category = preset.category,
            autoCategorized = preset.metadata.autoCategorized,
            autoSortNote = preset.metadata.autoSortNote,
            imported = preset.metadata.imported,
            createdAtMs = preset.metadata.createdAtMs.takeIf { it > 0L } ?: nowMs,
            updatedAtMs = nowMs,
            favorite = favorite,
        )
        write(id, updated)
        bumpRevision()
        return load(id)
    }

    fun rename(id: String, title: String) {
        val preset = load(id) ?: throw IOException("Cannot read preset $id")
        val clean = title.trim().ifEmpty { preset.title }
        val updated = withTimestamps(
            scene = preset.scene.withTitle(clean),
            createdAtMs = preset.metadata.createdAtMs.takeIf { it > 0L } ?: System.currentTimeMillis(),
            updatedAtMs = System.currentTimeMillis(),
        )
        write(id, updated)
        bumpRevision()
    }

    fun duplicate(id: String, nowMs: Long = System.currentTimeMillis()): SavedPreset? {
        val source = load(id) ?: return null
        val existingTitles = list().mapTo(HashSet()) { it.title }
        var candidateTitle = "${source.title} Copy"
        var suffix = 2
        while (candidateTitle in existingTitles) {
            candidateTitle = "${source.title} Copy $suffix"
            suffix++
        }
        val newId = UUID.randomUUID().toString()
        val oldMediaDir = mediaDir(id)
        val newMediaDir = mediaDir(newId)
        var scene = source.scene.withTitle(candidateTitle)
        if (oldMediaDir.isDirectory) {
            oldMediaDir.copyRecursively(newMediaDir, overwrite = true)
            val oldPrefix = oldMediaDir.toURI().toString().trimEnd('/') + "/"
            val newPrefix = newMediaDir.toURI().toString().trimEnd('/') + "/"
            scene = Scene(scene.node.mapMediaUris { uri ->
                if (uri.startsWith(oldPrefix)) newPrefix + uri.substring(oldPrefix.length) else uri
            })
        }
        val prepared = applyMetadataAttrs(
            scene = scene,
            category = source.category,
            autoCategorized = false,
            autoSortNote = null,
            imported = source.metadata.imported,
            createdAtMs = nowMs,
            updatedAtMs = nowMs,
            favorite = source.metadata.isFavorite,
        )
        write(newId, prepared)
        val oldThumb = thumbFile(id)
        if (oldThumb.isFile) {
            runCatching { oldThumb.copyTo(thumbFile(newId), overwrite = true) }
        }
        bumpRevision()
        return load(newId)
    }

    fun exportPresetXml(id: String): String {
        val preset = load(id) ?: throw IOException("Cannot read preset $id")
        return preset.scene.toXml()
    }

    fun exportPreset(id: String, out: OutputStream, access: MediaAccess? = null) {
        val preset = load(id) ?: throw IOException("Cannot read preset $id")
        val scene = preset.scene
        val uris = scene.node.storedMediaUris().toList()
        val mapped = HashMap<String, String>()
        val mediaFiles = ArrayList<Triple<String, String, File>>()
        uris.forEachIndexed { idx, uri ->
            val file = runCatching { File(URI(uri)) }.getOrNull()?.takeIf { it.isFile && (access == null || access.allows(uri)) }
            if (file != null) {
                val entry = "media/${idx + 1}_${file.name}"
                mapped[uri] = "amproj:$entry"
                mediaFiles += Triple("amproj:$entry", entry, file)
            }
        }
        val portable = if (mapped.isEmpty()) scene else Scene(scene.node.mapMediaUris { mapped[it] ?: it })
        val manifest = JSONObject()
            .put("format", "absentmotion-preset")
            .put("version", 1)
            .put("title", preset.title)
            .put("category", preset.category.key)
            .put("durationMs", preset.durationMs)
            .put("effects", JSONArray(preset.effectIds))
            .put("preset", "preset.xml")
            .put(
                "media",
                JSONArray().apply {
                    for ((uri, entry, file) in mediaFiles) {
                        put(JSONObject().put("uri", uri).put("entry", entry).put("file", file.name))
                    }
                },
            )
        ZipOutputStream(out.buffered()).use { zip ->
            zip.putNextEntry(ZipEntry("preset.xml"))
            zip.write(portable.toXml().toByteArray(Charsets.UTF_8))
            zip.closeEntry()

            for ((_, entry, file) in mediaFiles) {
                zip.putNextEntry(ZipEntry(entry))
                file.inputStream().use { it.copyTo(zip) }
                zip.closeEntry()
            }

            val thumb = thumbFile(id)
            if (thumb.isFile && thumb.length() > 0L) {
                zip.putNextEntry(ZipEntry("thumb.png"))
                thumb.inputStream().use { it.copyTo(zip) }
                zip.closeEntry()
                manifest.put("thumbnail", "thumb.png")
            }

            zip.putNextEntry(ZipEntry("manifest.json"))
            zip.write(manifest.toString().toByteArray(Charsets.UTF_8))
            zip.closeEntry()
        }
    }

    fun setPlaceholder(id: String, choice: PresetPlaceholder) {
        val preset = load(id) ?: throw IOException("Cannot read preset $id")
        write(id, preset.scene.withPlaceholder(choice))
        bumpRevision()
    }

    fun delete(id: String) {
        if (!safeSegment(id)) return
        file(id).delete()
        mediaDir(id).deleteRecursively()
        thumbFile(id).delete()
        bumpRevision()
    }

    fun deleteAll() {
        activeDir().listFiles { f -> f.extension == "xml" }.orEmpty().forEach {
            val id = it.nameWithoutExtension
            if (safeSegment(id)) {
                it.delete()
                mediaDir(id).deleteRecursively()
                thumbFile(id).delete()
            }
        }
        bumpRevision()
    }

    fun adopt(projects: ProjectStore, projectId: String, localize: (Scene, File) -> Scene): String? {
        val scene = projects.load(projectId)?.takeIf { it.layers.isNotEmpty() } ?: return null
        val id = UUID.randomUUID().toString()
        val stored = try { localize(scene, mediaDir(id)) } catch (_: IOException) { null }
        val left = projects.mediaDir(projectId).toURI().toString().trimEnd('/') + "/"
        if (stored == null || stored.node.storedMediaUris().any { it.startsWith(left) }) {
            mediaDir(id).deleteRecursively()
            return null
        }
        val placed = stored.layers.first().mediaFill?.let { stored.media(it.uri) }?.let { stored.withPlaceholder(PresetPlaceholder.Media(it)) } ?: stored
        val now = System.currentTimeMillis()
        val classified = PresetAutoClassifier.classify(placed)
        val prepared = applyMetadataAttrs(
            scene = Scene(placed.node.with("type", "preset")),
            category = classified.category,
            autoCategorized = classified.category != PresetCategory.CUSTOM,
            autoSortNote = if (classified.category != PresetCategory.CUSTOM) "Auto-added to ${classified.category.badgeLabel}" else "Imported",
            imported = true,
            createdAtMs = now,
            updatedAtMs = now,
            favorite = false,
        )
        write(id, prepared)
        projects.delete(projectId)
        bumpRevision()
        return id
    }

    fun addBundle(projects: ProjectStore, importer: Importer, localize: (Scene, File) -> Scene, open: () -> InputStream?): String {
        val reports = importer.import(open)
        val id = reports.singleOrNull()?.let { adopt(projects, it.id, localize) }
        if (id == null) {
            reports.forEach { projects.delete(it.id) }
            throw IOException("Cannot add the preset")
        }
        return id
    }

    internal fun mediaDir(id: String): File = File(activeDir().parentFile, "media").child("preset-$id")

    internal fun thumbFile(id: String): File = File(File(activeDir(), "thumbs"), "$id.png")

    private fun write(id: String, scene: Scene) = writeAtomically(file(id), write = scene::writeXml)

    private fun file(id: String): File = File(activeDir(), "$id.xml")

    companion object {
        internal const val ATTR_CATEGORY = "amCategory"
        internal const val ATTR_AUTO_CAT = "amAutoCat"
        internal const val ATTR_AUTO_NOTE = "amAutoNote"
        internal const val ATTR_IMPORTED = "amImported"
        internal const val ATTR_CREATED_AT = "amCreatedAt"
        internal const val ATTR_UPDATED_AT = "amUpdatedAt"
        internal const val ATTR_FAVORITE = "amFavorite"

        private val revLock = Any()
        private val mutableRevision = MutableStateFlow(0)
        val revision: StateFlow<Int> = mutableRevision.asStateFlow()

        internal fun bumpRevision() {
            synchronized(revLock) {
                mutableRevision.value = mutableRevision.value + 1
            }
        }

        fun forRoot(baseFilesDir: File, workspaceNamespace: String = LOCAL_GUEST_ACCOUNT_ID): PresetStore =
            PresetStore(
                baseFilesDir = baseFilesDir,
                initialDir = WorkspacePaths.presetDir(baseFilesDir, workspaceNamespace),
                initialNamespace = workspaceNamespace,
                followActiveWorkspace = false,
            )

        internal fun deriveMetadata(
            id: String,
            scene: Scene,
            file: File? = null,
            thumbnailPath: String? = null,
        ): PresetMetadata {
            val node = scene.node
            val storedCat = PresetCategory.fromKey(node[ATTR_CATEGORY])?.takeIf { it.isAssignable }
            val classification = if (storedCat == null) PresetAutoClassifier.classify(scene) else null
            val category = storedCat ?: classification!!.category
            val autoCat = if (storedCat != null) {
                node[ATTR_AUTO_CAT] == "true"
            } else {
                category != PresetCategory.CUSTOM
            }
            val imported = node[ATTR_IMPORTED] == "true"
            val note = node[ATTR_AUTO_NOTE]?.takeIf { it.isNotBlank() } ?: when {
                storedCat == null && category != PresetCategory.CUSTOM -> "Auto-added to ${category.badgeLabel}"
                imported -> "Imported"
                else -> null
            }
            val fileTime = file?.let { runCatching { it.savedTime() }.getOrNull() } ?: 0L
            val createdAt = node[ATTR_CREATED_AT]?.toLongOrNull() ?: fileTime
            val updatedAt = node[ATTR_UPDATED_AT]?.toLongOrNull() ?: createdAt
            val layer = scene.layers.firstOrNull()
            val durationMs = layer?.let { (it.endTime - it.startTime).coerceAtLeast(0) }
                ?.takeIf { it > 0 }
                ?: scene.totalTime.coerceAtLeast(0)
            val effectIds = scene.layers.flatMap { l -> l.effects.mapNotNull { it["id"] } }.distinct()
            return PresetMetadata(
                id = id,
                name = scene.title,
                category = category,
                autoCategorized = autoCat,
                autoSortNote = note,
                imported = imported,
                durationMs = durationMs,
                effectIds = effectIds,
                thumbnailPath = thumbnailPath,
                createdAtMs = createdAt,
                updatedAtMs = updatedAt,
                isFavorite = node[ATTR_FAVORITE] == "true",
            )
        }

        private fun withTimestamps(scene: Scene, createdAtMs: Long, updatedAtMs: Long): Scene {
            var n = scene.node
            if (n[ATTR_CREATED_AT] == null) n = n.with(ATTR_CREATED_AT, createdAtMs.toString())
            n = n.with(ATTR_UPDATED_AT, updatedAtMs.toString())
            return Scene(n)
        }

        internal fun applyMetadataAttrs(
            scene: Scene,
            category: PresetCategory,
            autoCategorized: Boolean,
            autoSortNote: String?,
            imported: Boolean,
            createdAtMs: Long,
            updatedAtMs: Long,
            favorite: Boolean,
        ): Scene {
            var n = scene.node
                .with(ATTR_CATEGORY, category.key)
                .with(ATTR_AUTO_CAT, if (autoCategorized) "true" else "false")
                .with(ATTR_AUTO_NOTE, autoSortNote?.takeIf { it.isNotBlank() })
                .with(ATTR_IMPORTED, if (imported) "true" else "false")
                .with(ATTR_CREATED_AT, createdAtMs.toString())
                .with(ATTR_UPDATED_AT, updatedAtMs.toString())
            n = if (favorite) n.with(ATTR_FAVORITE, "true") else n.with(ATTR_FAVORITE, null)
            return Scene(n)
        }
    }
}
