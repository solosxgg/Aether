package app.absentmotion.mcp

import app.absentmotion.audio.BeatBand
import app.absentmotion.audio.BeatMode
import app.absentmotion.audio.PcmDecoder
import app.absentmotion.editor.EditorState
import app.absentmotion.editor.applyPreset
import app.absentmotion.effects.EffectCatalog
import app.absentmotion.effects.EffectDefinition
import app.absentmotion.library.PresetCategory
import app.absentmotion.library.PresetStore
import app.absentmotion.library.ProjectInfo
import app.absentmotion.library.ProjectStore
import app.absentmotion.model.CameraFov
import app.absentmotion.model.Contour
import app.absentmotion.model.Easing
import app.absentmotion.model.Keyframe
import app.absentmotion.model.Knot
import app.absentmotion.model.Layer
import app.absentmotion.model.MediaDeclaration
import app.absentmotion.model.Pt
import app.absentmotion.model.SELECTIVE_TEXT_FILL_ID
import app.absentmotion.model.Scene
import app.absentmotion.model.SelectionMode
import app.absentmotion.model.SelectiveFillSlot
import app.absentmotion.model.SelectiveTextFill
import app.absentmotion.model.XmlNode
import app.absentmotion.model.addEffect
import app.absentmotion.model.blend
import app.absentmotion.model.cameraZoomOf
import app.absentmotion.model.content
import app.absentmotion.model.contours
import app.absentmotion.model.effectProperty
import app.absentmotion.model.effects
import app.absentmotion.model.font
import app.absentmotion.model.formatColor
import app.absentmotion.model.formatFloats
import app.absentmotion.model.isKeyframed
import app.absentmotion.model.keyframes
import app.absentmotion.model.removeEffect
import app.absentmotion.model.selectiveFillEffectIndex
import app.absentmotion.model.selectiveFillSlots
import app.absentmotion.model.stroke
import app.absentmotion.model.textAlign
import app.absentmotion.model.textSize
import app.absentmotion.model.updateSelectiveSlotColor
import app.absentmotion.model.valueAt
import app.absentmotion.model.withBlend
import app.absentmotion.model.withContent
import app.absentmotion.model.withContours
import app.absentmotion.model.withEffect
import app.absentmotion.model.withEffectProperty
import app.absentmotion.model.withFont
import app.absentmotion.model.withKeyframes
import app.absentmotion.model.withSelectiveFillSlots
import app.absentmotion.model.withStrokeEnabled
import app.absentmotion.model.withTextAlign
import app.absentmotion.model.withTextSize
import app.absentmotion.model.withWrapWidth
import app.absentmotion.model.wrapWidth
import app.absentmotion.platform.Context
import kotlinx.coroutines.CoroutineDispatcher
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.runBlocking
import org.json.JSONArray
import org.json.JSONObject
import java.io.ByteArrayOutputStream
import java.io.DataOutputStream
import java.io.File
import java.util.Base64
import java.util.Locale
import java.util.zip.CRC32
import java.util.zip.Deflater
import kotlin.math.abs
import kotlin.math.max
import kotlin.math.min
import kotlin.math.roundToInt

data class RenderedFrame(
    val pngBytes: ByteArray,
    val width: Int,
    val height: Int,
    val timeMs: Int,
    val renderer: String,
)

interface McpFrameRenderer {
    fun renderPng(scene: Scene, timeMs: Int, maxWidth: Int): RenderedFrame
}

/**
 * Pure-JVM deterministic software preview renderer & PNG encoder.
 * Used in headless tests and as a guaranteed fallback when GPU/EngineThread is not attached.
 */
class SoftwareFrameRenderer : McpFrameRenderer {
    override fun renderPng(scene: Scene, timeMs: Int, maxWidth: Int): RenderedFrame {
        val srcW = scene.width.coerceAtLeast(1)
        val srcH = scene.height.coerceAtLeast(1)
        val clampedMax = maxWidth.coerceIn(64, 2048)
        val scale = if (srcW > clampedMax) clampedMax.toFloat() / srcW.toFloat() else 1f
        val outW = (srcW * scale).roundToInt().coerceIn(1, 2048)
        val outH = (srcH * scale).roundToInt().coerceIn(1, 2048)

        val pixels = IntArray(outW * outH)
        val bg = scene.bgColor.let { if ((it ushr 24) == 0) 0xFF10131A.toInt() else it }
        pixels.fill(bg)

        for (layer in scene.layers) {
            if (!layer.activeAt(timeMs)) continue
            val evaluated = layer.at(timeMs, scene.fps)
            val alpha = evaluated.opacity.coerceIn(0f, 1f)
            if (alpha <= 0.01f || evaluated.kind == "audio" || evaluated.kind == "camera") continue

            val loc = evaluated.location
            val sc = evaluated.scale
            val cx = (loc[0] / srcW.toFloat()) * outW
            val cy = (loc[1] / srcH.toFloat()) * outH

            val baseColor = when (evaluated.kind) {
                "nullobj" -> 0xFF38BDF8.toInt()
                "text" -> evaluated.fillColor
                else -> if (evaluated.fillType == "none") 0xFF6366F1.toInt() else evaluated.fillColor
            }
            val sizeProp = evaluated.prop("size")
            val halfW = ((sizeProp?.getOrNull(0) ?: (if (evaluated.kind == "text") evaluated.wrapWidth / 2f else 120f)) *
                abs(sc[0]) * (outW.toFloat() / srcW)).coerceIn(8f, outW * 0.48f)
            val halfH = ((sizeProp?.getOrNull(1) ?: (if (evaluated.kind == "text") evaluated.textSize * 2.2f else 80f)) *
                abs(sc[1]) * (outH.toFloat() / srcH)).coerceIn(6f, outH * 0.48f)

            val x0 = (cx - halfW).roundToInt().coerceIn(0, outW - 1)
            val x1 = (cx + halfW).roundToInt().coerceIn(0, outW - 1)
            val y0 = (cy - halfH).roundToInt().coerceIn(0, outH - 1)
            val y1 = (cy + halfH).roundToInt().coerceIn(0, outH - 1)

            if (evaluated.kind == "text") {
                val slotsFx = evaluated.effects.firstOrNull { it["id"] == SELECTIVE_TEXT_FILL_ID && it["hidden"] != "true" }
                val graphemeColors = if (slotsFx != null && evaluated.content.isNotEmpty()) {
                    val slots = SelectiveTextFill.resolveEffectiveSlots(slotsFx, evaluated.t)
                    SelectiveTextFill.resolveGraphemeColors(evaluated.content, slots)
                } else {
                    emptyMap()
                }
                val tokens = SelectiveTextFill.tokenize(evaluated.content)
                val gCount = tokens.graphemes.size.coerceAtLeast(1)
                val spanW = (x1 - x0 + 1).coerceAtLeast(1)
                for (py in y0..y1) {
                    for (px in x0..x1) {
                        val gIdx = (((px - x0).toFloat() / spanW) * gCount).toInt().coerceIn(0, gCount - 1)
                        val color = graphemeColors[gIdx] ?: baseColor
                        blendPixel(pixels, py * outW + px, color, alpha)
                    }
                }
            } else {
                for (py in y0..y1) {
                    for (px in x0..x1) {
                        blendPixel(pixels, py * outW + px, baseColor, alpha)
                    }
                }
            }
        }

        val pngBytes = encodeRgbaPng(pixels, outW, outH)
        return RenderedFrame(pngBytes, outW, outH, timeMs, "software")
    }

    private fun blendPixel(buf: IntArray, idx: Int, src: Int, extraAlpha: Float) {
        val sa = (((src ushr 24) and 0xFF) / 255f * extraAlpha).coerceIn(0f, 1f)
        if (sa <= 0f) return
        val dst = buf[idx]
        val dr = (dst ushr 16) and 0xFF
        val dg = (dst ushr 8) and 0xFF
        val db = dst and 0xFF
        val sr = (src ushr 16) and 0xFF
        val sg = (src ushr 8) and 0xFF
        val sb = src and 0xFF
        val inv = 1f - sa
        val rr = (sr * sa + dr * inv).roundToInt().coerceIn(0, 255)
        val rg = (sg * sa + dg * inv).roundToInt().coerceIn(0, 255)
        val rb = (sb * sa + db * inv).roundToInt().coerceIn(0, 255)
        buf[idx] = (0xFF shl 24) or (rr shl 16) or (rg shl 8) or rb
    }

    companion object {
        fun encodeRgbaPng(argbPixels: IntArray, width: Int, height: Int): ByteArray {
            val rawScanlines = ByteArray(height * (1 + width * 4))
            var pos = 0
            for (y in 0 until height) {
                rawScanlines[pos++] = 0 // Filter: None
                for (x in 0 until width) {
                    val p = argbPixels[y * width + x]
                    rawScanlines[pos++] = ((p ushr 16) and 0xFF).toByte() // R
                    rawScanlines[pos++] = ((p ushr 8) and 0xFF).toByte()  // G
                    rawScanlines[pos++] = (p and 0xFF).toByte()           // B
                    rawScanlines[pos++] = ((p ushr 24) and 0xFF).toByte() // A
                }
            }

            val deflater = Deflater(Deflater.DEFAULT_COMPRESSION)
            deflater.setInput(rawScanlines)
            deflater.finish()
            val compressed = ByteArrayOutputStream()
            val buf = ByteArray(4096)
            while (!deflater.finished()) {
                val count = deflater.deflate(buf)
                compressed.write(buf, 0, count)
            }
            deflater.end()

            val out = ByteArrayOutputStream()
            val dos = DataOutputStream(out)
            // PNG Signature
            dos.write(byteArrayOf(137.toByte(), 80, 78, 71, 13, 10, 26, 10))
            // IHDR
            val ihdr = ByteArrayOutputStream()
            DataOutputStream(ihdr).apply {
                writeInt(width)
                writeInt(height)
                writeByte(8) // bit depth
                writeByte(6) // color type: RGBA
                writeByte(0) // compression
                writeByte(0) // filter
                writeByte(0) // interlace
            }
            writeChunk(dos, "IHDR", ihdr.toByteArray())
            writeChunk(dos, "IDAT", compressed.toByteArray())
            writeChunk(dos, "IEND", ByteArray(0))
            dos.flush()
            return out.toByteArray()
        }

        private fun writeChunk(dos: DataOutputStream, type: String, data: ByteArray) {
            dos.writeInt(data.size)
            val typeBytes = type.toByteArray(Charsets.US_ASCII)
            dos.write(typeBytes)
            dos.write(data)
            val crc = CRC32()
            crc.update(typeBytes)
            crc.update(data)
            dos.writeInt(crc.value.toInt())
        }
    }
}

interface McpSceneSession {
    val projectId: String?
    val currentScene: Scene
    val playheadMs: Int
    val playheadFrame: Int
    val canUndo: Boolean
    val canRedo: Boolean
    val selectedLayerId: Long?

    fun commitScene(
        nextScene: Scene,
        actionLabel: String,
        selectedLayerId: Long? = this.selectedLayerId,
        seekMs: Int? = null,
    )

    fun undo(): Boolean
    fun redo(): Boolean
    fun saveProject(): Boolean
    fun listProjects(): List<ProjectInfo>
    fun openProject(id: String): Scene?
    fun createProject(scene: Scene): String
}

/**
 * Pure-JVM headless session backed by an in-memory Undo/Redo stack and optional [ProjectStore].
 */
class McpHeadlessSession(
    initialScene: Scene = Scene.create("Untitled AI Project", 1080, 1920, 30, 0xFF000000.toInt()),
    initialProjectId: String? = null,
    private val store: ProjectStore? = null,
) : McpSceneSession {
    private val lock = Any()
    private val undoStack = ArrayDeque<Scene>()
    private val redoStack = ArrayDeque<Scene>()

    @Volatile override var projectId: String? = initialProjectId
        private set

    @Volatile override var currentScene: Scene = initialScene
        private set

    @Volatile override var playheadMs: Int = 0
        private set

    @Volatile override var selectedLayerId: Long? = null
        private set

    override val playheadFrame: Int
        get() = currentScene.frameAt(playheadMs)

    override val canUndo: Boolean
        get() = synchronized(lock) { undoStack.isNotEmpty() }

    override val canRedo: Boolean
        get() = synchronized(lock) { redoStack.isNotEmpty() }

    override fun commitScene(
        nextScene: Scene,
        actionLabel: String,
        selectedLayerId: Long?,
        seekMs: Int?,
    ) {
        synchronized(lock) {
            if (nextScene.node !== currentScene.node) {
                undoStack.addLast(currentScene)
                while (undoStack.size > 200) undoStack.removeFirst()
                redoStack.clear()
                currentScene = nextScene
            }
            if (selectedLayerId == null || nextScene.layer(selectedLayerId) != null) {
                this.selectedLayerId = selectedLayerId
            }
            if (seekMs != null) {
                playheadMs = seekMs.coerceAtLeast(0)
            }
        }
    }

    override fun undo(): Boolean = synchronized(lock) {
        val prev = undoStack.removeLastOrNull() ?: return false
        redoStack.addLast(currentScene)
        currentScene = prev
        if (selectedLayerId != null && prev.layer(selectedLayerId!!) == null) {
            selectedLayerId = null
        }
        true
    }

    override fun redo(): Boolean = synchronized(lock) {
        val next = redoStack.removeLastOrNull() ?: return false
        undoStack.addLast(currentScene)
        currentScene = next
        true
    }

    override fun saveProject(): Boolean {
        val activeStore = store ?: return false
        val id = projectId ?: activeStore.create(currentScene).also { projectId = it }
        activeStore.save(id, currentScene)
        return true
    }

    override fun listProjects(): List<ProjectInfo> = store?.list(includeDamaged = false).orEmpty()

    override fun openProject(id: String): Scene? {
        val activeStore = store ?: return null
        val loaded = activeStore.load(id) ?: return null
        synchronized(lock) {
            undoStack.clear()
            redoStack.clear()
            projectId = id
            currentScene = loaded
            playheadMs = 0
            selectedLayerId = null
        }
        return loaded
    }

    override fun createProject(scene: Scene): String {
        val activeStore = store
        val id = activeStore?.create(scene) ?: "mem-${System.currentTimeMillis()}"
        synchronized(lock) {
            undoStack.clear()
            redoStack.clear()
            projectId = id
            currentScene = scene
            playheadMs = 0
            selectedLayerId = null
        }
        return id
    }
}

/**
 * Thread-safe bridge to Aether's active [EditorState] (or fallback headless session when on Home).
 */
class McpLiveSessionBridge(
    private val storeProvider: () -> ProjectStore,
    private val editorProvider: () -> EditorState?,
    private val openInUi: ((String) -> Unit)? = null,
    private val mainDispatcher: CoroutineDispatcher = Dispatchers.Main,
    private val onProjectsChanged: () -> Unit = {},
) : McpSceneSession {
    private val fallback = McpHeadlessSession(store = storeProvider())

    private fun <T> onMain(block: () -> T): T =
        runBlocking(mainDispatcher) { runCatching(block) }.getOrThrow()

    override val projectId: String?
        get() = editorProvider()?.projectId ?: fallback.projectId

    override val currentScene: Scene
        get() = editorProvider()?.let { onMain { it.scene } } ?: fallback.currentScene

    override val playheadMs: Int
        get() = editorProvider()?.let { onMain { it.timeMs } } ?: fallback.playheadMs

    override val playheadFrame: Int
        get() = editorProvider()?.let { onMain { it.frame } } ?: fallback.playheadFrame

    override val canUndo: Boolean
        get() = editorProvider()?.let { onMain { it.canUndo } } ?: fallback.canUndo

    override val canRedo: Boolean
        get() = editorProvider()?.let { onMain { it.canRedo } } ?: fallback.canRedo

    override val selectedLayerId: Long?
        get() = editorProvider()?.let { onMain { it.selectedId } } ?: fallback.selectedLayerId

    override fun commitScene(
        nextScene: Scene,
        actionLabel: String,
        selectedLayerId: Long?,
        seekMs: Int?,
    ) {
        val live = editorProvider()
        if (live != null) {
            onMain {
                live.playing = false
                live.commitTyping()
                live.endGesture()
                live.edit { nextScene }
                if (selectedLayerId == null || live.scene.layer(selectedLayerId) != null) {
                    live.selectedId = selectedLayerId
                }
                if (seekMs != null) {
                    live.frame = live.scene.frameAt(seekMs.coerceAtLeast(0)).coerceIn(0, maxOf(live.scene.lastFrame, 0))
                }
            }
        } else {
            fallback.commitScene(nextScene, actionLabel, selectedLayerId, seekMs)
            fallback.projectId?.let { id ->
                runCatching { storeProvider().save(id, fallback.currentScene) }
                onProjectsChanged()
            }
        }
    }

    override fun undo(): Boolean {
        val live = editorProvider()
        return if (live != null) {
            onMain {
                val before = live.canUndo
                if (before) live.undo()
                before
            }
        } else {
            val undone = fallback.undo()
            if (undone) {
                fallback.projectId?.let { id ->
                    runCatching { storeProvider().save(id, fallback.currentScene) }
                    onProjectsChanged()
                }
            }
            undone
        }
    }

    override fun redo(): Boolean {
        val live = editorProvider()
        return if (live != null) {
            onMain {
                val before = live.canRedo
                if (before) live.redo()
                before
            }
        } else {
            val redone = fallback.redo()
            if (redone) {
                fallback.projectId?.let { id ->
                    runCatching { storeProvider().save(id, fallback.currentScene) }
                    onProjectsChanged()
                }
            }
            redone
        }
    }

    override fun saveProject(): Boolean {
        val live = editorProvider()
        return if (live != null) {
            val sceneCopy = onMain {
                live.commitTyping()
                live.endGesture()
                live.saver.flush()
                live.sceneForSave(live.project)
            }
            storeProvider().save(live.projectId, sceneCopy)
            onProjectsChanged()
            true
        } else {
            val saved = fallback.saveProject()
            if (saved) onProjectsChanged()
            saved
        }
    }

    override fun listProjects(): List<ProjectInfo> =
        storeProvider().list(includeDamaged = false)

    override fun openProject(id: String): Scene? {
        val loaded = storeProvider().load(id) ?: return null
        fallback.openProject(id)
        openInUi?.invoke(id)
        return loaded
    }

    override fun createProject(scene: Scene): String {
        val id = storeProvider().create(scene)
        fallback.openProject(id)
        onProjectsChanged()
        openInUi?.invoke(id)
        return id
    }
}

class McpSceneExecutor(
    private val session: McpSceneSession,
    private val contextProvider: () -> Context? = { null },
    private val presetStoreProvider: () -> PresetStore? = { null },
    private val effectCatalogProvider: () -> EffectCatalog? = { null },
    private val frameRenderer: McpFrameRenderer = SoftwareFrameRenderer(),
    private val localTranscriber: LocalTranscriber = NoOpLocalTranscriber(),
    private val assetsFallbackDir: File? = null,
) {
    internal val sceneSession: McpSceneSession get() = session

    private class TxState(
        var scene: Scene,
        var selectedId: Long?,
        var playheadMs: Int,
        val inBatch: Boolean,
    )

    companion object {
        val NAMED_EASINGS: Map<String, Easing> = mapOf(
            "linear" to Easing.Linear,
            "ease_in" to Easing("cubicBezier", listOf(0.42f, 0f, 1f, 1f)),
            "ease_out" to Easing("cubicBezier", listOf(0f, 0f, 0.58f, 1f)),
            "ease_in_out" to Easing("cubicBezier", listOf(0.42f, 0f, 0.58f, 1f)),
            "ease_in_out_expo" to Easing("cubicBezier", listOf(0.87f, 0f, 0.13f, 1f)),
            "overshoot_bounce" to Easing("cubicBezier", listOf(0.34f, 1.56f, 0.64f, 1f)),
            "whip_in" to Easing("cubicBezier", listOf(0.9f, 0f, 1f, 0.4f)),
            "whip_out" to Easing("cubicBezier", listOf(0f, 0.6f, 0.1f, 1f)),
            "snappy_zoom" to Easing("cubicBezier", listOf(0.16f, 1f, 0.3f, 1f)),
            "bounce" to Easing("bounce", listOf(0.3f, 0.8f)),
            "elastic" to Easing("elastic", listOf(0.25f, 1f, 0.5f, 1f)),
        )

        fun parseColorHex(raw: String): Int {
            val cleaned = raw.trim().removePrefix("#").removePrefix("0x").removePrefix("0X")
            val parsed = when (cleaned.length) {
                6 -> (0xFF000000L or cleaned.toLong(16)).toInt()
                8 -> cleaned.toLong(16).toInt()
                else -> throw IllegalArgumentException("Invalid color hex '$raw' (expected #RRGGBB or #AARRGGBB)")
            }
            return parsed
        }
    }

    fun executeTool(name: String, args: JSONObject): McpToolResult {
        val tx = TxState(
            scene = session.currentScene,
            selectedId = session.selectedLayerId,
            playheadMs = session.playheadMs,
            inBatch = false,
        )
        return try {
            if (name == "batch_edit") {
                executeBatchEdit(args)
            } else {
                val result = executeStep(name, args, tx)
                if (tx.scene.node !== session.currentScene.node) {
                    session.commitScene(tx.scene, name, tx.selectedId, tx.playheadMs)
                }
                result
            }
        } catch (e: Exception) {
            McpToolResult.error(e.message ?: "Tool $name failed")
        }
    }

    fun readProjectSummaryJson(): JSONObject = buildProjectStateJson(session.currentScene)

    fun readEffectsCatalogJson(): JSONObject {
        val defs = availableEffects()
        val arr = JSONArray()
        for (def in defs) {
            arr.put(effectDefToJson(def))
        }
        return JSONObject().put("count", arr.length()).put("effects", arr)
    }

    fun readPresetsCatalogJson(): JSONObject {
        val store = presetStoreProvider()
        val list = store?.list().orEmpty()
        val arr = JSONArray()
        for (p in list) {
            arr.put(presetToJson(p))
        }
        return JSONObject().put("count", arr.length()).put("presets", arr)
    }

    private fun executeBatchEdit(args: JSONObject): McpToolResult {
        val ops = args.optJSONArray("operations")
            ?: throw IllegalArgumentException("batch_edit requires 'operations' array")
        if (ops.length() == 0) {
            return McpToolResult.jsonText(
                JSONObject().put("ok", true).put("stepsExecuted", 0).put("results", JSONArray()),
            )
        }
        val tx = TxState(
            scene = session.currentScene,
            selectedId = session.selectedLayerId,
            playheadMs = session.playheadMs,
            inBatch = true,
        )
        val stepResults = JSONArray()
        for (i in 0 until ops.length()) {
            val op = ops.optJSONObject(i)
                ?: return rollbackBatchError(i, "<invalid>", "Operation at index $i is not a JSON object")
            val toolName = op.optString("tool").takeIf { it.isNotBlank() }
                ?: return rollbackBatchError(i, "<missing>", "Operation at index $i missing 'tool'")
            if (toolName == "batch_edit") {
                return rollbackBatchError(i, toolName, "Nested batch_edit is not allowed")
            }
            val toolArgs = op.optJSONObject("arguments") ?: JSONObject()
            try {
                val res = executeStep(toolName, toolArgs, tx)
                if (res.isError) {
                    val msg = res.structuredData?.optString("error")
                        ?: (res.content.firstOrNull() as? McpContent.Text)?.text
                        ?: "Step failed"
                    return rollbackBatchError(i, toolName, msg)
                }
                stepResults.put(
                    JSONObject()
                        .put("stepIndex", i)
                        .put("tool", toolName)
                        .put("result", res.structuredData ?: JSONObject().put("ok", true)),
                )
            } catch (e: Exception) {
                return rollbackBatchError(i, toolName, e.message ?: "Step threw ${e.javaClass.simpleName}")
            }
        }
        session.commitScene(
            nextScene = tx.scene,
            actionLabel = "batch_edit (${ops.length()} ops)",
            selectedLayerId = tx.selectedId,
            seekMs = tx.playheadMs,
        )
        val summary = JSONObject()
            .put("ok", true)
            .put("stepsExecuted", ops.length())
            .put("undoEntryCreated", true)
            .put("canUndo", session.canUndo)
            .put("layerCount", session.currentScene.layers.size)
            .put("results", stepResults)
        return McpToolResult.jsonText(summary)
    }

    private fun rollbackBatchError(index: Int, tool: String, message: String): McpToolResult {
        val data = JSONObject()
            .put("ok", false)
            .put("rolledBack", true)
            .put("failedStepIndex", index)
            .put("failedTool", tool)
            .put("error", message)
        return McpToolResult(
            content = listOf(McpContent.Text(data.toString())),
            isError = true,
            structuredData = data,
        )
    }

    private fun executeStep(name: String, args: JSONObject, tx: TxState): McpToolResult = when (name) {
        "get_project_state" -> McpToolResult.jsonText(buildProjectStateJson(tx.scene))
        "get_layer_details" -> handleGetLayerDetails(args, tx)
        "create_project" -> handleCreateProject(args, tx)
        "list_projects" -> handleListProjects()
        "open_project" -> handleOpenProject(args, tx)
        "save_project" -> handleSaveProject(tx)
        "undo_last_batch", "undo" -> handleUndo(tx)
        "redo" -> handleRedo(tx)
        "add_layer" -> handleAddLayer(args, tx)
        "update_layer_transform" -> handleUpdateLayerTransform(args, tx)
        "set_parent" -> handleSetParent(args, tx)
        "set_vector_path" -> handleSetVectorPath(args, tx)
        "duplicate_layer" -> handleDuplicateLayer(args, tx)
        "delete_layer" -> handleDeleteLayer(args, tx)
        "reorder_layer" -> handleReorderLayer(args, tx)
        "add_keyframes" -> handleAddKeyframes(args, tx)
        "set_easing" -> handleSetEasing(args, tx)
        "list_available_effects" -> handleListAvailableEffects(args)
        "add_effect" -> handleAddEffect(args, tx)
        "update_effect_params" -> handleUpdateEffectParams(args, tx)
        "remove_effect" -> handleRemoveEffect(args, tx)
        "set_selective_text_fill" -> handleSetSelectiveTextFill(args, tx)
        "list_saved_presets" -> handleListSavedPresets(args)
        "apply_saved_preset" -> handleApplySavedPreset(args, tx)
        "list_markers" -> handleListMarkers(tx)
        "add_markers" -> handleAddMarkers(args, tx)
        "clear_markers" -> handleClearMarkers(tx)
        "import_lyrics_sync" -> handleImportLyricsSync(args, tx)
        "detect_audio_beats" -> handleDetectAudioBeats(args, tx)
        "render_frame" -> handleRenderFrame(args, tx)
        else -> throw IllegalArgumentException("Unknown MCP tool: $name")
    }

    private fun buildProjectStateJson(scene: Scene): JSONObject {
        val layersArr = JSONArray()
        scene.layers.forEachIndexed { index, layer ->
            val fxArr = JSONArray()
            var kfCount = 0
            layer.effects.forEachIndexed { fxIdx, fx ->
                fxArr.put(
                    JSONObject()
                        .put("index", fxIdx)
                        .put("id", fx["id"].orEmpty())
                        .put("hidden", fx["hidden"] == "true"),
                )
            }
            fun countKfs(n: XmlNode) {
                if (n.name == "kf") kfCount++
                n.children.forEach(::countKfs)
            }
            countKfs(layer.node)
            val loc = layer.location
            val sc = layer.scale
            val tlt = layer.tilt
            layersArr.put(
                JSONObject()
                    .put("id", layer.id)
                    .put("index", index)
                    .put("kind", layer.kind)
                    .put("label", layer.label)
                    .put("startTimeMs", layer.startTime)
                    .put("endTimeMs", layer.endTime)
                    .put("parentId", layer.node["parent"]?.toLongOrNull() ?: JSONObject.NULL)
                    .put("hidden", layer.hidden)
                    .put("locked", layer.locked)
                    .put("is3d", layer.is3d)
                    .put("position", JSONArray(listOf(loc[0], loc[1], loc[2])))
                    .put("scale", JSONArray(listOf(sc[0], sc[1])))
                    .put("rotation", layer.rotation)
                    .put("tilt", JSONArray(listOf(tlt[0], tlt[1])))
                    .put("opacity", layer.opacity)
                    .put("blendMode", layer.blend)
                    .put("effectsCount", layer.effects.size)
                    .put("effects", fxArr)
                    .put("keyframeCount", kfCount)
                    .apply {
                        if (layer.kind == "text") put("text", layer.content)
                    },
            )
        }
        val markersArr = markersJsonArray(scene)
        return JSONObject()
            .put("projectId", session.projectId ?: JSONObject.NULL)
            .put("title", scene.title)
            .put("width", scene.width)
            .put("height", scene.height)
            .put("fps", scene.fps)
            .put("durationMs", scene.totalTime)
            .put("playheadMs", session.playheadMs)
            .put("playheadFrame", session.playheadFrame)
            .put("depthOrder", scene.depthOrder)
            .put("canUndo", session.canUndo)
            .put("canRedo", session.canRedo)
            .put("layers", layersArr)
            .put("markers", markersArr)
    }

    private fun handleGetLayerDetails(args: JSONObject, tx: TxState): McpToolResult {
        val layerId = requireLayerId(args)
        val layer = tx.scene.layer(layerId) ?: throw IllegalArgumentException("Layer not found: $layerId")
        val transformObj = JSONObject()
        val transformNode = layer.node.child("transform")
        if (transformNode != null) {
            for (child in transformNode.children) {
                transformObj.put(child.name, propNodeJson(child, layer))
            }
        }
        val fxArr = JSONArray()
        layer.effects.forEachIndexed { idx, fx ->
            val paramsObj = JSONObject()
            for (p in fx.children) {
                if (p.name == "property") {
                    val pName = p["name"] ?: continue
                    paramsObj.put(pName, propNodeJson(p, layer))
                }
            }
            fxArr.put(
                JSONObject()
                    .put("index", idx)
                    .put("id", fx["id"].orEmpty())
                    .put("hidden", fx["hidden"] == "true")
                    .put("params", paramsObj),
            )
        }
        val slotsArr = JSONArray()
        val selIdx = layer.selectiveFillEffectIndex()
        if (selIdx >= 0) {
            for (slot in layer.effects[selIdx].selectiveFillSlots()) {
                slotsArr.put(
                    JSONObject()
                        .put("id", slot.id)
                        .put("mode", slot.mode.name)
                        .put("wordIndex", slot.wordIndex)
                        .put("startGrapheme", slot.startGrapheme)
                        .put("endGrapheme", slot.endGrapheme)
                        .put("colorHex", formatColor(slot.colorArgb))
                        .put("enabled", slot.enabled)
                        .put("cachedLabel", slot.cachedLabel ?: JSONObject.NULL),
                )
            }
        }
        val contoursArr = JSONArray()
        layer.contours.orEmpty().forEach { contour ->
            val pts = JSONArray()
            contour.knots.forEach { knot ->
                pts.put(
                    JSONObject()
                        .put("x", knot.p.x)
                        .put("y", knot.p.y)
                        .apply {
                            knot.inHandle?.let { put("inX", it.x).put("inY", it.y) }
                            knot.outHandle?.let { put("outX", it.x).put("outY", it.y) }
                        },
                )
            }
            contoursArr.put(JSONObject().put("closed", contour.closed).put("points", pts))
        }

        val out = JSONObject()
            .put("id", layer.id)
            .put("kind", layer.kind)
            .put("label", layer.label)
            .put("startTimeMs", layer.startTime)
            .put("endTimeMs", layer.endTime)
            .put("parentId", layer.node["parent"]?.toLongOrNull() ?: JSONObject.NULL)
            .put("hidden", layer.hidden)
            .put("locked", layer.locked)
            .put("is3d", layer.is3d)
            .put("blendMode", layer.blend)
            .put("fillType", layer.fillType)
            .put("fillColor", formatColor(layer.fillColor))
            .put("transform", transformObj)
            .put("effects", fxArr)
            .put("selectiveFillSlots", slotsArr)
            .put("vectorContours", contoursArr)
        if (layer.kind == "text") {
            out.put("text", layer.content)
            out.put("font", layer.font)
            out.put("textSize", layer.textSize)
            out.put("wrapWidth", layer.wrapWidth)
            out.put("textAlign", layer.textAlign)
        }
        if (layer.stroke.present) {
            out.put(
                "stroke",
                JSONObject()
                    .put("enabled", layer.stroke.enabled)
                    .put("color", formatColor(layer.stroke.color))
                    .put("width", layer.stroke.width),
            )
        }
        return McpToolResult.jsonText(out)
    }

    private fun propNodeJson(node: XmlNode, layer: Layer): JSONObject {
        val kfs = JSONArray()
        node.keyframes.forEachIndexed { idx, kf ->
            kfs.put(
                JSONObject()
                    .put("index", idx)
                    .put("t", kf.t)
                    .put("timeMs", layer.timeOf(kf.t))
                    .put("value", kf.v)
                    .put("easing", kf.e ?: "linear"),
            )
        }
        return JSONObject()
            .put("value", node.valueAt(0f) ?: node["value"].orEmpty())
            .put("isKeyframed", node.isKeyframed)
            .put("keyframes", kfs)
    }

    private fun handleCreateProject(args: JSONObject, tx: TxState): McpToolResult {
        val title = args.optString("title").trim().ifEmpty { "AI Project" }
        val width = args.optInt("width", 1080).coerceIn(64, 4096)
        val height = args.optInt("height", 1920).coerceIn(64, 4096)
        val fps = args.optInt("fps", 30).coerceIn(1, 120)
        val bgColor = args.optString("bgColor").takeIf { it.isNotBlank() }?.let(::parseColorHex) ?: 0xFF000000.toInt()
        val durationMs = args.optInt("durationMs", 0).coerceAtLeast(0)
        var scene = Scene.create(title, width, height, fps, bgColor)
        if (durationMs > 0) {
            scene = Scene(scene.node.with("totalTime", "$durationMs"))
        }
        val id = session.createProject(scene)
        tx.scene = scene
        tx.selectedId = null
        tx.playheadMs = 0
        return McpToolResult.jsonText(
            JSONObject()
                .put("ok", true)
                .put("projectId", id)
                .put("title", title)
                .put("width", width)
                .put("height", height)
                .put("fps", fps),
        )
    }

    private fun handleListProjects(): McpToolResult {
        val arr = JSONArray()
        for (p in session.listProjects()) {
            arr.put(
                JSONObject()
                    .put("id", p.id)
                    .put("title", p.title)
                    .put("width", p.width)
                    .put("height", p.height)
                    .put("fps", p.fps)
                    .put("durationMs", p.durationMs)
                    .put("modifiedMs", p.modified)
                    .put("isElement", p.isElement),
            )
        }
        return McpToolResult.jsonText(JSONObject().put("count", arr.length()).put("projects", arr))
    }

    private fun handleOpenProject(args: JSONObject, tx: TxState): McpToolResult {
        val id = args.optString("projectId").trim().takeIf { it.isNotEmpty() }
            ?: throw IllegalArgumentException("Missing projectId")
        val scene = session.openProject(id) ?: throw IllegalArgumentException("Project not found: $id")
        tx.scene = scene
        tx.selectedId = null
        tx.playheadMs = 0
        return McpToolResult.jsonText(
            JSONObject()
                .put("ok", true)
                .put("projectId", id)
                .put("title", scene.title)
                .put("layerCount", scene.layers.size),
        )
    }

    private fun handleSaveProject(tx: TxState): McpToolResult {
        if (tx.scene.node !== session.currentScene.node) {
            session.commitScene(tx.scene, "save_project", tx.selectedId, tx.playheadMs)
        }
        val saved = session.saveProject()
        return McpToolResult.jsonText(
            JSONObject()
                .put("ok", saved)
                .put("projectId", session.projectId ?: JSONObject.NULL),
        )
    }

    private fun handleUndo(tx: TxState): McpToolResult {
        val ok = session.undo()
        tx.scene = session.currentScene
        tx.selectedId = session.selectedLayerId
        return McpToolResult.jsonText(
            JSONObject().put("ok", ok).put("canUndo", session.canUndo).put("canRedo", session.canRedo),
        )
    }

    private fun handleRedo(tx: TxState): McpToolResult {
        val ok = session.redo()
        tx.scene = session.currentScene
        tx.selectedId = session.selectedLayerId
        return McpToolResult.jsonText(
            JSONObject().put("ok", ok).put("canUndo", session.canUndo).put("canRedo", session.canRedo),
        )
    }

    private fun handleAddLayer(args: JSONObject, tx: TxState): McpToolResult {
        val rawType = (args.optString("type").ifBlank { args.optString("kind") }).trim().lowercase(Locale.ROOT)
        if (rawType.isEmpty()) throw IllegalArgumentException("add_layer requires 'type'")
        val scene = tx.scene
        val id = scene.freeLayerId()
        val startMs = args.optInt("startMs", tx.playheadMs).coerceAtLeast(0)
        val durationMs = args.optInt("durationMs", 5000).coerceAtLeast(100)
        val endMs = args.optInt("endMs", startMs + durationMs).coerceAtLeast(startMs + 1)
        val label = args.optString("label").trim().ifEmpty { defaultLayerLabel(rawType, id) }
        val pos = parseVec3(args.opt("position"), scene.width / 2f, scene.height / 2f, 0f)
        val scaleArr = parseVec2(args.opt("scale"), 1f, 1f)
        val rotation = args.optDouble("rotation", 0.0).toFloat()
        val opacity = args.optDouble("opacity", 1.0).toFloat().coerceIn(0f, 1f)
        val colorHex = args.optString("colorHex").takeIf { it.isNotBlank() }
        val colorInt = colorHex?.let(::parseColorHex) ?: 0xFFFFFFFF.toInt()
        val parentId = if (args.has("parentId") && !args.isNull("parentId")) args.optLong("parentId") else null

        var extraMedia: List<MediaDeclaration> = emptyList()
        var nextScene = scene
        var layer: Layer = when (rawType) {
            "text" -> {
                val text = args.optString("text")
                val font = args.optString("font").ifBlank { "googlefonts?name=Roboto&weight=400" }
                val textSize = args.optDouble("size", 24.0).toFloat().coerceAtLeast(1f)
                val align = args.optString("align").ifBlank { "center" }
                val wrapW = args.optInt("wrapWidth", (scene.width * 0.85f).roundToInt().coerceAtLeast(120))
                Layer(
                    XmlNode(
                        "text",
                        linkedMapOf(
                            "id" to "$id",
                            "label" to label,
                            "startTime" to "$startMs",
                            "endTime" to "$endMs",
                            "fillType" to "color",
                            "mediaFillMode" to "fill",
                            "size" to formatFloats(floatArrayOf(textSize)),
                            "font" to font,
                            "wrapWidth" to "$wrapW",
                            "align" to align,
                            "textMetrics" to "pixel",
                        ),
                    ),
                ).withContent(text).withFill("color", colorInt)
            }
            "shape" -> {
                val shapeName = args.optString("shape").ifBlank { ".rect" }
                val w = args.optDouble("width", 200.0).toFloat() / 2f
                val h = args.optDouble("height", 200.0).toFloat() / 2f
                Layer(
                    XmlNode(
                        "shape",
                        linkedMapOf(
                            "id" to "$id",
                            "label" to label,
                            "startTime" to "$startMs",
                            "endTime" to "$endMs",
                            "fillType" to "color",
                            "mediaFillMode" to "fill",
                            "s" to shapeName,
                        ),
                    ),
                ).withFill("color", colorInt).withProp("size", "vec2", w, h)
            }
            "null", "nullobj" -> {
                Layer(
                    XmlNode(
                        "nullobj",
                        linkedMapOf(
                            "id" to "$id",
                            "label" to label,
                            "startTime" to "$startMs",
                            "endTime" to "$endMs",
                        ),
                    ),
                )
            }
            "camera_3d", "camera" -> {
                val zoom = cameraZoomOf(60f, max(scene.width, scene.height))
                val camZ = if (args.has("position")) pos[2] else -zoom
                val fov = args.optDouble("fov", 60.0).toFloat().coerceIn(0.1f, 179.9f)
                nextScene = nextScene.withDepthOrder(true)
                fun value(n: String, v: Float) = XmlNode(n, mapOf("value" to formatFloats(floatArrayOf(v))))
                Layer(
                    XmlNode(
                        "camera",
                        linkedMapOf(
                            "id" to "$id",
                            "label" to label,
                            "startTime" to "$startMs",
                            "endTime" to "$endMs",
                            "type" to "perspective",
                        ),
                        listOf(
                            value("fov", fov),
                            XmlNode("focus-blur", mapOf("enabled" to "false"), listOf(value("strength", 0.5f), value("depth-of-field", zoom / 10f), value("distance", zoom))),
                            XmlNode("fog", mapOf("enabled" to "false"), listOf(XmlNode("color", mapOf("value" to "#ffffffff")), value("near-z", zoom), value("far-z", zoom * 2f))),
                        ),
                    ),
                ).withTransform("location", pos[0], pos[1], camZ)
            }
            "adjustment" -> {
                val adjFx = buildEffectNode("absent.backdrop", emptyMap())
                Layer(
                    XmlNode(
                        "shape",
                        linkedMapOf(
                            "id" to "$id",
                            "label" to label,
                            "startTime" to "$startMs",
                            "endTime" to "$endMs",
                            "fillType" to "color",
                            "mediaFillMode" to "fill",
                            "s" to ".rect",
                        ),
                    ),
                ).withFill("color", 0x00000000).withProp("size", "vec2", scene.width / 2f, scene.height / 2f).addEffect(adjFx)
            }
            "vector_path" -> {
                val strokeWidth = args.optDouble("strokeWidth", 6.0).toFloat().coerceAtLeast(0.5f)
                val strokeColor = args.optString("strokeColor").takeIf { it.isNotBlank() }?.let(::parseColorHex) ?: 0xFFFFFFFF.toInt()
                val closed = args.optBoolean("closed", false)
                val pts = parsePathKnots(args.optJSONArray("points"))
                val contour = if (pts.isNotEmpty()) listOf(Contour(pts, closed)) else emptyList()
                val fill = args.optString("fillColor").takeIf { it.isNotBlank() }?.let(::parseColorHex)
                var vecLayer = Layer(
                    XmlNode(
                        "shape",
                        linkedMapOf(
                            "id" to "$id",
                            "label" to label,
                            "startTime" to "$startMs",
                            "endTime" to "$endMs",
                            "fillType" to if (fill != null) "color" else "none",
                            "mediaFillMode" to "fill",
                        ),
                    ),
                ).withStrokeEnabled(true)
                    .withValue(app.absentmotion.model.PropRef(app.absentmotion.model.PropRef.Kind.Child, "path-stroke/color"), formatColor(strokeColor))
                    .withValue(app.absentmotion.model.PropRef(app.absentmotion.model.PropRef.Kind.Child, "path-stroke/size"), formatFloats(floatArrayOf(strokeWidth)))
                if (fill != null) vecLayer = vecLayer.withFill("color", fill)
                if (contour.isNotEmpty()) vecLayer = vecLayer.withContours(contour)
                vecLayer
            }
            "element_3d" -> {
                val mediaPath = args.optString("mediaPath").ifBlank { args.optString("uri") }.trim()
                val elementId = args.optString("elementId").trim()
                if (mediaPath.isNotEmpty() && (mediaPath.endsWith(".obj", true) || mediaPath.endsWith(".glb", true) || mediaPath.endsWith(".gltf", true))) {
                    val uriStr = toUriString(mediaPath)
                    fun prop(n: String, v: Float) = XmlNode("property", mapOf("name" to n, "type" to "float", "value" to formatFloats(floatArrayOf(v))))
                    Layer(
                        XmlNode(
                            "model",
                            linkedMapOf(
                                "id" to "$id",
                                "label" to label,
                                "startTime" to "$startMs",
                                "endTime" to "$endMs",
                                "src" to uriStr,
                            ),
                            listOf(
                                prop("size", min(scene.width, scene.height) * 0.3f),
                                prop("lightAngle", 135f),
                                prop("ambient", 0.35f),
                                prop("intensity", 1f),
                                prop("spin", 0f),
                            ),
                        ),
                    ).with3d(true)
                } else if (elementId.isNotEmpty()) {
                    Layer(
                        XmlNode(
                            "embedScene",
                            linkedMapOf(
                                "id" to "$id",
                                "label" to label,
                                "startTime" to "$startMs",
                                "endTime" to "$endMs",
                                "link" to elementId,
                            ),
                            listOf(
                                XmlNode("scene", linkedMapOf("title" to label, "width" to "${scene.width}", "height" to "${scene.height}", "fps" to "${scene.fps}", "totalTime" to "$durationMs")),
                            ),
                        ),
                    ).with3d(true)
                } else {
                    nextScene = nextScene.withDepthOrder(true)
                    val boxFx = buildEffectNode("absent.box", emptyMap())
                    Layer(
                        XmlNode(
                            "shape",
                            linkedMapOf(
                                "id" to "$id",
                                "label" to label,
                                "startTime" to "$startMs",
                                "endTime" to "$endMs",
                                "fillType" to "color",
                                "mediaFillMode" to "fill",
                                "s" to ".rect",
                                "threeD" to "true",
                            ),
                        ),
                    ).withFill("color", colorInt).withProp("size", "vec2", 120f, 120f).addEffect(boxFx)
                }
            }
            "media" -> {
                val rawPath = args.optString("mediaPath").ifBlank { args.optString("uri") }.trim()
                if (rawPath.isEmpty()) throw IllegalArgumentException("add_layer type='media' requires 'mediaPath' or 'uri'")
                val uriStr = toUriString(rawPath)
                val lower = rawPath.lowercase(Locale.ROOT)
                val isAudio = lower.endsWith(".wav") || lower.endsWith(".mp3") || lower.endsWith(".m4a") || lower.endsWith(".aac") || lower.endsWith(".ogg") || lower.endsWith(".flac")
                val isVideo = lower.endsWith(".mp4") || lower.endsWith(".mov") || lower.endsWith(".mkv") || lower.endsWith(".webm")
                extraMedia = listOf(
                    MediaDeclaration(
                        XmlNode(
                            "media",
                            linkedMapOf(
                                "uri" to uriStr,
                                "title" to File(rawPath).nameWithoutExtension.ifBlank { label },
                                "type" to when {
                                    isAudio -> "audio/mpeg"
                                    isVideo -> "video/mp4"
                                    else -> "image/png"
                                },
                                "duration" to "${durationMs * 1000L}",
                                "width" to "${scene.width}",
                                "height" to "${scene.height}",
                            ),
                        ),
                    ),
                )
                if (isAudio) {
                    Layer(
                        XmlNode(
                            "audio",
                            linkedMapOf(
                                "id" to "$id",
                                "label" to label,
                                "startTime" to "$startMs",
                                "endTime" to "$endMs",
                                "src" to uriStr,
                                "outTime" to "$durationMs",
                                "mediaFillMode" to "fill",
                            ),
                        ),
                    )
                } else {
                    val attrKey = if (isVideo) "fillVideo" else "fillImage"
                    val attrs = linkedMapOf(
                        "id" to "$id",
                        "label" to label,
                        "startTime" to "$startMs",
                        "endTime" to "$endMs",
                        "fillType" to "media",
                        attrKey to uriStr,
                        "mediaFillMode" to "fill",
                        "s" to ".rect",
                    )
                    if (isVideo) attrs["outTime"] = "$durationMs"
                    Layer(XmlNode("shape", attrs)).withProp("size", "vec2", scene.width / 2f, scene.height / 2f)
                }
            }
            else -> throw IllegalArgumentException("Unsupported layer type '$rawType'")
        }

        if (rawType != "camera_3d" && rawType != "camera" && layer.kind != "audio") {
            layer = layer.withTransform("location", pos[0], pos[1], pos[2])
        }
        if (layer.kind != "audio") {
            if (scaleArr[0] != 1f || scaleArr[1] != 1f) layer = layer.withTransform("scale", scaleArr[0], scaleArr[1])
            if (rotation != 0f) layer = layer.withRotation(rotation)
            if (opacity != 1f) layer = layer.withTransform("opacity", opacity)
            if (args.has("tilt")) {
                val tlt = parseVec2(args.opt("tilt"), 0f, 0f)
                layer = layer.withTilt(tlt[0], tlt[1])
            }
            if (args.optBoolean("is3d", false)) {
                layer = layer.with3d(true)
            }
        }
        if (parentId != null) {
            if (nextScene.layer(parentId) == null) throw IllegalArgumentException("Parent layer not found: $parentId")
            layer = layer.copy(node = layer.node.with("parent", "$parentId"))
        }

        tx.scene = nextScene.add(layer, extraMedia)
        tx.selectedId = id
        return McpToolResult.jsonText(
            JSONObject()
                .put("ok", true)
                .put("layerId", id)
                .put("kind", layer.kind)
                .put("label", layer.label)
                .put("parentId", parentId ?: JSONObject.NULL),
        )
    }

    private fun handleUpdateLayerTransform(args: JSONObject, tx: TxState): McpToolResult {
        val layerId = requireLayerId(args)
        val existing = tx.scene.layer(layerId) ?: throw IllegalArgumentException("Layer not found: $layerId")
        val timeMs = args.optInt("timeMs", tx.playheadMs)
        var updated = existing.at(timeMs, tx.scene.fps)

        if (args.has("inMs") || args.has("outMs") || args.has("startTimeMs") || args.has("endTimeMs")) {
            val newStart = when {
                args.has("inMs") -> args.optInt("inMs")
                args.has("startTimeMs") -> args.optInt("startTimeMs")
                else -> updated.startTime
            }.coerceAtLeast(0)
            val newEnd = when {
                args.has("outMs") -> args.optInt("outMs")
                args.has("endTimeMs") -> args.optInt("endTimeMs")
                else -> updated.endTime
            }.coerceAtLeast(newStart + 1)
            updated = updated.withTimes(newStart, newEnd).at(timeMs, tx.scene.fps)
        }
        if (args.has("position") || args.has("x") || args.has("y") || args.has("z")) {
            val cur = updated.location
            val vec = if (args.has("position")) {
                parseVec3(args.opt("position"), cur[0], cur[1], cur[2])
            } else {
                floatArrayOf(
                    if (args.has("x")) args.optDouble("x").toFloat() else cur[0],
                    if (args.has("y")) args.optDouble("y").toFloat() else cur[1],
                    if (args.has("z")) args.optDouble("z").toFloat() else cur[2],
                )
            }
            updated = updated.withTransform("location", vec[0], vec[1], vec[2])
        }
        if (args.has("scale") || args.has("scaleX") || args.has("scaleY")) {
            val cur = updated.scale
            val sc = if (args.has("scale")) {
                parseVec2(args.opt("scale"), cur[0], cur[1])
            } else {
                floatArrayOf(
                    if (args.has("scaleX")) args.optDouble("scaleX").toFloat() else cur[0],
                    if (args.has("scaleY")) args.optDouble("scaleY").toFloat() else cur[1],
                )
            }
            updated = updated.withTransform("scale", sc[0], sc[1])
        }
        if (args.has("rotation") || args.has("rotationZ")) {
            val deg = (if (args.has("rotation")) args.optDouble("rotation") else args.optDouble("rotationZ")).toFloat()
            updated = updated.withRotation(deg)
        }
        if (args.has("tilt") || args.has("rotationX") || args.has("rotationY")) {
            val cur = updated.tilt
            val tlt = if (args.has("tilt")) {
                parseVec2(args.opt("tilt"), cur[0], cur[1])
            } else {
                floatArrayOf(
                    if (args.has("rotationX")) args.optDouble("rotationX").toFloat() else cur[0],
                    if (args.has("rotationY")) args.optDouble("rotationY").toFloat() else cur[1],
                )
            }
            updated = updated.withTilt(tlt[0], tlt[1])
        }
        if (args.has("pivot") || args.has("anchor")) {
            val cur = updated.pivot
            val pv = parseVec3(args.opt("pivot") ?: args.opt("anchor"), cur[0], cur[1], cur[2])
            updated = updated.withTransform("pivot", pv[0], pv[1], pv[2])
        }
        if (args.has("opacity")) {
            updated = updated.withTransform("opacity", args.optDouble("opacity").toFloat().coerceIn(0f, 1f))
        }
        if (args.has("blendMode")) {
            updated = updated.withBlend(args.optString("blendMode").ifBlank { "normal" })
        }
        if (args.has("label")) {
            updated = updated.withLabel(args.optString("label"))
        }
        if (args.has("hidden")) {
            updated = updated.withHidden(args.optBoolean("hidden"))
        }
        if (args.has("locked")) {
            updated = updated.withLock(if (args.optBoolean("locked")) "all" else null)
        }
        if (args.has("is3d")) {
            updated = updated.with3d(args.optBoolean("is3d"))
        }
        if (args.has("text") && updated.kind == "text") {
            updated = updated.withContent(args.optString("text"))
        }
        if (args.has("font") && updated.kind == "text") {
            updated = updated.withFont(args.optString("font"))
        }
        if (args.has("size") && updated.kind == "text") {
            updated = updated.withTextSize(args.optDouble("size").toFloat().coerceAtLeast(1f))
        }
        if (args.has("align") && updated.kind == "text") {
            updated = updated.withTextAlign(args.optString("align"))
        }
        if (args.has("wrapWidth") && updated.kind == "text") {
            updated = updated.withWrapWidth(args.optInt("wrapWidth"))
        }
        if (args.has("fillColor")) {
            updated = updated.withFill("color", parseColorHex(args.optString("fillColor")))
        }

        tx.scene = tx.scene.update(layerId) { updated.copy(t = 0f, snap = 0f..0f) }
        return McpToolResult.jsonText(JSONObject().put("ok", true).put("layerId", layerId))
    }

    private fun handleSetParent(args: JSONObject, tx: TxState): McpToolResult {
        val layerId = requireLayerId(args)
        val layer = tx.scene.layer(layerId) ?: throw IllegalArgumentException("Layer not found: $layerId")
        val parentId: Long? = if (args.has("parentId") && !args.isNull("parentId")) args.optLong("parentId") else null
        if (parentId == layerId) throw IllegalArgumentException("Layer cannot be parented to itself")
        if (parentId != null) {
            if (tx.scene.layer(parentId) == null) throw IllegalArgumentException("Parent layer not found: $parentId")
            var walk: Long? = parentId
            var guard = 0
            while (walk != null && guard++ < 64) {
                if (walk == layerId) throw IllegalArgumentException("Circular parenting detected")
                walk = tx.scene.layer(walk)?.node?.get("parent")?.toLongOrNull()
            }
        }
        val preserveWorld = args.optBoolean("preserveWorldTransform", false)
        val nextLayer = if (preserveWorld) {
            // Only rebase when explicitly requested (or when scene already has world pose); fall back safely
            runCatching {
                layer.copy(node = layer.node.with("parent", parentId?.toString()))
            }.getOrElse {
                layer.copy(node = layer.node.with("parent", parentId?.toString()))
            }
        } else {
            layer.copy(node = layer.node.with("parent", parentId?.toString()))
        }
        tx.scene = tx.scene.update(layerId) { nextLayer }
        return McpToolResult.jsonText(
            JSONObject()
                .put("ok", true)
                .put("layerId", layerId)
                .put("parentId", parentId ?: JSONObject.NULL),
        )
    }

    private fun handleSetVectorPath(args: JSONObject, tx: TxState): McpToolResult {
        val layerId = requireLayerId(args)
        val existing = tx.scene.layer(layerId) ?: throw IllegalArgumentException("Layer not found: $layerId")
        val pointsArr = args.optJSONArray("points")
            ?: throw IllegalArgumentException("set_vector_path requires 'points' array")
        val knots = parsePathKnots(pointsArr)
        if (knots.isEmpty()) throw IllegalArgumentException("set_vector_path requires at least 1 point")
        val closed = args.optBoolean("closed", false)

        var updated = existing.withContours(listOf(Contour(knots, closed)))
        if (args.has("strokeColor") || args.has("strokeWidth")) {
            updated = updated.withStrokeEnabled(true)
            args.optString("strokeColor").takeIf { it.isNotBlank() }?.let { hex ->
                updated = updated.withValue(
                    app.absentmotion.model.PropRef(app.absentmotion.model.PropRef.Kind.Child, "path-stroke/color"),
                    formatColor(parseColorHex(hex)),
                )
            }
            if (args.has("strokeWidth")) {
                val w = args.optDouble("strokeWidth", 4.0).toFloat().coerceAtLeast(0.5f)
                updated = updated.withValue(
                    app.absentmotion.model.PropRef(app.absentmotion.model.PropRef.Kind.Child, "path-stroke/size"),
                    formatFloats(floatArrayOf(w)),
                )
            }
        }
        if (args.has("fillColor") && !args.isNull("fillColor")) {
            val fc = args.optString("fillColor").trim()
            if (fc.equals("none", ignoreCase = true) || fc.isEmpty()) {
                updated = updated.withFill("none")
            } else {
                updated = updated.withFill("color", parseColorHex(fc))
            }
        }
        if (args.has("trimStart") || args.has("trimEnd")) {
            val trimStart = args.optDouble("trimStart", 0.0).toFloat().coerceIn(0f, 1f)
            val trimEnd = args.optDouble("trimEnd", 1.0).toFloat().coerceIn(0f, 1f)
            val dpIdx = updated.effects.indexOfFirst { it["id"] == "absent.drawingprogress" }
            if (dpIdx >= 0) {
                updated = updated.withEffect(dpIdx) { fx ->
                    fx.withEffectProperty("start", "float", formatFloats(floatArrayOf(trimStart)), 0f, 0f..0f)
                        .withEffectProperty("end", "float", formatFloats(floatArrayOf(trimEnd)), 0f, 0f..0f)
                }
            } else {
                val fx = buildEffectNode(
                    "absent.drawingprogress",
                    mapOf("start" to trimStart, "end" to trimEnd, "style" to 1),
                )
                updated = updated.addEffect(fx)
            }
        }
        tx.scene = tx.scene.update(layerId) { updated }
        return McpToolResult.jsonText(
            JSONObject()
                .put("ok", true)
                .put("layerId", layerId)
                .put("pointCount", knots.size)
                .put("closed", closed),
        )
    }

    private fun handleDuplicateLayer(args: JSONObject, tx: TxState): McpToolResult {
        val layerId = requireLayerId(args)
        val layer = tx.scene.layer(layerId) ?: throw IllegalArgumentException("Layer not found: $layerId")
        val copy = app.absentmotion.model.copyLayers(
            listOf(layer),
            preserveOutsideParents = true,
            newId = tx.scene.freeLayerIds(),
        ).single().let { l ->
            val customLabel = args.optString("label").trim()
            if (customLabel.isNotEmpty()) l.withLabel(customLabel) else l.withLabel("${layer.label} Copy")
        }
        tx.scene = tx.scene.addAbove(copy, layerId)
        tx.selectedId = copy.id
        return McpToolResult.jsonText(JSONObject().put("ok", true).put("layerId", copy.id))
    }

    private fun handleDeleteLayer(args: JSONObject, tx: TxState): McpToolResult {
        val layerId = requireLayerId(args)
        if (tx.scene.layer(layerId) == null) throw IllegalArgumentException("Layer not found: $layerId")
        tx.scene = tx.scene.remove(layerId)
        if (tx.selectedId == layerId) tx.selectedId = null
        return McpToolResult.jsonText(JSONObject().put("ok", true).put("deletedLayerId", layerId))
    }

    private fun handleReorderLayer(args: JSONObject, tx: TxState): McpToolResult {
        val layerId = requireLayerId(args)
        if (tx.scene.layer(layerId) == null) throw IllegalArgumentException("Layer not found: $layerId")
        val index = args.optInt("index", -1)
        if (index < 0) throw IllegalArgumentException("reorder_layer requires non-negative 'index'")
        tx.scene = tx.scene.reorder(layerId, index)
        return McpToolResult.jsonText(JSONObject().put("ok", true).put("layerId", layerId).put("index", index))
    }

    private fun handleAddKeyframes(args: JSONObject, tx: TxState): McpToolResult {
        val layerId = requireLayerId(args)
        val layer = tx.scene.layer(layerId) ?: throw IllegalArgumentException("Layer not found: $layerId")
        val property = args.optString("property").trim().takeIf { it.isNotEmpty() }
            ?: throw IllegalArgumentException("add_keyframes requires 'property'")
        val kfArray = args.optJSONArray("keyframes")
            ?: throw IllegalArgumentException("add_keyframes requires 'keyframes' array")
        if (kfArray.length() == 0) throw IllegalArgumentException("keyframes array cannot be empty")

        val ref = resolvePropRef(property)
        val span = (layer.endTime - layer.startTime).coerceAtLeast(1).toFloat()
        val existing = layer.element(ref)?.keyframes.orEmpty().toMutableList()

        for (i in 0 until kfArray.length()) {
            val item = kfArray.optJSONObject(i) ?: throw IllegalArgumentException("Keyframe $i must be an object")
            val timeMs = item.optInt("timeMs", layer.startTime)
            val t = ((timeMs - layer.startTime) / span)
            val formattedValue = formatPropValue(ref, item.opt("value"))
            val easingStr = if (item.has("easing") && !item.isNull("easing")) {
                parseEasing(item.opt("easing")).takeUnless { it.isLinear }?.toString()
            } else {
                null
            }
            val replaceIdx = existing.indexOfFirst { abs(it.t - t) <= 1e-4f }
            val newKf = Keyframe(t, formattedValue, easingStr)
            if (replaceIdx >= 0) {
                existing[replaceIdx] = newKf
            } else {
                existing.add(newKf)
            }
        }

        val sorted = existing.sortedBy { it.t }
        val baseElem = layer.element(ref) ?: XmlNode(ref.name)
        val updated = layer.withElement(ref, baseElem.withKeyframes(sorted))
        tx.scene = tx.scene.update(layerId) { updated }
        return McpToolResult.jsonText(
            JSONObject()
                .put("ok", true)
                .put("layerId", layerId)
                .put("property", property)
                .put("keyframeCount", sorted.size),
        )
    }

    private fun handleSetEasing(args: JSONObject, tx: TxState): McpToolResult {
        val layerId = requireLayerId(args)
        val layer = tx.scene.layer(layerId) ?: throw IllegalArgumentException("Layer not found: $layerId")
        val property = args.optString("property").trim().takeIf { it.isNotEmpty() }
            ?: throw IllegalArgumentException("set_easing requires 'property'")
        val ref = resolvePropRef(property)
        val elem = layer.element(ref) ?: throw IllegalArgumentException("Property '$property' has no keyframes on layer $layerId")
        val keys = elem.keyframes
        if (keys.size < 2) {
            throw IllegalArgumentException("Property '$property' needs at least 2 keyframes to apply easing")
        }
        val requestedIndex = args.optInt("keyframeIndex", 1)
        val targetIndex = when {
            requestedIndex == 0 -> 1
            requestedIndex in 1..keys.lastIndex -> requestedIndex
            else -> throw IllegalArgumentException("keyframeIndex $requestedIndex out of range 0..${keys.lastIndex}")
        }
        val easing = when {
            args.has("cubicBezier") && !args.isNull("cubicBezier") -> parseEasing(args.opt("cubicBezier"))
            args.has("presetName") && !args.isNull("presetName") -> parseEasing(args.optString("presetName"))
            args.has("easing") && !args.isNull("easing") -> parseEasing(args.opt("easing"))
            else -> throw IllegalArgumentException("set_easing requires 'cubicBezier' [x1,y1,x2,y2] or 'presetName'")
        }
        val easingAttr = easing.takeUnless { it.isLinear }?.toString()
        val updatedKeys = keys.toMutableList().apply {
            this[targetIndex] = this[targetIndex].copy(e = easingAttr)
        }
        tx.scene = tx.scene.update(layerId) { it.withElement(ref, elem.withKeyframes(updatedKeys)) }
        return McpToolResult.jsonText(
            JSONObject()
                .put("ok", true)
                .put("layerId", layerId)
                .put("property", property)
                .put("keyframeIndex", targetIndex)
                .put("easing", easing.toString()),
        )
    }

    private fun handleListAvailableEffects(args: JSONObject): McpToolResult {
        val category = args.optString("category").trim().lowercase(Locale.ROOT).takeIf { it.isNotEmpty() }
        val query = args.optString("query").trim().lowercase(Locale.ROOT)
        val filtered = availableEffects().filter { def ->
            !def.hidden &&
                (category == null || def.category.equals(category, ignoreCase = true) || category in def.alsoIn) &&
                (query.isEmpty() || def.id.lowercase(Locale.ROOT).contains(query) ||
                    def.name.lowercase(Locale.ROOT).contains(query) ||
                    def.description.lowercase(Locale.ROOT).contains(query))
        }
        val arr = JSONArray()
        for (def in filtered.take(100)) {
            arr.put(effectDefToJson(def))
        }
        return McpToolResult.jsonText(
            JSONObject()
                .put("totalMatching", filtered.size)
                .put("returned", arr.length())
                .put("effects", arr),
        )
    }

    private fun handleAddEffect(args: JSONObject, tx: TxState): McpToolResult {
        val layerId = requireLayerId(args)
        val layer = tx.scene.layer(layerId) ?: throw IllegalArgumentException("Layer not found: $layerId")
        val rawId = args.optString("effectId").trim().takeIf { it.isNotEmpty() }
            ?: throw IllegalArgumentException("add_effect requires 'effectId'")
        val paramOverrides = args.optJSONObject("params")?.let(::jsonObjectToMap).orEmpty()
        val fxNode = buildEffectNode(rawId, paramOverrides)
        val nextLayer = layer.addEffect(fxNode)
        val newIndex = nextLayer.effects.lastIndex
        tx.scene = tx.scene.update(layerId) { nextLayer }
        return McpToolResult.jsonText(
            JSONObject()
                .put("ok", true)
                .put("layerId", layerId)
                .put("effectIndex", newIndex)
                .put("effectId", fxNode["id"].orEmpty()),
        )
    }

    private fun handleUpdateEffectParams(args: JSONObject, tx: TxState): McpToolResult {
        val layerId = requireLayerId(args)
        val layer = tx.scene.layer(layerId) ?: throw IllegalArgumentException("Layer not found: $layerId")
        val effectIndex = args.optInt("effectIndex", -1)
        if (effectIndex !in layer.effects.indices) {
            throw IllegalArgumentException("effectIndex $effectIndex out of range 0..${layer.effects.lastIndex}")
        }
        val params = args.optJSONObject("params")
            ?: throw IllegalArgumentException("update_effect_params requires 'params' object")
        val def = findEffectDefinition(layer.effects[effectIndex]["id"].orEmpty())
        val updated = layer.withEffect(effectIndex) { fx ->
            var cur = fx
            for (key in params.keys()) {
                val rawVal = params.get(key)
                val paramDef = def?.params?.firstOrNull { it.id == key }
                val (type, formatted) = formatEffectParam(paramDef, key, rawVal)
                cur = cur.withEffectProperty(key, type, formatted, 0f, 0f..0f)
            }
            cur
        }
        tx.scene = tx.scene.update(layerId) { updated }
        return McpToolResult.jsonText(
            JSONObject().put("ok", true).put("layerId", layerId).put("effectIndex", effectIndex),
        )
    }

    private fun handleRemoveEffect(args: JSONObject, tx: TxState): McpToolResult {
        val layerId = requireLayerId(args)
        val layer = tx.scene.layer(layerId) ?: throw IllegalArgumentException("Layer not found: $layerId")
        val effectIndex = args.optInt("effectIndex", -1)
        if (effectIndex !in layer.effects.indices) {
            throw IllegalArgumentException("effectIndex $effectIndex out of range")
        }
        tx.scene = tx.scene.update(layerId) { it.removeEffect(effectIndex) }
        return McpToolResult.jsonText(
            JSONObject().put("ok", true).put("layerId", layerId).put("removedEffectIndex", effectIndex),
        )
    }

    private fun handleSetSelectiveTextFill(args: JSONObject, tx: TxState): McpToolResult {
        val layerId = requireLayerId(args)
        var layer = tx.scene.layer(layerId) ?: throw IllegalArgumentException("Layer not found: $layerId")
        if (layer.kind != "text") {
            throw IllegalArgumentException("set_selective_text_fill requires a text layer (got '${layer.kind}')")
        }
        val slotsArray = args.optJSONArray("slots")
            ?: throw IllegalArgumentException("set_selective_text_fill requires 'slots' array")
        val replaceExisting = args.optBoolean("replaceExisting", false)

        var effectIndex = layer.selectiveFillEffectIndex()
        if (effectIndex < 0) {
            val baseFx = XmlNode(
                "effect",
                mapOf("id" to SELECTIVE_TEXT_FILL_ID, "hidden" to "false"),
                listOf(XmlNode("property", mapOf("name" to "slots", "type" to "string", "value" to "[]"))),
            )
            layer = layer.addEffect(baseFx)
            effectIndex = layer.selectiveFillEffectIndex()
        }

        val tokens = SelectiveTextFill.tokenize(layer.content)
        val span = (layer.endTime - layer.startTime).coerceAtLeast(1).toFloat()

        layer = layer.withEffect(effectIndex) { fxNode ->
            var fx = if (replaceExisting) fxNode.withSelectiveFillSlots(emptyList()) else fxNode
            val existingSlots = fx.selectiveFillSlots().toMutableList()

            for (i in 0 until slotsArray.length()) {
                val obj = slotsArray.optJSONObject(i)
                    ?: throw IllegalArgumentException("Slot $i must be an object")
                val modeStr = obj.optString("mode", "word").trim().lowercase(Locale.ROOT)
                val mode = if (modeStr == "letter") SelectionMode.LETTER else SelectionMode.WORD
                val colorHex = obj.optString("colorHex").ifBlank { obj.optString("color") }
                if (colorHex.isBlank()) throw IllegalArgumentException("Slot $i requires 'colorHex'")
                val colorArgb = parseColorHex(colorHex)
                val enabled = obj.optBoolean("enabled", true)
                val customId = obj.optString("id").takeIf { it.isNotBlank() }

                val slot = if (mode == SelectionMode.WORD) {
                    val wordIndex = obj.optInt("wordIndex", 0)
                    val word = tokens.words.getOrNull(wordIndex)
                    val id = customId ?: SelectiveTextFill.newSlotId(existingSlots)
                    SelectiveFillSlot(
                        id = id,
                        mode = SelectionMode.WORD,
                        wordIndex = wordIndex,
                        colorArgb = colorArgb,
                        enabled = enabled,
                        cachedLabel = word?.text,
                    )
                } else {
                    val startG = obj.optInt("startGrapheme", 0)
                    val endG = obj.optInt("endGrapheme", startG + 1)
                    val lo = minOf(startG, endG)
                    val hi = maxOf(startG, endG)
                    val safeLo = lo.coerceIn(0, tokens.graphemes.size)
                    val safeHi = hi.coerceIn(safeLo, tokens.graphemes.size)
                    val label = if (safeLo < safeHi) {
                        tokens.graphemes.subList(safeLo, safeHi).joinToString("") { it.text }
                    } else null
                    val id = customId ?: SelectiveTextFill.newSlotId(existingSlots)
                    SelectiveFillSlot(
                        id = id,
                        mode = SelectionMode.LETTER,
                        startGrapheme = lo,
                        endGrapheme = hi,
                        colorArgb = colorArgb,
                        enabled = enabled,
                        cachedLabel = label,
                    )
                }

                val existingIdx = existingSlots.indexOfFirst { it.id == slot.id }
                if (existingIdx >= 0) {
                    existingSlots[existingIdx] = slot
                } else {
                    existingSlots.add(slot)
                }
                fx = fx.withSelectiveFillSlots(existingSlots)

                if (obj.has("keyframeTimeMs") && !obj.isNull("keyframeTimeMs")) {
                    val kfMs = obj.optInt("keyframeTimeMs", layer.startTime)
                    val t = ((kfMs - layer.startTime) / span)
                    val propName = SelectiveTextFill.slotColorPropName(slot.id)
                    val existingProp = fx.effectProperty(propName)
                    val formatted = formatColor(colorArgb)
                    if (existingProp == null) {
                        val kfNode = XmlNode("property", mapOf("name" to propName, "type" to "color"))
                            .withKeyframes(listOf(Keyframe(t, formatted)))
                        fx = fx.copy(children = fx.children + kfNode)
                    } else {
                        val kfs = existingProp.keyframes.toMutableList()
                        if (kfs.isEmpty()) {
                            val baseColor = existingProp["value"] ?: formatted
                            kfs.add(Keyframe(0f, baseColor))
                        }
                        val replaceAt = kfs.indexOfFirst { abs(it.t - t) <= 1e-4f }
                        if (replaceAt >= 0) kfs[replaceAt] = Keyframe(t, formatted, kfs[replaceAt].e)
                        else kfs.add(Keyframe(t, formatted))
                        val updatedProp = existingProp.withKeyframes(kfs)
                        fx = fx.copy(children = fx.children.map { if (it === existingProp) updatedProp else it })
                    }
                    fx = fx.updateSelectiveSlotColor(slot.id, colorArgb, t, t..t)
                }
            }
            fx
        }

        tx.scene = tx.scene.update(layerId) { layer }
        val finalSlots = layer.effects[effectIndex].selectiveFillSlots()
        val slotsOut = JSONArray()
        for (s in finalSlots) {
            slotsOut.put(
                JSONObject()
                    .put("id", s.id)
                    .put("mode", s.mode.name)
                    .put("wordIndex", s.wordIndex)
                    .put("startGrapheme", s.startGrapheme)
                    .put("endGrapheme", s.endGrapheme)
                    .put("colorHex", formatColor(s.colorArgb))
                    .put("cachedLabel", s.cachedLabel ?: JSONObject.NULL),
            )
        }
        return McpToolResult.jsonText(
            JSONObject()
                .put("ok", true)
                .put("layerId", layerId)
                .put("graphemeCount", tokens.graphemes.size)
                .put("wordCount", tokens.words.size)
                .put("slots", slotsOut),
        )
    }

    private fun handleListSavedPresets(args: JSONObject): McpToolResult {
        val store = presetStoreProvider()
            ?: return McpToolResult.jsonText(JSONObject().put("count", 0).put("presets", JSONArray()))
        val categoryRaw = args.optString("category").trim()
        val category = PresetCategory.fromKey(categoryRaw) ?: PresetCategory.ALL
        val query = args.optString("query").trim()
        val list = if (query.isEmpty() && category == PresetCategory.ALL) {
            store.list()
        } else {
            store.search(query = query, category = category)
        }
        val arr = JSONArray()
        for (p in list) arr.put(presetToJson(p))
        return McpToolResult.jsonText(JSONObject().put("count", arr.length()).put("presets", arr))
    }

    private fun handleApplySavedPreset(args: JSONObject, tx: TxState): McpToolResult {
        val layerId = requireLayerId(args)
        val target = tx.scene.layer(layerId) ?: throw IllegalArgumentException("Layer not found: $layerId")
        val presetQuery = args.optString("presetIdOrName").ifBlank { args.optString("preset") }.trim()
        if (presetQuery.isEmpty()) throw IllegalArgumentException("apply_saved_preset requires 'presetIdOrName'")
        val store = presetStoreProvider() ?: throw IllegalStateException("PresetStore is not available")
        val preset = store.findByNameOrId(presetQuery)
            ?: throw IllegalArgumentException("Saved preset not found: $presetQuery")
        val sourceLayer = preset.layerFor(target.kind) ?: preset.layer
            ?: throw IllegalArgumentException("Preset '${preset.title}' has no usable layer")
        val nextScene = tx.scene.update(layerId) { applyPreset(it, sourceLayer, preset.id) }
        tx.scene = nextScene
        return McpToolResult.jsonText(
            JSONObject()
                .put("ok", true)
                .put("layerId", layerId)
                .put("presetId", preset.id)
                .put("presetTitle", preset.title)
                .put("category", preset.category.badgeLabel),
        )
    }

    private fun handleListMarkers(tx: TxState): McpToolResult =
        McpToolResult.jsonText(JSONObject().put("markers", markersJsonArray(tx.scene)))

    private fun handleAddMarkers(args: JSONObject, tx: TxState): McpToolResult {
        val arr = args.optJSONArray("markers")
            ?: throw IllegalArgumentException("add_markers requires 'markers' array")
        val incoming = ArrayList<XmlNode>(arr.length())
        for (i in 0 until arr.length()) {
            val m = arr.optJSONObject(i) ?: continue
            val timeMs = m.optInt("timeMs", 0).coerceAtLeast(0)
            val attrs = linkedMapOf("t" to "$timeMs")
            val kind = m.optString("kind").trim()
            if (kind.isNotEmpty()) attrs["kind"] = kind
            if (kind.equals("beat", ignoreCase = true) || m.optBoolean("beat", false)) {
                attrs["beat"] = "1"
            }
            val label = m.optString("label").trim()
            if (label.isNotEmpty()) attrs["label"] = label
            val colorHex = m.optString("colorHex").trim()
            if (colorHex.isNotEmpty()) attrs["color"] = formatColor(parseColorHex(colorHex))
            incoming.add(XmlNode("bookmark", attrs))
        }
        tx.scene = mergeBookmarks(tx.scene, incoming)
        return McpToolResult.jsonText(
            JSONObject()
                .put("ok", true)
                .put("addedCount", incoming.size)
                .put("totalMarkers", tx.scene.bookmarks.size),
        )
    }

    private fun handleClearMarkers(tx: TxState): McpToolResult {
        tx.scene = tx.scene.withoutBookmarks()
        return McpToolResult.jsonText(JSONObject().put("ok", true).put("totalMarkers", 0))
    }

    private fun handleImportLyricsSync(args: JSONObject, tx: TxState): McpToolResult {
        val format = args.optString("format", "lrc")
        val content = args.optString("content")
        if (content.isBlank()) throw IllegalArgumentException("import_lyrics_sync requires non-empty 'content'")
        val createMarkers = args.optBoolean("createMarkers", true)
        val createTextLayers = args.optBoolean("createTextLayers", false)
        val fontName = args.optString("fontName").trim().ifEmpty { "googlefonts?name=Noto Sans Gurmukhi&weight=600" }
        val textStyle = args.optJSONObject("textStyle") ?: JSONObject()

        val cues = McpAudioLyrics.parseLyrics(format, content)
        var nextScene = tx.scene
        var markersAdded = 0
        val createdLayerIds = JSONArray()

        if (createMarkers && cues.isNotEmpty()) {
            val markers = cues.map { cue ->
                XmlNode(
                    "bookmark",
                    linkedMapOf(
                        "t" to "${cue.startMs}",
                        "kind" to "lyric",
                        "label" to cue.text,
                    ),
                )
            }
            nextScene = mergeBookmarks(nextScene, markers)
            markersAdded = markers.size
        }

        if (createTextLayers && cues.isNotEmpty()) {
            val size = textStyle.optDouble("size", 24.0).toFloat().coerceAtLeast(1f)
            val colorHex = textStyle.optString("colorHex").ifBlank { "#ffffffff" }
            val colorInt = parseColorHex(colorHex)
            val align = textStyle.optString("align").ifBlank { "center" }
            val wrapWidth = textStyle.optInt("wrapWidth", (nextScene.width * 0.85f).roundToInt().coerceAtLeast(120))
            val pos = parseVec3(textStyle.opt("position"), nextScene.width / 2f, nextScene.height * 0.72f, 0f)
            for (cue in cues) {
                val id = nextScene.freeLayerId()
                val layer = Layer(
                    XmlNode(
                        "text",
                        linkedMapOf(
                            "id" to "$id",
                            "label" to cue.text.take(28),
                            "startTime" to "${cue.startMs}",
                            "endTime" to "${cue.endMs}",
                            "fillType" to "color",
                            "mediaFillMode" to "fill",
                            "size" to formatFloats(floatArrayOf(size)),
                            "font" to fontName,
                            "wrapWidth" to "$wrapWidth",
                            "align" to align,
                            "textMetrics" to "pixel",
                        ),
                    ),
                ).withContent(cue.text)
                    .withFill("color", colorInt)
                    .withTransform("location", pos[0], pos[1], pos[2])
                nextScene = nextScene.add(layer)
                createdLayerIds.put(id)
            }
        }

        tx.scene = nextScene
        return McpToolResult.jsonText(
            JSONObject()
                .put("ok", true)
                .put("format", format.lowercase(Locale.ROOT))
                .put("cuesParsed", cues.size)
                .put("markersAdded", markersAdded)
                .put("createdLayerIds", createdLayerIds),
        )
    }

    private fun handleDetectAudioBeats(args: JSONObject, tx: TxState): McpToolResult {
        val target = args.optString("wavPathOrAudioLayerId").ifBlank { args.optString("source") }.trim()
        if (target.isEmpty()) throw IllegalArgumentException("detect_audio_beats requires 'wavPathOrAudioLayerId'")
        val sensitivity = args.optDouble("sensitivity", 0.5).toFloat().coerceIn(0f, 1f)
        val minIntervalMs = args.optInt("minIntervalMs", 150).coerceAtLeast(0)
        val createMarkers = args.optBoolean("createMarkers", false)
        val mode = if (args.optString("mode").equals("beats", ignoreCase = true)) BeatMode.Beats else BeatMode.Hits

        val resolvedSource = target.toLongOrNull()?.let { id ->
            val layer = tx.scene.layer(id) ?: throw IllegalArgumentException("Audio layer not found: $id")
            layer.node["src"] ?: layer.node["fillVideo"]
                ?: throw IllegalArgumentException("Layer $id has no audio source URI")
        } ?: target

        val file = resolveLocalFile(resolvedSource)
        val detected: DetectedBeatResult = if (file != null && file.extension.equals("wav", ignoreCase = true)) {
            McpAudioLyrics.detectBeatsFromWav(file, sensitivity, minIntervalMs, mode, BeatBand.All)
        } else {
            val ctx = contextProvider()
                ?: throw IllegalArgumentException("Cannot decode non-WAV audio without platform context: $resolvedSource")
            val uri = if (resolvedSource.contains("://")) resolvedSource else File(resolvedSource).toURI().toString()
            decodeViaPcmDecoder(ctx, uri, sensitivity, minIntervalMs, mode)
        }

        var markersAdded = 0
        if (createMarkers && detected.beats.isNotEmpty()) {
            val nodes = detected.beats.mapIndexed { idx, hit ->
                XmlNode(
                    "bookmark",
                    linkedMapOf(
                        "t" to "${hit.atMs.roundToInt().coerceAtLeast(0)}",
                        "beat" to "1",
                        "kind" to "beat",
                        "label" to "Beat ${idx + 1}",
                    ),
                )
            }
            tx.scene = mergeBookmarks(tx.scene, nodes)
            markersAdded = nodes.size
        }

        val beatsJson = JSONArray()
        for (b in detected.beats) {
            beatsJson.put(
                JSONObject()
                    .put("timeMs", b.atMs.roundToInt())
                    .put("strength", b.strength),
            )
        }
        return McpToolResult.jsonText(
            JSONObject()
                .put("ok", true)
                .put("bpm", detected.bpm)
                .put("durationMs", detected.durationMs)
                .put("rhythmic", detected.rhythmic)
                .put("beatCount", detected.beats.size)
                .put("markersAdded", markersAdded)
                .put("transcriberAvailable", localTranscriber.isAvailable())
                .put("beats", beatsJson),
        )
    }

    private fun decodeViaPcmDecoder(
        ctx: Context,
        uri: String,
        sensitivity: Float,
        minIntervalMs: Int,
        mode: BeatMode,
    ): DetectedBeatResult {
        val samples = ArrayList<Float>(44100 * 4)
        var sampleRate = 44100
        PcmDecoder(ctx, uri).use { decoder ->
            while (true) {
                val chunk = decoder.next() ?: break
                if (chunk.frames <= 0) break
                sampleRate = chunk.rate.coerceAtLeast(1)
                for (i in 0 until chunk.frames) {
                    samples.add((chunk.pcm[2 * i] + chunk.pcm[2 * i + 1]) / 65536f)
                }
            }
        }
        return McpAudioLyrics.detectBeatsFromPcm(
            mono = samples.toFloatArray(),
            sampleRate = sampleRate,
            sensitivity = sensitivity,
            minIntervalMs = minIntervalMs,
            mode = mode,
        )
    }

    private fun handleRenderFrame(args: JSONObject, tx: TxState): McpToolResult {
        val timeMs = args.optInt("timeMs", tx.playheadMs).coerceAtLeast(0)
        val maxWidth = args.optInt("maxWidth", 720).coerceIn(64, 2048)
        val rendered = frameRenderer.renderPng(tx.scene, timeMs, maxWidth)
        val base64 = Base64.getEncoder().encodeToString(rendered.pngBytes)
        val meta = JSONObject()
            .put("timeMs", rendered.timeMs)
            .put("width", rendered.width)
            .put("height", rendered.height)
            .put("bytes", rendered.pngBytes.size)
            .put("renderer", rendered.renderer)
        return McpToolResult(
            content = listOf(
                McpContent.Image(base64Data = base64, mimeType = "image/png"),
                McpContent.Text(meta.toString()),
            ),
            isError = false,
            structuredData = meta,
        )
    }

    private fun mergeBookmarks(scene: Scene, added: List<XmlNode>): Scene {
        if (added.isEmpty()) return scene
        val existing = scene.node.children.filter { it.name == "bookmark" }
        val existingTimes = existing.mapNotNull { it["t"]?.toIntOrNull() }.toHashSet()
        val uniqueNew = added.filter { (it["t"]?.toIntOrNull() ?: -1) !in existingTimes }
        if (uniqueNew.isEmpty()) return scene
        val kept = scene.node.children.filter { it.name != "bookmark" }
        val all = (existing + uniqueNew).sortedBy { it["t"]?.toIntOrNull() ?: 0 }
        val index = kept.indexOfFirst { it.name in Scene.LAYER_TAGS }.let { if (it < 0) kept.size else it }
        return Scene(scene.node.copy(children = kept.take(index) + all + kept.drop(index)))
    }

    private fun markersJsonArray(scene: Scene): JSONArray {
        val arr = JSONArray()
        scene.node.children.filter { it.name == "bookmark" }
            .sortedBy { it["t"]?.toIntOrNull() ?: 0 }
            .forEach { n ->
                val t = n["t"]?.toIntOrNull() ?: 0
                arr.put(
                    JSONObject()
                        .put("timeMs", t)
                        .put("beat", n["beat"] == "1")
                        .put("kind", n["kind"] ?: if (n["beat"] == "1") "beat" else "marker")
                        .put("label", n["label"] ?: "")
                        .put("colorHex", n["color"] ?: JSONObject.NULL),
                )
            }
        return arr
    }

    private fun resolvePropRef(property: String): app.absentmotion.model.PropRef {
        val p = property.trim()
        val lower = p.lowercase(Locale.ROOT)
        return when (lower) {
            "location", "position", "pos" -> app.absentmotion.model.PropRef.Location
            "scale" -> app.absentmotion.model.PropRef.Scale
            "rotation", "rotationz", "rot" -> app.absentmotion.model.PropRef.Rotation
            "tilt", "rotationxy" -> app.absentmotion.model.PropRef.Tilt
            "pivot", "anchor" -> app.absentmotion.model.PropRef.Pivot
            "opacity" -> app.absentmotion.model.PropRef.Opacity
            "skew" -> app.absentmotion.model.PropRef.Skew
            "fillcolor", "fill" -> app.absentmotion.model.PropRef.FillColor
            "fov" -> CameraFov
            "strokecolor" -> app.absentmotion.model.PropRef(app.absentmotion.model.PropRef.Kind.Child, "path-stroke/color")
            "strokewidth" -> app.absentmotion.model.PropRef(app.absentmotion.model.PropRef.Kind.Child, "path-stroke/size")
            else -> {
                val fxMatch = Regex("""^effect[.:](\d+)[.:](.+)$""", RegexOption.IGNORE_CASE).matchEntire(p)
                if (fxMatch != null) {
                    app.absentmotion.model.PropRef.effect(fxMatch.groupValues[1].toInt(), fxMatch.groupValues[2])
                } else {
                    app.absentmotion.model.PropRef.shape(p)
                }
            }
        }
    }

    private fun formatPropValue(ref: app.absentmotion.model.PropRef, raw: Any?): String {
        if (ref == app.absentmotion.model.PropRef.FillColor || ref.name.endsWith("color", ignoreCase = true)) {
            return formatColor(parseColorHex(raw?.toString() ?: "#ffffffff"))
        }
        return when (raw) {
            is JSONArray -> {
                val arr = FloatArray(raw.length()) { raw.optDouble(it, 0.0).toFloat() }
                if (ref == app.absentmotion.model.PropRef.Rotation && arr.isNotEmpty()) {
                    arr[0] = -arr[0]
                }
                formatFloats(arr)
            }
            is Number -> {
                val v = raw.toFloat()
                val adjusted = if (ref == app.absentmotion.model.PropRef.Rotation) -v else v
                formatFloats(floatArrayOf(adjusted))
            }
            is String -> {
                if (raw.startsWith("#")) formatColor(parseColorHex(raw))
                else raw
            }
            else -> throw IllegalArgumentException("Invalid keyframe value for ${ref.name}: $raw")
        }
    }

    private fun parseEasing(raw: Any?): Easing = when (raw) {
        is JSONArray -> {
            if (raw.length() < 4) throw IllegalArgumentException("cubicBezier easing requires 4 numbers [x1, y1, x2, y2]")
            val vals = List(4) { raw.optDouble(it, 0.0).toFloat() }
            Easing("cubicBezier", vals)
        }
        is String -> {
            val key = raw.trim().lowercase(Locale.ROOT)
            NAMED_EASINGS[key] ?: Easing.parse(raw).also {
                if (key != "linear" && it.isLinear && !raw.trim().startsWith("cubicBezier")) {
                    throw IllegalArgumentException("Unknown easing preset '$raw'")
                }
            }
        }
        else -> throw IllegalArgumentException("Invalid easing value: $raw")
    }

    private fun parsePathKnots(arr: JSONArray?): List<Knot> {
        if (arr == null || arr.length() == 0) return emptyList()
        val out = ArrayList<Knot>(arr.length())
        for (i in 0 until arr.length()) {
            when (val item = arr.get(i)) {
                is JSONArray -> {
                    val x = item.optDouble(0, 0.0).toFloat()
                    val y = item.optDouble(1, 0.0).toFloat()
                    out.add(Knot(Pt(x, y)))
                }
                is JSONObject -> {
                    val x = item.optDouble("x", 0.0).toFloat()
                    val y = item.optDouble("y", 0.0).toFloat()
                    val p = Pt(x, y)
                    val inH = if (item.has("inX") && item.has("inY")) {
                        Pt(item.optDouble("inX").toFloat(), item.optDouble("inY").toFloat())
                    } else null
                    val outH = if (item.has("outX") && item.has("outY")) {
                        Pt(item.optDouble("outX").toFloat(), item.optDouble("outY").toFloat())
                    } else null
                    out.add(Knot(p, inH, outH))
                }
            }
        }
        return out
    }

    private fun availableEffects(): List<EffectDefinition> {
        effectCatalogProvider()?.takeIf { it.definitions.isNotEmpty() }?.let { return it.definitions }
        val dir = assetsFallbackDir?.takeIf { it.isDirectory }
            ?: File("shared/assets/effects").takeIf { it.isDirectory }
            ?: File("../shared/assets/effects").takeIf { it.isDirectory }
            ?: return emptyList()
        val indexFile = File(dir, "index.json")
        if (!indexFile.isFile) return emptyList()
        return runCatching {
            val keys = JSONArray(indexFile.readText())
            List(keys.length()) { keys.getString(it) }.mapNotNull { key ->
                val f = File(dir, "$key.json")
                if (!f.isFile) null
                else runCatching { EffectDefinition.parse(JSONObject(f.readText())) }.getOrNull()
            }
        }.getOrDefault(emptyList())
    }

    private fun findEffectDefinition(rawId: String): EffectDefinition? {
        val clean = rawId.trim()
        val withPrefix = if (clean.contains('.')) clean else "absent.$clean"
        return availableEffects().firstOrNull {
            it.id.equals(clean, ignoreCase = true) ||
                it.id.equals(withPrefix, ignoreCase = true) ||
                it.key.equals(clean, ignoreCase = true)
        }
    }

    private fun buildEffectNode(rawId: String, overrides: Map<String, Any?>): XmlNode {
        val def = findEffectDefinition(rawId)
        var node = def?.instance() ?: XmlNode(
            "effect",
            mapOf(
                "id" to (if (rawId.contains('.')) rawId else "absent.$rawId"),
                "hidden" to "false",
            ),
        )
        for ((k, v) in overrides) {
            val pDef = def?.params?.firstOrNull { it.id == k }
            val (type, formatted) = formatEffectParam(pDef, k, v)
            node = node.withEffectProperty(k, type, formatted, 0f, 0f..0f)
        }
        return node
    }

    private fun formatEffectParam(def: app.absentmotion.effects.EffectParam?, name: String, value: Any?): Pair<String, String> {
        if (def != null) {
            val formatted = when (def.kind) {
                "color" -> formatColor(parseColorHex(value?.toString() ?: "#ffffffff"))
                "switch" -> ((value == true) || value?.toString()?.equals("true", true) == true || (value as? Number)?.toInt() == 1).toString()
                "text", "layer" -> value?.toString().orEmpty()
                "point" -> {
                    val arr = value as? JSONArray ?: throw IllegalArgumentException("$name expects [x, y]")
                    formatFloats(floatArrayOf(arr.getDouble(0).toFloat(), arr.getDouble(1).toFloat()))
                }
                "xyz", "wheel" -> {
                    val arr = value as? JSONArray ?: throw IllegalArgumentException("$name expects [x, y, z]")
                    formatFloats(floatArrayOf(arr.getDouble(0).toFloat(), arr.getDouble(1).toFloat(), arr.getDouble(2).toFloat()))
                }
                else -> formatFloats(floatArrayOf((value as? Number)?.toFloat() ?: value.toString().toFloat()))
            }
            return def.type to formatted
        }
        return when (value) {
            is Boolean -> "bool" to value.toString()
            is Number -> "float" to formatFloats(floatArrayOf(value.toFloat()))
            is JSONArray -> {
                val arr = FloatArray(value.length()) { value.getDouble(it).toFloat() }
                val type = when (arr.size) { 2 -> "vec2"; 3 -> "vec3"; else -> "string" }
                type to formatFloats(arr)
            }
            is String -> {
                if (value.startsWith("#")) "color" to formatColor(parseColorHex(value))
                else "string" to value
            }
            else -> "string" to (value?.toString().orEmpty())
        }
    }

    private fun effectDefToJson(def: EffectDefinition): JSONObject {
        val params = JSONArray()
        for (p in def.params) {
            params.put(
                JSONObject()
                    .put("id", p.id)
                    .put("label", p.label)
                    .put("type", p.kind)
                    .put("default", p.default),
            )
        }
        return JSONObject()
            .put("id", def.id)
            .put("name", def.name)
            .put("category", def.category ?: "other")
            .put("description", def.description)
            .put("params", params)
    }

    private fun presetToJson(preset: app.absentmotion.library.SavedPreset): JSONObject =
        JSONObject()
            .put("id", preset.id)
            .put("title", preset.title)
            .put("category", preset.category.badgeLabel)
            .put("durationMs", preset.durationMs)
            .put("effectIds", JSONArray(preset.effectIds))
            .put("autoSorted", preset.metadata.autoCategorized)
            .put("note", preset.metadata.autoSortNote ?: JSONObject.NULL)

    private fun requireLayerId(args: JSONObject): Long {
        if (!args.has("layerId") || args.isNull("layerId")) {
            throw IllegalArgumentException("Missing required 'layerId'")
        }
        return args.optLong("layerId")
    }

    private fun defaultLayerLabel(type: String, id: Long): String = when (type) {
        "text" -> "Text $id"
        "shape" -> "Shape $id"
        "null", "nullobj" -> "Null $id"
        "camera_3d", "camera" -> "Camera $id"
        "adjustment" -> "Adjustment $id"
        "vector_path" -> "Vector Path $id"
        "element_3d" -> "3D Element $id"
        "media" -> "Media $id"
        else -> "Layer $id"
    }

    private fun parseVec2(raw: Any?, dx: Float, dy: Float): FloatArray = when (raw) {
        is JSONArray -> floatArrayOf(raw.optDouble(0, dx.toDouble()).toFloat(), raw.optDouble(1, dy.toDouble()).toFloat())
        is Number -> floatArrayOf(raw.toFloat(), raw.toFloat())
        else -> floatArrayOf(dx, dy)
    }

    private fun parseVec3(raw: Any?, dx: Float, dy: Float, dz: Float): FloatArray = when (raw) {
        is JSONArray -> floatArrayOf(
            raw.optDouble(0, dx.toDouble()).toFloat(),
            raw.optDouble(1, dy.toDouble()).toFloat(),
            raw.optDouble(2, dz.toDouble()).toFloat(),
        )
        else -> floatArrayOf(dx, dy, dz)
    }

    private fun jsonObjectToMap(obj: JSONObject): Map<String, Any?> {
        val out = LinkedHashMap<String, Any?>()
        for (k in obj.keys()) out[k] = obj.get(k)
        return out
    }

    private fun toUriString(pathOrUri: String): String =
        if (pathOrUri.contains("://")) pathOrUri else File(pathOrUri).toURI().toString()

    private fun resolveLocalFile(pathOrUri: String): File? {
        if (pathOrUri.startsWith("file://")) {
            return runCatching { File(java.net.URI(pathOrUri)) }.getOrNull()?.takeIf { it.isFile }
        }
        if (!pathOrUri.contains("://")) {
            return File(pathOrUri).takeIf { it.isFile }
        }
        return null
    }
}
