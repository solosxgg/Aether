package app.absentmotion.ai

import androidx.compose.runtime.staticCompositionLocalOf
import app.absentmotion.mcp.McpContent
import app.absentmotion.mcp.McpToolRegistry
import app.absentmotion.mcp.McpToolResult
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.CoroutineDispatcher
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.coroutineScope
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch
import org.json.JSONObject
import java.util.Base64
import java.util.concurrent.atomic.AtomicLong
import java.util.concurrent.atomic.AtomicReference

enum class AiMessageRole {
    USER,
    ASSISTANT,
    ERROR,
}

data class AiToolEvent(
    val toolName: String,
    val summary: String,
    val success: Boolean,
    val durationMs: Long,
    val previewPngBytes: ByteArray? = null,
) {
    override fun equals(other: Any?): Boolean {
        if (this === other) return true
        if (other !is AiToolEvent) return false
        return toolName == other.toolName &&
            summary == other.summary &&
            success == other.success &&
            durationMs == other.durationMs &&
            ((previewPngBytes == null && other.previewPngBytes == null) ||
                (previewPngBytes != null && other.previewPngBytes != null && previewPngBytes.contentEquals(other.previewPngBytes)))
    }

    override fun hashCode(): Int {
        var result = toolName.hashCode()
        result = 31 * result + summary.hashCode()
        result = 31 * result + success.hashCode()
        result = 31 * result + durationMs.hashCode()
        result = 31 * result + (previewPngBytes?.contentHashCode() ?: 0)
        return result
    }
}

data class AiChatMessage(
    val id: Long,
    val role: AiMessageRole,
    val text: String,
    val toolEvents: List<AiToolEvent> = emptyList(),
    val didMutateScene: Boolean = false,
    val undoStepCount: Int = 0,
    val isUndone: Boolean = false,
    val retryPrompt: String? = null,
    val timestampMs: Long = System.currentTimeMillis(),
)

data class AiCopilotUiState(
    val config: AiCopilotConfig = AiCopilotConfig(),
    val messages: List<AiChatMessage> = emptyList(),
    val isGenerating: Boolean = false,
    val statusText: String? = null,
    val isTestingConnection: Boolean = false,
    val testResultMessage: String? = null,
    val testResultSuccess: Boolean? = null,
    val canUndoScene: Boolean = false,
    val availableModels: List<String> = emptyList(),
    val isFetchingModels: Boolean = false,
    val fetchModelsError: String? = null,
)

val LocalAiCopilot = staticCompositionLocalOf<AiCopilotEngine?> { null }

/**
 * In-process AI Copilot orchestrator wired directly to [McpToolRegistry] & [app.absentmotion.mcp.McpSceneExecutor].
 * Executes all 30 MCP tools locally without loopback HTTP sockets and supports visual QA via `render_frame`.
 */
class AiCopilotEngine(
    private val toolRegistry: McpToolRegistry,
    private val storage: AiCopilotStorage? = null,
    private val llmClient: AiLlmClient = HttpAiLlmClient(),
    private val ioDispatcher: CoroutineDispatcher = Dispatchers.IO,
    parentScope: CoroutineScope? = null,
) {
    private val ownsScope = parentScope == null
    private val scope: CoroutineScope = parentScope ?: CoroutineScope(SupervisorJob() + ioDispatcher)
    private val messageIdGen = AtomicLong(0L)
    private val generationLock = Any()

    @Volatile private var activeJob: Job? = null
    @Volatile private var activeCancelHook: (() -> Unit)? = null

    private val initialConfig = runCatching { storage?.load() }.getOrNull() ?: AiCopilotConfig()
    private val mutableState = MutableStateFlow(
        AiCopilotUiState(
            config = initialConfig,
            canUndoScene = runCatching { toolRegistry.sceneExecutor.sceneSession.canUndo }.getOrDefault(false),
        ),
    )
    val state: StateFlow<AiCopilotUiState> = mutableState.asStateFlow()

    fun reloadConfig() {
        val loaded = runCatching { storage?.load() }.getOrNull() ?: return
        mutableState.value = mutableState.value.copy(config = loaded)
    }

    private fun normalizeConfig(config: AiCopilotConfig): AiCopilotConfig {
        val cleanModel = AiCopilotConfig.normalizeModelId(config.modelId)
            .ifBlank { config.provider.defaultModelId }
        return config.copy(
            apiKey = config.apiKey.trim(),
            modelId = cleanModel,
            customBaseUrl = config.customBaseUrl.trim().trimEnd('/'),
            maxToolSteps = config.maxToolSteps.coerceIn(1, AiCopilotConfig.MAX_ALLOWED_TOOL_STEPS),
        )
    }

    fun updateConfig(config: AiCopilotConfig) {
        val normalized = normalizeConfig(config)
        mutableState.value = mutableState.value.copy(
            config = normalized,
            testResultMessage = null,
            testResultSuccess = null,
        )
        scope.launch(ioDispatcher) {
            runCatching { storage?.save(normalized) }
        }
    }

    fun clearTestBanner() {
        mutableState.value = mutableState.value.copy(
            testResultMessage = null,
            testResultSuccess = null,
        )
    }

    fun clearFetchedModels() {
        mutableState.value = mutableState.value.copy(
            availableModels = emptyList(),
            isFetchingModels = false,
            fetchModelsError = null,
        )
    }

    fun fetchModels(
        candidateConfig: AiCopilotConfig = mutableState.value.config,
    ): Job {
        val normalized = normalizeConfig(candidateConfig)
        if (normalized.provider == AiProvider.GEMINI && normalized.apiKey.isBlank()) {
            mutableState.value = mutableState.value.copy(
                isFetchingModels = false,
                fetchModelsError = "Enter an API key first.",
            )
            return Job().apply { complete() }
        }
        mutableState.value = mutableState.value.copy(
            isFetchingModels = true,
            fetchModelsError = null,
        )
        return scope.launch(ioDispatcher) {
            try {
                val models = llmClient.listModels(normalized)
                mutableState.value = mutableState.value.copy(
                    availableModels = models,
                    isFetchingModels = false,
                    fetchModelsError = if (models.isEmpty()) "No compatible models found." else null,
                )
            } catch (e: CancellationException) {
                mutableState.value = mutableState.value.copy(isFetchingModels = false)
                throw e
            } catch (e: Exception) {
                mutableState.value = mutableState.value.copy(
                    isFetchingModels = false,
                    fetchModelsError = e.message ?: "Failed to fetch models.",
                )
            }
        }
    }

    fun testConnection(
        candidateConfig: AiCopilotConfig = mutableState.value.config,
        saveOnSuccess: Boolean = true,
        onComplete: ((Boolean, String) -> Unit)? = null,
    ): Job {
        val normalized = normalizeConfig(candidateConfig)
        if (normalized.provider == AiProvider.GEMINI && normalized.apiKey.isBlank()) {
            val msg = "Enter an API key first."
            mutableState.value = mutableState.value.copy(
                isTestingConnection = false,
                testResultSuccess = false,
                testResultMessage = msg,
            )
            onComplete?.invoke(false, msg)
            return Job().apply { complete() }
        }
        mutableState.value = mutableState.value.copy(
            isTestingConnection = true,
            testResultMessage = "Testing ${normalized.provider.displayName} (${normalized.effectiveModelId})…",
            testResultSuccess = null,
        )
        return scope.launch(ioDispatcher) {
            try {
                val reply = llmClient.testConnection(config = normalized)
                if (saveOnSuccess) {
                    runCatching { storage?.save(normalized) }
                }
                val okMsg = "Connected to ${normalized.effectiveModelId}" +
                    if (reply.text.isNotBlank()) " • Ready" else ""
                mutableState.value = mutableState.value.copy(
                    config = if (saveOnSuccess) normalized else mutableState.value.config,
                    isTestingConnection = false,
                    testResultSuccess = true,
                    testResultMessage = okMsg,
                )
                onComplete?.invoke(true, okMsg)
            } catch (e: CancellationException) {
                mutableState.value = mutableState.value.copy(isTestingConnection = false)
                throw e
            } catch (e: Exception) {
                val errMsg = e.message ?: "Connection test failed."
                mutableState.value = mutableState.value.copy(
                    isTestingConnection = false,
                    testResultSuccess = false,
                    testResultMessage = errMsg,
                )
                onComplete?.invoke(false, errMsg)
            }
        }
    }

    fun sendMessage(rawPrompt: String): Job? {
        val prompt = rawPrompt.trim()
        if (prompt.isEmpty()) return null

        val current = mutableState.value
        if (current.isGenerating) return null
        val config = current.config
        if (!config.isConfigured) {
            appendMessage(
                AiChatMessage(
                    id = messageIdGen.incrementAndGet(),
                    role = AiMessageRole.ERROR,
                    text = "Configure your ${config.provider.displayName} API key first.",
                ),
            )
            return null
        }

        return startGeneration(prompt, current.messages)
    }

    fun retryMessage(errorMessageId: Long): Job? {
        val current = mutableState.value
        if (current.isGenerating) return null
        val target = current.messages.firstOrNull {
            it.id == errorMessageId && it.role == AiMessageRole.ERROR
        } ?: return null
        val prompt = target.retryPrompt?.trim()?.takeIf { it.isNotEmpty() } ?: return null
        if (!current.config.isConfigured) {
            appendMessage(
                AiChatMessage(
                    id = messageIdGen.incrementAndGet(),
                    role = AiMessageRole.ERROR,
                    text = "Configure your ${current.config.provider.displayName} API key first.",
                ),
            )
            return null
        }

        val withoutError = current.messages.filterNot { it.id == errorMessageId }
        val cleanedPrior = if (withoutError.lastOrNull()?.let { it.role == AiMessageRole.USER && it.text == prompt } == true) {
            withoutError.dropLast(1)
        } else {
            withoutError
        }
        return startGeneration(prompt, cleanedPrior)
    }

    private fun startGeneration(
        prompt: String,
        priorMessages: List<AiChatMessage>,
    ): Job {
        val config = mutableState.value.config
        val userMsg = AiChatMessage(
            id = messageIdGen.incrementAndGet(),
            role = AiMessageRole.USER,
            text = prompt,
        )
        mutableState.value = mutableState.value.copy(
            messages = priorMessages + userMsg,
            isGenerating = true,
            statusText = "Thinking…",
        )

        val job = scope.launch(ioDispatcher) {
            val collectedEvents = ArrayList<AiToolEvent>()
            var undoStepCount = 0
            try {
                val llmHistory = buildInitialHistory(priorMessages, prompt)
                val tools = toolRegistry.listTools()
                val systemPrompt = buildSystemPrompt(config)
                val maxSteps = config.maxToolSteps.coerceIn(1, AiCopilotConfig.MAX_ALLOWED_TOOL_STEPS)
                var finalReply: String? = null

                for (step in 0 until maxSteps) {
                    if (!isActive) throw CancellationException("Cancelled")
                    val turnLabel = if (step == 0) "Thinking…" else "Reviewing tool results…"
                    val response = withLiveElapsedStatus(turnLabel) { updateLabel ->
                        llmClient.generateTurn(
                            config = config,
                            systemPrompt = systemPrompt,
                            messages = llmHistory,
                            tools = tools,
                            onCancelHook = { hook -> activeCancelHook = hook },
                            onStatusUpdate = updateLabel,
                        )
                    }
                    activeCancelHook = null

                    if (response.toolCalls.isEmpty()) {
                        finalReply = response.text.ifBlank {
                            if (collectedEvents.isNotEmpty()) "Done." else "No changes made."
                        }
                        break
                    }

                    llmHistory.add(
                        AiLlmMessage.Assistant(
                            text = response.text,
                            toolCalls = response.toolCalls,
                            rawModelPartsJson = response.rawModelPartsJson,
                        ),
                    )
                    val turnResults = ArrayList<AiToolExecutionResult>(response.toolCalls.size)

                    for (call in response.toolCalls) {
                        if (!isActive) throw CancellationException("Cancelled")
                        val beforeNode = toolRegistry.sceneExecutor.sceneSession.currentScene.node
                        val startNs = System.nanoTime()
                        val toolResult = withLiveElapsedStatus("Running ${call.name}…") { _ ->
                            toolRegistry.callTool(call.name, call.arguments, COPILOT_CLIENT_NAME)
                        }
                        val durationMs = ((System.nanoTime() - startNs) / 1_000_000L).coerceAtLeast(0L)
                        val afterNode = toolRegistry.sceneExecutor.sceneSession.currentScene.node

                        if (afterNode !== beforeNode && call.name != "undo") {
                            undoStepCount++
                        }

                        val imageBlock = toolResult.content.filterIsInstance<McpContent.Image>().firstOrNull()
                        val previewBytes = imageBlock?.base64Data?.let { b64 ->
                            runCatching { Base64.getDecoder().decode(b64) }.getOrNull()
                        }

                        val resultJson = compactToolResultJson(toolResult)

                        collectedEvents.add(
                            AiToolEvent(
                                toolName = call.name,
                                summary = buildEventSummary(call.name, call.arguments, toolResult.isError, resultJson),
                                success = !toolResult.isError,
                                durationMs = durationMs,
                                previewPngBytes = previewBytes,
                            ),
                        )
                        turnResults.add(
                            AiToolExecutionResult(
                                callId = call.id,
                                name = call.name,
                                resultJson = resultJson,
                                isError = toolResult.isError,
                                imagePngBase64 = imageBlock?.base64Data,
                            ),
                        )
                    }

                    llmHistory.add(AiLlmMessage.ToolResults(turnResults))
                }

                if (finalReply == null) {
                    val wrapUp = withLiveElapsedStatus("Summarizing changes…") { updateLabel ->
                        llmClient.generateTurn(
                            config = config,
                            systemPrompt = systemPrompt,
                            messages = llmHistory + AiLlmMessage.User("Summarize the edits you completed."),
                            tools = emptyList(),
                            onCancelHook = { hook -> activeCancelHook = hook },
                            onStatusUpdate = updateLabel,
                        )
                    }
                    activeCancelHook = null
                    finalReply = wrapUp.text.ifBlank { "Completed ${collectedEvents.size} tool operation(s)." }
                }

                finishTurn(
                    AiChatMessage(
                        id = messageIdGen.incrementAndGet(),
                        role = AiMessageRole.ASSISTANT,
                        text = finalReply,
                        toolEvents = collectedEvents,
                        didMutateScene = undoStepCount > 0,
                        undoStepCount = undoStepCount,
                    ),
                )
            } catch (_: CancellationException) {
                activeCancelHook = null
                finishTurn(
                    AiChatMessage(
                        id = messageIdGen.incrementAndGet(),
                        role = AiMessageRole.ASSISTANT,
                        text = if (collectedEvents.isEmpty()) "Stopped." else "Stopped after ${collectedEvents.size} tool step(s).",
                        toolEvents = collectedEvents,
                        didMutateScene = undoStepCount > 0,
                        undoStepCount = undoStepCount,
                    ),
                )
            } catch (e: Exception) {
                activeCancelHook = null
                finishTurn(
                    AiChatMessage(
                        id = messageIdGen.incrementAndGet(),
                        role = AiMessageRole.ERROR,
                        text = e.message ?: "AI request failed.",
                        toolEvents = collectedEvents,
                        didMutateScene = undoStepCount > 0,
                        undoStepCount = undoStepCount,
                        retryPrompt = prompt,
                    ),
                )
            }
        }

        synchronized(generationLock) {
            activeJob = job
        }
        return job
    }

    fun stopGeneration() {
        val hook = activeCancelHook
        activeCancelHook = null
        runCatching { hook?.invoke() }
        synchronized(generationLock) {
            activeJob?.cancel()
            activeJob = null
        }
    }

    fun undoLastAiTurn(): Job? {
        val target = mutableState.value.messages.lastOrNull { it.didMutateScene && !it.isUndone }
            ?: return null
        return undoTurn(target.id)
    }

    fun undoTurn(messageId: Long): Job? {
        val target = mutableState.value.messages.firstOrNull { it.id == messageId } ?: return null
        if (!target.didMutateScene || target.isUndone) return null
        val steps = target.undoStepCount.coerceAtLeast(1)
        return scope.launch(ioDispatcher) {
            var anyUndone = false
            repeat(steps) {
                val res = toolRegistry.callTool("undo", JSONObject(), COPILOT_CLIENT_NAME)
                if (!res.isError) anyUndone = true
            }
            val canUndoNow = runCatching { toolRegistry.sceneExecutor.sceneSession.canUndo }.getOrDefault(false)
            mutableState.value = mutableState.value.copy(
                messages = mutableState.value.messages.map { msg ->
                    if (msg.id == messageId && anyUndone) msg.copy(isUndone = true) else msg
                },
                canUndoScene = canUndoNow,
            )
        }
    }

    fun clearChat() {
        stopGeneration()
        mutableState.value = mutableState.value.copy(
            messages = emptyList(),
            isGenerating = false,
            statusText = null,
        )
    }

    fun shutdown() {
        stopGeneration()
        if (ownsScope) {
            scope.coroutineContext[Job]?.cancel()
        }
    }

    private suspend fun <T> withLiveElapsedStatus(
        baseLabel: String,
        block: suspend (updateLabel: (String) -> Unit) -> T,
    ): T = coroutineScope {
        val startMs = System.currentTimeMillis()
        val labelRef = AtomicReference(baseLabel)
        updateStatus(baseLabel)
        val ticker = launch {
            while (isActive) {
                delay(1_000L)
                val elapsedSec = ((System.currentTimeMillis() - startMs) / 1_000L).coerceAtLeast(1L)
                updateStatus("${labelRef.get()} ${elapsedSec}s")
            }
        }
        val onLabelUpdate: (String) -> Unit = { next ->
            labelRef.set(next)
            val elapsedSec = (System.currentTimeMillis() - startMs) / 1_000L
            updateStatus(if (elapsedSec >= 1L) "$next ${elapsedSec}s" else next)
        }
        try {
            block(onLabelUpdate)
        } finally {
            ticker.cancel()
        }
    }

    private fun updateStatus(text: String) {
        mutableState.value = mutableState.value.copy(statusText = text)
    }

    private fun appendMessage(msg: AiChatMessage) {
        val canUndoNow = runCatching { toolRegistry.sceneExecutor.sceneSession.canUndo }.getOrDefault(false)
        mutableState.value = mutableState.value.copy(
            messages = mutableState.value.messages + msg,
            canUndoScene = canUndoNow,
        )
    }

    private fun finishTurn(msg: AiChatMessage) {
        synchronized(generationLock) {
            activeJob = null
        }
        val canUndoNow = runCatching { toolRegistry.sceneExecutor.sceneSession.canUndo }.getOrDefault(false)
        mutableState.value = mutableState.value.copy(
            messages = mutableState.value.messages + msg,
            isGenerating = false,
            statusText = null,
            canUndoScene = canUndoNow,
        )
    }

    private fun buildInitialHistory(prior: List<AiChatMessage>, prompt: String): MutableList<AiLlmMessage> {
        val out = ArrayList<AiLlmMessage>()
        val recent = prior
            .filter { it.role != AiMessageRole.ERROR && it.text.isNotBlank() }
            .takeLast(MAX_HISTORY_TURNS)
        for (msg in recent) {
            when (msg.role) {
                AiMessageRole.USER -> out.add(AiLlmMessage.User(msg.text))
                AiMessageRole.ASSISTANT -> out.add(AiLlmMessage.Assistant(msg.text))
                AiMessageRole.ERROR -> Unit
            }
        }
        out.add(AiLlmMessage.User(prompt))
        return out
    }

    companion object {
        const val COPILOT_CLIENT_NAME = "Aether In-App AI"
        const val MAX_TOOL_OUTPUT_CHARS = 24_000
        private const val MAX_HISTORY_TURNS = 12

        fun compactToolResultJson(
            toolResult: McpToolResult,
            maxChars: Int = MAX_TOOL_OUTPUT_CHARS,
        ): JSONObject {
            val rawJson = toolResult.structuredData?.let { JSONObject(it.toString()) } ?: run {
                val combinedText = toolResult.content
                    .filterIsInstance<McpContent.Text>()
                    .joinToString("\n") { it.text }
                JSONObject()
                    .put("isError", toolResult.isError)
                    .put("output", combinedText)
            }
            val serialized = rawJson.toString()
            if (serialized.length <= maxChars) return rawJson

            val sourceText = if (toolResult.structuredData == null) {
                rawJson.optString("output")
            } else {
                serialized
            }
            val hint = "\n...[truncated from ${sourceText.length} chars to keep payload under $maxChars chars; call get_layer_details on specific layerId if needed]"
            var keep = (maxChars - hint.length - 128).coerceAtLeast(0)
            var compacted = JSONObject()
                .put("isError", toolResult.isError)
                .put("truncated", true)
                .put("originalChars", sourceText.length)
                .put("output", sourceText.take(keep) + hint)
            while (compacted.toString().length > maxChars && keep > 0) {
                keep = (keep * 0.85).toInt()
                compacted = JSONObject()
                    .put("isError", toolResult.isError)
                    .put("truncated", true)
                    .put("originalChars", sourceText.length)
                    .put("output", sourceText.take(keep) + hint)
            }
            return compacted
        }

        fun buildSystemPrompt(config: AiCopilotConfig): String = buildString {
            appendLine("You are Aether AI, the built-in motion graphics copilot inside AbsentMotion / Aether.")
            appendLine("You edit live compositions using Aether's 30 in-process MCP tools.")
            appendLine()
            appendLine("Editing Rules:")
            appendLine("1. Inspect the active scene via get_project_state (and get_layer_details when needed) before modifying unfamiliar layers.")
            appendLine("2. Prefer batch_edit for multi-step edits so all operations commit as one single atomic Undo/Redo transaction.")
            appendLine("3. Use set_selective_text_fill for per-word or per-letter color highlights on text layers (Gurmukhi/Punjabi grapheme-safe; manual slots only, zero auto-color).")
            appendLine("4. Check list_saved_presets + apply_saved_preset to reuse the user's saved Shake, Zoom, Transition, CC, or Text presets, and list_available_effects before guessing effect IDs.")
            appendLine("5. Use set_easing with Cubic-Bezier [x1, y1, x2, y2] handles or named curves (ease_in_out_expo, snappy_zoom, overshoot_bounce, whip_in, whip_out) and 3D Camera + Null parenting (add_layer + set_parent) for smooth motion graphics.")
            if (config.autoVisualQa) {
                appendLine("6. After major visual edits, call render_frame at an active timestamp to visually verify layout, alignment, Punjabi/Gurmukhi spacing, and color/glow before finalizing.")
            } else {
                appendLine("6. Auto Visual QA is disabled; only call render_frame if the user explicitly asks to preview or inspect a frame.")
            }
            appendLine("7. Keep replies concise and cite exact layer IDs and changes made.")
        }.trim()

        private fun buildEventSummary(
            tool: String,
            args: JSONObject,
            isError: Boolean,
            resultJson: JSONObject,
        ): String {
            if (isError) {
                val err = resultJson.optString("error").ifBlank { resultJson.optString("output") }.ifBlank { "error" }
                return "$tool • $err"
            }
            return when (tool) {
                "batch_edit" -> "$tool • ${args.optJSONArray("operations")?.length() ?: 0} ops"
                "add_layer" -> "$tool • ${args.optString("type", "layer")}"
                "set_selective_text_fill" -> "$tool • ${args.optJSONArray("slots")?.length() ?: 0} slot(s)"
                "apply_saved_preset" -> "$tool • ${args.optString("presetIdOrName")}"
                "render_frame" -> "$tool • ${args.optInt("timeMs", 0)}ms"
                "add_keyframes" -> "$tool • ${args.optString("property")}"
                "set_easing" -> "$tool • ${args.optString("property")}"
                else -> tool
            }
        }
    }
}
