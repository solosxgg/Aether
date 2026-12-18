package app.absentmotion.lyrics

import android.content.Context
import app.absentmotion.R
import app.absentmotion.audio.PcmDecoder
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import kotlin.math.abs
import kotlin.math.max
import kotlin.math.min
import kotlin.math.roundToInt
import kotlin.math.sqrt

internal enum class LyricSplitMode(val labelRes: Int) {
    LineByLine(R.string.lyrics_split_line),
    WordByWord(R.string.lyrics_split_word),
}

internal object LyricAudioSync {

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

    suspend fun extractAudioOnsetsMs(
        context: Context,
        audioUri: String,
        layerStartMs: Int,
        windowStartMs: Int,
        windowEndMs: Int,
    ): List<Int> = withContext(Dispatchers.IO) {
        if (windowEndMs <= windowStartMs) return@withContext emptyList()
        runCatching {
            val hopMs = 20
            val localStartMs = (windowStartMs - layerStartMs).coerceAtLeast(0)
            val localEndMs = (windowEndMs - layerStartMs).coerceAtLeast(localStartMs + hopMs)
            val binCount = ((localEndMs - localStartMs) / hopMs + 2).coerceIn(4, 15_000)
            val energySum = DoubleArray(binCount)
            val sampleCount = IntArray(binCount)

            PcmDecoder(context, audioUri).use { decoder ->
                while (true) {
                    val chunk = decoder.next() ?: break
                    val rate = chunk.rate
                    if (rate <= 0 || chunk.frames <= 0) continue
                    val chunkStartMs = chunk.ptsUs / 1000.0
                    val chunkEndMs = chunkStartMs + chunk.frames * 1000.0 / rate
                    if (chunkEndMs < localStartMs) continue
                    if (chunkStartMs > localEndMs) break

                    for (i in 0 until chunk.frames) {
                        val ms = chunkStartMs + i * 1000.0 / rate
                        if (ms < localStartMs || ms >= localEndMs) continue
                        val bin = ((ms - localStartMs) / hopMs).toInt()
                        if (bin !in 0 until binCount) continue
                        val mono = (chunk.pcm[2 * i] + chunk.pcm[2 * i + 1]) / 65536.0
                        energySum[bin] += mono * mono
                        sampleCount[bin]++
                    }
                }
            }

            val rms = FloatArray(binCount) { i ->
                if (sampleCount[i] > 0) sqrt(energySum[i] / sampleCount[i]).toFloat() else 0f
            }
            val flux = FloatArray(binCount) { i ->
                if (i == 0) 0f else max(0f, rms[i] - rms[i - 1])
            }
            var sum = 0.0
            var sumSq = 0.0
            for (v in flux) {
                sum += v
                sumSq += v * v
            }
            val mean = (sum / binCount).toFloat()
            val variance = max(0.0, sumSq / binCount - mean * mean)
            val threshold = max(0.004f, mean + 0.65f * sqrt(variance).toFloat())

            val onsets = ArrayList<Int>()
            var lastOnsetMs = -1000
            for (i in 1 until binCount - 1) {
                if (flux[i] >= threshold && flux[i] >= flux[i - 1] && flux[i] >= flux[i + 1]) {
                    val timelineMs = layerStartMs + localStartMs + i * hopMs
                    if (timelineMs - lastOnsetMs >= 70) {
                        onsets += timelineMs
                        lastOnsetMs = timelineMs
                    }
                }
            }
            onsets
        }.getOrDefault(emptyList())
    }

    fun splitLinesToWords(lines: List<LyricLine>, onsetsMs: List<Int>): List<LyricLine> {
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

            val weights = words.map(::syllableWeight)
            val totalWeight = weights.sum().coerceAtLeast(1)
            val span = e - s
            val minWordMs = min(min(80, max(30, span / (words.size * 2))), max(1, span / words.size))

            val starts = IntArray(words.size)
            starts[0] = snapToOnset(s, onsetsMs, maxDeltaMs = 90).coerceIn(s, e - words.size * minWordMs)
            var accWeight = weights[0]
            for (i in 1 until words.size) {
                val ideal = s + (span.toLong() * accWeight / totalWeight).toInt()
                val minAllowed = starts[i - 1] + minWordMs
                val maxAllowed = e - (words.size - i) * minWordMs
                val snapped = snapToOnset(ideal, onsetsMs, maxDeltaMs = 140)
                starts[i] = snapped.coerceIn(minAllowed, maxAllowed.coerceAtLeast(minAllowed))
                accWeight += weights[i]
            }

            for (i in words.indices) {
                val wordStart = starts[i]
                val wordEnd = if (i == words.lastIndex) max(wordStart + minWordMs, e) else max(wordStart + minWordMs, starts[i + 1])
                out += LyricLine(wordStart, wordEnd, words[i])
            }
        }
        return out
    }

    private fun snapToOnset(targetMs: Int, onsetsMs: List<Int>, maxDeltaMs: Int): Int {
        if (onsetsMs.isEmpty()) return targetMs
        var best = targetMs
        var bestDist = maxDeltaMs + 1
        for (onset in onsetsMs) {
            val d = abs(onset - targetMs)
            if (d < bestDist) {
                bestDist = d
                best = onset
            } else if (onset > targetMs + maxDeltaMs) {
                break
            }
        }
        return best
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
