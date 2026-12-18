package app.absentmotion.fonts

import androidx.annotation.StringRes
import app.absentmotion.R
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import java.io.ByteArrayOutputStream
import java.io.IOException
import java.io.InputStream
import java.net.HttpURLConnection
import java.net.URL
import java.net.URLEncoder
import java.util.zip.GZIPInputStream

enum class DaFontCategory(@StringRes val label: Int, val url: String) {
    Top(R.string.dafont_category_top, "https://www.dafont.com/top.php"),
    New(R.string.dafont_category_new, "https://www.dafont.com/new.php"),
    Handwritten(R.string.dafont_category_handwritten, "https://www.dafont.com/theme.php?cat=603"),
    Calligraphy(R.string.dafont_category_calligraphy, "https://www.dafont.com/theme.php?cat=601"),
    Brush(R.string.dafont_category_brush, "https://www.dafont.com/theme.php?cat=604"),
    Graffiti(R.string.dafont_category_graffiti, "https://www.dafont.com/theme.php?cat=606"),
    SansSerif(R.string.dafont_category_sans_serif, "https://www.dafont.com/theme.php?cat=501"),
    Serif(R.string.dafont_category_serif, "https://www.dafont.com/theme.php?cat=502"),
    Cartoon(R.string.dafont_category_cartoon, "https://www.dafont.com/theme.php?cat=101"),
    Comic(R.string.dafont_category_comic, "https://www.dafont.com/theme.php?cat=102"),
    Retro(R.string.dafont_category_retro, "https://www.dafont.com/theme.php?cat=115"),
    Horror(R.string.dafont_category_horror, "https://www.dafont.com/theme.php?cat=110"),
    Decorative(R.string.dafont_category_decorative, "https://www.dafont.com/theme.php?cat=118"),
    Typewriter(R.string.dafont_category_typewriter, "https://www.dafont.com/theme.php?cat=113"),
    SciFi(R.string.dafont_category_scifi, "https://www.dafont.com/theme.php?cat=303"),
    Medieval(R.string.dafont_category_medieval, "https://www.dafont.com/theme.php?cat=401"),
    OldSchool(R.string.dafont_category_old_school, "https://www.dafont.com/theme.php?cat=104"),
}

data class DaFontEntry(val name: String, val license: String, val previewUrl: String?, val downloadUrl: String)

data class DaFontPage(val entries: List<DaFontEntry>, val nextPage: Int?)

object DaFontClient {
    private const val REFERER = "https://www.dafont.com/"
    private const val USER_AGENT = "Mozilla/5.0 (Linux; Android 14; Pixel 8) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/124.0 Mobile Safari/537.36"
    private const val MAX_PAGE_BYTES = 4 * 1024 * 1024
    private const val MAX_PREVIEW_BYTES = 6 * 1024 * 1024
    private const val TIMEOUT_MS = 20_000
    private val SupportedExtensions = setOf("ttf", "otf")
    private val EntrySplit = Regex("""<a name="\d+"></a>""")
    private val StrongName = Regex("""<a[^>]+href="[^"]*\.font"[^>]*>\s*<strong[^>]*>(.*?)</strong>""", setOf(RegexOption.IGNORE_CASE, RegexOption.DOT_MATCHES_ALL))
    private val LeftBlock = Regex("""<div class="lv1left[^"]*">(.*?)</div>""", setOf(RegexOption.IGNORE_CASE, RegexOption.DOT_MATCHES_ALL))
    private val ContainSpan = Regex("""<span[^>]*class="[^"]*contain[^"]*"[^>]*>.*?</span>""", setOf(RegexOption.IGNORE_CASE, RegexOption.DOT_MATCHES_ALL))
    private val Tags = Regex("""<[^>]+>""")
    private val PreviewUrl = Regex("""background-image\s*:\s*url\(\s*['"]?([^'")]+)['"]?\s*\)""", RegexOption.IGNORE_CASE)
    private val Anchor = Regex("""<a\b[^>]*>.*?</a>""", setOf(RegexOption.IGNORE_CASE, RegexOption.DOT_MATCHES_ALL))
    private val Href = Regex("""\bhref\s*=\s*"([^"]*)"""", RegexOption.IGNORE_CASE)
    private val ClassAttr = Regex("""\bclass\s*=\s*"([^"]*)"""", RegexOption.IGNORE_CASE)
    private val PageLink = Regex("""href="[^"]*[?&](?:amp;)?page=(\d+)""", RegexOption.IGNORE_CASE)
    private val NumericEntity = Regex("""&#(?:x([0-9a-fA-F]+)|(\d+));""")
    private val LetterEntity = Regex("""&([a-zA-Z]+);""")
    private val Entities = mapOf(
        "amp" to "&", "lt" to "<", "gt" to ">", "quot" to "\"", "apos" to "'", "nbsp" to " ",
        "euro" to "€", "hellip" to "…", "ndash" to "–", "mdash" to "—", "rsquo" to "’",
        "lsquo" to "‘", "ldquo" to "“", "rdquo" to "”", "copy" to "©", "reg" to "®",
        "trade" to "™", "times" to "×", "deg" to "°", "agrave" to "à", "aacute" to "á",
        "acirc" to "â", "auml" to "ä", "atilde" to "ã", "aring" to "å", "aelig" to "æ",
        "ccedil" to "ç", "egrave" to "è", "eacute" to "é", "ecirc" to "ê", "euml" to "ë",
        "igrave" to "ì", "iacute" to "í", "icirc" to "î", "iuml" to "ï", "ntilde" to "ñ",
        "ograve" to "ò", "oacute" to "ó", "ocirc" to "ô", "otilde" to "õ", "ouml" to "ö",
        "oslash" to "ø", "ugrave" to "ù", "uacute" to "ú", "ucirc" to "û", "uuml" to "ü",
        "yacute" to "ý", "yuml" to "ÿ", "szlig" to "ß", "oelig" to "œ",
    )

    fun pageUrl(category: DaFontCategory, query: String, page: Int): String {
        val text = query.trim()
        val number = page.coerceAtLeast(1)
        if (text.isNotEmpty()) {
            return "https://www.dafont.com/search.php?q=${URLEncoder.encode(text, Charsets.UTF_8.name())}&page=$number"
        }
        val base = category.url
        if (number <= 1) return base
        return base + (if ('?' in base) '&' else '?') + "page=$number"
    }

    suspend fun load(category: DaFontCategory, query: String, page: Int): DaFontPage = withContext(Dispatchers.IO) {
        val html = String(fetch(pageUrl(category, query, page), MAX_PAGE_BYTES), Charsets.ISO_8859_1)
        parsePage(html, page.coerceAtLeast(1))
    }

    suspend fun preview(url: String): ByteArray = withContext(Dispatchers.IO) {
        fetch(url, MAX_PREVIEW_BYTES)
    }

    suspend fun download(entry: DaFontEntry): List<Pair<String, ByteArray>> = withContext(Dispatchers.IO) {
        val raw = fetch(entry.downloadUrl, MAX_ZIP_BYTES)
        if (!isZip(raw)) throw IOException("Not a zip archive")
        val extracted = try {
            zipFonts(raw)
        } catch (e: FontImportError) {
            throw IOException(e.problem.name)
        }
        val fonts = extracted.filter { (name, _) -> name.substringAfterLast('.', "").lowercase() in SupportedExtensions }
        if (fonts.isEmpty()) throw IOException("No supported fonts")
        fonts
    }

    fun parsePage(html: String, page: Int): DaFontPage {
        val entries = EntrySplit.split(html).drop(1).mapNotNull(::parseEntry).distinctBy { it.downloadUrl }
        val next = PageLink.findAll(html).mapNotNull { it.groupValues[1].toIntOrNull() }.filter { it > page }.minOrNull()
        return DaFontPage(entries, next)
    }

    private fun parseEntry(block: String): DaFontEntry? {
        val download = Anchor.findAll(block).firstNotNullOfOrNull { match ->
            val tag = match.value
            val classes = ClassAttr.find(tag)?.groupValues?.get(1)?.split(' ')?.filter { it.isNotBlank() }.orEmpty()
            if ("dl" in classes) Href.find(tag)?.groupValues?.get(1)?.let(::normalizeUrl) else null
        } ?: return null
        val strongName = StrongName.find(block)?.groupValues?.get(1)?.let(::cleanText)?.takeIf { it.isNotEmpty() }
        val fallbackName = LeftBlock.find(block)?.groupValues?.get(1)?.let { left ->
            cleanText(left.substringBefore(" by ").replace(ContainSpan, ""))
        }?.takeIf { it.isNotEmpty() }
        val name = strongName ?: fallbackName ?: return null
        val license = Anchor.findAll(block).firstNotNullOfOrNull { match ->
            val tag = match.value
            val href = Href.find(tag)?.groupValues?.get(1).orEmpty()
            if ("faq.php#copyright" in href) {
                val body = tag.substringAfter('>', "").substringBeforeLast("</a>", tag.substringAfter('>', ""))
                cleanText(body).takeIf { it.isNotEmpty() }
            } else null
        }.orEmpty()
        val preview = PreviewUrl.find(block)?.groupValues?.get(1)?.let(::normalizeUrl)
        return DaFontEntry(name, license, preview, download)
    }

    private fun cleanText(value: String): String = decode(value.replace(Tags, "")).replace('\u00A0', ' ').trim()

    private fun decode(value: String): String = value
        .replace(NumericEntity) { match ->
            val code = match.groupValues[1].takeIf { it.isNotEmpty() }?.toIntOrNull(16) ?: match.groupValues[2].toIntOrNull()
            if (code != null && code in 1..0x10FFFF && code !in 0xD800..0xDFFF) String(Character.toChars(code)) else match.value
        }
        .replace(LetterEntity) { match -> Entities[match.groupValues[1].lowercase()] ?: match.value }

    private fun normalizeUrl(raw: String): String? {
        val text = decode(raw).trim().trim('"', '\'')
        if (text.isEmpty()) return null
        return when {
            text.startsWith("//") -> "https:$text"
            text.startsWith("/") -> "https://www.dafont.com$text"
            text.startsWith("http://") -> "https://" + text.removePrefix("http://")
            text.startsWith("https://") -> text
            else -> "https://www.dafont.com/$text"
        }
    }

    private fun fetch(url: String, limit: Int): ByteArray {
        var current = URL(url)
        var redirects = 0
        while (redirects < 5) {
            redirects++
            val connection = current.openConnection() as HttpURLConnection
            connection.instanceFollowRedirects = false
            connection.connectTimeout = TIMEOUT_MS
            connection.readTimeout = TIMEOUT_MS
            connection.requestMethod = "GET"
            connection.setRequestProperty("User-Agent", USER_AGENT)
            connection.setRequestProperty("Referer", REFERER)
            connection.setRequestProperty("Accept", "text/html,application/xhtml+xml,application/xml;q=0.9,image/avif,image/webp,*/*;q=0.8")
            connection.setRequestProperty("Accept-Language", "en-US,en;q=0.9")
            try {
                val code = connection.responseCode
                if (code == 200) {
                    val stream = connection.inputStream
                    val gzip = connection.getContentEncoding()?.lowercase()?.contains("gzip") == true
                    return if (gzip) GZIPInputStream(stream).use { readLimited(it, limit) } else stream.use { readLimited(it, limit) }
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
        val buffer = ByteArray(16 * 1024)
        var total = 0
        while (true) {
            val read = input.read(buffer)
            if (read < 0) break
            total += read
            if (total > limit) throw IOException("Response too large")
            out.write(buffer, 0, read)
        }
        return out.toByteArray()
    }
}
