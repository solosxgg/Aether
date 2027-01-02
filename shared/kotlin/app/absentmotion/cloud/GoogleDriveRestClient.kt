package app.absentmotion.cloud

import app.absentmotion.account.AccountOAuthPkce
import app.absentmotion.account.nullableString
import org.json.JSONArray
import org.json.JSONObject
import java.io.ByteArrayOutputStream
import java.io.File
import java.io.FileOutputStream
import java.io.IOException
import java.io.InputStream
import java.net.HttpURLConnection
import java.net.URL
import java.nio.file.Files
import java.nio.file.StandardCopyOption
import java.time.Instant
import java.util.UUID

data class DriveQuotaAndUser(
    val email: String?,
    val displayName: String?,
    val avatarUrl: String?,
    val usedBytes: Long,
    val limitBytes: Long,
)

data class DriveFileEntry(
    val id: String,
    val name: String,
    val mimeType: String,
    val sizeBytes: Long,
    val modifiedTimeMs: Long,
    val md5Checksum: String? = null,
    val parents: List<String> = emptyList(),
) {
    val isFolder: Boolean get() = mimeType == HttpGoogleDriveClient.FOLDER_MIME
}

data class DriveHierarchy(
    val rootId: String,
    val projectsId: String,
    val presetsId: String,
    val fontsId: String,
)

class DriveException(
    val statusCode: Int,
    val reason: String?,
    message: String,
) : IOException(message) {
    val isUnauthorized: Boolean get() = statusCode == 401
    val isNotFound: Boolean get() = statusCode == 404
    val isQuotaExceeded: Boolean
        get() = statusCode == 507 ||
            reason in QUOTA_REASONS ||
            (statusCode == 403 && message?.contains("storageQuotaExceeded", ignoreCase = true) == true)

    companion object {
        private val QUOTA_REASONS = setOf("storageQuotaExceeded", "teamDriveFileLimitExceeded")
    }
}

interface DriveRemoteClient {
    fun getStorageQuota(accessToken: String): DriveQuotaAndUser

    fun ensureAetherFolderHierarchy(accessToken: String, cachedRootId: String? = null): DriveHierarchy

    fun ensureFolder(accessToken: String, parentFolderId: String, name: String): String

    fun listFolderFiles(accessToken: String, folderId: String): List<DriveFileEntry>

    fun uploadFile(
        accessToken: String,
        parentFolderId: String,
        existingFileId: String?,
        name: String,
        mimeType: String,
        contentLength: Long,
        openStream: () -> InputStream,
        progressCallback: (Long, Long) -> Unit = { _, _ -> },
    ): DriveFileEntry

    fun downloadFile(
        accessToken: String,
        fileId: String,
        targetFile: File,
        progressCallback: (Long, Long) -> Unit = { _, _ -> },
    )

    fun deleteFile(accessToken: String, fileId: String)
}

/**
 * Pure Google Drive REST API v3 client built strictly on [HttpURLConnection] with zero Play Services.
 * Uses multipart upload for files <= 5 MB and resumable upload for larger assets.
 */
class HttpGoogleDriveClient(
    private val timeoutMs: Int = 25_000,
    private val baseApiUrl: String = DRIVE_API_BASE,
    private val baseUploadUrl: String = DRIVE_UPLOAD_BASE,
) : DriveRemoteClient {

    override fun getStorageQuota(accessToken: String): DriveQuotaAndUser {
        val url = "$baseApiUrl/about?fields=storageQuota,user"
        val json = requestJson("GET", url, accessToken)
        val quota = json.optJSONObject("storageQuota")
        val user = json.optJSONObject("user")
        val used = quota?.optString("usageInDrive")?.toLongOrNull()
            ?: quota?.optString("usage")?.toLongOrNull()
            ?: 0L
        val limit = quota?.optString("limit")?.toLongOrNull() ?: 0L
        return DriveQuotaAndUser(
            email = user?.nullableString("emailAddress"),
            displayName = user?.nullableString("displayName"),
            avatarUrl = user?.nullableString("photoLink"),
            usedBytes = used.coerceAtLeast(0L),
            limitBytes = limit.coerceAtLeast(0L),
        )
    }

    override fun ensureAetherFolderHierarchy(accessToken: String, cachedRootId: String?): DriveHierarchy {
        val rootId = verifyRootFolder(accessToken, cachedRootId)
            ?: findFolder(accessToken, "root", AETHER_ROOT_NAME)
            ?: createFolder(accessToken, "root", AETHER_ROOT_NAME)
        val projectsId = ensureFolder(accessToken, rootId, PROJECTS_FOLDER_NAME)
        val presetsId = ensureFolder(accessToken, rootId, PRESETS_FOLDER_NAME)
        val fontsId = ensureFolder(accessToken, rootId, FONTS_FOLDER_NAME)
        return DriveHierarchy(
            rootId = rootId,
            projectsId = projectsId,
            presetsId = presetsId,
            fontsId = fontsId,
        )
    }

    override fun ensureFolder(accessToken: String, parentFolderId: String, name: String): String =
        findFolder(accessToken, parentFolderId, name) ?: createFolder(accessToken, parentFolderId, name)

    override fun listFolderFiles(accessToken: String, folderId: String): List<DriveFileEntry> {
        val out = ArrayList<DriveFileEntry>()
        var pageToken: String? = null
        val query = "'${escapeQueryValue(folderId)}' in parents and trashed = false"
        do {
            val encodedQuery = AccountOAuthPkce.urlEncode(query)
            val fields = AccountOAuthPkce.urlEncode("nextPageToken,files($FILE_FIELDS)")
            val pageParam = pageToken?.let { "&pageToken=${AccountOAuthPkce.urlEncode(it)}" }.orEmpty()
            val url = "$baseApiUrl/files?q=$encodedQuery&fields=$fields&pageSize=1000&spaces=drive$pageParam"
            val json = requestJson("GET", url, accessToken)
            val files = json.optJSONArray("files") ?: JSONArray()
            for (i in 0 until files.length()) {
                val obj = files.optJSONObject(i) ?: continue
                parseFileEntry(obj)?.let(out::add)
            }
            pageToken = json.nullableString("nextPageToken")
        } while (!pageToken.isNullOrBlank())
        return out
    }

    override fun uploadFile(
        accessToken: String,
        parentFolderId: String,
        existingFileId: String?,
        name: String,
        mimeType: String,
        contentLength: Long,
        openStream: () -> InputStream,
        progressCallback: (Long, Long) -> Unit,
    ): DriveFileEntry {
        return if (contentLength in 0L..MULTIPART_THRESHOLD_BYTES) {
            uploadMultipart(accessToken, parentFolderId, existingFileId, name, mimeType, openStream, progressCallback)
        } else {
            uploadResumable(accessToken, parentFolderId, existingFileId, name, mimeType, contentLength, openStream, progressCallback)
        }
    }

    override fun downloadFile(
        accessToken: String,
        fileId: String,
        targetFile: File,
        progressCallback: (Long, Long) -> Unit,
    ) {
        val url = "$baseApiUrl/files/${AccountOAuthPkce.urlEncode(fileId)}?alt=media"
        val conn = openConnection(url, "GET", accessToken)
        targetFile.parentFile?.mkdirs()
        val temp = File(targetFile.parentFile, "${targetFile.name}.part")
        try {
            val status = conn.responseCode
            if (status !in 200..299) {
                throw parseDriveError(status, readLimitedUtf8(conn.errorStream ?: conn.inputStream))
            }
            val total = conn.contentLengthLong.coerceAtLeast(0L)
            var downloaded = 0L
            val buffer = ByteArray(16 * 1024)
            conn.inputStream.use { input ->
                FileOutputStream(temp).use { out ->
                    while (true) {
                        val read = input.read(buffer)
                        if (read < 0) break
                        out.write(buffer, 0, read)
                        downloaded += read
                        progressCallback(downloaded, total)
                    }
                    out.fd.sync()
                }
            }
            moveAtomically(temp, targetFile)
            progressCallback(downloaded, if (total > 0L) total else downloaded)
        } catch (t: Throwable) {
            temp.delete()
            throw t
        } finally {
            conn.disconnect()
        }
    }

    override fun deleteFile(accessToken: String, fileId: String) {
        val url = "$baseApiUrl/files/${AccountOAuthPkce.urlEncode(fileId)}"
        val conn = openConnection(url, "DELETE", accessToken)
        try {
            val status = conn.responseCode
            if (status == 404 || status in 200..299) return
            throw parseDriveError(status, readLimitedUtf8(conn.errorStream ?: conn.inputStream))
        } finally {
            conn.disconnect()
        }
    }

    private fun verifyRootFolder(accessToken: String, cachedRootId: String?): String? {
        val id = cachedRootId?.takeIf { it.isNotBlank() } ?: return null
        return runCatching {
            val url = "$baseApiUrl/files/${AccountOAuthPkce.urlEncode(id)}?fields=id,name,mimeType,trashed"
            val json = requestJson("GET", url, accessToken)
            val trashed = json.optBoolean("trashed", false)
            val mime = json.nullableString("mimeType")
            if (!trashed && mime == FOLDER_MIME) json.nullableString("id") else null
        }.getOrNull()
    }

    private fun findFolder(accessToken: String, parentFolderId: String, name: String): String? {
        val query = "name = '${escapeQueryValue(name)}' and mimeType = '$FOLDER_MIME' and '${escapeQueryValue(parentFolderId)}' in parents and trashed = false"
        val url = "$baseApiUrl/files?q=${AccountOAuthPkce.urlEncode(query)}&fields=${AccountOAuthPkce.urlEncode("files(id,name)")}&pageSize=1&spaces=drive"
        val json = requestJson("GET", url, accessToken)
        val files = json.optJSONArray("files") ?: return null
        return if (files.length() > 0) files.optJSONObject(0)?.nullableString("id") else null
    }

    private fun createFolder(accessToken: String, parentFolderId: String, name: String): String {
        val metadata = JSONObject()
            .put("name", name)
            .put("mimeType", FOLDER_MIME)
            .put("parents", JSONArray().put(parentFolderId))
        val url = "$baseApiUrl/files?fields=id"
        val json = requestJson("POST", url, accessToken, jsonBody = metadata.toString())
        return json.nullableString("id")
            ?: throw DriveException(500, "missing_id", "Google Drive did not return folder ID for $name")
    }

    private fun uploadMultipart(
        accessToken: String,
        parentFolderId: String,
        existingFileId: String?,
        name: String,
        mimeType: String,
        openStream: () -> InputStream,
        progressCallback: (Long, Long) -> Unit,
    ): DriveFileEntry {
        val boundary = "aether_boundary_${UUID.randomUUID()}"
        val metadata = JSONObject()
            .put("name", name)
            .put("mimeType", mimeType)
        if (existingFileId.isNullOrBlank()) {
            metadata.put("parents", JSONArray().put(parentFolderId))
        }
        val payloadBytes = openStream().use { it.readBytes() }
        val preamble = ("--$boundary\r\nContent-Type: application/json; charset=UTF-8\r\n\r\n" +
            metadata.toString() +
            "\r\n--$boundary\r\nContent-Type: $mimeType\r\n\r\n").toByteArray(Charsets.UTF_8)
        val epilogue = "\r\n--$boundary--\r\n".toByteArray(Charsets.UTF_8)
        val bodySize = (preamble.size + payloadBytes.size + epilogue.size).toLong()

        val encodedFields = AccountOAuthPkce.urlEncode(FILE_FIELDS)
        val url = if (existingFileId.isNullOrBlank()) {
            "$baseUploadUrl/files?uploadType=multipart&fields=$encodedFields"
        } else {
            "$baseUploadUrl/files/${AccountOAuthPkce.urlEncode(existingFileId)}?uploadType=multipart&fields=$encodedFields"
        }
        val conn = openConnection(url, "POST", accessToken).apply {
            doOutput = true
            if (!existingFileId.isNullOrBlank()) {
                setRequestProperty("X-HTTP-Method-Override", "PATCH")
            }
            setRequestProperty("Content-Type", "multipart/related; boundary=$boundary")
            setFixedLengthStreamingMode(bodySize)
        }
        try {
            conn.outputStream.use { out ->
                out.write(preamble)
                out.write(payloadBytes)
                out.write(epilogue)
                out.flush()
            }
            progressCallback(payloadBytes.size.toLong(), payloadBytes.size.toLong())
            val status = conn.responseCode
            val text = readLimitedUtf8(if (status in 200..299) conn.inputStream else (conn.errorStream ?: conn.inputStream))
            if (status !in 200..299) {
                throw parseDriveError(status, text)
            }
            val json = runCatching { JSONObject(text) }.getOrNull()
                ?: throw DriveException(status, "invalid_response", "Invalid Drive upload response")
            return parseFileEntry(json)
                ?: throw DriveException(status, "invalid_response", "Drive upload response missing file ID")
        } finally {
            conn.disconnect()
        }
    }

    private fun uploadResumable(
        accessToken: String,
        parentFolderId: String,
        existingFileId: String?,
        name: String,
        mimeType: String,
        contentLength: Long,
        openStream: () -> InputStream,
        progressCallback: (Long, Long) -> Unit,
    ): DriveFileEntry {
        val metadata = JSONObject()
            .put("name", name)
            .put("mimeType", mimeType)
        if (existingFileId.isNullOrBlank()) {
            metadata.put("parents", JSONArray().put(parentFolderId))
        }
        val encodedFields = AccountOAuthPkce.urlEncode(FILE_FIELDS)
        val initUrl = if (existingFileId.isNullOrBlank()) {
            "$baseUploadUrl/files?uploadType=resumable&fields=$encodedFields"
        } else {
            "$baseUploadUrl/files/${AccountOAuthPkce.urlEncode(existingFileId)}?uploadType=resumable&fields=$encodedFields"
        }
        val initBytes = metadata.toString().toByteArray(Charsets.UTF_8)
        val initConn = openConnection(initUrl, "POST", accessToken).apply {
            doOutput = true
            if (!existingFileId.isNullOrBlank()) {
                setRequestProperty("X-HTTP-Method-Override", "PATCH")
            }
            setRequestProperty("Content-Type", "application/json; charset=UTF-8")
            setRequestProperty("X-Upload-Content-Type", mimeType)
            setRequestProperty("X-Upload-Content-Length", contentLength.toString())
            setFixedLengthStreamingMode(initBytes.size)
        }
        val sessionUrl = try {
            initConn.outputStream.use { it.write(initBytes) }
            val status = initConn.responseCode
            if (status !in 200..299) {
                throw parseDriveError(status, readLimitedUtf8(initConn.errorStream ?: initConn.inputStream))
            }
            initConn.getHeaderField("Location")
                ?: initConn.headerFields.entries.firstOrNull { it.key.equals("Location", ignoreCase = true) }?.value?.firstOrNull()
                ?: throw DriveException(status, "missing_location", "Missing resumable upload Location header")
        } finally {
            initConn.disconnect()
        }

        val chunkBuffer = ByteArray(RESUMABLE_CHUNK_BYTES)
        var offset = 0L
        openStream().use { input ->
            while (offset < contentLength) {
                val read = readFullChunk(input, chunkBuffer)
                if (read <= 0) break
                val endInclusive = offset + read - 1L
                val chunkConn = (URL(sessionUrl).openConnection() as HttpURLConnection).apply {
                    requestMethod = "PUT"
                    connectTimeout = timeoutMs
                    readTimeout = timeoutMs * 2
                    doOutput = true
                    setRequestProperty("Content-Type", mimeType)
                    setRequestProperty("Content-Range", "bytes $offset-$endInclusive/$contentLength")
                    setFixedLengthStreamingMode(read)
                }
                try {
                    chunkConn.outputStream.use { it.write(chunkBuffer, 0, read) }
                    val status = chunkConn.responseCode
                    offset += read
                    progressCallback(offset, contentLength)
                    if (status == 308) {
                        continue
                    }
                    val text = readLimitedUtf8(if (status in 200..299) chunkConn.inputStream else (chunkConn.errorStream ?: chunkConn.inputStream))
                    if (status !in 200..299) {
                        throw parseDriveError(status, text)
                    }
                    val json = runCatching { JSONObject(text) }.getOrNull()
                        ?: throw DriveException(status, "invalid_response", "Invalid resumable upload response")
                    return parseFileEntry(json)
                        ?: throw DriveException(status, "invalid_response", "Drive upload response missing file ID")
                } finally {
                    chunkConn.disconnect()
                }
            }
        }
        throw DriveException(500, "incomplete_upload", "Resumable upload ended before server confirmation")
    }

    private fun readFullChunk(input: InputStream, buffer: ByteArray): Int {
        var total = 0
        while (total < buffer.size) {
            val read = input.read(buffer, total, buffer.size - total)
            if (read < 0) break
            total += read
        }
        return total
    }

    private fun requestJson(
        method: String,
        url: String,
        accessToken: String,
        jsonBody: String? = null,
    ): JSONObject {
        val conn = openConnection(url, method, accessToken).apply {
            if (jsonBody != null) {
                doOutput = true
                setRequestProperty("Content-Type", "application/json; charset=UTF-8")
            }
        }
        return try {
            if (jsonBody != null) {
                conn.outputStream.use { it.write(jsonBody.toByteArray(Charsets.UTF_8)) }
            }
            val status = conn.responseCode
            val text = readLimitedUtf8(if (status in 200..299) conn.inputStream else (conn.errorStream ?: conn.inputStream))
            if (status !in 200..299) {
                throw parseDriveError(status, text)
            }
            runCatching { JSONObject(text) }.getOrNull()
                ?: throw DriveException(status, "invalid_response", "Invalid Drive JSON response")
        } finally {
            conn.disconnect()
        }
    }

    private fun openConnection(url: String, method: String, accessToken: String): HttpURLConnection =
        (URL(url).openConnection() as HttpURLConnection).apply {
            requestMethod = method
            connectTimeout = timeoutMs
            readTimeout = timeoutMs
            setRequestProperty("Authorization", "Bearer $accessToken")
            setRequestProperty("Accept", "application/json")
        }

    private fun parseDriveError(status: Int, body: String): DriveException {
        val json = runCatching { JSONObject(body) }.getOrNull()
        val errorObj = json?.optJSONObject("error")
        val errorsArr = errorObj?.optJSONArray("errors")
        val reason = errorsArr?.optJSONObject(0)?.nullableString("reason")
            ?: json?.nullableString("error")
        val message = errorObj?.nullableString("message")
            ?: json?.nullableString("error_description")
            ?: "Google Drive API error ($status)"
        return DriveException(status, reason, message)
    }

    private fun parseFileEntry(obj: JSONObject): DriveFileEntry? {
        val id = obj.nullableString("id") ?: return null
        val name = obj.nullableString("name").orEmpty()
        val mimeType = obj.nullableString("mimeType").orEmpty()
        val sizeBytes = obj.optString("size").toLongOrNull() ?: obj.optLong("size", 0L)
        val modifiedMs = obj.nullableString("modifiedTime")?.let { raw ->
            runCatching { Instant.parse(raw).toEpochMilli() }.getOrNull()
        } ?: 0L
        val parentsArr = obj.optJSONArray("parents")
        val parents = if (parentsArr == null) emptyList() else List(parentsArr.length()) { idx ->
            parentsArr.optString(idx)
        }.filter { it.isNotBlank() }
        return DriveFileEntry(
            id = id,
            name = name,
            mimeType = mimeType,
            sizeBytes = sizeBytes.coerceAtLeast(0L),
            modifiedTimeMs = modifiedMs,
            md5Checksum = obj.nullableString("md5Checksum"),
            parents = parents,
        )
    }

    private fun readLimitedUtf8(stream: InputStream?, maxBytes: Int = 512 * 1024): String {
        if (stream == null) return ""
        val buffer = ByteArray(8192)
        val out = ByteArrayOutputStream()
        var total = 0
        stream.use { input ->
            while (total < maxBytes) {
                val read = input.read(buffer, 0, minOf(buffer.size, maxBytes - total))
                if (read < 0) break
                out.write(buffer, 0, read)
                total += read
            }
        }
        return String(out.toByteArray(), Charsets.UTF_8)
    }

    private fun moveAtomically(temp: File, target: File) {
        try {
            Files.move(temp.toPath(), target.toPath(), StandardCopyOption.REPLACE_EXISTING, StandardCopyOption.ATOMIC_MOVE)
        } catch (_: Exception) {
            Files.move(temp.toPath(), target.toPath(), StandardCopyOption.REPLACE_EXISTING)
        }
    }

    private fun escapeQueryValue(raw: String): String =
        raw.replace("\\", "\\\\").replace("'", "\\'")

    companion object {
        const val DRIVE_API_BASE = "https://www.googleapis.com/drive/v3"
        const val DRIVE_UPLOAD_BASE = "https://www.googleapis.com/upload/drive/v3"
        const val FOLDER_MIME = "application/vnd.google-apps.folder"
        const val AETHER_ROOT_NAME = "Aether"
        const val PROJECTS_FOLDER_NAME = "projects"
        const val PRESETS_FOLDER_NAME = "presets"
        const val FONTS_FOLDER_NAME = "fonts"
        const val MULTIPART_THRESHOLD_BYTES = 5L * 1024L * 1024L
        private const val RESUMABLE_CHUNK_BYTES = 1024 * 1024
        private const val FILE_FIELDS = "id,name,mimeType,size,modifiedTime,md5Checksum,parents"
    }
}
