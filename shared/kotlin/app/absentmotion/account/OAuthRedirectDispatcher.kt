package app.absentmotion.account

import app.absentmotion.cloud.CloudDriveManager

/**
 * Routes incoming `${applicationId}:/oauth2redirect` URIs cleanly to either [AccountManager]
 * or [CloudDriveManager] based on the `state` prefix (`acct:` vs `drive:`) or pending state ownership.
 */
object OAuthRedirectDispatcher {
    suspend fun dispatch(
        rawUri: String,
        expectedRedirectUri: String,
        accountManager: AccountManager,
        cloudDriveManager: CloudDriveManager,
    ): Boolean {
        val parsed = AccountOAuthPkce.parseRedirectUri(rawUri, expectedRedirectUri) ?: return false
        return when (AccountOAuthPkce.classifyRedirectTarget(parsed.state)) {
            OAuthRedirectTarget.Account -> accountManager.handleOAuthRedirect(rawUri)
            OAuthRedirectTarget.Drive -> cloudDriveManager.handleOAuthRedirect(rawUri)
            OAuthRedirectTarget.Unknown -> {
                val state = parsed.state
                when {
                    cloudDriveManager.hasPendingAuth(state) -> cloudDriveManager.handleOAuthRedirect(rawUri)
                    accountManager.hasPendingAuth(state) -> accountManager.handleOAuthRedirect(rawUri)
                    cloudDriveManager.hasPendingAuth() -> cloudDriveManager.handleOAuthRedirect(rawUri)
                    else -> accountManager.handleOAuthRedirect(rawUri)
                }
            }
        }
    }
}
