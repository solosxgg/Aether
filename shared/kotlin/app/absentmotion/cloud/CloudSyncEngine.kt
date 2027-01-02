package app.absentmotion.cloud

import app.absentmotion.account.nullableString
import app.absentmotion.library.PresetStore
import app.absentmotion.library.ProjectStore
import app.absentmotion.library.WorkspacePaths
import app.absentmotion.library.safeSegment
import app.absentmotion.library.writeAtomically
import app.absentmotion.model.Scene
import app.absentmotion.model.mapMediaUris
import app.absentmotion.ui.home.CloudSyncSettings
import app.absentmotion.ui.home.RemoteBackupCatalog
import app.absentmotion.ui.home.RemoteBackupProject
import app.absentmotion.ui.home.RemoteProjectStatus
import org.json.JSONObject
import java.io.File
import java.io.IOException
import java.net.URI
import java.security.DigestInputStream
import java.security.MessageDigest

class WifiRequiredException : IOException("Wi-Fi Only is enabled. Connect to an unmetered Wi-Fi network to back up.")

class DriveQuotaExceededException(val driveEmail: String) :
    IOException("Google Drive storage is full for $driveEmail. Switch Default Backup Drive or add another Google Drive.")

class DriveAuthExpiredException(val driveEmail: String) :
    IOException("Google Drive authorization expired for $driveEmail. Please re-link this Drive.")

data class CloudManifestFileEntry(
    val relativePath: String,
    val sha256: String,
    val sizeBytes: Long,
    val modifiedAtMs: Long,
    val driveFileId: String,
    val mimeType: String,
) {
    fun toJson(): JSONObject = JSONObject()
        .put("relativePath", relativePath)
        .put("sha256", sha256)
        .put("sizeBytes", sizeBytes)
        .put("modifiedAtMs", modifiedAtMs)
        .put("driveFileId", driveFileId)
        .put("mimeType", mimeType)

    companion object {
        fun fromJson(obj: JSONObject): CloudManifestFileEntry? {
            val path = obj.nullableString("relativePath") ?: return null
            val sha = obj.nullableString("sha256").orEmpty()
            val fileId = obj.nullableString("driveFileId") ?: return null
            return CloudManifestFileEntry(
                relativePath = path,
                sha256 = sha,
                sizeBytes = obj.optLong("sizeBytes", 0L).coerceAtLeast(0L),
                modifiedAtMs = obj.optLong("modifiedAtMs", 0L).coerceAtLeast(0L),
                driveFileId = fileId,
                mimeType = obj.nullableString("mimeType") ?: "application/octet-stream",
            )
        }
    }
}

data class CloudManifestProjectMeta(
    val id: String,
    val title: String,
    val width: Int = 0,
    val height: Int = 0,
    val fps: Int = 0,
    val durationMs: Int = 0,
    val isElement: Boolean = false,
    val updatedAtMs: Long = 0L,
    val totalSizeBytes: Long = 0L,
) {
    fun toJson(): JSONObject = JSONObject()
        .put("id", id)
        .put("title", title)
        .put("width", width)
        .put("height", height)
        .put("fps", fps)
        .put("durationMs", durationMs)
        .put("isElement", isElement)
        .put("updatedAtMs", updatedAtMs)
        .put("totalSizeBytes", totalSizeBytes)

    companion object {
        fun fromJson(obj: JSONObject): CloudManifestProjectMeta? {
            val id = obj.nullableString("id") ?: return null
            return CloudManifestProjectMeta(
                id = id,
                title = obj.nullableString("title") ?: id,
                width = obj.optInt("width", 0),
                height = obj.optInt("height", 0),
                fps = obj.optInt("fps", 0),
                durationMs = obj.optInt("durationMs", 0),
                isElement = obj.optBoolean("isElement", false),
                updatedAtMs = obj.optLong("updatedAtMs", 0L),
                totalSizeBytes = obj.optLong("totalSizeBytes", 0L),
            )
        }
    }
}

data class CloudSyncManifest(
    val version: Int = CURRENT_VERSION,
    val workspaceNamespace: String,
    val updatedAtMs: Long,
    val projects: Map<String, CloudManifestProjectMeta> = emptyMap(),
    val files: Map<String, CloudManifestFileEntry> = emptyMap(),
) {
    fun toJson(): JSONObject {
        val projectsObj = JSONObject()
        projects.values.forEach { projectsObj.put(it.id, it.toJson()) }
        val filesObj = JSONObject()
        files.values.forEach { filesObj.put(it.relativePath, it.toJson()) }
        return JSONObject()
            .put("version", version)
            .put("workspaceNamespace", workspaceNamespace)
            .put("updatedAtMs", updatedAtMs)
            .put("projects", projectsObj)
            .put("files", filesObj)
    }

    companion object {
        const val CURRENT_VERSION = 1
        const val MANIFEST_FILE_NAME = "sync_manifest.json"
        const val PROFILE_FILE_NAME = "profile.json"

        fun fromJson(obj: JSONObject): CloudSyncManifest {
            val projectsMap = LinkedHashMap<String, CloudManifestProjectMeta>()
            val projectsObj = obj.optJSONObject("projects")
            if (projectsObj != null) {
                for (key in projectsObj.keys()) {
                    val meta = projectsObj.optJSONObject(key)?.let(CloudManifestProjectMeta::fromJson) ?: continue
                    projectsMap[meta.id] = meta
                }
            }
            val filesMap = LinkedHashMap<String, CloudManifestFileEntry>()
            val filesObj = obj.optJSONObject("files")
            if (filesObj != null) {
                for (key in filesObj.keys()) {
                    val entry = filesObj.optJSONObject(key)?.let(CloudManifestFileEntry::fromJson) ?: continue
                    filesMap[entry.relativePath] = entry
                }
            }
            return CloudSyncManifest(
                version = obj.optInt("version", CURRENT_VERSION),
                workspaceNamespace = obj.nullableString("workspaceNamespace") ?: "local_guest",
                updatedAtMs = obj.optLong("updatedAtMs", 0L),
                projects = projectsMap,
                files = filesMap,
            )
        }
    }
}

data class CloudSyncProgress(
    val currentFileIndex: Int,
    val totalFiles: Int,
    val progressFraction: Float,
    val currentItemLabel: String?,
)

data class CloudBackupResult(
    val uploadedCount: Int,
    val skippedCount: Int,
    val totalFiles: Int,
    val rootFolderId: String,
    val storageUsedBytes: Long,
    val storageLimitBytes: Long,
    val syncedAtMs: Long,
    val updatedDrive: LinkedDriveAccount,
)

data class CloudRestoreResult(
    val projectsRestored: Int,
    val presetsRestored: Int,
    val fontsRestored: Int,
    val updatedDrive: LinkedDriveAccount,
)

internal data class LocalBackupCandidate(
    val relativePath: String,
    val file: File,
    val mimeType: String,
    val projectId: String? = null,
    val presetId: String? = null,
    val isFont: Boolean = false,
)

/**
 * Pure SHA-256 diffing backup and restore engine for Google Drive `Aether/` folders.
 */
class CloudSyncEngine(
    private val baseFilesDir: File,
    private val driveClient: DriveRemoteClient,
    private val refreshDriveToken: (LinkedDriveAccount) -> LinkedDriveAccount?,
    private val isUnmeteredNetwork: () -> Boolean,
    private val nowMs: () -> Long = System::currentTimeMillis,
) {
    fun backupWorkspace(
        drive: LinkedDriveAccount,
        workspaceNamespace: String,
        settings: CloudSyncSettings,
        accountDisplayName: String? = null,
        onProgress: (CloudSyncProgress) -> Unit = {},
    ): CloudBackupResult {
        if (settings.wifiOnly && !isUnmeteredNetwork()) {
            throw WifiRequiredException()
        }

        var activeDrive = ensureFreshDriveToken(drive)
        val (hierarchy, driveAfterHierarchy) = executeWithRefresh(activeDrive) { token ->
            driveClient.ensureAetherFolderHierarchy(token, activeDrive.rootFolderId)
        }
        activeDrive = driveAfterHierarchy.copy(rootFolderId = hierarchy.rootId)

        val (quota, driveAfterQuota) = executeWithRefresh(activeDrive) { token ->
            driveClient.getStorageQuota(token)
        }
        activeDrive = driveAfterQuota.copy(
            storageUsedBytes = quota.usedBytes,
            storageLimitBytes = quota.limitBytes,
        )

        val (rootFiles, driveAfterRootList) = executeWithRefresh(activeDrive) { token ->
            driveClient.listFolderFiles(token, hierarchy.rootId)
        }
        activeDrive = driveAfterRootList

        val manifestDriveFile = rootFiles.firstOrNull { it.name == CloudSyncManifest.MANIFEST_FILE_NAME && !it.isFolder }
        val profileDriveFile = rootFiles.firstOrNull { it.name == CloudSyncManifest.PROFILE_FILE_NAME && !it.isFolder }
        val remoteManifest = manifestDriveFile?.let { file ->
            val (loaded, d) = downloadManifest(activeDrive, file.id)
            activeDrive = d
            loaded
        }

        val normalizedNs = WorkspacePaths.normalizeNamespace(workspaceNamespace)
        val scan = scanWorkspaceCandidates(normalizedNs, settings.includeHeavyMedia)
        val remoteFiles = remoteManifest?.files.orEmpty()

        val hashedLocals = scan.candidates.map { candidate ->
            val sha = sha256File(candidate.file)
            Triple(candidate, sha, candidate.file.length())
        }

        val toUpload = ArrayList<Triple<LocalBackupCandidate, String, Long>>()
        val nextManifestFiles = LinkedHashMap<String, CloudManifestFileEntry>()
        var skipped = 0

        for ((candidate, sha, size) in hashedLocals) {
            val existing = remoteFiles[candidate.relativePath]
            if (existing != null && existing.sha256 == sha && existing.driveFileId.isNotBlank()) {
                nextManifestFiles[candidate.relativePath] = existing
                skipped++
            } else {
                toUpload += Triple(candidate, sha, size)
            }
        }

        // Preserve any manifest entries for heavy media that were previously uploaded when includeHeavyMedia was enabled
        if (!settings.includeHeavyMedia) {
            val presentPaths = hashedLocals.mapTo(HashSet()) { it.first.relativePath }
            for ((path, entry) in remoteFiles) {
                if (path !in presentPaths && path !in nextManifestFiles && isMediaPath(path)) {
                    nextManifestFiles[path] = entry
                }
            }
        }

        val folderCache = HashMap<String, String>()
        val totalUploadBytes = toUpload.sumOf { it.third }.coerceAtLeast(1L)
        var uploadedBytesDone = 0L
        var uploadedCount = 0

        onProgress(CloudSyncProgress(0, toUpload.size, 0f, null))

        for ((index, item) in toUpload.withIndex()) {
            val (candidate, sha, size) = item
            val existingId = remoteFiles[candidate.relativePath]?.driveFileId
            onProgress(
                CloudSyncProgress(
                    currentFileIndex = index + 1,
                    totalFiles = toUpload.size,
                    progressFraction = (uploadedBytesDone.toFloat() / totalUploadBytes).coerceIn(0f, 0.99f),
                    currentItemLabel = candidate.file.name,
                ),
            )
            try {
                val (parentId, dFolder) = resolveRemoteParentFolder(activeDrive, hierarchy, candidate.relativePath, folderCache)
                activeDrive = dFolder
                val (uploadedEntry, dUpload) = uploadCandidateWithNotFoundFallback(
                    drive = activeDrive,
                    parentFolderId = parentId,
                    existingFileId = existingId,
                    candidate = candidate,
                ) { done, _ ->
                    val frac = ((uploadedBytesDone + done).toFloat() / totalUploadBytes).coerceIn(0f, 0.99f)
                    onProgress(CloudSyncProgress(index + 1, toUpload.size, frac, candidate.file.name))
                }
                activeDrive = dUpload
                nextManifestFiles[candidate.relativePath] = CloudManifestFileEntry(
                    relativePath = candidate.relativePath,
                    sha256 = sha,
                    sizeBytes = size,
                    modifiedAtMs = candidate.file.lastModified(),
                    driveFileId = uploadedEntry.id,
                    mimeType = candidate.mimeType,
                )
                uploadedBytesDone += size
                uploadedCount++
            } catch (e: DriveException) {
                if (e.isQuotaExceeded) {
                    if (uploadedCount > 0) {
                        runCatching {
                            val partialManifest = CloudSyncManifest(
                                workspaceNamespace = normalizedNs,
                                updatedAtMs = nowMs(),
                                projects = scan.projectMetas,
                                files = nextManifestFiles,
                            )
                            uploadJsonFile(
                                activeDrive,
                                hierarchy.rootId,
                                manifestDriveFile?.id,
                                CloudSyncManifest.MANIFEST_FILE_NAME,
                                partialManifest.toJson().toString(),
                            )
                        }
                    }
                    throw DriveQuotaExceededException(activeDrive.email)
                }
                throw e
            }
        }

        val syncTimestamp = nowMs()
        val updatedManifest = CloudSyncManifest(
            workspaceNamespace = normalizedNs,
            updatedAtMs = syncTimestamp,
            projects = scan.projectMetas,
            files = nextManifestFiles,
        )
        val (_, dManifest) = uploadJsonFile(
            drive = activeDrive,
            parentFolderId = hierarchy.rootId,
            existingFileId = manifestDriveFile?.id,
            name = CloudSyncManifest.MANIFEST_FILE_NAME,
            json = updatedManifest.toJson().toString(),
        )
        activeDrive = dManifest

        val profileJson = JSONObject()
            .put("workspaceNamespace", normalizedNs)
            .put("accountDisplayName", accountDisplayName ?: activeDrive.displayName)
            .put("driveEmail", activeDrive.email)
            .put("autoBackupEnabled", settings.autoBackupEnabled)
            .put("wifiOnly", settings.wifiOnly)
            .put("includeHeavyMedia", settings.includeHeavyMedia)
            .put("updatedAtMs", syncTimestamp)
        val (_, dProfile) = uploadJsonFile(
            drive = activeDrive,
            parentFolderId = hierarchy.rootId,
            existingFileId = profileDriveFile?.id,
            name = CloudSyncManifest.PROFILE_FILE_NAME,
            json = profileJson.toString(),
        )
        activeDrive = dProfile

        val (finalQuota, dFinalQuota) = runCatching {
            executeWithRefresh(activeDrive) { token -> driveClient.getStorageQuota(token) }
        }.getOrElse { quota to activeDrive }
        activeDrive = dFinalQuota.copy(
            storageUsedBytes = finalQuota.usedBytes,
            storageLimitBytes = finalQuota.limitBytes,
            lastSyncedAtMs = syncTimestamp,
        )

        onProgress(CloudSyncProgress(toUpload.size, toUpload.size, 1f, null))

        return CloudBackupResult(
            uploadedCount = uploadedCount,
            skippedCount = skipped,
            totalFiles = hashedLocals.size,
            rootFolderId = hierarchy.rootId,
            storageUsedBytes = finalQuota.usedBytes,
            storageLimitBytes = finalQuota.limitBytes,
            syncedAtMs = syncTimestamp,
            updatedDrive = activeDrive,
        )
    }

    fun scanRemoteBackups(
        drive: LinkedDriveAccount,
        workspaceNamespace: String,
    ): Pair<RemoteBackupCatalog, LinkedDriveAccount> {
        var activeDrive = ensureFreshDriveToken(drive)
        val (hierarchy, dHierarchy) = executeWithRefresh(activeDrive) { token ->
            driveClient.ensureAetherFolderHierarchy(token, activeDrive.rootFolderId)
        }
        activeDrive = dHierarchy.copy(rootFolderId = hierarchy.rootId)

        val (rootFiles, dRoot) = executeWithRefresh(activeDrive) { token ->
            driveClient.listFolderFiles(token, hierarchy.rootId)
        }
        activeDrive = dRoot

        val manifestFile = rootFiles.firstOrNull { it.name == CloudSyncManifest.MANIFEST_FILE_NAME && !it.isFolder }
        val manifest = manifestFile?.let { file ->
            val (loaded, d) = downloadManifest(activeDrive, file.id)
            activeDrive = d
            loaded
        }

        val normalizedNs = WorkspacePaths.normalizeNamespace(workspaceNamespace)
        val localStore = ProjectStore(baseFilesDir, workspaceNamespace = normalizedNs)
        val localProjectsById = localStore.list(includeDamaged = true).associateBy { it.id }

        val catalog: RemoteBackupCatalog = if (manifest != null) {
            buildCatalogFromManifest(activeDrive, manifest, localProjectsById)
        } else {
            val (built, dScan) = buildCatalogFromFolders(activeDrive, hierarchy, localProjectsById)
            activeDrive = dScan
            built
        }
        return catalog to activeDrive
    }

    fun restoreFromDrive(
        drive: LinkedDriveAccount,
        workspaceNamespace: String,
        projectIds: Set<String>? = null,
        includePresetsAndFonts: Boolean = (projectIds == null),
        onProgress: (CloudSyncProgress) -> Unit = {},
    ): CloudRestoreResult {
        var activeDrive = ensureFreshDriveToken(drive)
        val (hierarchy, dHierarchy) = executeWithRefresh(activeDrive) { token ->
            driveClient.ensureAetherFolderHierarchy(token, activeDrive.rootFolderId)
        }
        activeDrive = dHierarchy.copy(rootFolderId = hierarchy.rootId)

        val (rootFiles, dRoot) = executeWithRefresh(activeDrive) { token ->
            driveClient.listFolderFiles(token, hierarchy.rootId)
        }
        activeDrive = dRoot

        val manifestFile = rootFiles.firstOrNull { it.name == CloudSyncManifest.MANIFEST_FILE_NAME && !it.isFolder }
        val manifest = manifestFile?.let { file ->
            val (loaded, d) = downloadManifest(activeDrive, file.id)
            activeDrive = d
            loaded
        }

        val entries: List<CloudManifestFileEntry> = if (manifest != null) {
            manifest.files.values.toList()
        } else {
            val (listed, dListed) = listRemoteEntriesFallback(activeDrive, hierarchy)
            activeDrive = dListed
            listed
        }

        val normalizedNs = WorkspacePaths.normalizeNamespace(workspaceNamespace)
        val workspaceRoot = WorkspacePaths.projectRoot(baseFilesDir, normalizedNs).apply { mkdirs() }
        val projectStore = ProjectStore(baseFilesDir, workspaceNamespace = normalizedNs)

        val projectEntries = entries.filter { it.relativePath.startsWith("projects/") }
            .groupBy { projectIdFromPath(it.relativePath) }
            .filterKeys { id -> id != null && safeSegment(id) && (projectIds == null || id in projectIds) }

        val presetEntries = if (includePresetsAndFonts) {
            entries.filter { it.relativePath.startsWith("presets/") }
        } else {
            emptyList()
        }
        val fontEntries = if (includePresetsAndFonts) {
            entries.filter { it.relativePath.startsWith("fonts/") }
        } else {
            emptyList()
        }

        val totalFiles = projectEntries.values.sumOf { it.size } + presetEntries.size + fontEntries.size
        var completedFiles = 0
        onProgress(CloudSyncProgress(0, totalFiles, 0f, null))

        var projectsRestored = 0
        for ((maybeId, filesForProject) in projectEntries) {
            val projectId = maybeId ?: continue
            val targetMediaDir = projectStore.mediaDir(projectId)
            val restoredMediaRelPaths = HashSet<String>()

            // 1. Download media files first so remapping can verify restored files on disk
            for (entry in filesForProject) {
                val subPath = entry.relativePath.removePrefix("projects/$projectId/")
                if (subPath.startsWith("media/")) {
                    val relMedia = subPath.removePrefix("media/")
                    val targetFile = safeRelativeTarget(targetMediaDir, relMedia) ?: continue
                    val (_, d) = executeWithRefresh(activeDrive) { token ->
                        driveClient.downloadFile(token, entry.driveFileId, targetFile)
                    }
                    activeDrive = d
                    restoredMediaRelPaths += relMedia
                    completedFiles++
                    onProgress(CloudSyncProgress(completedFiles, totalFiles, fraction(completedFiles, totalFiles), targetFile.name))
                }
            }

            // 2. Download thumbnail if present
            val thumbEntry = filesForProject.firstOrNull { it.relativePath == "projects/$projectId/$projectId.png" }
            if (thumbEntry != null) {
                val thumbTarget = projectStore.thumbnailFile(projectId)
                val (_, d) = executeWithRefresh(activeDrive) { token ->
                    driveClient.downloadFile(token, thumbEntry.driveFileId, thumbTarget)
                }
                activeDrive = d
                completedFiles++
                onProgress(CloudSyncProgress(completedFiles, totalFiles, fraction(completedFiles, totalFiles), thumbTarget.name))
            }

            // 3. Download project XML to staging temp file, remap local file:// paths, and save
            val xmlEntry = filesForProject.firstOrNull { it.relativePath == "projects/$projectId/$projectId.xml" }
            if (xmlEntry != null) {
                val tempXml = File.createTempFile("restore-proj-$projectId-", ".xml", workspaceRoot)
                try {
                    val (_, d) = executeWithRefresh(activeDrive) { token ->
                        driveClient.downloadFile(token, xmlEntry.driveFileId, tempXml)
                    }
                    activeDrive = d
                    val rawXml = tempXml.readText(Charsets.UTF_8)
                    val remappedXml = remapRestoredProjectXml(rawXml, projectId, targetMediaDir, restoredMediaRelPaths)
                    projectStore.save(projectId, remappedXml)
                    if (xmlEntry.modifiedAtMs > 0L) {
                        runCatching { projectStore.sceneFile(projectId).setLastModified(xmlEntry.modifiedAtMs) }
                    }
                    projectsRestored++
                } finally {
                    tempXml.delete()
                }
                completedFiles++
                onProgress(CloudSyncProgress(completedFiles, totalFiles, fraction(completedFiles, totalFiles), "$projectId.xml"))
            }
        }

        // 4. Restore preset media & preset XMLs
        var presetsRestored = 0
        if (presetEntries.isNotEmpty()) {
            val presetDir = WorkspacePaths.presetDir(baseFilesDir, normalizedNs).apply { mkdirs() }
            val mediaRoot = File(workspaceRoot, "media")

            for (entry in presetEntries.filter { it.relativePath.startsWith("presets/media/") }) {
                val rel = entry.relativePath.removePrefix("presets/media/")
                val targetFile = safeRelativeTarget(mediaRoot, rel) ?: continue
                val (_, d) = executeWithRefresh(activeDrive) { token ->
                    driveClient.downloadFile(token, entry.driveFileId, targetFile)
                }
                activeDrive = d
                completedFiles++
                onProgress(CloudSyncProgress(completedFiles, totalFiles, fraction(completedFiles, totalFiles), targetFile.name))
            }

            for (entry in presetEntries.filter { it.relativePath.startsWith("presets/thumbs/") }) {
                val rel = entry.relativePath.removePrefix("presets/thumbs/")
                val targetFile = safeRelativeTarget(File(presetDir, "thumbs"), rel) ?: continue
                val (_, d) = executeWithRefresh(activeDrive) { token ->
                    driveClient.downloadFile(token, entry.driveFileId, targetFile)
                }
                activeDrive = d
                completedFiles++
                onProgress(CloudSyncProgress(completedFiles, totalFiles, fraction(completedFiles, totalFiles), targetFile.name))
            }

            for (entry in presetEntries.filter { it.relativePath.endsWith(".xml") && it.relativePath.count { ch -> ch == '/' } == 1 }) {
                val presetFileName = entry.relativePath.removePrefix("presets/")
                val presetId = presetFileName.removeSuffix(".xml")
                if (!safeSegment(presetId)) continue
                val tempPreset = File.createTempFile("restore-preset-$presetId-", ".xml", workspaceRoot)
                try {
                    val (_, d) = executeWithRefresh(activeDrive) { token ->
                        driveClient.downloadFile(token, entry.driveFileId, tempPreset)
                    }
                    activeDrive = d
                    val targetMediaDir = File(mediaRoot, "preset-$presetId")
                    val remapped = remapRestoredPresetXml(tempPreset.readText(Charsets.UTF_8), presetId, targetMediaDir)
                    val targetFile = File(presetDir, "$presetId.xml")
                    writeAtomically(targetFile, remapped, sync = true)
                    if (entry.modifiedAtMs > 0L) {
                        runCatching { targetFile.setLastModified(entry.modifiedAtMs) }
                    }
                    presetsRestored++
                } finally {
                    tempPreset.delete()
                }
                completedFiles++
                onProgress(CloudSyncProgress(completedFiles, totalFiles, fraction(completedFiles, totalFiles), presetFileName))
            }
        }

        // 5. Restore custom fonts into `fonts/imported/`
        var fontsRestored = 0
        if (fontEntries.isNotEmpty()) {
            val importedFontsDir = File(baseFilesDir, "fonts/imported").apply { mkdirs() }
            for (entry in fontEntries) {
                val relName = entry.relativePath.removePrefix("fonts/")
                if (!safeSegment(relName)) continue
                val targetFont = File(importedFontsDir, relName)
                val (_, d) = executeWithRefresh(activeDrive) { token ->
                    driveClient.downloadFile(token, entry.driveFileId, targetFont)
                }
                activeDrive = d
                fontsRestored++
                completedFiles++
                onProgress(CloudSyncProgress(completedFiles, totalFiles, fraction(completedFiles, totalFiles), relName))
            }
        }

        projectStore.invalidateCaches()
        // Touch PresetStore list to verify readable state
        PresetStore.forRoot(baseFilesDir, normalizedNs).list()

        onProgress(CloudSyncProgress(totalFiles, totalFiles, 1f, null))

        return CloudRestoreResult(
            projectsRestored = projectsRestored,
            presetsRestored = presetsRestored,
            fontsRestored = fontsRestored,
            updatedDrive = activeDrive,
        )
    }

    private fun buildCatalogFromManifest(
        drive: LinkedDriveAccount,
        manifest: CloudSyncManifest,
        localProjectsById: Map<String, app.absentmotion.library.ProjectInfo>,
    ): RemoteBackupCatalog {
        val groupedByProject = manifest.files.values
            .filter { it.relativePath.startsWith("projects/") }
            .groupBy { projectIdFromPath(it.relativePath) }

        val projects = ArrayList<RemoteBackupProject>()
        val seenIds = HashSet<String>()

        for ((id, meta) in manifest.projects) {
            if (!safeSegment(id)) continue
            seenIds += id
            val files = groupedByProject[id].orEmpty()
            val updatedAt = maxOf(meta.updatedAtMs, files.maxOfOrNull { it.modifiedAtMs } ?: 0L)
            val size = if (files.isNotEmpty()) files.sumOf { it.sizeBytes } else meta.totalSizeBytes
            projects += RemoteBackupProject(
                id = id,
                title = meta.title.ifBlank { id },
                updatedAtMs = updatedAt,
                sizeBytes = size,
                status = resolveRemoteStatus(localProjectsById[id]?.modified, updatedAt),
                fileCount = files.size.coerceAtLeast(1),
            )
        }

        for ((maybeId, files) in groupedByProject) {
            val id = maybeId ?: continue
            if (id in seenIds || !safeSegment(id)) continue
            val updatedAt = files.maxOfOrNull { it.modifiedAtMs } ?: 0L
            projects += RemoteBackupProject(
                id = id,
                title = id,
                updatedAtMs = updatedAt,
                sizeBytes = files.sumOf { it.sizeBytes },
                status = resolveRemoteStatus(localProjectsById[id]?.modified, updatedAt),
                fileCount = files.size,
            )
        }

        val presetsCount = manifest.files.keys.count { it.startsWith("presets/") && it.endsWith(".xml") && it.count { c -> c == '/' } == 1 }
        val fontsCount = manifest.files.keys.count { it.startsWith("fonts/") }
        val totalSize = manifest.files.values.sumOf { it.sizeBytes }

        return RemoteBackupCatalog(
            driveId = drive.driveId,
            driveEmail = drive.email,
            scannedAtMs = nowMs(),
            projects = projects.sortedByDescending { it.updatedAtMs },
            presetsCount = presetsCount,
            fontsCount = fontsCount,
            totalSizeBytes = totalSize,
        )
    }

    private fun buildCatalogFromFolders(
        drive: LinkedDriveAccount,
        hierarchy: DriveHierarchy,
        localProjectsById: Map<String, app.absentmotion.library.ProjectInfo>,
    ): Pair<RemoteBackupCatalog, LinkedDriveAccount> {
        var activeDrive = drive
        val (projectFolders, d1) = executeWithRefresh(activeDrive) { token ->
            driveClient.listFolderFiles(token, hierarchy.projectsId)
        }
        activeDrive = d1

        val projects = ArrayList<RemoteBackupProject>()
        var totalSize = 0L

        for (folder in projectFolders.filter { it.isFolder && safeSegment(it.name) }) {
            val (files, dProj) = executeWithRefresh(activeDrive) { token ->
                driveClient.listFolderFiles(token, folder.id)
            }
            activeDrive = dProj
            val projSize = files.filterNot { it.isFolder }.sumOf { it.sizeBytes }
            val updatedAt = files.maxOfOrNull { it.modifiedTimeMs } ?: folder.modifiedTimeMs
            totalSize += projSize
            projects += RemoteBackupProject(
                id = folder.name,
                title = folder.name,
                updatedAtMs = updatedAt,
                sizeBytes = projSize,
                status = resolveRemoteStatus(localProjectsById[folder.name]?.modified, updatedAt),
                fileCount = files.count { !it.isFolder },
            )
        }

        val (presetFiles, d2) = executeWithRefresh(activeDrive) { token ->
            driveClient.listFolderFiles(token, hierarchy.presetsId)
        }
        activeDrive = d2
        val presets = presetFiles.filter { !it.isFolder && it.name.endsWith(".xml") }
        totalSize += presets.sumOf { it.sizeBytes }

        val (fontFiles, d3) = executeWithRefresh(activeDrive) { token ->
            driveClient.listFolderFiles(token, hierarchy.fontsId)
        }
        activeDrive = d3
        val fonts = fontFiles.filter { !it.isFolder }
        totalSize += fonts.sumOf { it.sizeBytes }

        return RemoteBackupCatalog(
            driveId = activeDrive.driveId,
            driveEmail = activeDrive.email,
            scannedAtMs = nowMs(),
            projects = projects.sortedByDescending { it.updatedAtMs },
            presetsCount = presets.size,
            fontsCount = fonts.size,
            totalSizeBytes = totalSize,
        ) to activeDrive
    }

    private fun listRemoteEntriesFallback(
        drive: LinkedDriveAccount,
        hierarchy: DriveHierarchy,
    ): Pair<List<CloudManifestFileEntry>, LinkedDriveAccount> {
        var activeDrive = drive
        val out = ArrayList<CloudManifestFileEntry>()

        fun walkFolder(folderId: String, prefix: String) {
            val (items, d) = executeWithRefresh(activeDrive) { token ->
                driveClient.listFolderFiles(token, folderId)
            }
            activeDrive = d
            for (item in items) {
                if (item.isFolder) {
                    if (safeSegment(item.name)) {
                        walkFolder(item.id, "$prefix${item.name}/")
                    }
                } else {
                    out += CloudManifestFileEntry(
                        relativePath = "$prefix${item.name}",
                        sha256 = "",
                        sizeBytes = item.sizeBytes,
                        modifiedAtMs = item.modifiedTimeMs,
                        driveFileId = item.id,
                        mimeType = item.mimeType,
                    )
                }
            }
        }

        walkFolder(hierarchy.projectsId, "projects/")
        walkFolder(hierarchy.presetsId, "presets/")
        walkFolder(hierarchy.fontsId, "fonts/")
        return out to activeDrive
    }

    private fun resolveRemoteStatus(localModifiedMs: Long?, remoteUpdatedMs: Long): RemoteProjectStatus = when {
        localModifiedMs == null -> RemoteProjectStatus.CloudOnly
        remoteUpdatedMs > localModifiedMs + 1_000L -> RemoteProjectStatus.NewerOnCloud
        else -> RemoteProjectStatus.UpToDate
    }

    private data class WorkspaceScan(
        val candidates: List<LocalBackupCandidate>,
        val projectMetas: Map<String, CloudManifestProjectMeta>,
    )

    private fun scanWorkspaceCandidates(
        workspaceNamespace: String,
        includeHeavyMedia: Boolean,
    ): WorkspaceScan {
        val workspaceRoot = WorkspacePaths.projectRoot(baseFilesDir, workspaceNamespace)
        val projectStore = ProjectStore(baseFilesDir, workspaceNamespace = workspaceNamespace)
        val candidates = ArrayList<LocalBackupCandidate>()
        val metas = LinkedHashMap<String, CloudManifestProjectMeta>()

        val infosById = runCatching { projectStore.list(includeDamaged = true).associateBy { it.id } }.getOrDefault(emptyMap())
        val projectsDir = File(workspaceRoot, "projects")
        val xmlFiles = projectsDir.listFiles { f -> f.isFile && f.extension == "xml" && safeSegment(f.nameWithoutExtension) }.orEmpty()

        for (xmlFile in xmlFiles) {
            val id = xmlFile.nameWithoutExtension
            var projectBytes = xmlFile.length()
            candidates += LocalBackupCandidate(
                relativePath = "projects/$id/$id.xml",
                file = xmlFile,
                mimeType = "application/xml",
                projectId = id,
            )
            val thumb = File(projectsDir, "$id.png")
            if (thumb.isFile) {
                projectBytes += thumb.length()
                candidates += LocalBackupCandidate(
                    relativePath = "projects/$id/$id.png",
                    file = thumb,
                    mimeType = "image/png",
                    projectId = id,
                )
            }
            val mediaDir = projectStore.mediaDir(id)
            if (mediaDir.isDirectory) {
                mediaDir.walkTopDown().filter { it.isFile && !isTempFile(it) }.forEach { mediaFile ->
                    if (!includeHeavyMedia && isHeavyMediaFile(mediaFile)) return@forEach
                    val rel = mediaFile.relativeTo(mediaDir).invariantSeparatorsPath
                    projectBytes += mediaFile.length()
                    candidates += LocalBackupCandidate(
                        relativePath = "projects/$id/media/$rel",
                        file = mediaFile,
                        mimeType = guessMimeType(mediaFile),
                        projectId = id,
                    )
                }
            }
            val info = infosById[id]
            metas[id] = CloudManifestProjectMeta(
                id = id,
                title = info?.title ?: id,
                width = info?.width ?: 0,
                height = info?.height ?: 0,
                fps = info?.fps ?: 0,
                durationMs = info?.durationMs ?: 0,
                isElement = info?.isElement ?: false,
                updatedAtMs = xmlFile.lastModified(),
                totalSizeBytes = projectBytes,
            )
        }

        // Saved Presets + optional preset media
        val presetDir = WorkspacePaths.presetDir(baseFilesDir, workspaceNamespace)
        val presetFiles = presetDir.listFiles { f -> f.isFile && f.extension == "xml" && safeSegment(f.nameWithoutExtension) }.orEmpty()
        for (presetFile in presetFiles) {
            val presetId = presetFile.nameWithoutExtension
            candidates += LocalBackupCandidate(
                relativePath = "presets/$presetId.xml",
                file = presetFile,
                mimeType = "application/xml",
                presetId = presetId,
            )
            val thumbFile = File(File(presetDir, "thumbs"), "$presetId.png")
            if (thumbFile.isFile) {
                candidates += LocalBackupCandidate(
                    relativePath = "presets/thumbs/$presetId.png",
                    file = thumbFile,
                    mimeType = "image/png",
                    presetId = presetId,
                )
            }
            val presetMediaDir = File(File(workspaceRoot, "media"), "preset-$presetId")
            if (presetMediaDir.isDirectory) {
                presetMediaDir.walkTopDown().filter { it.isFile && !isTempFile(it) }.forEach { mediaFile ->
                    if (!includeHeavyMedia && isHeavyMediaFile(mediaFile)) return@forEach
                    val rel = mediaFile.relativeTo(presetMediaDir).invariantSeparatorsPath
                    candidates += LocalBackupCandidate(
                        relativePath = "presets/media/preset-$presetId/$rel",
                        file = mediaFile,
                        mimeType = guessMimeType(mediaFile),
                        presetId = presetId,
                    )
                }
            }
        }

        // Custom Fonts (`fonts/imported` + workspace-local `fonts` if distinct)
        val seenFontNames = HashSet<String>()
        val fontDirs = buildList {
            val workspaceFonts = File(workspaceRoot, "fonts")
            if (workspaceRoot != baseFilesDir && workspaceFonts.isDirectory) add(workspaceFonts)
            val importedFonts = File(baseFilesDir, "fonts/imported")
            if (importedFonts.isDirectory) add(importedFonts)
        }
        for (fontDir in fontDirs) {
            fontDir.listFiles { f -> f.isFile && !isTempFile(f) && safeSegment(f.name) && f.extension.lowercase() in FONT_EXTENSIONS }.orEmpty()
                .forEach { fontFile ->
                    if (seenFontNames.add(fontFile.name)) {
                        candidates += LocalBackupCandidate(
                            relativePath = "fonts/${fontFile.name}",
                            file = fontFile,
                            mimeType = guessMimeType(fontFile),
                            isFont = true,
                        )
                    }
                }
        }

        return WorkspaceScan(candidates = candidates, projectMetas = metas)
    }

    private fun resolveRemoteParentFolder(
        drive: LinkedDriveAccount,
        hierarchy: DriveHierarchy,
        relativePath: String,
        cache: MutableMap<String, String>,
    ): Pair<String, LinkedDriveAccount> {
        var activeDrive = drive
        val parts = relativePath.split('/').dropLast(1)
        if (parts.isEmpty()) return hierarchy.rootId to activeDrive

        val (startId, remaining) = when (parts[0]) {
            "projects" -> hierarchy.projectsId to parts.drop(1)
            "presets" -> hierarchy.presetsId to parts.drop(1)
            "fonts" -> hierarchy.fontsId to parts.drop(1)
            else -> hierarchy.rootId to parts
        }

        var currentId = startId
        var currentKey = parts[0]
        for (segment in remaining) {
            currentKey = "$currentKey/$segment"
            val cached = cache[currentKey]
            if (cached != null) {
                currentId = cached
            } else {
                val (createdId, d) = executeWithRefresh(activeDrive) { token ->
                    driveClient.ensureFolder(token, currentId, segment)
                }
                activeDrive = d
                cache[currentKey] = createdId
                currentId = createdId
            }
        }
        return currentId to activeDrive
    }

    private fun uploadCandidateWithNotFoundFallback(
        drive: LinkedDriveAccount,
        parentFolderId: String,
        existingFileId: String?,
        candidate: LocalBackupCandidate,
        progressCallback: (Long, Long) -> Unit,
    ): Pair<DriveFileEntry, LinkedDriveAccount> {
        return try {
            executeWithRefresh(drive) { token ->
                driveClient.uploadFile(
                    accessToken = token,
                    parentFolderId = parentFolderId,
                    existingFileId = existingFileId,
                    name = candidate.file.name,
                    mimeType = candidate.mimeType,
                    contentLength = candidate.file.length(),
                    openStream = { candidate.file.inputStream() },
                    progressCallback = progressCallback,
                )
            }
        } catch (e: DriveException) {
            if (existingFileId != null && e.isNotFound) {
                executeWithRefresh(drive) { token ->
                    driveClient.uploadFile(
                        accessToken = token,
                        parentFolderId = parentFolderId,
                        existingFileId = null,
                        name = candidate.file.name,
                        mimeType = candidate.mimeType,
                        contentLength = candidate.file.length(),
                        openStream = { candidate.file.inputStream() },
                        progressCallback = progressCallback,
                    )
                }
            } else {
                throw e
            }
        }
    }

    private fun uploadJsonFile(
        drive: LinkedDriveAccount,
        parentFolderId: String,
        existingFileId: String?,
        name: String,
        json: String,
    ): Pair<DriveFileEntry, LinkedDriveAccount> {
        val bytes = json.toByteArray(Charsets.UTF_8)
        return try {
            executeWithRefresh(drive) { token ->
                driveClient.uploadFile(
                    accessToken = token,
                    parentFolderId = parentFolderId,
                    existingFileId = existingFileId,
                    name = name,
                    mimeType = "application/json",
                    contentLength = bytes.size.toLong(),
                    openStream = { bytes.inputStream() },
                )
            }
        } catch (e: DriveException) {
            if (existingFileId != null && e.isNotFound) {
                executeWithRefresh(drive) { token ->
                    driveClient.uploadFile(
                        accessToken = token,
                        parentFolderId = parentFolderId,
                        existingFileId = null,
                        name = name,
                        mimeType = "application/json",
                        contentLength = bytes.size.toLong(),
                        openStream = { bytes.inputStream() },
                    )
                }
            } else {
                throw e
            }
        }
    }

    private fun downloadManifest(
        drive: LinkedDriveAccount,
        fileId: String,
    ): Pair<CloudSyncManifest?, LinkedDriveAccount> {
        val temp = File.createTempFile("aether-manifest-", ".json")
        return try {
            val (_, d) = executeWithRefresh(drive) { token ->
                driveClient.downloadFile(token, fileId, temp)
            }
            val parsed = runCatching {
                CloudSyncManifest.fromJson(JSONObject(temp.readText(Charsets.UTF_8)))
            }.getOrNull()
            parsed to d
        } finally {
            temp.delete()
        }
    }

    private fun ensureFreshDriveToken(drive: LinkedDriveAccount): LinkedDriveAccount {
        if (!drive.isExpired(nowMs())) return drive
        return refreshDriveToken(drive) ?: throw DriveAuthExpiredException(drive.email)
    }

    private fun <T> executeWithRefresh(
        drive: LinkedDriveAccount,
        block: (String) -> T,
    ): Pair<T, LinkedDriveAccount> {
        return try {
            block(drive.accessToken) to drive
        } catch (e: DriveException) {
            if (!e.isUnauthorized) throw e
            val refreshed = refreshDriveToken(drive) ?: throw DriveAuthExpiredException(drive.email)
            block(refreshed.accessToken) to refreshed
        }
    }

    companion object {
        private const val HEAVY_MEDIA_THRESHOLD_BYTES = 5L * 1024L * 1024L
        private val RAW_MEDIA_EXTENSIONS = setOf(
            "mp4", "mov", "m4v", "mkv", "webm", "avi", "3gp", "ts", "flv", "wmv",
            "mp3", "wav", "aac", "m4a", "ogg", "flac", "opus", "wma", "pcm",
        )
        private val FONT_EXTENSIONS = setOf("ttf", "otf", "ttc", "woff", "woff2")

        internal fun sha256File(file: File): String {
            val digest = MessageDigest.getInstance("SHA-256")
            val buffer = ByteArray(64 * 1024)
            DigestInputStream(file.inputStream().buffered(), digest).use { stream ->
                while (stream.read(buffer) >= 0) {
                    // stream drains through DigestInputStream
                }
            }
            return digest.digest().joinToString("") { "%02x".format(it) }
        }

        internal fun isHeavyMediaFile(file: File): Boolean =
            file.extension.lowercase() in RAW_MEDIA_EXTENSIONS || file.length() > HEAVY_MEDIA_THRESHOLD_BYTES

        internal fun isMediaPath(relativePath: String): Boolean =
            relativePath.contains("/media/")

        private fun isTempFile(file: File): Boolean =
            file.name.startsWith('.') || file.extension.lowercase() in setOf("tmp", "part")

        private fun projectIdFromPath(relativePath: String): String? =
            relativePath.removePrefix("projects/").substringBefore('/').takeIf { it.isNotBlank() }

        private fun safeRelativeTarget(baseDir: File, relativePath: String): File? {
            val clean = relativePath.trimStart('/')
            if (clean.isEmpty()) return null
            val segments = clean.split('/')
            if (segments.any { !safeSegment(it) }) return null
            val target = File(baseDir, clean)
            val baseCanonical = runCatching { baseDir.canonicalPath }.getOrNull() ?: return null
            val targetCanonical = runCatching { target.canonicalPath }.getOrNull() ?: return null
            return target.takeIf { targetCanonical.startsWith("$baseCanonical${File.separator}") || targetCanonical == baseCanonical }
        }

        internal fun remapRestoredProjectXml(
            xml: String,
            projectId: String,
            targetMediaDir: File,
            restoredRelPaths: Set<String> = emptySet(),
        ): String {
            val scene = runCatching { Scene.parse(xml) }.getOrNull() ?: return xml
            val remappedNode = scene.node.mapMediaUris { uri ->
                remapMediaUri(uri, "media/$projectId/", targetMediaDir, restoredRelPaths)
            }
            return if (remappedNode == scene.node) xml else Scene(remappedNode).toXml()
        }

        internal fun remapRestoredPresetXml(
            xml: String,
            presetId: String,
            targetMediaDir: File,
        ): String {
            val scene = runCatching { Scene.parse(xml) }.getOrNull() ?: return xml
            val marker = "media/preset-$presetId/"
            val remappedMedia = scene.node.mapMediaUris { uri ->
                remapMediaUri(uri, marker, targetMediaDir, emptySet())
            }
            val remappedChildren = remappedMedia.children.map { child ->
                if (child.name == "placeholder") {
                    var updated = child
                    child["fillVideo"]?.let { updated = updated.with("fillVideo", remapMediaUri(it, marker, targetMediaDir, emptySet())) }
                    child["fillImage"]?.let { updated = updated.with("fillImage", remapMediaUri(it, marker, targetMediaDir, emptySet())) }
                    updated
                } else {
                    child
                }
            }
            return Scene(remappedMedia.copy(children = remappedChildren)).toXml()
        }

        private fun remapMediaUri(
            uri: String,
            mediaMarker: String,
            targetMediaDir: File,
            restoredRelPaths: Set<String>,
        ): String {
            val rawPath = when {
                uri.startsWith("file:", ignoreCase = true) ->
                    runCatching { URI(uri).path ?: File(URI(uri)).path }.getOrNull()
                uri.startsWith("/") || uri.contains(":\\") -> uri
                else -> null
            } ?: return uri

            val normalizedPath = rawPath.replace('\\', '/')
            val markerIdx = normalizedPath.indexOf("/$mediaMarker")
            val candidateRel = if (markerIdx >= 0) {
                normalizedPath.substring(markerIdx + 1 + mediaMarker.length)
            } else {
                val genericMedia = Regex("/media/[^/]+/(.+)$").find(normalizedPath)?.groupValues?.get(1)
                genericMedia ?: normalizedPath.substringAfterLast('/')
            }
            val resolvedFile = safeRelativeTarget(targetMediaDir, candidateRel)?.takeIf {
                it.isFile || candidateRel in restoredRelPaths
            } ?: safeRelativeTarget(targetMediaDir, normalizedPath.substringAfterLast('/'))?.takeIf {
                it.isFile || normalizedPath.substringAfterLast('/') in restoredRelPaths
            }
            return resolvedFile?.toURI()?.toString() ?: uri
        }

        private fun fraction(done: Int, total: Int): Float =
            if (total <= 0) 1f else (done.toFloat() / total.toFloat()).coerceIn(0f, 1f)

        private fun guessMimeType(file: File): String = when (file.extension.lowercase()) {
            "xml" -> "application/xml"
            "json" -> "application/json"
            "png" -> "image/png"
            "jpg", "jpeg" -> "image/jpeg"
            "webp" -> "image/webp"
            "gif" -> "image/gif"
            "mp4", "m4v" -> "video/mp4"
            "mov" -> "video/quicktime"
            "mkv" -> "video/x-matroska"
            "webm" -> "video/webm"
            "mp3" -> "audio/mpeg"
            "wav" -> "audio/wav"
            "aac", "m4a" -> "audio/aac"
            "ogg" -> "audio/ogg"
            "flac" -> "audio/flac"
            "ttf" -> "font/ttf"
            "otf" -> "font/otf"
            "ttc" -> "font/collection"
            "woff2" -> "font/woff2"
            else -> "application/octet-stream"
        }
    }
}
