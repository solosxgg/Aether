package app.absentmotion.ui.editor

import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.safeDrawing
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.layout.windowInsetsPadding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Icon
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableLongStateOf
import androidx.compose.runtime.mutableStateListOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.compose.ui.window.Dialog
import androidx.compose.ui.window.DialogProperties
import app.absentmotion.R
import app.absentmotion.audio.soundUri
import app.absentmotion.editor.EditorState
import app.absentmotion.library.BuiltInTextAnimatorPresets
import app.absentmotion.library.TextAnimatorPresetStore
import app.absentmotion.lyrics.LyricAnimatorChoice
import app.absentmotion.lyrics.LyricAudioSync
import app.absentmotion.lyrics.LyricLine
import app.absentmotion.lyrics.LyricsLayerBuilder
import app.absentmotion.lyrics.cleanTrackSuggestion
import app.absentmotion.model.content
import app.absentmotion.platform.LocalContext
import app.absentmotion.ui.adaptive.deskLayout
import app.absentmotion.ui.lyrics.LyricsFinderBody
import app.absentmotion.ui.lyrics.LyricsFinderUiState
import app.absentmotion.ui.theme.Am
import kotlinx.coroutines.delay

@Composable
internal fun LyricsFinderSheet(
    state: EditorState,
    onClose: () -> Unit,
) {
    val context = LocalContext.current
    val ui = remember { LyricsFinderUiState() }
    var tapSyncActive by remember { mutableStateOf(false) }

    val templateLayer = remember(state.selectedId) {
        state.selected?.takeIf { it.kind == "text" }
    }
    LaunchedEffect(templateLayer?.id) {
        if (templateLayer != null && templateLayer.content.isBlank()) {
            ui.replaceSelectedLayer = true
        }
    }

    val audioLayers = remember(state.scene) {
        state.scene.layers.filter { it.soundUri != null }
    }
    val suggestions = remember(audioLayers) {
        audioLayers.mapNotNull { layer ->
            val raw = layer.label.ifBlank { layer.node["src"]?.substringAfterLast('/') ?: "" }
            cleanTrackSuggestion(raw).takeIf { it.length >= 2 }
        }.distinct()
    }
    val audioEndMs = (audioLayers.firstOrNull() ?: state.scene.layers.firstOrNull { it.kind == "video" })?.endTime

    var animatorChoices by remember { mutableStateOf<List<LyricAnimatorChoice>>(emptyList()) }
    LaunchedEffect(Unit) {
        val userPresets = TextAnimatorPresetStore.load(context)
        animatorChoices = userPresets.map { LyricAnimatorChoice.User(it) } +
            BuiltInTextAnimatorPresets.map { LyricAnimatorChoice.BuiltIn(it) }
    }

    fun commitLayers(finalLines: List<LyricLine>, audioEnd: Int?) {
        val layers = LyricsLayerBuilder.buildLayers(
            scene = state.scene,
            lines = finalLines,
            template = templateLayer,
            animator = ui.selectedAnimator,
            audioEndMs = audioEnd,
        )
        if (layers.isEmpty()) return
        val replaceId = if (ui.replaceSelectedLayer) templateLayer?.id else null
        state.edit { scene -> LyricsLayerBuilder.applyToScene(scene, layers, replaceId) }
        state.selectedId = layers.first().id
        onClose()
    }

    fun applyStandard() {
        val displayed = ui.displayLines()
        if (displayed.isEmpty()) return
        val rebased = LyricAudioSync.rebaseLines(
            lines = displayed,
            startIndex = ui.startLineIndex,
            endIndex = ui.endLineIndex,
            anchorMs = state.timeMs,
            offsetMs = ui.offsetMs,
            speed = ui.speed,
        )
        val finalLines = LyricAudioSync.splitLinesByMode(rebased, ui.splitMode, ui.bridgeGaps)
        commitLayers(finalLines, audioEndMs)
    }

    Dialog(
        onDismissRequest = { onClose() },
        properties = DialogProperties(usePlatformDefaultWidth = false, decorFitsSystemWindows = false, dismissOnClickOutside = false),
    ) {
        BoxWithConstraints(
            Modifier.fillMaxSize().pointerInput(Unit) { detectTapGestures { if (!tapSyncActive) onClose() } }
                .windowInsetsPadding(WindowInsets.safeDrawing),
            contentAlignment = if (deskLayout) Alignment.Center else Alignment.BottomCenter,
        ) {
            val sheetMax = (maxHeight * 0.88f)
            Column(
                Modifier.widthIn(max = 560.dp).fillMaxWidth().heightIn(max = sheetMax)
                    .clip(RoundedCornerShape(topStart = 18.dp, topEnd = 18.dp, bottomStart = if (deskLayout) 18.dp else 0.dp, bottomEnd = if (deskLayout) 18.dp else 0.dp))
                    .background(Am.Panel)
                    .pointerInput(Unit) { detectTapGestures { } }
                    .padding(16.dp),
            ) {
                Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.SpaceBetween, verticalAlignment = Alignment.CenterVertically) {
                    Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                        Icon(TextIcons.Lyrics, null, Modifier.size(20.dp), tint = Am.Accent)
                        Text(stringResource(R.string.lyrics_finder_title), color = Am.OnDark, fontSize = 17.sp, fontWeight = FontWeight.Bold)
                    }
                    Text(
                        stringResource(R.string.action_close),
                        color = Am.OnDarkDim,
                        fontSize = 14.sp,
                        modifier = Modifier.clickable {
                            state.playing = false
                            onClose()
                        }.padding(4.dp),
                    )
                }
                Spacer(Modifier.height(12.dp))

                if (tapSyncActive) {
                    val displayed = ui.displayLines()
                    val sliceLines = if (displayed.isEmpty()) {
                        emptyList()
                    } else {
                        displayed.subList(
                            ui.startLineIndex.coerceIn(0, displayed.lastIndex),
                            ui.endLineIndex.coerceIn(ui.startLineIndex, displayed.lastIndex) + 1,
                        )
                    }
                    val tokens = LyricAudioSync.tokenTexts(sliceLines, ui.splitMode)
                    TapToSyncPanel(
                        state = state,
                        tokens = tokens,
                        onBack = { state.playing = false; tapSyncActive = false },
                        onApply = { synced -> state.playing = false; commitLayers(synced, audioEndMs) },
                    )
                } else {
                    Column(Modifier.weight(1f, fill = false).verticalScroll(rememberScrollState())) {
                        LyricsFinderBody(
                            ui = ui,
                            dark = true,
                            suggestions = suggestions,
                            animatorChoices = animatorChoices,
                            showSyncControls = true,
                            showReplaceToggle = templateLayer != null,
                        )
                    }
                    if (ui.rawLines.isNotEmpty()) {
                        Spacer(Modifier.height(12.dp))
                        Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                            Box(
                                Modifier.weight(1f).clip(RoundedCornerShape(10.dp))
                                    .background(Am.Button)
                                    .border(1.5.dp, Am.Accent, RoundedCornerShape(10.dp))
                                    .clickable { tapSyncActive = true }
                                    .padding(vertical = 12.dp),
                                contentAlignment = Alignment.Center,
                            ) {
                                Text(stringResource(R.string.lyrics_tap_to_sync), color = Am.Accent, fontSize = 14.sp, fontWeight = FontWeight.Bold)
                            }
                            Box(
                                Modifier.weight(1f).clip(RoundedCornerShape(10.dp))
                                    .background(Am.Accent)
                                    .clickable { applyStandard() }
                                    .padding(vertical = 12.dp),
                                contentAlignment = Alignment.Center,
                            ) {
                                Text(stringResource(R.string.lyrics_apply_timeline), color = Am.OnAccent, fontSize = 14.sp, fontWeight = FontWeight.Bold)
                            }
                        }
                    }
                }
            }
        }
    }
}

private data class TapEntry(
    val startMs: Int,
    val endMs: Int? = null,
)

private fun formatTenths(ms: Int): String {
    val safe = ms.coerceAtLeast(0)
    val totalSec = safe / 1000
    val min = totalSec / 60
    val sec = totalSec % 60
    val tenth = (safe % 1000) / 100
    return "${min.toString().padStart(2, '0')}:${sec.toString().padStart(2, '0')}.$tenth"
}

@Composable
private fun TapToSyncPanel(
    state: EditorState,
    tokens: List<String>,
    onBack: () -> Unit,
    onApply: (List<LyricLine>) -> Unit,
) {
    val anchorMs = remember { state.timeMs }
    var isPlaying by remember { mutableStateOf(true) }
    var clockBaseMs by remember { mutableIntStateOf(anchorMs) }
    var clockStartNano by remember { mutableLongStateOf(System.nanoTime()) }
    var currentMs by remember { mutableIntStateOf(anchorMs) }
    val entries = remember { mutableStateListOf<TapEntry>() }

    LaunchedEffect(isPlaying, clockBaseMs) {
        if (isPlaying) {
            state.stepTo(state.scene.frameAt(clockBaseMs))
            clockStartNano = System.nanoTime()
            state.playing = true
            while (isPlaying) {
                currentMs = clockBaseMs + ((System.nanoTime() - clockStartNano) / 1_000_000L).toInt()
                delay(16L)
            }
        } else {
            state.playing = false
        }
    }

    DisposableEffect(Unit) {
        onDispose { state.playing = false }
    }

    fun togglePlayPause() {
        if (isPlaying) {
            clockBaseMs = currentMs
            isPlaying = false
            state.playing = false
            state.stepTo(state.scene.frameAt(clockBaseMs))
        } else {
            clockBaseMs = currentMs
            isPlaying = true
        }
    }

    fun commitTapSync() {
        if (entries.isEmpty()) return
        val result = entries.mapIndexed { idx, entry ->
            val fallbackEnd = entries.getOrNull(idx + 1)?.startMs
                ?: maxOf(entry.startMs + 80, if (currentMs > entry.startMs + 80) currentMs else entry.startMs + 1500)
            val endMs = (entry.endMs ?: fallbackEnd).coerceAtLeast(entry.startMs + 80)
            LyricLine(entry.startMs, endMs, tokens[idx])
        }
        onApply(result)
    }

    fun handleTap() {
        if (tokens.isEmpty()) return
        val lastPrev = entries.lastOrNull()?.let { it.endMs ?: it.startMs } ?: (anchorMs - 60)
        val stampMs = maxOf(currentMs, lastPrev + 60)
        if (entries.size < tokens.size) {
            if (entries.isNotEmpty() && entries.last().endMs == null) {
                entries[entries.lastIndex] = entries.last().copy(endMs = stampMs)
            }
            entries += TapEntry(startMs = stampMs, endMs = null)
        } else {
            val last = entries.last()
            entries[entries.lastIndex] = last.copy(endMs = maxOf(last.startMs + 80, stampMs))
            commitTapSync()
        }
    }

    fun handleGap() {
        if (entries.isEmpty()) return
        val last = entries.last()
        if (last.endMs == null) {
            entries[entries.lastIndex] = last.copy(endMs = maxOf(last.startMs + 80, currentMs))
        }
    }

    fun handleUndo() {
        if (entries.isEmpty()) return
        val last = entries.last()
        if (last.endMs != null) {
            entries[entries.lastIndex] = last.copy(endMs = null)
        } else {
            entries.removeAt(entries.lastIndex)
        }
    }

    fun handleRestart() {
        entries.clear()
        clockBaseMs = anchorMs
        currentMs = anchorMs
        clockStartNano = System.nanoTime()
        state.stepTo(state.scene.frameAt(anchorMs))
        if (!isPlaying) isPlaying = true
    }

    val waitingFinalEnd = tokens.isNotEmpty() && entries.size >= tokens.size
    val displayIdx = entries.size.coerceAtMost((tokens.size - 1).coerceAtLeast(0))
    val currentToken = if (waitingFinalEnd) tokens.lastOrNull() else tokens.getOrNull(displayIdx)
    val latestHandleTap by rememberUpdatedState(::handleTap)

    Column(Modifier.fillMaxWidth(), horizontalAlignment = Alignment.CenterHorizontally, verticalArrangement = Arrangement.spacedBy(12.dp)) {
        Row(
            Modifier.fillMaxWidth(),
            horizontalArrangement = Arrangement.SpaceBetween,
            verticalAlignment = Alignment.CenterVertically,
        ) {
            Box(
                Modifier.clip(RoundedCornerShape(8.dp))
                    .background(Am.Button)
                    .clickable { togglePlayPause() }
                    .padding(horizontal = 12.dp, vertical = 7.dp),
                contentAlignment = Alignment.Center,
            ) {
                Icon(
                    if (isPlaying) ChromeIcons.Pause else ChromeIcons.Play,
                    null,
                    Modifier.size(18.dp),
                    tint = Am.OnDark,
                )
            }
            Text(
                formatTenths(currentMs),
                color = Am.Accent,
                fontSize = 22.sp,
                fontWeight = FontWeight.Bold,
            )
            Text(
                "${entries.size} / ${tokens.size}",
                color = Am.OnDarkDim,
                fontSize = 12.sp,
                fontWeight = FontWeight.SemiBold,
            )
        }

        Box(
            Modifier.fillMaxWidth().clip(RoundedCornerShape(12.dp)).background(Am.Field).padding(16.dp),
            contentAlignment = Alignment.Center,
        ) {
            Column(horizontalAlignment = Alignment.CenterHorizontally, verticalArrangement = Arrangement.spacedBy(6.dp)) {
                Text(
                    currentToken ?: stringResource(R.string.lyrics_tap_done),
                    color = Am.OnDark,
                    fontSize = 24.sp,
                    fontWeight = FontWeight.Bold,
                    textAlign = TextAlign.Center,
                    maxLines = 2,
                    overflow = TextOverflow.Ellipsis,
                )
                if (waitingFinalEnd) {
                    Text(
                        stringResource(R.string.lyrics_tap_final_end),
                        color = Am.Accent,
                        fontSize = 13.sp,
                        fontWeight = FontWeight.SemiBold,
                        textAlign = TextAlign.Center,
                    )
                } else {
                    tokens.getOrNull(displayIdx + 1)?.let { next1 ->
                        Text(next1, color = Am.OnDarkDim, fontSize = 14.sp, textAlign = TextAlign.Center, maxLines = 1, overflow = TextOverflow.Ellipsis)
                    }
                    tokens.getOrNull(displayIdx + 2)?.let { next2 ->
                        Text(next2, color = Am.OnDarkDim.copy(alpha = 0.7f), fontSize = 12.sp, textAlign = TextAlign.Center, maxLines = 1, overflow = TextOverflow.Ellipsis)
                    }
                }
            }
        }

        Box(
            Modifier.size(124.dp).clip(CircleShape)
                .background(if (tokens.isEmpty()) Am.Button else Am.Accent)
                .border(3.dp, Am.OnDark.copy(alpha = 0.28f), CircleShape)
                .pointerInput(tokens.isNotEmpty()) {
                    if (tokens.isNotEmpty()) {
                        detectTapGestures(onPress = { latestHandleTap() })
                    }
                },
            contentAlignment = Alignment.Center,
        ) {
            Text(
                stringResource(R.string.lyrics_tap_button),
                color = if (tokens.isEmpty()) Am.OnDarkDim else Am.OnAccent,
                fontSize = 24.sp,
                fontWeight = FontWeight.ExtraBold,
            )
        }

        Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            Box(
                Modifier.weight(1f).clip(RoundedCornerShape(8.dp)).background(Am.Button)
                    .clickable(enabled = entries.isNotEmpty()) { handleUndo() }
                    .padding(vertical = 9.dp),
                contentAlignment = Alignment.Center,
            ) {
                Text(stringResource(R.string.lyrics_tap_undo), color = if (entries.isNotEmpty()) Am.OnDark else Am.OnDarkDim, fontSize = 12.sp, fontWeight = FontWeight.Medium)
            }
            val canGap = entries.isNotEmpty() && entries.last().endMs == null
            Box(
                Modifier.weight(1f).clip(RoundedCornerShape(8.dp)).background(Am.Button)
                    .clickable(enabled = canGap) { handleGap() }
                    .padding(vertical = 9.dp),
                contentAlignment = Alignment.Center,
            ) {
                Text(stringResource(R.string.lyrics_tap_gap), color = if (canGap) Am.OnDark else Am.OnDarkDim, fontSize = 12.sp, fontWeight = FontWeight.Medium)
            }
            Box(
                Modifier.weight(1f).clip(RoundedCornerShape(8.dp)).background(Am.Button)
                    .clickable { handleRestart() }
                    .padding(vertical = 9.dp),
                contentAlignment = Alignment.Center,
            ) {
                Text(stringResource(R.string.lyrics_tap_restart), color = Am.OnDark, fontSize = 12.sp, fontWeight = FontWeight.Medium)
            }
        }

        Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            Box(
                Modifier.weight(1f).clip(RoundedCornerShape(8.dp)).background(Am.Button)
                    .clickable { onBack() }
                    .padding(vertical = 10.dp),
                contentAlignment = Alignment.Center,
            ) {
                Text(stringResource(R.string.home_back), color = Am.OnDark, fontSize = 13.sp)
            }
            Box(
                Modifier.weight(1.4f).clip(RoundedCornerShape(8.dp))
                    .background(if (entries.isNotEmpty()) Am.Accent else Am.Button)
                    .clickable(enabled = entries.isNotEmpty()) { commitTapSync() }
                    .padding(vertical = 10.dp),
                contentAlignment = Alignment.Center,
            ) {
                Text(stringResource(R.string.done), color = if (entries.isNotEmpty()) Am.OnAccent else Am.OnDarkDim, fontSize = 13.sp, fontWeight = FontWeight.Bold)
            }
        }
    }
}
