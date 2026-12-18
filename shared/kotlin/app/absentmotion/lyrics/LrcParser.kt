package app.absentmotion.lyrics

import app.absentmotion.R

internal enum class LyricLanguage(val labelRes: Int) {
    Punjabi(R.string.lyrics_lang_punjabi),
    Hindi(R.string.lyrics_lang_hindi),
    English(R.string.lyrics_lang_english),
}

internal data class LyricLine(
    val startMs: Int?,
    val endMs: Int?,
    val text: String,
)

internal data class LyricSearchResult(
    val id: Long,
    val trackName: String,
    val artistName: String,
    val albumName: String,
    val durationSec: Double,
    val syncedLyrics: String?,
    val plainLyrics: String?,
) {
    val isSynced: Boolean get() = !syncedLyrics.isNullOrBlank()
}

internal object LrcParser {
    private val TimeTag = Regex("""\[(\d{1,3}):(\d{2})(?:[.:](\d{1,3}))?]""")
    private val MetaTag = Regex("""^\[[a-zA-Z]+:.*]$""")

    fun parseLrc(raw: String, fallbackDurationMs: Int? = null): List<LyricLine> {
        val parsed = ArrayList<Pair<Int, String>>()
        for (line in raw.removePrefix("\uFEFF").split("\r\n", "\n", "\r")) {
            val trimmed = line.trim()
            if (trimmed.isEmpty()) continue
            val tags = TimeTag.findAll(trimmed).toList()
            if (tags.isEmpty()) continue
            val lyric = TimeTag.replace(trimmed, "").trim()
            if (lyric.isEmpty()) continue
            for (tag in tags) {
                val min = tag.groupValues[1].toIntOrNull() ?: continue
                val sec = tag.groupValues[2].toIntOrNull() ?: continue
                val fracRaw = tag.groupValues[3]
                val msFrac = when (fracRaw.length) {
                    0 -> 0
                    1 -> (fracRaw.toIntOrNull() ?: 0) * 100
                    2 -> (fracRaw.toIntOrNull() ?: 0) * 10
                    else -> fracRaw.take(3).toIntOrNull() ?: 0
                }
                val startMs = ((min * 60L + sec) * 1000L + msFrac).coerceIn(0L, Int.MAX_VALUE.toLong()).toInt()
                parsed += startMs to lyric
            }
        }
        if (parsed.isEmpty()) return emptyList()
        val sorted = parsed.sortedBy { it.first }
        return sorted.mapIndexed { idx, (start, text) ->
            val nextStart = sorted.getOrNull(idx + 1)?.first
            val end = when {
                nextStart != null && nextStart > start -> nextStart
                fallbackDurationMs != null && fallbackDurationMs > start -> minOf(fallbackDurationMs, start + 5000)
                else -> start + 3000
            }
            LyricLine(start, end, text)
        }
    }

    fun parsePlain(raw: String): List<LyricLine> =
        raw.removePrefix("\uFEFF")
            .split("\r\n", "\n", "\r")
            .map { it.trim() }
            .filter { it.isNotEmpty() && !MetaTag.matches(it) }
            .map { LyricLine(null, null, TimeTag.replace(it, "").trim()) }
            .filter { it.text.isNotEmpty() }

    fun toLrc(lines: List<LyricLine>): String = buildString {
        for (line in lines) {
            val ms = line.startMs ?: continue
            val totalSec = ms / 1000
            val min = totalSec / 60
            val sec = totalSec % 60
            val centis = (ms % 1000) / 10
            append('[')
            append(min.toString().padStart(2, '0'))
            append(':')
            append(sec.toString().padStart(2, '0'))
            append('.')
            append(centis.toString().padStart(2, '0'))
            append("] ")
            append(line.text)
            append('\n')
        }
    }

    fun formatTimestamp(ms: Int): String {
        val safe = ms.coerceAtLeast(0)
        val totalSec = safe / 1000
        val min = totalSec / 60
        val sec = totalSec % 60
        val centis = (safe % 1000) / 10
        return "${min.toString().padStart(2, '0')}:${sec.toString().padStart(2, '0')}.${centis.toString().padStart(2, '0')}"
    }
}

internal fun cleanTrackSuggestion(rawName: String): String {
    val noExt = rawName.substringBeforeLast('.').trim()
    val noBrackets = noExt
        .replace(Regex("""\[[^]]*]"""), " ")
        .replace(Regex("""\([^)]*\)"""), " ")
    val cleaned = noBrackets
        .replace('_', ' ')
        .replace(Regex("""\b(official\s*video|official\s*audio|lyric\s*video|lyrics|full\s*song|slowed|reverb|lofi|bass\s*boosted|mp3|wav|m4a|flac|320kbps|128kbps|4k|hd)\b""", RegexOption.IGNORE_CASE), " ")
        .replace(Regex("""\s+-\s+"""), " ")
        .replace(Regex("""\s+"""), " ")
        .trim(' ', '-', '|', '_')
    return cleaned.ifBlank { noExt }
}
