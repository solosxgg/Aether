package app.absentmotion.cloud

import app.absentmotion.account.AccountOAuthConfig
import app.absentmotion.account.AccountOAuthPkce
import app.absentmotion.account.AccountOAuthTransport
import app.absentmotion.account.HttpAccountOAuthClient
import app.absentmotion.library.LOCAL_GUEST_ACCOUNT_ID
import app.absentmotion.library.WorkspacePaths
import app.absentmotion.ui.home.CloudSyncData
import app.absentmotion.ui.home.CloudSyncPhase
import app.absentmotion.ui.home.CloudSyncSettings
import app.absentmotion.ui.home.CloudSyncState
import app.absentmotion.ui.home.RemoteBackupCatalog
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
 * Coordinates decoupled multi-Google-Drive accounts, encrypted per-workspace storage,
 * smart SHA-256 cloud backup, and remote project/preset/font restore.
 */
class CloudDriveManager(
    baseFilesDir: File,
    private val repository: CloudDriveRepository,
    private val oauthConfig: AccountOAuthConfig,
    private val oauthTransport: AccountOAuthTransport = HttpAccountOAuthClient(),
    private val driveClient: DriveRemoteClient = HttpGoogleDriveClient(),
    private val launchAuthUrl: (String) -> Boolean,
    private val isUnmeteredNetwork: () -> Boolean = { true },
    private val onWorkspaceRestored: () -> Unit = {},
    private val ioDispatcher: CoroutineDispatcher = Dispatchers.IO,
    private val nowMs: () -> Long = System::currentTimeMillis,
    private val scope: CoroutineScope = CoroutineScope(SupervisorJob() + ioDispatcher),
) : CloudSyncState {
    private val mutex = Mutex()
    private val syncEngine = CloudSyncEngine(
        baseFilesDir = baseFilesDir,
        driveClient = driveClient,
        refreshDriveToken = ::refreshDriveTokenSync,
        isUnmeteredNetwork = isUnmeteredNetwork,
        nowMs = nowMs,
    )

    private var activeWorkspace: String = LOCAL_GUEST_ACCOUNT_ID
    private var activeRecord: CloudDriveWorkspaceRecord = CloudDriveWorkspaceRecord()
    private var pendingAuth: PendingDriveAuthSession? = null
    private var activeAccountDisplayName: String? = null

    private val mutableState = MutableStateFlow(CloudSyncData())
    override val state: StateFlow<CloudSyncData> = mutableState.asStateFlow()

    fun restoreSession(workspaceNamespace: String = LOCAL_GUEST_ACCOUNT_ID, accountDisplayName: String? = null) {
        val normalized = WorkspacePaths.normalizeNamespace(workspaceNamespace)
        val loaded = repository.loadWorkspace(normalized)
        val storedPending = repository.loadPendingAuth()
        synchronized(this) {
            activeWorkspace = normalized
            activeRecord = loaded
            activeAccountDisplayName = accountDisplayName
            if (storedPending != null && nowMs() - storedPending.auth.createdAtMs <= AccountOAuthConfig.PENDING_AUTH_TTL_MS) {
                pendingAuth = storedPending
            } else if (storedPending != null) {
                repository.savePendingAuth(null)
            }
        }
        publishState(lastError = null, setupNotice = null, statusMessage = null, quotaExceeded = false)
    }

    fun setWorkspaceNamespace(workspaceNamespace: String, accountDisplayName: String? = null) {
        val normalized = WorkspacePaths.normalizeNamespace(workspaceNamespace)
        val changed = synchronized(this) {
            activeAccountDisplayName = accountDisplayName
            if (activeWorkspace == normalized) {
                false
            } else {
                activeWorkspace = normalized
                activeRecord = repository.loadWorkspace(normalized)
                true
            }
        }
        if (changed) {
            publishState(
                lastError = null,
                setupNotice = null,
                statusMessage = null,
                quotaExceeded = false,
                remoteCatalog = null,
            )
        }
    }

    override fun openSetup() = linkDrive()

    override fun linkDrive() {
        if (!oauthConfig.isConfigured) {
            publishState(
                setupNotice = buildDriveSetupNotice(oauthConfig),
                lastError = null,
            )
            return
        }
        val session = AccountOAuthPkce.newPendingSession(
            config = oauthConfig,
            addAnother = true,
            nowMs = nowMs(),
            scope = AccountOAuthConfig.SCOPE_DRIVE_FILE,
            prompt = "select_account consent",
            statePrefix = AccountOAuthConfig.STATE_PREFIX_DRIVE,
        )
        val targetNs = synchronized(this) { activeWorkspace }
        val pendingDrive = PendingDriveAuthSession(auth = session, targetWorkspaceNamespace = targetNs)
        synchronized(this) {
            pendingAuth = pendingDrive
        }
        repository.savePendingAuth(pendingDrive)
        publishState(isLinkingDrive = true, setupNotice = null, lastError = null, statusMessage = null)

        val authUrl = AccountOAuthPkce.buildAuthorizationUrl(oauthConfig, session)
        val launched = runCatching { launchAuthUrl(authUrl) }.getOrDefault(false)
        if (!launched) {
            synchronized(this) { pendingAuth = null }
            repository.savePendingAuth(null)
            publishState(
                isLinkingDrive = false,
                lastError = "No web browser is available on this device to link Google Drive.",
            )
        }
    }

    fun hasPendingAuth(state: String? = null): Boolean = synchronized(this) {
        val current = pendingAuth ?: repository.loadPendingAuth() ?: return@synchronized false
        if (nowMs() - current.auth.createdAtMs > AccountOAuthConfig.PENDING_AUTH_TTL_MS) return@synchronized false
        state == null || current.auth.state == state
    }

    fun cancelPendingLinkIfActive() {
        val hadPending = synchronized(this) {
            val wasPending = pendingAuth != null || mutableState.value.isLinkingDrive
            pendingAuth = null
            wasPending
        }
        if (hadPending) {
            repository.savePendingAuth(null)
            publishState(isLinkingDrive = false)
        }
    }

    suspend fun handleOAuthRedirect(rawUri: String): Boolean = mutex.withLock {
        val parsed = AccountOAuthPkce.parseRedirectUri(rawUri, oauthConfig.redirectUri)
            ?: return@withLock false

        val pending = synchronized(this@CloudDriveManager) {
            val current = pendingAuth ?: repository.loadPendingAuth()
            pendingAuth = null
            current
        }
        repository.savePendingAuth(null)

        if (pending == null) {
            publishState(isLinkingDrive = false, lastError = "No active Google Drive linking request was found.")
            return@withLock false
        }
        if (nowMs() - pending.auth.createdAtMs > AccountOAuthConfig.PENDING_AUTH_TTL_MS) {
            publishState(isLinkingDrive = false, lastError = "Drive linking session expired. Please try again.")
            return@withLock false
        }
        if (parsed.state != pending.auth.state) {
            publishState(isLinkingDrive = false, lastError = "Drive linking security check (state) did not match.")
            return@withLock false
        }
        if (parsed.error != null) {
            val message = if (parsed.error == "access_denied") {
                "Google Drive linking was cancelled."
            } else {
                parsed.errorDescription ?: "Google Drive linking failed (${parsed.error})."
            }
            publishState(isLinkingDrive = false, lastError = message)
            return@withLock false
        }
        val code = parsed.code
        if (code.isNullOrBlank()) {
            publishState(isLinkingDrive = false, lastError = "Authorization code was missing from Drive redirect.")
            return@withLock false
        }

        return@withLock try {
            val (tokens, profile, quota, rootId) = withContext(ioDispatcher) {
                val tokenResp = oauthTransport.exchangeCode(
                    config = oauthConfig,
                    code = code,
                    codeVerifier = pending.auth.codeVerifier,
                    redirectUri = pending.auth.redirectUri,
                )
                val userProfile = runCatching {
                    oauthTransport.fetchUserProfile(oauthConfig, tokenResp.accessToken)
                }.getOrElse { fetchErr ->
                    tokenResp.idToken?.let(AccountOAuthPkce::parseIdTokenClaims) ?: throw fetchErr
                }
                val quotaInfo = runCatching {
                    driveClient.getStorageQuota(tokenResp.accessToken)
                }.getOrNull()
                val hierarchy = runCatching {
                    driveClient.ensureAetherFolderHierarchy(tokenResp.accessToken)
                }.getOrNull()
                Quad(tokenResp, userProfile, quotaInfo, hierarchy?.rootId)
            }

            val timestamp = nowMs()
            val expiresAtMs = timestamp + tokens.expiresInSec * 1000L
            synchronized(this@CloudDriveManager) {
                val targetNs = pending.targetWorkspaceNamespace
                val currentRecord = if (targetNs == activeWorkspace) {
                    activeRecord
                } else {
                    repository.loadWorkspace(targetNs)
                }
                val updatedDrives = currentRecord.drives.toMutableList()
                val existingIdx = updatedDrives.indexOfFirst { it.driveId == profile.sub }
                val existing = if (existingIdx >= 0) updatedDrives[existingIdx] else null
                val wasEmpty = updatedDrives.isEmpty()

                val nextDrive = LinkedDriveAccount(
                    driveId = profile.sub,
                    email = profile.email.ifBlank { quota?.email ?: existing?.email.orEmpty() },
                    displayName = profile.displayName.ifBlank { quota?.displayName ?: existing?.displayName ?: "Google Drive" },
                    avatarUrl = profile.avatarUrl ?: quota?.avatarUrl ?: existing?.avatarUrl,
                    accessToken = tokens.accessToken,
                    refreshToken = tokens.refreshToken ?: existing?.refreshToken,
                    expiresAtMs = expiresAtMs,
                    storageUsedBytes = quota?.usedBytes ?: existing?.storageUsedBytes ?: 0L,
                    storageLimitBytes = quota?.limitBytes ?: existing?.storageLimitBytes ?: 0L,
                    rootFolderId = rootId ?: existing?.rootFolderId,
                    isDefault = existing?.isDefault ?: wasEmpty,
                    lastSyncedAtMs = existing?.lastSyncedAtMs,
                )
                if (existingIdx >= 0) {
                    updatedDrives[existingIdx] = nextDrive
                } else {
                    updatedDrives.add(nextDrive)
                }

                val nextSettings = if (wasEmpty && !currentRecord.autoBackupConfigured) {
                    currentRecord.settings.copy(autoBackupEnabled = true)
                } else {
                    currentRecord.settings
                }
                val nextRecord = currentRecord.copy(
                    drives = updatedDrives,
                    settings = nextSettings,
                ).normalized()
                repository.saveWorkspace(targetNs, nextRecord)
                if (targetNs == activeWorkspace) {
                    activeRecord = nextRecord
                }
            }
            publishState(
                isLinkingDrive = false,
                setupNotice = null,
                lastError = null,
                quotaExceeded = false,
                statusMessage = "Linked ${profile.email.ifBlank { profile.displayName }} for backup.",
            )
            true
        } catch (e: Exception) {
            publishState(
                isLinkingDrive = false,
                lastError = e.message ?: "Could not link Google Drive.",
            )
            false
        }
    }

    override fun unlinkDrive(driveId: String) {
        val removed: LinkedDriveAccount? = synchronized(this) {
            val idx = activeRecord.drives.indexOfFirst { it.driveId == driveId }
            if (idx < 0) return@synchronized null
            val list = activeRecord.drives.toMutableList()
            val gone = list.removeAt(idx)
            val nextRecord = activeRecord.copy(drives = list).normalized()
            activeRecord = nextRecord
            repository.saveWorkspace(activeWorkspace, nextRecord)
            gone
        }
        if (removed != null) {
            val catalog = mutableState.value.remoteCatalog?.takeUnless { it.driveId == driveId }
            publishState(
                lastError = null,
                quotaExceeded = false,
                statusMessage = "Unlinked ${removed.email.ifBlank { removed.displayName }}. Cloud files remain intact on Drive.",
                remoteCatalog = catalog,
            )
            val tokenToRevoke = removed.refreshToken ?: removed.accessToken
            if (tokenToRevoke.isNotBlank()) {
                scope.launch(ioDispatcher) {
                    runCatching { oauthTransport.revokeToken(oauthConfig, tokenToRevoke) }
                }
            }
        }
    }

    override fun setDefaultDrive(driveId: String) {
        val updated = synchronized(this) {
            if (activeRecord.drives.none { it.driveId == driveId }) return@synchronized false
            val nextDrives = activeRecord.drives.map { it.copy(isDefault = it.driveId == driveId) }
            val nextRecord = activeRecord.copy(drives = nextDrives).normalized()
            activeRecord = nextRecord
            repository.saveWorkspace(activeWorkspace, nextRecord)
            true
        }
        if (updated) {
            publishState(lastError = null, quotaExceeded = false, statusMessage = null)
        }
    }

    override fun updateSettings(settings: CloudSyncSettings) {
        synchronized(this) {
            val nextRecord = activeRecord.copy(
                settings = settings,
                autoBackupConfigured = true,
            ).normalized()
            activeRecord = nextRecord
            repository.saveWorkspace(activeWorkspace, nextRecord)
        }
        publishState(lastError = null, statusMessage = null)
    }

    override fun triggerSync() {
        scope.launch {
            backupNow()
        }
    }

    fun triggerAutoBackupIfEnabled() {
        val shouldRun = synchronized(this) {
            activeRecord.drives.isNotEmpty() &&
                activeRecord.settings.autoBackupEnabled &&
                (!activeRecord.settings.wifiOnly || isUnmeteredNetwork()) &&
                mutableState.value.phase != CloudSyncPhase.Syncing
        }
        if (shouldRun) {
            triggerSync()
        }
    }

    suspend fun backupNow(driveId: String? = null): Boolean = mutex.withLock {
        val (workspace, recordSnapshot, targetDrive, accountName) = synchronized(this@CloudDriveManager) {
            val drive = resolveDrive(activeRecord, driveId)
            Quad(activeWorkspace, activeRecord, drive, activeAccountDisplayName)
        }
        if (targetDrive == null) {
            publishState(
                lastError = "Link a Google Drive account first to start backing up.",
            )
            return@withLock false
        }

        publishState(
            phaseOverride = CloudSyncPhase.Syncing,
            lastError = null,
            quotaExceeded = false,
            statusMessage = null,
            currentFileIndex = 0,
            totalFiles = 0,
            progressFraction = 0f,
            currentItemLabel = null,
        )

        return@withLock try {
            val result = withContext(ioDispatcher) {
                syncEngine.backupWorkspace(
                    drive = targetDrive,
                    workspaceNamespace = workspace,
                    settings = recordSnapshot.settings,
                    accountDisplayName = accountName,
                ) { progress ->
                    publishState(
                        phaseOverride = CloudSyncPhase.Syncing,
                        currentFileIndex = progress.currentFileIndex,
                        totalFiles = progress.totalFiles,
                        progressFraction = progress.progressFraction,
                        currentItemLabel = progress.currentItemLabel,
                    )
                }
            }
            persistUpdatedDrive(workspace, result.updatedDrive)
            val summaryMsg = if (result.uploadedCount > 0) {
                "Backed up ${result.uploadedCount} file(s) (${result.skippedCount} unchanged)."
            } else {
                "Everything is already up to date on Google Drive."
            }
            publishState(
                phaseOverride = null,
                lastError = null,
                quotaExceeded = false,
                statusMessage = summaryMsg,
                currentFileIndex = 0,
                totalFiles = 0,
                progressFraction = 1f,
                currentItemLabel = null,
            )
            true
        } catch (e: DriveQuotaExceededException) {
            publishState(
                phaseOverride = CloudSyncPhase.Error,
                lastError = e.message,
                quotaExceeded = true,
                currentFileIndex = 0,
                totalFiles = 0,
                progressFraction = 0f,
                currentItemLabel = null,
            )
            false
        } catch (e: Exception) {
            publishState(
                phaseOverride = CloudSyncPhase.Error,
                lastError = e.message ?: "Google Drive backup failed.",
                quotaExceeded = false,
                currentFileIndex = 0,
                totalFiles = 0,
                progressFraction = 0f,
                currentItemLabel = null,
            )
            false
        }
    }

    override fun scanBackups(driveId: String?) {
        scope.launch {
            scanBackupsNow(driveId)
        }
    }

    suspend fun scanBackupsNow(driveId: String? = null): RemoteBackupCatalog? = mutex.withLock {
        val (workspace, targetDrive) = synchronized(this@CloudDriveManager) {
            activeWorkspace to resolveDrive(activeRecord, driveId)
        }
        if (targetDrive == null) {
            publishState(lastError = "Link a Google Drive account first to browse backups.")
            return@withLock null
        }
        publishState(isScanningBackups = true, lastError = null)
        return@withLock try {
            val (catalog, updatedDrive) = withContext(ioDispatcher) {
                syncEngine.scanRemoteBackups(targetDrive, workspace)
            }
            persistUpdatedDrive(workspace, updatedDrive)
            publishState(
                isScanningBackups = false,
                lastError = null,
                remoteCatalog = catalog,
            )
            catalog
        } catch (e: Exception) {
            publishState(
                isScanningBackups = false,
                lastError = e.message ?: "Could not scan Google Drive backups.",
            )
            null
        }
    }

    override fun restoreProject(driveId: String, projectId: String) {
        scope.launch {
            restoreNow(driveId = driveId, projectIds = setOf(projectId), includePresetsAndFonts = false)
        }
    }

    override fun restoreAll(driveId: String) {
        scope.launch {
            restoreNow(driveId = driveId, projectIds = null, includePresetsAndFonts = true)
        }
    }

    suspend fun restoreNow(
        driveId: String? = null,
        projectIds: Set<String>? = null,
        includePresetsAndFonts: Boolean = (projectIds == null),
    ): Boolean = mutex.withLock {
        val (workspace, targetDrive) = synchronized(this@CloudDriveManager) {
            activeWorkspace to resolveDrive(activeRecord, driveId)
        }
        if (targetDrive == null) {
            publishState(lastError = "Selected Google Drive is no longer linked.")
            return@withLock false
        }
        publishState(
            phaseOverride = CloudSyncPhase.Syncing,
            isRestoring = true,
            lastError = null,
            statusMessage = null,
            currentFileIndex = 0,
            totalFiles = 0,
            progressFraction = 0f,
            currentItemLabel = null,
        )
        return@withLock try {
            val result = withContext(ioDispatcher) {
                syncEngine.restoreFromDrive(
                    drive = targetDrive,
                    workspaceNamespace = workspace,
                    projectIds = projectIds,
                    includePresetsAndFonts = includePresetsAndFonts,
                ) { progress ->
                    publishState(
                        phaseOverride = CloudSyncPhase.Syncing,
                        isRestoring = true,
                        currentFileIndex = progress.currentFileIndex,
                        totalFiles = progress.totalFiles,
                        progressFraction = progress.progressFraction,
                        currentItemLabel = progress.currentItemLabel,
                    )
                }
            }
            persistUpdatedDrive(workspace, result.updatedDrive)
            val refreshedCatalog = runCatching {
                withContext(ioDispatcher) { syncEngine.scanRemoteBackups(result.updatedDrive, workspace).first }
            }.getOrNull()
            val msg = "Restored ${result.projectsRestored} project(s), ${result.presetsRestored} preset(s), and ${result.fontsRestored} font(s)."
            publishState(
                phaseOverride = null,
                isRestoring = false,
                lastError = null,
                statusMessage = msg,
                currentFileIndex = 0,
                totalFiles = 0,
                progressFraction = 1f,
                currentItemLabel = null,
                remoteCatalog = refreshedCatalog ?: mutableState.value.remoteCatalog,
                incrementRestoreRevision = true,
            )
            onWorkspaceRestored()
            true
        } catch (e: Exception) {
            publishState(
                phaseOverride = CloudSyncPhase.Error,
                isRestoring = false,
                lastError = e.message ?: "Restore from Google Drive failed.",
                currentFileIndex = 0,
                totalFiles = 0,
                progressFraction = 0f,
                currentItemLabel = null,
            )
            false
        }
    }

    override fun clearNotice() {
        publishState(setupNotice = null, lastError = null, statusMessage = null, quotaExceeded = false)
    }

    private fun refreshDriveTokenSync(drive: LinkedDriveAccount): LinkedDriveAccount? {
        val refreshToken = drive.refreshToken?.takeIf { it.isNotBlank() } ?: return null
        val refreshed = runCatching { oauthTransport.refreshToken(oauthConfig, refreshToken) }.getOrNull() ?: return null
        val updated = drive.copy(
            accessToken = refreshed.accessToken,
            refreshToken = refreshed.refreshToken ?: drive.refreshToken,
            expiresAtMs = nowMs() + refreshed.expiresInSec * 1000L,
        )
        val workspace = synchronized(this) { activeWorkspace }
        persistUpdatedDrive(workspace, updated)
        return updated
    }

    private fun persistUpdatedDrive(workspaceNamespace: String, updated: LinkedDriveAccount) {
        synchronized(this) {
            val current = if (workspaceNamespace == activeWorkspace) activeRecord else repository.loadWorkspace(workspaceNamespace)
            val idx = current.drives.indexOfFirst { it.driveId == updated.driveId }
            if (idx < 0) return
            val nextDrives = current.drives.toMutableList().apply { this[idx] = updated.copy(isDefault = current.drives[idx].isDefault) }
            val nextRecord = current.copy(drives = nextDrives).normalized()
            repository.saveWorkspace(workspaceNamespace, nextRecord)
            if (workspaceNamespace == activeWorkspace) {
                activeRecord = nextRecord
            }
        }
    }

    private fun resolveDrive(record: CloudDriveWorkspaceRecord, driveId: String?): LinkedDriveAccount? =
        if (driveId != null) record.drives.firstOrNull { it.driveId == driveId }
        else record.drives.firstOrNull { it.isDefault } ?: record.drives.firstOrNull()

    private fun publishState(
        phaseOverride: CloudSyncPhase? = null,
        isLinkingDrive: Boolean = mutableState.value.isLinkingDrive,
        setupNotice: String? = mutableState.value.setupNotice,
        lastError: String? = mutableState.value.lastError,
        statusMessage: String? = mutableState.value.statusMessage,
        currentFileIndex: Int = mutableState.value.currentFileIndex,
        totalFiles: Int = mutableState.value.totalFiles,
        progressFraction: Float = mutableState.value.progressFraction,
        currentItemLabel: String? = mutableState.value.currentItemLabel,
        quotaExceeded: Boolean = mutableState.value.quotaExceeded,
        isScanningBackups: Boolean = mutableState.value.isScanningBackups,
        isRestoring: Boolean = mutableState.value.isRestoring,
        remoteCatalog: RemoteBackupCatalog? = mutableState.value.remoteCatalog,
        incrementRestoreRevision: Boolean = false,
    ) {
        val snapshot = synchronized(this) { activeRecord }
        val defaultDrive = snapshot.drives.firstOrNull { it.isDefault } ?: snapshot.drives.firstOrNull()
        val computedPhase = when {
            phaseOverride != null -> phaseOverride
            snapshot.drives.isEmpty() -> CloudSyncPhase.Disconnected
            lastError != null -> CloudSyncPhase.Error
            else -> CloudSyncPhase.Synced
        }
        val nextRev = mutableState.value.restoreRevision + if (incrementRestoreRevision) 1 else 0
        mutableState.value = CloudSyncData(
            phase = computedPhase,
            accountEmail = defaultDrive?.email,
            lastSyncedAtMs = defaultDrive?.lastSyncedAtMs ?: snapshot.drives.mapNotNull { it.lastSyncedAtMs }.maxOrNull(),
            pendingUploads = if (computedPhase == CloudSyncPhase.Syncing) (totalFiles - currentFileIndex).coerceAtLeast(0) else 0,
            lastError = lastError,
            setupNotice = setupNotice,
            statusMessage = statusMessage,
            isLinkingDrive = isLinkingDrive,
            drives = snapshot.drives.map { it.toSummary() },
            settings = snapshot.settings,
            currentFileIndex = currentFileIndex,
            totalFiles = totalFiles,
            progressFraction = progressFraction,
            currentItemLabel = currentItemLabel,
            quotaExceeded = quotaExceeded,
            isScanningBackups = isScanningBackups,
            isRestoring = isRestoring,
            remoteCatalog = remoteCatalog,
            restoreRevision = nextRev,
        )
    }

    private data class Quad<A, B, C, D>(val first: A, val second: B, val third: C, val fourth: D)

    companion object {
        internal fun buildDriveSetupNotice(config: AccountOAuthConfig): String =
            "Google Drive linking is not configured yet. Set ${AccountOAuthConfig.CLIENT_ID_PROPERTY} in " +
                "local.properties or gradle.properties and register redirect URI ${config.redirectUri} in Google Cloud Console."
    }
}
