package app.absentmotion.library

import app.absentmotion.compat.EffectMigration
import app.absentmotion.editor.canSavePreset
import app.absentmotion.editor.presetScene
import app.absentmotion.effects.EffectCatalog
import app.absentmotion.model.Layer
import app.absentmotion.model.Scene
import app.absentmotion.model.XmlNode
import app.absentmotion.model.effects
import app.absentmotion.model.mapMediaUris
import app.absentmotion.model.storedMediaUris
import app.absentmotion.platform.Context
import app.absentmotion.platform.Uri
import app.absentmotion.platform.readAtMost
import org.json.JSONObject
import java.io.ByteArrayInputStream
import java.io.File
import java.io.IOException
import java.io.InputStream
import java.util.Locale

data class ImportedPresetEntry(
    val preset: SavedPreset,
    val classification: PresetClassificationResult,
)

data class PresetImportSummary(
    val imported: List<ImportedPresetEntry>,
    val skippedCount: Int = 0,
    val errors: List<String> = emptyList(),
) {
    val count: Int get() = imported.size

    fun formatSummary(): String {
        if (imported.isEmpty()) {
            return errors.firstOrNull() ?: "No presets found to import"
        }
        if (imported.size == 1) {
            val item = imported.first()
            return "Imported \"${item.preset.title}\" → ${item.classification.category.badgeLabel}"
        }
        val grouped = imported.groupingBy { it.classification.category }.eachCount()
            .entries.sortedByDescending { it.value }
            .joinToString(", ") { (cat, n) -> "$n → ${cat.badgeLabel}" }
        return "Imported ${imported.size} presets: $grouped"
    }
}

/**
 * Parses and imports `.aetherpreset`, XML / Alight-compatible preset XML, and `.zip` preset packs
 * into a [PresetStore], automatically classifying each preset when [autoSortEnabled] is true.
 */
class PresetImporter(
    private val store: PresetStore,
    private val access: MediaAccess = MediaAccess.Unlimited,
    private val limits: ImportLimits = ImportLimits(entries = 1_000, scenes = 250, unpacked = 256L shl 20, sceneText = 32 shl 20),
) {
    fun importPresets(
        file: File,
        autoSortEnabled: Boolean = true,
        migration: EffectMigration? = null,
        nowMs: Long = System.currentTimeMillis(),
    ): PresetImportSummary = importPresets(
        sourceName = file.name,
        autoSortEnabled = autoSortEnabled,
        migration = migration,
        nowMs = nowMs,
    ) { file.inputStream() }

    fun importPresets(
        context: Context,
        uri: Uri,
        autoSortEnabled: Boolean = true,
        nowMs: Long = System.currentTimeMillis(),
    ): PresetImportSummary {
        val migration = runCatching {
            EffectMigration.read(context, EffectCatalog.read(context))
        }.getOrNull()
        val sourceName = uri.lastPathSegment
        return importPresets(
            sourceName = sourceName,
            autoSortEnabled = autoSortEnabled,
            migration = migration,
            nowMs = nowMs,
        ) { context.contentResolver.openInputStream(uri) }
    }

    fun importPresets(
        sourceName: String?,
        autoSortEnabled: Boolean = true,
        migration: EffectMigration? = null,
        nowMs: Long = System.currentTimeMillis(),
        open: () -> InputStream?,
    ): PresetImportSummary {
        val rawBytes = open()?.use { it.readAtMost((limits.sceneText + 1)) }
            ?: throw IOException("Cannot open preset file")
        if (rawBytes.isEmpty()) throw IOException("Preset file is empty")

        val isZip = rawBytes.size >= 2 && rawBytes[0] == 'P'.code.toByte() && rawBytes[1] == 'K'.code.toByte()
        return if (isZip) {
            importZipPackage(rawBytes, sourceName, autoSortEnabled, migration, nowMs)
        } else {
            val text = rawBytes.toString(Charsets.UTF_8).removePrefix("\uFEFF")
            importXmlText(text, fallbackTitle(sourceName), autoSortEnabled, migration, emptyMap(), null, nowMs)
        }
    }

    private fun importZipPackage(
        zipBytes: ByteArray,
        sourceName: String?,
        autoSortEnabled: Boolean,
        migration: EffectMigration?,
        nowMs: Long,
    ): PresetImportSummary {
        val xmlEntries = LinkedHashMap<String, String>()
        val mediaEntries = LinkedHashMap<String, ByteArray>()
        var manifestJson: JSONObject? = null
        var thumbBytes: ByteArray? = null

        Importer.eachEntry({ ByteArrayInputStream(zipBytes) }, limits) { name, input ->
            val lower = name.lowercase(Locale.ROOT)
            when {
                Importer.leaf(name) == "manifest.json" && manifestJson == null -> {
                    val txt = Importer.readText(input, Importer.MaxXml)
                    manifestJson = runCatching { JSONObject(txt) }.getOrNull()
                }
                lower == "thumb.png" || lower == "thumbnail.png" || lower.endsWith("/thumb.png") -> {
                    val bytes = input.readAtMost(Importer.MaxThumb + 1)
                    if (bytes.size <= Importer.MaxThumb) thumbBytes = bytes
                }
                lower.endsWith(".xml") || lower.endsWith(".aetherpreset") -> {
                    val txt = Importer.readText(input, limits.sceneText).removePrefix("\uFEFF")
                    if (txt.trimStart().startsWith("<")) {
                        xmlEntries[name] = txt
                    }
                }
                else -> {
                    val bytes = input.readAtMost((32 shl 20) + 1)
                    if (bytes.size <= (32 shl 20)) {
                        mediaEntries[name] = bytes
                    }
                }
            }
        }

        if (xmlEntries.isEmpty()) {
            throw IOException("Preset archive contains no preset XML entries")
        }

        val manifestMediaMap = buildMap {
            val arr = manifestJson?.optJSONArray("media")
            if (arr != null) {
                for (i in 0 until arr.length()) {
                    val obj = arr.optJSONObject(i) ?: continue
                    val uri = obj.optString("uri")
                    val entry = obj.optString("entry")
                    val data = mediaEntries[entry] ?: mediaEntries.entries.firstOrNull { it.key.endsWith("/$entry") }?.value
                    if (uri.isNotBlank() && data != null) put(uri, Importer.leaf(entry).orEmpty() to data)
                }
            }
        }

        val declaredEntry = manifestJson?.optString("preset")?.takeIf { it.isNotBlank() }
            ?: manifestJson?.optString("project")?.takeIf { it.isNotBlank() }
        val manifestTags = manifestJson?.optJSONObject("community")?.optJSONArray("tags")?.let { arr ->
            List(arr.length()) { arr.optString(it) }.filter { it.isNotBlank() }
        }.orEmpty()
        val manifestTitle = manifestJson?.optString("title")?.takeIf { it.isNotBlank() }

        val targetEntries: Map<String, String> = if (declaredEntry != null && declaredEntry in xmlEntries) {
            mapOf(declaredEntry to xmlEntries.getValue(declaredEntry))
        } else {
            xmlEntries
        }

        val imported = ArrayList<ImportedPresetEntry>()
        val errors = ArrayList<String>()
        var skipped = 0

        for ((entryName, xmlText) in targetEntries) {
            val titleHint = manifestTitle?.takeIf { targetEntries.size == 1 } ?: fallbackTitle(entryName) ?: fallbackTitle(sourceName)
            val entryThumb = if (targetEntries.size == 1) thumbBytes else null
            runCatching {
                importXmlText(
                    xml = xmlText,
                    fallbackTitle = titleHint,
                    autoSortEnabled = autoSortEnabled,
                    migration = migration,
                    bundledMedia = manifestMediaMap,
                    thumbnailBytes = entryThumb,
                    nowMs = nowMs,
                    extraTags = manifestTags,
                )
            }.onSuccess { sub ->
                imported += sub.imported
                skipped += sub.skippedCount
                errors += sub.errors
            }.onFailure { err ->
                skipped++
                errors += "${Importer.leaf(entryName) ?: entryName}: ${err.message ?: "Invalid preset"}"
            }
        }

        return PresetImportSummary(imported = imported, skippedCount = skipped, errors = errors)
    }

    private fun importXmlText(
        xml: String,
        fallbackTitle: String?,
        autoSortEnabled: Boolean,
        migration: EffectMigration?,
        bundledMedia: Map<String, Pair<String, ByteArray>>,
        thumbnailBytes: ByteArray?,
        nowMs: Long,
        extraTags: List<String> = emptyList(),
    ): PresetImportSummary {
        val trimmed = xml.trimStart()
        if (!trimmed.startsWith("<")) {
            throw IOException("Unsupported preset file format")
        }
        val own = "am=\"app.absentmotion\"" in trimmed.take(4096)
        val root = XmlNode.parse(xml, if (own) XmlNode.PROJECT_NODES else XmlNode.IMPORT_NODES)

        val sceneNodes: List<XmlNode> = when {
            root.name == "scene" -> listOf(root)
            else -> collectSceneNodes(root)
        }
        if (sceneNodes.isEmpty()) {
            throw IOException("No preset scenes found in XML")
        }

        val imported = ArrayList<ImportedPresetEntry>()
        val errors = ArrayList<String>()
        var skipped = 0

        for ((sceneIdx, rawSceneNode) in sceneNodes.withIndex()) {
            val baseNode = ensureValidSceneDims(rawSceneNode)
            val parsed = Scene(baseNode)
            val migrated = migration?.migrate(parsed)?.scene ?: parsed

            val extractedScenes = extractPresetScenes(
                scene = migrated,
                fallbackName = fallbackTitle ?: "Imported Preset ${sceneIdx + 1}",
            )
            if (extractedScenes.isEmpty()) {
                skipped++
                continue
            }

            for ((itemIdx, candidateScene) in extractedScenes.withIndex()) {
                val classification = if (autoSortEnabled) {
                    PresetAutoClassifier.classify(candidateScene, tags = extraTags)
                } else {
                    PresetClassificationResult(
                        category = PresetCategory.CUSTOM,
                        reason = "Auto-sort disabled",
                        confidence = 1f,
                    )
                }
                val finalCategory = if (autoSortEnabled) classification.category else PresetCategory.CUSTOM
                val autoCat = autoSortEnabled && finalCategory != PresetCategory.CUSTOM
                val note = when {
                    autoCat -> "Auto-added to ${finalCategory.badgeLabel}"
                    else -> "Imported"
                }
                val saved = store.saveWithMetadata(
                    scene = candidateScene,
                    category = finalCategory,
                    autoCategorized = autoCat,
                    autoSortNote = note,
                    imported = true,
                    thumbnailBytes = if (sceneIdx == 0 && itemIdx == 0) thumbnailBytes else null,
                    bundledMedia = bundledMedia,
                    nowMs = nowMs + itemIdx,
                )
                imported += ImportedPresetEntry(saved, classification)
            }
        }

        return PresetImportSummary(imported = imported, skippedCount = skipped, errors = errors)
    }

    private fun extractPresetScenes(scene: Scene, fallbackName: String): List<Scene> {
        val layers = scene.layers
        if (layers.isEmpty()) return emptyList()

        val shouldSplit = scene.node["type"] != "preset" &&
            layers.size > 1 &&
            layers.none { it.node["parent"] != null } &&
            layers.count(::isPresetCandidateLayer) >= 2

        if (!shouldSplit) {
            val titled = if (scene.title.isBlank()) scene.withTitle(fallbackName) else scene
            return listOf(Scene(titled.node.with("type", "preset")))
        }

        return layers.mapIndexedNotNull { idx, layer ->
            if (!isPresetCandidateLayer(layer) && layers.any(::isPresetCandidateLayer)) return@mapIndexedNotNull null
            val name = layer.label.takeIf { it.isNotBlank() } ?: "$fallbackName ${idx + 1}"
            var single = presetScene(scene, layer, name)
            val usedUris = single.node.storedMediaUris()
            if (usedUris.isNotEmpty()) {
                for (media in scene.media) {
                    if (media.uri in usedUris) single = single.withMedia(media)
                }
            }
            single
        }
    }

    private fun isPresetCandidateLayer(layer: Layer): Boolean =
        canSavePreset(layer) || layer.effects.isNotEmpty() || layer.kind == "text"

    private fun collectSceneNodes(node: XmlNode): List<XmlNode> {
        val out = ArrayList<XmlNode>()
        fun walk(n: XmlNode) {
            if (n.name == "scene") {
                out += n
            } else {
                for (child in n.children) walk(child)
            }
        }
        walk(node)
        return out
    }

    private fun ensureValidSceneDims(node: XmlNode): XmlNode {
        var n = node
        if ((n["width"]?.toIntOrNull() ?: 0) <= 0) n = n.with("width", "1080")
        if ((n["height"]?.toIntOrNull() ?: 0) <= 0) n = n.with("height", "1920")
        if ((n["fps"]?.toIntOrNull() ?: 0) <= 0) n = n.with("fps", "30")
        return n
    }

    private fun fallbackTitle(name: String?): String? {
        val leaf = name?.let { Importer.leaf(it) } ?: return null
        return leaf.substringBeforeLast('.').takeIf { it.isNotBlank() }
    }
}
