package app.absentmotion.cloud

import app.absentmotion.library.LOCAL_GUEST_ACCOUNT_ID
import app.absentmotion.library.PresetStore
import app.absentmotion.library.ProjectStore
import app.absentmotion.library.WorkspacePaths
import app.absentmotion.model.Scene
import app.absentmotion.model.XmlNode
import app.absentmotion.ui.home.CloudSyncSettings
import app.absentmotion.ui.home.RemoteProjectStatus
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertTrue
import org.junit.Assert.fail
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.File
import java.io.InputStream

class CloudSyncEngineTest {
    @get:Rule val tmp = TemporaryFolder()

    private class FakeDriveRemoteClient : DriveRemoteClient {
        data class Node(
            val id: String,
            val parentId: String,
            val name: String,
            val mimeType: String,
            var bytes: ByteArray = ByteArray(0),
            var modifiedTimeMs: Long = System.currentTimeMillis(),
        ) {
            val isFolder: Boolean get() = mimeType == HttpGoogleDriveClient.FOLDER_MIME
        }

        private var nextId = 1
        val nodes = LinkedHashMap<String, Node>()
        val uploadedNames = ArrayList<String>()
        var usedBytes = 0L
        var limitBytes = 15L * 1024L * 1024L * 1024L
        var failQuotaOnFileName: String? = null
        var requireToken: String? = null

        private fun checkAuth(token: String) {
            val required = requireToken
            if (required != null && token != required) {
                throw DriveException(401, "authError", "Token expired")
            }
        }

        override fun getStorageQuota(accessToken: String): DriveQuotaAndUser {
            checkAuth(accessToken)
            return DriveQuotaAndUser("backup@gmail.com", "Backup Drive", null, usedBytes, limitBytes)
        }

        override fun ensureAetherFolderHierarchy(accessToken: String, cachedRootId: String?): DriveHierarchy {
            checkAuth(accessToken)
            val rootId = ensureFolder(accessToken, "root", HttpGoogleDriveClient.AETHER_ROOT_NAME)
            val projectsId = ensureFolder(accessToken, rootId, HttpGoogleDriveClient.PROJECTS_FOLDER_NAME)
            val presetsId = ensureFolder(accessToken, rootId, HttpGoogleDriveClient.PRESETS_FOLDER_NAME)
            val fontsId = ensureFolder(accessToken, rootId, HttpGoogleDriveClient.FONTS_FOLDER_NAME)
            return DriveHierarchy(rootId, projectsId, presetsId, fontsId)
        }

        override fun ensureFolder(accessToken: String, parentFolderId: String, name: String): String {
            checkAuth(accessToken)
            val existing = nodes.values.firstOrNull { it.isFolder && it.parentId == parentFolderId && it.name == name }
            if (existing != null) return existing.id
            val id = "folder-${nextId++}"
            nodes[id] = Node(id, parentFolderId, name, HttpGoogleDriveClient.FOLDER_MIME)
            return id
        }

        override fun listFolderFiles(accessToken: String, folderId: String): List<DriveFileEntry> {
            checkAuth(accessToken)
            return nodes.values.filter { it.parentId == folderId }.map {
                DriveFileEntry(
                    id = it.id,
                    name = it.name,
                    mimeType = it.mimeType,
                    sizeBytes = it.bytes.size.toLong(),
                    modifiedTimeMs = it.modifiedTimeMs,
                    parents = listOf(it.parentId),
                )
            }
        }

        override fun uploadFile(
            accessToken: String,
            parentFolderId: String,
            existingFileId: String?,
            name: String,
            mimeType: String,
            contentLength: Long,
            openStream: () -> InputStream,
            progressCallback: (Long, Long) -> Unit,
        ): DriveFileEntry {
            checkAuth(accessToken)
            if (failQuotaOnFileName != null && name == failQuotaOnFileName) {
                throw DriveException(403, "storageQuotaExceeded", "The user's Drive storage quota has been exceeded.")
            }
            val bytes = openStream().use { it.readBytes() }
            uploadedNames += name
            progressCallback(bytes.size.toLong(), bytes.size.toLong())

            val existing = existingFileId?.let { nodes[it] }
            if (existingFileId != null && existing == null) {
                throw DriveException(404, "notFound", "File not found: $existingFileId")
            }
            val node = if (existing != null) {
                usedBytes = (usedBytes - existing.bytes.size + bytes.size).coerceAtLeast(0L)
                existing.bytes = bytes
                existing.modifiedTimeMs = System.currentTimeMillis()
                existing
            } else {
                val id = "file-${nextId++}"
                val created = Node(id, parentFolderId, name, mimeType, bytes, System.currentTimeMillis())
                nodes[id] = created
                usedBytes += bytes.size
                created
            }
            return DriveFileEntry(
                id = node.id,
                name = node.name,
                mimeType = node.mimeType,
                sizeBytes = node.bytes.size.toLong(),
                modifiedTimeMs = node.modifiedTimeMs,
                parents = listOf(node.parentId),
            )
        }

        override fun downloadFile(
            accessToken: String,
            fileId: String,
            targetFile: File,
            progressCallback: (Long, Long) -> Unit,
        ) {
            checkAuth(accessToken)
            val node = nodes[fileId] ?: throw DriveException(404, "notFound", "Missing file $fileId")
            targetFile.parentFile?.mkdirs()
            targetFile.writeBytes(node.bytes)
            progressCallback(node.bytes.size.toLong(), node.bytes.size.toLong())
        }

        override fun deleteFile(accessToken: String, fileId: String) {
            checkAuth(accessToken)
            nodes.remove(fileId)
        }

        fun allStoredFilePaths(): Set<String> {
            fun pathOf(node: Node): String {
                val parent = nodes[node.parentId]
                return if (parent == null) node.name else "${pathOf(parent)}/${node.name}"
            }
            return nodes.values.filterNot { it.isFolder }.mapTo(HashSet(), ::pathOf)
        }
    }

    private fun sceneWithMedia(title: String, mediaUri: String?): Scene {
        val children = if (mediaUri == null) {
            listOf(XmlNode("shape", linkedMapOf("id" to "1", "startTime" to "0", "endTime" to "1000", "fillType" to "color")))
        } else {
            listOf(
                XmlNode("shape", linkedMapOf("id" to "1", "startTime" to "0", "endTime" to "1000", "fillType" to "media", "fillImage" to mediaUri)),
                XmlNode("media", linkedMapOf("uri" to mediaUri, "type" to "video/mp4")),
            )
        }
        return Scene(XmlNode("scene", linkedMapOf("title" to title, "width" to "1080", "height" to "1920", "fps" to "60"), children))
    }

    private fun drive(token: String = "token-1", expiresAtMs: Long = Long.MAX_VALUE) = LinkedDriveAccount(
        driveId = "drive-1",
        email = "backup@gmail.com",
        displayName = "Backup Drive",
        accessToken = token,
        refreshToken = "refresh-1",
        expiresAtMs = expiresAtMs,
        isDefault = true,
    )

    @Test fun hashDiffSkipsUnchangedFilesAndReuploadsOnlyModified() {
        val root = tmp.newFolder("files")
        val fakeDrive = FakeDriveRemoteClient()
        var now = 1_700_000_000_000L
        val engine = CloudSyncEngine(
            baseFilesDir = root,
            driveClient = fakeDrive,
            refreshDriveToken = { it },
            isUnmeteredNetwork = { true },
            nowMs = { now },
        )

        val ns = WorkspacePaths.namespaceForAccount("creator-1")
        val store = ProjectStore(root, workspaceNamespace = ns)
        val p1 = store.create(sceneWithMedia("Intro Edit", null))
        store.thumbnailFile(p1).writeBytes(byteArrayOf(1, 2, 3, 4))
        val p2 = store.create(sceneWithMedia("Outro Edit", null))
        PresetStore.forRoot(root, ns).save(sceneWithMedia("Preset One", null))
        File(root, "fonts/imported/CustomFont.ttf").apply {
            parentFile?.mkdirs()
            writeBytes(byteArrayOf(10, 20, 30, 40))
        }

        // First backup uploads everything (2 xml + 1 png + 1 preset + 1 font = 5 content files)
        val first = engine.backupWorkspace(drive(), ns, CloudSyncSettings(includeHeavyMedia = false))
        assertEquals(5, first.uploadedCount)
        assertEquals(0, first.skippedCount)

        // Second backup with zero changes skips all 5 content files
        fakeDrive.uploadedNames.clear()
        now += 10_000L
        val second = engine.backupWorkspace(first.updatedDrive, ns, CloudSyncSettings(includeHeavyMedia = false))
        assertEquals(0, second.uploadedCount)
        assertEquals(5, second.skippedCount)
        assertFalse(fakeDrive.uploadedNames.contains("$p1.xml"))
        assertFalse(fakeDrive.uploadedNames.contains("$p2.xml"))

        // Modify only p1 -> only p1.xml is re-uploaded!
        fakeDrive.uploadedNames.clear()
        now += 10_000L
        store.save(p1, sceneWithMedia("Intro Edit v2", null))
        val third = engine.backupWorkspace(second.updatedDrive, ns, CloudSyncSettings(includeHeavyMedia = false))
        assertEquals(1, third.uploadedCount)
        assertEquals(4, third.skippedCount)
        assertTrue(fakeDrive.uploadedNames.contains("$p1.xml"))
        assertFalse(fakeDrive.uploadedNames.contains("$p2.xml"))
    }

    @Test fun heavyMediaToggleFiltersRawVideoAudioAndIncludesWhenEnabled() {
        val root = tmp.newFolder("files")
        val fakeDrive = FakeDriveRemoteClient()
        val engine = CloudSyncEngine(root, fakeDrive, { it }, { true })

        val store = ProjectStore(root, workspaceNamespace = LOCAL_GUEST_ACCOUNT_ID)
        val id = store.newId()
        val mediaDir = store.mediaDir(id).apply { mkdirs() }
        val videoFile = File(mediaDir, "clip.mp4").apply { writeBytes(ByteArray(256) { 7 }) }
        val overlayImg = File(mediaDir, "logo.png").apply { writeBytes(ByteArray(64) { 3 }) }
        store.save(id, sceneWithMedia("AMV", videoFile.toURI().toString()))
        store.thumbnailFile(id).writeBytes(byteArrayOf(5, 6, 7))

        // includeHeavyMedia = false -> skips clip.mp4, uploads xml, png, and small logo.png
        val lightResult = engine.backupWorkspace(drive(), LOCAL_GUEST_ACCOUNT_ID, CloudSyncSettings(includeHeavyMedia = false))
        assertEquals(3, lightResult.uploadedCount)
        val remoteAfterLight = fakeDrive.allStoredFilePaths()
        assertFalse(remoteAfterLight.any { it.endsWith("clip.mp4") })
        assertTrue(remoteAfterLight.any { it.endsWith("logo.png") })

        // includeHeavyMedia = true -> uploads only the newly included clip.mp4
        val heavyResult = engine.backupWorkspace(lightResult.updatedDrive, LOCAL_GUEST_ACCOUNT_ID, CloudSyncSettings(includeHeavyMedia = true))
        assertEquals(1, heavyResult.uploadedCount)
        assertEquals(3, heavyResult.skippedCount)
        assertTrue(fakeDrive.allStoredFilePaths().any { it.endsWith("clip.mp4") })
        assertTrue(overlayImg.isFile)
    }

    @Test fun wifiOnlyBlocksOnMeteredNetworkAndQuotaFullThrowsGracefully() {
        val root = tmp.newFolder("files")
        val fakeDrive = FakeDriveRemoteClient()
        var unmetered = false
        val engine = CloudSyncEngine(root, fakeDrive, { it }, { unmetered })

        val store = ProjectStore(root, workspaceNamespace = LOCAL_GUEST_ACCOUNT_ID)
        store.create(sceneWithMedia("Test", null))

        try {
            engine.backupWorkspace(drive(), LOCAL_GUEST_ACCOUNT_ID, CloudSyncSettings(wifiOnly = true))
            fail("Expected WifiRequiredException")
        } catch (_: WifiRequiredException) {
            // expected
        }

        unmetered = true
        fakeDrive.failQuotaOnFileName = "${store.list().first().id}.xml"
        try {
            engine.backupWorkspace(drive(), LOCAL_GUEST_ACCOUNT_ID, CloudSyncSettings(wifiOnly = true))
            fail("Expected DriveQuotaExceededException")
        } catch (e: DriveQuotaExceededException) {
            assertEquals("backup@gmail.com", e.driveEmail)
        }
    }

    @Test fun scanAndRestoreAllRemapsMediaUrisAcrossDevicesIntoEmptyWorkspace() {
        val deviceARoot = tmp.newFolder("deviceA")
        val deviceBRoot = tmp.newFolder("deviceB")
        val fakeDrive = FakeDriveRemoteClient().apply { requireToken = "fresh-token" }
        var now = 2_000_000_000_000L

        val ns = WorkspacePaths.namespaceForAccount("sub-999")
        val storeA = ProjectStore(deviceARoot, workspaceNamespace = ns)
        val id1 = storeA.newId()
        val mediaA = storeA.mediaDir(id1).apply { mkdirs() }
        val clipA = File(mediaA, "scene_bg.mp4").apply { writeBytes(byteArrayOf(11, 22, 33, 44)) }
        storeA.save(id1, sceneWithMedia("Cloud Masterpiece", clipA.toURI().toString()))
        storeA.thumbnailFile(id1).writeBytes(byteArrayOf(1, 3, 5, 7))

        val presetsA = PresetStore.forRoot(deviceARoot, ns)
        val presetId = presetsA.save(sceneWithMedia("Glow Shake", null))

        val fontBytes = byteArrayOf(0, 1, 0, 0, 99, 88)
        File(deviceARoot, "fonts/imported/StudioDisplay.ttf").apply {
            parentFile?.mkdirs()
            writeBytes(fontBytes)
        }

        // Simulate expired token on drive -> engine refreshes to "fresh-token"
        val engineA = CloudSyncEngine(
            baseFilesDir = deviceARoot,
            driveClient = fakeDrive,
            refreshDriveToken = { it.copy(accessToken = "fresh-token", expiresAtMs = now + 3_600_000L) },
            isUnmeteredNetwork = { true },
            nowMs = { now },
        )
        val backup = engineA.backupWorkspace(
            drive = drive(token = "expired-token", expiresAtMs = now - 10_000L),
            workspaceNamespace = ns,
            settings = CloudSyncSettings(includeHeavyMedia = true),
        )
        assertEquals(5, backup.uploadedCount)

        // Fresh Device B scans remote backups
        now += 60_000L
        val engineB = CloudSyncEngine(
            baseFilesDir = deviceBRoot,
            driveClient = fakeDrive,
            refreshDriveToken = { it },
            isUnmeteredNetwork = { true },
            nowMs = { now },
        )
        val (catalog, activeDriveB) = engineB.scanRemoteBackups(backup.updatedDrive, ns)
        assertEquals(1, catalog.projects.size)
        assertEquals(1, catalog.presetsCount)
        assertEquals(1, catalog.fontsCount)
        assertEquals("Cloud Masterpiece", catalog.projects.first().title)
        assertEquals(RemoteProjectStatus.CloudOnly, catalog.projects.first().status)

        // Restore All onto Device B
        val restored = engineB.restoreFromDrive(activeDriveB, ns, projectIds = null, includePresetsAndFonts = true)
        assertEquals(1, restored.projectsRestored)
        assertEquals(1, restored.presetsRestored)
        assertEquals(1, restored.fontsRestored)

        // Verify ProjectStore, PresetStore, Font, Thumbnail, and Media URI remapping on Device B
        val storeB = ProjectStore(deviceBRoot, workspaceNamespace = ns)
        val projectsB = storeB.list(includeDamaged = true)
        assertEquals(listOf("Cloud Masterpiece"), projectsB.map { it.title })
        assertTrue(storeB.thumbnailFile(id1).isFile)

        val restoredClipB = File(storeB.mediaDir(id1), "scene_bg.mp4")
        assertTrue(restoredClipB.isFile)
        assertArrayEquals(byteArrayOf(11, 22, 33, 44), restoredClipB.readBytes())

        val xmlB = storeB.text(id1).orEmpty()
        assertTrue(xmlB.contains(restoredClipB.toURI().toString()))
        assertFalse(xmlB.contains(clipA.toURI().toString()))

        val presetsB = PresetStore.forRoot(deviceBRoot, ns).list()
        assertEquals(listOf(presetId), presetsB.map { it.id })

        val fontB = File(deviceBRoot, "fonts/imported/StudioDisplay.ttf")
        assertTrue(fontB.isFile)
        assertArrayEquals(fontBytes, fontB.readBytes())

        // Re-scan on Device B -> project status is now UpToDate
        val (catalogAfter, _) = engineB.scanRemoteBackups(restored.updatedDrive, ns)
        assertNotNull(catalogAfter.projects.firstOrNull())
        assertEquals(RemoteProjectStatus.UpToDate, catalogAfter.projects.first().status)

        // Modify remote timestamp to newer -> status becomes NewerOnCloud
        storeB.sceneFile(id1).setLastModified(now - 100_000L)
        val (catalogNewer, _) = engineB.scanRemoteBackups(restored.updatedDrive, ns)
        assertEquals(RemoteProjectStatus.NewerOnCloud, catalogNewer.projects.first().status)
    }
}
