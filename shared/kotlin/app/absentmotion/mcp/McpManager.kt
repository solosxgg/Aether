package app.absentmotion.mcp

import app.absentmotion.editor.EditorState
import app.absentmotion.effects.EffectCatalog
import app.absentmotion.engine.EngineThread
import app.absentmotion.library.PresetStore
import app.absentmotion.library.ProjectStore
import app.absentmotion.model.Scene
import app.absentmotion.platform.Context
import app.absentmotion.platform.localLanIpv4Address
import app.absentmotion.ui.home.McpActivityEntry
import app.absentmotion.ui.home.McpClientInfo
import app.absentmotion.ui.home.McpConnectionPhase
import app.absentmotion.ui.home.McpStatusProvider
import app.absentmotion.ui.home.McpStatusState
import kotlinx.coroutines.CoroutineDispatcher
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.runBlocking
import org.json.JSONObject
import java.io.File
import java.util.concurrent.atomic.AtomicLong
import kotlin.math.roundToInt

class EngineFrameRenderer(
    private val engineProvider: () -> EngineThread?,
    private val cacheDirProvider: () -> File?,
    private val fallback: McpFrameRenderer = SoftwareFrameRenderer(),
) : McpFrameRenderer {
    override fun renderPng(scene: Scene, timeMs: Int, maxWidth: Int): RenderedFrame {
        val engine = engineProvider()
        val cacheDir = cacheDirProvider()
        if (engine != null && cacheDir != null) {
            val srcW = scene.width.coerceAtLeast(1)
            val srcH = scene.height.coerceAtLeast(1)
            val clampedMax = maxWidth.coerceIn(64, 2048)
            val scale = if (srcW > clampedMax) clampedMax.toFloat() / srcW.toFloat() else 1f
            val outW = (srcW * scale).roundToInt().coerceIn(2, 2048)
            val outH = (srcH * scale).roundToInt().coerceIn(2, 2048)
            val outFile = File(cacheDir, "mcp-frame-${System.nanoTime()}.png")
            try {
                cacheDir.mkdirs()
                val ok = runCatching {
                    runBlocking { engine.stillPng(scene, timeMs, outW, outH, outFile) }
                }.getOrDefault(false)
                if (ok && outFile.isFile && outFile.length() > 8L) {
                    val bytes = outFile.readBytes()
                    return RenderedFrame(bytes, outW, outH, timeMs, "engine")
                }
            } finally {
                runCatching { outFile.delete() }
            }
        }
        return fallback.renderPng(scene, timeMs, maxWidth)
    }
}

class McpManager(
    private val context: Context,
    private val storeProvider: () -> ProjectStore,
    private val presetStoreProvider: () -> PresetStore,
    private val engineProvider: () -> EngineThread?,
    private val editorProvider: () -> EditorState?,
    private val openProjectInUi: ((String) -> Unit)? = null,
    private val onProjectsChanged: () -> Unit = {},
    private val mainDispatcher: CoroutineDispatcher = Dispatchers.Main,
) : McpStatusProvider {
    companion object {
        private const val MAX_ACTIVITY_ENTRIES = 20
    }

    private val activityIdGen = AtomicLong(0L)
    private val logLock = Any()
    private val activityEntries = ArrayList<McpActivityEntry>(MAX_ACTIVITY_ENTRIES)

    private val sessionBridge = McpLiveSessionBridge(
        storeProvider = storeProvider,
        editorProvider = editorProvider,
        openInUi = openProjectInUi,
        mainDispatcher = mainDispatcher,
        onProjectsChanged = onProjectsChanged,
    )

    private val executor = McpSceneExecutor(
        session = sessionBridge,
        contextProvider = { context },
        presetStoreProvider = presetStoreProvider,
        effectCatalogProvider = {
            engineProvider()?.effects?.value?.takeIf { it.definitions.isNotEmpty() }
                ?: runCatching { EffectCatalog.read(context) }.getOrNull()
        },
        frameRenderer = EngineFrameRenderer(
            engineProvider = engineProvider,
            cacheDirProvider = { context.cacheDir },
        ),
    )

    private val registry = McpToolRegistry(
        executor = executor,
        onToolExecuted = { toolName, summary, success ->
            recordActivity(toolName, summary, success)
        },
        onClientActivity = { _ ->
            refreshState()
        },
    )

    internal val toolRegistry: McpToolRegistry get() = registry

    private val server = McpServer(
        delegate = registry,
        activeProjectNameProvider = {
            editorProvider()?.scene?.title ?: sessionBridge.currentScene.title.takeIf { sessionBridge.projectId != null }
        },
        onClientsChanged = { _ ->
            refreshState()
        },
    )

    private val mutableStatus = MutableStateFlow(
        McpStatusState(
            phase = McpConnectionPhase.Stopped,
            pairingPin = server.pairingPin,
        ),
    )
    override val status: StateFlow<McpStatusState> = mutableStatus.asStateFlow()

    @Volatile private var lanModeEnabled: Boolean = false
    @Volatile private var localhostTokenRequired: Boolean = false
    @Volatile private var lastErrorMessage: String? = null

    override fun connect() {
        startServer()
    }

    override fun disconnect() {
        stopServer()
    }

    @Synchronized
    fun startServer() {
        try {
            lastErrorMessage = null
            val bindMode = if (lanModeEnabled) McpBindMode.LAN_PAIRED else McpBindMode.LOCALHOST_ONLY
            server.start(
                mode = bindMode,
                preferredPort = McpServer.DEFAULT_PORT,
                requireLocalhostToken = localhostTokenRequired,
            )
            refreshState()
        } catch (e: Exception) {
            lastErrorMessage = e.message ?: "Failed to start MCP server"
            refreshState()
        }
    }

    @Synchronized
    fun stopServer() {
        server.stop()
        lastErrorMessage = null
        refreshState()
    }

    fun shutdown() {
        server.stop()
    }

    override fun setLanMode(enabled: Boolean) {
        if (lanModeEnabled == enabled) return
        lanModeEnabled = enabled
        if (server.isRunning) {
            server.stop()
            startServer()
        } else {
            refreshState()
        }
    }

    override fun setRequireLocalhostToken(enabled: Boolean) {
        if (localhostTokenRequired == enabled) return
        localhostTokenRequired = enabled
        server.requireTokenInLocalhost = enabled
        if (server.isRunning && !lanModeEnabled) {
            server.stop()
            startServer()
        } else {
            refreshState()
        }
    }

    override fun regeneratePin() {
        server.regeneratePin()
        refreshState()
    }

    override fun disconnectClient(clientId: String) {
        server.disconnectClient(clientId)
        refreshState()
    }

    override fun undoLastBatch() {
        val result = executor.executeTool("undo", JSONObject())
        if (!result.isError) {
            recordActivity("undo", "Undid last AI batch", true)
        }
        refreshState()
    }

    private fun recordActivity(toolName: String, summary: String, success: Boolean) {
        val entry = McpActivityEntry(
            id = activityIdGen.incrementAndGet(),
            timestampMs = System.currentTimeMillis(),
            toolName = toolName,
            summary = summary,
            success = success,
        )
        synchronized(logLock) {
            activityEntries.add(0, entry)
            while (activityEntries.size > MAX_ACTIVITY_ENTRIES) {
                activityEntries.removeAt(activityEntries.lastIndex)
            }
        }
        refreshState()
    }

    private fun refreshState() {
        val clients = server.connectedClients().map { c ->
            McpClientInfo(
                id = c.id,
                name = c.clientName,
                remoteAddress = c.remoteAddress,
                transport = c.transport,
                connectedAtMs = c.connectedAtMs,
            )
        }
        val port = server.boundPort
        val host = if (lanModeEnabled) {
            localLanIpv4Address(context) ?: "127.0.0.1"
        } else {
            "127.0.0.1"
        }
        val sseEndpoint = if (server.isRunning && port > 0) "http://$host:$port/sse" else null
        val mcpEndpoint = if (server.isRunning && port > 0) "http://$host:$port/mcp" else null
        val phase = when {
            lastErrorMessage != null -> McpConnectionPhase.Error
            !server.isRunning -> McpConnectionPhase.Stopped
            clients.isNotEmpty() -> McpConnectionPhase.Connected
            else -> McpConnectionPhase.Listening
        }
        val logs = synchronized(logLock) { activityEntries.toList() }
        val primaryClient = clients.firstOrNull()?.name
        val canUndo = runCatching { sessionBridge.canUndo }.getOrDefault(false)
        mutableStatus.value = McpStatusState(
            phase = phase,
            hostName = primaryClient ?: host,
            endpoint = sseEndpoint,
            mcpEndpoint = mcpEndpoint,
            lanMode = lanModeEnabled,
            requireTokenInLocalhost = localhostTokenRequired,
            pairingPin = server.pairingPin,
            connectedClients = clients,
            activityLog = logs,
            canUndoLastBatch = canUndo,
            lastActionSummary = logs.firstOrNull()?.summary,
            lastError = lastErrorMessage,
        )
    }
}
