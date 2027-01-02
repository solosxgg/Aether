package app.absentmotion.ai

import app.absentmotion.account.nullableString
import org.json.JSONObject

/**
 * Supported LLM providers for the built-in in-app Aether AI Copilot.
 */
enum class AiProvider(
    val id: String,
    val displayName: String,
    val defaultModelId: String,
    val defaultBaseUrl: String,
) {
    GEMINI(
        id = "gemini",
        displayName = "Gemini",
        defaultModelId = "gemini-2.5-flash",
        defaultBaseUrl = "https://generativelanguage.googleapis.com/v1beta",
    ),
    OPENAI_COMPATIBLE(
        id = "openai_compatible",
        displayName = "OpenAI-Compatible",
        defaultModelId = "gpt-4o-mini",
        defaultBaseUrl = "https://api.openai.com/v1",
    );

    companion object {
        fun fromId(raw: String?): AiProvider = entries.firstOrNull {
            it.id.equals(raw?.trim(), ignoreCase = true) ||
                it.name.equals(raw?.trim(), ignoreCase = true)
        } ?: GEMINI
    }
}

/**
 * Thinking budget presets for Gemini reasoning models.
 * Non-[OFF] modes enable `includeThoughts` so SSE streams thought chunks continuously
 * and prevents mobile sockets from stalling before tool calls or text output.
 */
enum class AiThinkingMode(
    val id: String,
    val thinkingBudget: Int?,
) {
    FAST(id = "fast", thinkingBudget = 1024),
    BALANCED(id = "balanced", thinkingBudget = 4096),
    DEEP(id = "deep", thinkingBudget = null),
    OFF(id = "off", thinkingBudget = 0);

    val includeThoughts: Boolean
        get() = this != OFF

    companion object {
        fun fromId(raw: String?): AiThinkingMode = entries.firstOrNull {
            it.id.equals(raw?.trim(), ignoreCase = true) ||
                it.name.equals(raw?.trim(), ignoreCase = true)
        } ?: FAST
    }
}

/**
 * Encrypted user configuration for the in-app Aether AI Copilot.
 * Zero API keys are ever hardcoded.
 */
data class AiCopilotConfig(
    val provider: AiProvider = AiProvider.GEMINI,
    val apiKey: String = "",
    val modelId: String = provider.defaultModelId,
    val customBaseUrl: String = "",
    val maxToolSteps: Int = DEFAULT_MAX_TOOL_STEPS,
    val autoVisualQa: Boolean = true,
    val thinkingMode: AiThinkingMode = AiThinkingMode.FAST,
) {
    val effectiveModelId: String
        get() = normalizeModelId(modelId).ifBlank { provider.defaultModelId }

    val effectiveBaseUrl: String
        get() = customBaseUrl.trim().trimEnd('/').ifBlank { provider.defaultBaseUrl }

    val isConfigured: Boolean
        get() = apiKey.isNotBlank() && effectiveModelId.isNotBlank()

    fun toJson(): JSONObject = JSONObject()
        .put("provider", provider.id)
        .put("apiKey", apiKey)
        .put("modelId", modelId)
        .put("customBaseUrl", customBaseUrl)
        .put("maxToolSteps", maxToolSteps.coerceIn(1, MAX_ALLOWED_TOOL_STEPS))
        .put("autoVisualQa", autoVisualQa)
        .put("thinkingMode", thinkingMode.id)

    companion object {
        const val DEFAULT_MAX_TOOL_STEPS = 12
        const val MAX_ALLOWED_TOOL_STEPS = 30

        val GEMINI_MODEL_PRESETS = listOf("gemini-4-hydrogen", "gemini-2.5-flash", "gemini-2.5-pro")
        val OPENAI_MODEL_PRESETS = listOf("gpt-4o-mini", "gpt-4o")

        fun normalizeModelId(raw: String): String = raw.trim().removePrefix("models/")

        fun fromJson(obj: JSONObject): AiCopilotConfig {
            val provider = AiProvider.fromId(obj.nullableString("provider"))
            val apiKey = obj.nullableString("apiKey").orEmpty()
            val modelId = obj.nullableString("modelId")
                ?.takeIf { it.isNotBlank() }
                ?: provider.defaultModelId
            val customBaseUrl = obj.nullableString("customBaseUrl").orEmpty()
            val maxToolSteps = obj.optInt("maxToolSteps", DEFAULT_MAX_TOOL_STEPS)
                .coerceIn(1, MAX_ALLOWED_TOOL_STEPS)
            val autoVisualQa = obj.optBoolean("autoVisualQa", true)
            val thinkingMode = AiThinkingMode.fromId(obj.nullableString("thinkingMode"))
            return AiCopilotConfig(
                provider = provider,
                apiKey = apiKey,
                modelId = modelId,
                customBaseUrl = customBaseUrl,
                maxToolSteps = maxToolSteps,
                autoVisualQa = autoVisualQa,
                thinkingMode = thinkingMode,
            )
        }
    }
}
