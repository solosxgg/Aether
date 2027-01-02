package app.absentmotion.cloud

import app.absentmotion.account.AccountCipher
import app.absentmotion.account.AccountManager
import app.absentmotion.account.AccountOAuthConfig
import app.absentmotion.account.AccountOAuthPkce
import app.absentmotion.account.AccountOAuthTransport
import app.absentmotion.account.AccountRepository
import app.absentmotion.account.AesGcmAccountCipher
import app.absentmotion.account.OAuthRedirectDispatcher
import app.absentmotion.account.OAuthRedirectTarget
import app.absentmotion.account.OAuthTokenResponse
import app.absentmotion.account.OAuthUserProfile
import app.absentmotion.library.LOCAL_GUEST_ACCOUNT_ID
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.runBlocking
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.File
import java.io.InputStream
import java.net.URI
import javax.crypto.KeyGenerator

class CloudOAuthDispatchTest {
    @get:Rule val tmp = TemporaryFolder()

    private fun testCipher(): AccountCipher {
        val gen = KeyGenerator.getInstance("AES").apply { init(256) }
        return AesGcmAccountCipher(gen.generateKey())
    }

    private class FakeTransport : AccountOAuthTransport {
        val tokensByCode = HashMap<String, Pair<OAuthTokenResponse, OAuthUserProfile>>()

        override fun exchangeCode(
            config: AccountOAuthConfig,
            code: String,
            codeVerifier: String,
            redirectUri: String,
        ): OAuthTokenResponse = tokensByCode[code]?.first ?: error("Unexpected code $code")

        override fun refreshToken(config: AccountOAuthConfig, refreshToken: String): OAuthTokenResponse =
            OAuthTokenResponse("refreshed-access", refreshToken, null, 3600L, "Bearer", null)

        override fun fetchUserProfile(config: AccountOAuthConfig, accessToken: String): OAuthUserProfile =
            tokensByCode.values.first { it.first.accessToken == accessToken }.second

        override fun revokeToken(config: AccountOAuthConfig, token: String): Boolean = true
    }

    private class StubDriveClient : DriveRemoteClient {
        override fun getStorageQuota(accessToken: String): DriveQuotaAndUser =
            DriveQuotaAndUser("backup-drive@gmail.com", "Backup Drive", null, 2_000_000_000L, 15_000_000_000L)

        override fun ensureAetherFolderHierarchy(accessToken: String, cachedRootId: String?): DriveHierarchy =
            DriveHierarchy("root-id", "proj-id", "pres-id", "font-id")

        override fun ensureFolder(accessToken: String, parentFolderId: String, name: String): String = "folder-id"

        override fun listFolderFiles(accessToken: String, folderId: String): List<DriveFileEntry> = emptyList()

        override fun uploadFile(
            accessToken: String,
            parentFolderId: String,
            existingFileId: String?,
            name: String,
            mimeType: String,
            contentLength: Long,
            openStream: () -> InputStream,
            progressCallback: (Long, Long) -> Unit,
        ): DriveFileEntry = error("Not used")

        override fun downloadFile(
            accessToken: String,
            fileId: String,
            targetFile: File,
            progressCallback: (Long, Long) -> Unit,
        ) = error("Not used")

        override fun deleteFile(accessToken: String, fileId: String) {}
    }

    @Test fun dispatcherRoutesAccountAndDriveRedirectsAccuratelyWithDecoupledScopes() = runBlocking {
        val root = tmp.newFolder("files")
        val cipher = testCipher()
        val config = AccountOAuthConfig("12345-test.apps.googleusercontent.com", "app.aethermotion:/oauth2redirect")
        val transport = FakeTransport().apply {
            tokensByCode["code-login"] = OAuthTokenResponse(
                accessToken = "acc-token",
                refreshToken = "acc-refresh",
                idToken = null,
                expiresInSec = 3600L,
                tokenType = "Bearer",
                scope = AccountOAuthConfig.SCOPE_IDENTITY,
            ) to OAuthUserProfile("sub-main", "creator@gmail.com", "Creator", null)

            tokensByCode["code-drive"] = OAuthTokenResponse(
                accessToken = "drv-token",
                refreshToken = "drv-refresh",
                idToken = null,
                expiresInSec = 3600L,
                tokenType = "Bearer",
                scope = AccountOAuthConfig.SCOPE_DRIVE_FILE,
            ) to OAuthUserProfile("sub-backup", "backup-drive@gmail.com", "Backup Gmail", null)
        }

        val launchedUrls = ArrayList<String>()
        lateinit var cloudManager: CloudDriveManager
        val accountManager = AccountManager(
            baseFilesDir = root,
            repository = AccountRepository(File(root, "accounts_session.enc"), cipher),
            oauthConfig = config,
            oauthTransport = transport,
            launchAuthUrl = { launchedUrls += it; true },
            onWorkspaceChanged = { ns -> cloudManager.setWorkspaceNamespace(ns) },
            ioDispatcher = Dispatchers.Unconfined,
        )
        cloudManager = CloudDriveManager(
            baseFilesDir = root,
            repository = CloudDriveRepository(root, cipher),
            oauthConfig = config,
            oauthTransport = transport,
            driveClient = StubDriveClient(),
            launchAuthUrl = { launchedUrls += it; true },
            ioDispatcher = Dispatchers.Unconfined,
        )
        accountManager.restoreSession()
        cloudManager.restoreSession(accountManager.activeWorkspaceNamespace.value)

        // 1. Account login uses identity-only scope & acct: prefix
        accountManager.signInWithGoogle(addAnother = false)
        val loginParams = AccountOAuthPkce.parseQueryParams(URI(launchedUrls.last()).rawQuery)
        val loginState = loginParams["state"]!!
        assertTrue(loginState.startsWith(AccountOAuthConfig.STATE_PREFIX_ACCOUNT))
        assertEquals(AccountOAuthConfig.SCOPE_IDENTITY, loginParams["scope"])
        assertFalse(loginParams["scope"].orEmpty().contains("drive"))
        assertEquals(OAuthRedirectTarget.Account, AccountOAuthPkce.classifyRedirectTarget(loginState))

        assertTrue(
            OAuthRedirectDispatcher.dispatch(
                rawUri = "app.aethermotion:/oauth2redirect?code=code-login&state=$loginState",
                expectedRedirectUri = config.redirectUri,
                accountManager = accountManager,
                cloudDriveManager = cloudManager,
            ),
        )
        assertEquals("sub-main", accountManager.activeAccountId.value)
        assertTrue(cloudManager.state.value.drives.isEmpty())

        // 2. Drive link uses drive.file scope, prompt=select_account consent, access_type=offline, & drive: prefix
        cloudManager.linkDrive()
        val driveParams = AccountOAuthPkce.parseQueryParams(URI(launchedUrls.last()).rawQuery)
        val driveState = driveParams["state"]!!
        assertTrue(driveState.startsWith(AccountOAuthConfig.STATE_PREFIX_DRIVE))
        assertEquals(AccountOAuthConfig.SCOPE_DRIVE_FILE, driveParams["scope"])
        assertEquals("select_account consent", driveParams["prompt"])
        assertEquals("offline", driveParams["access_type"])
        assertEquals(OAuthRedirectTarget.Drive, AccountOAuthPkce.classifyRedirectTarget(driveState))

        assertTrue(
            OAuthRedirectDispatcher.dispatch(
                rawUri = "app.aethermotion:/oauth2redirect?code=code-drive&state=$driveState",
                expectedRedirectUri = config.redirectUri,
                accountManager = accountManager,
                cloudDriveManager = cloudManager,
            ),
        )

        // Drive from a completely different Gmail is linked & scoped to Creator's workspace, auto-backup enabled
        assertEquals(1, cloudManager.state.value.drives.size)
        assertEquals("backup-drive@gmail.com", cloudManager.state.value.drives.first().email)
        assertEquals(2_000_000_000L, cloudManager.state.value.drives.first().storageUsedBytes)
        assertEquals(15_000_000_000L, cloudManager.state.value.drives.first().storageLimitBytes)
        assertTrue(cloudManager.state.value.settings.autoBackupEnabled)

        // Switching to Local Guest workspace isolates linked drives
        accountManager.switchAccount(LOCAL_GUEST_ACCOUNT_ID)
        assertTrue(cloudManager.state.value.drives.isEmpty())
    }
}
