package app.absentmotion.ai

import app.absentmotion.mcp.McpToolSpec
import kotlinx.coroutines.CancellationException
import org.json.JSONArray
import org.json.JSONObject
import java.io.BufferedReader
import java.io.IOException
import java.io.InputStream
import java.io.StringReader
import java.net.HttpURLConnection
import java.net.SocketTimeoutException
import java.net.URL
import java.net.URLEncoder
import java.net.UnknownHostException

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
) : Exception(message, cause)

interface AiLlmClient {
    fun generateTurn(
        config: AiCopilotConfig,
        systemPrompt: String,
        messages: List<AiLlmMessage>,
        tools: List<McpToolSpec>,
        onCancelHook: ((() -> Unit) -> Unit)? = null,
    ): AiLlmResponse

    fun testConnection(
        config: AiCopilotConfig,
        onCancelHook: ((() -> Unit) -> Unit)? = null,
    ): AiLlmResponse = generateTurn(
        config = config,
        systemPrompt = "You are verifying connectivity. Reply briefly with OK.",
        messages = listOf(AiLlmMessage.User("Reply with OK.")),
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
    ): AiLlmResponse = when (config.provider) {
        AiProvider.GEMINI -> callGeminiStream(config, systemPrompt, messages, tools, onCancelHook)
        AiProvider.OPENAI_COMPATIBLE -> callOpenAi(config, systemPrompt, messages, tools, onCancelHook, readTimeoutMs)
    }

    override fun testConnection(
        config: AiCopilotConfig,
        onCancelHook: ((() -> Unit) -> Unit)?,
    ): AiLlmResponse = when (config.provider) {
        AiProvider.GEMINI -> callGeminiUnary(
            config = config,
            systemPrompt = "You are verifying connectivity. Reply briefly with OK.",
            messages = listOf(AiLlmMessage.User("Reply with OK.")),
            tools = emptyList(),
            onCancelHook = onCancelHook,
            effectiveReadTimeoutMs = TEST_READ_TIMEOUT_MS,
        )
        AiProvider.OPENAI_COMPATIBLE -> callOpenAi(
            config = config,
            systemPrompt = "You are verifying connectivity. Reply briefly with OK.",
            messages = listOf(AiLlmMessage.User("Reply with OK.")),
            tools = emptyList(),
            onCancelHook = onCancelHook,
            effectiveReadTimeoutMs = TEST_READ_TIMEOUT_MS,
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
    ): AiLlmResponse {
        val modelSegment = geminiModelSegment(config)
        val endpoint = "${config.effectiveBaseUrl}/models/$modelSegment:streamGenerateContent?alt=sse"
        val payload = buildGeminiRequestBody(systemPrompt, messages, tools)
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
        )
    }

    private fun callGeminiUnary(
        config: AiCopilotConfig,
        systemPrompt: String,
        messages: List<AiLlmMessage>,
        tools: List<McpToolSpec>,
        onCancelHook: ((() -> Unit) -> Unit)?,
        effectiveReadTimeoutMs: Int,
    ): AiLlmResponse {
        val modelSegment = geminiModelSegment(config)
        val endpoint = "${config.effectiveBaseUrl}/models/$modelSegment:generateContent"
        val payload = buildGeminiRequestBody(systemPrompt, messages, tools)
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
    ): AiLlmResponse {
        val endpoint = "${config.effectiveBaseUrl}/chat/completions"
        val cleanModel = AiCopilotConfig.normalizeModelId(config.effectiveModelId)
        val payload = buildOpenAiRequestBody(cleanModel, systemPrompt, messages, tools)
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
    ) { connection, status ->
        val stream: InputStream? = connection.inputStream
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
    ): AiLlmResponse = executeHttpRequest(
        url = url,
        method = "POST",
        headers = headers,
        body = body,
        provider = provider,
        onCancelHook = onCancelHook,
        effectiveReadTimeoutMs = effectiveReadTimeoutMs,
    ) { connection, _ ->
        val stream: InputStream? = connection.inputStream
        val safeStream = stream
            ?: throw AiClientException(null, "Empty response stream from ${provider.displayName}.")
        safeStream.bufferedReader(Charsets.UTF_8).use { reader ->
            parseGeminiStream(reader)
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
        onSuccess: (HttpURLConnection, Int) -> T,
    ): T {
        var conn: HttpURLConnection? = null
        try {
            val connection = (URL(url).openConnection() as HttpURLConnection).apply {
                requestMethod = method
                connectTimeout = connectTimeoutMs
                readTimeout = effectiveReadTimeoutMs
                if (body != null) {
                    doOutput = true
                }
                headers.forEach { (k, v) -> setRequestProperty(k, v) }
            }
            conn = connection
            onCancelHook?.invoke { runCatching { connection.disconnect() } }

            if (body != null) {
                connection.outputStream.use { out ->
                    out.write(body.toByteArray(Charsets.UTF_8))
                }
            }

            val status = connection.responseCode
            if (status !in 200..299) {
                val rawErr = connection.errorStream?.bufferedReader(Charsets.UTF_8)?.use { it.readText() }.orEmpty()
                throw AiClientException(status, mapHttpError(status, rawErr, provider))
            }

            return onSuccess(connection, status)
        } catch (e: CancellationException) {
            throw e
        } catch (e: AiClientException) {
            throw e
        } catch (e: UnknownHostException) {
            throw AiClientException(null, "Network offline or host unreachable (${provider.displayName}).", e)
        } catch (e: SocketTimeoutException) {
            throw AiClientException(null, "Request timed out waiting for ${provider.displayName}.", e)
        } catch (e: IOException) {
            if (Thread.currentThread().isInterrupted) {
                throw CancellationException("Request cancelled")
            }
            throw AiClientException(null, "Network error (${provider.displayName}): ${e.message ?: "connection failed"}", e)
        } finally {
            onCancelHook?.invoke {}
            runCatching { conn?.disconnect() }
        }
    }

    companion object {
        const val DEFAULT_CONNECT_TIMEOUT_MS = 25_000
        const val DEFAULT_READ_TIMEOUT_MS = 180_000
        const val TEST_READ_TIMEOUT_MS = 30_000

        fun buildGeminiRequestBody(
            systemPrompt: String,
            messages: List<AiLlmMessage>,
            tools: List<McpToolSpec>,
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

        fun parseGeminiSseResponse(rawBody: String): AiLlmResponse =
            BufferedReader(StringReader(rawBody)).use { parseGeminiStream(it) }

        fun parseGeminiStream(reader: BufferedReader): AiLlmResponse {
            val acc = GeminiStreamAccumulator()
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
                    throw AiClientException(code, mapHttpError(code ?: 400, raw, AiProvider.GEMINI))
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
                if (clean.isNotEmpty()) {
                    out.add(clean)
                }
            }
            return out.toList()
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

        private class GeminiStreamAccumulator {
            private val rawParts = ArrayList<JSONObject>()
            private val textBuilder = StringBuilder()
            private val calls = ArrayList<AiToolCall>()
            private var finishReason: String? = null
            private var sawCandidate = false
            private var blockReason: String? = null

            fun acceptChunk(root: JSONObject) {
                if (root.has("error")) {
                    val code = root.optJSONObject("error")?.optInt("code", 0)?.takeIf { it > 0 }
                    throw AiClientException(code, mapHttpError(code ?: 400, root.toString(), AiProvider.GEMINI))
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
                        if (!isThought && chunkText.isNotEmpty()) {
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
