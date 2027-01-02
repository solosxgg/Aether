package app.absentmotion.ui.home

import androidx.compose.runtime.staticCompositionLocalOf
import app.absentmotion.library.LOCAL_GUEST_ACCOUNT_ID
import app.absentmotion.library.ProjectInfo
import app.absentmotion.library.SavedPreset
import app.absentmotion.library.WorkspacePaths
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import java.time.Instant
import java.time.ZoneId
import java.time.format.DateTimeFormatter
import java.util.Locale

enum class McpConnectionPhase {
    Disconnected,
    Stopped,
    Listening,
    Connecting,
    Connected,
    Error;

    val isRunning: Boolean
        get() = this == Listening || this == Connecting || this == Connected
}

data class McpClientInfo(
    val id: String,
    val name: String,
    val remoteAddress: String,
    val transport: String,
    val connectedAtMs: Long,
)

data class McpActivityEntry(
    val id: Long,
    val timestampMs: Long,
    val toolName: String,
    val summary: String,
    val success: Boolean,
)

data class McpStatusState(
    val phase: McpConnectionPhase = McpConnectionPhase.Disconnected,
    val hostName: String? = null,
    val endpoint: String? = null,
    val mcpEndpoint: String? = null,
    val lanMode: Boolean = false,
    val requireTokenInLocalhost: Boolean = false,
    val pairingPin: String = "",
    val connectedClients: List<McpClientInfo> = emptyList(),
    val activityLog: List<McpActivityEntry> = emptyList(),
    val canUndoLastBatch: Boolean = false,
    val lastActionSummary: String? = null,
    val lastError: String? = null,
)

interface McpStatusProvider {
    val status: StateFlow<McpStatusState>
    fun connect()
    fun disconnect()
    fun setLanMode(enabled: Boolean) {}
    fun setRequireLocalhostToken(enabled: Boolean) {}
    fun regeneratePin() {}
    fun disconnectClient(clientId: String) {}
    fun undoLastBatch() {}
    fun buildClientConfigJson(): String {
        val st = status.value
        val url = st.mcpEndpoint ?: st.endpoint ?: "http://127.0.0.1:47821/mcp"
        return if (st.lanMode || st.requireTokenInLocalhost) {
            """
            {
              "mcpServers": {
                "aether-motion": {
                  "url": "$url",
                  "headers": {
                    "Authorization": "Bearer <PAIR_WITH_PIN_${st.pairingPin}>"
                  }
                }
              }
            }
            """.trimIndent()
        } else {
            """
            {
              "mcpServers": {
                "aether-motion": {
                  "url": "$url"
                }
              }
            }
            """.trimIndent()
        }
    }
}

val LocalMcpStatusProvider = staticCompositionLocalOf<McpStatusProvider?> { null }

class DefaultMcpStatusProvider(
    initial: McpStatusState = McpStatusState(),
    private val onConnectRequest: (() -> Unit)? = null,
    private val onDisconnectRequest: (() -> Unit)? = null,
) : McpStatusProvider {
    private val mutableStatus = MutableStateFlow(initial)
    override val status: StateFlow<McpStatusState> = mutableStatus.asStateFlow()

    override fun connect() {
        onConnectRequest?.invoke()
    }

    override fun disconnect() {
        onDisconnectRequest?.invoke()
        mutableStatus.value = McpStatusState(phase = McpConnectionPhase.Disconnected)
    }

    override fun setLanMode(enabled: Boolean) {
        mutableStatus.value = mutableStatus.value.copy(lanMode = enabled)
    }

    override fun setRequireLocalhostToken(enabled: Boolean) {
        mutableStatus.value = mutableStatus.value.copy(requireTokenInLocalhost = enabled)
    }
}

enum class CloudSyncPhase {
    Disconnected,
    Syncing,
    Synced,
    Error,
}

data class CloudDriveSummary(
    val driveId: String,
    val email: String,
    val displayName: String,
    val avatarUrl: String? = null,
    val storageUsedBytes: Long = 0L,
    val storageLimitBytes: Long = 0L,
    val isDefault: Boolean = false,
    val lastSyncedAtMs: Long? = null,
) {
    val storageAvailableBytes: Long
        get() = (storageLimitBytes - storageUsedBytes).coerceAtLeast(0L)
}

data class CloudSyncSettings(
    val autoBackupEnabled: Boolean = false,
    val wifiOnly: Boolean = true,
    val includeHeavyMedia: Boolean = false,
)

enum class RemoteProjectStatus {
    CloudOnly,
    NewerOnCloud,
    UpToDate,
}

data class RemoteBackupProject(
    val id: String,
    val title: String,
    val updatedAtMs: Long,
    val sizeBytes: Long,
    val status: RemoteProjectStatus,
    val fileCount: Int = 1,
)

data class RemoteBackupCatalog(
    val driveId: String,
    val driveEmail: String,
    val scannedAtMs: Long,
    val projects: List<RemoteBackupProject> = emptyList(),
    val presetsCount: Int = 0,
    val fontsCount: Int = 0,
    val totalSizeBytes: Long = 0L,
)

data class CloudSyncData(
    val phase: CloudSyncPhase = CloudSyncPhase.Disconnected,
    val accountEmail: String? = null,
    val lastSyncedAtMs: Long? = null,
    val pendingUploads: Int = 0,
    val lastError: String? = null,
    val setupNotice: String? = null,
    val statusMessage: String? = null,
    val isLinkingDrive: Boolean = false,
    val drives: List<CloudDriveSummary> = emptyList(),
    val settings: CloudSyncSettings = CloudSyncSettings(),
    val currentFileIndex: Int = 0,
    val totalFiles: Int = 0,
    val progressFraction: Float = 0f,
    val currentItemLabel: String? = null,
    val quotaExceeded: Boolean = false,
    val isScanningBackups: Boolean = false,
    val isRestoring: Boolean = false,
    val remoteCatalog: RemoteBackupCatalog? = null,
    val restoreRevision: Int = 0,
) {
    val defaultDrive: CloudDriveSummary?
        get() = drives.firstOrNull { it.isDefault } ?: drives.firstOrNull()
}

interface CloudSyncState {
    val state: StateFlow<CloudSyncData>
    fun triggerSync()
    fun openSetup()
    fun linkDrive() = openSetup()
    fun unlinkDrive(driveId: String) {}
    fun setDefaultDrive(driveId: String) {}
    fun updateSettings(settings: CloudSyncSettings) {}
    fun scanBackups(driveId: String? = null) {}
    fun restoreProject(driveId: String, projectId: String) {}
    fun restoreAll(driveId: String) {}
    fun clearNotice() {}
}

class DefaultCloudSyncState(
    initial: CloudSyncData = CloudSyncData(),
    private val onSyncRequest: (() -> Unit)? = null,
    private val onSetupRequest: (() -> Unit)? = null,
) : CloudSyncState {
    private val mutableState = MutableStateFlow(initial)
    override val state: StateFlow<CloudSyncData> = mutableState.asStateFlow()

    override fun triggerSync() {
        onSyncRequest?.invoke()
    }

    override fun openSetup() {
        onSetupRequest?.invoke()
    }
}

data class AccountProfile(
    val id: String,
    val displayName: String,
    val email: String? = null,
    val avatarUrl: String? = null,
    val isGuest: Boolean = id == LOCAL_GUEST_ACCOUNT_ID,
    val addedAtMs: Long = 0L,
    val initials: String = defaultAccountInitials(displayName),
)

data class AccountData(
    val activeAccountId: String = LOCAL_GUEST_ACCOUNT_ID,
    val accounts: List<AccountProfile> = emptyList(),
    val signedIn: Boolean = false,
    val activeAccount: AccountProfile? = null,
    val availableAccounts: List<AccountProfile> = accounts,
    val isSigningIn: Boolean = false,
    val setupNotice: String? = null,
    val lastError: String? = null,
    val guestHasProjects: Boolean = false,
    val canImportLocalToActive: Boolean = false,
    val statusMessage: String? = null,
) {
    val workspaceNamespace: String get() = WorkspacePaths.namespaceForAccount(activeAccountId)
}

interface AccountState {
    val state: StateFlow<AccountData>
    val activeAccountId: StateFlow<String>
    fun signIn() = signInWithGoogle(addAnother = false)
    fun signInWithGoogle(addAnother: Boolean = false)
    fun switchAccount(accountId: String)
    fun signOut()
    fun signOutAccount(accountId: String)
    fun refreshActiveSession()
    fun clearNotice() {}
    fun importLocalWorkspaceToAccount(accountId: String) {}
}

class DefaultAccountState(
    initial: AccountData = AccountData(),
    private val onSignInRequest: (() -> Unit)? = null,
    private val onSignOutRequest: (() -> Unit)? = null,
) : AccountState {
    private val normalizedInitial = normalize(initial)
    private val mutableState = MutableStateFlow(normalizedInitial)
    private val mutableActiveId = MutableStateFlow(normalizedInitial.activeAccountId)
    override val state: StateFlow<AccountData> = mutableState.asStateFlow()
    override val activeAccountId: StateFlow<String> = mutableActiveId.asStateFlow()

    override fun signIn() = signInWithGoogle(addAnother = false)

    override fun signInWithGoogle(addAnother: Boolean) {
        onSignInRequest?.invoke()
    }

    override fun switchAccount(accountId: String) {
        val current = mutableState.value
        if (accountId == LOCAL_GUEST_ACCOUNT_ID) {
            mutableState.value = current.copy(
                activeAccountId = LOCAL_GUEST_ACCOUNT_ID,
                signedIn = false,
                activeAccount = null,
            )
            mutableActiveId.value = LOCAL_GUEST_ACCOUNT_ID
            return
        }
        val list = current.accounts.ifEmpty { current.availableAccounts }
        val target = list.firstOrNull { it.id == accountId } ?: return
        mutableState.value = current.copy(
            activeAccountId = target.id,
            accounts = list,
            availableAccounts = list,
            signedIn = !target.isGuest,
            activeAccount = target.takeUnless { it.isGuest },
        )
        mutableActiveId.value = target.id
    }

    override fun signOut() {
        onSignOutRequest?.invoke()
        val current = mutableState.value
        val activeId = current.activeAccountId
        if (activeId != LOCAL_GUEST_ACCOUNT_ID) {
            signOutAccount(activeId)
        } else {
            mutableState.value = current.copy(
                activeAccountId = LOCAL_GUEST_ACCOUNT_ID,
                signedIn = false,
                activeAccount = null,
            )
            mutableActiveId.value = LOCAL_GUEST_ACCOUNT_ID
        }
    }

    override fun signOutAccount(accountId: String) {
        val current = mutableState.value
        val remaining = (current.accounts.ifEmpty { current.availableAccounts }).filterNot { it.id == accountId }
        val next = if (current.activeAccountId == accountId) remaining.firstOrNull() else current.activeAccount
        val nextId = next?.id ?: LOCAL_GUEST_ACCOUNT_ID
        mutableState.value = current.copy(
            activeAccountId = nextId,
            accounts = remaining,
            availableAccounts = remaining,
            signedIn = next != null && !next.isGuest,
            activeAccount = next?.takeUnless { it.isGuest },
        )
        mutableActiveId.value = nextId
    }

    override fun refreshActiveSession() {}

    private fun normalize(data: AccountData): AccountData {
        val list = data.accounts.ifEmpty { data.availableAccounts }
        val active = data.activeAccount
        val activeId = when {
            data.activeAccountId != LOCAL_GUEST_ACCOUNT_ID -> data.activeAccountId
            active != null -> active.id
            else -> LOCAL_GUEST_ACCOUNT_ID
        }
        return data.copy(
            activeAccountId = activeId,
            accounts = list,
            availableAccounts = list,
            signedIn = data.signedIn || (active != null && !active.isGuest),
        )
    }
}

internal fun defaultAccountInitials(displayName: String): String {
    val letters = displayName.trim().split(Regex("\\s+")).filter { it.isNotEmpty() }.take(2).mapNotNull { it.firstOrNull()?.uppercaseChar() }
    return letters.joinToString("").ifEmpty { "A" }
}

internal enum class ProjectSort(val settingValue: String) {
    LastEdited("date"),
    Name("name"),
    Duration("duration");

    companion object {
        fun fromSetting(value: String): ProjectSort = when (value) {
            Name.settingValue -> Name
            Duration.settingValue -> Duration
            else -> LastEdited
        }
    }
}

internal data class PresetSpotlightItem(
    val id: String,
    val title: String,
    val category: String,
    val subtitle: String,
    val badge: String,
    val savedPreset: SavedPreset? = null,
)

internal val DefaultSpotlightPresets: List<PresetSpotlightItem> = listOf(
    PresetSpotlightItem("spotlight-velocity", "Velocity Whip", "Time Remap", "Snappy ease-out speed ramp", "60fps"),
    PresetSpotlightItem("spotlight-shake", "RGB Glitch Shake", "Beat Sync", "Chromatic impact shake", "FX"),
    PresetSpotlightItem("spotlight-3d-extrude", "3D Extrude Glow", "Element 3D", "Bevel metal + soft rim", "3D"),
    PresetSpotlightItem("spotlight-zoom", "Smooth Zoom In", "Camera", "Expo curve punch-in", "Curve"),
    PresetSpotlightItem("spotlight-lyrics", "Lyric Bounce", "Text", "Staggered word pop", "Text"),
)

internal fun sortedProjectRows(list: List<ProjectInfo>, sort: ProjectSort, dates: DateTimeFormatter): List<ListRow> = when (sort) {
    ProjectSort.LastEdited -> listRows(list, byName = false, dates = dates)
    ProjectSort.Name -> listRows(list, byName = true, dates = dates)
    ProjectSort.Duration -> list.sortedWith(compareByDescending<ProjectInfo> { it.durationMs }.thenByDescending { it.modified }).map { ListRow.Card(it) }
}

internal fun formatRelativeTime(modifiedMs: Long, nowMs: Long = System.currentTimeMillis()): String {
    if (modifiedMs <= 0L) return ""
    val diffMs = (nowMs - modifiedMs).coerceAtLeast(0L)
    val mins = diffMs / 60_000L
    val hours = diffMs / 3_600_000L
    val days = diffMs / 86_400_000L
    return when {
        mins < 1L -> "Just now"
        mins < 60L -> "${mins}m ago"
        hours < 24L -> "${hours}h ago"
        days < 7L -> "${days}d ago"
        else -> Instant.ofEpochMilli(modifiedMs).atZone(ZoneId.systemDefault()).format(DateTimeFormatter.ofPattern("d MMM", Locale.ENGLISH))
    }
}
