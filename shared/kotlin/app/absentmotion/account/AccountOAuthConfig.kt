package app.absentmotion.account

import app.absentmotion.BuildConfig
import java.net.URI

/**
 * Centralized Google OAuth 2.0 PKCE configuration.
 * Strictly requests identity-only scopes ("openid email profile"); Drive scopes remain decoupled for Phase 3.
 */
data class AccountOAuthConfig(
    val clientId: String,
    val redirectUri: String,
    val authEndpoint: String = GOOGLE_AUTH_ENDPOINT,
    val tokenEndpoint: String = GOOGLE_TOKEN_ENDPOINT,
    val userInfoEndpoint: String = GOOGLE_USERINFO_ENDPOINT,
    val revokeEndpoint: String = GOOGLE_REVOKE_ENDPOINT,
) {
    val isConfigured: Boolean
        get() {
            val clean = clientId.trim()
            return clean.isNotEmpty() &&
                clean != PLACEHOLDER_CLIENT_ID &&
                !clean.startsWith("YOUR_", ignoreCase = true) &&
                !clean.contains("REPLACE_ME", ignoreCase = true)
        }

    val redirectScheme: String
        get() = runCatching { URI(redirectUri).scheme }.getOrNull().orEmpty()

    val redirectPath: String
        get() = runCatching { URI(redirectUri).path }.getOrNull().orEmpty()

    companion object {
        const val PLACEHOLDER_CLIENT_ID = "YOUR_GOOGLE_OAUTH_CLIENT_ID.apps.googleusercontent.com"
        const val CLIENT_ID_PROPERTY = "GOOGLE_OAUTH_CLIENT_ID"
        const val SCOPE_IDENTITY = "openid email profile"
        const val SCOPE_DRIVE_FILE = "openid email profile https://www.googleapis.com/auth/drive.file"
        const val STATE_PREFIX_ACCOUNT = "acct:"
        const val STATE_PREFIX_DRIVE = "drive:"
        const val PENDING_AUTH_TTL_MS = 15 * 60_000L
        const val OAUTH_REDIRECT_PATH = "/oauth2redirect"
        const val GOOGLE_AUTH_ENDPOINT = "https://accounts.google.com/o/oauth2/v2/auth"
        const val GOOGLE_TOKEN_ENDPOINT = "https://oauth2.googleapis.com/token"
        const val GOOGLE_USERINFO_ENDPOINT = "https://openidconnect.googleapis.com/v1/userinfo"
        const val GOOGLE_REVOKE_ENDPOINT = "https://oauth2.googleapis.com/revoke"

        fun defaultRedirectUri(applicationId: String = BuildConfig.APPLICATION_ID): String =
            "$applicationId:$OAUTH_REDIRECT_PATH"

        fun fromBuildConfig(
            clientId: String = BuildConfig.GOOGLE_OAUTH_CLIENT_ID,
            applicationId: String = BuildConfig.APPLICATION_ID,
        ): AccountOAuthConfig = AccountOAuthConfig(
            clientId = clientId.trim(),
            redirectUri = defaultRedirectUri(applicationId),
        )
    }
}
