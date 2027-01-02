package app.absentmotion.cloud

import app.absentmotion.account.AccountCipher
import app.absentmotion.account.AccountOAuthConfig
import app.absentmotion.account.AesGcmAccountCipher
import app.absentmotion.library.LOCAL_GUEST_ACCOUNT_ID
import app.absentmotion.library.WorkspacePaths
import app.absentmotion.ui.home.CloudSyncPhase
import app.absentmotion.ui.home.CloudSyncSettings
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.File
import javax.crypto.KeyGenerator

class CloudDriveStorageTest {
    @get:Rule val tmp = TemporaryFolder()

    private fun testCipher(): AccountCipher {
        val gen = KeyGenerator.getInstance("AES").apply { init(256) }
        return AesGcmAccountCipher(gen.generateKey())
    }

    private fun sampleDrive(
        id: String,
        email: String,
        isDefault: Boolean = false,
        used: Long = 1_000L,
        limit: Long = 15_000L,
    ) = LinkedDriveAccount(
        driveId = id,
        email = email,
        displayName = email.substringBefore('@'),
        accessToken = "access-$id",
        refreshToken = "refresh-$id",
        expiresAtMs = 9_999_999_999L,
        storageUsedBytes = used,
        storageLimitBytes = limit,
        rootFolderId = "root-$id",
        isDefault = isDefault,
        lastSyncedAtMs = 1_700_000_000_000L,
    )

    @Test fun encryptedMultiDrivePersistenceScopedPerWorkspaceNamespace() {
        val root = tmp.newFolder("files")
        val cipher = testCipher()
        val repo = CloudDriveRepository(root, cipher)

        val guestNs = LOCAL_GUEST_ACCOUNT_ID
        val acc1Ns = WorkspacePaths.namespaceForAccount("user-sub-1")
        val acc2Ns = WorkspacePaths.namespaceForAccount("user-sub-2")

        assertEquals("cloud_drives_local_guest.enc", repo.workspaceFile(guestNs).name)
        assertEquals("cloud_drives_acc_user-sub-1.enc", repo.workspaceFile(acc1Ns).name)

        repo.saveWorkspace(
            guestNs,
            CloudDriveWorkspaceRecord(
                drives = listOf(sampleDrive("d-guest", "guest-backup@gmail.com", isDefault = true)),
                settings = CloudSyncSettings(autoBackupEnabled = true, wifiOnly = false, includeHeavyMedia = true),
                autoBackupConfigured = true,
            ),
        )
        repo.saveWorkspace(
            acc1Ns,
            CloudDriveWorkspaceRecord(
                drives = listOf(
                    sampleDrive("d-1a", "primary@gmail.com", isDefault = false),
                    sampleDrive("d-1b", "overflow@gmail.com", isDefault = true),
                ),
                settings = CloudSyncSettings(autoBackupEnabled = true, wifiOnly = true, includeHeavyMedia = false),
                autoBackupConfigured = true,
            ),
        )

        // Raw file on disk must be encrypted (not plain JSON)
        val rawText = repo.workspaceFile(acc1Ns).readText(Charsets.ISO_8859_1)
        assertFalse(rawText.contains("refresh-d-1a"))

        // Reload and verify complete isolation across workspaces
        val reloaded = CloudDriveRepository(root, cipher)
        val guestLoaded = reloaded.loadWorkspace(guestNs)
        assertEquals(listOf("d-guest"), guestLoaded.drives.map { it.driveId })
        assertTrue(guestLoaded.settings.includeHeavyMedia)

        val acc1Loaded = reloaded.loadWorkspace(acc1Ns)
        assertEquals(2, acc1Loaded.drives.size)
        assertEquals("d-1b", acc1Loaded.drives.first { it.isDefault }.driveId)
        assertFalse(acc1Loaded.settings.includeHeavyMedia)

        val acc2Loaded = reloaded.loadWorkspace(acc2Ns)
        assertTrue(acc2Loaded.drives.isEmpty())
    }

    @Test fun managerSwitchesDrivesReactivelyAndHandlesDefaultPromotionOnUnlink() {
        val root = tmp.newFolder("files")
        val cipher = testCipher()
        val repo = CloudDriveRepository(root, cipher)

        val acc1Ns = WorkspacePaths.namespaceForAccount("acc-1")
        val acc2Ns = WorkspacePaths.namespaceForAccount("acc-2")

        repo.saveWorkspace(
            acc1Ns,
            CloudDriveWorkspaceRecord(
                drives = listOf(
                    sampleDrive("d1", "one@gmail.com", isDefault = true),
                    sampleDrive("d2", "two@gmail.com", isDefault = false),
                ),
                settings = CloudSyncSettings(autoBackupEnabled = true),
                autoBackupConfigured = true,
            ),
        )
        repo.saveWorkspace(
            acc2Ns,
            CloudDriveWorkspaceRecord(
                drives = listOf(sampleDrive("d3", "three@gmail.com", isDefault = true)),
                settings = CloudSyncSettings(autoBackupEnabled = false),
                autoBackupConfigured = true,
            ),
        )

        val manager = CloudDriveManager(
            baseFilesDir = root,
            repository = repo,
            oauthConfig = AccountOAuthConfig("client.apps.googleusercontent.com", "app.aethermotion:/oauth2redirect"),
            launchAuthUrl = { true },
        )

        // Guest initially has no drives
        manager.restoreSession(LOCAL_GUEST_ACCOUNT_ID)
        assertEquals(CloudSyncPhase.Disconnected, manager.state.value.phase)
        assertTrue(manager.state.value.drives.isEmpty())

        // Switch to Account 1 -> loads d1 & d2
        manager.setWorkspaceNamespace(acc1Ns, "User One")
        assertEquals(CloudSyncPhase.Synced, manager.state.value.phase)
        assertEquals(2, manager.state.value.drives.size)
        assertEquals("d1", manager.state.value.defaultDrive?.driveId)

        // Switch default to d2
        manager.setDefaultDrive("d2")
        assertEquals("d2", manager.state.value.defaultDrive?.driveId)

        // Unlink default d2 -> promotes d1 to default
        manager.unlinkDrive("d2")
        assertEquals(1, manager.state.value.drives.size)
        assertEquals("d1", manager.state.value.defaultDrive?.driveId)
        assertTrue(manager.state.value.drives.first().isDefault)

        // Switch to Account 2 -> loads d3
        manager.setWorkspaceNamespace(acc2Ns, "User Two")
        assertEquals(1, manager.state.value.drives.size)
        assertEquals("d3", manager.state.value.defaultDrive?.driveId)
        assertFalse(manager.state.value.settings.autoBackupEnabled)

        // Unlink last drive in Account 2 -> returns to Disconnected
        manager.unlinkDrive("d3")
        assertEquals(CloudSyncPhase.Disconnected, manager.state.value.phase)
        assertTrue(manager.state.value.drives.isEmpty())
    }

    @Test fun corruptedDriveFileFallsBackCleanly() {
        val root = tmp.newFolder("files")
        val repo = CloudDriveRepository(root, testCipher())
        val file = repo.workspaceFile(LOCAL_GUEST_ACCOUNT_ID).apply {
            parentFile?.mkdirs()
            writeBytes(byteArrayOf(9, 8, 7, 6, 5))
        }
        assertTrue(file.isFile)
        val loaded = repo.loadWorkspace(LOCAL_GUEST_ACCOUNT_ID)
        assertTrue(loaded.drives.isEmpty())
        assertFalse(loaded.settings.autoBackupEnabled)
    }
}
