package app.absentmotion.lyrics

import app.absentmotion.R
import kotlin.math.max
import kotlin.math.min
import kotlin.math.roundToInt

internal enum class LyricSplitMode(val labelRes: Int) {
    LineByLine(R.string.lyrics_split_line),
    WordByWord(R.string.lyrics_split_word),
    TwoWords(R.string.lyrics_split_two),
}

internal object LyricAudioSync {

    private const val MIN_READABLE_WORD_MS = 90
    private const val MAX_READABLE_WORD_MS = 120
    const val DEFAULT_MAX_BRIDGE_GAP_MS = 1500

    fun rebaseLines(
        lines: List<LyricLine>,
        startIndex: Int,
        endIndex: Int,
        anchorMs: Int,
        offsetMs: Int,
        speed: Float,
        fallbackLineMs: Int = 2500,
    ): List<LyricLine> {
        if (lines.isEmpty()) return emptyList()
        val from = startIndex.coerceIn(0, lines.lastIndex)
        val to = endIndex.coerceIn(from, lines.lastIndex)
        val slice = lines.subList(from, to + 1)
        val safeSpeed = speed.coerceIn(0.5f, 1.5f)
        val baseStart = slice.firstOrNull { it.startMs != null }?.startMs

        var cursorMs = (anchorMs + offsetMs).coerceAtLeast(0)
        return slice.map { line ->
            if (baseStart != null && line.startMs != null) {
                val rawEnd = line.endMs ?: (line.startMs + fallbackLineMs)
                val s = (anchorMs + ((line.startMs - baseStart) / safeSpeed).roundToInt() + offsetMs).coerceAtLeast(0)
                val e = (anchorMs + ((rawEnd - baseStart) / safeSpeed).roundToInt() + offsetMs).coerceAtLeast(s + 120)
                cursorMs = e
                line.copy(startMs = s, endMs = e)
            } else {
                val dur = (fallbackLineMs / safeSpeed).roundToInt().coerceAtLeast(200)
                val s = cursorMs
                val e = s + dur
                cursorMs = e
                line.copy(startMs = s, endMs = e)
            }
        }
    }

    fun bridgeShortGaps(
        lines: List<LyricLine>,
        maxGapMs: Int = DEFAULT_MAX_BRIDGE_GAP_MS,
    ): List<LyricLine> {
        if (lines.size < 2) return lines
        return lines.mapIndexed { idx, line ->
            val s = line.startMs ?: return@mapIndexed line
            val nextStart = lines.getOrNull(idx + 1)?.startMs ?: return@mapIndexed line
            val curEnd = (line.endMs ?: (s + 2500)).coerceAtLeast(s + 120)
            val gap = nextStart - curEnd
            if (gap in 1..maxGapMs) line.copy(endMs = nextStart) else line
        }
    }

    fun splitLinesByMode(
        lines: List<LyricLine>,
        mode: LyricSplitMode,
        bridgeGaps: Boolean = true,
    ): List<LyricLine> {
        val prepared = if (bridgeGaps) bridgeShortGaps(lines) else lines
        return when (mode) {
            LyricSplitMode.LineByLine -> prepared
            LyricSplitMode.WordByWord -> splitLinesToWords(prepared)
            LyricSplitMode.TwoWords -> splitLinesToPairs(prepared)
        }
    }

    fun splitLinesToWords(lines: List<LyricLine>): List<LyricLine> {
        val out = ArrayList<LyricLine>()
        for (line in lines) {
            val s = line.startMs ?: continue
            val e = (line.endMs ?: (s + 2500)).coerceAtLeast(s + 120)
            val words = line.text.trim().split(Regex("\\s+")).filter { it.isNotEmpty() }
            if (words.isEmpty()) continue
            if (words.size == 1) {
                out += LyricLine(s, e, words[0])
                continue
            }
            val starts = wordStartPositions(words, s, e)
            for (i in words.indices) {
                val wordStart = starts[i]
                val wordEnd = if (i == words.lastIndex) e else starts[i + 1]
                out += LyricLine(wordStart, wordEnd, words[i])
            }
        }
        return out
    }

    fun splitLinesToPairs(lines: List<LyricLine>): List<LyricLine> {
        val out = ArrayList<LyricLine>()
        for (line in lines) {
            val s = line.startMs ?: continue
            val e = (line.endMs ?: (s + 2500)).coerceAtLeast(s + 120)
            val words = line.text.trim().split(Regex("\\s+")).filter { it.isNotEmpty() }
            if (words.isEmpty()) continue
            if (words.size == 1) {
                out += LyricLine(s, e, words[0])
                continue
            }
            val starts = wordStartPositions(words, s, e)
            var i = 0
            while (i < words.size) {
                val j = min(i + 1, words.size - 1)
                val pairStart = starts[i]
                val pairEnd = if (j == words.lastIndex) e else starts[j + 1]
                out += LyricLine(pairStart, pairEnd, words.subList(i, j + 1).joinToString(" "))
                i += 2
            }
        }
        return out
    }

    fun tokenTexts(lines: List<LyricLine>, mode: LyricSplitMode): List<String> = when (mode) {
        LyricSplitMode.LineByLine -> lines.map { it.text }
        LyricSplitMode.WordByWord -> lines.flatMap { line ->
            line.text.trim().split(Regex("\\s+")).filter { it.isNotEmpty() }
        }
        LyricSplitMode.TwoWords -> lines.flatMap { line ->
            val words = line.text.trim().split(Regex("\\s+")).filter { it.isNotEmpty() }
            val out = ArrayList<String>()
            var i = 0
            while (i < words.size) {
                val j = min(i + 1, words.size - 1)
                out += words.subList(i, j + 1).joinToString(" ")
                i += 2
            }
            out
        }
    }

    private fun minReadableWordMs(count: Int, span: Int): Int {
        val per = if (count > 0) span / count else span
        return max(MIN_READABLE_WORD_MS, min(MAX_READABLE_WORD_MS, per))
    }

    private fun wordStartPositions(words: List<String>, s: Int, e: Int): IntArray {
        val count = words.size
        val weights = words.map(::syllableWeight)
        val totalWeight = weights.sum().coerceAtLeast(1)
        val span = (e - s).coerceAtLeast(count)
        val minWordMs = min(minReadableWordMs(count, span), max(1, span / count))
        val starts = IntArray(count)
        starts[0] = s
        var accWeight = weights[0]
        for (i in 1 until count) {
            val ideal = s + (span.toLong() * accWeight / totalWeight.toLong()).toInt()
            val minAllowed = starts[i - 1] + minWordMs
            val maxAllowed = (e - (count - i) * minWordMs).coerceAtLeast(minAllowed)
            starts[i] = ideal.coerceIn(minAllowed, maxAllowed)
            accWeight += weights[i]
        }
        return starts
    }

    private fun syllableWeight(word: String): Int {
        var indicCount = 0
        var latinVowels = 0
        var inVowelGroup = false
        for (ch in word) {
            when (ch.code) {
                in 0x0A05..0x0A39, in 0x0905..0x0939 -> indicCount++
                else -> {
                    val lower = ch.lowercaseChar()
                    val isVowel = lower in "aeiouy"
                    if (isVowel && !inVowelGroup) latinVowels++
                    inVowelGroup = isVowel
                }
            }
        }
        val base = max(indicCount, latinVowels)
        val lengthBonus = if (word.length > 6) 1 else 0
        return max(1, base + lengthBonus)
    }
}
