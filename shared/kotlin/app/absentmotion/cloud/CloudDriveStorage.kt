package app.absentmotion.cloud

import app.absentmotion.account.AccountCipher
import app.absentmotion.account.PendingAuthSession
import app.absentmotion.account.nullableString
import app.absentmotion.account.writeEncryptedAtomically
import app.absentmotion.library.WorkspacePaths
import app.absentmotion.ui.home.CloudDriveSummary
import app.absentmotion.ui.home.CloudSyncSettings
import org.json.JSONArray
import org.json.JSONObject
import java.io.File

data class LinkedDriveAccount(
    val driveId: String,
    val email: String,
    val displayName: String,
    val avatarUrl: String? = null,
    val accessToken: String,
    val refreshToken: String? = null,
    val expiresAtMs: Long = 0L,
    val storageUsedBytes: Long = 0L,
    val storageLimitBytes: Long = 0L,
    val rootFolderId: String? = null,
    val isDefault: Boolean = false,
    val lastSyncedAtMs: Long? = null,
) {
    fun isExpired(nowMs: Long = System.currentTimeMillis(), leewayMs: Long = 60_000L): Boolean =
        expiresAtMs > 0L && nowMs + leewayMs >= expiresAtMs

    fun toSummary(): CloudDriveSummary = CloudDriveSummary(
        driveId = driveId,
        email = email,
        displayName = displayName,
        avatarUrl = avatarUrl,
        storageUsedBytes = storageUsedBytes,
        storageLimitBytes = storageLimitBytes,
        isDefault = isDefault,
        lastSyncedAtMs = lastSyncedAtMs,
    )

    fun toJson(): JSONObject = JSONObject()
        .put("driveId", driveId)
        .put("email", email)
        .put("displayName", displayName)
        .put("avatarUrl", avatarUrl)
        .put("accessToken", accessToken)
        .put("refreshToken", refreshToken)
        .put("expiresAtMs", expiresAtMs)
        .put("storageUsedBytes", storageUsedBytes)
        .put("storageLimitBytes", storageLimitBytes)
        .put("rootFolderId", rootFolderId)
        .put("isDefault", isDefault)
        .put("lastSyncedAtMs", lastSyncedAtMs)

    companion object {
        fun fromJson(obj: JSONObject): LinkedDriveAccount? {
            val driveId = obj.nullableString("driveId") ?: return null
            val email = obj.nullableString("email").orEmpty()
            val displayName = obj.nullableString("displayName") ?: email.ifBlank { "Google Drive" }
            val accessToken = obj.nullableString("accessToken").orEmpty()
            return LinkedDriveAccount(
                driveId = driveId,
                email = email,
                displayName = displayName,
                avatarUrl = obj.nullableString("avatarUrl"),
                accessToken = accessToken,
                refreshToken = obj.nullableString("refreshToken"),
                expiresAtMs = obj.optLong("expiresAtMs", 0L),
                storageUsedBytes = obj.optLong("storageUsedBytes", 0L).coerceAtLeast(0L),
                storageLimitBytes = obj.optLong("storageLimitBytes", 0L).coerceAtLeast(0L),
                rootFolderId = obj.nullableString("rootFolderId"),
                isDefault = obj.optBoolean("isDefault", false),
                lastSyncedAtMs = if (obj.has("lastSyncedAtMs") && !obj.isNull("lastSyncedAtMs")) obj.optLong("lastSyncedAtMs") else null,
            )
        }
    }
}

data class CloudDriveWorkspaceRecord(
    val drives: List<LinkedDriveAccount> = emptyList(),
    val settings: CloudSyncSettings = CloudSyncSettings(),
    val autoBackupConfigured: Boolean = false,
) {
    fun normalized(): CloudDriveWorkspaceRecord {
        if (drives.isEmpty()) {
            return copy(
                drives = emptyList(),
                settings = settings.copy(autoBackupEnabled = false),
                autoBackupConfigured = false,
            )
        }
        val defaultIdx = drives.indexOfFirst { it.isDefault }.let { if (it >= 0) it else 0 }
        val normalizedDrives = drives.mapIndexed { idx, d -> d.copy(isDefault = idx == defaultIdx) }
        return copy(drives = normalizedDrives)
    }

    fun toJson(): JSONObject {
        val drivesJson = JSONArray()
        for (drive in drives) drivesJson.put(drive.toJson())
        val settingsJson = JSONObject()
            .put("autoBackupEnabled", settings.autoBackupEnabled)
            .put("wifiOnly", settings.wifiOnly)
            .put("includeHeavyMedia", settings.includeHeavyMedia)
        return JSONObject()
            .put("drives", drivesJson)
            .put("settings", settingsJson)
            .put("autoBackupConfigured", autoBackupConfigured)
    }

    companion object {
        fun fromJson(obj: JSONObject): CloudDriveWorkspaceRecord {
            val drivesJson = obj.optJSONArray("drives") ?: JSONArray()
            val drives = ArrayList<LinkedDriveAccount>(drivesJson.length())
            val seen = HashSet<String>()
            for (i in 0 until drivesJson.length()) {
                val item = drivesJson.optJSONObject(i) ?: continue
                val parsed = LinkedDriveAccount.fromJson(item) ?: continue
                if (seen.add(parsed.driveId)) {
                    drives += parsed
                }
            }
            val settingsJson = obj.optJSONObject("settings")
            val settings = if (settingsJson != null) {
                CloudSyncSettings(
                    autoBackupEnabled = settingsJson.optBoolean("autoBackupEnabled", false),
                    wifiOnly = settingsJson.optBoolean("wifiOnly", true),
                    includeHeavyMedia = settingsJson.optBoolean("includeHeavyMedia", false),
                )
            } else {
                CloudSyncSettings()
            }
            return CloudDriveWorkspaceRecord(
                drives = drives,
                settings = settings,
                autoBackupConfigured = obj.optBoolean("autoBackupConfigured", false),
            ).normalized()
        }
    }
}

data class PendingDriveAuthSession(
    val auth: PendingAuthSession,
    val targetWorkspaceNamespace: String,
) {
    fun toJson(): JSONObject = JSONObject()
        .put("auth", auth.toJson())
        .put("targetWorkspaceNamespace", targetWorkspaceNamespace)

    companion object {
        fun fromJson(obj: JSONObject): PendingDriveAuthSession? {
            val authObj = obj.optJSONObject("auth") ?: return null
            val auth = PendingAuthSession.fromJson(authObj) ?: return null
            val namespace = WorkspacePaths.normalizeNamespace(obj.nullableString("targetWorkspaceNamespace"))
            return PendingDriveAuthSession(auth = auth, targetWorkspaceNamespace = namespace)
        }
    }
}

/**
 * Per-workspace encrypted multi-Google-Drive storage backed by [AccountCipher].
 * Stores files as `cloud_drives_<workspaceNamespace>.enc` inside [storageDir].
 */
class CloudDriveRepository(
    baseFilesDir: File,
    private val cipher: AccountCipher,
    private val storageDir: File = File(baseFilesDir, "cloud_drives"),
    private val pendingFile: File? = File(baseFilesDir, "cloud_drives_pending.enc"),
) {
    private val lock = Any()

    fun workspaceFile(workspaceNamespace: String): File {
        val normalized = WorkspacePaths.normalizeNamespace(workspaceNamespace)
        return File(storageDir, "cloud_drives_$normalized.enc")
    }

    fun loadWorkspace(workspaceNamespace: String): CloudDriveWorkspaceRecord = synchronized(lock) {
        val file = workspaceFile(workspaceNamespace)
        if (!file.isFile) return CloudDriveWorkspaceRecord()
        val raw = runCatching { file.readBytes() }.getOrNull() ?: return CloudDriveWorkspaceRecord()
        val plain = runCatching { cipher.decrypt(raw) }.getOrNull() ?: return CloudDriveWorkspaceRecord()
        val json = runCatching { JSONObject(String(plain, Charsets.UTF_8)) }.getOrNull() ?: return CloudDriveWorkspaceRecord()
        CloudDriveWorkspaceRecord.fromJson(json)
    }

    fun saveWorkspace(workspaceNamespace: String, record: CloudDriveWorkspaceRecord) = synchronized(lock) {
        val normalized = record.normalized()
        val file = workspaceFile(workspaceNamespace)
        val encrypted = cipher.encrypt(normalized.toJson().toString().toByteArray(Charsets.UTF_8))
        writeEncryptedAtomically(file, encrypted)
    }

    fun savePendingAuth(pending: PendingDriveAuthSession?) = synchronized(lock) {
        val file = pendingFile ?: return@synchronized
        if (pending == null) {
            file.delete()
            return@synchronized
        }
        val encrypted = cipher.encrypt(pending.toJson().toString().toByteArray(Charsets.UTF_8))
        writeEncryptedAtomically(file, encrypted)
    }

    fun loadPendingAuth(): PendingDriveAuthSession? = synchronized(lock) {
        val file = pendingFile ?: return@synchronized null
        if (!file.isFile) return@synchronized null
        val raw = runCatching { file.readBytes() }.getOrNull() ?: return@synchronized null
        val plain = runCatching { cipher.decrypt(raw) }.getOrNull() ?: return@synchronized null
        val json = runCatching { JSONObject(String(plain, Charsets.UTF_8)) }.getOrNull() ?: return@synchronized null
        PendingDriveAuthSession.fromJson(json)
    }
}
