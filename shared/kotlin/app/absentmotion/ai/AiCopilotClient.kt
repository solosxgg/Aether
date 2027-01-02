package app.absentmotion.ai

import app.absentmotion.mcp.McpToolSpec
import kotlinx.coroutines.CancellationException
import org.json.JSONArray
import org.json.JSONObject
import java.io.BufferedReader
import java.io.EOFException
import java.io.IOException
import java.io.InputStream
import java.io.StringReader
import java.net.ConnectException
import java.net.HttpURLConnection
import java.net.SocketTimeoutException
import java.net.URL
import java.net.URLEncoder
import java.net.UnknownHostException
import java.util.concurrent.CountDownLatch
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicBoolean
import java.util.concurrent.atomic.AtomicReference

data class AiToolCall(
    val id: String,
    val name: String,
    val arguments: JSONObject,
    val thoughtSignature: String? = null,
)

data class AiToolExecutionResult(
    val callId: String,
    val name: String,
    val resultJson: JSONObject,
    val isError: Boolean = false,
    val imagePngBase64: String? = null,
)

sealed interface AiLlmMessage {
    data class User(
        val text: String,
        val imagePngBase64: String? = null,
    ) : AiLlmMessage

    data class Assistant(
        val text: String,
        val toolCalls: List<AiToolCall> = emptyList(),
        val rawModelPartsJson: String? = null,
    ) : AiLlmMessage

    data class ToolResults(
        val results: List<AiToolExecutionResult>,
    ) : AiLlmMessage
}

data class AiLlmResponse(
    val text: String,
    val toolCalls: List<AiToolCall>,
    val finishReason: String? = null,
    val rawModelPartsJson: String? = null,
)

class AiClientException(
    val statusCode: Int?,
    message: String,
    cause: Throwable? = null,
    val rawErrorBody: String? = null,
) : Exception(message, cause)

interface AiLlmClient {
    fun generateTurn(
        config: AiCopilotConfig,
        systemPrompt: String,
        messages: List<AiLlmMessage>,
        tools: List<McpToolSpec>,
        onCancelHook: ((() -> Unit) -> Unit)? = null,
    ): AiLlmResponse

    fun generateTurn(
        config: AiCopilotConfig,
        systemPrompt: String,
        messages: List<AiLlmMessage>,
        tools: List<McpToolSpec>,
        onCancelHook: ((() -> Unit) -> Unit)?,
        onStatusUpdate: ((String) -> Unit)?,
    ): AiLlmResponse = generateTurn(config, systemPrompt, messages, tools, onCancelHook)

    fun testConnection(
        config: AiCopilotConfig,
        onCancelHook: ((() -> Unit) -> Unit)? = null,
    ): AiLlmResponse = generateTurn(
        config = config,
        systemPrompt = "",
        messages = listOf(AiLlmMessage.User("Reply OK")),
        tools = emptyList(),
        onCancelHook = onCancelHook,
    )

    fun listModels(config: AiCopilotConfig): List<String> = emptyList()
}

/**
 * Sanitizes MCP JSON Schema definitions so Gemini `functionDeclarations` accepts them cleanly.
 */
object GeminiSchemaSanitizer {
    private val UNSUPPORTED_KEYS = setOf(
        "additionalProperties",
        "\$schema",
        "\$id",
        "\$defs",
        "definitions",
        "default",
        "examples",
        "title",
        "const",
        "oneOf",
        "anyOf",
        "allOf",
        "not",
        "patternProperties",
        "minLength",
        "maxLength",
        "minimum",
        "maximum",
        "exclusiveMinimum",
        "exclusiveMaximum",
        "multipleOf",
        "minItems",
        "maxItems",
        "uniqueItems",
        "format",
    )

    fun sanitize(schema: JSONObject): JSONObject = sanitizeNode(schema, isTopLevel = true)

    fun sanitizeOrNullForTopLevel(schema: JSONObject): JSONObject? {
        val cleaned = sanitizeNode(schema, isTopLevel = true)
        val type = cleaned.optString("type")
        val props = cleaned.optJSONObject("properties")
        if (type == "object" && (props == null || props.length() == 0)) {
            return null
        }
        return cleaned
    }

    private fun sanitizeNode(node: JSONObject, isTopLevel: Boolean): JSONObject {
        val out = JSONObject()
        val rawProps = node.optJSONObject("properties")
        val rawItems = node.optJSONObject("items")

        for (key in node.keys()) {
            if (key in UNSUPPORTED_KEYS) continue
            when (key) {
                "properties" -> if (rawProps != null) {
                    val sanitizedProps = JSONObject()
                    for (propName in rawProps.keys()) {
                        val child = rawProps.optJSONObject(propName)
                        if (child != null) {
                            sanitizedProps.put(propName, sanitizeNode(child, isTopLevel = false))
                        }
                    }
                    if (sanitizedProps.length() > 0) {
                        out.put("properties", sanitizedProps)
                    }
                }
                "items" -> if (rawItems != null) {
                    out.put("items", sanitizeNode(rawItems, isTopLevel = false))
                }
                "required" -> {
                    val req = node.optJSONArray("required")
                    if (req != null && req.length() > 0) {
                        val validReq = JSONArray()
                        for (i in 0 until req.length()) {
                            val fieldName = req.optString(i)
                            if (fieldName.isNotBlank() && (rawProps == null || rawProps.has(fieldName))) {
                                validReq.put(fieldName)
                            }
                        }
                        if (validReq.length() > 0) {
                            out.put("required", validReq)
                        }
                    }
                }
                "enum" -> {
                    val arr = node.optJSONArray("enum")
                    if (arr != null && arr.length() > 0) {
                        out.put("enum", arr)
                    }
                }
                else -> out.put(key, node.get(key))
            }
        }

        if (!out.has("type")) {
            val inferred = when {
                out.has("properties") -> "object"
                out.has("items") -> "array"
                else -> "string"
            }
            out.put("type", inferred)
        }

        if (!isTopLevel && out.optString("type") == "object") {
            val props = out.optJSONObject("properties")
            if (props != null && props.length() == 0) {
                out.remove("properties")
            }
        }

        return out
    }
}

/**
 * Pure-JVM HTTP client for Gemini (`streamGenerateContent?alt=sse` / `generateContent`)
 * and OpenAI-compatible (`/chat/completions`).
 * Uses [HttpURLConnection] with zero proprietary SDK dependencies.
 */
class HttpAiLlmClient(
    private val connectTimeoutMs: Int = DEFAULT_CONNECT_TIMEOUT_MS,
    private val readTimeoutMs: Int = DEFAULT_READ_TIMEOUT_MS,
) : AiLlmClient {

    override fun generateTurn(
        config: AiCopilotConfig,
        systemPrompt: String,
        messages: List<AiLlmMessage>,
        tools: List<McpToolSpec>,
        onCancelHook: ((() -> Unit) -> Unit)?,
    ): AiLlmResponse = generateTurn(config, systemPrompt, messages, tools, onCancelHook, null)

    override fun generateTurn(
        config: AiCopilotConfig,
        systemPrompt: String,
        messages: List<AiLlmMessage>,
        tools: List<McpToolSpec>,
        onCancelHook: ((() -> Unit) -> Unit)?,
        onStatusUpdate: ((String) -> Unit)?,
    ): AiLlmResponse = when (config.provider) {
        AiProvider.GEMINI -> callGeminiStream(
            config = config,
            systemPrompt = systemPrompt,
            messages = messages,
            tools = tools,
            onCancelHook = onCancelHook,
            onStatusUpdate = onStatusUpdate,
        )
        AiProvider.OPENAI_COMPATIBLE -> callOpenAi(
            config = config,
            systemPrompt = systemPrompt,
            messages = messages,
            tools = tools,
            onCancelHook = onCancelHook,
            effectiveReadTimeoutMs = readTimeoutMs,
        )
    }

    override fun testConnection(
        config: AiCopilotConfig,
        onCancelHook: ((() -> Unit) -> Unit)?,
    ): AiLlmResponse = when (config.provider) {
        AiProvider.GEMINI -> callGeminiUnary(
            config = config,
            systemPrompt = "",
            messages = listOf(AiLlmMessage.User("Reply OK")),
            tools = emptyList(),
            onCancelHook = onCancelHook,
            effectiveReadTimeoutMs = TEST_READ_TIMEOUT_MS,
            maxOutputTokens = TEST_MAX_OUTPUT_TOKENS,
        )
        AiProvider.OPENAI_COMPATIBLE -> callOpenAi(
            config = config,
            systemPrompt = "",
            messages = listOf(AiLlmMessage.User("Reply OK")),
            tools = emptyList(),
            onCancelHook = onCancelHook,
            effectiveReadTimeoutMs = TEST_READ_TIMEOUT_MS,
            maxOutputTokens = TEST_MAX_OUTPUT_TOKENS,
        )
    }

    override fun listModels(config: AiCopilotConfig): List<String> {
        val trimmedKey = config.apiKey.trim()
        val baseUrl = config.effectiveBaseUrl
        return when (config.provider) {
            AiProvider.GEMINI -> {
                val headers = LinkedHashMap<String, String>().apply {
                    put("x-goog-api-key", trimmedKey)
                }
                val json = executeJsonRequest(
                    url = "$baseUrl/models",
                    method = "GET",
                    headers = headers,
                    body = null,
                    provider = config.provider,
                    onCancelHook = null,
                    effectiveReadTimeoutMs = TEST_READ_TIMEOUT_MS,
                )
                parseGeminiModelsResponse(json)
            }
            AiProvider.OPENAI_COMPATIBLE -> {
                val headers = LinkedHashMap<String, String>().apply {
                    if (trimmedKey.isNotEmpty()) {
                        put("Authorization", "Bearer $trimmedKey")
                    }
                }
                val json = executeJsonRequest(
                    url = "$baseUrl/models",
                    method = "GET",
                    headers = headers,
                    body = null,
                    provider = config.provider,
                    onCancelHook = null,
                    effectiveReadTimeoutMs = TEST_READ_TIMEOUT_MS,
                )
                parseOpenAiModelsResponse(json)
            }
        }
    }

    private fun geminiModelSegment(config: AiCopilotConfig): String {
        val cleanModel = AiCopilotConfig.normalizeModelId(config.effectiveModelId)
            .ifBlank { config.provider.defaultModelId }
        return URLEncoder.encode(cleanModel, "UTF-8").replace("+", "%20")
    }

    private fun callGeminiStream(
        config: AiCopilotConfig,
        systemPrompt: String,
        messages: List<AiLlmMessage>,
        tools: List<McpToolSpec>,
        onCancelHook: ((() -> Unit) -> Unit)?,
        onStatusUpdate: ((String) -> Unit)?,
    ): AiLlmResponse {
        return try {
            executeGeminiStream(
                config = config,
                systemPrompt = systemPrompt,
                messages = messages,
                tools = tools,
                thinkingMode = config.thinkingMode,
                onCancelHook = onCancelHook,
                onStatusUpdate = onStatusUpdate,
            )
        } catch (e: AiClientException) {
            if (isThinkingConfigError(e)) {
                executeGeminiStream(
                    config = config,
                    systemPrompt = systemPrompt,
                    messages = messages,
                    tools = tools,
                    thinkingMode = null,
                    onCancelHook = onCancelHook,
                    onStatusUpdate = onStatusUpdate,
                )
            } else {
                throw e
            }
        }
    }

    private fun executeGeminiStream(
        config: AiCopilotConfig,
        systemPrompt: String,
        messages: List<AiLlmMessage>,
        tools: List<McpToolSpec>,
        thinkingMode: AiThinkingMode?,
        onCancelHook: ((() -> Unit) -> Unit)?,
        onStatusUpdate: ((String) -> Unit)?,
    ): AiLlmResponse {
        val modelSegment = geminiModelSegment(config)
        val endpoint = "${config.effectiveBaseUrl}/models/$modelSegment:streamGenerateContent?alt=sse"
        val payload = buildGeminiRequestBody(
            systemPrompt = systemPrompt,
            messages = messages,
            tools = tools,
            thinkingMode = thinkingMode,
        )
        val headers = LinkedHashMap<String, String>().apply {
            put("Content-Type", "application/json; charset=utf-8")
            put("Accept", "text/event-stream")
            put("x-goog-api-key", config.apiKey.trim())
        }
        return executePostGeminiStream(
            url = endpoint,
            headers = headers,
            body = payload.toString(),
            provider = config.provider,
            onCancelHook = onCancelHook,
            effectiveReadTimeoutMs = readTimeoutMs,
            onStatusUpdate = onStatusUpdate,
        )
    }

    private fun callGeminiUnary(
        config: AiCopilotConfig,
        systemPrompt: String,
        messages: List<AiLlmMessage>,
        tools: List<McpToolSpec>,
        onCancelHook: ((() -> Unit) -> Unit)?,
        effectiveReadTimeoutMs: Int,
        maxOutputTokens: Int? = null,
    ): AiLlmResponse {
        return try {
            executeGeminiUnary(
                config = config,
                systemPrompt = systemPrompt,
                messages = messages,
                tools = tools,
                thinkingMode = AiThinkingMode.OFF,
                maxOutputTokens = maxOutputTokens,
                onCancelHook = onCancelHook,
                effectiveReadTimeoutMs = effectiveReadTimeoutMs,
            )
        } catch (e: AiClientException) {
            if (isThinkingConfigError(e)) {
                executeGeminiUnary(
                    config = config,
                    systemPrompt = systemPrompt,
                    messages = messages,
                    tools = tools,
                    thinkingMode = null,
                    maxOutputTokens = maxOutputTokens,
                    onCancelHook = onCancelHook,
                    effectiveReadTimeoutMs = effectiveReadTimeoutMs,
                )
            } else {
                throw e
            }
        }
    }

    private fun executeGeminiUnary(
        config: AiCopilotConfig,
        systemPrompt: String,
        messages: List<AiLlmMessage>,
        tools: List<McpToolSpec>,
        thinkingMode: AiThinkingMode?,
        maxOutputTokens: Int?,
        onCancelHook: ((() -> Unit) -> Unit)?,
        effectiveReadTimeoutMs: Int,
    ): AiLlmResponse {
        val modelSegment = geminiModelSegment(config)
        val endpoint = "${config.effectiveBaseUrl}/models/$modelSegment:generateContent"
        val payload = buildGeminiRequestBody(
            systemPrompt = systemPrompt,
            messages = messages,
            tools = tools,
            thinkingMode = thinkingMode,
            maxOutputTokens = maxOutputTokens,
        )
        val headers = LinkedHashMap<String, String>().apply {
            put("Content-Type", "application/json; charset=utf-8")
            put("x-goog-api-key", config.apiKey.trim())
        }
        val responseJson = executeJsonRequest(
            url = endpoint,
            method = "POST",
            headers = headers,
            body = payload.toString(),
            provider = config.provider,
            onCancelHook = onCancelHook,
            effectiveReadTimeoutMs = effectiveReadTimeoutMs,
        )
        return parseGeminiResponse(responseJson)
    }

    private fun callOpenAi(
        config: AiCopilotConfig,
        systemPrompt: String,
        messages: List<AiLlmMessage>,
        tools: List<McpToolSpec>,
        onCancelHook: ((() -> Unit) -> Unit)?,
        effectiveReadTimeoutMs: Int,
        maxOutputTokens: Int? = null,
    ): AiLlmResponse {
        val endpoint = "${config.effectiveBaseUrl}/chat/completions"
        val cleanModel = AiCopilotConfig.normalizeModelId(config.effectiveModelId)
        val payload = buildOpenAiRequestBody(
            modelId = cleanModel,
            systemPrompt = systemPrompt,
            messages = messages,
            tools = tools,
            maxOutputTokens = maxOutputTokens,
        )
        val headers = LinkedHashMap<String, String>().apply {
            put("Content-Type", "application/json; charset=utf-8")
            val key = config.apiKey.trim()
            if (key.isNotEmpty()) {
                put("Authorization", "Bearer $key")
            }
        }
        val responseJson = executeJsonRequest(
            url = endpoint,
            method = "POST",
            headers = headers,
            body = payload.toString(),
            provider = config.provider,
            onCancelHook = onCancelHook,
            effectiveReadTimeoutMs = effectiveReadTimeoutMs,
        )
        return parseOpenAiResponse(responseJson)
    }

    private fun executeJsonRequest(
        url: String,
        method: String,
        headers: Map<String, String>,
        body: String?,
        provider: AiProvider,
        onCancelHook: ((() -> Unit) -> Unit)?,
        effectiveReadTimeoutMs: Int,
    ): JSONObject = executeHttpRequest(
        url = url,
        method = method,
        headers = headers,
        body = body,
        provider = provider,
        onCancelHook = onCancelHook,
        effectiveReadTimeoutMs = effectiveReadTimeoutMs,
    ) { stream, status ->
        val raw = stream?.bufferedReader(Charsets.UTF_8)?.use { it.readText() }.orEmpty()
        runCatching { JSONObject(raw) }.getOrElse { ex ->
            throw AiClientException(status, "Invalid JSON response from ${provider.displayName}.", ex)
        }
    }

    private fun executePostGeminiStream(
        url: String,
        headers: Map<String, String>,
        body: String,
        provider: AiProvider,
        onCancelHook: ((() -> Unit) -> Unit)?,
        effectiveReadTimeoutMs: Int,
        onStatusUpdate: ((String) -> Unit)?,
    ): AiLlmResponse = executeHttpRequest(
        url = url,
        method = "POST",
        headers = headers,
        body = body,
        provider = provider,
        onCancelHook = onCancelHook,
        effectiveReadTimeoutMs = effectiveReadTimeoutMs,
    ) { stream, _ ->
        val safeStream = stream
            ?: throw AiClientException(null, "Empty response stream from ${provider.displayName}.")
        safeStream.bufferedReader(Charsets.UTF_8).use { reader ->
            parseGeminiStream(reader, onPhaseChange = onStatusUpdate)
        }
    }

    private fun <T> executeHttpRequest(
        url: String,
        method: String,
        headers: Map<String, String>,
        body: String?,
        provider: AiProvider,
        onCancelHook: ((() -> Unit) -> Unit)?,
        effectiveReadTimeoutMs: Int,
        onSuccess: (InputStream?, Int) -> T,
    ): T {
        val cancelled = AtomicBoolean(false)
        val currentConn = AtomicReference<HttpURLConnection?>(null)
        val backoffLatch = CountDownLatch(1)
        onCancelHook?.invoke {
            cancelled.set(true)
            backoffLatch.countDown()
            runCatching { currentConn.get()?.disconnect() }
        }

        try {
            for (attempt in 0..1) {
                if (cancelled.get() || Thread.currentThread().isInterrupted) {
                    throw CancellationException("Request cancelled")
                }
                val receivedAnyBytes = AtomicBoolean(false)
                val attemptStartNs = System.nanoTime()
                var stage = "connecting to ${provider.displayName}"
                var conn: HttpURLConnection? = null
                var shouldRetry = false
                try {
                    val connection = (URL(url).openConnection() as HttpURLConnection).apply {
                        requestMethod = method
                        connectTimeout = connectTimeoutMs
                        readTimeout = effectiveReadTimeoutMs
                        useCaches = false
                        setRequestProperty("Connection", "close")
                        if (body != null) {
                            doOutput = true
                        }
                        headers.forEach { (k, v) -> setRequestProperty(k, v) }
                    }
                    conn = connection
                    currentConn.set(connection)
                    if (cancelled.get() || Thread.currentThread().isInterrupted) {
                        throw CancellationException("Request cancelled")
                    }

                    connection.connect()

                    if (body != null) {
                        stage = "sending request"
                        connection.outputStream.use { out ->
                            out.write(body.toByteArray(Charsets.UTF_8))
                        }
                    }

                    stage = "waiting for response"
                    val status = connection.responseCode
                    if (status !in 200..299) {
                        val rawErr = connection.errorStream?.bufferedReader(Charsets.UTF_8)?.use { it.readText() }.orEmpty()
                        throw AiClientException(status, mapHttpError(status, rawErr, provider), rawErrorBody = rawErr)
                    }

                    stage = "reading response"
                    val rawStream: InputStream? = connection.inputStream
                    val trackedStream = rawStream?.let { stream ->
                        TrackingInputStream(stream) {
                            receivedAnyBytes.set(true)
                        }
                    }
                    return onSuccess(trackedStream, status)
                } catch (e: CancellationException) {
                    throw e
                } catch (e: AiClientException) {
                    throw e
                } catch (e: UnknownHostException) {
                    throw AiClientException(null, "Network offline or host unreachable (${provider.displayName}).", e)
                } catch (e: SocketTimeoutException) {
                    if (cancelled.get() || Thread.currentThread().isInterrupted) {
                        throw CancellationException("Request cancelled")
                    }
                    if (attempt == 0 && !receivedAnyBytes.get()) {
                        shouldRetry = true
                    } else {
                        throw AiClientException(null, formatTimeoutError(attemptStartNs, stage, e), e)
                    }
                } catch (e: ConnectException) {
                    if (cancelled.get() || Thread.currentThread().isInterrupted) {
                        throw CancellationException("Request cancelled")
                    }
                    if (attempt == 0 && !receivedAnyBytes.get()) {
                        shouldRetry = true
                    } else {
                        throw AiClientException(
                            null,
                            "Connection failed (${provider.displayName}) while $stage: ${e.message ?: "connect failed"}",
                            e,
                        )
                    }
                } catch (e: EOFException) {
                    if (cancelled.get() || Thread.currentThread().isInterrupted) {
                        throw CancellationException("Request cancelled")
                    }
                    if (attempt == 0 && !receivedAnyBytes.get()) {
                        shouldRetry = true
                    } else {
                        throw AiClientException(
                            null,
                            "Connection closed prematurely (${provider.displayName}) while $stage.",
                            e,
                        )
                    }
                } catch (e: IOException) {
                    if (cancelled.get() || Thread.currentThread().isInterrupted) {
                        throw CancellationException("Request cancelled")
                    }
                    throw AiClientException(
                        null,
                        "Network error (${provider.displayName}) while $stage: ${e.message ?: "connection failed"}",
                        e,
                    )
                } finally {
                    currentConn.compareAndSet(conn, null)
                    runCatching { conn?.disconnect() }
                }

                if (shouldRetry && !waitRetryBackoff(backoffLatch, cancelled)) {
                    throw CancellationException("Request cancelled")
                }
            }
            throw AiClientException(null, "Request failed (${provider.displayName}).")
        } finally {
            onCancelHook?.invoke {}
        }
    }

    private fun waitRetryBackoff(latch: CountDownLatch, cancelled: AtomicBoolean): Boolean {
        if (cancelled.get() || Thread.currentThread().isInterrupted) return false
        return try {
            val wokenEarly = latch.await(RETRY_BACKOFF_MS, TimeUnit.MILLISECONDS)
            !wokenEarly && !cancelled.get() && !Thread.currentThread().isInterrupted
        } catch (_: InterruptedException) {
            Thread.currentThread().interrupt()
            false
        }
    }

    private class TrackingInputStream(
        private val delegate: InputStream,
        private val onFirstByte: () -> Unit,
    ) : InputStream() {
        private var marked = false

        override fun read(): Int {
            val b = delegate.read()
            if (b >= 0 && !marked) {
                marked = true
                onFirstByte()
            }
            return b
        }

        override fun read(b: ByteArray, off: Int, len: Int): Int {
            val count = delegate.read(b, off, len)
            if (count > 0 && !marked) {
                marked = true
                onFirstByte()
            }
            return count
        }

        override fun available(): Int = delegate.available()

        override fun close() = delegate.close()
    }

    companion object {
        const val DEFAULT_CONNECT_TIMEOUT_MS = 25_000
        const val DEFAULT_READ_TIMEOUT_MS = 180_000
        const val TEST_READ_TIMEOUT_MS = 45_000
        const val TEST_MAX_OUTPUT_TOKENS = 16
        const val RETRY_BACKOFF_MS = 600L

        private val NON_CHAT_GEMINI_MODEL_MARKERS = listOf(
            "lyria",
            "tts",
            "transcribe",
            "embedding",
            "imagen",
            "veo",
            "aqa",
            "robotics",
            "computer-use",
        )

        fun formatTimeoutError(startNs: Long, stage: String, cause: Throwable): String {
            val elapsedSec = ((System.nanoTime() - startNs) / 1_000_000_000L).coerceAtLeast(1L)
            return "Timed out after ${elapsedSec}s $stage (${cause.javaClass.simpleName})"
        }

        fun isThinkingConfigError(e: AiClientException): Boolean {
            if (e.statusCode != 400) return false
            val combined = "${e.message.orEmpty()}\n${e.rawErrorBody.orEmpty()}".lowercase()
            return combined.contains("thinkingconfig") ||
                combined.contains("thinking_config") ||
                combined.contains("thinkingbudget") ||
                combined.contains("thinking_budget") ||
                combined.contains("includethoughts") ||
                combined.contains("include_thoughts")
        }

        fun buildGeminiRequestBody(
            systemPrompt: String,
            messages: List<AiLlmMessage>,
            tools: List<McpToolSpec>,
            thinkingMode: AiThinkingMode? = null,
            maxOutputTokens: Int? = null,
        ): JSONObject {
            val contents = JSONArray()
            for (msg in messages) {
                when (msg) {
                    is AiLlmMessage.User -> {
                        val parts = JSONArray()
                        if (msg.text.isNotEmpty()) {
                            parts.put(JSONObject().put("text", msg.text))
                        }
                        msg.imagePngBase64?.let { b64 ->
                            parts.put(
                                JSONObject().put(
                                    "inlineData",
                                    JSONObject()
                                        .put("mimeType", "image/png")
                                        .put("data", b64),
                                ),
                            )
                        }
                        contents.put(JSONObject().put("role", "user").put("parts", parts))
                    }

                    is AiLlmMessage.Assistant -> {
                        val rawParts = msg.rawModelPartsJson?.let { raw ->
                            runCatching { JSONArray(raw) }.getOrNull()?.takeIf { it.length() > 0 }
                        }
                        val parts = rawParts ?: JSONArray().apply {
                            if (msg.text.isNotBlank()) {
                                put(JSONObject().put("text", msg.text))
                            }
                            for (call in msg.toolCalls) {
                                val fcPart = JSONObject().put(
                                    "functionCall",
                                    JSONObject()
                                        .put("name", call.name)
                                        .put("args", call.arguments),
                                )
                                call.thoughtSignature?.let { sig ->
                                    fcPart.put("thoughtSignature", sig)
                                }
                                put(fcPart)
                            }
                        }
                        contents.put(JSONObject().put("role", "model").put("parts", parts))
                    }

                    is AiLlmMessage.ToolResults -> {
                        val parts = JSONArray()
                        for (res in msg.results) {
                            parts.put(
                                JSONObject().put(
                                    "functionResponse",
                                    JSONObject()
                                        .put("name", res.name)
                                        .put("response", res.resultJson),
                                ),
                            )
                        }
                        val visualResults = msg.results.filter { !it.imagePngBase64.isNullOrBlank() }
                        for (visual in visualResults) {
                            parts.put(
                                JSONObject().put(
                                    "text",
                                    "Visual QA frame rendered by ${visual.name}. Inspect alignment, contrast, glow, and text rendering:",
                                ),
                            )
                            parts.put(
                                JSONObject().put(
                                    "inlineData",
                                    JSONObject()
                                        .put("mimeType", "image/png")
                                        .put("data", visual.imagePngBase64),
                                ),
                            )
                        }
                        contents.put(JSONObject().put("role", "user").put("parts", parts))
                    }
                }
            }

            return JSONObject().apply {
                if (systemPrompt.isNotBlank()) {
                    put(
                        "systemInstruction",
                        JSONObject().put(
                            "parts",
                            JSONArray().put(JSONObject().put("text", systemPrompt)),
                        ),
                    )
                }
                put("contents", contents)
                if (tools.isNotEmpty()) {
                    val declarations = JSONArray()
                    for (spec in tools) {
                        val decl = JSONObject()
                            .put("name", spec.name)
                            .put("description", spec.description)
                        GeminiSchemaSanitizer.sanitizeOrNullForTopLevel(spec.inputSchema)?.let { params ->
                            decl.put("parameters", params)
                        }
                        declarations.put(decl)
                    }
                    put("tools", JSONArray().put(JSONObject().put("functionDeclarations", declarations)))
                }
                if (thinkingMode != null || maxOutputTokens != null) {
                    val genConfig = JSONObject()
                    if (maxOutputTokens != null) {
                        genConfig.put("maxOutputTokens", maxOutputTokens)
                    }
                    if (thinkingMode != null) {
                        val thinkingCfg = JSONObject()
                        if (thinkingMode.includeThoughts) {
                            thinkingCfg.put("includeThoughts", true)
                        }
                        thinkingMode.thinkingBudget?.let { budget ->
                            thinkingCfg.put("thinkingBudget", budget)
                        }
                        genConfig.put("thinkingConfig", thinkingCfg)
                    }
                    put("generationConfig", genConfig)
                }
            }
        }

        fun parseGeminiResponse(root: JSONObject): AiLlmResponse {
            val candidates = root.optJSONArray("candidates")
            if (candidates == null || candidates.length() == 0) {
                val blockReason = root.optJSONObject("promptFeedback")?.optString("blockReason").orEmpty()
                val detail = if (blockReason.isNotBlank()) " (blocked: $blockReason)" else ""
                throw AiClientException(null, "Gemini returned no response candidates$detail.")
            }
            val first = candidates.optJSONObject(0)
                ?: throw AiClientException(null, "Gemini returned an empty candidate.")
            val finishReason = first.optString("finishReason").takeIf { it.isNotBlank() }
            val parts = first.optJSONObject("content")?.optJSONArray("parts")
            if (parts == null || parts.length() == 0) {
                if (finishReason == "SAFETY" || finishReason == "RECITATION") {
                    throw AiClientException(null, "Response blocked by Gemini safety filter ($finishReason).")
                }
                return AiLlmResponse(text = "", toolCalls = emptyList(), finishReason = finishReason)
            }

            val textBuilder = StringBuilder()
            val calls = ArrayList<AiToolCall>()
            for (i in 0 until parts.length()) {
                val part = parts.optJSONObject(i) ?: continue
                if (part.has("functionCall")) {
                    val fc = part.optJSONObject("functionCall") ?: continue
                    val name = fc.optString("name").trim()
                    if (name.isNotEmpty()) {
                        val args = fc.optJSONObject("args")?.let { JSONObject(it.toString()) } ?: JSONObject()
                        val sig = part.optString("thoughtSignature").takeIf { it.isNotBlank() }
                        val id = fc.optString("id").takeIf { it.isNotBlank() } ?: "gemini_call_${calls.size}_$name"
                        calls.add(
                            AiToolCall(
                                id = id,
                                name = name,
                                arguments = args,
                                thoughtSignature = sig,
                            ),
                        )
                    }
                } else if (part.has("text") && !part.optBoolean("thought", false)) {
                    val chunk = part.optString("text")
                    if (chunk.isNotEmpty()) {
                        if (textBuilder.isNotEmpty()) textBuilder.append('\n')
                        textBuilder.append(chunk)
                    }
                }
            }
            return AiLlmResponse(
                text = textBuilder.toString().trim(),
                toolCalls = calls,
                finishReason = finishReason,
                rawModelPartsJson = parts.toString(),
            )
        }

        fun parseGeminiSseResponse(
            rawBody: String,
            onPhaseChange: ((String) -> Unit)? = null,
        ): AiLlmResponse = BufferedReader(StringReader(rawBody)).use {
            parseGeminiStream(it, onPhaseChange = onPhaseChange)
        }

        fun parseGeminiStream(
            reader: BufferedReader,
            onPhaseChange: ((String) -> Unit)? = null,
        ): AiLlmResponse {
            val acc = GeminiStreamAccumulator(onPhaseChange = onPhaseChange)
            val eventData = StringBuilder()
            val fallbackBody = StringBuilder()
            var sawSseData = false

            fun flushEvent() {
                val payload = eventData.toString().trim()
                eventData.setLength(0)
                if (payload.isEmpty() || payload == "[DONE]") return
                val obj = runCatching { JSONObject(payload) }.getOrElse { ex ->
                    throw AiClientException(null, "Invalid SSE JSON chunk from Gemini.", ex)
                }
                acc.acceptChunk(obj)
            }

            while (true) {
                val line = reader.readLine() ?: break
                if (line.startsWith("data:")) {
                    val chunk = line.substring(5).trimStart()
                    if (eventData.isNotEmpty()) {
                        val existing = eventData.toString().trim()
                        if (existing.startsWith("{") && runCatching { JSONObject(existing) }.isSuccess) {
                            flushEvent()
                        } else {
                            eventData.append('\n')
                        }
                    }
                    sawSseData = true
                    fallbackBody.setLength(0)
                    eventData.append(chunk)
                } else if (line.isEmpty()) {
                    if (eventData.isNotEmpty()) {
                        flushEvent()
                    }
                } else if (!sawSseData) {
                    fallbackBody.append(line).append('\n')
                }
            }

            if (eventData.isNotEmpty()) {
                flushEvent()
            }

            if (sawSseData) {
                return acc.build()
            }

            val raw = fallbackBody.toString().trim()
            if (raw.startsWith("{")) {
                val root = runCatching { JSONObject(raw) }.getOrElse { ex ->
                    throw AiClientException(null, "Invalid JSON response from Gemini.", ex)
                }
                if (root.has("error")) {
                    val code = root.optJSONObject("error")?.optInt("code", 0)?.takeIf { it > 0 }
                    throw AiClientException(code, mapHttpError(code ?: 400, raw, AiProvider.GEMINI), rawErrorBody = raw)
                }
                return parseGeminiResponse(root)
            }
            if (raw.startsWith("[")) {
                val arr = runCatching { JSONArray(raw) }.getOrElse { ex ->
                    throw AiClientException(null, "Invalid JSON array response from Gemini.", ex)
                }
                for (i in 0 until arr.length()) {
                    val obj = arr.optJSONObject(i) ?: continue
                    acc.acceptChunk(obj)
                }
                return acc.build()
            }
            throw AiClientException(null, "Invalid JSON response from Gemini.")
        }

        fun parseGeminiModelsResponse(root: JSONObject): List<String> {
            val models = root.optJSONArray("models") ?: return emptyList()
            val out = LinkedHashSet<String>()
            for (i in 0 until models.length()) {
                val item = models.optJSONObject(i) ?: continue
                val methods = item.optJSONArray("supportedGenerationMethods")
                var supportsGenerate = false
                if (methods != null) {
                    for (j in 0 until methods.length()) {
                        if (methods.optString(j) == "generateContent") {
                            supportsGenerate = true
                            break
                        }
                    }
                }
                if (!supportsGenerate) continue
                val clean = AiCopilotConfig.normalizeModelId(item.optString("name"))
                val lower = clean.lowercase()
                if (clean.isNotEmpty() && NON_CHAT_GEMINI_MODEL_MARKERS.none { lower.contains(it) }) {
                    out.add(clean)
                }
            }
            return out.sortedWith(compareBy { geminiModelPriority(it) })
        }

        private fun geminiModelPriority(modelId: String): Int {
            val lower = modelId.lowercase()
            return when {
                lower.startsWith("gemini-4") -> 0
                lower.contains("flash") -> 1
                lower.startsWith("gemini-") -> 2
                else -> 3
            }
        }

        fun parseOpenAiModelsResponse(root: JSONObject): List<String> {
            val arr = root.optJSONArray("data") ?: root.optJSONArray("models") ?: return emptyList()
            val out = LinkedHashSet<String>()
            for (i in 0 until arr.length()) {
                val item = arr.optJSONObject(i) ?: continue
                val id = item.optString("id").trim()
                if (id.isNotEmpty()) {
                    out.add(id)
                }
            }
            return out.toList()
        }

        private val MERGEABLE_TEXT_PART_KEYS = setOf("text", "thought", "thoughtSignature")

        private fun isMergeableTextPart(part: JSONObject): Boolean {
            if (!part.has("text")) return false
            for (key in part.keys()) {
                if (key !in MERGEABLE_TEXT_PART_KEYS) return false
            }
            return true
        }

        private class GeminiStreamAccumulator(
            private val onPhaseChange: ((String) -> Unit)? = null,
        ) {
            private val rawParts = ArrayList<JSONObject>()
            private val textBuilder = StringBuilder()
            private val calls = ArrayList<AiToolCall>()
            private var finishReason: String? = null
            private var sawCandidate = false
            private var blockReason: String? = null
            private var phase: String? = null

            private fun updatePhase(next: String) {
                if (phase == "Drafting edit…" && next == "Thinking…") return
                if (phase != next) {
                    phase = next
                    onPhaseChange?.invoke(next)
                }
            }

            fun acceptChunk(root: JSONObject) {
                if (root.has("error")) {
                    val code = root.optJSONObject("error")?.optInt("code", 0)?.takeIf { it > 0 }
                    val rawErr = root.toString()
                    throw AiClientException(code, mapHttpError(code ?: 400, rawErr, AiProvider.GEMINI), rawErrorBody = rawErr)
                }
                root.optJSONObject("promptFeedback")?.optString("blockReason")?.takeIf { it.isNotBlank() }?.let {
                    blockReason = it
                }
                val candidates = root.optJSONArray("candidates")
                if (candidates == null || candidates.length() == 0) return
                val first = candidates.optJSONObject(0) ?: return
                sawCandidate = true
                first.optString("finishReason").takeIf { it.isNotBlank() }?.let { finishReason = it }
                val parts = first.optJSONObject("content")?.optJSONArray("parts") ?: return

                for (i in 0 until parts.length()) {
                    val part = parts.optJSONObject(i) ?: continue
                    val partCopy = JSONObject(part.toString())
                    if (partCopy.has("functionCall")) {
                        updatePhase("Drafting edit…")
                        rawParts.add(partCopy)
                        val fc = partCopy.optJSONObject("functionCall") ?: continue
                        val name = fc.optString("name").trim()
                        if (name.isNotEmpty()) {
                            val args = fc.optJSONObject("args")?.let { JSONObject(it.toString()) } ?: JSONObject()
                            val sig = partCopy.optString("thoughtSignature").takeIf { it.isNotBlank() }
                            val id = fc.optString("id").takeIf { it.isNotBlank() } ?: "gemini_call_${calls.size}_$name"
                            calls.add(
                                AiToolCall(
                                    id = id,
                                    name = name,
                                    arguments = args,
                                    thoughtSignature = sig,
                                ),
                            )
                        }
                    } else if (partCopy.has("text")) {
                        val isThought = partCopy.optBoolean("thought", false)
                        val chunkText = partCopy.optString("text")
                        if (isThought) {
                            updatePhase("Thinking…")
                        } else if (chunkText.isNotEmpty()) {
                            updatePhase("Drafting edit…")
                            textBuilder.append(chunkText)
                        }
                        val prev = rawParts.lastOrNull()
                        if (prev != null &&
                            isMergeableTextPart(prev) &&
                            isMergeableTextPart(partCopy) &&
                            prev.optBoolean("thought", false) == isThought &&
                            !prev.has("thoughtSignature")
                        ) {
                            prev.put("text", prev.optString("text") + chunkText)
                            if (partCopy.has("thoughtSignature")) {
                                prev.put("thoughtSignature", partCopy.get("thoughtSignature"))
                            }
                        } else {
                            rawParts.add(partCopy)
                        }
                    } else {
                        rawParts.add(partCopy)
                    }
                }
            }

            fun build(): AiLlmResponse {
                if (!sawCandidate) {
                    val detail = blockReason?.let { " (blocked: $it)" }.orEmpty()
                    throw AiClientException(null, "Gemini returned no response candidates$detail.")
                }
                if (rawParts.isEmpty() && (finishReason == "SAFETY" || finishReason == "RECITATION")) {
                    throw AiClientException(null, "Response blocked by Gemini safety filter ($finishReason).")
                }
                val rawJson = if (rawParts.isNotEmpty()) {
                    JSONArray().apply { rawParts.forEach { put(it) } }.toString()
                } else {
                    null
                }
                return AiLlmResponse(
                    text = textBuilder.toString().trim(),
                    toolCalls = calls,
                    finishReason = finishReason,
                    rawModelPartsJson = rawJson,
                )
            }
        }

        fun buildOpenAiRequestBody(
            modelId: String,
            systemPrompt: String,
            messages: List<AiLlmMessage>,
            tools: List<McpToolSpec>,
            maxOutputTokens: Int? = null,
        ): JSONObject {
            val outMessages = JSONArray()
            if (systemPrompt.isNotBlank()) {
                outMessages.put(
                    JSONObject()
                        .put("role", "system")
                        .put("content", systemPrompt),
                )
            }

            for (msg in messages) {
                when (msg) {
                    is AiLlmMessage.User -> {
                        if (msg.imagePngBase64.isNullOrBlank()) {
                            outMessages.put(
                                JSONObject()
                                    .put("role", "user")
                                    .put("content", msg.text),
                            )
                        } else {
                            val blocks = JSONArray()
                                .put(JSONObject().put("type", "text").put("text", msg.text))
                                .put(
                                    JSONObject()
                                        .put("type", "image_url")
                                        .put(
                                            "image_url",
                                            JSONObject().put("url", "data:image/png;base64,${msg.imagePngBase64}"),
                                        ),
                                )
                            outMessages.put(JSONObject().put("role", "user").put("content", blocks))
                        }
                    }

                    is AiLlmMessage.Assistant -> {
                        val assistantObj = JSONObject()
                            .put("role", "assistant")
                            .put("content", if (msg.text.isNotBlank()) msg.text else JSONObject.NULL)
                        if (msg.toolCalls.isNotEmpty()) {
                            val tcArr = JSONArray()
                            for (call in msg.toolCalls) {
                                tcArr.put(
                                    JSONObject()
                                        .put("id", call.id)
                                        .put("type", "function")
                                        .put(
                                            "function",
                                            JSONObject()
                                                .put("name", call.name)
                                                .put("arguments", call.arguments.toString()),
                                        ),
                                )
                            }
                            assistantObj.put("tool_calls", tcArr)
                        }
                        outMessages.put(assistantObj)
                    }

                    is AiLlmMessage.ToolResults -> {
                        for (res in msg.results) {
                            outMessages.put(
                                JSONObject()
                                    .put("role", "tool")
                                    .put("tool_call_id", res.callId)
                                    .put("content", res.resultJson.toString()),
                            )
                        }
                        val visualResults = msg.results.filter { !it.imagePngBase64.isNullOrBlank() }
                        for (visual in visualResults) {
                            val blocks = JSONArray()
                                .put(
                                    JSONObject()
                                        .put("type", "text")
                                        .put(
                                            "text",
                                            "Rendered frame from ${visual.name} for visual QA inspection:",
                                        ),
                                )
                                .put(
                                    JSONObject()
                                        .put("type", "image_url")
                                        .put(
                                            "image_url",
                                            JSONObject().put("url", "data:image/png;base64,${visual.imagePngBase64}"),
                                        ),
                                )
                            outMessages.put(JSONObject().put("role", "user").put("content", blocks))
                        }
                    }
                }
            }

            return JSONObject().apply {
                put("model", modelId)
                put("messages", outMessages)
                if (tools.isNotEmpty()) {
                    val toolDefs = JSONArray()
                    for (spec in tools) {
                        toolDefs.put(
                            JSONObject()
                                .put("type", "function")
                                .put(
                                    "function",
                                    JSONObject()
                                        .put("name", spec.name)
                                        .put("description", spec.description)
                                        .put("parameters", spec.inputSchema),
                                ),
                        )
                    }
                    put("tools", toolDefs)
                }
                if (maxOutputTokens != null) {
                    put("max_tokens", maxOutputTokens)
                }
            }
        }

        fun parseOpenAiResponse(root: JSONObject): AiLlmResponse {
            val choices = root.optJSONArray("choices")
            if (choices == null || choices.length() == 0) {
                throw AiClientException(null, "Provider returned no choices.")
            }
            val first = choices.optJSONObject(0)
                ?: throw AiClientException(null, "Provider returned an empty choice.")
            val finishReason = first.optString("finish_reason").takeIf { it.isNotBlank() }
            val message = first.optJSONObject("message")
                ?: return AiLlmResponse(text = "", toolCalls = emptyList(), finishReason = finishReason)

            val text = extractOpenAiText(message.opt("content"))
            val calls = ArrayList<AiToolCall>()
            val toolCalls = message.optJSONArray("tool_calls")
            if (toolCalls != null) {
                for (i in 0 until toolCalls.length()) {
                    val tc = toolCalls.optJSONObject(i) ?: continue
                    val fn = tc.optJSONObject("function") ?: continue
                    val name = fn.optString("name").trim()
                    if (name.isEmpty()) continue
                    val callId = tc.optString("id").takeIf { it.isNotBlank() } ?: "call_${i}_$name"
                    val rawArgs = fn.opt("arguments")
                    val args = if (rawArgs is JSONObject) {
                        rawArgs
                    } else if (rawArgs is String) {
                        runCatching {
                            val trimmed = rawArgs.trim()
                            if (trimmed.isEmpty()) JSONObject() else JSONObject(trimmed)
                        }.getOrElse { JSONObject() }
                    } else {
                        JSONObject()
                    }
                    calls.add(AiToolCall(id = callId, name = name, arguments = args))
                }
            }

            return AiLlmResponse(text = text, toolCalls = calls, finishReason = finishReason)
        }

        private fun extractOpenAiText(content: Any?): String = when (content) {
            is String -> content.trim()
            is JSONArray -> {
                val sb = StringBuilder()
                for (i in 0 until content.length()) {
                    val item = content.optJSONObject(i) ?: continue
                    val t = item.optString("text")
                    if (t.isNotEmpty()) {
                        if (sb.isNotEmpty()) sb.append('\n')
                        sb.append(t)
                    }
                }
                sb.toString().trim()
            }
            else -> ""
        }

        private fun extractErrorSnippet(responseBody: String): String? {
            val trimmed = responseBody.trim()
            if (trimmed.isEmpty()) return null
            val rawDetail = runCatching {
                val obj = when {
                    trimmed.startsWith("[") -> JSONArray(trimmed).optJSONObject(0)
                    else -> JSONObject(trimmed)
                }
                obj?.optJSONObject("error")?.optString("message")?.takeIf { it.isNotBlank() }
                    ?: obj?.optString("message")?.takeIf { it.isNotBlank() }
            }.getOrNull() ?: return null
            val singleLine = rawDetail.replace(Regex("\\s+"), " ").trim()
            return if (singleLine.length > 180) "${singleLine.take(177)}..." else singleLine
        }

        fun mapHttpError(statusCode: Int, responseBody: String, provider: AiProvider): String {
            val apiDetail = extractErrorSnippet(responseBody)
            val detailSuffix = apiDetail?.let { " ($it)" }.orEmpty()

            return when (statusCode) {
                400 -> if (apiDetail != null) "Bad request (400): $apiDetail" else "Bad request (400) sent to ${provider.displayName}."
                401, 403 -> "Invalid or unauthorized API key ($statusCode). Check your ${provider.displayName} API key in Settings.$detailSuffix"
                404 -> "Model or endpoint not found (404). Verify your model ID and base URL.$detailSuffix"
                429 -> "Rate limit or quota exceeded (429). Wait a moment and try again.$detailSuffix"
                in 500..599 -> "${provider.displayName} server error ($statusCode). Please try again.$detailSuffix"
                else -> if (apiDetail != null) "Request failed ($statusCode): $apiDetail" else "Request failed with HTTP $statusCode."
            }
        }
    }
}
