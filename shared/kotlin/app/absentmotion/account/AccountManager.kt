package app.absentmotion.account

import app.absentmotion.library.AccountWorkspace
import app.absentmotion.library.LOCAL_GUEST_ACCOUNT_ID
import app.absentmotion.library.WorkspaceMigrator
import app.absentmotion.library.WorkspacePaths
import app.absentmotion.ui.home.AccountData
import app.absentmotion.ui.home.AccountProfile
import app.absentmotion.ui.home.AccountState
import kotlinx.coroutines.CoroutineDispatcher
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.launch
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock
import kotlinx.coroutines.withContext
import java.io.File

/**
 * Multi-account encrypted session manager implementing [AccountState].
 * Supports pure OAuth 2.0 PKCE sign-in, multi-account switching, token refresh, and per-account workspace isolation.
 */
class AccountManager(
    private val baseFilesDir: File,
    private val repository: AccountRepository,
    private val oauthConfig: AccountOAuthConfig,
    private val oauthTransport: AccountOAuthTransport = HttpAccountOAuthClient(),
    private val launchAuthUrl: (String) -> Boolean,
    private val onWorkspaceChanged: (String) -> Unit = {},
    private val ioDispatcher: CoroutineDispatcher = Dispatchers.IO,
    private val nowMs: () -> Long = System::currentTimeMillis,
    private val scope: CoroutineScope = CoroutineScope(SupervisorJob() + ioDispatcher),
) : AccountState {
    private val mutex = Mutex()
    private var records = ArrayList<StoredAccountRecord>()
    private var currentActiveId: String = LOCAL_GUEST_ACCOUNT_ID
    private var pendingAuth: PendingAuthSession? = null

    private val mutableState = MutableStateFlow(AccountData())
    private val mutableActiveAccountId = MutableStateFlow(LOCAL_GUEST_ACCOUNT_ID)
    private val mutableWorkspaceNamespace = MutableStateFlow(LOCAL_GUEST_ACCOUNT_ID)

    override val state: StateFlow<AccountData> = mutableState.asStateFlow()
    override val activeAccountId: StateFlow<String> = mutableActiveAccountId.asStateFlow()
    val activeWorkspaceNamespace: StateFlow<String> = mutableWorkspaceNamespace.asStateFlow()

    /**
     * Loads the encrypted session from disk and initializes the active workspace namespace.
     */
    fun restoreSession() {
        val loaded = repository.loadSession()
        val storedPending = repository.loadPendingAuth()
        synchronized(this) {
            records = ArrayList(loaded.accounts)
            currentActiveId = loaded.activeAccountId
            if (storedPending != null && nowMs() - storedPending.createdAtMs <= PENDING_AUTH_TTL_MS) {
                pendingAuth = storedPending
            } else if (storedPending != null) {
                repository.savePendingAuth(null)
            }
        }
        publishState(isSigningIn = false, setupNotice = null, lastError = null, notifyWorkspace = true)
    }

    override fun signInWithGoogle(addAnother: Boolean) {
        if (!oauthConfig.isConfigured) {
            publishState(
                setupNotice = buildSetupNotice(oauthConfig),
                lastError = null,
            )
            return
        }
        val session = AccountOAuthPkce.newPendingSession(
            config = oauthConfig,
            addAnother = addAnother || records.isNotEmpty(),
            nowMs = nowMs(),
        )
        synchronized(this) {
            pendingAuth = session
        }
        repository.savePendingAuth(session)
        publishState(isSigningIn = true, setupNotice = null, lastError = null, statusMessage = null)

        val authUrl = AccountOAuthPkce.buildAuthorizationUrl(oauthConfig, session)
        val launched = runCatching { launchAuthUrl(authUrl) }.getOrDefault(false)
        if (!launched) {
            synchronized(this) { pendingAuth = null }
            repository.savePendingAuth(null)
            publishState(
                isSigningIn = false,
                lastError = "No web browser is available on this device to complete Google Sign-In.",
            )
        }
    }

    /**
     * Handles an incoming OAuth redirect URI (`code` + `state` or `error`), exchanges the PKCE code,
     * fetches the Google identity profile (`sub`, `email`, `name`, `picture`), persists encrypted tokens,
     * and activates the account's isolated workspace.
     */
    suspend fun handleOAuthRedirect(rawUri: String): Boolean = mutex.withLock {
        val parsed = AccountOAuthPkce.parseRedirectUri(rawUri, oauthConfig.redirectUri)
            ?: return@withLock false

        val pending = synchronized(this@AccountManager) {
            val current = pendingAuth ?: repository.loadPendingAuth()
            pendingAuth = null
            current
        }
        repository.savePendingAuth(null)

        if (pending == null) {
            publishState(isSigningIn = false, lastError = "No active sign-in request was found.")
            return@withLock false
        }
        if (nowMs() - pending.createdAtMs > PENDING_AUTH_TTL_MS) {
            publishState(isSigningIn = false, lastError = "Sign-in session expired. Please try again.")
            return@withLock false
        }
        if (parsed.state != pending.state) {
            publishState(isSigningIn = false, lastError = "Sign-in security check (state) did not match.")
            return@withLock false
        }
        if (parsed.error != null) {
            val message = if (parsed.error == "access_denied") {
                "Sign-in was cancelled."
            } else {
                parsed.errorDescription ?: "Sign-in failed (${parsed.error})."
            }
            publishState(isSigningIn = false, lastError = message)
            return@withLock false
        }
        val code = parsed.code
        if (code.isNullOrBlank()) {
            publishState(isSigningIn = false, lastError = "Authorization code was missing from redirect.")
            return@withLock false
        }

        return@withLock try {
            val (tokenResponse, profile) = withContext(ioDispatcher) {
                val tokens = oauthTransport.exchangeCode(
                    config = oauthConfig,
                    code = code,
                    codeVerifier = pending.codeVerifier,
                    redirectUri = pending.redirectUri,
                )
                val resolvedProfile = runCatching {
                    oauthTransport.fetchUserProfile(oauthConfig, tokens.accessToken)
                }.getOrElse { fetchErr ->
                    tokens.idToken?.let(AccountOAuthPkce::parseIdTokenClaims) ?: throw fetchErr
                }
                tokens to resolvedProfile
            }

            val timestamp = nowMs()
            val expiresAtMs = timestamp + tokenResponse.expiresInSec * 1000L
            synchronized(this@AccountManager) {
                val existingIdx = records.indexOfFirst { it.profile.id == profile.sub }
                val existing = if (existingIdx >= 0) records[existingIdx] else null
                val nextProfile = AccountProfile(
                    id = profile.sub,
                    displayName = profile.displayName,
                    email = profile.email.ifBlank { existing?.profile?.email },
                    avatarUrl = profile.avatarUrl ?: existing?.profile?.avatarUrl,
                    isGuest = false,
                    addedAtMs = existing?.profile?.addedAtMs ?: timestamp,
                )
                val nextRecord = StoredAccountRecord(
                    profile = nextProfile,
                    accessToken = tokenResponse.accessToken,
                    refreshToken = tokenResponse.refreshToken ?: existing?.refreshToken,
                    idToken = tokenResponse.idToken ?: existing?.idToken,
                    expiresAtMs = expiresAtMs,
                )
                if (existingIdx >= 0) {
                    records[existingIdx] = nextRecord
                } else {
                    records.add(nextRecord)
                }
                currentActiveId = nextProfile.id
                repository.saveSession(StoredAccountSession(currentActiveId, records.toList()))
            }
            publishState(
                isSigningIn = false,
                setupNotice = null,
                lastError = null,
                statusMessage = null,
                notifyWorkspace = true,
            )
            true
        } catch (e: Exception) {
            publishState(
                isSigningIn = false,
                lastError = e.message ?: "Could not complete Google Sign-In.",
            )
            false
        }
    }

    override fun switchAccount(accountId: String) {
        val changed: Boolean
        synchronized(this) {
            val targetId = if (accountId == LOCAL_GUEST_ACCOUNT_ID) {
                LOCAL_GUEST_ACCOUNT_ID
            } else {
                records.firstOrNull { it.profile.id == accountId }?.profile?.id ?: return
            }
            changed = currentActiveId != targetId
            currentActiveId = targetId
            repository.saveSession(StoredAccountSession(currentActiveId, records.toList()))
        }
        publishState(
            setupNotice = null,
            lastError = null,
            statusMessage = null,
            notifyWorkspace = changed,
        )
    }

    override fun signOut() {
        val active = synchronized(this) { currentActiveId }
        if (active != LOCAL_GUEST_ACCOUNT_ID) {
            signOutAccount(active)
        }
    }

    override fun signOutAccount(accountId: String) {
        if (accountId == LOCAL_GUEST_ACCOUNT_ID) return
        val removed: StoredAccountRecord?
        val activeChanged: Boolean
        synchronized(this) {
            val idx = records.indexOfFirst { it.profile.id == accountId }
            if (idx < 0) return
            removed = records.removeAt(idx)
            if (currentActiveId == accountId) {
                currentActiveId = records.firstOrNull()?.profile?.id ?: LOCAL_GUEST_ACCOUNT_ID
                activeChanged = true
            } else {
                activeChanged = false
            }
            repository.saveSession(StoredAccountSession(currentActiveId, records.toList()))
        }
        publishState(
            lastError = null,
            statusMessage = null,
            notifyWorkspace = activeChanged,
        )
        val tokenToRevoke = removed.refreshToken ?: removed.accessToken
        if (tokenToRevoke.isNotBlank()) {
            scope.launch(ioDispatcher) {
                runCatching { oauthTransport.revokeToken(oauthConfig, tokenToRevoke) }
            }
        }
    }

    override fun refreshActiveSession() {
        scope.launch {
            refreshActiveSessionNow()
        }
    }

    suspend fun refreshActiveSessionNow(force: Boolean = false): Boolean = mutex.withLock {
        val record = synchronized(this@AccountManager) {
            if (currentActiveId == LOCAL_GUEST_ACCOUNT_ID) return@withLock false
            records.firstOrNull { it.profile.id == currentActiveId } ?: return@withLock false
        }
        if (!force && !record.isExpired(nowMs())) return@withLock true
        val refreshToken = record.refreshToken ?: return@withLock false
        return@withLock try {
            val refreshed = withContext(ioDispatcher) {
                oauthTransport.refreshToken(oauthConfig, refreshToken)
            }
            val updatedProfile = runCatching {
                withContext(ioDispatcher) { oauthTransport.fetchUserProfile(oauthConfig, refreshed.accessToken) }
            }.getOrNull() ?: refreshed.idToken?.let(AccountOAuthPkce::parseIdTokenClaims)
            val timestamp = nowMs()
            synchronized(this@AccountManager) {
                val idx = records.indexOfFirst { it.profile.id == record.profile.id }
                if (idx >= 0) {
                    val existing = records[idx]
                    val nextProfile = if (updatedProfile != null && updatedProfile.sub == existing.profile.id) {
                        existing.profile.copy(
                            displayName = updatedProfile.displayName.ifBlank { existing.profile.displayName },
                            email = updatedProfile.email.ifBlank { existing.profile.email },
                            avatarUrl = updatedProfile.avatarUrl ?: existing.profile.avatarUrl,
                        )
                    } else {
                        existing.profile
                    }
                    records[idx] = existing.copy(
                        profile = nextProfile,
                        accessToken = refreshed.accessToken,
                        refreshToken = refreshed.refreshToken ?: existing.refreshToken,
                        idToken = refreshed.idToken ?: existing.idToken,
                        expiresAtMs = timestamp + refreshed.expiresInSec * 1000L,
                    )
                    repository.saveSession(StoredAccountSession(currentActiveId, records.toList()))
                }
            }
            publishState(lastError = null)
            true
        } catch (e: OAuthException) {
            if (e.errorCode == "invalid_grant") {
                publishState(lastError = "Session expired for ${record.profile.email ?: record.profile.displayName}. Please sign in again.")
            }
            false
        } catch (_: Exception) {
            false
        }
    }

    /**
     * Phase 3 integration hook: returns a valid OAuth access token for [accountId],
     * refreshing automatically if expired.
     */
    suspend fun ensureFreshAccessToken(accountId: String = activeAccountId.value): String? {
        if (accountId == LOCAL_GUEST_ACCOUNT_ID) return null
        val record = synchronized(this) { records.firstOrNull { it.profile.id == accountId } } ?: return null
        if (!record.isExpired(nowMs())) return record.accessToken
        if (accountId == activeAccountId.value && refreshActiveSessionNow(force = true)) {
            return currentAccessToken(accountId)
        }
        return null
    }

    fun currentAccessToken(accountId: String = activeAccountId.value): String? = synchronized(this) {
        records.firstOrNull { it.profile.id == accountId }?.accessToken
    }

    override fun importLocalWorkspaceToAccount(accountId: String) {
        if (accountId == LOCAL_GUEST_ACCOUNT_ID) return
        scope.launch {
            val result = withContext(ioDispatcher) {
                WorkspaceMigrator.importLocalWorkspaceToAccount(baseFilesDir, accountId)
            }
            val msg = if (result.projectsCopied + result.presetsCopied > 0) {
                "Copied ${result.projectsCopied} project(s) and ${result.presetsCopied} preset(s) to this account."
            } else {
                "All local projects and presets are already in this account."
            }
            publishState(statusMessage = msg, notifyWorkspace = true)
        }
    }

    fun hasPendingAuth(state: String? = null): Boolean = synchronized(this) {
        val current = pendingAuth ?: repository.loadPendingAuth() ?: return@synchronized false
        if (nowMs() - current.createdAtMs > PENDING_AUTH_TTL_MS) return@synchronized false
        state == null || current.state == state
    }

    fun cancelPendingSignInIfActive() {
        val hadPending = synchronized(this) {
            val wasPending = pendingAuth != null || mutableState.value.isSigningIn
            pendingAuth = null
            wasPending
        }
        if (hadPending) {
            repository.savePendingAuth(null)
            publishState(isSigningIn = false)
        }
    }

    override fun clearNotice() {
        publishState(setupNotice = null, lastError = null, statusMessage = null)
    }

    fun refreshWorkspaceFacts() {
        publishState()
    }

    private fun publishState(
        isSigningIn: Boolean = mutableState.value.isSigningIn,
        setupNotice: String? = mutableState.value.setupNotice,
        lastError: String? = mutableState.value.lastError,
        statusMessage: String? = mutableState.value.statusMessage,
        notifyWorkspace: Boolean = false,
    ) {
        val snapshotRecords: List<StoredAccountRecord>
        val activeId: String
        synchronized(this) {
            snapshotRecords = records.toList()
            activeId = currentActiveId
        }
        val profiles = snapshotRecords.map { it.profile }
        val activeProfile = if (activeId == LOCAL_GUEST_ACCOUNT_ID) {
            null
        } else {
            profiles.firstOrNull { it.id == activeId }
        }
        val resolvedActiveId = activeProfile?.id ?: LOCAL_GUEST_ACCOUNT_ID
        val namespace = WorkspacePaths.namespaceForAccount(resolvedActiveId)
        val guestHasContent = runCatching { WorkspaceMigrator.hasGuestContent(baseFilesDir) }.getOrDefault(false)

        AccountWorkspace.setNamespace(namespace)
        mutableActiveAccountId.value = resolvedActiveId
        mutableWorkspaceNamespace.value = namespace
        mutableState.value = AccountData(
            activeAccountId = resolvedActiveId,
            accounts = profiles,
            signedIn = activeProfile != null,
            activeAccount = activeProfile,
            availableAccounts = profiles,
            isSigningIn = isSigningIn,
            setupNotice = setupNotice,
            lastError = lastError,
            guestHasProjects = guestHasContent,
            canImportLocalToActive = activeProfile != null && guestHasContent,
            statusMessage = statusMessage,
        )
        if (notifyWorkspace) {
            onWorkspaceChanged(namespace)
        }
    }

    companion object {
        private const val PENDING_AUTH_TTL_MS = AccountOAuthConfig.PENDING_AUTH_TTL_MS

        internal fun buildSetupNotice(config: AccountOAuthConfig): String =
            "Google Sign-In is not configured yet. Set ${AccountOAuthConfig.CLIENT_ID_PROPERTY} in " +
                "local.properties or gradle.properties and register redirect URI ${config.redirectUri} in Google Cloud Console."
    }
}
