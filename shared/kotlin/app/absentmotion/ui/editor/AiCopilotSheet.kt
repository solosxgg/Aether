package app.absentmotion.ui.editor

import androidx.compose.animation.AnimatedVisibility
import androidx.compose.animation.core.animateFloatAsState
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.imePadding
import androidx.compose.foundation.layout.navigationBarsPadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.lazy.rememberLazyListState
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.BasicTextField
import androidx.compose.foundation.text.KeyboardActions
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Icon
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.produceState
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.alpha
import androidx.compose.ui.draw.clip
import androidx.compose.ui.draw.clipToBounds
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.ImageBitmap
import androidx.compose.ui.graphics.PathFillType
import androidx.compose.ui.graphics.SolidColor
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.StrokeJoin
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.graphics.vector.addPathNodes
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.input.ImeAction
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.input.PasswordVisualTransformation
import androidx.compose.ui.text.input.VisualTransformation
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import app.absentmotion.R
import app.absentmotion.ai.AiChatMessage
import app.absentmotion.ai.AiCopilotConfig
import app.absentmotion.ai.AiCopilotEngine
import app.absentmotion.ai.AiMessageRole
import app.absentmotion.ai.AiProvider
import app.absentmotion.ai.AiThinkingMode
import app.absentmotion.ai.AiToolEvent
import app.absentmotion.ai.LocalAiCopilot
import app.absentmotion.platform.BackHandler
import app.absentmotion.platform.BitmapFactory
import app.absentmotion.platform.asImageBitmap
import app.absentmotion.ui.editor.panels.ThinSwitch
import app.absentmotion.ui.home.HomeIcons
import app.absentmotion.ui.theme.Am
import app.absentmotion.ui.theme.withUiFont
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

private val CopilotSurface = Color(0xFF14171F)
private val CopilotCard = Color(0xFF1D222D)
private val CopilotBorder = Color(0xFF2B3242)
private val CopilotSuccess = Color(0xFF22C55E)

internal object AiCopilotIcons {
    val Sparkle = vectorIcon(
        name = "AiSparkle",
        stroke = "M12 3L14.1 8.9L20 11L14.1 13.1L12 19L9.9 13.1L4 11L9.9 8.9ZM18.5 3.5V6.5M17 5H20M5.5 17.5V19.5M4.5 18.5H6.5",
        width = 1.7f,
    )
    val Send = vectorIcon(
        name = "AiSend",
        stroke = "M22 2L11 13M22 2L15 22L11 13L2 9Z",
        width = 1.8f,
    )
    val Stop = vectorIcon(
        name = "AiStop",
        fill = "M7 7H17V17H7Z",
    )
    val Expand = vectorIcon(
        name = "AiExpand",
        stroke = "M15 3H21V9M9 21H3V15M21 3L14 10M3 21L10 14",
        width = 1.7f,
    )
    val Collapse = vectorIcon(
        name = "AiCollapse",
        stroke = "M4 14H10V20M20 10H14V4M14 10L21 3M3 21L10 14",
        width = 1.7f,
    )
    val Eye = vectorIcon(
        name = "AiEye",
        stroke = "M2 12C4.5 7.5 8 5.5 12 5.5C16 5.5 19.5 7.5 22 12C19.5 16.5 16 18.5 12 18.5C8 18.5 4.5 16.5 2 12ZM12 9A3 3 0 1 0 12 15A3 3 0 1 0 12 9Z",
        width = 1.6f,
    )
    val EyeOff = vectorIcon(
        name = "AiEyeOff",
        stroke = "M3 3L21 21M10.6 10.6A2.5 2.5 0 0 0 13.4 13.4M9.4 5.9A9.5 9.5 0 0 1 12 5.5C16 5.5 19.5 7.5 22 12A13 13 0 0 1 18.2 16.4M6.3 7.7A13 13 0 0 0 2 12C4.5 16.5 8 18.5 12 18.5C13.5 18.5 14.9 18.2 16.2 17.6",
        width = 1.6f,
    )
    val Trash = vectorIcon(
        name = "AiTrash",
        stroke = "M4 7H20M10 11V17M14 11V17M6 7L7 19A2 2 0 0 0 9 21H15A2 2 0 0 0 17 19L18 7M9 7V4A1 1 0 0 1 10 3H14A1 1 0 0 1 15 4V7",
        width = 1.6f,
    )
    val Retry = vectorIcon(
        name = "AiRetry",
        stroke = "M20 12A8 8 0 1 1 17.66 6.34M20 3.5V8H15.5",
        width = 1.7f,
    )

    private fun vectorIcon(
        name: String,
        stroke: String? = null,
        fill: String? = null,
        width: Float = 1.7f,
    ): ImageVector = ImageVector.Builder(name, 24.dp, 24.dp, 24f, 24f).apply {
        if (fill != null) {
            addPath(addPathNodes(fill), pathFillType = PathFillType.NonZero, fill = SolidColor(Color.White))
        }
        if (stroke != null) {
            addPath(
                addPathNodes(stroke),
                stroke = SolidColor(Color.White),
                strokeLineWidth = width,
                strokeLineCap = StrokeCap.Round,
                strokeLineJoin = StrokeJoin.Round,
            )
        }
    }.build()
}

/**
 * Sleek floating / toolbar pill button that opens the In-App Aether AI Copilot sheet.
 */
@Composable
internal fun AiCopilotPillButton(
    modifier: Modifier = Modifier,
    compact: Boolean = false,
    onClick: () -> Unit,
) {
    val engine = LocalAiCopilot.current ?: return
    val uiState by engine.state.collectAsState()
    val a11y = stringResource(R.string.ai_copilot_open_a11y)
    val shape = CircleShape
    val borderBrush = Brush.linearGradient(
        listOf(
            Am.Accent.copy(alpha = 0.72f),
            Am.Cool.copy(alpha = 0.55f),
        ),
    )
    Row(
        modifier
            .height(if (compact) 28.dp else 30.dp)
            .clip(shape)
            .background(CopilotSurface.copy(alpha = 0.90f))
            .border(1.dp, borderBrush, shape)
            .clickable(role = Role.Button, onClick = onClick)
            .semantics(mergeDescendants = true) { contentDescription = a11y }
            .padding(horizontal = if (compact) 9.dp else 11.dp),
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(5.dp),
    ) {
        Icon(AiCopilotIcons.Sparkle, null, Modifier.size(14.dp), tint = Am.Accent)
        Text(
            stringResource(R.string.ai_copilot_pill_label),
            color = Color.White,
            fontSize = 11.sp,
            fontWeight = FontWeight.Bold,
            maxLines = 1,
        )
        if (uiState.isGenerating) {
            Box(Modifier.size(6.dp).background(CopilotSuccess, CircleShape))
        } else if (!uiState.config.isConfigured) {
            Box(Modifier.size(6.dp).background(Am.Gold, CircleShape))
        }
    }
}

/**
 * Half-height / expandable dark modal sheet for the In-App Aether AI Copilot.
 * Used both inside the Editor (`startInSettings = false`) and from Home (`startInSettings = true`).
 */
@Composable
internal fun AiCopilotSheet(
    onClose: () -> Unit,
    startInSettings: Boolean = false,
    homeBridgeMode: Boolean = false,
) {
    val engine = LocalAiCopilot.current ?: return
    val uiState by engine.state.collectAsState()
    var expanded by remember { mutableStateOf(false) }
    var settingsOpen by remember(startInSettings) {
        mutableStateOf(startInSettings || !uiState.config.isConfigured)
    }
    var promptText by remember { mutableStateOf("") }
    var zoomedImage by remember { mutableStateOf<ByteArray?>(null) }

    val heightFraction by animateFloatAsState(
        targetValue = if (expanded) 0.92f else 0.58f,
        label = "aiCopilotSheetHeight",
    )

    BackHandler(onBack = {
        if (zoomedImage != null) {
            zoomedImage = null
        } else if (settingsOpen && uiState.config.isConfigured && !startInSettings) {
            settingsOpen = false
        } else {
            onClose()
        }
    })

    Box(Modifier.fillMaxSize()) {
        Box(
            Modifier
                .fillMaxSize()
                .background(Color.Black.copy(alpha = 0.60f))
                .pointerInput(Unit) { detectTapGestures { onClose() } },
        )

        Box(
            Modifier
                .fillMaxSize()
                .navigationBarsPadding()
                .imePadding(),
            contentAlignment = Alignment.BottomCenter,
        ) {
            Column(
                Modifier
                    .widthIn(max = 640.dp)
                    .fillMaxWidth()
                    .fillMaxHeight(heightFraction)
                    .clip(RoundedCornerShape(topStart = 22.dp, topEnd = 22.dp))
                    .background(CopilotSurface)
                    .border(
                        1.dp,
                        CopilotBorder,
                        RoundedCornerShape(topStart = 22.dp, topEnd = 22.dp),
                    )
                    .pointerInput(Unit) { detectTapGestures { } },
            ) {
                // Drag handle bar
                Box(
                    Modifier
                        .fillMaxWidth()
                        .padding(top = 8.dp, bottom = 4.dp),
                    contentAlignment = Alignment.Center,
                ) {
                    Box(
                        Modifier
                            .width(36.dp)
                            .height(4.dp)
                            .clip(CircleShape)
                            .background(Color.White.copy(alpha = 0.22f)),
                    )
                }

                CopilotHeader(
                    config = uiState.config,
                    expanded = expanded,
                    settingsOpen = settingsOpen,
                    hasMessages = uiState.messages.isNotEmpty(),
                    onToggleExpand = { expanded = !expanded },
                    onClearChat = { engine.clearChat() },
                    onToggleSettings = {
                        engine.clearTestBanner()
                        settingsOpen = !settingsOpen
                    },
                    onClose = onClose,
                )

                Box(Modifier.fillMaxWidth().height(1.dp).background(CopilotBorder))

                Box(Modifier.weight(1f).fillMaxWidth().clipToBounds()) {
                    if (settingsOpen || !uiState.config.isConfigured) {
                        CopilotSettingsPanel(
                            engine = engine,
                            currentConfig = uiState.config,
                            isTesting = uiState.isTestingConnection,
                            testMessage = uiState.testResultMessage,
                            testSuccess = uiState.testResultSuccess,
                            availableModels = uiState.availableModels,
                            isFetchingModels = uiState.isFetchingModels,
                            fetchModelsError = uiState.fetchModelsError,
                            homeBridgeMode = homeBridgeMode,
                            canReturnToChat = uiState.config.isConfigured && !homeBridgeMode,
                            onBackToChat = { settingsOpen = false },
                            onSavedClose = {
                                if (homeBridgeMode) onClose() else settingsOpen = false
                            },
                        )
                    } else {
                        CopilotChatContent(
                            isConfigured = uiState.config.isConfigured,
                            messages = uiState.messages,
                            isGenerating = uiState.isGenerating,
                            statusText = uiState.statusText,
                            promptText = promptText,
                            onPromptChange = { promptText = it },
                            onSend = { text ->
                                promptText = ""
                                engine.sendMessage(text)
                            },
                            onStop = { engine.stopGeneration() },
                            onUndoTurn = { msgId -> engine.undoTurn(msgId) },
                            onRetry = { msgId -> engine.retryMessage(msgId) },
                            onPreviewImage = { bytes -> zoomedImage = bytes },
                        )
                    }
                }
            }
        }

        zoomedImage?.let { bytes ->
            FrameZoomDialog(bytes = bytes, onDismiss = { zoomedImage = null })
        }
    }
}

@Composable
private fun CopilotHeader(
    config: AiCopilotConfig,
    expanded: Boolean,
    settingsOpen: Boolean,
    hasMessages: Boolean,
    onToggleExpand: () -> Unit,
    onClearChat: () -> Unit,
    onToggleSettings: () -> Unit,
    onClose: () -> Unit,
) {
    Row(
        Modifier
            .fillMaxWidth()
            .padding(horizontal = 14.dp, vertical = 8.dp),
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(8.dp),
    ) {
        Box(
            Modifier
                .size(28.dp)
                .clip(CircleShape)
                .background(Am.Accent.copy(alpha = 0.18f))
                .border(1.dp, Am.Accent.copy(alpha = 0.45f), CircleShape),
            contentAlignment = Alignment.Center,
        ) {
            Icon(AiCopilotIcons.Sparkle, null, Modifier.size(15.dp), tint = Am.Accent)
        }

        Column(Modifier.weight(1f)) {
            Row(
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.spacedBy(8.dp),
            ) {
                Text(
                    stringResource(R.string.ai_copilot_title),
                    color = Color.White,
                    fontSize = 15.sp,
                    fontWeight = FontWeight.Bold,
                    maxLines = 1,
                )
                val badgeText = if (config.isConfigured) {
                    config.effectiveModelId
                } else {
                    stringResource(R.string.ai_copilot_setup_needed)
                }
                val badgeColor = if (config.isConfigured) Am.Cool else Am.Gold
                Box(
                    Modifier
                        .clip(CircleShape)
                        .background(badgeColor.copy(alpha = 0.16f))
                        .border(1.dp, badgeColor.copy(alpha = 0.40f), CircleShape)
                        .clickable(role = Role.Button, onClick = onToggleSettings)
                        .padding(horizontal = 8.dp, vertical = 2.dp),
                ) {
                    Text(
                        badgeText,
                        color = badgeColor,
                        fontSize = 10.sp,
                        fontWeight = FontWeight.SemiBold,
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis,
                    )
                }
            }
        }

        HeaderIconButton(
            icon = if (expanded) AiCopilotIcons.Collapse else AiCopilotIcons.Expand,
            description = stringResource(if (expanded) R.string.ai_copilot_collapse else R.string.ai_copilot_expand),
            onClick = onToggleExpand,
        )
        if (hasMessages && !settingsOpen) {
            HeaderIconButton(
                icon = AiCopilotIcons.Trash,
                description = stringResource(R.string.ai_copilot_clear),
                onClick = onClearChat,
            )
        }
        HeaderIconButton(
            icon = ChromeIcons.Gear,
            description = stringResource(R.string.ai_copilot_settings),
            active = settingsOpen,
            onClick = onToggleSettings,
        )
        HeaderIconButton(
            icon = ChromeIcons.Close,
            description = stringResource(R.string.action_close),
            onClick = onClose,
        )
    }
}

@Composable
private fun HeaderIconButton(
    icon: ImageVector,
    description: String,
    active: Boolean = false,
    onClick: () -> Unit,
) {
    Box(
        Modifier
            .size(32.dp)
            .clip(CircleShape)
            .background(if (active) Am.Accent.copy(alpha = 0.22f) else CopilotCard)
            .border(1.dp, if (active) Am.Accent.copy(alpha = 0.55f) else CopilotBorder, CircleShape)
            .clickable(role = Role.Button, onClick = onClick),
        contentAlignment = Alignment.Center,
    ) {
        Icon(icon, description, Modifier.size(16.dp), tint = if (active) Am.Accent else Color.White)
    }
}

@Composable
private fun CopilotSettingsPanel(
    engine: AiCopilotEngine,
    currentConfig: AiCopilotConfig,
    isTesting: Boolean,
    testMessage: String?,
    testSuccess: Boolean?,
    availableModels: List<String>,
    isFetchingModels: Boolean,
    fetchModelsError: String?,
    homeBridgeMode: Boolean,
    canReturnToChat: Boolean,
    onBackToChat: () -> Unit,
    onSavedClose: () -> Unit,
) {
    var provider by remember(currentConfig) { mutableStateOf(currentConfig.provider) }
    var apiKey by remember(currentConfig) { mutableStateOf(currentConfig.apiKey) }
    var modelId by remember(currentConfig) { mutableStateOf(currentConfig.modelId) }
    var customBaseUrl by remember(currentConfig) { mutableStateOf(currentConfig.customBaseUrl) }
    var thinkingMode by remember(currentConfig) { mutableStateOf(currentConfig.thinkingMode) }
    var autoVisualQa by remember(currentConfig) { mutableStateOf(currentConfig.autoVisualQa) }
    var showKey by remember { mutableStateOf(false) }
    val uiScope = rememberCoroutineScope()

    fun buildDraft(): AiCopilotConfig = AiCopilotConfig(
        provider = provider,
        apiKey = apiKey.trim(),
        modelId = AiCopilotConfig.normalizeModelId(modelId).ifBlank { provider.defaultModelId },
        customBaseUrl = if (provider == AiProvider.OPENAI_COMPATIBLE) customBaseUrl.trim() else "",
        maxToolSteps = currentConfig.maxToolSteps,
        autoVisualQa = autoVisualQa,
        thinkingMode = thinkingMode,
    )

    Column(
        Modifier
            .fillMaxSize()
            .clipToBounds()
            .verticalScroll(rememberScrollState())
            .padding(start = 16.dp, end = 16.dp, top = 16.dp, bottom = 20.dp),
        verticalArrangement = Arrangement.spacedBy(12.dp),
    ) {
        // Provider tabs
        Row(
            Modifier
                .fillMaxWidth()
                .heightIn(min = 40.dp)
                .clip(RoundedCornerShape(12.dp))
                .background(CopilotCard)
                .border(1.dp, CopilotBorder, RoundedCornerShape(12.dp))
                .padding(4.dp),
            horizontalArrangement = Arrangement.spacedBy(4.dp),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            AiProvider.entries.forEach { item ->
                val selected = item == provider
                val label = stringResource(
                    if (item == AiProvider.GEMINI) R.string.ai_copilot_provider_gemini
                    else R.string.ai_copilot_provider_openai,
                )
                Box(
                    Modifier
                        .weight(1f)
                        .heightIn(min = 32.dp)
                        .clip(RoundedCornerShape(9.dp))
                        .background(if (selected) Am.Accent else Color.Transparent)
                        .clickable(role = Role.Tab) {
                            if (provider != item) {
                                provider = item
                                val prevPresets = if (item == AiProvider.GEMINI) AiCopilotConfig.OPENAI_MODEL_PRESETS else AiCopilotConfig.GEMINI_MODEL_PRESETS
                                val cleanModel = AiCopilotConfig.normalizeModelId(modelId)
                                if (cleanModel.isBlank() || cleanModel in prevPresets) {
                                    modelId = item.defaultModelId
                                }
                                engine.clearTestBanner()
                                engine.clearFetchedModels()
                            }
                        }
                        .padding(vertical = 8.dp),
                    contentAlignment = Alignment.Center,
                ) {
                    Text(
                        label,
                        color = if (selected) Am.OnAccent else Color.White.copy(alpha = 0.8f),
                        fontSize = 12.sp,
                        fontWeight = FontWeight.SemiBold,
                        maxLines = 1,
                    )
                }
            }
        }

        // Concise onboarding note
        Box(
            Modifier
                .fillMaxWidth()
                .clip(RoundedCornerShape(12.dp))
                .background(Am.Cool.copy(alpha = 0.10f))
                .border(1.dp, Am.Cool.copy(alpha = 0.28f), RoundedCornerShape(12.dp))
                .padding(11.dp),
        ) {
            Column(verticalArrangement = Arrangement.spacedBy(4.dp)) {
                Text(
                    stringResource(
                        if (provider == AiProvider.GEMINI) R.string.ai_copilot_gemini_hint
                        else R.string.ai_copilot_openai_hint,
                    ),
                    color = Color.White.copy(alpha = 0.90f),
                    fontSize = 12.sp,
                    lineHeight = 17.sp,
                )
                if (homeBridgeMode) {
                    Text(
                        stringResource(R.string.ai_copilot_home_tip),
                        color = Am.Accent,
                        fontSize = 11.sp,
                        fontWeight = FontWeight.Medium,
                    )
                }
            }
        }

        // API Key Input (masked with toggle)
        Column(verticalArrangement = Arrangement.spacedBy(6.dp)) {
            Text(
                stringResource(R.string.ai_copilot_api_key_label),
                color = Color.White.copy(alpha = 0.72f),
                fontSize = 11.sp,
                fontWeight = FontWeight.SemiBold,
            )
            Row(
                Modifier
                    .fillMaxWidth()
                    .clip(RoundedCornerShape(11.dp))
                    .background(CopilotCard)
                    .border(1.dp, CopilotBorder, RoundedCornerShape(11.dp))
                    .padding(horizontal = 12.dp, vertical = 10.dp),
                verticalAlignment = Alignment.CenterVertically,
            ) {
                Box(Modifier.weight(1f)) {
                    if (apiKey.isEmpty()) {
                        Text(
                            stringResource(R.string.ai_copilot_api_key_placeholder),
                            color = Color.White.copy(alpha = 0.35f),
                            fontSize = 13.sp,
                        )
                    }
                    BasicTextField(
                        value = apiKey,
                        onValueChange = { apiKey = it },
                        modifier = Modifier.fillMaxWidth(),
                        singleLine = true,
                        visualTransformation = if (showKey) VisualTransformation.None else PasswordVisualTransformation(),
                        keyboardOptions = KeyboardOptions(
                            keyboardType = KeyboardType.Password,
                            imeAction = ImeAction.Next,
                        ),
                        textStyle = TextStyle(color = Color.White, fontSize = 13.sp).withUiFont(),
                        cursorBrush = SolidColor(Am.Accent),
                    )
                }
                Spacer(Modifier.width(8.dp))
                Box(
                    Modifier
                        .clip(RoundedCornerShape(6.dp))
                        .clickable(role = Role.Button) { showKey = !showKey }
                        .padding(4.dp),
                ) {
                    Icon(
                        if (showKey) AiCopilotIcons.EyeOff else AiCopilotIcons.Eye,
                        stringResource(if (showKey) R.string.ai_copilot_hide_key else R.string.ai_copilot_show_key),
                        Modifier.size(16.dp),
                        tint = Color.White.copy(alpha = 0.70f),
                    )
                }
            }
        }

        // Model presets + live fetched models + custom input
        Column(verticalArrangement = Arrangement.spacedBy(6.dp)) {
            Row(
                Modifier.fillMaxWidth(),
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.SpaceBetween,
            ) {
                Text(
                    stringResource(R.string.ai_copilot_model_label),
                    color = Color.White.copy(alpha = 0.72f),
                    fontSize = 11.sp,
                    fontWeight = FontWeight.SemiBold,
                )
                Box(
                    Modifier
                        .clip(CircleShape)
                        .background(if (isFetchingModels) Am.Accent.copy(alpha = 0.12f) else CopilotCard)
                        .border(1.dp, Am.Accent.copy(alpha = if (isFetchingModels) 0.30f else 0.55f), CircleShape)
                        .clickable(enabled = !isFetchingModels, role = Role.Button) {
                            engine.fetchModels(buildDraft())
                        }
                        .padding(horizontal = 10.dp, vertical = 4.dp),
                ) {
                    Text(
                        stringResource(
                            if (isFetchingModels) R.string.ai_copilot_fetching_models
                            else R.string.ai_copilot_fetch_models,
                        ),
                        color = Am.Accent,
                        fontSize = 11.sp,
                        fontWeight = FontWeight.SemiBold,
                        maxLines = 1,
                    )
                }
            }
            if (!fetchModelsError.isNullOrBlank()) {
                Text(
                    fetchModelsError,
                    color = Am.Warning,
                    fontSize = 11.sp,
                    lineHeight = 15.sp,
                )
            }
            val presets = if (provider == AiProvider.GEMINI) {
                AiCopilotConfig.GEMINI_MODEL_PRESETS
            } else {
                AiCopilotConfig.OPENAI_MODEL_PRESETS
            }
            val modelChips = remember(provider, availableModels) {
                (presets + availableModels).distinct()
            }
            FlowRow(
                horizontalArrangement = Arrangement.spacedBy(6.dp),
                verticalArrangement = Arrangement.spacedBy(6.dp),
            ) {
                modelChips.forEach { preset ->
                    val chosen = AiCopilotConfig.normalizeModelId(modelId) == preset
                    Box(
                        Modifier
                            .clip(CircleShape)
                            .background(if (chosen) Am.Accent.copy(alpha = 0.22f) else CopilotCard)
                            .border(1.dp, if (chosen) Am.Accent else CopilotBorder, CircleShape)
                            .clickable(role = Role.Button) { modelId = preset }
                            .padding(horizontal = 11.dp, vertical = 6.dp),
                    ) {
                        Text(
                            preset,
                            color = if (chosen) Am.Accent else Color.White.copy(alpha = 0.85f),
                            fontSize = 11.sp,
                            fontWeight = FontWeight.Medium,
                        )
                    }
                }
            }
            DarkInputField(
                value = modelId,
                onValueChange = { modelId = it },
                placeholder = stringResource(R.string.ai_copilot_model_placeholder),
            )
        }

        // Base URL for OpenAI-compatible
        if (provider == AiProvider.OPENAI_COMPATIBLE) {
            Column(verticalArrangement = Arrangement.spacedBy(6.dp)) {
                Text(
                    stringResource(R.string.ai_copilot_base_url_label),
                    color = Color.White.copy(alpha = 0.72f),
                    fontSize = 11.sp,
                    fontWeight = FontWeight.SemiBold,
                )
                DarkInputField(
                    value = customBaseUrl,
                    onValueChange = { customBaseUrl = it },
                    placeholder = stringResource(R.string.ai_copilot_base_url_placeholder),
                )
            }
        }

        // Thinking speed chips for Gemini
        if (provider == AiProvider.GEMINI) {
            Column(verticalArrangement = Arrangement.spacedBy(6.dp)) {
                Text(
                    stringResource(R.string.ai_copilot_thinking_label),
                    color = Color.White.copy(alpha = 0.72f),
                    fontSize = 11.sp,
                    fontWeight = FontWeight.SemiBold,
                )
                FlowRow(
                    horizontalArrangement = Arrangement.spacedBy(6.dp),
                    verticalArrangement = Arrangement.spacedBy(6.dp),
                ) {
                    AiThinkingMode.entries.forEach { mode ->
                        val chosen = thinkingMode == mode
                        val labelRes = when (mode) {
                            AiThinkingMode.FAST -> R.string.ai_copilot_thinking_fast
                            AiThinkingMode.BALANCED -> R.string.ai_copilot_thinking_balanced
                            AiThinkingMode.DEEP -> R.string.ai_copilot_thinking_deep
                            AiThinkingMode.OFF -> R.string.ai_copilot_thinking_off
                        }
                        Box(
                            Modifier
                                .clip(CircleShape)
                                .background(if (chosen) Am.Accent.copy(alpha = 0.22f) else CopilotCard)
                                .border(1.dp, if (chosen) Am.Accent else CopilotBorder, CircleShape)
                                .clickable(role = Role.Button) { thinkingMode = mode }
                                .padding(horizontal = 11.dp, vertical = 6.dp),
                        ) {
                            Text(
                                stringResource(labelRes),
                                color = if (chosen) Am.Accent else Color.White.copy(alpha = 0.85f),
                                fontSize = 11.sp,
                                fontWeight = FontWeight.Medium,
                            )
                        }
                    }
                }
                Text(
                    stringResource(R.string.ai_copilot_thinking_desc),
                    color = Color.White.copy(alpha = 0.55f),
                    fontSize = 11.sp,
                    lineHeight = 15.sp,
                )
            }
        }

        // Auto Visual QA toggle
        Row(
            Modifier
                .fillMaxWidth()
                .clip(RoundedCornerShape(12.dp))
                .background(CopilotCard)
                .border(1.dp, CopilotBorder, RoundedCornerShape(12.dp))
                .padding(horizontal = 12.dp, vertical = 10.dp),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            Column(Modifier.weight(1f)) {
                Text(
                    stringResource(R.string.ai_copilot_visual_qa_title),
                    color = Color.White,
                    fontSize = 13.sp,
                    fontWeight = FontWeight.SemiBold,
                )
                Text(
                    stringResource(R.string.ai_copilot_visual_qa_desc),
                    color = Color.White.copy(alpha = 0.60f),
                    fontSize = 11.sp,
                )
            }
            Spacer(Modifier.width(10.dp))
            ThinSwitch(on = autoVisualQa) { autoVisualQa = it }
        }

        // Test connection feedback
        if (!testMessage.isNullOrBlank()) {
            val tint = when (testSuccess) {
                true -> CopilotSuccess
                false -> Am.Warning
                null -> Am.Cool
            }
            Box(
                Modifier
                    .fillMaxWidth()
                    .clip(RoundedCornerShape(10.dp))
                    .background(tint.copy(alpha = 0.14f))
                    .border(1.dp, tint.copy(alpha = 0.45f), RoundedCornerShape(10.dp))
                    .padding(horizontal = 12.dp, vertical = 9.dp),
            ) {
                Text(testMessage, color = Color.White, fontSize = 12.sp, lineHeight = 16.sp)
            }
        }

        // Actions
        Row(
            Modifier.fillMaxWidth(),
            horizontalArrangement = Arrangement.spacedBy(8.dp),
        ) {
            if (canReturnToChat) {
                Box(
                    Modifier
                        .clip(RoundedCornerShape(11.dp))
                        .background(CopilotCard)
                        .border(1.dp, CopilotBorder, RoundedCornerShape(11.dp))
                        .clickable(role = Role.Button, onClick = onBackToChat)
                        .padding(horizontal = 14.dp, vertical = 11.dp),
                    contentAlignment = Alignment.Center,
                ) {
                    Text(
                        stringResource(R.string.ai_copilot_back_to_chat),
                        color = Color.White,
                        fontSize = 12.sp,
                        fontWeight = FontWeight.SemiBold,
                    )
                }
            } else {
                Box(
                    Modifier
                        .clip(RoundedCornerShape(11.dp))
                        .background(CopilotCard)
                        .border(1.dp, CopilotBorder, RoundedCornerShape(11.dp))
                        .clickable(enabled = apiKey.isNotBlank() || provider == AiProvider.OPENAI_COMPATIBLE, role = Role.Button) {
                            engine.updateConfig(buildDraft())
                            onSavedClose()
                        }
                        .padding(horizontal = 14.dp, vertical = 11.dp),
                    contentAlignment = Alignment.Center,
                ) {
                    Text(
                        stringResource(R.string.ai_copilot_save_only),
                        color = Color.White,
                        fontSize = 12.sp,
                        fontWeight = FontWeight.SemiBold,
                    )
                }
            }

            Box(
                Modifier
                    .weight(1f)
                    .clip(RoundedCornerShape(11.dp))
                    .background(if (isTesting) Am.Accent.copy(alpha = 0.55f) else Am.Accent)
                    .clickable(enabled = !isTesting, role = Role.Button) {
                        val draft = buildDraft()
                        engine.testConnection(draft, saveOnSuccess = true) { ok, _ ->
                            if (ok && !homeBridgeMode) {
                                uiScope.launch { onSavedClose() }
                            }
                        }
                    }
                    .padding(horizontal = 14.dp, vertical = 11.dp),
                contentAlignment = Alignment.Center,
            ) {
                Text(
                    stringResource(if (isTesting) R.string.ai_copilot_testing else R.string.ai_copilot_test_and_save),
                    color = Am.OnAccent,
                    fontSize = 13.sp,
                    fontWeight = FontWeight.Bold,
                    maxLines = 1,
                )
            }
        }
    }
}

@Composable
private fun DarkInputField(
    value: String,
    onValueChange: (String) -> Unit,
    placeholder: String,
) {
    Box(
        Modifier
            .fillMaxWidth()
            .clip(RoundedCornerShape(11.dp))
            .background(CopilotCard)
            .border(1.dp, CopilotBorder, RoundedCornerShape(11.dp))
            .padding(horizontal = 12.dp, vertical = 10.dp),
    ) {
        if (value.isEmpty()) {
            Text(placeholder, color = Color.White.copy(alpha = 0.35f), fontSize = 13.sp)
        }
        BasicTextField(
            value = value,
            onValueChange = onValueChange,
            modifier = Modifier.fillMaxWidth(),
            singleLine = true,
            textStyle = TextStyle(color = Color.White, fontSize = 13.sp).withUiFont(),
            cursorBrush = SolidColor(Am.Accent),
        )
    }
}

@Composable
private fun CopilotChatContent(
    isConfigured: Boolean,
    messages: List<AiChatMessage>,
    isGenerating: Boolean,
    statusText: String?,
    promptText: String,
    onPromptChange: (String) -> Unit,
    onSend: (String) -> Unit,
    onStop: () -> Unit,
    onUndoTurn: (Long) -> Unit,
    onRetry: (Long) -> Unit,
    onPreviewImage: (ByteArray) -> Unit,
) {
    val listState = rememberLazyListState()
    LaunchedEffect(messages.size, isGenerating) {
        if (messages.isNotEmpty()) {
            listState.animateScrollToItem(messages.lastIndex)
        }
    }

    Column(Modifier.fillMaxSize()) {
        Box(Modifier.weight(1f).fillMaxWidth()) {
            if (messages.isEmpty()) {
                EmptyCopilotState(
                    onPickPrompt = { quickPrompt ->
                        onSend(quickPrompt)
                    },
                )
            } else {
                LazyColumn(
                    state = listState,
                    modifier = Modifier.fillMaxSize(),
                    contentPadding = PaddingValues(horizontal = 14.dp, vertical = 12.dp),
                    verticalArrangement = Arrangement.spacedBy(10.dp),
                ) {
                    items(messages, key = { it.id }) { msg ->
                        ChatMessageBubble(
                            message = msg,
                            isGenerating = isGenerating,
                            onUndoTurn = { onUndoTurn(msg.id) },
                            onRetry = { onRetry(msg.id) },
                            onPreviewImage = onPreviewImage,
                        )
                    }
                }
            }
        }

        // Bottom status + input bar
        Column(
            Modifier
                .fillMaxWidth()
                .background(CopilotCard)
                .border(1.dp, CopilotBorder, RoundedCornerShape(topStart = 14.dp, topEnd = 14.dp))
                .padding(horizontal = 12.dp, vertical = 10.dp),
            verticalArrangement = Arrangement.spacedBy(8.dp),
        ) {
            AnimatedVisibility(visible = isGenerating && !statusText.isNullOrBlank()) {
                Row(
                    verticalAlignment = Alignment.CenterVertically,
                    horizontalArrangement = Arrangement.spacedBy(7.dp),
                ) {
                    Box(Modifier.size(7.dp).background(Am.Accent, CircleShape))
                    Text(
                        statusText.orEmpty(),
                        color = Am.Accent,
                        fontSize = 11.sp,
                        fontWeight = FontWeight.Medium,
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis,
                    )
                }
            }

            val canSend = promptText.isNotBlank() && isConfigured
            Row(
                Modifier.fillMaxWidth(),
                verticalAlignment = Alignment.Bottom,
                horizontalArrangement = Arrangement.spacedBy(8.dp),
            ) {
                Box(
                    Modifier
                        .weight(1f)
                        .clip(RoundedCornerShape(14.dp))
                        .background(CopilotSurface)
                        .border(1.dp, CopilotBorder, RoundedCornerShape(14.dp))
                        .padding(horizontal = 12.dp, vertical = 10.dp),
                ) {
                    if (promptText.isEmpty()) {
                        Text(
                            stringResource(R.string.ai_copilot_input_placeholder),
                            color = Color.White.copy(alpha = 0.38f),
                            fontSize = 13.sp,
                        )
                    }
                    BasicTextField(
                        value = promptText,
                        onValueChange = onPromptChange,
                        modifier = Modifier.fillMaxWidth(),
                        maxLines = 4,
                        keyboardOptions = KeyboardOptions(imeAction = ImeAction.Send),
                        keyboardActions = KeyboardActions(
                            onSend = {
                                if (!isGenerating && canSend) {
                                    onSend(promptText)
                                }
                            },
                        ),
                        textStyle = TextStyle(color = Color.White, fontSize = 13.sp, lineHeight = 18.sp).withUiFont(),
                        cursorBrush = SolidColor(Am.Accent),
                    )
                }

                if (isGenerating) {
                    Box(
                        Modifier
                            .size(38.dp)
                            .clip(CircleShape)
                            .background(Am.Warning)
                            .clickable(role = Role.Button, onClick = onStop),
                        contentAlignment = Alignment.Center,
                    ) {
                        Icon(
                            AiCopilotIcons.Stop,
                            stringResource(R.string.ai_copilot_stop),
                            Modifier.size(16.dp),
                            tint = Color(0xFF14171F),
                        )
                    }
                } else {
                    Box(
                        Modifier
                            .size(38.dp)
                            .alpha(if (canSend) 1f else 0.42f)
                            .clip(CircleShape)
                            .background(Am.Accent)
                            .clickable(enabled = canSend, role = Role.Button) { onSend(promptText) },
                        contentAlignment = Alignment.Center,
                    ) {
                        Icon(
                            AiCopilotIcons.Send,
                            stringResource(R.string.ai_copilot_send),
                            Modifier.size(16.dp),
                            tint = Am.OnAccent,
                        )
                    }
                }
            }
        }
    }
}

@Composable
private fun EmptyCopilotState(
    onPickPrompt: (String) -> Unit,
) {
    val quickPrompts = listOf(
        stringResource(R.string.ai_copilot_prompt_beats),
        stringResource(R.string.ai_copilot_prompt_rig),
        stringResource(R.string.ai_copilot_prompt_selective),
        stringResource(R.string.ai_copilot_prompt_presets),
    )

    Column(
        Modifier
            .fillMaxSize()
            .verticalScroll(rememberScrollState())
            .padding(horizontal = 16.dp, vertical = 18.dp),
        verticalArrangement = Arrangement.spacedBy(12.dp),
    ) {
        Column(verticalArrangement = Arrangement.spacedBy(4.dp)) {
            Text(
                stringResource(R.string.ai_copilot_empty_title),
                color = Color.White,
                fontSize = 15.sp,
                fontWeight = FontWeight.Bold,
            )
            Text(
                stringResource(R.string.ai_copilot_empty_subtitle),
                color = Color.White.copy(alpha = 0.65f),
                fontSize = 12.sp,
                lineHeight = 17.sp,
            )
        }

        FlowRow(
            horizontalArrangement = Arrangement.spacedBy(8.dp),
            verticalArrangement = Arrangement.spacedBy(8.dp),
        ) {
            quickPrompts.forEach { prompt ->
                Row(
                    Modifier
                        .clip(RoundedCornerShape(12.dp))
                        .background(CopilotCard)
                        .border(1.dp, CopilotBorder, RoundedCornerShape(12.dp))
                        .clickable(role = Role.Button) { onPickPrompt(prompt) }
                        .padding(horizontal = 11.dp, vertical = 8.dp),
                    verticalAlignment = Alignment.CenterVertically,
                    horizontalArrangement = Arrangement.spacedBy(6.dp),
                ) {
                    Icon(AiCopilotIcons.Sparkle, null, Modifier.size(13.dp), tint = Am.Accent)
                    Text(prompt, color = Color.White.copy(alpha = 0.92f), fontSize = 12.sp)
                }
            }
        }
    }
}

@Composable
private fun ChatMessageBubble(
    message: AiChatMessage,
    isGenerating: Boolean,
    onUndoTurn: () -> Unit,
    onRetry: () -> Unit,
    onPreviewImage: (ByteArray) -> Unit,
) {
    val isUser = message.role == AiMessageRole.USER
    val isError = message.role == AiMessageRole.ERROR
    var toolsExpanded by remember(message.id) { mutableStateOf(false) }

    val bubbleBg = when {
        isUser -> Am.Accent.copy(alpha = 0.18f)
        isError -> Am.Warning.copy(alpha = 0.14f)
        else -> CopilotCard
    }
    val bubbleBorder = when {
        isUser -> Am.Accent.copy(alpha = 0.42f)
        isError -> Am.Warning.copy(alpha = 0.45f)
        else -> CopilotBorder
    }

    Box(
        Modifier.fillMaxWidth(),
        contentAlignment = if (isUser) Alignment.CenterEnd else Alignment.CenterStart,
    ) {
        Column(
            Modifier
                .widthIn(max = 520.dp)
                .clip(RoundedCornerShape(15.dp))
                .background(bubbleBg)
                .border(1.dp, bubbleBorder, RoundedCornerShape(15.dp))
                .padding(horizontal = 12.dp, vertical = 10.dp),
            verticalArrangement = Arrangement.spacedBy(8.dp),
        ) {
            if (message.toolEvents.isNotEmpty()) {
                FlowRow(
                    horizontalArrangement = Arrangement.spacedBy(6.dp),
                    verticalArrangement = Arrangement.spacedBy(6.dp),
                ) {
                    message.toolEvents.forEach { event ->
                        ToolActivityPill(
                            event = event,
                            expanded = toolsExpanded,
                            onClick = { toolsExpanded = !toolsExpanded },
                        )
                    }
                }

                AnimatedVisibility(visible = toolsExpanded) {
                    Column(
                        Modifier
                            .fillMaxWidth()
                            .clip(RoundedCornerShape(9.dp))
                            .background(Color.Black.copy(alpha = 0.28f))
                            .padding(horizontal = 9.dp, vertical = 7.dp),
                        verticalArrangement = Arrangement.spacedBy(4.dp),
                    ) {
                        message.toolEvents.forEach { ev ->
                            val mark = if (ev.success) "✓" else "✕"
                            Text(
                                "$mark ${ev.summary} (${ev.durationMs}ms)",
                                color = if (ev.success) Color.White.copy(alpha = 0.80f) else Am.Warning,
                                fontSize = 11.sp,
                                maxLines = 2,
                                overflow = TextOverflow.Ellipsis,
                            )
                        }
                    }
                }

                val renderedFrames = remember(message.toolEvents) {
                    message.toolEvents.mapNotNull { it.previewPngBytes }
                }
                if (renderedFrames.isNotEmpty()) {
                    val lastFrame = renderedFrames.last()
                    RenderedFrameThumbnail(
                        bytes = lastFrame,
                        onClick = { onPreviewImage(lastFrame) },
                    )
                }
            }

            if (message.text.isNotBlank()) {
                Text(
                    message.text,
                    color = if (isError) Am.Warning else Color.White,
                    fontSize = 13.sp,
                    lineHeight = 18.sp,
                )
            }

            val showRetry = isError && !message.retryPrompt.isNullOrBlank()
            if (showRetry || message.didMutateScene) {
                Row(
                    Modifier.fillMaxWidth(),
                    horizontalArrangement = Arrangement.spacedBy(8.dp, Alignment.End),
                    verticalAlignment = Alignment.CenterVertically,
                ) {
                    if (message.didMutateScene) {
                        if (message.isUndone) {
                            Text(
                                stringResource(R.string.ai_copilot_undone),
                                color = Color.White.copy(alpha = 0.50f),
                                fontSize = 11.sp,
                                fontWeight = FontWeight.Medium,
                            )
                        } else {
                            Row(
                                Modifier
                                    .clip(CircleShape)
                                    .background(Am.Accent.copy(alpha = 0.16f))
                                    .border(1.dp, Am.Accent.copy(alpha = 0.45f), CircleShape)
                                    .clickable(role = Role.Button, onClick = onUndoTurn)
                                    .padding(horizontal = 10.dp, vertical = 4.dp),
                                verticalAlignment = Alignment.CenterVertically,
                                horizontalArrangement = Arrangement.spacedBy(4.dp),
                            ) {
                                Icon(ChromeIcons.Undo, null, Modifier.size(12.dp), tint = Am.Accent)
                                Text(
                                    stringResource(R.string.ai_copilot_undo_turn),
                                    color = Am.Accent,
                                    fontSize = 11.sp,
                                    fontWeight = FontWeight.SemiBold,
                                )
                            }
                        }
                    }
                    if (showRetry) {
                        Row(
                            Modifier
                                .alpha(if (isGenerating) 0.45f else 1f)
                                .clip(CircleShape)
                                .background(Am.Warning.copy(alpha = 0.18f))
                                .border(1.dp, Am.Warning.copy(alpha = 0.55f), CircleShape)
                                .clickable(enabled = !isGenerating, role = Role.Button, onClick = onRetry)
                                .padding(horizontal = 10.dp, vertical = 4.dp),
                            verticalAlignment = Alignment.CenterVertically,
                            horizontalArrangement = Arrangement.spacedBy(4.dp),
                        ) {
                            Icon(AiCopilotIcons.Retry, null, Modifier.size(12.dp), tint = Am.Warning)
                            Text(
                                stringResource(R.string.ai_copilot_retry),
                                color = Am.Warning,
                                fontSize = 11.sp,
                                fontWeight = FontWeight.SemiBold,
                            )
                        }
                    }
                }
            }
        }
    }
}

@Composable
private fun ToolActivityPill(
    event: AiToolEvent,
    expanded: Boolean,
    onClick: () -> Unit,
) {
    val tint = if (event.success) CopilotSuccess else Am.Warning
    val mark = if (event.success) "✓" else "✕"
    Row(
        Modifier
            .clip(CircleShape)
            .background(Color.Black.copy(alpha = 0.30f))
            .border(1.dp, tint.copy(alpha = if (expanded) 0.55f else 0.30f), CircleShape)
            .clickable(role = Role.Button, onClick = onClick)
            .padding(horizontal = 9.dp, vertical = 4.dp),
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(5.dp),
    ) {
        Box(Modifier.size(6.dp).background(tint, CircleShape))
        Text(
            "${event.summary} $mark",
            color = Color.White.copy(alpha = 0.90f),
            fontSize = 10.sp,
            fontWeight = FontWeight.Medium,
            maxLines = 1,
            overflow = TextOverflow.Ellipsis,
        )
        Icon(
            if (expanded) HomeIcons.ChevronUp else HomeIcons.ChevronDown,
            null,
            Modifier.size(11.dp),
            tint = Color.White.copy(alpha = 0.6f),
        )
    }
}

@Composable
private fun RenderedFrameThumbnail(
    bytes: ByteArray,
    onClick: () -> Unit,
) {
    val bitmap by produceState<ImageBitmap?>(null, bytes) {
        value = withContext(Dispatchers.IO) {
            runCatching { BitmapFactory.decodeByteArray(bytes, 0, bytes.size)?.asImageBitmap() }.getOrNull()
        }
    }
    bitmap?.let { img ->
        Column(verticalArrangement = Arrangement.spacedBy(4.dp)) {
            Text(
                stringResource(R.string.ai_copilot_rendered_frame),
                color = Color.White.copy(alpha = 0.60f),
                fontSize = 10.sp,
                fontWeight = FontWeight.Medium,
            )
            Image(
                bitmap = img,
                contentDescription = stringResource(R.string.ai_copilot_rendered_frame),
                modifier = Modifier
                    .widthIn(max = 220.dp)
                    .heightIn(max = 150.dp)
                    .clip(RoundedCornerShape(10.dp))
                    .border(1.dp, CopilotBorder, RoundedCornerShape(10.dp))
                    .clickable(role = Role.Button, onClick = onClick),
                contentScale = ContentScale.Fit,
            )
        }
    }
}

@Composable
private fun FrameZoomDialog(
    bytes: ByteArray,
    onDismiss: () -> Unit,
) {
    val bitmap by produceState<ImageBitmap?>(null, bytes) {
        value = withContext(Dispatchers.IO) {
            runCatching { BitmapFactory.decodeByteArray(bytes, 0, bytes.size)?.asImageBitmap() }.getOrNull()
        }
    }
    Box(
        Modifier
            .fillMaxSize()
            .background(Color.Black.copy(alpha = 0.86f))
            .clickable(onClick = onDismiss)
            .padding(24.dp),
        contentAlignment = Alignment.Center,
    ) {
        bitmap?.let { img ->
            Image(
                bitmap = img,
                contentDescription = stringResource(R.string.ai_copilot_rendered_frame),
                modifier = Modifier
                    .fillMaxWidth()
                    .clip(RoundedCornerShape(14.dp))
                    .border(1.dp, CopilotBorder, RoundedCornerShape(14.dp)),
                contentScale = ContentScale.Fit,
            )
        }
    }
}
