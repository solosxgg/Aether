package app.absentmotion.library

import app.absentmotion.model.Scene
import app.absentmotion.model.mapMediaUris
import java.io.File

data class WorkspaceImportResult(
    val projectsCopied: Int,
    val presetsCopied: Int,
    val skipped: Int,
)

/**
 * Non-destructive workspace copier from the local guest workspace into a signed-in account's
 * isolated workspace. Rewrites internal media file URIs so copied projects/presets stay self-contained.
 */
object WorkspaceMigrator {
    fun hasGuestContent(baseFilesDir: File): Boolean {
        val guestProjects = File(baseFilesDir, "projects")
        if (guestProjects.listFiles { f -> f.extension == "xml" && safeSegment(f.nameWithoutExtension) }?.isNotEmpty() == true) {
            return true
        }
        val guestPresets = File(baseFilesDir, "presets")
        return guestPresets.listFiles { f -> f.extension == "xml" }?.isNotEmpty() == true
    }

    fun importLocalWorkspaceToAccount(
        baseFilesDir: File,
        targetAccountId: String,
        skipExisting: Boolean = true,
    ): WorkspaceImportResult {
        val targetNamespace = WorkspacePaths.namespaceForAccount(targetAccountId)
        if (WorkspacePaths.isGuestNamespace(targetNamespace)) {
            return WorkspaceImportResult(0, 0, 0)
        }

        val guestRoot = WorkspacePaths.projectRoot(baseFilesDir, LOCAL_GUEST_ACCOUNT_ID)
        val targetRoot = WorkspacePaths.projectRoot(baseFilesDir, targetNamespace).apply { mkdirs() }
        val guestStore = ProjectStore(guestRoot)
        val targetStore = ProjectStore(baseFilesDir, workspaceNamespace = targetNamespace)

        var projectsCopied = 0
        var presetsCopied = 0
        var skipped = 0

        val guestProjectDir = File(guestRoot, "projects")
        val projectFiles = guestProjectDir.listFiles { f -> f.extension == "xml" && safeSegment(f.nameWithoutExtension) }.orEmpty()
        for (sourceXmlFile in projectFiles) {
            val id = sourceXmlFile.nameWithoutExtension
            if (skipExisting && targetStore.exists(id)) {
                skipped++
                continue
            }
            val sourceMediaDir = guestStore.mediaDir(id)
            val targetMediaDir = targetStore.mediaDir(id)
            val oldPrefix = folderUri(sourceMediaDir)
            val newPrefix = folderUri(targetMediaDir)

            runCatching {
                if (sourceMediaDir.isDirectory) {
                    sourceMediaDir.copyRecursively(targetMediaDir, overwrite = true)
                }
                val rawXml = sourceXmlFile.readText()
                val remappedXml = rewriteSceneMediaUris(rawXml, oldPrefix, newPrefix)
                targetStore.save(id, remappedXml)

                val thumb = guestStore.thumbnailFile(id)
                if (thumb.isFile) {
                    thumb.copyTo(targetStore.thumbnailFile(id), overwrite = true)
                }
                val sourceVersionsDir = guestStore.versions.dir(id)
                if (sourceVersionsDir.isDirectory) {
                    val targetVersionsDir = targetStore.versions.dir(id).apply { mkdirs() }
                    sourceVersionsDir.listFiles()?.forEach { versionFile ->
                        if (versionFile.isFile) {
                            val dest = File(targetVersionsDir, versionFile.name)
                            if (versionFile.extension == "xml") {
                                writeAtomically(dest, rewriteSceneMediaUris(versionFile.readText(), oldPrefix, newPrefix), sync = false)
                            } else {
                                versionFile.copyTo(dest, overwrite = true)
                            }
                        }
                    }
                }
                projectsCopied++
            }.onFailure {
                targetStore.mediaDir(id).deleteRecursively()
                targetStore.sceneFile(id).delete()
                targetStore.thumbnailFile(id).delete()
            }
        }

        val guestPresetStore = PresetStore.forRoot(baseFilesDir, LOCAL_GUEST_ACCOUNT_ID)
        val targetPresetStore = PresetStore.forRoot(baseFilesDir, targetNamespace)
        val guestPresetDir = WorkspacePaths.presetDir(baseFilesDir, LOCAL_GUEST_ACCOUNT_ID)
        val targetPresetDir = WorkspacePaths.presetDir(baseFilesDir, targetNamespace).apply { mkdirs() }
        val presetFiles = guestPresetDir.listFiles { f -> f.extension == "xml" && safeSegment(f.nameWithoutExtension) }.orEmpty()
        for (sourcePresetFile in presetFiles) {
            val id = sourcePresetFile.nameWithoutExtension
            val targetPresetFile = File(targetPresetDir, "$id.xml")
            if (skipExisting && targetPresetFile.exists()) {
                skipped++
                continue
            }
            val sourceMediaDir = File(File(guestRoot, "media"), "preset-$id")
            val targetMediaDir = File(File(targetRoot, "media"), "preset-$id")
            val oldPrefix = folderUri(sourceMediaDir)
            val newPrefix = folderUri(targetMediaDir)

            runCatching {
                if (sourceMediaDir.isDirectory) {
                    sourceMediaDir.copyRecursively(targetMediaDir, overwrite = true)
                }
                val remappedPreset = rewritePresetMediaUris(sourcePresetFile.readText(), oldPrefix, newPrefix)
                writeAtomically(targetPresetFile, remappedPreset, sync = false)
                presetsCopied++
            }.onFailure {
                targetMediaDir.deleteRecursively()
                targetPresetFile.delete()
            }
        }
        // Touch target stores to verify readable index/state after copy
        targetStore.list(includeDamaged = true)
        targetPresetStore.list()

        return WorkspaceImportResult(projectsCopied, presetsCopied, skipped)
    }

    private fun rewriteSceneMediaUris(xml: String, oldPrefix: String, newPrefix: String): String {
        val scene = runCatching { Scene.parse(xml) }.getOrNull() ?: return xml
        val remapped = Scene(scene.node.mapMediaUris { uri -> remapUriPrefix(uri, oldPrefix, newPrefix) })
        return remapped.toXml()
    }

    private fun rewritePresetMediaUris(xml: String, oldPrefix: String, newPrefix: String): String {
        val scene = runCatching { Scene.parse(xml) }.getOrNull() ?: return xml
        val remappedMedia = scene.node.mapMediaUris { uri -> remapUriPrefix(uri, oldPrefix, newPrefix) }
        val remappedChildren = remappedMedia.children.map { child ->
            if (child.name == "placeholder") {
                var updated = child
                child["fillVideo"]?.let { updated = updated.with("fillVideo", remapUriPrefix(it, oldPrefix, newPrefix)) }
                child["fillImage"]?.let { updated = updated.with("fillImage", remapUriPrefix(it, oldPrefix, newPrefix)) }
                updated
            } else {
                child
            }
        }
        return Scene(remappedMedia.copy(children = remappedChildren)).toXml()
    }

    private fun remapUriPrefix(uri: String, oldPrefix: String, newPrefix: String): String {
        val normalized = if (uri.startsWith("file:")) {
            runCatching { File(java.net.URI(uri)).toURI().toString() }.getOrDefault(uri)
        } else {
            uri
        }
        return if (normalized.startsWith(oldPrefix)) newPrefix + normalized.substring(oldPrefix.length) else uri
    }

    private fun folderUri(dir: File): String = dir.toURI().toString().trimEnd('/') + "/"
}
