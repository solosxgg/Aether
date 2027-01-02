package app.absentmotion.mcp

import org.json.JSONObject
import java.io.BufferedInputStream
import java.io.BufferedOutputStream
import java.io.EOFException
import java.io.IOException
import java.io.InputStream
import java.io.OutputStream
import java.net.InetAddress
import java.net.ServerSocket
import java.net.Socket
import java.net.SocketException
import java.net.URLDecoder
import java.security.MessageDigest
import java.security.SecureRandom
import java.util.Base64
import java.util.UUID
import java.util.concurrent.ConcurrentHashMap
import java.util.concurrent.ExecutorService
import java.util.concurrent.Executors
import java.util.concurrent.ScheduledExecutorService
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicBoolean

enum class McpBindMode {
    LOCALHOST_ONLY,
    LAN_PAIRED,
}

data class McpPairedClient(
    val id: String,
    val clientName: String,
    val remoteAddress: String,
    val connectedAtMs: Long,
    val lastSeenAtMs: Long,
    val transport: String,
)

class McpServer(
    private val delegate: McpProtocolDelegate,
    private val activeProjectNameProvider: () -> String? = { null },
    private val onClientsChanged: (List<McpPairedClient>) -> Unit = {},
    private val nowMs: () -> Long = System::currentTimeMillis,
) {
    companion object {
        const val DEFAULT_PORT = 47821
        private const val MAX_BODY_BYTES = 16 * 1024 * 1024
        private const val KEEPALIVE_INTERVAL_SEC = 15L
    }

    private data class TokenRecord(
        val id: String,
        val token: String,
        val clientName: String,
        val remoteAddress: String,
        val createdAtMs: Long,
        @Volatile var lastSeenAtMs: Long,
        @Volatile var transport: String,
    )

    private class SseSession(
        val sessionId: String,
        val clientId: String,
        val socket: Socket,
        val output: OutputStream,
    ) {
        val lock = Any()
        val closed = AtomicBoolean(false)

        fun sendEvent(event: String?, data: String): Boolean {
            if (closed.get()) return false
            return try {
                val payload = buildString {
                    if (event != null) append("event: ").append(event).append('\n')
                    for (line in data.split('\n')) {
                        append("data: ").append(line).append('\n')
                    }
                    append('\n')
                }.toByteArray(Charsets.UTF_8)
                synchronized(lock) {
                    if (closed.get()) return false
                    output.write(payload)
                    output.flush()
                }
                true
            } catch (_: IOException) {
                close()
                false
            }
        }

        fun sendComment(comment: String): Boolean {
            if (closed.get()) return false
            return try {
                val payload = ": $comment\n\n".toByteArray(Charsets.UTF_8)
                synchronized(lock) {
                    if (closed.get()) return false
                    output.write(payload)
                    output.flush()
                }
                true
            } catch (_: IOException) {
                close()
                false
            }
        }

        fun close() {
            if (closed.compareAndSet(false, true)) {
                runCatching { socket.close() }
            }
        }
    }

    private val random = SecureRandom()
    private val processor = McpJsonRpcProcessor(delegate)
    private val running = AtomicBoolean(false)

    @Volatile private var serverSocket: ServerSocket? = null
    @Volatile private var workers: ExecutorService? = null
    @Volatile private var keepAlive: ScheduledExecutorService? = null
    @Volatile private var acceptThread: Thread? = null

    @Volatile var boundPort: Int = 0
        private set

    @Volatile var bindMode: McpBindMode = McpBindMode.LOCALHOST_ONLY
        private set

    @Volatile var requireTokenInLocalhost: Boolean = false

    @Volatile var pairingPin: String = generatePin()
        private set

    private val tokensByValue = ConcurrentHashMap<String, TokenRecord>()
    private val tokensById = ConcurrentHashMap<String, TokenRecord>()
    private val activeClientsById = ConcurrentHashMap<String, McpPairedClient>()
    private val sseSessions = ConcurrentHashMap<String, SseSession>()

    val isRunning: Boolean get() = running.get()

    fun regeneratePin(): String {
        val next = generatePin()
        pairingPin = next
        return next
    }

    fun connectedClients(): List<McpPairedClient> =
        activeClientsById.values.sortedByDescending { it.lastSeenAtMs }

    @Synchronized
    fun start(
        mode: McpBindMode = bindMode,
        preferredPort: Int = DEFAULT_PORT,
        requireLocalhostToken: Boolean = requireTokenInLocalhost,
    ): Int {
        if (running.get()) {
            if (mode == bindMode && requireLocalhostToken == requireTokenInLocalhost) {
                return boundPort
            }
            stop()
        }
        bindMode = mode
        requireTokenInLocalhost = requireLocalhostToken
        val bindAddress = if (mode == McpBindMode.LAN_PAIRED) {
            InetAddress.getByName("0.0.0.0")
        } else {
            InetAddress.getByName("127.0.0.1")
        }

        val socket = openServerSocket(bindAddress, preferredPort)
        serverSocket = socket
        boundPort = socket.localPort

        val workerPool = Executors.newCachedThreadPool { r ->
            Thread(r, "aether-mcp-worker").apply { isDaemon = true }
        }
        val scheduler = Executors.newSingleThreadScheduledExecutor { r ->
            Thread(r, "aether-mcp-keepalive").apply { isDaemon = true }
        }
        workers = workerPool
        keepAlive = scheduler
        running.set(true)

        scheduler.scheduleAtFixedRate(
            {
                if (!running.get()) return@scheduleAtFixedRate
                val stale = ArrayList<String>()
                for ((id, session) in sseSessions) {
                    if (!session.sendComment("keepalive")) {
                        stale += id
                    }
                }
                stale.forEach { removeSseSession(it) }
            },
            KEEPALIVE_INTERVAL_SEC,
            KEEPALIVE_INTERVAL_SEC,
            TimeUnit.SECONDS,
        )

        val thread = Thread({
            while (running.get()) {
                try {
                    val client = socket.accept()
                    workerPool.execute { handleConnection(client) }
                } catch (_: SocketException) {
                    break
                } catch (_: IOException) {
                    if (!running.get()) break
                }
            }
        }, "aether-mcp-accept").apply {
            isDaemon = true
            start()
        }
        acceptThread = thread
        return boundPort
    }

    @Synchronized
    fun stop() {
        if (!running.compareAndSet(true, false) && serverSocket == null) return
        runCatching { serverSocket?.close() }
        serverSocket = null
        boundPort = 0

        sseSessions.values.forEach { it.close() }
        sseSessions.clear()
        tokensByValue.clear()
        tokensById.clear()
        activeClientsById.clear()
        notifyClientsChanged()

        keepAlive?.shutdownNow()
        keepAlive = null
        workers?.shutdownNow()
        workers = null
        acceptThread = null
    }

    fun disconnectClient(clientId: String): Boolean {
        val removedToken = tokensById.remove(clientId)
        if (removedToken != null) {
            tokensByValue.remove(removedToken.token)
        }
        val removedClient = activeClientsById.remove(clientId)
        val matchingSessions = sseSessions.entries.filter { it.value.clientId == clientId }.map { it.key }
        matchingSessions.forEach { sid ->
            sseSessions.remove(sid)?.close()
        }
        if (removedToken != null || removedClient != null || matchingSessions.isNotEmpty()) {
            notifyClientsChanged()
            return true
        }
        return false
    }

    fun disconnectAllClients() {
        tokensById.clear()
        tokensByValue.clear()
        activeClientsById.clear()
        sseSessions.values.forEach { it.close() }
        sseSessions.clear()
        notifyClientsChanged()
    }

    private fun openServerSocket(bindAddress: InetAddress, preferredPort: Int): ServerSocket {
        if (preferredPort > 0) {
            for (port in preferredPort..(preferredPort + 19)) {
                try {
                    return ServerSocket(port, 50, bindAddress)
                } catch (_: IOException) {
                }
            }
        }
        return ServerSocket(0, 50, bindAddress)
    }

    private fun generatePin(): String {
        val value = random.nextInt(1_000_000)
        return value.toString().padStart(6, '0')
    }

    private fun generateToken(): String {
        val bytes = ByteArray(32)
        random.nextBytes(bytes)
        return Base64.getUrlEncoder().withoutPadding().encodeToString(bytes)
    }

    private fun constantTimeEquals(a: String, b: String): Boolean {
        val ab = a.toByteArray(Charsets.UTF_8)
        val bb = b.toByteArray(Charsets.UTF_8)
        return MessageDigest.isEqual(ab, bb)
    }

    private data class HttpRequest(
        val method: String,
        val path: String,
        val query: Map<String, String>,
        val headers: Map<String, String>,
        val body: ByteArray,
    )

    private fun handleConnection(socket: Socket) {
        var keepOpenForSse = false
        try {
            socket.soTimeout = 30_000
            val input = BufferedInputStream(socket.getInputStream())
            val output = BufferedOutputStream(socket.getOutputStream())
            val req = readHttpRequest(input) ?: return
            val remoteIp = socket.inetAddress?.hostAddress ?: "127.0.0.1"

            if (req.method.equals("OPTIONS", ignoreCase = true)) {
                writeResponse(output, 204, "No Content", ByteArray(0), emptyMap())
                return
            }

            when (req.path) {
                "/health" -> handleHealth(req, output)
                "/pair" -> handlePair(req, remoteIp, output)
                "/sse" -> {
                    keepOpenForSse = handleSse(req, remoteIp, socket, output)
                }
                "/messages" -> handleMessages(req, remoteIp, output)
                "/mcp" -> handleStreamableMcp(req, remoteIp, output)
                else -> writeJsonError(output, 404, "Not Found", "Unknown endpoint: ${req.path}")
            }
        } catch (_: IOException) {
        } finally {
            if (!keepOpenForSse) {
                runCatching { socket.close() }
            }
        }
    }

    private fun handleHealth(req: HttpRequest, output: OutputStream) {
        if (!req.method.equals("GET", ignoreCase = true)) {
            writeJsonError(output, 405, "Method Not Allowed", "Use GET /health")
            return
        }
        val json = JSONObject().apply {
            put("status", "ok")
            put("server", delegate.serverName)
            put("version", delegate.serverVersion)
            put("mode", if (bindMode == McpBindMode.LAN_PAIRED) "lan" else "localhost")
            put("requiresAuth", requiresAuth())
            put("activeProject", activeProjectNameProvider() ?: JSONObject.NULL)
            put(
                "transports",
                JSONObject().apply {
                    put("sse", "/sse")
                    put("messages", "/messages")
                    put("streamableHttp", "/mcp")
                    put("pair", "/pair")
                },
            )
        }
        writeJsonResponse(output, 200, "OK", json)
    }

    private fun handlePair(req: HttpRequest, remoteIp: String, output: OutputStream) {
        if (!req.method.equals("POST", ignoreCase = true)) {
            writeJsonError(output, 405, "Method Not Allowed", "Use POST /pair")
            return
        }
        val body = runCatching { JSONObject(req.body.toString(Charsets.UTF_8)) }.getOrNull()
        if (body == null) {
            writeJsonError(output, 400, "Bad Request", "Expected JSON body with pin")
            return
        }
        val submittedPin = body.optString("pin").trim()
        if (submittedPin.length != 6 || !constantTimeEquals(submittedPin, pairingPin)) {
            writeJsonError(output, 401, "Unauthorized", "Invalid pairing PIN")
            return
        }
        val clientName = body.optString("clientName").trim().ifEmpty { "Paired PC" }
        val token = generateToken()
        val id = UUID.randomUUID().toString()
        val now = nowMs()
        val record = TokenRecord(
            id = id,
            token = token,
            clientName = clientName,
            remoteAddress = remoteIp,
            createdAtMs = now,
            lastSeenAtMs = now,
            transport = "paired",
        )
        tokensByValue[token] = record
        tokensById[id] = record
        activeClientsById[id] = McpPairedClient(id, clientName, remoteIp, now, now, "paired")
        notifyClientsChanged()

        val resp = JSONObject().apply {
            put("token", token)
            put("clientId", id)
            put("clientName", clientName)
            put("sseUrl", "/sse?token=$token")
            put("mcpUrl", "/mcp")
        }
        writeJsonResponse(output, 200, "OK", resp)
    }

    private fun handleSse(req: HttpRequest, remoteIp: String, socket: Socket, output: OutputStream): Boolean {
        if (!req.method.equals("GET", ignoreCase = true)) {
            writeJsonError(output, 405, "Method Not Allowed", "Use GET /sse")
            return false
        }
        val auth = authenticate(req, remoteIp, transport = "sse")
        if (!auth.allowed) {
            writeUnauthorized(output, auth.reason ?: "Unauthorized")
            return false
        }

        val sessionId = UUID.randomUUID().toString()
        val clientId = auth.clientId ?: "sse-$sessionId"
        val headers = buildString {
            append("HTTP/1.1 200 OK\r\n")
            append("Content-Type: text/event-stream; charset=utf-8\r\n")
            append("Cache-Control: no-cache\r\n")
            append("Connection: keep-alive\r\n")
            append("Access-Control-Allow-Origin: *\r\n")
            append("\r\n")
        }.toByteArray(Charsets.US_ASCII)

        socket.soTimeout = 0
        output.write(headers)
        output.flush()

        val session = SseSession(sessionId, clientId, socket, output)
        sseSessions[sessionId] = session
        val tokenParam = auth.queryToken?.let { "&token=$it" }.orEmpty()
        if (!session.sendEvent("endpoint", "/messages?sessionId=$sessionId$tokenParam")) {
            removeSseSession(sessionId)
            return false
        }
        return true
    }

    private fun handleMessages(req: HttpRequest, remoteIp: String, output: OutputStream) {
        if (!req.method.equals("POST", ignoreCase = true)) {
            writeJsonError(output, 405, "Method Not Allowed", "Use POST /messages")
            return
        }
        val auth = authenticate(req, remoteIp, transport = "sse")
        if (!auth.allowed) {
            writeUnauthorized(output, auth.reason ?: "Unauthorized")
            return
        }
        val sessionId = req.query["sessionId"]?.trim().orEmpty()
        val session = sseSessions[sessionId]
        if (sessionId.isEmpty() || session == null) {
            writeJsonError(output, 404, "Not Found", "Unknown or expired SSE sessionId")
            return
        }

        val clientNameHint = auth.clientName ?: req.headers["x-client-name"]
        val responseJson = processor.handlePayload(req.body.toString(Charsets.UTF_8), clientNameHint)
        if (responseJson != null) {
            val sent = session.sendEvent("message", responseJson)
            if (!sent) {
                removeSseSession(sessionId)
                writeJsonError(output, 410, "Gone", "SSE session closed")
                return
            }
        }
        writeResponse(output, 202, "Accepted", "Accepted".toByteArray(Charsets.UTF_8), mapOf("Content-Type" to "text/plain; charset=utf-8"))
    }

    private fun handleStreamableMcp(req: HttpRequest, remoteIp: String, output: OutputStream) {
        val auth = authenticate(req, remoteIp, transport = "streamable-http")
        if (!auth.allowed) {
            writeUnauthorized(output, auth.reason ?: "Unauthorized")
            return
        }
        if (req.method.equals("DELETE", ignoreCase = true)) {
            val sid = req.headers["mcp-session-id"]
            if (!sid.isNullOrBlank()) {
                disconnectClient(sid)
            }
            writeResponse(output, 200, "OK", ByteArray(0), emptyMap())
            return
        }
        if (!req.method.equals("POST", ignoreCase = true)) {
            writeJsonError(output, 405, "Method Not Allowed", "Use POST /mcp")
            return
        }

        val clientNameHint = auth.clientName ?: req.headers["x-client-name"]
        val responseJson = processor.handlePayload(req.body.toString(Charsets.UTF_8), clientNameHint)
        val extraHeaders = buildMap {
            auth.clientId?.let { put("Mcp-Session-Id", it) }
        }
        if (responseJson == null) {
            writeResponse(output, 202, "Accepted", ByteArray(0), extraHeaders)
        } else {
            writeResponse(
                output,
                200,
                "OK",
                responseJson.toByteArray(Charsets.UTF_8),
                extraHeaders + ("Content-Type" to "application/json; charset=utf-8"),
            )
        }
    }

    private fun requiresAuth(): Boolean =
        bindMode == McpBindMode.LAN_PAIRED || requireTokenInLocalhost

    private data class AuthResult(
        val allowed: Boolean,
        val clientId: String? = null,
        val clientName: String? = null,
        val queryToken: String? = null,
        val reason: String? = null,
    )

    private fun authenticate(req: HttpRequest, remoteIp: String, transport: String): AuthResult {
        val headerAuth = req.headers["authorization"]?.trim()
        val bearerToken = if (headerAuth != null && headerAuth.startsWith("Bearer ", ignoreCase = true)) {
            headerAuth.substring(7).trim()
        } else {
            null
        }
        val queryToken = req.query["token"]?.trim()?.takeIf { it.isNotEmpty() }
        val providedToken = bearerToken ?: queryToken

        if (providedToken != null) {
            val record = tokensByValue[providedToken]
            if (record != null) {
                val now = nowMs()
                record.lastSeenAtMs = now
                record.transport = transport
                activeClientsById[record.id] = McpPairedClient(
                    id = record.id,
                    clientName = record.clientName,
                    remoteAddress = remoteIp,
                    connectedAtMs = record.createdAtMs,
                    lastSeenAtMs = now,
                    transport = transport,
                )
                notifyClientsChanged()
                return AuthResult(
                    allowed = true,
                    clientId = record.id,
                    clientName = record.clientName,
                    queryToken = queryToken,
                )
            }
            if (requiresAuth()) {
                return AuthResult(allowed = false, reason = "Invalid or expired Bearer token")
            }
        }

        if (requiresAuth()) {
            return AuthResult(allowed = false, reason = "Missing Bearer token")
        }

        // Localhost open mode: track client by header or IP
        val headerClient = req.headers["x-client-name"]?.trim()?.takeIf { it.isNotEmpty() } ?: "Local Client"
        val localId = req.headers["mcp-session-id"]?.trim()?.takeIf { it.isNotEmpty() }
            ?: req.query["sessionId"]?.trim()?.takeIf { it.isNotEmpty() }
            ?: "local-$remoteIp"
        val now = nowMs()
        val existing = activeClientsById[localId]
        activeClientsById[localId] = McpPairedClient(
            id = localId,
            clientName = existing?.clientName ?: headerClient,
            remoteAddress = remoteIp,
            connectedAtMs = existing?.connectedAtMs ?: now,
            lastSeenAtMs = now,
            transport = transport,
        )
        notifyClientsChanged()
        return AuthResult(allowed = true, clientId = localId, clientName = headerClient)
    }

    private fun removeSseSession(sessionId: String) {
        sseSessions.remove(sessionId)?.close()
    }

    private fun notifyClientsChanged() {
        onClientsChanged(connectedClients())
    }

    private fun readHttpRequest(input: InputStream): HttpRequest? {
        val requestLine = readLineCrlf(input) ?: return null
        if (requestLine.isBlank()) return null
        val parts = requestLine.split(' ')
        if (parts.size < 2) return null
        val method = parts[0].uppercase()
        val rawTarget = parts[1]
        val qIdx = rawTarget.indexOf('?')
        val path = if (qIdx >= 0) rawTarget.substring(0, qIdx) else rawTarget
        val queryStr = if (qIdx >= 0) rawTarget.substring(qIdx + 1) else ""
        val query = parseQuery(queryStr)

        val headers = LinkedHashMap<String, String>()
        while (true) {
            val line = readLineCrlf(input) ?: break
            if (line.isEmpty()) break
            val colon = line.indexOf(':')
            if (colon > 0) {
                val key = line.substring(0, colon).trim().lowercase()
                val value = line.substring(colon + 1).trim()
                headers[key] = value
            }
        }

        val contentLength = headers["content-length"]?.toIntOrNull()?.coerceAtLeast(0) ?: 0
        val body = when {
            headers["transfer-encoding"]?.contains("chunked", ignoreCase = true) == true -> readChunked(input)
            contentLength > MAX_BODY_BYTES -> throw IOException("Request body too large")
            contentLength > 0 -> readExact(input, contentLength)
            else -> ByteArray(0)
        }
        return HttpRequest(method, path, query, headers, body)
    }

    private fun readLineCrlf(input: InputStream): String? {
        val out = StringBuilder(128)
        while (true) {
            val b = input.read()
            if (b < 0) return if (out.isEmpty()) null else out.toString()
            if (b == '\n'.code) {
                if (out.isNotEmpty() && out[out.length - 1] == '\r') {
                    out.deleteCharAt(out.length - 1)
                }
                return out.toString()
            }
            if (out.length >= 16_384) throw IOException("HTTP header line too long")
            out.append(b.toChar())
        }
    }

    private fun readExact(input: InputStream, length: Int): ByteArray {
        val buf = ByteArray(length)
        var offset = 0
        while (offset < length) {
            val read = input.read(buf, offset, length - offset)
            if (read < 0) throw EOFException("Unexpected EOF reading body")
            offset += read
        }
        return buf
    }

    private fun readChunked(input: InputStream): ByteArray {
        val result = java.io.ByteArrayOutputStream()
        while (true) {
            val sizeLine = readLineCrlf(input) ?: break
            val size = sizeLine.substringBefore(';').trim().toIntOrNull(16) ?: break
            if (size == 0) {
                readLineCrlf(input)
                break
            }
            if (result.size() + size > MAX_BODY_BYTES) throw IOException("Chunked body too large")
            result.write(readExact(input, size))
            readLineCrlf(input)
        }
        return result.toByteArray()
    }

    private fun parseQuery(raw: String): Map<String, String> {
        if (raw.isEmpty()) return emptyMap()
        val out = LinkedHashMap<String, String>()
        for (pair in raw.split('&')) {
            if (pair.isEmpty()) continue
            val eq = pair.indexOf('=')
            val k = decodeComponent(if (eq >= 0) pair.substring(0, eq) else pair)
            val v = if (eq >= 0) decodeComponent(pair.substring(eq + 1)) else ""
            out[k] = v
        }
        return out
    }

    private fun decodeComponent(raw: String): String =
        runCatching { URLDecoder.decode(raw, "UTF-8") }.getOrDefault(raw)

    private fun writeUnauthorized(output: OutputStream, message: String) {
        val body = JSONObject().put("error", message).toString().toByteArray(Charsets.UTF_8)
        writeResponse(
            output,
            401,
            "Unauthorized",
            body,
            mapOf(
                "Content-Type" to "application/json; charset=utf-8",
                "WWW-Authenticate" to "Bearer realm=\"aether-mcp\"",
            ),
        )
    }

    private fun writeJsonError(output: OutputStream, code: Int, reason: String, message: String) {
        writeJsonResponse(output, code, reason, JSONObject().put("error", message))
    }

    private fun writeJsonResponse(output: OutputStream, code: Int, reason: String, json: JSONObject) {
        val bytes = json.toString().toByteArray(Charsets.UTF_8)
        writeResponse(output, code, reason, bytes, mapOf("Content-Type" to "application/json; charset=utf-8"))
    }

    private fun writeResponse(
        output: OutputStream,
        code: Int,
        reason: String,
        body: ByteArray,
        extraHeaders: Map<String, String>,
    ) {
        val headerText = buildString {
            append("HTTP/1.1 ").append(code).append(' ').append(reason).append("\r\n")
            append("Content-Length: ").append(body.size).append("\r\n")
            append("Connection: close\r\n")
            append("Access-Control-Allow-Origin: *\r\n")
            append("Access-Control-Allow-Headers: Content-Type, Authorization, Mcp-Session-Id, X-Client-Name\r\n")
            append("Access-Control-Allow-Methods: GET, POST, DELETE, OPTIONS\r\n")
            for ((k, v) in extraHeaders) {
                append(k).append(": ").append(v).append("\r\n")
            }
            append("\r\n")
        }.toByteArray(Charsets.US_ASCII)
        output.write(headerText)
        if (body.isNotEmpty()) output.write(body)
        output.flush()
    }
}
