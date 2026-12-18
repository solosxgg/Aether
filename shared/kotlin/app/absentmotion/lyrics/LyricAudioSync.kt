package app.absentmotion.lyrics

import android.content.Context
import app.absentmotion.R
import app.absentmotion.audio.PcmDecoder
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import kotlin.math.PI
import kotlin.math.abs
import kotlin.math.cos
import kotlin.math.max
import kotlin.math.min
import kotlin.math.roundToInt
import kotlin.math.sin
import kotlin.math.sqrt

internal enum class LyricSplitMode(val labelRes: Int) {
    LineByLine(R.string.lyrics_split_line),
    WordByWord(R.string.lyrics_split_word),
    TwoWords(R.string.lyrics_split_two),
}

internal data class LyricOnsetInfo(
    val onsetsMs: List<Int>,
    val vocalOnsetsMs: List<Int>,
)

private val VOCAL_HIGHPASS_HZ = 300f
private val VOCAL_LOWPASS_HZ = 3500f

internal object LyricAudioSync {

    private const val HOP_MS = 20
    private const val ONSET_MIN_GAP_MS = 70
    private const val MIN_READABLE_WORD_MS = 90
    private const val MAX_READABLE_WORD_MS = 120
    private const val VOCAL_MAX_MS_PER_SYLLABLE = 290
    private const val LINE_REFINE_MAX_DELTA_MS = 300
    private const val VOCAL_TRIM_PAD_MS = 150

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
    ): LyricOnsetInfo = withContext(Dispatchers.IO) {
        if (windowEndMs <= windowStartMs) return@withContext LyricOnsetInfo(emptyList(), emptyList())
        runCatching {
            val localStartMs = (windowStartMs - layerStartMs).coerceAtLeast(0)
            val localEndMs = (windowEndMs - layerStartMs).coerceAtLeast(localStartMs + HOP_MS)
            val binCount = ((localEndMs - localStartMs) / HOP_MS + 2).coerceIn(4, 15_000)
            val energySum = DoubleArray(binCount)
            val sampleCount = IntArray(binCount)
            val vocalEnergySum = DoubleArray(binCount)
            val vocalSampleCount = IntArray(binCount)
            var vocalFilter: VocalBandpassFilter? = null

            PcmDecoder(context, audioUri).use { decoder ->
                while (true) {
                    val chunk = decoder.next() ?: break
                    val rate = chunk.rate
                    if (rate <= 0 || chunk.frames <= 0) continue
                    val filter = vocalFilter ?: VocalBandpassFilter(rate).also { vocalFilter = it }
                    val chunkStartMs = chunk.ptsUs / 1000.0
                    val chunkEndMs = chunkStartMs + chunk.frames * 1000.0 / rate
                    if (chunkEndMs < localStartMs) continue
                    if (chunkStartMs > localEndMs) break

                    for (i in 0 until chunk.frames) {
                        val ms = chunkStartMs + i * 1000.0 / rate
                        if (ms < localStartMs || ms >= localEndMs) continue
                        val bin = ((ms - localStartMs) / HOP_MS).toInt()
                        if (bin !in 0 until binCount) continue
                        val mono = (chunk.pcm[2 * i] + chunk.pcm[2 * i + 1]) / 65536.0
                        energySum[bin] += mono * mono
                        sampleCount[bin]++
                        val vocal = filter.filter(mono.toFloat())
                        vocalEnergySum[bin] += vocal * vocal
                        vocalSampleCount[bin]++
                    }
                }
            }

            val broadbandRms = FloatArray(binCount) { i ->
                if (sampleCount[i] > 0) sqrt(energySum[i] / sampleCount[i]).toFloat() else 0f
            }
            val vocalRms = FloatArray(binCount) { i ->
                if (vocalSampleCount[i] > 0) sqrt(vocalEnergySum[i] / vocalSampleCount[i]).toFloat() else 0f
            }
            LyricOnsetInfo(
                detectFluxOnsets(broadbandRms, HOP_MS, localStartMs, layerStartMs),
                detectFluxOnsets(vocalRms, HOP_MS, localStartMs, layerStartMs),
            )
        }.getOrDefault(LyricOnsetInfo(emptyList(), emptyList()))
    }

    fun refineLineStarts(
        lines: List<LyricLine>,
        vocalOnsetsMs: List<Int>,
        maxDeltaMs: Int = LINE_REFINE_MAX_DELTA_MS,
    ): List<LyricLine> {
        if (lines.isEmpty()) return emptyList()
        return lines.map { line ->
            val s = line.startMs
            if (s == null) return@map line
            val windowStart = s - maxDeltaMs
            val windowEnd = s + maxDeltaMs
            val candidate = vocalOnsetsMs.firstOrNull { it >= windowStart && it <= windowEnd }
            if (candidate == null) return@map line
            val ns = candidate.coerceIn(windowStart, windowEnd)
            if (ns == s) return@map line
            line.copy(startMs = ns)
        }
    }

    fun autoTrimGaps(lines: List<LyricLine>, vocalOnsetsMs: List<Int>): List<LyricLine> {
        if (lines.isEmpty()) return emptyList()
        return lines.mapIndexed { idx, line ->
            val s = line.startMs
            if (s == null) return@mapIndexed line
            val e = (line.endMs ?: (lines.getOrNull(idx + 1)?.startMs ?: (s + 2500))).coerceAtLeast(s + 120)
            val words = line.text.trim().split(Regex("\\s+")).filter { it.isNotEmpty() }
            var syllables = 0
            for (word in words) syllables += syllableWeight(word)
            if (syllables < 1) syllables = 1
            val capEnd = s + syllables * VOCAL_MAX_MS_PER_SYLLABLE
            val vocalOnsets = vocalOnsetsMs.filter { it > s && it < e }
            var end = e
            val lastVocal = vocalOnsets.maxOrNull()
            if (lastVocal != null) end = min(end, lastVocal + VOCAL_TRIM_PAD_MS)
            end = min(end, capEnd)
            end = max(end, s + 120)
            line.copy(endMs = end)
        }
    }

    fun applyVocalTiming(lines: List<LyricLine>, vocalOnsetsMs: List<Int>): List<LyricLine> {
        if (vocalOnsetsMs.isEmpty()) return lines
        return autoTrimGaps(refineLineStarts(lines, vocalOnsetsMs), vocalOnsetsMs)
    }

    fun splitLinesByMode(
        lines: List<LyricLine>,
        onsetsMs: List<Int>,
        mode: LyricSplitMode,
    ): List<LyricLine> = when (mode) {
        LyricSplitMode.LineByLine -> lines
        LyricSplitMode.WordByWord -> splitLinesToWords(lines, onsetsMs)
        LyricSplitMode.TwoWords -> splitLinesToPairs(lines, onsetsMs)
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
            val starts = wordStartPositions(words, s, e, onsetsMs)
            val minWordMs = minReadableWordMs(words.size, e - s)
            for (i in words.indices) {
                val wordStart = starts[i]
                val wordEnd = if (i == words.lastIndex) max(wordStart + minWordMs, e) else max(wordStart + minWordMs, starts[i + 1])
                out += LyricLine(wordStart, wordEnd, words[i])
            }
        }
        return out
    }

    fun splitLinesToPairs(lines: List<LyricLine>, onsetsMs: List<Int>): List<LyricLine> {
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
            val starts = wordStartPositions(words, s, e, onsetsMs)
            val minWordMs = minReadableWordMs(words.size, e - s)
            var i = 0
            while (i < words.size) {
                val j = min(i + 1, words.size - 1)
                val pairStart = starts[i]
                val pairEnd = if (j == words.lastIndex) max(pairStart + minWordMs * (j - i + 1), e) else max(pairStart + minWordMs * (j - i + 1), starts[j + 1])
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

    private fun minReadableWordMs(count: Int, span: Int): Int {
        val per = if (count > 0) span / count else span
        return max(MIN_READABLE_WORD_MS, min(MAX_READABLE_WORD_MS, per))
    }

    private fun wordStartPositions(words: List<String>, s: Int, e: Int, onsetsMs: List<Int>): IntArray {
        val count = words.size
        val weights = words.map(::syllableWeight)
        val totalWeight = weights.sum().coerceAtLeast(1)
        val span = e - s
        val minWordMs = minReadableWordMs(count, span)
        val starts = IntArray(count)
        val maxFirst = (e - (count - 1) * minWordMs).coerceAtLeast(s)
        starts[0] = snapToOnset(s, onsetsMs, maxDeltaMs = 90).coerceIn(s, maxFirst)
        var accWeight = weights[0]
        for (i in 1 until count) {
            val ideal = s + (span.toLong() * accWeight / totalWeight.toLong()).toInt()
            val minAllowed = starts[i - 1] + minWordMs
            val maxAllowed = (e - (count - i) * minWordMs).coerceAtLeast(minAllowed)
            val snapped = snapToOnset(ideal, onsetsMs, maxDeltaMs = 140)
            starts[i] = snapped.coerceIn(minAllowed, maxAllowed)
            accWeight += weights[i]
        }
        return starts
    }

    private fun detectFluxOnsets(rms: FloatArray, hopMs: Int, localStartMs: Int, layerStartMs: Int): List<Int> {
        val binCount = rms.size
        val flux = FloatArray(binCount) { i -> if (i == 0) 0f else max(0f, rms[i] - rms[i - 1]) }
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
                if (timelineMs - lastOnsetMs >= ONSET_MIN_GAP_MS) {
                    onsets += timelineMs
                    lastOnsetMs = timelineMs
                }
            }
        }
        return onsets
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

private class Biquad(private val fc: Float, private val sampleRate: Int, private val isHighPass: Boolean) {
    private val w0: Float = (2f * PI * fc / sampleRate.toFloat()).toFloat()
    private val alpha = sin(w0) / 1.4142f
    private val cosW0 = cos(w0)
    private val denom = 1f + alpha
    private val b0: Float
    private val b1: Float
    private val b2: Float
    private val a1: Float
    private val a2: Float

    init {
        a1 = -2f * cosW0 / denom
        a2 = (1f - alpha) / denom
        if (isHighPass) {
            val sum = 1f + cosW0
            b0 = sum / (2f * denom)
            b1 = -sum / denom
            b2 = sum / (2f * denom)
        } else {
            val diff = 1f - cosW0
            b0 = diff / (2f * denom)
            b1 = diff / denom
            b2 = diff / (2f * denom)
        }
    }

    private var x1 = 0f
    private var x2 = 0f
    private var y1 = 0f
    private var y2 = 0f

    fun filter(x: Float): Float {
        val y = b0 * x + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2
        x2 = x1
        x1 = x
        y2 = y1
        y1 = y
        return y
    }
}

internal class VocalBandpassFilter(private val sampleRate: Int) {
    private val highPass = Biquad(VOCAL_HIGHPASS_HZ, sampleRate, true)
    private val lowPass = Biquad(VOCAL_LOWPASS_HZ, sampleRate, false)

    fun filter(x: Float): Float {
        val band = highPass.filter(x)
        return lowPass.filter(band)
    }
}
