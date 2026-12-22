package app.absentmotion.editor

import android.content.Context
import android.net.Uri
import android.util.Log
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import app.absentmotion.R
import app.absentmotion.engine.EngineThread
import app.absentmotion.i18n.AppText
import app.absentmotion.media.DebugFrameInterpolation
import app.absentmotion.media.FlowCache
import app.absentmotion.media.FlowSource
import app.absentmotion.media.OpticalFlowClip
import app.absentmotion.media.VideoSources
import app.absentmotion.media.fileVersion
import app.absentmotion.model.Layer
import app.absentmotion.model.flowQuality
import app.absentmotion.model.loopStart
import app.absentmotion.model.opticalFlowParams
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.launch
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock
import kotlinx.coroutines.withContext

/** The prepare job the editor started, read by the preview's status pill. */
object FlowPrepares {
    var active by mutableStateOf<FlowPrepare?>(null)
        private set

    fun forEngine(context: Context, engine: EngineThread): FlowPrepare {
        val current = active
        if (current != null && current.belongsTo(engine)) return current
        current?.cancel()
        return FlowPrepare(context.applicationContext, engine).also { active = it }
    }

    fun cancel(engine: EngineThread) {
        val current = active ?: return
        if (current.belongsTo(engine)) current.cancel()
    }
}

/**
 * Prepare Optical Flow for the selected clip: it walks the clip's frames, asks the engine for the motion between each
 * pair and keeps the result in the evictable flow cache. Cancelling, eviction or a full disk all leave the clip playing
 * with Pixel Motion, so nothing here can stop the editor.
 */
class FlowPrepare(private val context: Context, private val engine: EngineThread) {
    private val mutex = Mutex()
    private var job: Job? = null

    var layerId by mutableStateOf(0L)
        private set
    var activeKey by mutableStateOf<String?>(null)
        private set
    var running by mutableStateOf(false)
        private set
    var progress by mutableIntStateOf(0)
        private set
    var pair by mutableIntStateOf(0)
        private set
    var total by mutableIntStateOf(0)
        private set
    var stage by mutableStateOf("")
        private set
    var finished by mutableStateOf(false)
        private set

    internal fun belongsTo(other: EngineThread): Boolean = engine === other

    fun clearFinished() { finished = false }

    fun isReady(layer: Layer): Boolean = layer.mediaFill?.video == true && FlowCache.of(context).isReady(clipOf(layer))

    fun isPreparing(layer: Layer): Boolean = running && activeKey == keyOf(layer)

    fun keyOf(layer: Layer): String = FlowCache.keyOf(clipOf(layer))

    fun forget(layer: Layer) {
        val clip = clipOf(layer)
        FlowCache.of(context).forget(FlowCache.keyOf(clip))
    }

    private fun clipOf(layer: Layer): OpticalFlowClip {
        val fill = layer.mediaFill
        val uri = fill?.uri ?: ""
        val inTime = fill?.inTime ?: 0
        val outTime = fill?.outTime ?: Int.MAX_VALUE
        val loopIn = layer.loopStart ?: inTime
        return OpticalFlowClip(layer.id, uri, fileVersion(context.contentResolver, Uri.parse(uri)) ?: "", inTime, outTime, loopIn, layer.flowQuality)
    }

    fun cancel() {
        job?.cancel()
        job = null
        activeKey = null
        running = false
        finished = false
        stage = ""
        engine.closeFlowReader()
    }

    /** Starts a job for [layer]; a newer request cancels the older one, so two clips never prepare at once. */
    fun start(layer: Layer, scope: CoroutineScope) {
        cancel()
        val key = keyOf(layer)
        activeKey = key
        job = scope.launch {
            mutex.withLock {
                layerId = layer.id
                activeKey = key
                running = true
                finished = false
                progress = 0
                pair = 0
                total = 0
                stage = AppText.get(R.string.time_interp_reading)
                try {
                    prepare(layer)
                } catch (stop: CancellationException) {
                    stage = ""
                } catch (failed: Exception) {
                    Log.w("AMFlow", "Preparing the optical flow of layer ${layer.id} failed", failed)
                    stage = ""
                } catch (outOfMemory: OutOfMemoryError) {
                    Log.w("AMFlow", "Preparing the optical flow of layer ${layer.id} ran out of memory", outOfMemory)
                    stage = ""
                } finally {
                    activeKey = null
                    running = false
                    engine.closeFlowReader()
                    if (!isReady(layer)) {
                        progress = 0
                        finished = false
                    }
                }
            }
        }
    }

    private suspend fun prepare(layer: Layer) {
        val fill = layer.mediaFill
        if (fill == null || !fill.video) {
            stage = AppText.get(R.string.time_interp_short)
            return
        }
        val uri = fill.uri
        val stamps = withContext(Dispatchers.IO) { VideoSources.timestamps(context, uri) }
        val clip = clipOf(layer)
        val plan = FlowCache.plan(clip, context, stamps, layer.id)
        if (plan == null) {
            stage = AppText.get(R.string.time_interp_short)
            return
        }
        total = plan.total
        stage = AppText.get(R.string.time_interp_reading)
        plan.report = { done, count ->
            pair = done
            total = count
            progress = if (count > 0) (done * 100 / count).coerceIn(0, 100) else 0
        }
        val params = layer.opticalFlowParams(DebugFrameInterpolation.params(), allowHigh = true)
        FlowCache.of(context).prepare(plan, EngineSource(uri, layer.id, params))
        stage = ""
        progress = 100
        finished = true
        engine.refreshVideo()
    }

    /** Imports one frame and asks the engine for the motion of a pair. Every step is allowed to fail harmlessly. */
    private inner class EngineSource(
        private val uri: String,
        private val layerId: Long,
        private val params: FloatArray,
    ) : FlowSource {
        override suspend fun importFrame(pts: Long): Boolean = engine.importFlowFrame(uri, layerId, pts)

        override suspend fun estimate(a: Long, b: Long): ShortArray? =
            engine.videoFlowCells(uri, layerId, a, b, FLOW_CELL, params)

        override suspend fun drop() = engine.forgetFlowFrames(uri, layerId)
    }

    private companion object {
        const val FLOW_CELL = 8
    }
}
