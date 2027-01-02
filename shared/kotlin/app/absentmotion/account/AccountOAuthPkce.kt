package app.absentmotion.account

import org.json.JSONObject
import java.io.ByteArrayOutputStream
import java.io.IOException
import java.io.InputStream
import java.net.HttpURLConnection
import java.net.URI
import java.net.URL
import java.net.URLDecoder
import java.net.URLEncoder
import java.security.MessageDigest
import java.security.SecureRandom
import java.util.Base64

data class PendingAuthSession(
    val state: String,
    val codeVerifier: String,
    val redirectUri: String,
    val addAnother: Boolean,
    val createdAtMs: Long,
    val scope: String = AccountOAuthConfig.SCOPE_IDENTITY,
    val prompt: String? = if (addAnother) "select_account" else null,
) {
    fun toJson(): JSONObject = JSONObject()
        .put("state", state)
        .put("codeVerifier", codeVerifier)
        .put("redirectUri", redirectUri)
        .put("addAnother", addAnother)
        .put("createdAtMs", createdAtMs)
        .put("scope", scope)
        .put("prompt", prompt)

    companion object {
        fun fromJson(obj: JSONObject): PendingAuthSession? = runCatching {
            val state = obj.optString("state").takeIf { it.isNotBlank() } ?: return null
            val verifier = obj.optString("codeVerifier").takeIf { it.isNotBlank() } ?: return null
            val redirectUri = obj.optString("redirectUri").takeIf { it.isNotBlank() } ?: return null
            val addAnother = obj.optBoolean("addAnother", false)
            val scope = obj.nullableString("scope") ?: AccountOAuthConfig.SCOPE_IDENTITY
            val prompt = if (obj.has("prompt")) obj.nullableString("prompt") else if (addAnother) "select_account" else null
            PendingAuthSession(
                state = state,
                codeVerifier = verifier,
                redirectUri = redirectUri,
                addAnother = addAnother,
                createdAtMs = obj.optLong("createdAtMs", 0L),
                scope = scope,
                prompt = prompt,
            )
        }.getOrNull()
    }
}

enum class OAuthRedirectTarget {
    Account,
    Drive,
    Unknown,
}

data class OAuthRedirectResult(
    val code: String?,
    val state: String?,
    val error: String?,
    val errorDescription: String?,
)

data class OAuthTokenResponse(
    val accessToken: String,
    val refreshToken: String?,
    val idToken: String?,
    val expiresInSec: Long,
    val tokenType: String,
    val scope: String?,
)

data class OAuthUserProfile(
    val sub: String,
    val email: String,
    val displayName: String,
    val avatarUrl: String?,
)

class OAuthException(
    val errorCode: String,
    message: String,
) : IOException(message)

/**
 * Pure RFC 7636 PKCE generator, authorization URL builder, redirect parser, and JWT claim reader.
 */
object AccountOAuthPkce {
    private val UnreservedRegex = Regex("^[A-Za-z0-9\\-._~]{43,128}$")

    fun generateCodeVerifier(byteLength: Int = 48, random: SecureRandom = SecureRandom()): String {
        require(byteLength in 32..96) { "PKCE verifier byteLength must produce 43..128 characters" }
        val bytes = ByteArray(byteLength)
        random.nextBytes(bytes)
        return Base64.getUrlEncoder().withoutPadding().encodeToString(bytes)
    }

    fun isValidCodeVerifier(verifier: String): Boolean = UnreservedRegex.matches(verifier)

    fun codeChallengeS256(codeVerifier: String): String {
        val digest = MessageDigest.getInstance("SHA-256")
            .digest(codeVerifier.toByteArray(Charsets.US_ASCII))
        return Base64.getUrlEncoder().withoutPadding().encodeToString(digest)
    }

    fun generateState(byteLength: Int = 24, random: SecureRandom = SecureRandom()): String {
        val bytes = ByteArray(byteLength)
        random.nextBytes(bytes)
        return Base64.getUrlEncoder().withoutPadding().encodeToString(bytes)
    }

    fun newPendingSession(
        config: AccountOAuthConfig,
        addAnother: Boolean,
        nowMs: Long = System.currentTimeMillis(),
        random: SecureRandom = SecureRandom(),
        scope: String = AccountOAuthConfig.SCOPE_IDENTITY,
        prompt: String? = if (addAnother) "select_account" else null,
        statePrefix: String = AccountOAuthConfig.STATE_PREFIX_ACCOUNT,
    ): PendingAuthSession = PendingAuthSession(
        state = statePrefix + generateState(random = random),
        codeVerifier = generateCodeVerifier(random = random),
        redirectUri = config.redirectUri,
        addAnother = addAnother,
        createdAtMs = nowMs,
        scope = scope,
        prompt = prompt,
    )

    fun buildAuthorizationUrl(config: AccountOAuthConfig, pending: PendingAuthSession): String {
        val params = linkedMapOf(
            "client_id" to config.clientId,
            "redirect_uri" to pending.redirectUri,
            "response_type" to "code",
            "scope" to pending.scope,
            "code_challenge" to codeChallengeS256(pending.codeVerifier),
            "code_challenge_method" to "S256",
            "state" to pending.state,
            "access_type" to "offline",
        )
        pending.prompt?.takeIf { it.isNotBlank() }?.let { params["prompt"] = it }
        val query = params.entries.joinToString("&") { (k, v) ->
            "${urlEncode(k)}=${urlEncode(v)}"
        }
        return "${config.authEndpoint}?$query"
    }

    fun classifyRedirectTarget(state: String?): OAuthRedirectTarget = when {
        state.isNullOrBlank() -> OAuthRedirectTarget.Unknown
        state.startsWith(AccountOAuthConfig.STATE_PREFIX_ACCOUNT) -> OAuthRedirectTarget.Account
        state.startsWith(AccountOAuthConfig.STATE_PREFIX_DRIVE) -> OAuthRedirectTarget.Drive
        else -> OAuthRedirectTarget.Unknown
    }

    fun parseRedirectUri(rawUri: String, expectedRedirectUri: String): OAuthRedirectResult? {
        val uri = runCatching { URI(rawUri.trim()) }.getOrNull() ?: return null
        val expected = runCatching { URI(expectedRedirectUri.trim()) }.getOrNull() ?: return null
        if (!uri.scheme.equals(expected.scheme, ignoreCase = true)) return null
        val expectedPath = expected.path?.trimEnd('/').orEmpty()
        val actualPath = uri.path?.trimEnd('/').orEmpty()
        val matchesPath = actualPath == expectedPath ||
            (expectedPath.isNotEmpty() && uri.host.equals(expectedPath.trimStart('/'), ignoreCase = true))
        if (!matchesPath) return null

        val params = parseQueryParams(uri.rawQuery)
        return OAuthRedirectResult(
            code = params["code"]?.takeIf { it.isNotBlank() },
            state = params["state"]?.takeIf { it.isNotBlank() },
            error = params["error"]?.takeIf { it.isNotBlank() },
            errorDescription = params["error_description"]?.takeIf { it.isNotBlank() },
        )
    }

    fun parseIdTokenClaims(idToken: String): OAuthUserProfile? = runCatching {
        val parts = idToken.split('.')
        if (parts.size < 2) return null
        val payloadBytes = Base64.getUrlDecoder().decode(padBase64(parts[1]))
        val json = JSONObject(String(payloadBytes, Charsets.UTF_8))
        val sub = json.nullableString("sub") ?: return null
        val email = json.nullableString("email").orEmpty()
        val name = json.nullableString("name")
            ?: email.substringBefore('@').takeIf { it.isNotBlank() }
            ?: "Google Account"
        val picture = json.nullableString("picture")
        OAuthUserProfile(
            sub = sub,
            email = email,
            displayName = name,
            avatarUrl = picture,
        )
    }.getOrNull()

    internal fun parseQueryParams(rawQuery: String?): Map<String, String> {
        if (rawQuery.isNullOrBlank()) return emptyMap()
        val out = LinkedHashMap<String, String>()
        for (pair in rawQuery.split('&')) {
            if (pair.isEmpty()) continue
            val idx = pair.indexOf('=')
            val rawKey = if (idx >= 0) pair.substring(0, idx) else pair
            val rawVal = if (idx >= 0) pair.substring(idx + 1) else ""
            val key = URLDecoder.decode(rawKey, "UTF-8")
            val value = URLDecoder.decode(rawVal, "UTF-8")
            out[key] = value
        }
        return out
    }

    internal fun urlEncode(value: String): String = URLEncoder.encode(value, "UTF-8")

    private fun padBase64(raw: String): String {
        val rem = raw.length % 4
        return if (rem == 0) raw else raw + "=".repeat(4 - rem)
    }
}

interface AccountOAuthTransport {
    fun exchangeCode(
        config: AccountOAuthConfig,
        code: String,
        codeVerifier: String,
        redirectUri: String,
    ): OAuthTokenResponse

    fun refreshToken(
        config: AccountOAuthConfig,
        refreshToken: String,
    ): OAuthTokenResponse

    fun fetchUserProfile(
        config: AccountOAuthConfig,
        accessToken: String,
    ): OAuthUserProfile

    fun revokeToken(
        config: AccountOAuthConfig,
        token: String,
    ): Boolean
}

class HttpAccountOAuthClient(
    private val timeoutMs: Int = 15_000,
) : AccountOAuthTransport {
    override fun exchangeCode(
        config: AccountOAuthConfig,
        code: String,
        codeVerifier: String,
        redirectUri: String,
    ): OAuthTokenResponse {
        val body = formEncode(
            mapOf(
                "code" to code,
                "client_id" to config.clientId,
                "redirect_uri" to redirectUri,
                "code_verifier" to codeVerifier,
                "grant_type" to "authorization_code",
            ),
        )
        val json = postForm(config.tokenEndpoint, body)
        return parseTokenResponse(json)
    }

    override fun refreshToken(
        config: AccountOAuthConfig,
        refreshToken: String,
    ): OAuthTokenResponse {
        val body = formEncode(
            mapOf(
                "client_id" to config.clientId,
                "refresh_token" to refreshToken,
                "grant_type" to "refresh_token",
            ),
        )
        val json = postForm(config.tokenEndpoint, body)
        return parseTokenResponse(json)
    }

    override fun fetchUserProfile(
        config: AccountOAuthConfig,
        accessToken: String,
    ): OAuthUserProfile {
        val conn = (URL(config.userInfoEndpoint).openConnection() as HttpURLConnection).apply {
            requestMethod = "GET"
            connectTimeout = timeoutMs
            readTimeout = timeoutMs
            setRequestProperty("Authorization", "Bearer $accessToken")
            setRequestProperty("Accept", "application/json")
        }
        return try {
            val status = conn.responseCode
            val stream = if (status in 200..299) conn.inputStream else (conn.errorStream ?: conn.inputStream)
            val text = readLimitedUtf8(stream)
            val json = runCatching { JSONObject(text) }.getOrNull()
            if (status !in 200..299) {
                val err = json?.nullableString("error") ?: "http_$status"
                val desc = json?.nullableString("error_description") ?: "Failed to fetch user profile ($status)"
                throw OAuthException(err, desc)
            }
            val obj = json ?: throw OAuthException("invalid_response", "Invalid userinfo JSON")
            val sub = obj.nullableString("sub") ?: throw OAuthException("missing_sub", "Missing user identifier")
            val email = obj.nullableString("email").orEmpty()
            val name = obj.nullableString("name")
                ?: email.substringBefore('@').takeIf { it.isNotBlank() }
                ?: "Google Account"
            val picture = obj.nullableString("picture")
            OAuthUserProfile(sub = sub, email = email, displayName = name, avatarUrl = picture)
        } finally {
            conn.disconnect()
        }
    }

    override fun revokeToken(config: AccountOAuthConfig, token: String): Boolean = runCatching {
        val body = formEncode(mapOf("token" to token))
        val conn = (URL(config.revokeEndpoint).openConnection() as HttpURLConnection).apply {
            requestMethod = "POST"
            connectTimeout = timeoutMs
            readTimeout = timeoutMs
            doOutput = true
            setRequestProperty("Content-Type", "application/x-www-form-urlencoded")
        }
        try {
            conn.outputStream.use { it.write(body.toByteArray(Charsets.UTF_8)) }
            conn.responseCode in 200..299
        } finally {
            conn.disconnect()
        }
    }.getOrDefault(false)

    private fun postForm(endpoint: String, encodedBody: String): JSONObject {
        val conn = (URL(endpoint).openConnection() as HttpURLConnection).apply {
            requestMethod = "POST"
            connectTimeout = timeoutMs
            readTimeout = timeoutMs
            doOutput = true
            setRequestProperty("Content-Type", "application/x-www-form-urlencoded")
            setRequestProperty("Accept", "application/json")
        }
        return try {
            conn.outputStream.use { it.write(encodedBody.toByteArray(Charsets.UTF_8)) }
            val status = conn.responseCode
            val stream = if (status in 200..299) conn.inputStream else (conn.errorStream ?: conn.inputStream)
            val text = readLimitedUtf8(stream)
            val json = runCatching { JSONObject(text) }.getOrNull()
            if (status !in 200..299) {
                val err = json?.nullableString("error") ?: "http_$status"
                val desc = json?.nullableString("error_description") ?: "OAuth token request failed ($status)"
                throw OAuthException(err, desc)
            }
            json ?: throw OAuthException("invalid_response", "Invalid OAuth token JSON")
        } finally {
            conn.disconnect()
        }
    }

    private fun parseTokenResponse(json: JSONObject): OAuthTokenResponse {
        val accessToken = json.nullableString("access_token")
            ?: throw OAuthException("missing_access_token", "Token response did not include access_token")
        return OAuthTokenResponse(
            accessToken = accessToken,
            refreshToken = json.nullableString("refresh_token"),
            idToken = json.nullableString("id_token"),
            expiresInSec = json.optLong("expires_in", 3600L).coerceAtLeast(1L),
            tokenType = json.nullableString("token_type") ?: "Bearer",
            scope = json.nullableString("scope"),
        )
    }

    private fun formEncode(fields: Map<String, String>): String =
        fields.entries.joinToString("&") { (k, v) ->
            "${AccountOAuthPkce.urlEncode(k)}=${AccountOAuthPkce.urlEncode(v)}"
        }

    private fun readLimitedUtf8(stream: InputStream?, maxBytes: Int = 512 * 1024): String {
        if (stream == null) return ""
        val buffer = ByteArray(8192)
        val out = ByteArrayOutputStream()
        var total = 0
        stream.use { input ->
            while (total < maxBytes) {
                val read = input.read(buffer, 0, minOf(buffer.size, maxBytes - total))
                if (read < 0) break
                out.write(buffer, 0, read)
                total += read
            }
        }
        return String(out.toByteArray(), Charsets.UTF_8)
    }
}

internal fun JSONObject.nullableString(key: String): String? =
    if (isNull(key)) null else optString(key).takeIf { it.isNotBlank() }
