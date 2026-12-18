package app.absentmotion.ui.lyrics

import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.BasicTextField
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.Icon
import androidx.compose.material3.Slider
import androidx.compose.material3.SliderDefaults
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.SolidColor
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import app.absentmotion.R
import app.absentmotion.lyrics.LrcParser
import app.absentmotion.lyrics.LrclibClient
import app.absentmotion.lyrics.LyricAnimatorChoice
import app.absentmotion.lyrics.LyricLanguage
import app.absentmotion.lyrics.LyricLine
import app.absentmotion.lyrics.LyricScript
import app.absentmotion.lyrics.LyricSearchResult
import app.absentmotion.lyrics.LyricSplitMode
import app.absentmotion.lyrics.ScriptTransliterator
import app.absentmotion.model.TextCaseMode
import app.absentmotion.model.convertTextCase
import app.absentmotion.platform.LocalContext
import app.absentmotion.ui.theme.Am
import app.absentmotion.ui.theme.withUiFont
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import kotlin.math.roundToInt

internal class LyricsFinderUiState {
    var sourceTab by mutableIntStateOf(0) // 0 = Search, 1 = Paste / .lrc
    var songName by mutableStateOf("")
    var artistName by mutableStateOf("")
    var language by mutableStateOf(LyricLanguage.Punjabi)
    var searching by mutableStateOf(false)
    var searchError by mutableStateOf<String?>(null)
    var results by mutableStateOf<List<LyricSearchResult>>(emptyList())
    var selectedResultId by mutableStateOf<Long?>(null)

    var pasteText by mutableStateOf("")
    var rawLines by mutableStateOf<List<LyricLine>>(emptyList())
    var script by mutableStateOf(LyricScript.Original)
    var startLineIndex by mutableIntStateOf(0)
    var endLineIndex by mutableIntStateOf(0)

    var splitMode by mutableStateOf(LyricSplitMode.LineByLine)
    var caseMode by mutableStateOf(TextCaseMode.Original)
    var offsetMs by mutableIntStateOf(0)
    var speed by mutableFloatStateOf(1f)
    var bridgeGaps by mutableStateOf(true)
    var selectedAnimator by mutableStateOf<LyricAnimatorChoice?>(null)
    var replaceSelectedLayer by mutableStateOf(false)

    fun displayLines(): List<LyricLine> =
        rawLines.map { line ->
            val converted = ScriptTransliterator.convert(line.text, script)
            line.copy(text = convertTextCase(converted, caseMode))
        }

    fun selectLines(lines: List<LyricLine>) {
        rawLines = lines
        startLineIndex = 0
        endLineIndex = lines.lastIndex.coerceAtLeast(0)
    }
}

@Composable
internal fun LyricsFinderBody(
    ui: LyricsFinderUiState,
    dark: Boolean,
    suggestions: List<String> = emptyList(),
    animatorChoices: List<LyricAnimatorChoice> = emptyList(),
    showSyncControls: Boolean = true,
    showReplaceToggle: Boolean = false,
) {
    val context = LocalContext.current
    val scope = rememberCoroutineScope()
    val cardBg = if (dark) Am.Button else Am.Card
    val fieldBg = if (dark) Am.Field else Am.HomeBg
    val ink = if (dark) Am.OnDark else Am.Navy
    val dim = if (dark) Am.OnDarkDim else Am.HomeDim
    val accent = if (dark) Am.Accent else Am.HomeAccent

    val lrcPicker = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        if (uri != null) {
            scope.launch {
                val text = withContext(Dispatchers.IO) {
                    runCatching { context.contentResolver.openInputStream(uri)?.bufferedReader(Charsets.UTF_8)?.use { it.readText() } }.getOrNull()
                }
                if (!text.isNullOrBlank()) {
                    ui.pasteText = text
                    val parsed = LrcParser.parseLrc(text).ifEmpty { LrcParser.parsePlain(text) }
                    ui.selectLines(parsed)
                }
            }
        }
    }

    val searchFailedMsg = stringResource(R.string.lyrics_search_failed)
    val noResultsMsg = stringResource(R.string.lyrics_no_results)

    fun runSearch() {
        if (ui.songName.isBlank() || ui.searching) return
        ui.searching = true
        ui.searchError = null
        scope.launch {
            val res = LrclibClient.search(ui.songName, ui.artistName)
            ui.searching = false
            res.onSuccess { list ->
                ui.results = list
                if (list.isEmpty()) {
                    ui.searchError = noResultsMsg
                } else {
                    val first = list.first()
                    ui.selectedResultId = first.id
                    val parsed = first.syncedLyrics?.let { LrcParser.parseLrc(it, (first.durationSec * 1000).roundToInt().takeIf { d -> d > 0 }) }
                        ?.takeIf { it.isNotEmpty() }
                        ?: first.plainLyrics?.let { LrcParser.parsePlain(it) }.orEmpty()
                    ui.selectLines(parsed)
                }
            }.onFailure {
                ui.searchError = searchFailedMsg
            }
        }
    }

    Column(verticalArrangement = Arrangement.spacedBy(10.dp)) {
        // Source Tabs: Search vs Paste / .lrc
        Row(
            Modifier.fillMaxWidth().clip(RoundedCornerShape(10.dp)).background(cardBg).padding(4.dp),
            horizontalArrangement = Arrangement.spacedBy(4.dp),
        ) {
            listOf(R.string.lyrics_tab_search, R.string.lyrics_tab_paste).forEachIndexed { idx, resId ->
                val active = ui.sourceTab == idx
                Box(
                    Modifier.weight(1f).clip(RoundedCornerShape(8.dp))
                        .background(if (active) accent else Color.Transparent)
                        .clickable { ui.sourceTab = idx }
                        .padding(vertical = 8.dp),
                    contentAlignment = Alignment.Center,
                ) {
                    Text(
                        stringResource(resId),
                        color = if (active) (if (dark) Am.OnAccent else Am.OnNavy) else dim,
                        fontSize = 13.sp,
                        fontWeight = FontWeight.SemiBold,
                        maxLines = 1,
                    )
                }
            }
        }

        if (ui.sourceTab == 0) {
            if (suggestions.isNotEmpty()) {
                Row(
                    Modifier.fillMaxWidth().horizontalScroll(rememberScrollState()),
                    horizontalArrangement = Arrangement.spacedBy(6.dp),
                    verticalAlignment = Alignment.CenterVertically,
                ) {
                    Text(stringResource(R.string.lyrics_detected_audio), color = dim, fontSize = 11.sp)
                    suggestions.forEach { name ->
                        Box(
                            Modifier.clip(RoundedCornerShape(999.dp))
                                .background(accent.copy(alpha = 0.16f))
                                .border(1.dp, accent.copy(alpha = 0.5f), RoundedCornerShape(999.dp))
                                .clickable { ui.songName = name; runSearch() }
                                .padding(horizontal = 10.dp, vertical = 4.dp),
                        ) {
                            Text(name, color = accent, fontSize = 12.sp, fontWeight = FontWeight.Medium, maxLines = 1, overflow = TextOverflow.Ellipsis)
                        }
                    }
                }
            }

            LyricsInputBox(
                value = ui.songName,
                onValueChange = { ui.songName = it },
                placeholder = stringResource(R.string.lyrics_song_hint),
                bg = fieldBg,
                ink = ink,
                dim = dim,
                accent = accent,
            )

            LyricsInputBox(
                value = ui.artistName,
                onValueChange = { ui.artistName = it },
                placeholder = stringResource(R.string.lyrics_artist_hint),
                bg = fieldBg,
                ink = ink,
                dim = dim,
                accent = accent,
            )

            Row(
                Modifier.fillMaxWidth(),
                horizontalArrangement = Arrangement.spacedBy(6.dp),
                verticalAlignment = Alignment.CenterVertically,
            ) {
                LyricLanguage.entries.forEach { lang ->
                    val selected = ui.language == lang
                    Box(
                        Modifier.clip(RoundedCornerShape(999.dp))
                            .background(if (selected) accent else cardBg)
                            .clickable { ui.language = lang }
                            .padding(horizontal = 12.dp, vertical = 6.dp),
                    ) {
                        Text(
                            stringResource(lang.labelRes),
                            color = if (selected) (if (dark) Am.OnAccent else Am.OnNavy) else ink,
                            fontSize = 12.sp,
                            fontWeight = FontWeight.Medium,
                        )
                    }
                }
                Spacer(Modifier.weight(1f))
                Box(
                    Modifier.clip(RoundedCornerShape(10.dp))
                        .background(if (ui.songName.isNotBlank() && !ui.searching) accent else cardBg)
                        .clickable(enabled = ui.songName.isNotBlank() && !ui.searching) { runSearch() }
                        .padding(horizontal = 16.dp, vertical = 8.dp),
                    contentAlignment = Alignment.Center,
                ) {
                    if (ui.searching) {
                        CircularProgressIndicator(Modifier.size(16.dp), color = if (dark) Am.OnAccent else Am.OnNavy, strokeWidth = 2.dp)
                    } else {
                        Text(
                            stringResource(R.string.lyrics_search_action),
                            color = if (ui.songName.isNotBlank()) (if (dark) Am.OnAccent else Am.OnNavy) else dim,
                            fontSize = 13.sp,
                            fontWeight = FontWeight.Bold,
                        )
                    }
                }
            }

            ui.searchError?.let { err ->
                Text(err, color = Am.Warning, fontSize = 12.sp)
            }

            if (ui.results.isNotEmpty()) {
                Column(
                    Modifier.fillMaxWidth().heightIn(max = 140.dp).verticalScroll(rememberScrollState()),
                    verticalArrangement = Arrangement.spacedBy(6.dp),
                ) {
                    ui.results.forEach { item ->
                        val active = ui.selectedResultId == item.id
                        Row(
                            Modifier.fillMaxWidth().clip(RoundedCornerShape(8.dp))
                                .background(if (active) accent.copy(alpha = 0.16f) else cardBg)
                                .border(1.dp, if (active) accent else Color.Transparent, RoundedCornerShape(8.dp))
                                .clickable {
                                    ui.selectedResultId = item.id
                                    val parsed = item.syncedLyrics?.let { LrcParser.parseLrc(it, (item.durationSec * 1000).roundToInt().takeIf { d -> d > 0 }) }
                                        ?.takeIf { it.isNotEmpty() }
                                        ?: item.plainLyrics?.let { LrcParser.parsePlain(it) }.orEmpty()
                                    ui.selectLines(parsed)
                                }
                                .padding(horizontal = 10.dp, vertical = 8.dp),
                            verticalAlignment = Alignment.CenterVertically,
                        ) {
                            Column(Modifier.weight(1f)) {
                                Text(item.trackName, color = ink, fontSize = 13.sp, fontWeight = FontWeight.SemiBold, maxLines = 1, overflow = TextOverflow.Ellipsis)
                                if (item.artistName.isNotBlank()) {
                                    Text(item.artistName, color = dim, fontSize = 11.sp, maxLines = 1, overflow = TextOverflow.Ellipsis)
                                }
                            }
                            Spacer(Modifier.width(8.dp))
                            Box(
                                Modifier.clip(RoundedCornerShape(6.dp))
                                    .background(if (item.isSynced) Am.AccentLit.copy(alpha = 0.2f) else dim.copy(alpha = 0.16f))
                                    .padding(horizontal = 8.dp, vertical = 3.dp),
                            ) {
                                Text(
                                    stringResource(if (item.isSynced) R.string.lyrics_badge_synced else R.string.lyrics_badge_plain),
                                    color = if (item.isSynced) Am.AccentLit else dim,
                                    fontSize = 10.sp,
                                    fontWeight = FontWeight.Bold,
                                )
                            }
                        }
                    }
                }
            }
        } else {
            // Paste / .lrc tab
            Box(
                Modifier.fillMaxWidth().heightIn(min = 96.dp, max = 140.dp).clip(RoundedCornerShape(8.dp))
                    .background(fieldBg).border(1.dp, dim.copy(alpha = 0.25f), RoundedCornerShape(8.dp)).padding(10.dp),
            ) {
                BasicTextField(
                    value = ui.pasteText,
                    onValueChange = {
                        ui.pasteText = it
                        val parsed = LrcParser.parseLrc(it).ifEmpty { LrcParser.parsePlain(it) }
                        ui.selectLines(parsed)
                    },
                    modifier = Modifier.fillMaxWidth().verticalScroll(rememberScrollState()),
                    textStyle = TextStyle(color = ink, fontSize = 13.sp).withUiFont(),
                    cursorBrush = SolidColor(accent),
                    decorationBox = { inner ->
                        if (ui.pasteText.isEmpty()) Text(stringResource(R.string.lyrics_paste_hint), color = dim, fontSize = 13.sp)
                        inner()
                    },
                )
            }
            Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                Box(
                    Modifier.clip(RoundedCornerShape(8.dp)).background(cardBg)
                        .clickable { lrcPicker.launch(arrayOf("*/*")) }
                        .padding(horizontal = 12.dp, vertical = 8.dp),
                ) {
                    Text(stringResource(R.string.lyrics_load_lrc), color = ink, fontSize = 12.sp, fontWeight = FontWeight.Medium)
                }
            }
        }

        // Script Toggle: Original | Roman | Gurmukhi | Devanagari
        val displayed = ui.displayLines()
        if (displayed.isNotEmpty()) {
            Row(
                Modifier.fillMaxWidth().horizontalScroll(rememberScrollState()),
                horizontalArrangement = Arrangement.spacedBy(6.dp),
                verticalAlignment = Alignment.CenterVertically,
            ) {
                LyricScript.entries.forEach { script ->
                    val selected = ui.script == script
                    Box(
                        Modifier.clip(RoundedCornerShape(999.dp))
                            .background(if (selected) accent else cardBg)
                            .clickable { ui.script = script }
                            .padding(horizontal = 10.dp, vertical = 5.dp),
                    ) {
                        Text(
                            stringResource(script.labelRes),
                            color = if (selected) (if (dark) Am.OnAccent else Am.OnNavy) else ink,
                            fontSize = 12.sp,
                            fontWeight = FontWeight.Medium,
                        )
                    }
                }
            }

            // Clip Range Line List
            Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.SpaceBetween, verticalAlignment = Alignment.CenterVertically) {
                Text(stringResource(R.string.lyrics_range_hint), color = dim, fontSize = 11.sp)
                if (ui.startLineIndex != 0 || ui.endLineIndex != displayed.lastIndex) {
                    Text(
                        stringResource(R.string.lyrics_range_reset),
                        color = accent,
                        fontSize = 11.sp,
                        fontWeight = FontWeight.SemiBold,
                        modifier = Modifier.clickable {
                            ui.startLineIndex = 0
                            ui.endLineIndex = displayed.lastIndex
                        },
                    )
                }
            }

            Column(
                Modifier.fillMaxWidth().heightIn(max = 175.dp).clip(RoundedCornerShape(8.dp))
                    .background(fieldBg).verticalScroll(rememberScrollState()).padding(6.dp),
                verticalArrangement = Arrangement.spacedBy(3.dp),
            ) {
                displayed.forEachIndexed { idx, line ->
                    val inRange = idx in ui.startLineIndex..ui.endLineIndex
                    val isEdge = idx == ui.startLineIndex || idx == ui.endLineIndex
                    Row(
                        Modifier.fillMaxWidth().clip(RoundedCornerShape(6.dp))
                            .background(if (isEdge) accent.copy(alpha = 0.24f) else if (inRange) accent.copy(alpha = 0.1f) else Color.Transparent)
                            .clickable {
                                when {
                                    idx < ui.startLineIndex -> ui.startLineIndex = idx
                                    idx == ui.startLineIndex && ui.endLineIndex > idx -> ui.endLineIndex = idx
                                    idx > ui.startLineIndex && ui.endLineIndex == displayed.lastIndex && ui.startLineIndex == 0 -> {
                                        ui.startLineIndex = idx
                                        ui.endLineIndex = displayed.lastIndex
                                    }
                                    idx <= ui.endLineIndex && idx > ui.startLineIndex -> ui.endLineIndex = idx
                                    else -> ui.endLineIndex = idx
                                }
                            }
                            .padding(horizontal = 8.dp, vertical = 5.dp),
                        verticalAlignment = Alignment.CenterVertically,
                    ) {
                        line.startMs?.let { ms ->
                            Text(
                                LrcParser.formatTimestamp(ms),
                                color = if (isEdge) accent else dim,
                                fontSize = 10.sp,
                                modifier = Modifier.width(52.dp),
                            )
                        }
                        Text(
                            line.text,
                            color = if (inRange) ink else dim.copy(alpha = 0.6f),
                            fontSize = 12.sp,
                            fontWeight = if (isEdge) FontWeight.SemiBold else FontWeight.Normal,
                            maxLines = 2,
                            overflow = TextOverflow.Ellipsis,
                            modifier = Modifier.weight(1f),
                        )
                    }
                }
            }

            if (showSyncControls) {
                Row(
                    Modifier.fillMaxWidth(),
                    horizontalArrangement = Arrangement.spacedBy(6.dp),
                ) {
                    listOf(TextCaseMode.Original, TextCaseMode.Upper, TextCaseMode.Lower, TextCaseMode.Title).forEach { mode ->
                        val selected = ui.caseMode == mode
                        Box(
                            Modifier.clip(RoundedCornerShape(999.dp))
                                .background(if (selected) accent else cardBg)
                                .clickable { ui.caseMode = mode }
                                .padding(horizontal = 10.dp, vertical = 5.dp),
                        ) {
                            Text(
                                stringResource(mode.labelRes),
                                color = if (selected) (if (dark) Am.OnAccent else Am.OnNavy) else ink,
                                fontSize = 12.sp,
                                fontWeight = FontWeight.Medium,
                            )
                        }
                    }
                }

                // Split Mode: Line by Line | Word by Word
                Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    LyricSplitMode.entries.forEach { mode ->
                        val active = ui.splitMode == mode
                        Box(
                            Modifier.weight(1f).clip(RoundedCornerShape(8.dp))
                                .background(if (active) accent else cardBg)
                                .clickable { ui.splitMode = mode }
                                .padding(vertical = 8.dp),
                            contentAlignment = Alignment.Center,
                        ) {
                            Text(
                                stringResource(mode.labelRes),
                                color = if (active) (if (dark) Am.OnAccent else Am.OnNavy) else ink,
                                fontSize = 12.sp,
                                fontWeight = FontWeight.SemiBold,
                            )
                        }
                    }
                }

                // Offset & Speed sliders
                Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
                    Text(stringResource(R.string.lyrics_offset_ms, ui.offsetMs), color = ink, fontSize = 12.sp, modifier = Modifier.width(105.dp))
                    Slider(
                        value = ui.offsetMs.toFloat(),
                        onValueChange = { ui.offsetMs = (it / 50f).roundToInt() * 50 },
                        valueRange = -2000f..2000f,
                        modifier = Modifier.weight(1f),
                        colors = SliderDefaults.colors(thumbColor = accent, activeTrackColor = accent),
                    )
                }
                Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
                    val speedLabel = String.format(java.util.Locale.US, "%.2fx", ui.speed)
                    Text(stringResource(R.string.lyrics_speed_x, speedLabel), color = ink, fontSize = 12.sp, modifier = Modifier.width(105.dp))
                    Slider(
                        value = ui.speed,
                        onValueChange = { ui.speed = ((it * 20f).roundToInt() / 20f).coerceIn(0.5f, 1.5f) },
                        valueRange = 0.5f..1.5f,
                        modifier = Modifier.weight(1f),
                        colors = SliderDefaults.colors(thumbColor = accent, activeTrackColor = accent),
                    )
                }

                // Text Animator Preset Dropdown
                if (animatorChoices.isNotEmpty()) {
                    var menuOpen by remember { mutableStateOf(false) }
                    Box(Modifier.fillMaxWidth()) {
                        Row(
                            Modifier.fillMaxWidth().clip(RoundedCornerShape(8.dp)).background(cardBg)
                                .clickable { menuOpen = true }
                                .padding(horizontal = 12.dp, vertical = 10.dp),
                            horizontalArrangement = Arrangement.SpaceBetween,
                            verticalAlignment = Alignment.CenterVertically,
                        ) {
                            Text(stringResource(R.string.lyrics_animator_preset), color = dim, fontSize = 12.sp)
                            Text(
                                ui.selectedAnimator?.label ?: stringResource(R.string.lyrics_animator_none),
                                color = ink,
                                fontSize = 12.sp,
                                fontWeight = FontWeight.SemiBold,
                            )
                        }
                        DropdownMenu(expanded = menuOpen, onDismissRequest = { menuOpen = false }) {
                            DropdownMenuItem(
                                text = { Text(stringResource(R.string.lyrics_animator_none)) },
                                onClick = { ui.selectedAnimator = null; menuOpen = false },
                            )
                            animatorChoices.forEach { choice ->
                                DropdownMenuItem(
                                    text = { Text(choice.label) },
                                    onClick = { ui.selectedAnimator = choice; menuOpen = false },
                                )
                            }
                        }
                    }
                }

                Row(
                    Modifier.fillMaxWidth().clip(RoundedCornerShape(8.dp)).background(cardBg)
                        .clickable { ui.bridgeGaps = !ui.bridgeGaps }
                        .padding(horizontal = 12.dp, vertical = 9.dp),
                    horizontalArrangement = Arrangement.SpaceBetween,
                    verticalAlignment = Alignment.CenterVertically,
                ) {
                    Text(stringResource(R.string.lyrics_bridge_gaps), color = ink, fontSize = 12.sp)
                    Box(
                        Modifier.size(18.dp).clip(RoundedCornerShape(4.dp))
                            .background(if (ui.bridgeGaps) accent else Color.Transparent)
                            .border(1.5.dp, if (ui.bridgeGaps) accent else dim, RoundedCornerShape(4.dp)),
                        contentAlignment = Alignment.Center,
                    ) {
                        if (ui.bridgeGaps) {
                            Icon(app.absentmotion.ui.editor.TextIcons.Tick, null, Modifier.size(12.dp), tint = if (dark) Am.OnAccent else Am.OnNavy)
                        }
                    }
                }

                if (showReplaceToggle) {
                    Row(
                        Modifier.fillMaxWidth().clip(RoundedCornerShape(8.dp)).background(cardBg)
                            .clickable { ui.replaceSelectedLayer = !ui.replaceSelectedLayer }
                            .padding(horizontal = 12.dp, vertical = 9.dp),
                        horizontalArrangement = Arrangement.SpaceBetween,
                        verticalAlignment = Alignment.CenterVertically,
                    ) {
                        Text(stringResource(R.string.lyrics_replace_selected), color = ink, fontSize = 12.sp)
                        Box(
                            Modifier.size(18.dp).clip(RoundedCornerShape(4.dp))
                                .background(if (ui.replaceSelectedLayer) accent else Color.Transparent)
                                .border(1.5.dp, if (ui.replaceSelectedLayer) accent else dim, RoundedCornerShape(4.dp)),
                            contentAlignment = Alignment.Center,
                        ) {
                            if (ui.replaceSelectedLayer) {
                                Icon(app.absentmotion.ui.editor.TextIcons.Tick, null, Modifier.size(12.dp), tint = if (dark) Am.OnAccent else Am.OnNavy)
                            }
                        }
                    }
                }
            }
        }
    }
}

@Composable
private fun LyricsInputBox(
    value: String,
    onValueChange: (String) -> Unit,
    placeholder: String,
    bg: Color,
    ink: Color,
    dim: Color,
    accent: Color,
) {
    Box(
        Modifier.fillMaxWidth().clip(RoundedCornerShape(8.dp))
            .background(bg).border(1.dp, dim.copy(alpha = 0.25f), RoundedCornerShape(8.dp))
            .padding(horizontal = 12.dp, vertical = 10.dp),
    ) {
        BasicTextField(
            value = value,
            onValueChange = onValueChange,
            singleLine = true,
            modifier = Modifier.fillMaxWidth(),
            textStyle = TextStyle(color = ink, fontSize = 14.sp).withUiFont(),
            cursorBrush = SolidColor(accent),
            decorationBox = { inner ->
                if (value.isEmpty()) Text(placeholder, color = dim, fontSize = 14.sp, maxLines = 1, overflow = TextOverflow.Ellipsis)
                inner()
            },
        )
    }
}
