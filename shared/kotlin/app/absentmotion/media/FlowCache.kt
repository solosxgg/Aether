package app.absentmotion.media

import android.content.Context
import app.absentmotion.export.SmoothLevel
import app.absentmotion.model.flowQualityXml
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.currentCoroutineContext
import kotlinx.coroutines.ensureActive
import kotlinx.coroutines.withContext
import java.io.File
import java.io.IOException
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.security.MessageDigest
import java.util.Locale

/** A clip whose motion is prepared, named by what it was prepared from so an edited clip is prepared again. */
internal data class OpticalFlowClip(
    val id: Long,
    val uri: String,
    val version: String,
    val inTimeMs: Int,
    val outTimeMs: Int,
    val loopInMs: Int = inTimeMs,
    val quality: SmoothLevel = SmoothLevel.Medium,
)

/** The frame pairs of one clip that a Prepare job walks, in order. */
internal class OpticalFlowJob(
    val key: String,
    val context: Context,
    val uri: String,
    val stamps: LongArray,
    val first: Int,
    val last: Int,
    val layerId: Long,
) {
    val total: Int get() = (last - first + 1).coerceAtLeast(0)
    internal var report: (Int, Int) -> Unit = { _, _ -> }
}

/** A reader that imports a frame into the engine under its own point in time and estimates the pair with the one before. */
internal interface FlowSource {
    suspend fun importFrame(pts: Long): Boolean
    suspend fun estimate(a: Long, b: Long): ShortArray?
    suspend fun drop()
}

/**
 * Prepared dense bidirectional flow for whole clips, kept as small files in the evictable `cacheDir/optical_flow` folder.
 * The values are quantised per cell and stored as little endian shorts, so a minute of 60 fps video stays small and any
 * unreadable file simply drops back to Pixel Motion.
 */
internal class FlowCache private constructor(private val root: File) {
    private val dir = File(root, "optical_flow")
    private val misses = HashSet<String>()
    private val readyKeys = HashSet<String>()
    private val written = HashMap<String, Long>()

    companion object {
        private const val MAGIC = 2
        private const val HEADER = 16
        private const val LIMIT_BYTES = 320L * 1024 * 1024
        private const val READY_PREFIX = "v$MAGIC:"

        @Volatile private var shared: FlowCache? = null

        fun of(context: Context): FlowCache = shared ?: synchronized(this) {
            shared ?: FlowCache(context.applicationContext.cacheDir).also { shared = it }
        }

        fun keyOf(clip: OpticalFlowClip): String {
            val text = "${clip.uri}|${clip.version}|${clip.inTimeMs}|${clip.outTimeMs}|${clip.loopInMs}|${clip.quality.flowQualityXml}"
            val digest = MessageDigest.getInstance("SHA-1").digest(text.toByteArray())
            return buildString(24) {
                append(clip.id)
                append('-')
                for (i in 0 until 5) append(String.format(Locale.US, "%02x", digest[i]))
            }
        }

        fun plan(clip: OpticalFlowClip, context: Context, stamps: LongArray, layerId: Long): OpticalFlowJob? {
            if (stamps.size < 2) return null
            val startMs = minOf(clip.inTimeMs, clip.loopInMs)
            val first = stamps.indexOfFirst { it >= startMs * 1000L - 500 }.coerceAtLeast(0)
            val found = stamps.indexOfLast { it <= clip.outTimeMs * 1000L - 500 }
            val last = if (found >= 0) found else stamps.size - 1
            if (last - first < 1) return null
            return OpticalFlowJob(keyOf(clip), context, clip.uri, stamps, first, last, layerId)
        }
    }

    fun isReady(clip: OpticalFlowClip): Boolean = isReady(keyOf(clip))

    fun isReady(key: String): Boolean {
        synchronized(misses) {
            if (misses.contains(key)) return false
            if (readyKeys.contains(key)) return true
        }
        val ready = File(folder(key), "ready")
        if (!ready.isFile) return false
        val ok = runCatching { ready.readText().startsWith(READY_PREFIX) }.getOrDefault(false)
        if (ok) synchronized(misses) { if (!misses.contains(key)) readyKeys += key }
        return ok
    }

    fun noteReady(key: String) = synchronized(misses) {
        misses.remove(key)
        readyKeys += key
    }

    fun has(key: String, a: Long, b: Long): Boolean = isReady(key) && file(key, a, b).let { it.isFile && it.length() > HEADER }

    fun miss(key: String) = synchronized(misses) {
        readyKeys.remove(key)
        misses += key
    }

    private fun folder(key: String) = File(dir, key)

    private fun file(key: String, a: Long, b: Long) = File(folder(key), String.format(Locale.US, "%012x-%012x.flow", a, b))

    /** The cells of a pair as `width, height, values...`; `null` when unprepared or evicted, so the caller uses Pixel Motion. */
    fun read(key: String, a: Long, b: Long): ShortArray? {
        if (!isReady(key)) return null
        val target = file(key, a, b)
        if (!target.isFile) { miss(key); return null }
        return try {
            val bytes = target.readBytes()
            if (bytes.size <= HEADER) { miss(key); return null }
            val header = ByteBuffer.wrap(bytes, 0, HEADER).order(ByteOrder.LITTLE_ENDIAN)
            if (header.int != MAGIC) { miss(key); return null }
            val width = header.int
            val height = header.int
            val cell = header.int
            val shortsCount = width * height * 4
            if (width <= 0 || height <= 0 || cell <= 0 || bytes.size != HEADER + shortsCount * 2) { miss(key); return null }
            val shorts = ByteBuffer.wrap(bytes, HEADER, bytes.size - HEADER).order(ByteOrder.LITTLE_ENDIAN).asShortBuffer()
            ShortArray(shortsCount + 2).also { out ->
                out[0] = width.toShort()
                out[1] = height.toShort()
                shorts.get(out, 2, shortsCount)
            }
        } catch (_: IOException) {
            miss(key)
            null
        }
    }

    /**
     * Walks the frame pairs of a job. Every frame is imported under its own stamp so the engine can pair it with the one
     * before; a file is written only once both frames are in the engine, so a cancelled job leaves nothing half written.
     */
    suspend fun prepare(job: OpticalFlowJob, source: FlowSource) {
        val folder = folder(job.key)
        synchronized(misses) { readyKeys.remove(job.key); misses.remove(job.key) }
        if (folder.isDirectory) {
            val ready = File(folder, "ready")
            val sameVersion = ready.isFile && runCatching { ready.readText().startsWith(READY_PREFIX) }.getOrDefault(false)
            if (!sameVersion) folder.deleteRecursively()
        }
        if (!folder.isDirectory && !folder.mkdirs()) throw IOException("Cannot create ${folder.path}")
        File(folder, "ready").delete()
        val span = job.total.coerceAtLeast(1)
        try {
            withContext(Dispatchers.IO) {
                var earlier: Long? = null
                for (at in job.first..job.last) {
                    currentCoroutineContext().ensureActive()
                    val stamp = job.stamps[at]
                    if (!source.importFrame(stamp)) throw IOException("Cannot read frame $stamp of ${job.uri}")
                    val previous = earlier
                    if (previous != null) {
                        currentCoroutineContext().ensureActive()
                        val cells = source.estimate(previous, stamp)
                        if (cells != null && cells.size > 2) write(folder, previous, stamp, cells)
                        source.drop()
                        // Re-import the current frame for the next pair; the engine forgot it with the pair it completed.
                        if (!source.importFrame(stamp)) throw IOException("Cannot read frame $stamp of ${job.uri}")
                        kotlinx.coroutines.yield()
                    }
                    earlier = stamp
                    job.report(at - job.first + 1, span)
                }
            }
            File(folder, "ready").writeText("$READY_PREFIX${job.first}:${job.last}")
            synchronized(written) { written[job.key] = System.currentTimeMillis() }
            noteReady(job.key)
            prune()
        } catch (stop: CancellationException) {
            synchronized(written) { written[job.key] = System.currentTimeMillis() }
            throw stop
        }
    }

    fun forget(key: String) {
        synchronized(misses) {
            misses.remove(key)
            readyKeys.remove(key)
        }
        synchronized(written) { written.remove(key) }
        folder(key).deleteRecursively()
    }

    private fun write(folder: File, a: Long, b: Long, values: ShortArray) {
        val width = values[0].toInt()
        val height = values[1].toInt()
        val shortsCount = width * height * 4
        if (width <= 0 || height <= 0 || values.size < 2 + shortsCount) return
        val bytes = ByteArray(HEADER + shortsCount * 2)
        val header = ByteBuffer.wrap(bytes, 0, HEADER).order(ByteOrder.LITTLE_ENDIAN)
        header.putInt(MAGIC).putInt(width).putInt(height).putInt(8)
        val body = ByteBuffer.wrap(bytes, HEADER, bytes.size - HEADER).order(ByteOrder.LITTLE_ENDIAN).asShortBuffer()
        body.put(values, 2, shortsCount)
        val target = file(folder, a, b)
        val tmp = File(folder, target.name + ".tmp")
        tmp.writeBytes(bytes)
        if (!tmp.renameTo(target)) {
            target.writeBytes(bytes)
            tmp.delete()
        }
    }

    private fun file(folder: File, a: Long, b: Long) = File(folder, String.format(Locale.US, "%012x-%012x.flow", a, b))

    /** Keeps the folder under its limit, oldest clip first; a clip written this session is never the first to go. */
    fun prune() {
        val packs = dir.listFiles()?.filter { it.isDirectory } ?: return
        fun size(pack: File) = pack.walkBottomUp().filter { it.isFile }.sumOf { it.length() }
        var total = packs.sumOf(::size)
        if (total <= LIMIT_BYTES || packs.size < 2) return
        val now = System.currentTimeMillis()
        val sessions = synchronized(written) { written.toMap() }
        for (pack in packs.filter { now - (sessions[it.name] ?: 0) > 60_000 }.sortedBy { it.lastModified() }) {
            if (total <= LIMIT_BYTES) break
            val bytes = size(pack)
            if (pack.deleteRecursively()) {
                total -= bytes
                synchronized(written) { written.remove(pack.name) }
                miss(pack.name)
            }
        }
    }
}
