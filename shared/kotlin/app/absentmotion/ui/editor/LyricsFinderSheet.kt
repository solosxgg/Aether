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
import androidx.compose.material3.CircularProgressIndicator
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
import androidx.compose.runtime.rememberCoroutineScope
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
import app.absentmotion.lyrics.LrcParser
import app.absentmotion.lyrics.LyricAnimatorChoice
import app.absentmotion.lyrics.LyricAudioSync
import app.absentmotion.lyrics.LyricLine
import app.absentmotion.lyrics.LyricOnsetInfo
import app.absentmotion.lyrics.LyricsLayerBuilder
import app.absentmotion.lyrics.cleanTrackSuggestion
import app.absentmotion.model.content
import app.absentmotion.platform.LocalContext
import app.absentmotion.ui.adaptive.deskLayout
import app.absentmotion.ui.lyrics.LyricsFinderBody
import app.absentmotion.ui.lyrics.LyricsFinderUiState
import app.absentmotion.ui.theme.Am
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch

@Composable
internal fun LyricsFinderSheet(
    state: EditorState,
    onClose: () -> Unit,
) {
    val context = LocalContext.current
    val scope = rememberCoroutineScope()
    val ui = remember { LyricsFinderUiState() }
    var applying by remember { mutableStateOf(false) }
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
        if (displayed.isEmpty() || applying) return
        applying = true
        scope.launch {
            try {
                val anchorMs = state.timeMs
                val rebased = LyricAudioSync.rebaseLines(
                    lines = displayed,
                    startIndex = ui.startLineIndex,
                    endIndex = ui.endLineIndex,
                    anchorMs = anchorMs,
                    offsetMs = ui.offsetMs,
                    speed = ui.speed,
                )
                val primaryAudio = audioLayers.firstOrNull()
                val audioUri = primaryAudio?.soundUri
                val info = if (primaryAudio != null && audioUri != null && rebased.isNotEmpty()) {
                    val winStart = rebased.first().startMs ?: anchorMs
                    val winEnd = rebased.last().endMs ?: (winStart + 10_000)
                    LyricAudioSync.extractAudioOnsetsMs(context, audioUri, primaryAudio.startTime, winStart, winEnd)
                } else {
                    LyricOnsetInfo(emptyList(), emptyList())
                }
                val timed = if (info.vocalOnsetsMs.isNotEmpty()) {
                    LyricAudioSync.applyVocalTiming(rebased, info.vocalOnsetsMs)
                } else {
                    rebased
                }
                val finalLines = LyricAudioSync.splitLinesByMode(timed, info.vocalOnsetsMs, ui.splitMode)
                commitLayers(finalLines, audioEndMs)
            } finally {
                applying = false
            }
        }
    }

    Dialog(
        onDismissRequest = { if (!applying) onClose() },
        properties = DialogProperties(usePlatformDefaultWidth = false, decorFitsSystemWindows = false, dismissOnClickOutside = false),
    ) {
        BoxWithConstraints(
            Modifier.fillMaxSize().pointerInput(Unit) { detectTapGestures { if (!applying && !tapSyncActive) onClose() } }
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
                        modifier = Modifier.clickable(enabled = !applying) {
                            state.playing = false
                            onClose()
                        }.padding(4.dp),
                    )
                }
                Spacer(Modifier.height(12.dp))

                if (tapSyncActive) {
                    val sliceLines = ui.displayLines().subList(
                        ui.startLineIndex.coerceIn(0, ui.displayLines().lastIndex),
                        ui.endLineIndex.coerceIn(ui.startLineIndex, ui.displayLines().lastIndex) + 1,
                    )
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
                            onTapToSync = { tapSyncActive = true },
                        )
                    }
                    if (ui.rawLines.isNotEmpty()) {
                        Spacer(Modifier.height(12.dp))
                        Box(
                            Modifier.fillMaxWidth().clip(RoundedCornerShape(10.dp))
                                .background(Am.Accent)
                                .clickable(enabled = !applying) { applyStandard() }
                                .padding(vertical = 12.dp),
                            contentAlignment = Alignment.Center,
                        ) {
                            if (applying) {
                                CircularProgressIndicator(Modifier.size(18.dp), color = Am.OnAccent, strokeWidth = 2.dp)
                            } else {
                                Text(stringResource(R.string.lyrics_apply_timeline), color = Am.OnAccent, fontSize = 14.sp, fontWeight = FontWeight.Bold)
                            }
                        }
                    }
                }
            }
        }
    }
}

@Composable
private fun TapToSyncPanel(
    state: EditorState,
    tokens: List<String>,
    onBack: () -> Unit,
    onApply: (List<LyricLine>) -> Unit,
) {
    val anchorMs = remember { state.timeMs }
    var started by remember { mutableStateOf(false) }
    var startNano by remember { mutableLongStateOf(0L) }
    var elapsedMs by remember { mutableIntStateOf(0) }
    val stamps = remember { mutableStateListOf<Int>() }

    LaunchedEffect(started) {
        if (!started) return@LaunchedEffect
        state.stepTo(state.scene.frameAt(anchorMs))
        state.playing = true
        while (started) {
            elapsedMs = ((System.nanoTime() - startNano) / 1_000_000L).toInt()
            delay(16L)
        }
    }

    DisposableEffect(Unit) {
        onDispose { state.playing = false }
    }

    val currentIdx = stamps.size
    val finished = currentIdx >= tokens.size

    Column(Modifier.fillMaxWidth(), horizontalAlignment = Alignment.CenterHorizontally, verticalArrangement = Arrangement.spacedBy(12.dp)) {
        Text(
            LrcParser.formatTimestamp(anchorMs + elapsedMs),
            color = Am.Accent,
            fontSize = 20.sp,
            fontWeight = FontWeight.Bold,
        )

        Box(
            Modifier.fillMaxWidth().clip(RoundedCornerShape(12.dp)).background(Am.Field).padding(16.dp),
            contentAlignment = Alignment.Center,
        ) {
            Column(horizontalAlignment = Alignment.CenterHorizontally, verticalArrangement = Arrangement.spacedBy(6.dp)) {
                Text(
                    tokens.getOrNull(currentIdx) ?: stringResource(R.string.lyrics_tap_done),
                    color = Am.OnDark,
                    fontSize = 20.sp,
                    fontWeight = FontWeight.Bold,
                    textAlign = TextAlign.Center,
                    maxLines = 2,
                    overflow = TextOverflow.Ellipsis,
                )
                tokens.getOrNull(currentIdx + 1)?.let { next ->
                    Text(next, color = Am.OnDarkDim, fontSize = 13.sp, textAlign = TextAlign.Center, maxLines = 1, overflow = TextOverflow.Ellipsis)
                }
                Text(
                    "${stamps.size} / ${tokens.size}",
                    color = Am.OnDarkDim,
                    fontSize = 11.sp,
                )
            }
        }

        Box(
            Modifier.size(116.dp).clip(CircleShape)
                .background(if (finished) Am.Button else Am.Accent)
                .border(3.dp, Am.OnDark.copy(alpha = 0.25f), CircleShape)
                .clickable(enabled = !finished) {
                    if (!started) {
                        startNano = System.nanoTime()
                        started = true
                        stamps += anchorMs
                    } else {
                        val now = anchorMs + ((System.nanoTime() - startNano) / 1_000_000L).toInt()
                        val minNext = (stamps.lastOrNull() ?: anchorMs) + 60
                        stamps += maxOf(now, minNext)
                    }
                },
            contentAlignment = Alignment.Center,
        ) {
            Text(
                stringResource(R.string.lyrics_tap_button),
                color = if (finished) Am.OnDarkDim else Am.OnAccent,
                fontSize = 22.sp,
                fontWeight = FontWeight.ExtraBold,
            )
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
                Modifier.weight(1f).clip(RoundedCornerShape(8.dp)).background(Am.Button)
                    .clickable(enabled = stamps.isNotEmpty()) { if (stamps.isNotEmpty()) stamps.removeAt(stamps.lastIndex) }
                    .padding(vertical = 10.dp),
                contentAlignment = Alignment.Center,
            ) {
                Text(stringResource(R.string.lyrics_tap_undo), color = if (stamps.isNotEmpty()) Am.OnDark else Am.OnDarkDim, fontSize = 13.sp)
            }
            Box(
                Modifier.weight(1.4f).clip(RoundedCornerShape(8.dp))
                    .background(if (stamps.isNotEmpty()) Am.Accent else Am.Button)
                    .clickable(enabled = stamps.isNotEmpty()) {
                        val result = stamps.mapIndexed { idx, s ->
                            val e = stamps.getOrNull(idx + 1) ?: (s + 1500)
                            LyricLine(s, maxOf(s + 80, e), tokens[idx])
                        }
                        onApply(result)
                    }
                    .padding(vertical = 10.dp),
                contentAlignment = Alignment.Center,
            ) {
                Text(stringResource(R.string.lyrics_apply_timeline), color = if (stamps.isNotEmpty()) Am.OnAccent else Am.OnDarkDim, fontSize = 13.sp, fontWeight = FontWeight.Bold)
            }
        }
    }
}
