package app.absentmotion.library

import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import java.io.File
import java.security.MessageDigest

const val LOCAL_GUEST_ACCOUNT_ID = "local_guest"

/**
 * Coordinates the currently active workspace namespace across stores and UI hosts.
 * Default is [LOCAL_GUEST_ACCOUNT_ID], which maps directly to the legacy root directories.
 */
object AccountWorkspace {
    private val mutableNamespace = MutableStateFlow(LOCAL_GUEST_ACCOUNT_ID)
    val namespace: StateFlow<String> = mutableNamespace.asStateFlow()
    val currentNamespace: String get() = mutableNamespace.value

    fun setNamespace(namespace: String) {
        val normalized = WorkspacePaths.normalizeNamespace(namespace)
        if (mutableNamespace.value != normalized) {
            mutableNamespace.value = normalized
        }
    }

    fun setActiveAccountId(accountId: String?) {
        setNamespace(WorkspacePaths.namespaceForAccount(accountId))
    }
}

/**
 * Deterministic, path-safe directory mapping for per-account workspace isolation.
 * Guest sessions preserve legacy paths under `filesDir` with zero migration risk.
 */
object WorkspacePaths {
    private val SafeIdChars = Regex("[^A-Za-z0-9_-]")
    private val ValidNamespace = Regex("^(?:local_guest|acc_[A-Za-z0-9_-]{1,80})$")

    fun isGuestNamespace(namespace: String): Boolean =
        namespace.isBlank() || namespace == LOCAL_GUEST_ACCOUNT_ID

    fun sanitizeAccountId(accountId: String): String {
        val cleaned = accountId.trim().replace(SafeIdChars, "_").trim('_')
        if (cleaned.isNotEmpty() && cleaned.length <= 64) return cleaned
        val digest = MessageDigest.getInstance("SHA-256").digest(accountId.toByteArray(Charsets.UTF_8))
        return digest.joinToString("") { "%02x".format(it) }.take(32)
    }

    fun namespaceForAccount(accountId: String?): String {
        val id = accountId?.trim().orEmpty()
        if (id.isEmpty() || id == LOCAL_GUEST_ACCOUNT_ID) return LOCAL_GUEST_ACCOUNT_ID
        if (id.startsWith("acc_") && ValidNamespace.matches(id)) return id
        return "acc_${sanitizeAccountId(id)}"
    }

    fun normalizeNamespace(namespace: String?): String {
        val raw = namespace?.trim().orEmpty()
        if (raw.isEmpty() || raw == LOCAL_GUEST_ACCOUNT_ID) return LOCAL_GUEST_ACCOUNT_ID
        if (ValidNamespace.matches(raw)) return raw
        return namespaceForAccount(raw)
    }

    fun projectRoot(baseFilesDir: File, namespace: String): File {
        val normalized = normalizeNamespace(namespace)
        return if (normalized == LOCAL_GUEST_ACCOUNT_ID) {
            baseFilesDir
        } else {
            File(File(baseFilesDir, "accounts"), normalized)
        }
    }

    fun presetDir(baseFilesDir: File, namespace: String): File =
        File(projectRoot(baseFilesDir, namespace), "presets")

    fun recoveryDir(baseFilesDir: File, namespace: String): File =
        File(projectRoot(baseFilesDir, namespace), "recovery")
}
