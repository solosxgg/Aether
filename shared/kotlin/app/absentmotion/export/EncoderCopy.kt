package app.absentmotion.export

import android.hardware.HardwareBuffer
import android.view.Surface
import java.util.concurrent.Executors
import java.util.concurrent.Future

internal class EncoderCopy(surface: Surface, turn: Boolean, padRight: Int, padBottom: Int) : AutoCloseable {
    private var handle = nativeOpen(surface, turn, padRight, padBottom).also { check(it != 0L) { "encoder copy set-up failed" } }

    fun copy(buffer: HardwareBuffer, presentNs: Long): Boolean = nativeCopy(handle, buffer, presentNs)

    override fun close() {
        if (handle != 0L) nativeClose(handle)
        handle = 0L
    }

    private companion object {
        @JvmStatic external fun nativeOpen(surface: Surface, turn: Boolean, padRight: Int, padBottom: Int): Long
        @JvmStatic external fun nativeCopy(handle: Long, buffer: HardwareBuffer, presentNs: Long): Boolean
        @JvmStatic external fun nativeClose(handle: Long)
    }
}

internal class EncoderFeed(input: Surface, width: Int, height: Int, turn: Boolean = false, padRight: Int = 0, padBottom: Int = 0) : AutoCloseable {
    private val buffers = allocateBuffers(width, height)
    private val depth = buffers.size
    private val copy = try { EncoderCopy(input, turn, padRight, padBottom) } catch (t: Throwable) { buffers.forEach { it.close() }; throw t }
    private val copier = Executors.newSingleThreadExecutor { Thread(it, "am-export-copy").apply { isDaemon = true } }
    private val copies = arrayOfNulls<Future<Boolean>>(depth)
    private var sent = 0
    var waitedNs = 0L
        private set
    var timedOut = false
        private set

    val next: HardwareBuffer get() = buffers[sent % depth]

    suspend fun ready(): Boolean = done(sent % depth)

    fun send(presentNs: Long) {
        val buffer = next
        copies[sent++ % depth] = copier.submit<Boolean> { copy.copy(buffer, presentNs) }
    }

    suspend fun flush(): Boolean {
        var ok = true
        for (i in 0 until depth) {
            if (!done((sent + i) % depth)) ok = false
        }
        return ok
    }

    private suspend fun done(slot: Int): Boolean {
        val copying = copies[slot] ?: return true
        copies[slot] = null
        val started = System.nanoTime()
        return try {
            if (copying.isDone) copying.get()
            else kotlinx.coroutines.runInterruptible { copying.get(COPY_TIMEOUT_MS, java.util.concurrent.TimeUnit.MILLISECONDS) }
        } catch (_: java.util.concurrent.TimeoutException) {
            timedOut = true
            copying.cancel(true)
            false
        } catch (e: kotlinx.coroutines.CancellationException) {
            copying.cancel(true)
            throw e
        } catch (_: Throwable) {
            false
        }.also { waitedNs += System.nanoTime() - started }
    }

    override fun close() {
        copies.forEach { it?.let { f -> runCatching { f.get(CLOSE_TIMEOUT_MS, java.util.concurrent.TimeUnit.MILLISECONDS) }.onFailure { f.cancel(true) } } }
        copier.shutdownNow()
        val stopped = runCatching { copier.awaitTermination(CLOSE_TIMEOUT_MS, java.util.concurrent.TimeUnit.MILLISECONDS) }.getOrDefault(false)
        if (stopped) {
            copy.close()
            buffers.forEach { it.close() }
        }
    }

    private companion object {
        const val COPY_TIMEOUT_MS = 15_000L
        const val CLOSE_TIMEOUT_MS = 1_500L

        fun allocateBuffers(width: Int, height: Int): Array<HardwareBuffer> {
            val usage = HardwareBuffer.USAGE_GPU_COLOR_OUTPUT or HardwareBuffer.USAGE_GPU_SAMPLED_IMAGE
            val list = ArrayList<HardwareBuffer>(3)
            try {
                repeat(3) { list.add(HardwareBuffer.create(width, height, HardwareBuffer.RGBA_8888, 1, usage)) }
                return list.toTypedArray()
            } catch (t: Throwable) {
                if (list.size >= 2) return list.toTypedArray()
                list.forEach { it.close() }
                if (list.isEmpty()) throw t
                return Array(2) {
                    if (it < list.size) list[it]
                    else HardwareBuffer.create(width, height, HardwareBuffer.RGBA_8888, 1, usage)
                }
            }
        }
    }
}
