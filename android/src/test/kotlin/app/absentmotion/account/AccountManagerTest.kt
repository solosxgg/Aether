package app.absentmotion.account

import app.absentmotion.library.LOCAL_GUEST_ACCOUNT_ID
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.runBlocking
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.File
import javax.crypto.KeyGenerator

class AccountManagerTest {
    @get:Rule val tmp = TemporaryFolder()

    private fun testCipher(): AccountCipher {
        val gen = KeyGenerator.getInstance("AES").apply { init(256) }
        return AesGcmAccountCipher(gen.generateKey())
    }

    private class FakeOAuthTransport : AccountOAuthTransport {
        val codeProfiles = HashMap<String, Pair<OAuthTokenResponse, OAuthUserProfile>>()
        var refreshResponse: OAuthTokenResponse? = null
        var revokedTokens = ArrayList<String>()

        override fun exchangeCode(
            config: AccountOAuthConfig,
            code: String,
            codeVerifier: String,
            redirectUri: String,
        ): OAuthTokenResponse = codeProfiles[code]?.first ?: error("Unexpected code $code")

        override fun refreshToken(config: AccountOAuthConfig, refreshToken: String): OAuthTokenResponse =
            refreshResponse ?: error("No refresh response configured")

        override fun fetchUserProfile(config: AccountOAuthConfig, accessToken: String): OAuthUserProfile =
            codeProfiles.values.firstOrNull { it.first.accessToken == accessToken }?.second
                ?: OAuthUserProfile("sub-refreshed", "refreshed@gmail.com", "Refreshed User", null)

        override fun revokeToken(config: AccountOAuthConfig, token: String): Boolean {
            revokedTokens += token
            return true
        }
    }

    @Test fun aesGcmCipherRoundTripsAndRejectsTampering() {
        val cipher = testCipher()
        val plaintext = "sensitive-refresh-token-payload".toByteArray(Charsets.UTF_8)
        val encrypted = cipher.encrypt(plaintext)
        assertEquals("sensitive-refresh-token-payload", String(cipher.decrypt(encrypted)!!, Charsets.UTF_8))

        val tampered = encrypted.copyOf()
        tampered[tampered.lastIndex] = (tampered[tampered.lastIndex].toInt() xor 0xFF).toByte()
        assertNull(cipher.decrypt(tampered))
    }

    @Test fun unconfiguredClientIdShowsSetupNoticeWithoutCrashing() {
        val root = tmp.newFolder("files")
        var launched = false
        val manager = AccountManager(
            baseFilesDir = root,
            repository = AccountRepository(File(root, "accounts_session.enc"), testCipher()),
            oauthConfig = AccountOAuthConfig("", "app.aethermotion:/oauth2redirect"),
            launchAuthUrl = { launched = true; true },
            ioDispatcher = Dispatchers.Unconfined,
        )
        manager.restoreSession()
        manager.signInWithGoogle(addAnother = false)

        assertFalse(launched)
        assertFalse(manager.state.value.isSigningIn)
        assertNotNull(manager.state.value.setupNotice)
        assertTrue(manager.state.value.setupNotice!!.contains("GOOGLE_OAUTH_CLIENT_ID"))
        assertEquals(LOCAL_GUEST_ACCOUNT_ID, manager.activeAccountId.value)
    }

    @Test fun stateMismatchAndOAuthErrorsAreRejectedSafely() = runBlocking {
        val root = tmp.newFolder("files")
        var lastUrl = ""
        val manager = AccountManager(
            baseFilesDir = root,
            repository = AccountRepository(File(root, "accounts_session.enc"), testCipher()),
            oauthConfig = AccountOAuthConfig("client-123.apps.googleusercontent.com", "app.aethermotion:/oauth2redirect"),
            oauthTransport = FakeOAuthTransport(),
            launchAuthUrl = { lastUrl = it; true },
            ioDispatcher = Dispatchers.Unconfined,
        )
        manager.restoreSession()
        manager.signInWithGoogle(addAnother = true)
        assertTrue(lastUrl.contains("prompt=select_account"))

        val rejected = manager.handleOAuthRedirect("app.aethermotion:/oauth2redirect?code=c1&state=wrong-state")
        assertFalse(rejected)
        assertFalse(manager.state.value.signedIn)
        assertNotNull(manager.state.value.lastError)
    }

    @Test fun multiAccountAddDeduplicateSwitchSignOutAndPersistence() = runBlocking {
        val root = tmp.newFolder("files")
        val cipher = testCipher()
        val sessionFile = File(root, "accounts_session.enc")
        val transport = FakeOAuthTransport().apply {
            codeProfiles["code-a"] = OAuthTokenResponse("access-a1", "refresh-a", null, 3600L, "Bearer", "openid email profile") to
                OAuthUserProfile("sub-111", "alice@gmail.com", "Alice", "https://example.com/a.png")
            codeProfiles["code-a2"] = OAuthTokenResponse("access-a2", null, null, 3600L, "Bearer", "openid email profile") to
                OAuthUserProfile("sub-111", "alice@gmail.com", "Alice Updated", "https://example.com/a2.png")
            codeProfiles["code-b"] = OAuthTokenResponse("access-b1", "refresh-b", null, 3600L, "Bearer", "openid email profile") to
                OAuthUserProfile("sub-222", "bob@gmail.com", "Bob", null)
        }

        var launchedUrl = ""
        var now = 1_000_000L
        val workspaces = ArrayList<String>()
        val manager = AccountManager(
            baseFilesDir = root,
            repository = AccountRepository(sessionFile, cipher),
            oauthConfig = AccountOAuthConfig("client-123.apps.googleusercontent.com", "app.aethermotion:/oauth2redirect"),
            oauthTransport = transport,
            launchAuthUrl = { launchedUrl = it; true },
            onWorkspaceChanged = { workspaces += it },
            ioDispatcher = Dispatchers.Unconfined,
            nowMs = { now },
        )
        manager.restoreSession()
        assertEquals(LOCAL_GUEST_ACCOUNT_ID, manager.activeAccountId.value)

        // Sign in Account A
        manager.signInWithGoogle(addAnother = false)
        val stateA = AccountOAuthPkce.parseQueryParams(java.net.URI(launchedUrl).rawQuery)["state"]!!
        assertTrue(manager.handleOAuthRedirect("app.aethermotion:/oauth2redirect?code=code-a&state=$stateA"))
        assertEquals("sub-111", manager.activeAccountId.value)
        assertEquals("acc_sub-111", manager.activeWorkspaceNamespace.value)
        assertEquals(1, manager.state.value.accounts.size)

        // Add Account B
        manager.signInWithGoogle(addAnother = true)
        val stateB = AccountOAuthPkce.parseQueryParams(java.net.URI(launchedUrl).rawQuery)["state"]!!
        assertTrue(manager.handleOAuthRedirect("app.aethermotion:/oauth2redirect?code=code-b&state=$stateB"))
        assertEquals("sub-222", manager.activeAccountId.value)
        assertEquals(2, manager.state.value.accounts.size)

        // Re-sign into Account A (same sub -> deduplicates and preserves refresh-a)
        manager.signInWithGoogle(addAnother = true)
        val stateA2 = AccountOAuthPkce.parseQueryParams(java.net.URI(launchedUrl).rawQuery)["state"]!!
        assertTrue(manager.handleOAuthRedirect("app.aethermotion:/oauth2redirect?code=code-a2&state=$stateA2"))
        assertEquals(2, manager.state.value.accounts.size)
        assertEquals("sub-111", manager.activeAccountId.value)
        assertEquals("Alice Updated", manager.state.value.activeAccount?.displayName)

        // Reload in a brand new AccountManager instance (verifies encrypted persistence)
        val reloaded = AccountManager(
            baseFilesDir = root,
            repository = AccountRepository(sessionFile, cipher),
            oauthConfig = AccountOAuthConfig("client-123.apps.googleusercontent.com", "app.aethermotion:/oauth2redirect"),
            oauthTransport = transport,
            launchAuthUrl = { true },
            ioDispatcher = Dispatchers.Unconfined,
            nowMs = { now },
        )
        reloaded.restoreSession()
        assertEquals("sub-111", reloaded.activeAccountId.value)
        assertEquals(2, reloaded.state.value.accounts.size)

        // Auto-refresh expired active token while preserving refresh-a
        now += 3_600_000L
        transport.refreshResponse = OAuthTokenResponse("access-a3", null, null, 7200L, "Bearer", null)
        assertTrue(reloaded.refreshActiveSessionNow())
        assertEquals("access-a3", reloaded.currentAccessToken("sub-111"))

        // Switch to Local Guest and back to Bob
        reloaded.switchAccount(LOCAL_GUEST_ACCOUNT_ID)
        assertFalse(reloaded.state.value.signedIn)
        assertEquals(LOCAL_GUEST_ACCOUNT_ID, reloaded.activeWorkspaceNamespace.value)

        reloaded.switchAccount("sub-222")
        assertTrue(reloaded.state.value.signedIn)
        assertEquals("sub-222", reloaded.activeAccountId.value)

        // Sign out Bob -> falls back cleanly to Alice (sub-111)
        reloaded.signOutAccount("sub-222")
        assertEquals("sub-111", reloaded.activeAccountId.value)
        assertEquals(1, reloaded.state.value.accounts.size)

        // Sign out Alice -> falls back cleanly to local_guest
        reloaded.signOut()
        assertEquals(LOCAL_GUEST_ACCOUNT_ID, reloaded.activeAccountId.value)
        assertFalse(reloaded.state.value.signedIn)
        assertTrue(reloaded.state.value.accounts.isEmpty())
    }

    @Test fun corruptedEncryptedSessionFallsBackToGuest() {
        val root = tmp.newFolder("files")
        val sessionFile = File(root, "accounts_session.enc").apply { writeBytes(byteArrayOf(1, 2, 3, 4, 5)) }
        val manager = AccountManager(
            baseFilesDir = root,
            repository = AccountRepository(sessionFile, testCipher()),
            oauthConfig = AccountOAuthConfig("client-123.apps.googleusercontent.com", "app.aethermotion:/oauth2redirect"),
            launchAuthUrl = { true },
            ioDispatcher = Dispatchers.Unconfined,
        )
        manager.restoreSession()
        assertEquals(LOCAL_GUEST_ACCOUNT_ID, manager.activeAccountId.value)
        assertFalse(manager.state.value.signedIn)
    }
}
