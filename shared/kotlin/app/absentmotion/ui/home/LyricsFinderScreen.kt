package app.absentmotion.ui.home

import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.platform.LocalClipboardManager
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.AnnotatedString
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import app.absentmotion.R
import app.absentmotion.library.BuiltInTextAnimatorPresets
import app.absentmotion.library.ProjectInfo
import app.absentmotion.library.ProjectStore
import app.absentmotion.library.TextAnimatorPresetStore
import app.absentmotion.lyrics.LrcParser
import app.absentmotion.lyrics.LyricAnimatorChoice
import app.absentmotion.lyrics.LyricAudioSync
import app.absentmotion.lyrics.LyricAudioSync
import app.absentmotion.lyrics.LyricLine
import app.absentmotion.lyrics.LyricSplitMode
import app.absentmotion.lyrics.LyricsLayerBuilder
import app.absentmotion.model.Scene
import app.absentmotion.platform.LocalContext
import app.absentmotion.platform.Toast
import app.absentmotion.ui.lyrics.LyricsFinderBody
import app.absentmotion.ui.lyrics.LyricsFinderUiState
import app.absentmotion.ui.theme.Am
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

@Composable
internal fun LyricsFinderScreen(
    store: ProjectStore,
    onOpen: (String) -> Unit,
    onBack: () -> Unit,
) {
    val context = LocalContext.current
    val scope = rememberCoroutineScope()
    @Suppress("DEPRECATION")
    val clipboard = LocalClipboardManager.current
    val ui = remember { LyricsFinderUiState() }
    var pickingProject by remember { mutableStateOf(false) }
    var projects by remember { mutableStateOf<List<ProjectInfo>>(emptyList()) }
    var animatorChoices by remember { mutableStateOf<List<LyricAnimatorChoice>>(emptyList()) }

    LaunchedEffect(Unit) {
        val userPresets = TextAnimatorPresetStore.load(context)
        animatorChoices = userPresets.map { LyricAnimatorChoice.User(it) } +
            BuiltInTextAnimatorPresets.map { LyricAnimatorChoice.BuiltIn(it) }
    }

    fun selectedTimingLines(): List<LyricLine> {
        val displayed = ui.displayLines()
        if (displayed.isEmpty()) return emptyList()
        val rebased = LyricAudioSync.rebaseLines(
            lines = displayed,
            startIndex = ui.startLineIndex,
            endIndex = ui.endLineIndex,
            anchorMs = 0,
            offsetMs = ui.offsetMs,
            speed = ui.speed,
        )
        return if (ui.splitMode == LyricSplitMode.WordByWord) {
            LyricAudioSync.splitLinesToWords(rebased, emptyList())
        } else {
            rebased
        }
    }

    val copiedMsg = stringResource(R.string.lyrics_copied)
    val exportedMsg = stringResource(R.string.lyrics_lrc_exported)
    val exportFailedMsg = stringResource(R.string.lyrics_lrc_export_failed)
    val newProjectTitle = ui.songName.trim().ifBlank { stringResource(R.string.lyrics_finder_title) }

    val lrcExporter = rememberLauncherForActivityResult(ActivityResultContracts.CreateDocument("text/plain")) { uri ->
        if (uri != null) {
            val lrcLines = selectedTimingLines()
            val text = LrcParser.toLrc(lrcLines).ifBlank { ui.displayLines().joinToString("\n") { it.text } }
            scope.launch {
                val ok = withContext(Dispatchers.IO) {
                    runCatching {
                        context.contentResolver.openOutputStream(uri)?.bufferedWriter(Charsets.UTF_8)?.use { it.write(text) }
                        true
                    }.getOrDefault(false)
                }
                Toast.makeText(context, if (ok) exportedMsg else exportFailedMsg, Toast.LENGTH_SHORT).show()
            }
        }
    }

    ToolSheet(
        title = stringResource(R.string.lyrics_finder_title),
        onBack = onBack,
        bounded = true,
        bottom = {
            if (ui.rawLines.isNotEmpty()) {
                Column(
                    Modifier.fillMaxWidth().background(Am.Card).padding(horizontal = 16.dp, vertical = 12.dp),
                    verticalArrangement = Arrangement.spacedBy(8.dp),
                ) {
                    Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                        Box(
                            Modifier.weight(1f).clip(RoundedCornerShape(10.dp)).background(Am.HomeBg)
                                .clickable {
                                    val displayed = ui.displayLines()
                                    val slice = displayed.subList(
                                        ui.startLineIndex.coerceIn(0, displayed.lastIndex),
                                        ui.endLineIndex.coerceIn(ui.startLineIndex, displayed.lastIndex) + 1,
                                    )
                                    @Suppress("DEPRECATION")
                                    clipboard.setText(AnnotatedString(slice.joinToString("\n") { it.text }))
                                    Toast.makeText(context, copiedMsg, Toast.LENGTH_SHORT).show()
                                }
                                .padding(vertical = 10.dp),
                            contentAlignment = Alignment.Center,
                        ) {
                            Text(stringResource(R.string.lyrics_copy), color = Am.Navy, fontSize = 13.sp, fontWeight = FontWeight.SemiBold)
                        }
                        Box(
                            Modifier.weight(1f).clip(RoundedCornerShape(10.dp)).background(Am.HomeBg)
                                .clickable {
                                    val baseName = ui.songName.trim().ifBlank { "lyrics" }.replace(Regex("[^a-zA-Z0-9_-]+"), "_")
                                    lrcExporter.launch("$baseName.lrc")
                                }
                                .padding(vertical = 10.dp),
                            contentAlignment = Alignment.Center,
                        ) {
                            Text(stringResource(R.string.lyrics_export_lrc), color = Am.Navy, fontSize = 13.sp, fontWeight = FontWeight.SemiBold)
                        }
                    }
                    BigButton(stringResource(R.string.lyrics_apply_to_project), Modifier.fillMaxWidth(), HomeIcons.Lyrics) {
                        scope.launch {
                            projects = withContext(Dispatchers.IO) { store.list() }
                            pickingProject = true
                        }
                    }
                }
            }
        },
    ) {
        Spacer(Modifier.height(12.dp))
        LyricsFinderBody(
            ui = ui,
            dark = false,
            animatorChoices = animatorChoices,
            showSyncControls = true,
            showReplaceToggle = false,
        )
        Spacer(Modifier.height(16.dp))
    }

    if (pickingProject) {
        AppDialog(
            onDismissRequest = { pickingProject = false },
            title = { Text(stringResource(R.string.lyrics_apply_to_project), color = Am.Navy) },
            text = {
                Column(Modifier.fillMaxWidth().heightIn(max = 300.dp).verticalScroll(rememberScrollState()), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                    Row(
                        Modifier.fillMaxWidth().clip(RoundedCornerShape(10.dp)).background(Am.HomeAccent.copy(alpha = 0.14f))
                            .clickable {
                                pickingProject = false
                                val lines = selectedTimingLines()
                                scope.launch {
                                    val id = withContext(Dispatchers.IO) {
                                        val blank = Scene.create(newProjectTitle, 1080, 1920, 30, 0xFF000000.toInt())
                                        val layers = LyricsLayerBuilder.buildLayers(blank, lines, template = null, animator = ui.selectedAnimator)
                                        val populated = LyricsLayerBuilder.applyToScene(blank, layers)
                                        store.create(populated)
                                    }
                                    onOpen(id)
                                }
                            }
                            .padding(horizontal = 12.dp, vertical = 12.dp),
                        verticalAlignment = Alignment.CenterVertically,
                    ) {
                        Text(stringResource(R.string.lyrics_new_project), color = Am.HomeAccent, fontSize = 14.sp, fontWeight = FontWeight.Bold)
                    }
                    projects.forEach { info ->
                        Row(
                            Modifier.fillMaxWidth().clip(RoundedCornerShape(10.dp)).background(Am.HomeBg)
                                .clickable {
                                    pickingProject = false
                                    val lines = selectedTimingLines()
                                    scope.launch {
                                        val ok = withContext(Dispatchers.IO) {
                                            val scene = store.load(info.id) ?: return@withContext false
                                            val layers = LyricsLayerBuilder.buildLayers(scene, lines, template = null, animator = ui.selectedAnimator)
                                            val updated = LyricsLayerBuilder.applyToScene(scene, layers)
                                            store.save(info.id, updated)
                                            true
                                        }
                                        if (ok) onOpen(info.id)
                                    }
                                }
                                .padding(horizontal = 12.dp, vertical = 10.dp),
                            verticalAlignment = Alignment.CenterVertically,
                        ) {
                            Text(info.title, color = Am.Navy, fontSize = 14.sp, maxLines = 1, overflow = TextOverflow.Ellipsis)
                        }
                    }
                }
            },
            confirmButton = { DialogPill(stringResource(R.string.home_back), primary = false) { pickingProject = false } },
            containerColor = Am.Card,
        )
    }
}
