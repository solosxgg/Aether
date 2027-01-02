package app.absentmotion.account

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import java.net.URI
import java.util.Base64

class AccountOAuthPkceTest {
    @Test fun rfc7636AppendixBChallengeVectorMatches() {
        val verifier = "dBjftJeZ4CVP-mB92K27uhbUJU1p1r_wW1gFWFOEjXk"
        val expectedChallenge = "E9Melhoa2OwvFrEMTJguCHaoeK1t8URWbuGJSstw-cM"
        assertEquals(expectedChallenge, AccountOAuthPkce.codeChallengeS256(verifier))
        assertTrue(AccountOAuthPkce.isValidCodeVerifier(verifier))
    }

    @Test fun generatedVerifierMeetsRfc7636Constraints() {
        val verifier = AccountOAuthPkce.generateCodeVerifier()
        assertTrue(verifier.length in 43..128)
        assertTrue(AccountOAuthPkce.isValidCodeVerifier(verifier))
        val challenge = AccountOAuthPkce.codeChallengeS256(verifier)
        assertFalse(challenge.contains('='))
        assertFalse(challenge.contains('+'))
        assertFalse(challenge.contains('/'))
    }

    @Test fun authUrlUsesIdentityOnlyScopesAndSelectAccountPrompt() {
        val config = AccountOAuthConfig(
            clientId = "123456-abcdef.apps.googleusercontent.com",
            redirectUri = "app.aethermotion:/oauth2redirect",
        )
        val pending = PendingAuthSession(
            state = "state-abc-123",
            codeVerifier = "dBjftJeZ4CVP-mB92K27uhbUJU1p1r_wW1gFWFOEjXk",
            redirectUri = config.redirectUri,
            addAnother = true,
            createdAtMs = 1_000L,
        )
        val url = AccountOAuthPkce.buildAuthorizationUrl(config, pending)
        val parsed = URI(url)
        val params = AccountOAuthPkce.parseQueryParams(parsed.rawQuery)

        assertEquals("https", parsed.scheme)
        assertEquals("accounts.google.com", parsed.host)
        assertEquals(config.clientId, params["client_id"])
        assertEquals(config.redirectUri, params["redirect_uri"])
        assertEquals("code", params["response_type"])
        assertEquals("openid email profile", params["scope"])
        assertFalse(params["scope"].orEmpty().contains("drive", ignoreCase = true))
        assertEquals("S256", params["code_challenge_method"])
        assertEquals(AccountOAuthPkce.codeChallengeS256(pending.codeVerifier), params["code_challenge"])
        assertEquals(pending.state, params["state"])
        assertEquals("select_account", params["prompt"])
    }

    @Test fun parseRedirectUriValidatesSchemeAndPath() {
        val expected = "app.aethermotion:/oauth2redirect"
        val valid = AccountOAuthPkce.parseRedirectUri(
            "app.aethermotion:/oauth2redirect?code=auth-code-99&state=xyz",
            expected,
        )
        assertNotNull(valid)
        assertEquals("auth-code-99", valid?.code)
        assertEquals("xyz", valid?.state)
        assertNull(valid?.error)

        val wrongScheme = AccountOAuthPkce.parseRedirectUri(
            "other.app:/oauth2redirect?code=auth-code-99&state=xyz",
            expected,
        )
        assertNull(wrongScheme)

        val wrongPath = AccountOAuthPkce.parseRedirectUri(
            "app.aethermotion:/otherpath?code=auth-code-99&state=xyz",
            expected,
        )
        assertNull(wrongPath)

        val errorRedirect = AccountOAuthPkce.parseRedirectUri(
            "app.aethermotion:/oauth2redirect?error=access_denied&error_description=User%20cancelled&state=xyz",
            expected,
        )
        assertNotNull(errorRedirect)
        assertEquals("access_denied", errorRedirect?.error)
        assertEquals("User cancelled", errorRedirect?.errorDescription)
    }

    @Test fun parseIdTokenClaimsExtractsProfileFields() {
        val header = Base64.getUrlEncoder().withoutPadding().encodeToString("""{"alg":"RS256"}""".toByteArray())
        val payload = Base64.getUrlEncoder().withoutPadding().encodeToString(
            """{"sub":"10987654321","email":"creator@gmail.com","name":"Aether Creator","picture":"https://example.com/pic.png"}""".toByteArray(),
        )
        val jwt = "$header.$payload.signature"
        val claims = AccountOAuthPkce.parseIdTokenClaims(jwt)
        assertNotNull(claims)
        assertEquals("10987654321", claims?.sub)
        assertEquals("creator@gmail.com", claims?.email)
        assertEquals("Aether Creator", claims?.displayName)
        assertEquals("https://example.com/pic.png", claims?.avatarUrl)
    }

    @Test fun oauthConfigDetectsUnconfiguredClientIds() {
        assertFalse(AccountOAuthConfig("", "app.aethermotion:/oauth2redirect").isConfigured)
        assertFalse(AccountOAuthConfig(AccountOAuthConfig.PLACEHOLDER_CLIENT_ID, "app.aethermotion:/oauth2redirect").isConfigured)
        assertTrue(AccountOAuthConfig("99999-xyz.apps.googleusercontent.com", "app.aethermotion:/oauth2redirect").isConfigured)
    }
}
