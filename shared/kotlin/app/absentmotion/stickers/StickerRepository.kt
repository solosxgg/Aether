package app.absentmotion.stickers

import android.provider.OpenableColumns
import androidx.compose.ui.graphics.ImageBitmap
import app.absentmotion.BuildConfig
import app.absentmotion.platform.BitmapFactory
import app.absentmotion.platform.Context
import app.absentmotion.platform.Uri
import app.absentmotion.platform.asImageBitmap
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock
import kotlinx.coroutines.withContext
import org.json.JSONArray
import org.json.JSONObject
import java.io.ByteArrayOutputStream
import java.io.File
import java.io.IOException
import java.io.InputStream
import java.net.HttpURLConnection
import java.net.URL
import java.net.URLEncoder
import java.security.MessageDigest
import java.util.UUID

enum class OnlineStickerSource {
    Animated,
    Simple,
    Giphy,
}

enum class StickerApiErrorKind {
    MissingKey,
    InvalidKey,
    RateLimited,
    Network,
}

class StickerApiException(val kind: StickerApiErrorKind, message: String) : IOException(message)

data class OnlineSticker(
    val id: String,
    val title: String,
    val width: Int,
    val height: Int,
    val previewUrl: String,
    val mediaUrl: String,
    val extension: String,
    val source: String = "noto",
)

data class OnlineStickerPage(
    val items: List<OnlineSticker>,
    val nextOffset: Int?,
)

data class LocalSticker(
    val id: String,
    val title: String,
    val fileName: String,
    val mime: String,
    val width: Int,
    val height: Int,
    val downloadedAt: Long,
    val lastUsedAt: Long,
    val favorite: Boolean,
    val source: String,
    val remoteUrl: String,
    val previewUrl: String,
)

object StickerRepository {
    private const val PREFS_NAME = "stickers"
    private const val KEY_API = "giphy_api_key"
    private const val PAGE_SIZE = 30
    private const val CATALOG_PAGE_SIZE = 40
    private const val CATALOG_TTL_MS = 7L * 24L * 60L * 60L * 1000L
    private const val NOTO_CATALOG_URL = "https://googlefonts.github.io/noto-emoji-animation/data/api.json"
    private const val OPENMOJI_CATALOG_URL = "https://cdn.jsdelivr.net/npm/openmoji@15.0.0/data/openmoji.json"
    private const val TIMEOUT_MS = 18_000
    private const val MAX_JSON_BYTES = 4 * 1024 * 1024
    private const val MAX_THUMB_BYTES = 4 * 1024 * 1024
    private const val MAX_MEDIA_BYTES = 16 * 1024 * 1024
    private const val MAX_DISK_THUMBS = 240
    private const val THUMB_SIDE = 240

    private data class CatalogItem(val sticker: OnlineSticker, val searchText: String)

    private val catalogLock = Mutex()
    private val remoteCatalogLock = Mutex()
    private var notoCatalogCache: List<CatalogItem>? = null
    private var openMojiCatalogCache: List<CatalogItem>? = null
    private val thumbMemory = object : LinkedHashMap<String, ImageBitmap>(64, 0.75f, true) {
        override fun removeEldestEntry(eldest: MutableMap.MutableEntry<String, ImageBitmap>): Boolean = size > 64
    }

    fun savedApiKey(context: Context): String =
        context.getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE).getString(KEY_API, "").orEmpty().trim()

    fun setSavedApiKey(context: Context, key: String) {
        val clean = key.trim()
        val editor = context.getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE).edit()
        if (clean.isEmpty()) editor.remove(KEY_API) else editor.putString(KEY_API, clean)
        editor.apply()
    }

    fun effectiveApiKey(context: Context): String =
        savedApiKey(context).ifBlank { BuildConfig.GIPHY_API_KEY }.trim()

    fun cachedThumbnail(key: String): ImageBitmap? = synchronized(thumbMemory) { thumbMemory[key] }

    private fun putThumbnail(key: String, bitmap: ImageBitmap) {
        synchronized(thumbMemory) { thumbMemory[key] = bitmap }
    }

    fun rootDir(context: Context): File = File(context.filesDir, "stickers").apply { mkdirs() }

    private fun mediaDir(context: Context): File = File(rootDir(context), "media").apply { mkdirs() }

    private fun thumbsDir(context: Context): File = File(rootDir(context), "thumbs").apply { mkdirs() }

    private fun remoteCatalogDir(context: Context): File = File(rootDir(context), "catalog").apply { mkdirs() }

    private fun catalogFile(context: Context): File = File(rootDir(context), "catalog.json")

    fun localFile(context: Context, sticker: LocalSticker): File = File(mediaDir(context), sticker.fileName)

    fun trendingUrl(apiKey: String, offset: Int, limit: Int = PAGE_SIZE): String =
        "https://api.giphy.com/v1/stickers/trending?api_key=${encode(apiKey)}&limit=$limit&offset=${offset.coerceAtLeast(0)}&rating=pg-13"

    fun searchUrl(apiKey: String, query: String, offset: Int, limit: Int = PAGE_SIZE): String =
        "https://api.giphy.com/v1/stickers/search?api_key=${encode(apiKey)}&q=${encode(query)}&limit=$limit&offset=${offset.coerceAtLeast(0)}&rating=pg-13"

    suspend fun fetchOnlinePage(
        context: Context,
        source: OnlineStickerSource,
        apiKey: String,
        query: String?,
        offset: Int,
    ): OnlineStickerPage = when (source) {
        OnlineStickerSource.Animated -> filterAndSlice(loadNotoCatalog(context), query, offset)
        OnlineStickerSource.Simple -> filterAndSlice(loadOpenMojiCatalog(context), query, offset)
        OnlineStickerSource.Giphy -> fetchPage(apiKey, query, offset)
    }

    private suspend fun loadNotoCatalog(context: Context): List<CatalogItem> = remoteCatalogLock.withLock {
        notoCatalogCache?.let { return it }
        withContext(Dispatchers.IO) {
            notoCatalogCache?.let { return@withContext it }
            val json = loadCatalogJson(context, "noto_animated.json", NOTO_CATALOG_URL)
            val parsed = parseNotoCatalog(json)
            notoCatalogCache = parsed
            parsed
        }
    }

    private suspend fun loadOpenMojiCatalog(context: Context): List<CatalogItem> = remoteCatalogLock.withLock {
        openMojiCatalogCache?.let { return it }
        withContext(Dispatchers.IO) {
            openMojiCatalogCache?.let { return@withContext it }
            val json = loadCatalogJson(context, "openmoji.json", OPENMOJI_CATALOG_URL)
            val parsed = parseOpenMojiCatalog(json)
            openMojiCatalogCache = parsed
            parsed
        }
    }

    private fun loadCatalogJson(context: Context, fileName: String, url: String): String {
        val file = File(remoteCatalogDir(context), fileName)
        val now = System.currentTimeMillis()
        if (file.isFile && file.length() > 0L && now - file.lastModified() < CATALOG_TTL_MS) {
            val cached = runCatching { file.readText(Charsets.UTF_8) }.getOrNull()
            if (!cached.isNullOrBlank()) return cached
        }
        return try {
            val raw = fetchApi(url, MAX_JSON_BYTES)
            val text = String(raw, Charsets.UTF_8)
            runCatching { writeAtomic(file, raw) }
            text
        } catch (e: Exception) {
            if (file.isFile && file.length() > 0L) {
                val stale = runCatching { file.readText(Charsets.UTF_8) }.getOrNull()
                if (!stale.isNullOrBlank()) return stale
            }
            throw e
        }
    }

    private fun parseNotoCatalog(jsonText: String): List<CatalogItem> {
        val root = JSONObject(jsonText)
        val icons = root.optJSONArray("icons") ?: return emptyList()
        val out = ArrayList<CatalogItem>(icons.length())
        for (i in 0 until icons.length()) {
            val obj = icons.optJSONObject(i) ?: continue
            val codepoint = obj.optString("codepoint").trim()
            if (codepoint.isEmpty()) continue
            val name = obj.optString("name").trim()
            val tagsArr = obj.optJSONArray("tags")
            val catsArr = obj.optJSONArray("categories")
            val tagList = ArrayList<String>()
            if (tagsArr != null) {
                for (j in 0 until tagsArr.length()) {
                    val t = tagsArr.optString(j).trim()
                    if (t.isNotEmpty()) tagList.add(t)
                }
            }
            val catList = ArrayList<String>()
            if (catsArr != null) {
                for (j in 0 until catsArr.length()) {
                    val c = catsArr.optString(j).trim()
                    if (c.isNotEmpty()) catList.add(c)
                }
            }
            val rawTitle = tagList.firstOrNull()
                ?.trim(':')
                ?.replace('-', ' ')
                ?.replace('_', ' ')
                ?.trim()
                ?.takeIf { it.isNotEmpty() }
                ?: name.removePrefix("emoji_u").replace('_', ' ').trim().ifEmpty { codepoint }
            val url = "https://fonts.gstatic.com/s/e/notoemoji/latest/$codepoint/512.webp"
            val search = buildString {
                append(rawTitle).append(' ')
                append(name).append(' ')
                append(codepoint).append(' ')
                tagList.forEach { append(it).append(' ') }
                catList.forEach { append(it).append(' ') }
            }.lowercase()
            out.add(
                CatalogItem(
                    sticker = OnlineSticker(
                        id = "noto_$codepoint",
                        title = rawTitle,
                        width = 512,
                        height = 512,
                        previewUrl = url,
                        mediaUrl = url,
                        extension = "webp",
                        source = "noto",
                    ),
                    searchText = search,
                ),
            )
        }
        return out
    }

    private fun parseOpenMojiCatalog(jsonText: String): List<CatalogItem> {
        val array = JSONArray(jsonText)
        val out = ArrayList<CatalogItem>(array.length())
        for (i in 0 until array.length()) {
            val obj = array.optJSONObject(i) ?: continue
            if (obj.optString("skintone").isNotBlank()) continue
            val hexcode = obj.optString("hexcode").trim()
            if (hexcode.isEmpty()) continue
            val annotation = obj.optString("annotation").trim()
            val tags = obj.optString("tags").trim()
            val openmojiTags = obj.optString("openmoji_tags").trim()
            val group = obj.optString("group").trim()
            val subgroups = obj.optString("subgroups").trim()
            val title = annotation.ifEmpty { hexcode }
            val previewUrl = "https://cdn.jsdelivr.net/gh/hfg-gmuend/openmoji@15.0.0/color/72x72/$hexcode.png"
            val mediaUrl = "https://cdn.jsdelivr.net/gh/hfg-gmuend/openmoji@15.0.0/color/618x618/$hexcode.png"
            val search = "$annotation $tags $openmojiTags $group $subgroups $hexcode".lowercase()
            out.add(
                CatalogItem(
                    sticker = OnlineSticker(
                        id = "openmoji_$hexcode",
                        title = title,
                        width = 618,
                        height = 618,
                        previewUrl = previewUrl,
                        mediaUrl = mediaUrl,
                        extension = "png",
                        source = "openmoji",
                    ),
                    searchText = search,
                ),
            )
        }
        return out
    }

    private fun filterAndSlice(items: List<CatalogItem>, query: String?, offset: Int): OnlineStickerPage {
        val terms = query?.trim()?.lowercase()?.split(Regex("\\s+"))?.filter { it.isNotEmpty() }.orEmpty()
        val filtered = if (terms.isEmpty()) {
            items
        } else {
            items.filter { entry -> terms.all { term -> entry.searchText.contains(term) } }
        }
        val start = offset.coerceAtLeast(0).coerceAtMost(filtered.size)
        val end = (start + CATALOG_PAGE_SIZE).coerceAtMost(filtered.size)
        val pageItems = filtered.subList(start, end).map { it.sticker }
        val next = if (end < filtered.size) end else null
        return OnlineStickerPage(pageItems, next)
    }

    suspend fun fetchPage(apiKey: String, query: String?, offset: Int): OnlineStickerPage = withContext(Dispatchers.IO) {
        val key = apiKey.trim()
        if (key.isEmpty()) throw StickerApiException(StickerApiErrorKind.MissingKey, "Missing GIPHY API key")
        val cleanQuery = query?.trim().orEmpty()
        val url = if (cleanQuery.isEmpty()) trendingUrl(key, offset) else searchUrl(key, cleanQuery, offset)
        val raw = fetchApi(url, MAX_JSON_BYTES)
        parsePage(String(raw, Charsets.UTF_8), offset)
    }

    internal fun parsePage(jsonText: String, requestedOffset: Int): OnlineStickerPage {
        val root = JSONObject(jsonText)
        val data = root.optJSONArray("data") ?: JSONArray()
        val items = ArrayList<OnlineSticker>(data.length())
        for (i in 0 until data.length()) {
            val obj = data.optJSONObject(i) ?: continue
            parseSticker(obj)?.let(items::add)
        }
        val pagination = root.optJSONObject("pagination")
        val count = pagination?.optInt("count", items.size) ?: items.size
        val total = pagination?.optInt("total_count", 0) ?: 0
        val offset = pagination?.optInt("offset", requestedOffset) ?: requestedOffset
        val next = if (items.isNotEmpty() && count > 0 && offset + count < total) offset + count else null
        return OnlineStickerPage(items, next)
    }

    private fun parseSticker(obj: JSONObject): OnlineSticker? {
        val id = obj.optString("id").trim()
        if (id.isEmpty()) return null
        val images = obj.optJSONObject("images") ?: return null
        val original = images.optJSONObject("original")
        val fixedWidth = images.optJSONObject("fixed_width")
        val fixedHeight = images.optJSONObject("fixed_height")
        val downsizedMedium = images.optJSONObject("downsized_medium")

        val mediaSelection = listOfNotNull(
            pickRendition(original, preferWebp = true),
            pickRendition(fixedWidth, preferWebp = true),
            pickRendition(downsizedMedium, preferWebp = false),
            pickRendition(original, preferWebp = false),
            pickRendition(fixedHeight, preferWebp = true),
            pickRendition(fixedWidth, preferWebp = false),
        ).firstOrNull() ?: return null

        val previewUrl = listOfNotNull(
            pickRendition(images.optJSONObject("fixed_width_small_still"), preferWebp = true)?.url,
            pickRendition(images.optJSONObject("fixed_width_small_still"), preferWebp = false)?.url,
            pickRendition(images.optJSONObject("fixed_height_small_still"), preferWebp = true)?.url,
            pickRendition(images.optJSONObject("fixed_height_small_still"), preferWebp = false)?.url,
            pickRendition(images.optJSONObject("fixed_width_small"), preferWebp = true)?.url,
            pickRendition(images.optJSONObject("fixed_width_small"), preferWebp = false)?.url,
            images.optJSONObject("preview_webp")?.optString("url")?.takeIf { it.isNotBlank() },
            mediaSelection.url,
        ).first()

        val fallbackW = parseDim(original?.optString("width")) ?: 480
        val fallbackH = parseDim(original?.optString("height")) ?: 480
        val width = mediaSelection.width.takeIf { it > 0 } ?: fallbackW
        val height = mediaSelection.height.takeIf { it > 0 } ?: fallbackH
        val title = obj.optString("title").trim().ifEmpty { "Sticker $id" }
        return OnlineSticker(
            id = id,
            title = title,
            width = width,
            height = height,
            previewUrl = previewUrl,
            mediaUrl = mediaSelection.url,
            extension = mediaSelection.extension,
            source = "giphy",
        )
    }

    private data class RenditionPick(val url: String, val width: Int, val height: Int, val extension: String)

    private fun pickRendition(node: JSONObject?, preferWebp: Boolean): RenditionPick? {
        if (node == null) return null
        val url = if (preferWebp) {
            node.optString("webp").trim().takeIf { it.startsWith("http") }
                ?: node.optString("url").trim().takeIf { it.startsWith("http") && urlExtension(it) == "webp" }
        } else {
            node.optString("url").trim().takeIf { it.startsWith("http") }
        } ?: return null
        val ext = if (preferWebp) "webp" else urlExtension(url)
        val w = parseDim(node.optString("width")) ?: 0
        val h = parseDim(node.optString("height")) ?: 0
        return RenditionPick(url, w, h, ext)
    }

    private fun parseDim(raw: String?): Int? = raw?.trim()?.toIntOrNull()?.takeIf { it > 0 }

    private fun urlExtension(url: String): String {
        val clean = url.substringBefore('?').substringBefore('#').lowercase()
        val ext = clean.substringAfterLast('.', "")
        return when (ext) {
            "webp", "gif", "png", "jpg", "jpeg" -> ext
            else -> "gif"
        }
    }

    suspend fun loadThumbnail(context: Context, key: String, remoteUrl: String?, localFile: File?): ImageBitmap? {
        cachedThumbnail(key)?.let { return it }
        return withContext(Dispatchers.IO) {
            cachedThumbnail(key)?.let { return@withContext it }
            if (localFile != null && localFile.isFile) {
                val localBytes = runCatching { localFile.takeIf { it.length() in 1L..MAX_MEDIA_BYTES }?.readBytes() }.getOrNull()
                if (localBytes != null) {
                    decodeThumbBitmap(localBytes)?.let { bmp ->
                        putThumbnail(key, bmp)
                        return@withContext bmp
                    }
                }
            }
            val thumbFile = File(thumbsDir(context), sha256Short(key) + ".img")
            if (thumbFile.isFile && thumbFile.length() in 1L..MAX_THUMB_BYTES) {
                val diskBytes = runCatching { thumbFile.readBytes() }.getOrNull()
                if (diskBytes != null) {
                    val bmp = decodeThumbBitmap(diskBytes)
                    if (bmp != null) {
                        putThumbnail(key, bmp)
                        return@withContext bmp
                    }
                    thumbFile.delete()
                }
            }
            val url = remoteUrl?.takeIf { it.startsWith("http") } ?: return@withContext null
            val bytes = runCatching { fetchBytes(url, MAX_THUMB_BYTES) }.getOrNull() ?: return@withContext null
            val bmp = decodeThumbBitmap(bytes) ?: return@withContext null
            runCatching {
                writeAtomic(thumbFile, bytes)
                pruneThumbsIfNeeded(thumbsDir(context))
            }
            putThumbnail(key, bmp)
            bmp
        }
    }

    private fun decodeThumbBitmap(bytes: ByteArray): ImageBitmap? {
        val bounds = android.graphics.BitmapFactory.Options().apply { inJustDecodeBounds = true }
        BitmapFactory.decodeByteArray(bytes, 0, bytes.size, bounds)
        val w = bounds.outWidth
        val h = bounds.outHeight
        if (w <= 0 || h <= 0) {
            return runCatching { BitmapFactory.decodeByteArray(bytes, 0, bytes.size)?.asImageBitmap() }.getOrNull()
        }
        var sample = 1
        val longest = maxOf(w, h)
        while (longest / (sample * 2) >= THUMB_SIDE) sample *= 2
        val opts = android.graphics.BitmapFactory.Options().apply {
            inSampleSize = sample
            inScaled = false
        }
        return runCatching {
            (BitmapFactory.decodeByteArray(bytes, 0, bytes.size, opts)
                ?: BitmapFactory.decodeByteArray(bytes, 0, bytes.size))?.asImageBitmap()
        }.getOrNull()
    }

    suspend fun listLocal(context: Context): List<LocalSticker> = catalogLock.withLock {
        withContext(Dispatchers.IO) { readCatalogLocked(context) }
    }

    suspend fun downloadSticker(context: Context, sticker: OnlineSticker, markFavorite: Boolean? = null): LocalSticker = catalogLock.withLock {
        withContext(Dispatchers.IO) {
            val catalog = readCatalogLocked(context).toMutableList()
            val dir = mediaDir(context)
            val existingIdx = catalog.indexOfFirst { it.id == sticker.id }
            val now = System.currentTimeMillis()
            if (existingIdx >= 0) {
                val current = catalog[existingIdx]
                val file = File(dir, current.fileName)
                if (file.isFile && file.length() > 0L) {
                    val updated = current.copy(
                        lastUsedAt = now,
                        favorite = markFavorite ?: current.favorite,
                    )
                    catalog[existingIdx] = updated
                    writeCatalogLocked(context, catalog)
                    return@withContext updated
                }
            }
            val bytes = fetchBytes(sticker.mediaUrl, MAX_MEDIA_BYTES)
            val detectedExt = detectExtension(bytes) ?: sticker.extension
            val mime = mimeForExtension(detectedExt)
            val fileName = "${safeId(sticker.id)}.$detectedExt"
            val target = File(dir, fileName)
            writeAtomic(target, bytes)
            val dims = measureImage(bytes)
            val w = dims?.first ?: sticker.width
            val h = dims?.second ?: sticker.height
            if (dims == null && !isSupportedImageHeader(bytes)) {
                target.delete()
                throw IOException("Unsupported sticker format")
            }
            val record = LocalSticker(
                id = sticker.id,
                title = sticker.title,
                fileName = fileName,
                mime = mime,
                width = w,
                height = h,
                downloadedAt = now,
                lastUsedAt = now,
                favorite = markFavorite ?: (existingIdx >= 0 && catalog[existingIdx].favorite),
                source = sticker.source,
                remoteUrl = sticker.mediaUrl,
                previewUrl = sticker.previewUrl,
            )
            if (existingIdx >= 0) catalog[existingIdx] = record else catalog.add(0, record)
            writeCatalogLocked(context, catalog)
            record
        }
    }

    suspend fun importLocalSticker(context: Context, uri: Uri): LocalSticker? = catalogLock.withLock {
        withContext(Dispatchers.IO) {
            val bytes = context.contentResolver.openInputStream(uri)?.use { readLimited(it, MAX_MEDIA_BYTES) } ?: return@withContext null
            val ext = detectExtension(bytes) ?: return@withContext null
            val dims = measureImage(bytes) ?: return@withContext null
            var displayName = uri.lastPathSegment?.substringAfterLast('/') ?: ""
            runCatching {
                context.contentResolver.query(uri, arrayOf(OpenableColumns.DISPLAY_NAME), null, null, null)?.use { cursor ->
                    if (cursor.moveToFirst()) displayName = cursor.getString(0) ?: displayName
                }
            }
            val cleanTitle = displayName.substringBeforeLast('.').trim().ifEmpty { "Sticker" }
            val id = "local-${UUID.randomUUID().toString().replace("-", "").take(16)}"
            val fileName = "$id.$ext"
            val target = File(mediaDir(context), fileName)
            writeAtomic(target, bytes)
            val now = System.currentTimeMillis()
            val record = LocalSticker(
                id = id,
                title = cleanTitle,
                fileName = fileName,
                mime = mimeForExtension(ext),
                width = dims.first,
                height = dims.second,
                downloadedAt = now,
                lastUsedAt = now,
                favorite = false,
                source = "local",
                remoteUrl = "",
                previewUrl = "",
            )
            val catalog = readCatalogLocked(context).toMutableList()
            catalog.add(0, record)
            writeCatalogLocked(context, catalog)
            record
        }
    }

    suspend fun toggleFavorite(context: Context, id: String): List<LocalSticker> = catalogLock.withLock {
        withContext(Dispatchers.IO) {
            val catalog = readCatalogLocked(context).map { item ->
                if (item.id == id) item.copy(favorite = !item.favorite) else item
            }
            writeCatalogLocked(context, catalog)
            catalog
        }
    }

    suspend fun toggleFavoriteOnline(context: Context, sticker: OnlineSticker): List<LocalSticker> {
        val existing = listLocal(context).firstOrNull { it.id == sticker.id }
        if (existing != null) {
            return toggleFavorite(context, sticker.id)
        }
        downloadSticker(context, sticker, markFavorite = true)
        return listLocal(context)
    }

    suspend fun markUsed(context: Context, id: String): List<LocalSticker> = catalogLock.withLock {
        withContext(Dispatchers.IO) {
            val now = System.currentTimeMillis()
            val catalog = readCatalogLocked(context).map { item ->
                if (item.id == id) item.copy(lastUsedAt = now) else item
            }
            writeCatalogLocked(context, catalog)
            catalog
        }
    }

    suspend fun deleteLocal(context: Context, id: String): List<LocalSticker> = catalogLock.withLock {
        withContext(Dispatchers.IO) {
            val catalog = readCatalogLocked(context)
            val removed = catalog.filter { it.id == id }
            removed.forEach { localFile(context, it).delete() }
            val kept = catalog.filterNot { it.id == id }
            writeCatalogLocked(context, kept)
            kept
        }
    }

    private fun readCatalogLocked(context: Context): List<LocalSticker> {
        val file = catalogFile(context)
        if (!file.isFile) return emptyList()
        val array = runCatching { JSONArray(file.readText(Charsets.UTF_8)) }.getOrNull() ?: return emptyList()
        val dir = mediaDir(context)
        val out = ArrayList<LocalSticker>(array.length())
        for (i in 0 until array.length()) {
            val obj = array.optJSONObject(i) ?: continue
            val id = obj.optString("id").trim()
            val fileName = obj.optString("fileName").trim()
            if (id.isEmpty() || fileName.isEmpty() || !File(dir, fileName).isFile) continue
            out.add(
                LocalSticker(
                    id = id,
                    title = obj.optString("title").ifBlank { id },
                    fileName = fileName,
                    mime = obj.optString("mime").ifBlank { mimeForExtension(fileName.substringAfterLast('.', "webp")) },
                    width = obj.optInt("width", 480).coerceAtLeast(1),
                    height = obj.optInt("height", 480).coerceAtLeast(1),
                    downloadedAt = obj.optLong("downloadedAt", 0L),
                    lastUsedAt = obj.optLong("lastUsedAt", 0L),
                    favorite = obj.optBoolean("favorite", false),
                    source = obj.optString("source").ifBlank { "giphy" },
                    remoteUrl = obj.optString("remoteUrl"),
                    previewUrl = obj.optString("previewUrl"),
                ),
            )
        }
        return out.sortedByDescending { maxOf(it.lastUsedAt, it.downloadedAt) }
    }

    private fun writeCatalogLocked(context: Context, items: List<LocalSticker>) {
        val array = JSONArray()
        for (item in items) {
            array.put(
                JSONObject()
                    .put("id", item.id)
                    .put("title", item.title)
                    .put("fileName", item.fileName)
                    .put("mime", item.mime)
                    .put("width", item.width)
                    .put("height", item.height)
                    .put("downloadedAt", item.downloadedAt)
                    .put("lastUsedAt", item.lastUsedAt)
                    .put("favorite", item.favorite)
                    .put("source", item.source)
                    .put("remoteUrl", item.remoteUrl)
                    .put("previewUrl", item.previewUrl),
            )
        }
        writeAtomic(catalogFile(context), array.toString().toByteArray(Charsets.UTF_8))
    }

    private fun measureImage(bytes: ByteArray): Pair<Int, Int>? {
        val bounds = android.graphics.BitmapFactory.Options().apply { inJustDecodeBounds = true }
        BitmapFactory.decodeByteArray(bytes, 0, bytes.size, bounds)
        return if (bounds.outWidth > 0 && bounds.outHeight > 0) bounds.outWidth to bounds.outHeight else null
    }

    private fun detectExtension(bytes: ByteArray): String? {
        if (bytes.size >= 6) {
            val h6 = String(bytes, 0, 6, Charsets.ISO_8859_1)
            if (h6 == "GIF87a" || h6 == "GIF89a") return "gif"
        }
        if (bytes.size >= 12 &&
            bytes[0] == 'R'.code.toByte() && bytes[1] == 'I'.code.toByte() && bytes[2] == 'F'.code.toByte() && bytes[3] == 'F'.code.toByte() &&
            bytes[8] == 'W'.code.toByte() && bytes[9] == 'E'.code.toByte() && bytes[10] == 'B'.code.toByte() && bytes[11] == 'P'.code.toByte()
        ) {
            return "webp"
        }
        if (bytes.size >= 8 &&
            bytes[0] == 0x89.toByte() && bytes[1] == 0x50.toByte() && bytes[2] == 0x4E.toByte() && bytes[3] == 0x47.toByte()
        ) {
            return "png"
        }
        if (bytes.size >= 3 && bytes[0] == 0xFF.toByte() && bytes[1] == 0xD8.toByte() && bytes[2] == 0xFF.toByte()) {
            return "jpg"
        }
        return null
    }

    private fun isSupportedImageHeader(bytes: ByteArray): Boolean = detectExtension(bytes) != null

    private fun mimeForExtension(ext: String): String = when (ext.lowercase()) {
        "webp" -> "image/webp"
        "gif" -> "image/gif"
        "png" -> "image/png"
        "jpg", "jpeg" -> "image/jpeg"
        else -> "image/webp"
    }

    private fun safeId(raw: String): String =
        raw.replace(Regex("[^A-Za-z0-9_-]"), "_").take(64).ifEmpty { "sticker" }

    private fun sha256Short(text: String): String {
        val digest = MessageDigest.getInstance("SHA-256").digest(text.toByteArray(Charsets.UTF_8))
        val sb = StringBuilder(32)
        for (i in 0 until 16) {
            val v = digest[i].toInt() and 0xFF
            if (v < 16) sb.append('0')
            sb.append(v.toString(16))
        }
        return sb.toString()
    }

    private fun writeAtomic(target: File, bytes: ByteArray) {
        target.parentFile?.mkdirs()
        val tmp = File(target.parentFile, target.name + ".tmp")
        tmp.writeBytes(bytes)
        if (!tmp.renameTo(target)) {
            target.writeBytes(bytes)
            tmp.delete()
        }
    }

    private fun pruneThumbsIfNeeded(dir: File) {
        val files = dir.listFiles() ?: return
        if (files.size <= MAX_DISK_THUMBS) return
        files.sortedBy { it.lastModified() }.take(files.size - MAX_DISK_THUMBS).forEach { it.delete() }
    }

    private fun encode(value: String): String = URLEncoder.encode(value, Charsets.UTF_8.name())

    private fun fetchApi(url: String, limit: Int): ByteArray {
        val connection = URL(url).openConnection() as HttpURLConnection
        connection.instanceFollowRedirects = true
        connection.connectTimeout = TIMEOUT_MS
        connection.readTimeout = TIMEOUT_MS
        connection.requestMethod = "GET"
        connection.setRequestProperty("Accept", "application/json")
        connection.setRequestProperty("User-Agent", "AetherMotion")
        try {
            val code = connection.responseCode
            when (code) {
                HttpURLConnection.HTTP_OK -> return connection.inputStream.use { readLimited(it, limit) }
                HttpURLConnection.HTTP_UNAUTHORIZED, HttpURLConnection.HTTP_FORBIDDEN ->
                    throw StickerApiException(StickerApiErrorKind.InvalidKey, "HTTP $code")
                429 -> throw StickerApiException(StickerApiErrorKind.RateLimited, "HTTP 429")
                else -> throw StickerApiException(StickerApiErrorKind.Network, "HTTP $code")
            }
        } catch (e: StickerApiException) {
            throw e
        } catch (e: IOException) {
            throw StickerApiException(StickerApiErrorKind.Network, e.message ?: "Network error")
        } finally {
            connection.disconnect()
        }
    }

    private fun fetchBytes(url: String, limit: Int): ByteArray {
        var current = URL(url)
        var redirects = 0
        while (redirects < 5) {
            redirects++
            val connection = current.openConnection() as HttpURLConnection
            connection.instanceFollowRedirects = false
            connection.connectTimeout = TIMEOUT_MS
            connection.readTimeout = TIMEOUT_MS
            connection.requestMethod = "GET"
            connection.setRequestProperty("User-Agent", "AetherMotion")
            try {
                val code = connection.responseCode
                if (code == HttpURLConnection.HTTP_OK) {
                    return connection.inputStream.use { readLimited(it, limit) }
                }
                if (code !in 300..399) throw IOException("HTTP $code")
                val location = connection.getHeaderField("Location")
                if (location.isNullOrBlank()) throw IOException("Missing redirect")
                current = URL(current, location)
            } finally {
                connection.disconnect()
            }
        }
        throw IOException("Too many redirects")
    }

    private fun readLimited(input: InputStream, limit: Int): ByteArray {
        val out = ByteArrayOutputStream()
        val buf = ByteArray(16 * 1024)
        var total = 0
        while (true) {
            val read = input.read(buf)
            if (read < 0) break
            total += read
            if (total > limit) throw IOException("Response too large")
            out.write(buf, 0, read)
        }
        return out.toByteArray()
    }
}
