package app.absentmotion.mcp

import app.absentmotion.audio.BeatBand
import app.absentmotion.audio.BeatHit
import app.absentmotion.audio.BeatMode
import app.absentmotion.audio.Beats
import app.absentmotion.lyrics.LrcParser
import org.json.JSONArray
import org.json.JSONObject
import java.io.File
import java.io.RandomAccessFile
import java.nio.ByteBuffer
import java.nio.ByteOrder
import kotlin.math.roundToInt

data class ParsedLyricCue(
    val startMs: Int,
    val endMs: Int,
    val text: String,
)

data class DetectedBeatResult(
    val bpm: Double,
    val durationMs: Int,
    val rhythmic: Boolean,
    val beats: List<BeatHit>,
)

data class TranscriptSegment(
    val startMs: Int,
    val endMs: Int,
    val text: String,
    val confidence: Float = 1f,
)

/**
 * Clean plug-in interface ready for an optional native whisper.cpp implementation.
 */
interface LocalTranscriber {
    fun isAvailable(): Boolean
    fun transcribe(audioFile: File, language: String? = null): List<TranscriptSegment>
}

class NoOpLocalTranscriber : LocalTranscriber {
    override fun isAvailable(): Boolean = false
    override fun transcribe(audioFile: File, language: String?): List<TranscriptSegment> = emptyList()
}

object McpAudioLyrics {
    private val SrtTiming = Regex("""(\d{1,2}):(\d{2}):(\d{2})[,.](\d{1,3})\s*-->\s*(\d{1,2}):(\d{2}):(\d{2})[,.](\d{1,3})""")
    private val HtmlTag = Regex("""<[^>]+>""")

    fun parseLyrics(format: String, content: String, fallbackDurationMs: Int = 3000): List<ParsedLyricCue> {
        val clean = content.removePrefix("\uFEFF")
        return when (format.trim().lowercase()) {
            "lrc" -> parseLrc(clean, fallbackDurationMs)
            "srt" -> parseSrt(clean)
            "json" -> parseJsonLyrics(clean, fallbackDurationMs)
            else -> throw IllegalArgumentException("Unsupported lyrics format '$format' (expected lrc, srt, or json)")
        }
    }

    fun parseLrc(content: String, fallbackDurationMs: Int = 3000): List<ParsedLyricCue> {
        val lines = LrcParser.parseLrc(content, fallbackDurationMs = null)
        return lines.mapIndexed { idx, line ->
            val start = (line.startMs ?: (idx * 3000)).coerceAtLeast(0)
            val end = (line.endMs ?: (start + fallbackDurationMs)).coerceAtLeast(start + 100)
            ParsedLyricCue(start, end, line.text)
        }
    }

    fun parseSrt(content: String): List<ParsedLyricCue> {
        val blocks = content.replace("\r\n", "\n").replace('\r', '\n').split(Regex("\n{2,}"))
        val out = ArrayList<ParsedLyricCue>()
        for (block in blocks) {
            val lines = block.lines().map { it.trimEnd() }.filter { it.isNotBlank() }
            if (lines.isEmpty()) continue
            val timingIndex = lines.indexOfFirst { SrtTiming.containsMatchIn(it) }
            if (timingIndex < 0) continue
            val match = SrtTiming.find(lines[timingIndex]) ?: continue
            val startMs = srtTimestampMs(
                match.groupValues[1],
                match.groupValues[2],
                match.groupValues[3],
                match.groupValues[4],
            )
            val endMs = srtTimestampMs(
                match.groupValues[5],
                match.groupValues[6],
                match.groupValues[7],
                match.groupValues[8],
            ).coerceAtLeast(startMs + 50)
            val body = lines.drop(timingIndex + 1)
                .joinToString("\n") { HtmlTag.replace(it, "").trim() }
                .trim()
            if (body.isNotEmpty()) {
                out.add(ParsedLyricCue(startMs, endMs, body))
            }
        }
        return out.sortedBy { it.startMs }
    }

    fun parseJsonLyrics(content: String, fallbackDurationMs: Int = 3000): List<ParsedLyricCue> {
        val trimmed = content.trim()
        val arr: JSONArray = when {
            trimmed.startsWith("[") -> JSONArray(trimmed)
            trimmed.startsWith("{") -> {
                val obj = JSONObject(trimmed)
                obj.optJSONArray("lines")
                    ?: obj.optJSONArray("lyrics")
                    ?: obj.optJSONArray("cues")
                    ?: throw IllegalArgumentException("JSON lyrics object must contain 'lines', 'lyrics', or 'cues' array")
            }
            else -> throw IllegalArgumentException("Invalid JSON lyrics payload")
        }
        val raw = ArrayList<Triple<Int, Int?, String>>(arr.length())
        for (i in 0 until arr.length()) {
            val item = arr.optJSONObject(i) ?: continue
            val text = item.optString("text").ifBlank { item.optString("lyric") }.trim()
            if (text.isEmpty()) continue
            val startMs = when {
                item.has("startMs") -> item.optInt("startMs")
                item.has("timeMs") -> item.optInt("timeMs")
                item.has("start") -> (item.optDouble("start") * 1000.0).roundToInt()
                else -> i * fallbackDurationMs
            }.coerceAtLeast(0)
            val endMs = when {
                item.has("endMs") -> item.optInt("endMs")
                item.has("end") -> (item.optDouble("end") * 1000.0).roundToInt()
                else -> null
            }
            raw.add(Triple(startMs, endMs, text))
        }
        val sorted = raw.sortedBy { it.first }
        return sorted.mapIndexed { idx, (start, explicitEnd, text) ->
            val nextStart = sorted.getOrNull(idx + 1)?.first
            val end = (explicitEnd ?: nextStart?.takeIf { it > start } ?: (start + fallbackDurationMs))
                .coerceAtLeast(start + 50)
            ParsedLyricCue(start, end, text)
        }
    }

    private fun srtTimestampMs(h: String, m: String, s: String, msRaw: String): Int {
        val hours = h.toIntOrNull() ?: 0
        val mins = m.toIntOrNull() ?: 0
        val secs = s.toIntOrNull() ?: 0
        val millis = when (msRaw.length) {
            1 -> (msRaw.toIntOrNull() ?: 0) * 100
            2 -> (msRaw.toIntOrNull() ?: 0) * 10
            else -> msRaw.take(3).toIntOrNull() ?: 0
        }
        return ((hours * 3600L + mins * 60L + secs) * 1000L + millis).coerceIn(0L, Int.MAX_VALUE.toLong()).toInt()
    }

    data class WavPcm(
        val sampleRate: Int,
        val channels: Int,
        val mono: FloatArray,
    )

    fun readWavMonoPcm(file: File): WavPcm {
        require(file.isFile) { "WAV file does not exist: ${file.absolutePath}" }
        RandomAccessFile(file, "r").use { raf ->
            val header = ByteArray(12)
            raf.readFully(header)
            val riff = String(header, 0, 4, Charsets.US_ASCII)
            val wave = String(header, 8, 4, Charsets.US_ASCII)
            require(riff == "RIFF" && wave == "WAVE") { "Unsupported WAV container (expected RIFF/WAVE)" }

            var audioFormat = 0
            var channels = 0
            var sampleRate = 0
            var bitsPerSample = 0
            var dataOffset = -1L
            var dataSize = 0

            val chunkHead = ByteArray(8)
            while (raf.filePointer + 8 <= raf.length()) {
                raf.readFully(chunkHead)
                val id = String(chunkHead, 0, 4, Charsets.US_ASCII)
                val size = ByteBuffer.wrap(chunkHead, 4, 4).order(ByteOrder.LITTLE_ENDIAN).int
                val unsignedSize = size.toLong() and 0xFFFFFFFFL
                val payloadPos = raf.filePointer
                when (id) {
                    "fmt " -> {
                        val fmtLen = unsignedSize.coerceAtMost(64L).toInt()
                        val fmt = ByteArray(fmtLen)
                        raf.readFully(fmt)
                        val bb = ByteBuffer.wrap(fmt).order(ByteOrder.LITTLE_ENDIAN)
                        audioFormat = bb.short.toInt() and 0xFFFF
                        channels = bb.short.toInt() and 0xFFFF
                        sampleRate = bb.int
                        bb.int // byteRate
                        bb.short // blockAlign
                        bitsPerSample = bb.short.toInt() and 0xFFFF
                    }
                    "data" -> {
                        dataOffset = payloadPos
                        dataSize = unsignedSize.coerceAtMost((raf.length() - payloadPos).coerceAtLeast(0L)).toInt()
                        break
                    }
                }
                val skip = payloadPos + unsignedSize + (unsignedSize and 1L)
                if (skip >= raf.length()) break
                raf.seek(skip)
            }

            require(sampleRate > 0 && channels > 0 && dataOffset >= 0 && dataSize > 0) {
                "WAV file missing valid fmt/data chunks"
            }
            require(audioFormat == 1 || audioFormat == 3) {
                "Unsupported WAV audio format $audioFormat (expected PCM=1 or IEEE Float=3)"
            }

            raf.seek(dataOffset)
            val raw = ByteArray(dataSize)
            raf.readFully(raw)
            val bytesPerSample = (bitsPerSample / 8).coerceAtLeast(1)
            val frameBytes = bytesPerSample * channels
            val frames = dataSize / frameBytes
            val mono = FloatArray(frames)
            val bb = ByteBuffer.wrap(raw).order(ByteOrder.LITTLE_ENDIAN)

            for (f in 0 until frames) {
                var sum = 0f
                for (c in 0 until channels) {
                    val sample = when {
                        audioFormat == 3 && bitsPerSample == 32 -> bb.float
                        bitsPerSample == 8 -> ((bb.get().toInt() and 0xFF) - 128) / 128f
                        bitsPerSample == 16 -> bb.short / 32768f
                        bitsPerSample == 24 -> {
                            val b0 = bb.get().toInt() and 0xFF
                            val b1 = bb.get().toInt() and 0xFF
                            val b2 = bb.get().toInt()
                            val v = (b2 shl 16) or (b1 shl 8) or b0
                            v / 8388608f
                        }
                        bitsPerSample == 32 -> bb.int / 2147483648f
                        else -> throw IllegalArgumentException("Unsupported WAV bit depth: $bitsPerSample")
                    }
                    sum += sample
                }
                mono[f] = (sum / channels).coerceIn(-1f, 1f)
            }
            return WavPcm(sampleRate, channels, mono)
        }
    }

    fun detectBeatsFromPcm(
        mono: FloatArray,
        sampleRate: Int,
        sensitivity: Float = 0.5f,
        minIntervalMs: Int = 150,
        mode: BeatMode = BeatMode.Hits,
        band: BeatBand = BeatBand.All,
    ): DetectedBeatResult {
        if (mono.isEmpty() || sampleRate <= 0) {
            return DetectedBeatResult(0.0, 0, false, emptyList())
        }
        val analysis = Beats.analyze(mono, sampleRate)
        val rawHits = analysis.pick(band = band, mode = mode, sensitivity = sensitivity.coerceIn(0f, 1f))
            .sortedBy { it.atMs }
        val filtered = filterMinInterval(rawHits, minIntervalMs.coerceAtLeast(0))
        return DetectedBeatResult(
            bpm = analysis.bpm,
            durationMs = analysis.durationMs.roundToInt(),
            rhythmic = analysis.rhythmic,
            beats = filtered,
        )
    }

    fun detectBeatsFromWav(
        wavFile: File,
        sensitivity: Float = 0.5f,
        minIntervalMs: Int = 150,
        mode: BeatMode = BeatMode.Hits,
        band: BeatBand = BeatBand.All,
    ): DetectedBeatResult {
        val wav = readWavMonoPcm(wavFile)
        return detectBeatsFromPcm(
            mono = wav.mono,
            sampleRate = wav.sampleRate,
            sensitivity = sensitivity,
            minIntervalMs = minIntervalMs,
            mode = mode,
            band = band,
        )
    }

    private fun filterMinInterval(hits: List<BeatHit>, minIntervalMs: Int): List<BeatHit> {
        if (minIntervalMs <= 0 || hits.size <= 1) return hits
        val out = ArrayList<BeatHit>(hits.size)
        for (hit in hits) {
            val prev = out.lastOrNull()
            if (prev == null || hit.atMs - prev.atMs >= minIntervalMs) {
                out.add(hit)
            } else if (hit.strength > prev.strength) {
                out[out.lastIndex] = hit
            }
        }
        return out
    }
}
