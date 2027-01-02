package app.absentmotion.mcp

import org.json.JSONArray
import org.json.JSONObject
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertTrue
import org.junit.Test
import java.io.BufferedReader
import java.io.InputStreamReader
import java.net.HttpURLConnection
import java.net.URL

class McpProtocolTest {
    private var server: McpServer? = null

    @After
    fun tearDown() {
        server?.stop()
        server = null
    }

    private fun newRegistry(): Pair<McpHeadlessSession, McpToolRegistry> {
        val session = McpHeadlessSession()
        val executor = McpSceneExecutor(session)
        return session to McpToolRegistry(executor)
    }

    private fun httpRequest(
        url: String,
        method: String = "GET",
        body: String? = null,
        headers: Map<String, String> = emptyMap(),
    ): Pair<Int, String> {
        val conn = (URL(url).openConnection() as HttpURLConnection).apply {
            requestMethod = method
            connectTimeout = 5000
            readTimeout = 5000
            headers.forEach { (k, v) -> setRequestProperty(k, v) }
            if (body != null) {
                doOutput = true
                setRequestProperty("Content-Type", "application/json; charset=utf-8")
                outputStream.use { it.write(body.toByteArray(Charsets.UTF_8)) }
            }
        }
        val code = conn.responseCode
        val stream = if (code in 200..299) conn.inputStream else conn.errorStream
        val text = stream?.bufferedReader(Charsets.UTF_8)?.use { it.readText() }.orEmpty()
        conn.disconnect()
        return code to text
    }

    @Test
    fun streamableHttpInitializeToolsAndResources() {
        val (_, registry) = newRegistry()
        val srv = McpServer(registry, activeProjectNameProvider = { "Test Project" }).also { server = it }
        val port = srv.start(McpBindMode.LOCALHOST_ONLY, preferredPort = 0)
        assertTrue(port > 0)

        val (healthCode, healthBody) = httpRequest("http://127.0.0.1:$port/health")
        assertEquals(200, healthCode)
        val healthJson = JSONObject(healthBody)
        assertEquals("ok", healthJson.getString("status"))
        assertEquals("aether-mcp", healthJson.getString("server"))
        assertEquals("Test Project", healthJson.getString("activeProject"))
        assertFalse(healthJson.has("pin"))

        val initReq = JSONObject()
            .put("jsonrpc", "2.0")
            .put("id", 1)
            .put("method", "initialize")
            .put(
                "params",
                JSONObject()
                    .put("protocolVersion", "2024-11-05")
                    .put("clientInfo", JSONObject().put("name", "Cursor Test")),
            )
        val (initCode, initBody) = httpRequest("http://127.0.0.1:$port/mcp", "POST", initReq.toString())
        assertEquals(200, initCode)
        val initResp = JSONObject(initBody)
        assertEquals("2024-11-05", initResp.getJSONObject("result").getString("protocolVersion"))
        assertEquals("aether-mcp", initResp.getJSONObject("result").getJSONObject("serverInfo").getString("name"))

        // Notification returns 202 Accepted
        val notifReq = JSONObject().put("jsonrpc", "2.0").put("method", "notifications/initialized")
        val (notifCode, _) = httpRequest("http://127.0.0.1:$port/mcp", "POST", notifReq.toString())
        assertEquals(202, notifCode)

        // Batch JSON-RPC request: ping + tools/list + resources/list
        val batch = JSONArray()
            .put(JSONObject().put("jsonrpc", "2.0").put("id", 2).put("method", "ping"))
            .put(JSONObject().put("jsonrpc", "2.0").put("id", 3).put("method", "tools/list"))
            .put(JSONObject().put("jsonrpc", "2.0").put("id", 4).put("method", "resources/list"))
        val (batchCode, batchBody) = httpRequest("http://127.0.0.1:$port/mcp", "POST", batch.toString())
        assertEquals(200, batchCode)
        val batchResp = JSONArray(batchBody)
        assertEquals(3, batchResp.length())

        val tools = batchResp.getJSONObject(1).getJSONObject("result").getJSONArray("tools")
        val toolNames = (0 until tools.length()).map { tools.getJSONObject(it).getString("name") }.toSet()
        assertTrue("batch_edit" in toolNames)
        assertTrue("set_selective_text_fill" in toolNames)
        assertTrue("apply_saved_preset" in toolNames)
        assertTrue("render_frame" in toolNames)

        val resources = batchResp.getJSONObject(2).getJSONObject("result").getJSONArray("resources")
        val uris = (0 until resources.length()).map { resources.getJSONObject(it).getString("uri") }.toSet()
        assertTrue("aether://project/active" in uris)
        assertTrue("aether://presets/catalog" in uris)
        assertTrue("aether://effects/catalog" in uris)

        // Read active project resource
        val readReq = JSONObject()
            .put("jsonrpc", "2.0")
            .put("id", 5)
            .put("method", "resources/read")
            .put("params", JSONObject().put("uri", "aether://project/active"))
        val (readCode, readBody) = httpRequest("http://127.0.0.1:$port/mcp", "POST", readReq.toString())
        assertEquals(200, readCode)
        val contents = JSONObject(readBody).getJSONObject("result").getJSONArray("contents")
        assertEquals("aether://project/active", contents.getJSONObject(0).getString("uri"))
    }

    @Test
    fun sseHandshakeAndMessageDelivery() {
        val (_, registry) = newRegistry()
        val srv = McpServer(registry).also { server = it }
        val port = srv.start(McpBindMode.LOCALHOST_ONLY, preferredPort = 0)

        val sseConn = (URL("http://127.0.0.1:$port/sse").openConnection() as HttpURLConnection).apply {
            requestMethod = "GET"
            connectTimeout = 5000
            readTimeout = 5000
        }
        assertEquals(200, sseConn.responseCode)
        val reader = BufferedReader(InputStreamReader(sseConn.inputStream, Charsets.UTF_8))

        // First event: endpoint
        val firstEvent = readNextSseEvent(reader)
        assertEquals("endpoint", firstEvent.first)
        assertTrue(firstEvent.second.startsWith("/messages?sessionId="))

        // Post tools/call to endpoint
        val callReq = JSONObject()
            .put("jsonrpc", "2.0")
            .put("id", 10)
            .put("method", "tools/call")
            .put(
                "params",
                JSONObject()
                    .put("name", "get_project_state")
                    .put("arguments", JSONObject()),
            )
        val (postCode, _) = httpRequest("http://127.0.0.1:$port${firstEvent.second}", "POST", callReq.toString())
        assertEquals(202, postCode)

        val messageEvent = readNextSseEvent(reader)
        assertEquals("message", messageEvent.first)
        val rpc = JSONObject(messageEvent.second)
        assertEquals(10, rpc.getInt("id"))
        assertFalse(rpc.getJSONObject("result").getBoolean("isError"))

        sseConn.disconnect()
    }

    @Test
    fun lanPinPairingAndBearerAuthEnforcement() {
        val (_, registry) = newRegistry()
        val srv = McpServer(registry).also { server = it }
        val port = srv.start(McpBindMode.LAN_PAIRED, preferredPort = 0)
        val pin = srv.pairingPin
        assertEquals(6, pin.length)

        // Unauthenticated requests MUST fail with 401
        val pingReq = JSONObject().put("jsonrpc", "2.0").put("id", 1).put("method", "ping").toString()
        val (unauthMcp, _) = httpRequest("http://127.0.0.1:$port/mcp", "POST", pingReq)
        assertEquals(401, unauthMcp)

        val (unauthSse, _) = httpRequest("http://127.0.0.1:$port/sse", "GET")
        assertEquals(401, unauthSse)

        // Wrong PIN fails with 401
        val (badPairCode, _) = httpRequest(
            "http://127.0.0.1:$port/pair",
            "POST",
            JSONObject().put("pin", "000000").put("clientName", "Bad Client").toString(),
        )
        if (pin != "000000") {
            assertEquals(401, badPairCode)
        }

        // Valid PIN issues Bearer token
        val (pairCode, pairBody) = httpRequest(
            "http://127.0.0.1:$port/pair",
            "POST",
            JSONObject().put("pin", pin).put("clientName", "Claude Desktop PC").toString(),
        )
        assertEquals(200, pairCode)
        val pairJson = JSONObject(pairBody)
        val token = pairJson.getString("token")
        val clientId = pairJson.getString("clientId")
        assertTrue(token.isNotBlank())

        // Authorized Streamable HTTP succeeds
        val (authMcpCode, authMcpBody) = httpRequest(
            "http://127.0.0.1:$port/mcp",
            "POST",
            pingReq,
            headers = mapOf("Authorization" to "Bearer $token"),
        )
        assertEquals(200, authMcpCode)
        assertNotNull(JSONObject(authMcpBody).optJSONObject("result"))

        // Query ?token= works for EventSource SSE
        val sseConn = (URL("http://127.0.0.1:$port/sse?token=$token").openConnection() as HttpURLConnection).apply {
            requestMethod = "GET"
            connectTimeout = 5000
            readTimeout = 5000
        }
        assertEquals(200, sseConn.responseCode)
        sseConn.disconnect()

        // Revoking client rejects subsequent requests with 401
        assertTrue(srv.disconnectClient(clientId))
        val (revokedCode, _) = httpRequest(
            "http://127.0.0.1:$port/mcp",
            "POST",
            pingReq,
            headers = mapOf("Authorization" to "Bearer $token"),
        )
        assertEquals(401, revokedCode)
    }

    private fun readNextSseEvent(reader: BufferedReader): Pair<String, String> {
        var eventName = "message"
        val data = StringBuilder()
        while (true) {
            val line = reader.readLine() ?: break
            if (line.startsWith(":")) continue
            if (line.isEmpty()) {
                if (data.isNotEmpty()) break
                continue
            }
            if (line.startsWith("event:")) {
                eventName = line.substringAfter("event:").trim()
            } else if (line.startsWith("data:")) {
                if (data.isNotEmpty()) data.append('\n')
                data.append(line.substringAfter("data:").trim())
            }
        }
        return eventName to data.toString()
    }
}
