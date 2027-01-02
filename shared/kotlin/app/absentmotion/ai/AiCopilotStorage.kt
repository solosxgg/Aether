package app.absentmotion.ai

import app.absentmotion.account.AccountCipher
import app.absentmotion.account.writeEncryptedAtomically
import org.json.JSONObject
import java.io.File

/**
 * Encrypted atomic persistence for [AiCopilotConfig] backed by [AccountCipher].
 */
class AiCopilotStorage(
    private val configFile: File,
    private val cipher: AccountCipher,
) {
    private val lock = Any()

    fun load(): AiCopilotConfig = synchronized(lock) {
        if (!configFile.isFile) return AiCopilotConfig()
        val encrypted = runCatching { configFile.readBytes() }.getOrNull() ?: return AiCopilotConfig()
        val plain = runCatching { cipher.decrypt(encrypted) }.getOrNull() ?: return AiCopilotConfig()
        val json = runCatching { JSONObject(String(plain, Charsets.UTF_8)) }.getOrNull()
            ?: return AiCopilotConfig()
        AiCopilotConfig.fromJson(json)
    }

    fun save(config: AiCopilotConfig) = synchronized(lock) {
        val bytes = config.toJson().toString().toByteArray(Charsets.UTF_8)
        val encrypted = cipher.encrypt(bytes)
        writeEncryptedAtomically(configFile, encrypted)
    }

    fun clear() = synchronized(lock) {
        if (configFile.exists()) {
            configFile.delete()
        }
    }

    companion object {
        const val FILE_NAME = "ai_copilot_config.enc"

        fun inDir(filesDir: File, cipher: AccountCipher): AiCopilotStorage =
            AiCopilotStorage(File(filesDir, FILE_NAME), cipher)
    }
}
