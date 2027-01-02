package app.absentmotion.mcp

import org.json.JSONArray
import org.json.JSONObject

const val MCP_PROTOCOL_VERSION = "2024-11-05"
val MCP_SUPPORTED_VERSIONS = setOf("2024-11-05", "2025-03-26")

sealed interface McpContent {
    fun toJson(): JSONObject

    data class Text(val text: String) : McpContent {
        override fun toJson(): JSONObject = JSONObject()
            .put("type", "text")
            .put("text", text)
    }

    data class Image(val base64Data: String, val mimeType: String = "image/png") : McpContent {
        override fun toJson(): JSONObject = JSONObject()
            .put("type", "image")
            .put("data", base64Data)
            .put("mimeType", mimeType)
    }
}

data class McpToolResult(
    val content: List<McpContent>,
    val isError: Boolean = false,
    val structuredData: JSONObject? = null,
) {
    fun toJson(): JSONObject = JSONObject().apply {
        val arr = JSONArray()
        content.forEach { arr.put(it.toJson()) }
        put("content", arr)
        put("isError", isError)
        if (structuredData != null) {
            put("structuredContent", structuredData)
        }
    }

    companion object {
        fun jsonText(data: JSONObject, isError: Boolean = false): McpToolResult =
            McpToolResult(listOf(McpContent.Text(data.toString())), isError = isError, structuredData = data)

        fun error(message: String): McpToolResult =
            McpToolResult(listOf(McpContent.Text(JSONObject().put("error", message).toString())), isError = true)
    }
}

data class McpToolSpec(
    val name: String,
    val description: String,
    val inputSchema: JSONObject,
) {
    fun toJson(): JSONObject = JSONObject()
        .put("name", name)
        .put("description", description)
        .put("inputSchema", inputSchema)
}

data class McpResourceSpec(
    val uri: String,
    val name: String,
    val description: String,
    val mimeType: String = "application/json",
) {
    fun toJson(): JSONObject = JSONObject()
        .put("uri", uri)
        .put("name", name)
        .put("description", description)
        .put("mimeType", mimeType)
}

data class McpResourceContent(
    val uri: String,
    val mimeType: String,
    val text: String,
) {
    fun toJson(): JSONObject = JSONObject()
        .put("uri", uri)
        .put("mimeType", mimeType)
        .put("text", text)
}

interface McpProtocolDelegate {
    val serverName: String get() = "aether-mcp"
    val serverVersion: String get() = "1.0.0"
    fun listTools(): List<McpToolSpec>
    fun callTool(name: String, arguments: JSONObject, clientName: String?): McpToolResult
    fun listResources(): List<McpResourceSpec>
    fun readResource(uri: String): McpResourceContent?
    fun onClientInitialized(clientName: String?) {}
}

class McpJsonRpcProcessor(
    private val delegate: McpProtocolDelegate,
) {
    companion object {
        const val ERR_PARSE = -32700
        const val ERR_INVALID_REQUEST = -32600
        const val ERR_METHOD_NOT_FOUND = -32601
        const val ERR_INVALID_PARAMS = -32602
        const val ERR_INTERNAL = -32603

        fun errorResponse(id: Any?, code: Int, message: String, data: Any? = null): JSONObject =
            JSONObject().apply {
                put("jsonrpc", "2.0")
                put("id", id ?: JSONObject.NULL)
                put(
                    "error",
                    JSONObject().apply {
                        put("code", code)
                        put("message", message)
                        if (data != null) put("data", data)
                    },
                )
            }

        fun successResponse(id: Any?, result: JSONObject): JSONObject =
            JSONObject().apply {
                put("jsonrpc", "2.0")
                put("id", id ?: JSONObject.NULL)
                put("result", result)
            }
    }

    /**
     * Handles a single JSON-RPC 2.0 object or a JSON array batch.
     * Returns null when every message in the payload is a notification (no response expected).
     */
    fun handlePayload(rawBody: String, clientNameHint: String? = null): String? {
        val trimmed = rawBody.trim()
        if (trimmed.isEmpty()) {
            return errorResponse(null, ERR_INVALID_REQUEST, "Empty JSON-RPC payload").toString()
        }
        return if (trimmed.startsWith("[")) {
            val array = runCatching { JSONArray(trimmed) }.getOrNull()
                ?: return errorResponse(null, ERR_PARSE, "Invalid JSON array").toString()
            if (array.length() == 0) {
                return errorResponse(null, ERR_INVALID_REQUEST, "Empty JSON-RPC batch").toString()
            }
            val responses = JSONArray()
            for (i in 0 until array.length()) {
                val item = array.optJSONObject(i)
                if (item == null) {
                    responses.put(errorResponse(null, ERR_INVALID_REQUEST, "Batch element $i is not an object"))
                } else {
                    handleSingle(item, clientNameHint)?.let { responses.put(it) }
                }
            }
            if (responses.length() == 0) null else responses.toString()
        } else {
            val obj = runCatching { JSONObject(trimmed) }.getOrNull()
                ?: return errorResponse(null, ERR_PARSE, "Invalid JSON object").toString()
            handleSingle(obj, clientNameHint)?.toString()
        }
    }

    fun handleSingle(request: JSONObject, clientNameHint: String? = null): JSONObject? {
        val hasId = request.has("id") && !request.isNull("id")
        val id: Any? = if (hasId) request.get("id") else null
        val jsonrpc = request.optString("jsonrpc")
        if (jsonrpc != "2.0") {
            return errorResponse(id, ERR_INVALID_REQUEST, "jsonrpc must be '2.0'")
        }
        val method = request.optString("method").takeIf { it.isNotBlank() }
            ?: return errorResponse(id, ERR_INVALID_REQUEST, "Missing method")
        val params = request.optJSONObject("params") ?: JSONObject()

        return try {
            val result: JSONObject? = when (method) {
                "initialize" -> handleInitialize(params, clientNameHint)
                "notifications/initialized", "initialized" -> {
                    val clientName = params.optJSONObject("clientInfo")?.optString("name")?.takeIf { it.isNotBlank() }
                        ?: clientNameHint
                    delegate.onClientInitialized(clientName)
                    if (hasId) JSONObject() else null
                }
                "notifications/cancelled" -> if (hasId) JSONObject() else null
                "ping" -> JSONObject()
                "tools/list" -> handleToolsList()
                "tools/call" -> handleToolsCall(params, clientNameHint)
                "resources/list" -> handleResourcesList()
                "resources/read" -> handleResourcesRead(params)
                else -> {
                    if (!hasId && method.startsWith("notifications/")) {
                        null
                    } else {
                        return errorResponse(id, ERR_METHOD_NOT_FOUND, "Method not found: $method")
                    }
                }
            }
            if (!hasId || result == null) null else successResponse(id, result)
        } catch (e: IllegalArgumentException) {
            if (!hasId) null else errorResponse(id, ERR_INVALID_PARAMS, e.message ?: "Invalid params")
        } catch (e: Exception) {
            if (!hasId) null else errorResponse(id, ERR_INTERNAL, e.message ?: "Internal server error")
        }
    }

    private fun handleInitialize(params: JSONObject, clientNameHint: String?): JSONObject {
        val requested = params.optString("protocolVersion").takeIf { it.isNotBlank() }
        val negotiated = if (requested in MCP_SUPPORTED_VERSIONS) requested!! else MCP_PROTOCOL_VERSION
        val clientName = params.optJSONObject("clientInfo")?.optString("name")?.takeIf { it.isNotBlank() }
            ?: clientNameHint
        delegate.onClientInitialized(clientName)
        return JSONObject().apply {
            put("protocolVersion", negotiated)
            put(
                "capabilities",
                JSONObject().apply {
                    put("tools", JSONObject().put("listChanged", false))
                    put("resources", JSONObject().put("subscribe", false).put("listChanged", false))
                },
            )
            put(
                "serverInfo",
                JSONObject().apply {
                    put("name", delegate.serverName)
                    put("version", delegate.serverVersion)
                },
            )
        }
    }

    private fun handleToolsList(): JSONObject {
        val tools = JSONArray()
        delegate.listTools().forEach { tools.put(it.toJson()) }
        return JSONObject().put("tools", tools)
    }

    private fun handleToolsCall(params: JSONObject, clientNameHint: String?): JSONObject {
        val name = params.optString("name").takeIf { it.isNotBlank() }
            ?: throw IllegalArgumentException("Missing tool name")
        val args = params.optJSONObject("arguments") ?: JSONObject()
        return delegate.callTool(name, args, clientNameHint).toJson()
    }

    private fun handleResourcesList(): JSONObject {
        val resources = JSONArray()
        delegate.listResources().forEach { resources.put(it.toJson()) }
        return JSONObject().put("resources", resources)
    }

    private fun handleResourcesRead(params: JSONObject): JSONObject {
        val uri = params.optString("uri").takeIf { it.isNotBlank() }
            ?: throw IllegalArgumentException("Missing resource uri")
        val item = delegate.readResource(uri)
            ?: throw IllegalArgumentException("Resource not found: $uri")
        return JSONObject().put("contents", JSONArray().put(item.toJson()))
    }
}
