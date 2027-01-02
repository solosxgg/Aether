package app.absentmotion.ai

import app.absentmotion.account.AccountCipher
import app.absentmotion.account.AesGcmAccountCipher
import app.absentmotion.mcp.McpContent
import app.absentmotion.mcp.McpHeadlessSession
import app.absentmotion.mcp.McpSceneExecutor
import app.absentmotion.mcp.McpToolRegistry
import app.absentmotion.mcp.McpToolResult
import app.absentmotion.mcp.McpToolSpec
import app.absentmotion.model.Scene
import app.absentmotion.model.SelectionMode
import app.absentmotion.model.content
import app.absentmotion.model.selectiveFillSlots
import com.sun.net.httpserver.HttpServer
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.runBlocking
import org.json.JSONArray
import org.json.JSONObject
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.File
import java.net.InetSocketAddress
import java.net.ServerSocket
import java.util.concurrent.CountDownLatch
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicInteger
import javax.crypto.KeyGenerator

class AiCopilotTest {
    @get:Rule val tmp = TemporaryFolder()

    private fun testCipher(): AccountCipher {
        val gen = KeyGenerator.getInstance("AES").apply { init(256) }
        return AesGcmAccountCipher(gen.generateKey())
    }

    private fun createEngine(
        llmClient: AiLlmClient,
        storage: AiCopilotStorage? = null,
    ): Pair<McpHeadlessSession, AiCopilotEngine> {
        val session = McpHeadlessSession(
            initialScene = Scene.create("Copilot Test", 1080, 1920, 30, 0xFF10131A.toInt()),
        )
        val executor = McpSceneExecutor(session = session)
        val registry = McpToolRegistry(executor = executor)
        val engine = AiCopilotEngine(
            toolRegistry = registry,
            storage = storage,
            llmClient = llmClient,
            ioDispatcher = Dispatchers.IO,
        )
        return session to engine
    }

    @Test
    fun encryptedConfigStorageRoundTripsBothProviders() {
        val dir = tmp.newFolder("copilot")
        val cipher = testCipher()
        val storage = AiCopilotStorage.inDir(dir, cipher)

        // Missing file loads defaults
        val initial = storage.load()
        assertEquals(AiProvider.GEMINI, initial.provider)
        assertFalse(initial.isConfigured)
        assertEquals("gemini-2.5-flash", initial.effectiveModelId)
        assertEquals(AiThinkingMode.FAST, initial.thinkingMode)

        // Legacy JSON without thinkingMode defaults cleanly to FAST
        val legacyParsed = AiCopilotConfig.fromJson(
            JSONObject()
                .put("provider", "gemini")
                .put("apiKey", "legacy-key")
                .put("modelId", "gemini-4-hydrogen"),
        )
        assertEquals(AiThinkingMode.FAST, legacyParsed.thinkingMode)

        // Gemini round-trip
        val geminiCfg = AiCopilotConfig(
            provider = AiProvider.GEMINI,
            apiKey = "gm-test-key-123",
            modelId = "gemini-2.5-pro",
            maxToolSteps = 15,
            autoVisualQa = false,
            thinkingMode = AiThinkingMode.BALANCED,
        )
        storage.save(geminiCfg)
        val loadedGemini = storage.load()
        assertEquals(geminiCfg, loadedGemini)
        assertTrue(loadedGemini.isConfigured)
        assertEquals("https://generativelanguage.googleapis.com/v1beta", loadedGemini.effectiveBaseUrl)

        // Raw file on disk must not expose plaintext API key
        val rawDiskText = File(dir, AiCopilotStorage.FILE_NAME).readText(Charsets.ISO_8859_1)
        assertFalse(rawDiskText.contains("gm-test-key-123"))

        // OpenAI-compatible round-trip
        val openAiCfg = AiCopilotConfig(
            provider = AiProvider.OPENAI_COMPATIBLE,
            apiKey = "sk-test-openai-456",
            modelId = "gpt-4o-mini",
            customBaseUrl = "https://openrouter.ai/api/v1/",
            maxToolSteps = 8,
            autoVisualQa = true,
        )
        storage.save(openAiCfg)
        val loadedOpenAi = storage.load()
        assertEquals(openAiCfg, loadedOpenAi)
        assertEquals("https://openrouter.ai/api/v1", loadedOpenAi.effectiveBaseUrl)

        // Corrupt ciphertext safely falls back to defaults
        File(dir, AiCopilotStorage.FILE_NAME).writeBytes(byteArrayOf(1, 2, 3, 4, 5))
        assertFalse(storage.load().isConfigured)

        storage.clear()
        assertFalse(File(dir, AiCopilotStorage.FILE_NAME).exists())
    }

    @Test
    fun geminiSchemaSanitizerStripsUnsupportedKeywordsRecursively() {
        val rawSchema = JSONObject()
            .put("\$schema", "https://json-schema.org/draft/2020-12/schema")
            .put("type", "object")
            .put("additionalProperties", false)
            .put(
                "properties",
                JSONObject()
                    .put(
                        "title",
                        JSONObject()
                            .put("type", "string")
                            .put("description", "Layer label")
                            .put("default", "Untitled")
                            .put("minLength", 1),
                    )
                    .put(
                        "items",
                        JSONObject()
                            .put("type", "array")
                            .put(
                                "items",
                                JSONObject()
                                    .put("type", "object")
                                    .put("additionalProperties", false)
                                    .put(
                                        "properties",
                                        JSONObject()
                                            .put("score", JSONObject().put("type", "number").put("minimum", 0).put("maximum", 1))
                                            .put("any", JSONObject().put("description", "Untyped value")),
                                    )
                                    .put("required", JSONArray().put("score")),
                            ),
                    ),
            )
            .put("required", JSONArray().put("title").put("nonexistent"))

        val cleaned = GeminiSchemaSanitizer.sanitize(rawSchema)
        val dumped = cleaned.toString()
        assertFalse(dumped.contains("additionalProperties"))
        assertFalse(dumped.contains("\$schema"))
        assertFalse(dumped.contains("\"default\""))
        assertFalse(dumped.contains("minLength"))
        assertFalse(dumped.contains("minimum"))

        val props = cleaned.getJSONObject("properties")
        assertTrue(props.has("title"))
        assertEquals("Layer label", props.getJSONObject("title").getString("description"))
        val nestedProps = props.getJSONObject("items").getJSONObject("items").getJSONObject("properties")
        assertTrue(nestedProps.has("score"))
        assertEquals("string", nestedProps.getJSONObject("any").getString("type"))

        val required = cleaned.getJSONArray("required")
        assertEquals(1, required.length())
        assertEquals("title", required.getString(0))

        // Verify all 30 real McpToolRegistry specs sanitize cleanly
        val session = McpHeadlessSession()
        val registry = McpToolRegistry(McpSceneExecutor(session))
        val body = HttpAiLlmClient.buildGeminiRequestBody(
            systemPrompt = "System",
            messages = listOf(AiLlmMessage.User("Hi")),
            tools = registry.listTools(),
        )
        val declarations = body.getJSONArray("tools").getJSONObject(0).getJSONArray("functionDeclarations")
        assertEquals(registry.listTools().size, declarations.length())
        assertFalse(declarations.toString().contains("additionalProperties"))
    }

    @Test
    fun requestBuildersAttachVisualQaImagesForGeminiAndOpenAi() {
        val toolResult = AiToolExecutionResult(
            callId = "call_1",
            name = "render_frame",
            resultJson = JSONObject().put("timeMs", 500),
            isError = false,
            imagePngBase64 = "iVBORw0KGgo=",
        )
        val messages = listOf(
            AiLlmMessage.User("Inspect frame"),
            AiLlmMessage.Assistant("", listOf(AiToolCall("call_1", "render_frame", JSONObject().put("timeMs", 500)))),
            AiLlmMessage.ToolResults(listOf(toolResult)),
        )

        val geminiReq = HttpAiLlmClient.buildGeminiRequestBody("sys", messages, emptyList())
        val toolTurnParts = geminiReq.getJSONArray("contents").getJSONObject(2).getJSONArray("parts")
        var foundFnResp = false
        var foundInlinePng = false
        for (i in 0 until toolTurnParts.length()) {
            val part = toolTurnParts.getJSONObject(i)
            if (part.has("functionResponse")) foundFnResp = true
            if (part.has("inlineData")) {
                foundInlinePng = part.getJSONObject("inlineData").getString("mimeType") == "image/png" &&
                    part.getJSONObject("inlineData").getString("data") == "iVBORw0KGgo="
            }
        }
        assertTrue(foundFnResp)
        assertTrue(foundInlinePng)

        val openAiReq = HttpAiLlmClient.buildOpenAiRequestBody("gpt-4o-mini", "sys", messages, emptyList())
        val outMsgs = openAiReq.getJSONArray("messages")
        // system + user + assistant + tool + follow-up user image_url
        assertEquals(5, outMsgs.length())
        assertEquals("tool", outMsgs.getJSONObject(3).getString("role"))
        val qaUserMsg = outMsgs.getJSONObject(4)
        assertEquals("user", qaUserMsg.getString("role"))
        val imageBlock = qaUserMsg.getJSONArray("content").getJSONObject(1)
        assertEquals("image_url", imageBlock.getString("type"))
        assertEquals("data:image/png;base64,iVBORw0KGgo=", imageBlock.getJSONObject("image_url").getString("url"))
    }

    @Test
    fun multiStepToolLoopExecutesBatchEditSelectiveFillRenderFrameAndUndo() = runBlocking {
        val dir = tmp.newFolder("copilot_loop")
        val storage = AiCopilotStorage.inDir(dir, testCipher())
        storage.save(AiCopilotConfig(provider = AiProvider.GEMINI, apiKey = "test-key", modelId = "gemini-2.5-flash"))

        val observedMessages = ArrayList<List<AiLlmMessage>>()
        var turn = 0
        val fakeClient = object : AiLlmClient {
            override fun generateTurn(
                config: AiCopilotConfig,
                systemPrompt: String,
                messages: List<AiLlmMessage>,
                tools: List<McpToolSpec>,
                onCancelHook: ((() -> Unit) -> Unit)?,
            ): AiLlmResponse {
                observedMessages.add(messages.toList())
                turn++
                return when (turn) {
                    1 -> {
                        val batchArgs = JSONObject().put(
                            "operations",
                            JSONArray()
                                .put(
                                    JSONObject()
                                        .put("tool", "add_layer")
                                        .put(
                                            "arguments",
                                            JSONObject()
                                                .put("type", "text")
                                                .put("label", "Lyric")
                                                .put("text", "ਸਤਿ ਸ੍ਰੀ ਅਕਾਲ")
                                                .put("startMs", 0)
                                                .put("endMs", 4000)
                                                .put("colorHex", "#FFFFFFFF"),
                                        ),
                                )
                                .put(
                                    JSONObject()
                                        .put("tool", "set_selective_text_fill")
                                        .put(
                                            "arguments",
                                            JSONObject()
                                                .put("layerId", 1L)
                                                .put(
                                                    "slots",
                                                    JSONArray().put(
                                                        JSONObject()
                                                            .put("mode", "word")
                                                            .put("wordIndex", 1)
                                                            .put("colorHex", "#FFFFD65C"),
                                                    ),
                                                ),
                                        ),
                                ),
                        )
                        AiLlmResponse(
                            text = "",
                            toolCalls = listOf(AiToolCall("c1", "batch_edit", batchArgs)),
                        )
                    }
                    2 -> AiLlmResponse(
                        text = "",
                        toolCalls = listOf(AiToolCall("c2", "render_frame", JSONObject().put("timeMs", 500).put("maxWidth", 320))),
                    )
                    else -> AiLlmResponse(
                        text = "Added Gurmukhi lyric layer and highlighted word #2 in gold.",
                        toolCalls = emptyList(),
                    )
                }
            }
        }

        val (session, engine) = createEngine(fakeClient, storage)
        try {
            val job = engine.sendMessage("Add Punjabi text and highlight the second word")!!
            job.join()

            val ui = engine.state.value
            assertFalse(ui.isGenerating)
            assertEquals(2, ui.messages.size) // USER + ASSISTANT
            val assistantMsg = ui.messages[1]
            assertEquals(AiMessageRole.ASSISTANT, assistantMsg.role)
            assertTrue(assistantMsg.didMutateScene)
            assertEquals(2, assistantMsg.toolEvents.size)
            assertEquals("batch_edit", assistantMsg.toolEvents[0].toolName)
            assertTrue(assistantMsg.toolEvents[0].success)
            assertEquals("render_frame", assistantMsg.toolEvents[1].toolName)
            assertNotNull(assistantMsg.toolEvents[1].previewPngBytes)
            assertTrue(assistantMsg.toolEvents[1].previewPngBytes!!.size > 16)

            // Verify turn 3 received the rendered PNG base64 in ToolResults
            val turn3ToolResults = observedMessages[2].filterIsInstance<AiLlmMessage.ToolResults>().last()
            assertFalse(turn3ToolResults.results.first().imagePngBase64.isNullOrBlank())

            // Verify scene actually mutated cleanly
            assertEquals(1, session.currentScene.layers.size)
            val layer = session.currentScene.layers.first()
            assertEquals("ਸਤਿ ਸ੍ਰੀ ਅਕਾਲ", layer.content)
            assertEquals(1, layer.selectiveFillSlots.size)
            assertEquals(SelectionMode.WORD, layer.selectiveFillSlots.first().mode)

            // Verify single-step Undo reverts the AI turn
            engine.undoLastAiTurn()!!.join()
            assertEquals(0, session.currentScene.layers.size)
            assertTrue(engine.state.value.messages[1].isUndone)
        } finally {
            engine.shutdown()
        }
    }

    @Test
    fun stopGenerationCancelsActiveRequestAndMapsHttpErrorsCleanly() = runBlocking {
        val enteredCall = CountDownLatch(1)
        val cancelHookFired = CountDownLatch(1)

        val blockingClient = object : AiLlmClient {
            override fun generateTurn(
                config: AiCopilotConfig,
                systemPrompt: String,
                messages: List<AiLlmMessage>,
                tools: List<McpToolSpec>,
                onCancelHook: ((() -> Unit) -> Unit)?,
            ): AiLlmResponse {
                onCancelHook?.invoke { cancelHookFired.countDown() }
                enteredCall.countDown()
                try {
                    Thread.sleep(5_000)
                } catch (_: InterruptedException) {
                    throw CancellationException("Interrupted")
                }
                throw CancellationException("Cancelled")
            }
        }

        val dir = tmp.newFolder("copilot_cancel")
        val storage = AiCopilotStorage.inDir(dir, testCipher())
        storage.save(AiCopilotConfig(provider = AiProvider.GEMINI, apiKey = "k-cancel"))
        val (_, engine) = createEngine(blockingClient, storage)
        try {
            val job = engine.sendMessage("Do something slow")!!
            assertTrue(enteredCall.await(3, TimeUnit.SECONDS))
            engine.stopGeneration()
            assertTrue(cancelHookFired.await(3, TimeUnit.SECONDS))
            job.join()
            assertFalse(engine.state.value.isGenerating)
            assertEquals(AiMessageRole.ASSISTANT, engine.state.value.messages.last().role)
        } finally {
            engine.shutdown()
        }

        // Error mapping checks
        val err401 = HttpAiLlmClient.mapHttpError(401, "", AiProvider.GEMINI)
        val err429 = HttpAiLlmClient.mapHttpError(429, "", AiProvider.OPENAI_COMPATIBLE)
        val err404 = HttpAiLlmClient.mapHttpError(404, "", AiProvider.GEMINI)
        assertTrue(err401.contains("401"))
        assertTrue(err429.contains("429"))
        assertTrue(err404.contains("404"))

        // Error surfacing in AiCopilotEngine
        val failingClient = object : AiLlmClient {
            override fun generateTurn(
                config: AiCopilotConfig,
                systemPrompt: String,
                messages: List<AiLlmMessage>,
                tools: List<McpToolSpec>,
                onCancelHook: ((() -> Unit) -> Unit)?,
            ): AiLlmResponse {
                throw AiClientException(401, err401)
            }
        }
        val (_, errEngine) = createEngine(failingClient, storage)
        try {
            errEngine.sendMessage("Trigger 401")!!.join()
            val last = errEngine.state.value.messages.last()
            assertEquals(AiMessageRole.ERROR, last.role)
            assertTrue(last.text.contains("401"))
            assertNull(errEngine.state.value.statusText)
        } finally {
            errEngine.shutdown()
        }
    }

    @Test
    fun sseStreamingParsesChunksSkipsThoughtsAndPreservesThoughtSignature() {
        val ssePayload = buildString {
            appendLine("data: {\"candidates\":[{\"content\":{\"parts\":[{\"text\":\"Thinking step 1 \",\"thought\":true}],\"role\":\"model\"}}]}")
            appendLine()
            appendLine("data: {\"candidates\":[{\"content\":{\"parts\":[{\"text\":\"step 2\",\"thought\":true,\"thoughtSignature\":\"sig-thought\"}],\"role\":\"model\"}}]}")
            appendLine()
            appendLine("data: {\"candidates\":[{\"content\":{\"parts\":[{\"text\":\"Hello \"}],\"role\":\"model\"}}]}")
            appendLine()
            appendLine("data: {\"candidates\":[{\"content\":{\"parts\":[{\"text\":\"world!\"}],\"role\":\"model\"}}]}")
            appendLine()
            appendLine("data: {\"candidates\":[{\"content\":{\"parts\":[{\"functionCall\":{\"name\":\"get_project_state\",\"args\":{}},\"thoughtSignature\":\"sig-fc-1\"}],\"role\":\"model\"},\"finishReason\":\"STOP\"}]}")
            appendLine()
            appendLine("data: {\"usageMetadata\":{\"totalTokenCount\":42}}")
            appendLine()
        }

        val parsed = HttpAiLlmClient.parseGeminiSseResponse(ssePayload)
        assertEquals("Hello world!", parsed.text)
        assertEquals("STOP", parsed.finishReason)
        assertEquals(1, parsed.toolCalls.size)
        assertEquals("get_project_state", parsed.toolCalls[0].name)
        assertEquals("sig-fc-1", parsed.toolCalls[0].thoughtSignature)
        assertNotNull(parsed.rawModelPartsJson)

        val rebuiltBody = HttpAiLlmClient.buildGeminiRequestBody(
            systemPrompt = "sys",
            messages = listOf(
                AiLlmMessage.User("Inspect scene"),
                AiLlmMessage.Assistant(parsed.text, parsed.toolCalls, parsed.rawModelPartsJson),
                AiLlmMessage.ToolResults(
                    listOf(
                        AiToolExecutionResult(
                            callId = parsed.toolCalls[0].id,
                            name = "get_project_state",
                            resultJson = JSONObject().put("ok", true),
                        ),
                    ),
                ),
            ),
            tools = emptyList(),
        )
        val modelParts = rebuiltBody.getJSONArray("contents").getJSONObject(1).getJSONArray("parts")
        assertEquals(3, modelParts.length())
        assertTrue(modelParts.getJSONObject(0).optBoolean("thought", false))
        assertEquals("Thinking step 1 step 2", modelParts.getJSONObject(0).getString("text"))
        assertEquals("sig-thought", modelParts.getJSONObject(0).getString("thoughtSignature"))
        assertEquals("Hello world!", modelParts.getJSONObject(1).getString("text"))
        assertEquals("sig-fc-1", modelParts.getJSONObject(2).getString("thoughtSignature"))

        // Non-SSE JSON object fallback
        val plainJson = JSONObject().put(
            "candidates",
            JSONArray().put(
                JSONObject()
                    .put("finishReason", "STOP")
                    .put(
                        "content",
                        JSONObject().put(
                            "parts",
                            JSONArray()
                                .put(JSONObject().put("text", "internal").put("thought", true))
                                .put(
                                    JSONObject()
                                        .put("functionCall", JSONObject().put("name", "undo").put("args", JSONObject()))
                                        .put("thoughtSignature", "sig-unary"),
                                ),
                        ),
                    ),
            ),
        ).toString()
        val unaryParsed = HttpAiLlmClient.parseGeminiSseResponse(plainJson)
        assertEquals("", unaryParsed.text)
        assertEquals(1, unaryParsed.toolCalls.size)
        assertEquals("sig-unary", unaryParsed.toolCalls[0].thoughtSignature)
        assertNotNull(unaryParsed.rawModelPartsJson)

        // Non-SSE JSON array fallback
        val arrayFallback = JSONArray()
            .put(
                JSONObject().put(
                    "candidates",
                    JSONArray().put(
                        JSONObject().put(
                            "content",
                            JSONObject().put("parts", JSONArray().put(JSONObject().put("text", "Part A "))),
                        ),
                    ),
                ),
            )
            .put(
                JSONObject().put(
                    "candidates",
                    JSONArray().put(
                        JSONObject()
                            .put("finishReason", "STOP")
                            .put(
                                "content",
                                JSONObject().put("parts", JSONArray().put(JSONObject().put("text", "Part B"))),
                            ),
                    ),
                ),
            )
            .toString()
        val arrayParsed = HttpAiLlmClient.parseGeminiSseResponse(arrayFallback)
        assertEquals("Part A Part B", arrayParsed.text)
    }

    @Test
    fun multiStepToolLoopPreservesRawPartsAndThoughtSignatureAcrossTurns() = runBlocking {
        val dir = tmp.newFolder("copilot_sig")
        val storage = AiCopilotStorage.inDir(dir, testCipher())
        storage.save(AiCopilotConfig(provider = AiProvider.GEMINI, apiKey = "test-key", modelId = "models/gemini-4-hydrogen"))
        assertEquals("gemini-4-hydrogen", storage.load().effectiveModelId)

        val observedMessages = ArrayList<List<AiLlmMessage>>()
        var turn = 0
        val fakeClient = object : AiLlmClient {
            override fun generateTurn(
                config: AiCopilotConfig,
                systemPrompt: String,
                messages: List<AiLlmMessage>,
                tools: List<McpToolSpec>,
                onCancelHook: ((() -> Unit) -> Unit)?,
            ): AiLlmResponse {
                observedMessages.add(messages.toList())
                turn++
                return if (turn == 1) {
                    val sse = "data: {\"candidates\":[{\"content\":{\"parts\":[{\"text\":\"plan\",\"thought\":true,\"thoughtSignature\":\"sig-plan\"},{\"functionCall\":{\"name\":\"get_project_state\",\"args\":{}},\"thoughtSignature\":\"sig-call-1\"}]},\"finishReason\":\"STOP\"}]}\n\n"
                    HttpAiLlmClient.parseGeminiSseResponse(sse)
                } else {
                    AiLlmResponse(text = "Scene inspected.", toolCalls = emptyList())
                }
            }
        }

        val (_, engine) = createEngine(fakeClient, storage)
        try {
            engine.sendMessage("Check scene")!!.join()
            assertEquals(2, observedMessages.size)
            val assistantTurn = observedMessages[1].filterIsInstance<AiLlmMessage.Assistant>().single()
            assertNotNull(assistantTurn.rawModelPartsJson)
            val reqBody = HttpAiLlmClient.buildGeminiRequestBody("sys", observedMessages[1], emptyList())
            val modelParts = reqBody.getJSONArray("contents").getJSONObject(1).getJSONArray("parts")
            assertEquals("sig-plan", modelParts.getJSONObject(0).getString("thoughtSignature"))
            assertEquals("sig-call-1", modelParts.getJSONObject(1).getString("thoughtSignature"))
        } finally {
            engine.shutdown()
        }
    }

    @Test
    fun listModelsParsingAndHttpErrorDetailFormatting() {
        assertEquals("gemini-4-hydrogen", AiCopilotConfig.normalizeModelId("  models/gemini-4-hydrogen "))

        val geminiModelsJson = JSONObject().put(
            "models",
            JSONArray()
                .put(
                    JSONObject()
                        .put("name", "models/gemini-2.5-pro")
                        .put("supportedGenerationMethods", JSONArray().put("generateContent")),
                )
                .put(
                    JSONObject()
                        .put("name", "models/gemini-4-hydrogen")
                        .put("supportedGenerationMethods", JSONArray().put("generateContent").put("countTokens")),
                )
                .put(
                    JSONObject()
                        .put("name", "models/text-embedding-004")
                        .put("supportedGenerationMethods", JSONArray().put("embedContent")),
                )
                .put(
                    JSONObject()
                        .put("name", "models/gemini-2.5-flash-tts")
                        .put("supportedGenerationMethods", JSONArray().put("generateContent")),
                )
                .put(
                    JSONObject()
                        .put("name", "models/lyria-realtime-exp")
                        .put("supportedGenerationMethods", JSONArray().put("generateContent")),
                )
                .put(
                    JSONObject()
                        .put("name", "models/gemini-2.5-computer-use-preview")
                        .put("supportedGenerationMethods", JSONArray().put("generateContent")),
                )
                .put(
                    JSONObject()
                        .put("name", "models/imagen-3.0-generate-002")
                        .put("supportedGenerationMethods", JSONArray().put("generateContent")),
                )
                .put(
                    JSONObject()
                        .put("name", "models/veo-2.0-generate-001")
                        .put("supportedGenerationMethods", JSONArray().put("generateContent")),
                )
                .put(
                    JSONObject()
                        .put("name", "models/aqa")
                        .put("supportedGenerationMethods", JSONArray().put("generateContent")),
                )
                .put(
                    JSONObject()
                        .put("name", "models/gemini-robotics-er-1.5-preview")
                        .put("supportedGenerationMethods", JSONArray().put("generateContent")),
                )
                .put(
                    JSONObject()
                        .put("name", "models/gemini-transcribe")
                        .put("supportedGenerationMethods", JSONArray().put("generateContent")),
                )
                .put(
                    JSONObject()
                        .put("name", "models/gemini-2.5-flash")
                        .put("supportedGenerationMethods", JSONArray().put("generateContent")),
                ),
        )
        assertEquals(
            listOf("gemini-4-hydrogen", "gemini-2.5-flash", "gemini-2.5-pro"),
            HttpAiLlmClient.parseGeminiModelsResponse(geminiModelsJson),
        )

        val openAiModelsJson = JSONObject().put(
            "data",
            JSONArray()
                .put(JSONObject().put("id", "gpt-4o-mini"))
                .put(JSONObject().put("id", "gpt-4o")),
        )
        assertEquals(
            listOf("gpt-4o-mini", "gpt-4o"),
            HttpAiLlmClient.parseOpenAiModelsResponse(openAiModelsJson),
        )

        val err400 = HttpAiLlmClient.mapHttpError(
            400,
            "{\"error\":{\"code\":400,\"message\":\"Function call is missing a thought_signature.\"}}",
            AiProvider.GEMINI,
        )
        val err403 = HttpAiLlmClient.mapHttpError(
            403,
            "{\"error\":{\"message\":\"API key not valid\"}}",
            AiProvider.GEMINI,
        )
        val err404 = HttpAiLlmClient.mapHttpError(
            404,
            "{\"error\":{\"message\":\"models/unknown is not found\"}}",
            AiProvider.GEMINI,
        )
        val err429 = HttpAiLlmClient.mapHttpError(
            429,
            "{\"error\":{\"message\":\"Quota exceeded for metric\"}}",
            AiProvider.GEMINI,
        )
        assertTrue(err400.contains("thought_signature"))
        assertTrue(err403.contains("API key not valid"))
        assertTrue(err404.contains("models/unknown is not found"))
        assertTrue(err429.contains("Quota exceeded for metric"))
    }

    @Test
    fun thinkingConfigBudgetsAndHttp400FallbackWorkForStreamAndTestConnection() {
        val fastBody = HttpAiLlmClient.buildGeminiRequestBody(
            systemPrompt = "sys",
            messages = listOf(AiLlmMessage.User("hi")),
            tools = emptyList(),
            thinkingMode = AiThinkingMode.FAST,
        )
        val fastThinking = fastBody.getJSONObject("generationConfig").getJSONObject("thinkingConfig")
        assertTrue(fastThinking.getBoolean("includeThoughts"))
        assertEquals(1024, fastThinking.getInt("thinkingBudget"))

        val balancedBody = HttpAiLlmClient.buildGeminiRequestBody(
            systemPrompt = "sys",
            messages = listOf(AiLlmMessage.User("hi")),
            tools = emptyList(),
            thinkingMode = AiThinkingMode.BALANCED,
        )
        val balancedThinking = balancedBody.getJSONObject("generationConfig").getJSONObject("thinkingConfig")
        assertTrue(balancedThinking.getBoolean("includeThoughts"))
        assertEquals(4096, balancedThinking.getInt("thinkingBudget"))

        val deepBody = HttpAiLlmClient.buildGeminiRequestBody(
            systemPrompt = "sys",
            messages = listOf(AiLlmMessage.User("hi")),
            tools = emptyList(),
            thinkingMode = AiThinkingMode.DEEP,
        )
        val deepThinking = deepBody.getJSONObject("generationConfig").getJSONObject("thinkingConfig")
        assertTrue(deepThinking.getBoolean("includeThoughts"))
        assertFalse(deepThinking.has("thinkingBudget"))

        val offBody = HttpAiLlmClient.buildGeminiRequestBody(
            systemPrompt = "sys",
            messages = listOf(AiLlmMessage.User("hi")),
            tools = emptyList(),
            thinkingMode = AiThinkingMode.OFF,
            maxOutputTokens = 16,
        )
        val offGen = offBody.getJSONObject("generationConfig")
        assertEquals(16, offGen.getInt("maxOutputTokens"))
        val offThinking = offGen.getJSONObject("thinkingConfig")
        assertFalse(offThinking.optBoolean("includeThoughts", false))
        assertEquals(0, offThinking.getInt("thinkingBudget"))

        val streamAttempts = AtomicInteger(0)
        val testAttempts = AtomicInteger(0)
        val observedConnectionHeaders = ArrayList<String>()
        val server = HttpServer.create(InetSocketAddress("127.0.0.1", 0), 0)
        try {
            server.createContext("/v1beta/models/gemini-4-hydrogen:streamGenerateContent") { ex ->
                observedConnectionHeaders.add(ex.requestHeaders.getFirst("Connection").orEmpty())
                val reqBody = ex.requestBody.bufferedReader(Charsets.UTF_8).readText()
                val reqJson = JSONObject(reqBody)
                val attempt = streamAttempts.incrementAndGet()
                if (attempt == 1) {
                    assertTrue(reqJson.getJSONObject("generationConfig").has("thinkingConfig"))
                    val err = "{\"error\":{\"code\":400,\"message\":\"Unknown name \\\"thinkingConfig\\\" at 'generation_config'\"}}".toByteArray(Charsets.UTF_8)
                    ex.sendResponseHeaders(400, err.size.toLong())
                    ex.responseBody.use { it.write(err) }
                } else {
                    assertFalse(reqJson.has("generationConfig"))
                    val sse = "data: {\"candidates\":[{\"content\":{\"parts\":[{\"text\":\"Fallback OK\"}],\"role\":\"model\"},\"finishReason\":\"STOP\"}]}\n\n".toByteArray(Charsets.UTF_8)
                    ex.responseHeaders.add("Content-Type", "text/event-stream")
                    ex.sendResponseHeaders(200, sse.size.toLong())
                    ex.responseBody.use { it.write(sse) }
                }
            }
            server.createContext("/v1beta/models/gemini-4-hydrogen:generateContent") { ex ->
                val reqBody = ex.requestBody.bufferedReader(Charsets.UTF_8).readText()
                val reqJson = JSONObject(reqBody)
                val attempt = testAttempts.incrementAndGet()
                assertEquals(16, reqJson.getJSONObject("generationConfig").getInt("maxOutputTokens"))
                if (attempt == 1) {
                    assertTrue(reqJson.getJSONObject("generationConfig").has("thinkingConfig"))
                    val err = "{\"error\":{\"code\":400,\"message\":\"thinkingBudget is not supported\"}}".toByteArray(Charsets.UTF_8)
                    ex.sendResponseHeaders(400, err.size.toLong())
                    ex.responseBody.use { it.write(err) }
                } else {
                    assertFalse(reqJson.getJSONObject("generationConfig").has("thinkingConfig"))
                    val ok = "{\"candidates\":[{\"content\":{\"parts\":[{\"text\":\"OK\"}]},\"finishReason\":\"STOP\"}]}".toByteArray(Charsets.UTF_8)
                    ex.sendResponseHeaders(200, ok.size.toLong())
                    ex.responseBody.use { it.write(ok) }
                }
            }
            server.start()

            val cfg = AiCopilotConfig(
                provider = AiProvider.GEMINI,
                apiKey = "test-key",
                modelId = "gemini-4-hydrogen",
                customBaseUrl = "http://127.0.0.1:${server.address.port}/v1beta",
                thinkingMode = AiThinkingMode.FAST,
            )
            val client = HttpAiLlmClient(connectTimeoutMs = 2_000, readTimeoutMs = 5_000)

            val streamResp = client.generateTurn(cfg, "sys", listOf(AiLlmMessage.User("Edit")), emptyList())
            assertEquals("Fallback OK", streamResp.text)
            assertEquals(2, streamAttempts.get())
            assertTrue(observedConnectionHeaders.all { it.equals("close", ignoreCase = true) })

            val testResp = client.testConnection(cfg)
            assertEquals("OK", testResp.text)
            assertEquals(2, testAttempts.get())
        } finally {
            server.stop(0)
        }
    }

    @Test
    fun ssePhaseUpdatesTimeoutDiagnosticsRetryBeforeFirstByteAndCompactToolOutputs() = runBlocking {
        val phases = ArrayList<String>()
        val sse = buildString {
            appendLine("data: {\"candidates\":[{\"content\":{\"parts\":[{\"text\":\"Inspecting\",\"thought\":true}]}}]}")
            appendLine()
            appendLine("data: {\"candidates\":[{\"content\":{\"parts\":[{\"text\":\"Done!\"}],\"role\":\"model\"},\"finishReason\":\"STOP\"}]}")
            appendLine()
        }
        val parsed = HttpAiLlmClient.parseGeminiSseResponse(sse) { phases.add(it) }
        assertEquals("Done!", parsed.text)
        assertEquals(listOf("Thinking…", "Drafting edit…"), phases)

        // Timeout before first byte retries once and reports stage + elapsed seconds
        val timeoutAttempts = AtomicInteger(0)
        ServerSocket(0).use { rawServer ->
            val acceptThread = Thread {
                repeat(2) {
                    runCatching {
                        rawServer.accept().use { sock ->
                            timeoutAttempts.incrementAndGet()
                            sock.getInputStream().read()
                            Thread.sleep(500)
                        }
                    }
                }
            }.apply { isDaemon = true; start() }

            val client = HttpAiLlmClient(connectTimeoutMs = 1_500, readTimeoutMs = 120)
            val cfg = AiCopilotConfig(
                provider = AiProvider.OPENAI_COMPATIBLE,
                apiKey = "k",
                modelId = "gpt-4o-mini",
                customBaseUrl = "http://127.0.0.1:${rawServer.localPort}/v1",
            )
            var thrown: AiClientException? = null
            try {
                client.generateTurn(cfg, "sys", listOf(AiLlmMessage.User("hi")), emptyList())
            } catch (e: AiClientException) {
                thrown = e
            }
            acceptThread.join(2_000)
            assertNotNull(thrown)
            assertEquals(2, timeoutAttempts.get())
            val timeoutMsg = thrown?.message.orEmpty()
            assertTrue(timeoutMsg.contains("Timed out after "))
            assertTrue(timeoutMsg.contains("waiting for response"))
            assertTrue(timeoutMsg.contains("SocketTimeoutException"))
        }

        // Timeout after partial SSE bytes must NOT retry
        val partialAttempts = AtomicInteger(0)
        ServerSocket(0).use { partialServer ->
            val acceptThread = Thread {
                runCatching {
                    partialServer.accept().use { sock ->
                        partialAttempts.incrementAndGet()
                        sock.getInputStream().read()
                        val out = sock.getOutputStream()
                        val header = "HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\nConnection: close\r\n\r\n" +
                            "data: {\"candidates\":[{\"content\":{\"parts\":[{\"text\":\"Thinking\",\"thought\":true}]}}]}\n\n"
                        out.write(header.toByteArray(Charsets.UTF_8))
                        out.flush()
                        Thread.sleep(500)
                    }
                }
            }.apply { isDaemon = true; start() }

            val client = HttpAiLlmClient(connectTimeoutMs = 1_500, readTimeoutMs = 120)
            val cfg = AiCopilotConfig(
                provider = AiProvider.GEMINI,
                apiKey = "k",
                modelId = "gemini-4-hydrogen",
                customBaseUrl = "http://127.0.0.1:${partialServer.localPort}/v1beta",
            )
            var thrown: AiClientException? = null
            try {
                client.generateTurn(cfg, "sys", listOf(AiLlmMessage.User("hi")), emptyList())
            } catch (e: AiClientException) {
                thrown = e
            }
            acceptThread.join(2_000)
            assertNotNull(thrown)
            assertEquals(1, partialAttempts.get())
            val partialMsg = thrown?.message.orEmpty()
            assertTrue(partialMsg.contains("reading response"))
            assertTrue(partialMsg.contains("SocketTimeoutException"))
        }

        // Oversized tool output compaction (both structured JSON and plain text)
        val hugeStructured = JSONObject().put("layers", JSONArray().apply {
            for (i in 0 until 800) {
                put(JSONObject().put("id", i).put("label", "Layer_$i").put("payload", "x".repeat(40)))
            }
        })
        val compactedStructured = AiCopilotEngine.compactToolResultJson(McpToolResult.jsonText(hugeStructured))
        assertTrue(compactedStructured.toString().length <= AiCopilotEngine.MAX_TOOL_OUTPUT_CHARS)
        assertTrue(compactedStructured.getBoolean("truncated"))
        assertTrue(compactedStructured.getString("output").contains("truncated"))

        val hugePlain = McpToolResult(listOf(McpContent.Text("A".repeat(32_000))))
        val compactedPlain = AiCopilotEngine.compactToolResultJson(hugePlain)
        assertTrue(compactedPlain.toString().length <= AiCopilotEngine.MAX_TOOL_OUTPUT_CHARS)
        assertTrue(compactedPlain.getBoolean("truncated"))
        assertEquals(32_000, compactedPlain.getInt("originalChars"))

        // Retry button flow via AiCopilotEngine.retryMessage
        val dir = tmp.newFolder("copilot_retry")
        val storage = AiCopilotStorage.inDir(dir, testCipher())
        storage.save(AiCopilotConfig(provider = AiProvider.GEMINI, apiKey = "retry-key"))
        val callCount = AtomicInteger(0)
        val retryClient = object : AiLlmClient {
            override fun generateTurn(
                config: AiCopilotConfig,
                systemPrompt: String,
                messages: List<AiLlmMessage>,
                tools: List<McpToolSpec>,
                onCancelHook: ((() -> Unit) -> Unit)?,
            ): AiLlmResponse {
                if (callCount.incrementAndGet() == 1) {
                    throw AiClientException(null, "Timed out after 30s waiting for response (SocketTimeoutException)")
                }
                return AiLlmResponse(text = "Recovered on retry!", toolCalls = emptyList())
            }
        }
        val (_, retryEngine) = createEngine(retryClient, storage)
        try {
            retryEngine.sendMessage("Apply glow")!!.join()
            val errorMsg = retryEngine.state.value.messages.last()
            assertEquals(AiMessageRole.ERROR, errorMsg.role)
            assertEquals("Apply glow", errorMsg.retryPrompt)

            retryEngine.retryMessage(errorMsg.id)!!.join()
            val msgs = retryEngine.state.value.messages
            assertEquals(2, msgs.size)
            assertEquals(AiMessageRole.USER, msgs[0].role)
            assertEquals("Apply glow", msgs[0].text)
            assertEquals(AiMessageRole.ASSISTANT, msgs[1].role)
            assertEquals("Recovered on retry!", msgs[1].text)
        } finally {
            retryEngine.shutdown()
        }
    }
}
