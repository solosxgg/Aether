package app.absentmotion.ui.editor

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.gestures.awaitEachGesture
import androidx.compose.foundation.gestures.awaitFirstDown
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.offset
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.systemBarsPadding
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.BasicTextField
import androidx.compose.material3.Icon
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.SideEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.produceState
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.setValue
import androidx.compose.runtime.withFrameNanos
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.CornerRadius
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.SolidColor
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.layout.onSizeChanged
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.unit.IntOffset
import androidx.compose.ui.unit.IntSize
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import app.absentmotion.R
import app.absentmotion.editor.EditorState
import app.absentmotion.editor.MultiSelect
import app.absentmotion.editor.applyPreset
import app.absentmotion.editor.applyPresetToLayers
import app.absentmotion.editor.canSavePreset
import app.absentmotion.editor.presetTitle
import app.absentmotion.engine.PreviewView
import app.absentmotion.library.PresetAutoClassifier
import app.absentmotion.library.PresetCategory
import app.absentmotion.library.PresetStore
import app.absentmotion.library.SavedPreset
import app.absentmotion.model.Scene
import app.absentmotion.platform.BackHandler
import app.absentmotion.platform.LocalContext
import app.absentmotion.platform.Toast
import app.absentmotion.ui.AppDialog
import app.absentmotion.ui.HoldName
import app.absentmotion.ui.adaptive.deskLayout
import app.absentmotion.ui.home.DialogPill
import app.absentmotion.ui.home.SavedPresetsScreen
import app.absentmotion.ui.theme.Am
import app.absentmotion.ui.theme.withUiFont
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import kotlin.math.min
import kotlin.math.roundToInt

private val RowShape = RoundedCornerShape(12.dp)
private val Orange get() = Am.Accent
private val Grip get() = Am.Caption
private val Chip get() = Am.OnDark

@Composable
fun PresetScreen(state: EditorState) {
    val context = LocalContext.current
    val store = remember { PresetStore(context) }
    val scope = rememberCoroutineScope()
    var rev by remember { mutableIntStateOf(0) }
    val storeRev by PresetStore.revision.collectAsState()
    val loaded by produceState<List<SavedPreset>?>(null, rev, storeRev) {
        value = withContext(Dispatchers.IO) { store.list(runCatching { app.absentmotion.compat.EffectMigration.read(context) }.getOrNull()) }
    }
    val presets = loaded.orEmpty()
    var chosen by remember { mutableStateOf<String?>(null) }
    var playing by remember { mutableStateOf(false) }
    var pos by remember { mutableIntStateOf(0) }
    var box by remember { mutableStateOf(IntSize.Zero) }
    val targets = remember { if (MultiSelect.active) MultiSelect.ids.toSet() else emptySet() }
    val base = remember { (if (targets.isNotEmpty()) targets.firstOrNull() else state.selectedId)?.let { state.scene.layer(it) } }
    BackHandler { state.presetsOpen = false }
    if (base == null) {
        SideEffect { state.presetsOpen = false }
        return
    }
    val current = presets.firstOrNull { it.id == chosen }
    val shown = remember(current) { current?.layerFor(base.kind)?.let { applyPreset(base, it) } ?: base }
    val scene = remember(shown) {
        val node = state.scene.node
        val layer = shown.node.with("parent", null).with("clippingMask", null).with("hidden", null)
        Scene(node.copy(children = node.children.filter { it.name !in Scene.LAYER_TAGS } + layer, attrs = node.attrs + ("totalTime" to "${shown.endTime}")))
    }
    val length = (shown.endTime - shown.startTime).coerceAtLeast(1)
    val fps = scene.fps
    fun timecode(ms: Int) = TimelineMath.timecode((ms * fps / 1000f).roundToInt(), fps)

    LaunchedEffect(scene) { state.engine.setScene(scene) }
    DisposableEffect(Unit) {
        onDispose {
            state.engine.setScene(state.scene)
            state.previewView?.let { state.engine.setView(it.copy(timeMs = state.timeMs)) }
        }
    }
    val fit = if (box.width == 0) 1f else min(box.width.toFloat() / scene.width, box.height.toFloat() / scene.height)
    LaunchedEffect(fit, pos, scene) {
        if (box.width > 0) state.engine.setView(PreviewView(shown.startTime + pos, fit, (box.width - scene.width * fit) / 2, (box.height - scene.height * fit) / 2, 0, -1))
    }
    LaunchedEffect(playing, chosen, length) {
        if (!playing) return@LaunchedEffect
        if (pos >= length) pos = 0
        val from = pos
        val start = withFrameNanos { it }
        while (true) {
            val next = from + ((withFrameNanos { it } - start) / 1_000_000).toInt()
            if (next >= length) { pos = length; playing = false; break }
            pos = next
        }
    }

    val applyChosen: (SavedPreset) -> Unit = { targetPreset ->
        val before = state.scene.node
        if (targets.isEmpty()) state.applyPreset(targetPreset) else state.edit { it.applyPresetToLayers(targets, targetPreset) }
        state.presetsOpen = false
        if (state.scene.node !== before) {
            val message = if (targets.isEmpty()) context.getString(R.string.preset_applied)
            else state.scene.layers.count { it.id in targets }.let { context.resources.getQuantityString(R.plurals.multi_applied_count, it, it.toString()) }
            Toast.makeText(context, message, Toast.LENGTH_SHORT).show()
        }
    }

    val canSave = targets.isEmpty() && canSavePreset(base)
    val defaultSaveName = remember(base, presets) { presetTitle(base, presets.map { it.title }) }
    val autoDetectedSave = remember(base, state.scene.width, state.scene.height) {
        PresetAutoClassifier.classify(base, presetName = base.label, sceneWidth = state.scene.width, sceneHeight = state.scene.height).category
    }
    val desk = deskLayout
    val wide = app.absentmotion.ui.adaptive.LocalAdaptiveSpace.current?.wide == true

    val livePreviewBlock: @Composable (Modifier) -> Unit = { blockModifier ->
        Column(blockModifier) {
            Box(
                Modifier
                    .fillMaxWidth()
                    .weight(1f)
                    .clip(RowShape)
                    .background(Am.PreviewBg)
                    .border(1.dp, Am.Line, RowShape)
                    .onSizeChanged { box = it }
                    .clickable { playing = !playing },
            ) {
                app.absentmotion.platform.SceneSurface(state.engine, 1, box, Modifier.fillMaxSize())
                if (!playing) {
                    Box(
                        Modifier
                            .align(Alignment.Center)
                            .size(48.dp)
                            .clip(CircleShape)
                            .background(Color(0x77000000)),
                        Alignment.Center,
                    ) {
                        Icon(ChromeIcons.Play, stringResource(R.string.preset_play), Modifier.size(28.dp), tint = Color.White)
                        HoldName(stringResource(R.string.preset_play))
                    }
                }
            }
            Spacer(Modifier.height(6.dp))
            Scrubber(
                pos.toFloat() / length,
                timecode(pos),
                "00:00:00",
                timecode(length),
                Modifier.fillMaxWidth().height(54.dp),
            ) { playing = false; pos = (it * length).roundToInt() }
        }
    }

    val onSavePreset: (String, PresetCategory) -> Unit = { name, chosenCategory ->
        scope.launch {
            val saved = try {
                withContext(Dispatchers.IO) {
                    val isAuto = chosenCategory == autoDetectedSave && chosenCategory != PresetCategory.CUSTOM
                    store.saveFromLayer(
                        scene = state.scene,
                        layer = base,
                        name = name,
                        category = chosenCategory,
                        autoCategorized = isAuto,
                        autoSortNote = if (isAuto) "Auto-added to ${chosenCategory.badgeLabel}" else null,
                    )
                }
            } catch (e: CancellationException) {
                throw e
            } catch (_: Exception) {
                Toast.makeText(context, context.getString(R.string.preset_save_failed), Toast.LENGTH_LONG).show()
                null
            }
            rev++
            if (saved != null) {
                chosen = saved.id
                pos = 0
                playing = true
                Toast.makeText(context, context.getString(R.string.preset_stored), Toast.LENGTH_SHORT).show()
            }
        }
    }

    val onRenamePreset: (SavedPreset, String) -> Unit = { preset, title ->
        scope.launch {
            if (!withContext(Dispatchers.IO) { runCatching { store.rename(preset.id, title) }.isSuccess }) {
                Toast.makeText(context, context.getString(R.string.preset_rename_failed), Toast.LENGTH_SHORT).show()
            }
            rev++
        }
    }

    val onDeletePreset: (SavedPreset) -> Unit = { preset ->
        scope.launch {
            withContext(Dispatchers.IO) { store.delete(preset.id) }
            rev++
        }
        if (chosen == preset.id) {
            chosen = null; pos = pos.coerceAtMost((base.endTime - base.startTime).coerceAtLeast(1))
        }
        Toast.makeText(context, context.getString(R.string.preset_deleted), Toast.LENGTH_SHORT).show()
    }

    Box(Modifier.fillMaxSize().background(Am.TopBar).systemBarsPadding()) {
        if (desk || wide) {
            Row(Modifier.fillMaxSize()) {
                livePreviewBlock(
                    Modifier
                        .weight(2f)
                        .fillMaxHeight()
                        .padding(start = 16.dp, top = 16.dp, bottom = 16.dp, end = 4.dp),
                )
                SavedPresetsScreen(
                    presets = presets,
                    loaded = loaded != null,
                    store = store,
                    autoSortEnabled = state.settings.presetAutoSort,
                    onAutoSortChange = { state.settings.presetAutoSort = it },
                    engine = { state.engine },
                    editorMode = true,
                    canSaveFromLayer = canSave,
                    defaultSaveName = defaultSaveName,
                    autoDetectedSaveCategory = autoDetectedSave,
                    onBack = { state.presetsOpen = false },
                    onSavePreset = onSavePreset,
                    selectedPresetId = chosen,
                    onSelectPreset = { preset -> chosen = preset.id; pos = 0; playing = true },
                    onApplyPreset = applyChosen,
                    onRenamePreset = onRenamePreset,
                    onDeletePreset = onDeletePreset,
                    onPresetsMutated = { rev++ },
                    modifier = Modifier.weight(3f).fillMaxHeight(),
                )
            }
        } else {
            SavedPresetsScreen(
                presets = presets,
                loaded = loaded != null,
                store = store,
                autoSortEnabled = state.settings.presetAutoSort,
                onAutoSortChange = { state.settings.presetAutoSort = it },
                engine = { state.engine },
                editorMode = true,
                canSaveFromLayer = canSave,
                defaultSaveName = defaultSaveName,
                autoDetectedSaveCategory = autoDetectedSave,
                onBack = { state.presetsOpen = false },
                onSavePreset = onSavePreset,
                selectedPresetId = chosen,
                onSelectPreset = { preset -> chosen = preset.id; pos = 0; playing = true },
                onApplyPreset = applyChosen,
                onRenamePreset = onRenamePreset,
                onDeletePreset = onDeletePreset,
                onPresetsMutated = { rev++ },
                previewSlot = if (current != null) {
                    {
                        livePreviewBlock(
                            Modifier
                                .fillMaxWidth()
                                .height(210.dp)
                                .padding(horizontal = 16.dp, vertical = 4.dp),
                        )
                    }
                } else null,
                modifier = Modifier.fillMaxSize(),
            )
        }
    }
}

@Composable
private fun Scrubber(progress: Float, now: String, start: String, end: String, modifier: Modifier, onSeek: (Float) -> Unit) {
    val seekCurrent by rememberUpdatedState(onSeek)
    val thumb = 10.dp
    var width by remember { mutableIntStateOf(0) }
    Box(modifier.onSizeChanged { width = it.width }) {
        Canvas(
            Modifier.fillMaxSize().pointerInput(Unit) {
                awaitEachGesture {
                    val down = awaitFirstDown()
                    val room = (size.width - thumb.toPx()).coerceAtLeast(1f)
                    fun seek(x: Float) = seekCurrent(((x - thumb.toPx() / 2) / room).coerceIn(0f, 1f))
                    seek(down.position.x)
                    do {
                        val event = awaitPointerEvent()
                        event.changes.firstOrNull { it.id == down.id }?.let { seek(it.position.x); it.consume() }
                    } while (event.changes.any { it.pressed })
                }
            },
        ) {
            val y = 32.dp.toPx()
            drawLine(Orange, Offset(0f, y), Offset(size.width, y), 6.dp.toPx(), StrokeCap.Round)
            val left = progress * (size.width - thumb.toPx())
            drawRoundRect(Grip, Offset(left, y - 12.dp.toPx()), Size(thumb.toPx(), 24.dp.toPx()), CornerRadius(5.dp.toPx()))
            for (i in 0..2) {
                val x = left + (2.2f + 2.8f * i).dp.toPx()
                drawLine(Am.TopBar, Offset(x, y - 6.dp.toPx()), Offset(x, y + 6.dp.toPx()), 1.dp.toPx())
            }
        }
        Box(
            Modifier.offset {
                val chip = 58.dp.roundToPx()
                IntOffset((progress * (width - thumb.toPx()) + thumb.toPx() / 2 - chip / 2f).coerceIn(0f, (width - chip).toFloat().coerceAtLeast(0f)).roundToInt(), 2.dp.roundToPx())
            }.size(58.dp, 16.dp).clip(RoundedCornerShape(4.dp)).background(Chip),
            Alignment.Center,
        ) { Text(now, color = Am.TopBar, fontSize = 11.sp, maxLines = 1) }
        Text(start, Modifier.align(Alignment.BottomStart), color = Am.OnDarkDim, fontSize = 11.sp)
        Text(end, Modifier.align(Alignment.BottomEnd), color = Am.OnDarkDim, fontSize = 11.sp)
    }
}

@Composable
internal fun RenamePresetDialog(title: String, onDone: (String) -> Unit, onDismiss: () -> Unit) {
    var text by remember { mutableStateOf(title) }
    AppDialog(
        onDismissRequest = onDismiss, title = { Text(stringResource(R.string.rename_preset)) },
        text = {
            BasicTextField(
                text, { text = it }, Modifier.fillMaxWidth().clip(RoundedCornerShape(6.dp)).background(Am.Panel).padding(12.dp),
                textStyle = TextStyle(color = Am.OnDark, fontSize = 16.sp, textDirection = androidx.compose.ui.text.style.TextDirection.Content).withUiFont(), singleLine = true, cursorBrush = SolidColor(Am.Accent),
                decorationBox = { field -> Box { if (text.isEmpty()) Text(title, color = Am.OnDarkDim, fontSize = 16.sp); field() } },
            )
        },
        confirmButton = { DialogPill(stringResource(R.string.done)) { onDone(text.ifBlank { title }) } },
        dismissButton = { DialogPill(stringResource(R.string.cancel), primary = false, editor = true, onClick = onDismiss) },
        containerColor = Am.Field, titleContentColor = Am.OnDark, textContentColor = Am.OnDark,
    )
}

@Composable
internal fun PresetSavedDialog(preset: SavedPreset, store: PresetStore, onDismiss: () -> Unit) {
    var renaming by remember { mutableStateOf(false) }
    val scope = rememberCoroutineScope()
    val context = LocalContext.current
    if (renaming) {
        RenamePresetDialog(preset.title, onDone = { title ->
            scope.launch {
                if (!withContext(Dispatchers.IO) { runCatching { store.rename(preset.id, title) }.isSuccess }) Toast.makeText(context, context.getString(R.string.preset_rename_failed), Toast.LENGTH_SHORT).show()
                onDismiss()
            }
        }, onDismiss = onDismiss)
        return
    }
    AppDialog(
        onDismissRequest = onDismiss, title = { Text(stringResource(R.string.preset_stored)) },
        confirmButton = { DialogPill(stringResource(R.string.name_it)) { renaming = true } },
        dismissButton = { DialogPill(stringResource(R.string.action_close), primary = false, editor = true, onClick = onDismiss) },
        containerColor = Am.Field, titleContentColor = Am.OnDark,
    )
}
