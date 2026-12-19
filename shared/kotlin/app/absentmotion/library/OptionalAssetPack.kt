package app.absentmotion.library

import app.absentmotion.R
import app.absentmotion.ai.CaptionModel
import app.absentmotion.i18n.AppText
import app.absentmotion.platform.Context
import app.absentmotion.platform.MobileData
import app.absentmotion.ui.home.HOME_PAGE
import kotlinx.coroutines.CoroutineStart
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.awaitCancellation
import kotlinx.coroutines.coroutineScope
import kotlinx.coroutines.ensureActive
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import java.io.File
import java.io.FileOutputStream
import java.io.IOException
import java.net.HttpURLConnection
import java.net.URL
import java.util.zip.ZipInputStream

/**
 * Optional on-demand asset packs downloaded from GitHub Releases into `filesDir/packs/`
 * so large media plates (such as VHS camcorder/glitch MP4s) stay out of Git and the base APK.
 *
 * Expected `vhs-plates.zip` archive layout (flat `vhs/` root):
 *   vhs/overlay_1.mp4 .. vhs/overlay_12.mp4
 *   vhs/glitch_1.mp4  .. vhs/glitch_20.mp4
 *   vhs/static.mp4
 *   vhs/rewind.mp4
 *
 * Build the archive from Nova's extracted assets with:
 *   cd <dir-containing-vhs-folder> && zip -0 -r vhs-plates.zip vhs/overlay_1.mp4 ...
 */
internal object VhsPlatePack {
    const val RELEASE_TAG = "effect-assets-1"
    const val ARCHIVE_NAME = "vhs-plates.zip"
    const val FOLDER_NAME = "vhs"
    const val DOWNLOAD_URL = "$HOME_PAGE/releases/download/$RELEASE_TAG/$ARCHIVE_NAME"
    private const val MAX_ARCHIVE_BYTES = 64L shl 20

    val requiredFiles: List<String> = buildList {
        for (i in 1..12) add("overlay_$i.mp4")
        for (i in 1..20) add("glitch_$i.mp4")
        add("static.mp4")
        add("rewind.mp4")
    }

    fun rootDir(context: Context): File = File(context.filesDir, "packs")

    fun dir(context: Context): File = File(rootDir(context), FOLDER_NAME)

    fun installed(context: Context): Boolean {
        val folder = dir(context)
        return requiredFiles.all { name ->
            val f = File(folder, name)
            f.isFile && f.length() > 0L
        }
    }

    fun onDisk(context: Context): Long =
        dir(context).listFiles()?.sumOf { if (it.isFile) it.length() else 0L } ?: 0L

    fun delete(context: Context) {
        dir(context).deleteRecursively()
    }

    fun resolve(context: Context, relPath: String): File? {
        if (!isSafeRelPath(relPath)) return null
        val file = File(rootDir(context), relPath)
        return if (file.isFile && file.length() > 0L) file else null
    }

    suspend fun download(
        context: Context,
        expectedBytes: Long,
        expectedSha256: String,
        progress: (Float) -> Unit,
    ) = withContext(Dispatchers.IO) {
        require(expectedBytes in 1L..MAX_ARCHIVE_BYTES) { AppText.get(R.string.ai_model_download_wrong) }
        val root = rootDir(context)
        check(root.isDirectory || root.mkdirs()) { AppText.get(R.string.ai_cannot_create_model_storage) }
        val archive = File(root, "$ARCHIVE_NAME.download")
        val part = File(root, "$ARCHIVE_NAME.part")
        val staging = File(root, "$FOLDER_NAME.tmp")
        val target = dir(context)
        try {
            downloadFile(DOWNLOAD_URL, part, archive, expectedBytes, expectedSha256) { progress(it * 0.9f) }
            ensureActive()
            staging.deleteRecursively()
            check(staging.mkdirs()) { AppText.get(R.string.ai_cannot_create_model_storage) }
            extractArchive(archive, staging) { ensureActive() }
            if (target.exists()) target.deleteRecursively()
            check(staging.renameTo(target)) { AppText.get(R.string.ai_cannot_save_model) }
            progress(1f)
        } catch (e: IOException) {
            staging.deleteRecursively()
            ensureActive()
            throw e
        } finally {
            archive.delete()
            part.delete()
        }
    }

    private suspend fun downloadFile(
        url: String,
        part: File,
        target: File,
        expectedBytes: Long,
        expectedSha256: String,
        progress: (Float) -> Unit,
    ) = coroutineScope {
        if (part.length() >= expectedBytes) part.delete()
        val have = part.length()
        MobileData.check()
        val connection = URL(url).openConnection() as HttpURLConnection
        val closer = launch(start = CoroutineStart.UNDISPATCHED) {
            try { awaitCancellation() } finally { connection.disconnect() }
        }
        try {
            connection.connectTimeout = 15_000
            connection.readTimeout = 30_000
            if (have > 0L) connection.setRequestProperty("Range", "bytes=$have-")
            val code = connection.responseCode
            val resume = have > 0L && code == HttpURLConnection.HTTP_PARTIAL
            check(code == HttpURLConnection.HTTP_OK || resume) {
                AppText.get(R.string.ai_download_failed_http, code.toString())
            }
            connection.inputStream.use { input ->
                CaptionModel.receive(
                    input = input,
                    part = part,
                    target = target,
                    bytes = expectedBytes,
                    sha256 = expectedSha256,
                    active = { ensureActive() },
                    progress = progress,
                    append = resume,
                    wrong = R.string.ai_model_download_wrong,
                )
            }
        } finally {
            closer.cancel()
            connection.disconnect()
        }
    }

    private fun extractArchive(archive: File, destDir: File, active: () -> Unit) {
        val allowed = requiredFiles.toHashSet()
        val rootCanonical = destDir.canonicalPath + File.separator
        val buffer = ByteArray(64 * 1024)
        var total = 0L
        ZipInputStream(archive.inputStream().buffered()).use { zip ->
            while (true) {
                active()
                val entry = zip.nextEntry ?: break
                if (!entry.isDirectory) {
                    val normalized = entry.name.replace('\\', '/').removePrefix("./")
                    val name = when {
                        normalized.startsWith("$FOLDER_NAME/") -> normalized.removePrefix("$FOLDER_NAME/")
                        else -> normalized
                    }
                    if (isSafeRelPath(name) && name in allowed) {
                        val outFile = File(destDir, name)
                        if (!outFile.canonicalPath.startsWith(rootCanonical)) {
                            throw IOException("Unsafe archive path")
                        }
                        FileOutputStream(outFile).use { out ->
                            while (true) {
                                active()
                                val n = zip.read(buffer)
                                if (n < 0) break
                                total += n
                                if (total > MAX_ARCHIVE_BYTES) throw IOException("Archive exceeds size limit")
                                out.write(buffer, 0, n)
                            }
                        }
                    }
                }
                zip.closeEntry()
            }
        }
        check(requiredFiles.all { File(destDir, it).let { f -> f.isFile && f.length() > 0L } }) {
            AppText.get(R.string.ai_download_incomplete)
        }
    }

    private fun isSafeRelPath(relPath: String): Boolean {
        if (relPath.isEmpty() || relPath.startsWith("/") || '\\' in relPath || ':' in relPath) return false
        return relPath.split('/').all { it.isNotEmpty() && it != "." && it != ".." }
    }
}
