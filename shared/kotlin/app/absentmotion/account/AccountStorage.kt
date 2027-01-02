package app.absentmotion.account

import app.absentmotion.library.LOCAL_GUEST_ACCOUNT_ID
import app.absentmotion.ui.home.AccountProfile
import org.json.JSONArray
import org.json.JSONObject
import java.io.File
import java.io.FileOutputStream
import java.nio.file.Files
import java.nio.file.StandardCopyOption
import java.security.SecureRandom
import javax.crypto.Cipher
import javax.crypto.SecretKey
import javax.crypto.spec.GCMParameterSpec

interface AccountCipher {
    fun encrypt(plaintext: ByteArray): ByteArray
    fun decrypt(ciphertext: ByteArray): ByteArray?
}

/**
 * Pure JVM AES-256-GCM cipher envelope (`[version=1, ivLen, iv..., ciphertext+tag...]`).
 * Used on desktop and in JVM unit tests; Android runtime uses AndroidKeyStore-backed AES-GCM.
 */
class AesGcmAccountCipher(
    private val secretKey: SecretKey,
    private val random: SecureRandom = SecureRandom(),
) : AccountCipher {
    override fun encrypt(plaintext: ByteArray): ByteArray {
        val iv = ByteArray(GCM_IV_BYTES).also { random.nextBytes(it) }
        val cipher = Cipher.getInstance(TRANSFORMATION)
        cipher.init(Cipher.ENCRYPT_MODE, secretKey, GCMParameterSpec(GCM_TAG_BITS, iv))
        val encrypted = cipher.doFinal(plaintext)
        return ByteArray(2 + iv.size + encrypted.size).apply {
            this[0] = ENVELOPE_VERSION
            this[1] = iv.size.toByte()
            System.arraycopy(iv, 0, this, 2, iv.size)
            System.arraycopy(encrypted, 0, this, 2 + iv.size, encrypted.size)
        }
    }

    override fun decrypt(ciphertext: ByteArray): ByteArray? = runCatching {
        if (ciphertext.size < 4 || ciphertext[0] != ENVELOPE_VERSION) return null
        val ivLen = ciphertext[1].toInt() and 0xFF
        if (ivLen !in 12..16 || ciphertext.size <= 2 + ivLen) return null
        val iv = ciphertext.copyOfRange(2, 2 + ivLen)
        val encrypted = ciphertext.copyOfRange(2 + ivLen, ciphertext.size)
        val cipher = Cipher.getInstance(TRANSFORMATION)
        cipher.init(Cipher.DECRYPT_MODE, secretKey, GCMParameterSpec(GCM_TAG_BITS, iv))
        cipher.doFinal(encrypted)
    }.getOrNull()

    companion object {
        const val ENVELOPE_VERSION: Byte = 1
        private const val TRANSFORMATION = "AES/GCM/NoPadding"
        private const val GCM_IV_BYTES = 12
        private const val GCM_TAG_BITS = 128
    }
}

data class StoredAccountRecord(
    val profile: AccountProfile,
    val accessToken: String,
    val refreshToken: String?,
    val idToken: String?,
    val expiresAtMs: Long,
) {
    fun isExpired(nowMs: Long = System.currentTimeMillis(), leewayMs: Long = 60_000L): Boolean =
        expiresAtMs > 0L && nowMs + leewayMs >= expiresAtMs

    fun toJson(): JSONObject = JSONObject()
        .put("id", profile.id)
        .put("displayName", profile.displayName)
        .put("email", profile.email)
        .put("avatarUrl", profile.avatarUrl)
        .put("isGuest", profile.isGuest)
        .put("addedAtMs", profile.addedAtMs)
        .put("accessToken", accessToken)
        .put("refreshToken", refreshToken)
        .put("idToken", idToken)
        .put("expiresAtMs", expiresAtMs)

    companion object {
        fun fromJson(obj: JSONObject): StoredAccountRecord? {
            val id = obj.nullableString("id") ?: return null
            val displayName = obj.nullableString("displayName") ?: "Account"
            val email = obj.nullableString("email")
            val avatarUrl = obj.nullableString("avatarUrl")
            val isGuest = obj.optBoolean("isGuest", id == LOCAL_GUEST_ACCOUNT_ID)
            val addedAtMs = obj.optLong("addedAtMs", 0L)
            val accessToken = obj.nullableString("accessToken").orEmpty()
            val refreshToken = obj.nullableString("refreshToken")
            val idToken = obj.nullableString("idToken")
            val expiresAtMs = obj.optLong("expiresAtMs", 0L)
            return StoredAccountRecord(
                profile = AccountProfile(
                    id = id,
                    displayName = displayName,
                    email = email,
                    avatarUrl = avatarUrl,
                    isGuest = isGuest,
                    addedAtMs = addedAtMs,
                ),
                accessToken = accessToken,
                refreshToken = refreshToken,
                idToken = idToken,
                expiresAtMs = expiresAtMs,
            )
        }
    }
}

data class StoredAccountSession(
    val activeAccountId: String = LOCAL_GUEST_ACCOUNT_ID,
    val accounts: List<StoredAccountRecord> = emptyList(),
)

/**
 * Encrypted multi-account session repository backed by [AccountCipher].
 */
class AccountRepository(
    private val sessionFile: File,
    private val cipher: AccountCipher,
    private val pendingFile: File? = File(sessionFile.parentFile, "accounts_pending.enc"),
) {
    private val lock = Any()

    fun loadSession(): StoredAccountSession = synchronized(lock) {
        if (!sessionFile.isFile) return StoredAccountSession()
        val rawBytes = runCatching { sessionFile.readBytes() }.getOrNull() ?: return StoredAccountSession()
        val plainBytes = runCatching { cipher.decrypt(rawBytes) }.getOrNull() ?: return StoredAccountSession()
        val json = runCatching { JSONObject(String(plainBytes, Charsets.UTF_8)) }.getOrNull()
            ?: return StoredAccountSession()
        val recordsJson = json.optJSONArray("accounts") ?: JSONArray()
        val records = ArrayList<StoredAccountRecord>(recordsJson.length())
        val seenIds = HashSet<String>()
        for (i in 0 until recordsJson.length()) {
            val item = recordsJson.optJSONObject(i) ?: continue
            val record = StoredAccountRecord.fromJson(item) ?: continue
            if (!record.profile.isGuest && seenIds.add(record.profile.id)) {
                records += record
            }
        }
        val storedActive = json.nullableString("activeAccountId") ?: LOCAL_GUEST_ACCOUNT_ID
        val resolvedActive = if (storedActive == LOCAL_GUEST_ACCOUNT_ID || records.any { it.profile.id == storedActive }) {
            storedActive
        } else {
            records.firstOrNull()?.profile?.id ?: LOCAL_GUEST_ACCOUNT_ID
        }
        StoredAccountSession(activeAccountId = resolvedActive, accounts = records)
    }

    fun saveSession(session: StoredAccountSession) = synchronized(lock) {
        val array = JSONArray()
        for (record in session.accounts) {
            if (!record.profile.isGuest) array.put(record.toJson())
        }
        val root = JSONObject()
            .put("activeAccountId", session.activeAccountId)
            .put("accounts", array)
        val encrypted = cipher.encrypt(root.toString().toByteArray(Charsets.UTF_8))
        writeEncryptedAtomically(sessionFile, encrypted)
    }

    fun savePendingAuth(pending: PendingAuthSession?) = synchronized(lock) {
        val file = pendingFile ?: return@synchronized
        if (pending == null) {
            file.delete()
            return@synchronized
        }
        val encrypted = cipher.encrypt(pending.toJson().toString().toByteArray(Charsets.UTF_8))
        writeEncryptedAtomically(file, encrypted)
    }

    fun loadPendingAuth(): PendingAuthSession? = synchronized(lock) {
        val file = pendingFile ?: return@synchronized null
        if (!file.isFile) return@synchronized null
        val raw = runCatching { file.readBytes() }.getOrNull() ?: return@synchronized null
        val plain = runCatching { cipher.decrypt(raw) }.getOrNull() ?: return@synchronized null
        val json = runCatching { JSONObject(String(plain, Charsets.UTF_8)) }.getOrNull() ?: return@synchronized null
        PendingAuthSession.fromJson(json)
    }
}

internal fun writeEncryptedAtomically(target: File, bytes: ByteArray) {
    target.parentFile?.mkdirs()
    val temp = File(target.parentFile, "${target.name}.tmp")
    try {
        FileOutputStream(temp).use { out ->
            out.write(bytes)
            out.fd.sync()
        }
        try {
            Files.move(temp.toPath(), target.toPath(), StandardCopyOption.REPLACE_EXISTING, StandardCopyOption.ATOMIC_MOVE)
        } catch (_: Exception) {
            Files.move(temp.toPath(), target.toPath(), StandardCopyOption.REPLACE_EXISTING)
        }
    } catch (t: Throwable) {
        temp.delete()
        throw t
    }
}
