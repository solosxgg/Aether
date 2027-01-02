package app.absentmotion.account

import app.absentmotion.library.LOCAL_GUEST_ACCOUNT_ID
import app.absentmotion.library.PresetStore
import app.absentmotion.library.ProjectStore
import app.absentmotion.library.WorkspaceMigrator
import app.absentmotion.library.WorkspacePaths
import app.absentmotion.model.Scene
import app.absentmotion.model.XmlNode
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.File

class WorkspaceIsolationTest {
    @get:Rule val tmp = TemporaryFolder()

    private fun scene(title: String, mediaUri: String? = null): Scene {
        val children = if (mediaUri == null) {
            listOf(XmlNode("shape", linkedMapOf("id" to "1", "startTime" to "0", "endTime" to "1000", "fillType" to "color")))
        } else {
            listOf(
                XmlNode("shape", linkedMapOf("id" to "1", "startTime" to "0", "endTime" to "1000", "fillType" to "media", "fillImage" to mediaUri)),
                XmlNode("media", linkedMapOf("uri" to mediaUri, "type" to "image/png")),
            )
        }
        return Scene(XmlNode("scene", linkedMapOf("title" to title, "width" to "1080", "height" to "1920", "fps" to "60"), children))
    }

    @Test fun workspacePathsKeepGuestLegacyRootAndIsolateSignedInAccounts() {
        val base = tmp.newFolder("files")
        assertEquals(base, WorkspacePaths.projectRoot(base, LOCAL_GUEST_ACCOUNT_ID))
        assertEquals(File(base, "presets"), WorkspacePaths.presetDir(base, LOCAL_GUEST_ACCOUNT_ID))

        val accNs = WorkspacePaths.namespaceForAccount("10987654321")
        assertEquals("acc_10987654321", accNs)
        assertEquals(File(base, "accounts/acc_10987654321"), WorkspacePaths.projectRoot(base, accNs))
        assertEquals(File(base, "accounts/acc_10987654321/presets"), WorkspacePaths.presetDir(base, accNs))
    }

    @Test fun projectAndPresetStoresIsolateAndInvalidateCachesOnSwitch() {
        val base = tmp.newFolder("files")
        val projects = ProjectStore(base)
        val presets = PresetStore.forRoot(base, LOCAL_GUEST_ACCOUNT_ID)

        val guestProjectId = projects.create(scene("Guest Project"))
        val guestPresetId = presets.save(scene("Guest Preset"))
        assertEquals(listOf("Guest Project"), projects.list().map { it.title })
        assertEquals(listOf("Guest Preset"), presets.list().map { it.title })
        assertTrue(File(base, "projects/$guestProjectId.xml").isFile)
        assertTrue(File(base, "presets/$guestPresetId.xml").isFile)

        // Switch to Account A
        val nsA = WorkspacePaths.namespaceForAccount("user-a")
        projects.setWorkspaceNamespace(nsA)
        presets.setWorkspaceNamespace(nsA)
        assertTrue(projects.list().isEmpty())
        assertTrue(presets.list().isEmpty())

        val projAId = projects.create(scene("Alice Project"))
        val presetAId = presets.save(scene("Alice Preset"))
        assertEquals(listOf("Alice Project"), projects.list().map { it.title })
        assertEquals(listOf("Alice Preset"), presets.list().map { it.title })
        assertTrue(File(base, "accounts/acc_user-a/projects/$projAId.xml").isFile)
        assertTrue(File(base, "accounts/acc_user-a/presets/$presetAId.xml").isFile)

        // Switch to Account B
        val nsB = WorkspacePaths.namespaceForAccount("user-b")
        projects.setWorkspaceNamespace(nsB)
        presets.setWorkspaceNamespace(nsB)
        assertTrue(projects.list().isEmpty())
        assertTrue(presets.list().isEmpty())
        projects.create(scene("Bob Project"))
        assertEquals(listOf("Bob Project"), projects.list().map { it.title })

        // Switch back to Guest -> original legacy data is completely untouched
        projects.setWorkspaceNamespace(LOCAL_GUEST_ACCOUNT_ID)
        presets.setWorkspaceNamespace(LOCAL_GUEST_ACCOUNT_ID)
        assertEquals(listOf("Guest Project"), projects.list().map { it.title })
        assertEquals(listOf("Guest Preset"), presets.list().map { it.title })
    }

    @Test fun importLocalWorkspaceToAccountCopiesAndRemapsMediaWithoutDataLoss() {
        val base = tmp.newFolder("files")
        val guestProjects = ProjectStore(base)
        val id = guestProjects.newId()
        val guestMedia = guestProjects.mediaDir(id).apply { mkdirs() }
        val imgFile = File(guestMedia, "photo.png").apply { writeBytes(byteArrayOf(1, 2, 3, 4)) }
        val imgUri = imgFile.toURI().toString()
        guestProjects.save(id, scene("Local Masterpiece", imgUri))
        guestProjects.thumbnailFile(id).writeBytes(byteArrayOf(9, 8, 7))

        val guestPresets = PresetStore.forRoot(base, LOCAL_GUEST_ACCOUNT_ID)
        guestPresets.save(scene("Local Shake"))

        val result = WorkspaceMigrator.importLocalWorkspaceToAccount(base, "google-sub-777")
        assertEquals(1, result.projectsCopied)
        assertEquals(1, result.presetsCopied)

        // Guest data must remain intact
        assertEquals(listOf("Local Masterpiece"), guestProjects.list().map { it.title })
        assertEquals(listOf("Local Shake"), guestPresets.list().map { it.title })

        // Target account has remapped media URI and copied thumbnail/preset
        val ns = WorkspacePaths.namespaceForAccount("google-sub-777")
        val targetProjects = ProjectStore(base, workspaceNamespace = ns)
        val targetPresets = PresetStore.forRoot(base, ns)
        assertEquals(listOf("Local Masterpiece"), targetProjects.list().map { it.title })
        assertEquals(listOf("Local Shake"), targetPresets.list().map { it.title })
        assertTrue(targetProjects.thumbnailFile(id).isFile)

        val copiedMediaFile = File(targetProjects.mediaDir(id), "photo.png")
        assertTrue(copiedMediaFile.isFile)
        val copiedXml = targetProjects.text(id).orEmpty()
        assertTrue(copiedXml.contains(copiedMediaFile.toURI().toString()))
        assertFalse(copiedXml.contains(imgUri))

        // Running migration again skips already-imported items
        val secondRun = WorkspaceMigrator.importLocalWorkspaceToAccount(base, "google-sub-777")
        assertEquals(0, secondRun.projectsCopied)
        assertEquals(0, secondRun.presetsCopied)
        assertEquals(2, secondRun.skipped)
    }
}
