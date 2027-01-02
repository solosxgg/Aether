package app.absentmotion.ai

import app.absentmotion.account.AccountCipher
import app.absentmotion.account.AesGcmAccountCipher
import app.absentmotion.mcp.McpHeadlessSession
import app.absentmotion.mcp.McpSceneExecutor
import app.absentmotion.mcp.McpToolRegistry
import app.absentmotion.mcp.McpToolSpec
import app.absentmotion.model.Scene
import app.absentmotion.model.SelectionMode
import app.absentmotion.model.content
import app.absentmotion.model.selectiveFillSlots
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
import java.util.concurrent.CountDownLatch
import java.util.concurrent.TimeUnit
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

        // Gemini round-trip
        val geminiCfg = AiCopilotConfig(
            provider = AiProvider.GEMINI,
            apiKey = "gm-test-key-123",
            modelId = "gemini-2.5-pro",
            maxToolSteps = 15,
            autoVisualQa = false,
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
}
