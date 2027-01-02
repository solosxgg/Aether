package app.absentmotion.account

import androidx.compose.ui.graphics.ImageBitmap
import app.absentmotion.platform.BitmapFactory
import app.absentmotion.platform.Context
import app.absentmotion.platform.asImageBitmap
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import java.io.ByteArrayOutputStream
import java.io.File
import java.net.HttpURLConnection
import java.net.URL
import java.security.MessageDigest

/**
 * Lightweight in-memory + disk cache for Google account avatar thumbnails using standard HttpURLConnection.
 */
object AccountAvatarCache {
    private const val MAX_AVATAR_BYTES = 2 * 1024 * 1024
    private val memory = object : LinkedHashMap<String, ImageBitmap>(16, 0.75f, true) {
        override fun removeEldestEntry(eldest: MutableMap.MutableEntry<String, ImageBitmap>?): Boolean = size > 16
    }

    fun cached(url: String?): ImageBitmap? {
        if (url.isNullOrBlank()) return null
        return synchronized(memory) { memory[url] }
    }

    suspend fun load(context: Context, url: String?): ImageBitmap? {
        if (url.isNullOrBlank()) return null
        cached(url)?.let { return it }
        return withContext(Dispatchers.IO) {
            val cacheFile = cacheFile(context, url)
            val diskBytes = runCatching {
                cacheFile.takeIf { it.isFile && it.length() in 1..MAX_AVATAR_BYTES }?.readBytes()
            }.getOrNull()
            val bytes = diskBytes ?: fetchBytes(url)?.also { downloaded ->
                runCatching {
                    cacheFile.parentFile?.mkdirs()
                    cacheFile.writeBytes(downloaded)
                }
            } ?: return@withContext null
            val decoded = runCatching {
                BitmapFactory.decodeByteArray(bytes, 0, bytes.size)?.asImageBitmap()
            }.getOrNull() ?: return@withContext null
            synchronized(memory) { memory[url] = decoded }
            decoded
        }
    }

    private fun fetchBytes(url: String): ByteArray? = runCatching {
        val parsed = URL(url)
        if (!parsed.protocol.equals("https", ignoreCase = true)) return null
        val conn = (parsed.openConnection() as HttpURLConnection).apply {
            connectTimeout = 8_000
            readTimeout = 8_000
            instanceFollowRedirects = true
        }
        try {
            if (conn.responseCode !in 200..299) return null
            val buf = ByteArray(8192)
            val out = ByteArrayOutputStream()
            var total = 0
            conn.inputStream.use { input ->
                while (total < MAX_AVATAR_BYTES) {
                    val read = input.read(buf, 0, minOf(buf.size, MAX_AVATAR_BYTES - total))
                    if (read < 0) break
                    out.write(buf, 0, read)
                    total += read
                }
            }
            out.toByteArray().takeIf { it.isNotEmpty() }
        } finally {
            conn.disconnect()
        }
    }.getOrNull()

    private fun cacheFile(context: Context, url: String): File {
        val hash = MessageDigest.getInstance("SHA-256")
            .digest(url.toByteArray(Charsets.UTF_8))
            .joinToString("") { "%02x".format(it) }
            .take(32)
        return File(File(context.cacheDir, "account-avatars"), "$hash.img")
    }
}
