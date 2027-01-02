package app.absentmotion.ui.home

import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.aspectRatio
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.lazy.LazyRow
import androidx.compose.foundation.lazy.grid.GridCells
import androidx.compose.foundation.lazy.grid.LazyVerticalGrid
import androidx.compose.foundation.lazy.grid.items
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.BasicTextField
import androidx.compose.material3.Icon
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.alpha
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.SolidColor
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import app.absentmotion.R
import app.absentmotion.effects.EffectCatalog
import app.absentmotion.engine.EngineThread
import app.absentmotion.library.MediaAccess
import app.absentmotion.library.PresetAutoClassifier
import app.absentmotion.library.PresetCategory
import app.absentmotion.library.PresetImporter
import app.absentmotion.library.PresetSortOrder
import app.absentmotion.library.PresetStore
import app.absentmotion.library.SavedPreset
import app.absentmotion.platform.ActivityResultContracts
import app.absentmotion.platform.LocalContext
import app.absentmotion.platform.Toast
import app.absentmotion.platform.rememberLauncherForActivityResult
import app.absentmotion.ui.AppDialog
import app.absentmotion.ui.HoldName
import app.absentmotion.ui.editor.ChromeIcons
import app.absentmotion.ui.editor.DropOrRise
import app.absentmotion.ui.editor.LocalTablet
import app.absentmotion.ui.editor.LocalWide
import app.absentmotion.ui.editor.MenuPopup
import app.absentmotion.ui.editor.MenuRow
import app.absentmotion.ui.editor.PanelIcons
import app.absentmotion.ui.editor.SearchField
import app.absentmotion.ui.editor.TimelineMath
import app.absentmotion.ui.editor.debounced
import app.absentmotion.ui.editor.panels.ThinSwitch
import app.absentmotion.ui.theme.Am
import app.absentmotion.ui.theme.Presence
import app.absentmotion.ui.theme.withUiFont
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import java.util.Locale
import kotlin.math.roundToInt

private val ApplyCtaGreen = Color(0xFF22C55E)
private val ApplyCtaInk = Color(0xFF041D0D)

internal fun presetCategoryColor(category: PresetCategory): Color = when (category) {
    PresetCategory.ALL -> Color(0xFFFF8F66)
    PresetCategory.SHAKE -> Color(0xFFFF7A59)
    PresetCategory.ZOOM -> Color(0xFF38BDF8)
    PresetCategory.TRANSITION -> Color(0xFFA855F7)
    PresetCategory.CC -> Color(0xFF22C55E)
    PresetCategory.TEXT -> Color(0xFFF59E0B)
    PresetCategory.CUSTOM -> Color(0xFF94A3B8)
}

internal fun formatPresetDuration(durationMs: Int, fps: Int = 30): String {
    val safeFps = fps.coerceAtLeast(1)
    val safeMs = durationMs.coerceAtLeast(0)
    return TimelineMath.timecode((safeMs * safeFps / 1000f).roundToInt(), safeFps)
}

@Composable
internal fun SavedPresetsScreen(
    presets: List<SavedPreset>,
    loaded: Boolean,
    store: PresetStore,
    autoSortEnabled: Boolean,
    onAutoSortChange: (Boolean) -> Unit,
    engine: (() -> EngineThread)?,
    editorMode: Boolean,
    canSaveFromLayer: Boolean = false,
    defaultSaveName: String = "",
    autoDetectedSaveCategory: PresetCategory = PresetCategory.CUSTOM,
    onBack: (() -> Unit)? = null,
    onSavePreset: ((name: String, category: PresetCategory) -> Unit)? = null,
    selectedPresetId: String? = null,
    onSelectPreset: (SavedPreset) -> Unit = {},
    onApplyPreset: ((SavedPreset) -> Unit)? = null,
    onRenamePreset: (SavedPreset, String) -> Unit,
    onDeletePreset: (SavedPreset) -> Unit,
    onPresetsMutated: () -> Unit,
    previewSlot: (@Composable () -> Unit)? = null,
    headerExtraAction: (@Composable () -> Unit)? = null,
    modifier: Modifier = Modifier,
) {
    val context = LocalContext.current
    val scope = rememberCoroutineScope()
    val wide = LocalWide.current || LocalTablet.current || app.absentmotion.ui.adaptive.deskLayout
    val catalog = remember { runCatching { EffectCatalog.read(context) }.getOrNull() }

    var selectedCategory by rememberSaveable { mutableStateOf(PresetCategory.ALL) }
    var search by rememberSaveable { mutableStateOf("") }
    val debouncedQuery = debounced(search)
    var sortOrder by rememberSaveable { mutableStateOf(PresetSortOrder.Newest) }
    var sortMenuOpen by remember { mutableStateOf(false) }

    var saveDialogOpen by remember { mutableStateOf(false) }
    var movingPreset by remember { mutableStateOf<SavedPreset?>(null) }
    var renamingPreset by remember { mutableStateOf<SavedPreset?>(null) }
    var deletingPreset by remember { mutableStateOf<SavedPreset?>(null) }
    var exportingPreset by remember { mutableStateOf<SavedPreset?>(null) }
    var menuForId by remember { mutableStateOf<String?>(null) }
    var homePreviewPreset by remember { mutableStateOf<SavedPreset?>(null) }

    val importFailedMsg = stringResource(R.string.preset_import_failed)
    val exportedOkMsg = stringResource(R.string.preset_exported_ok)
    val exportFailedMsg = stringResource(R.string.preset_export_failed)

    val importLauncher = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        if (uri != null) {
            scope.launch {
                val result = withContext(Dispatchers.IO) {
                    runCatching {
                        PresetImporter(store).importPresets(context, uri, autoSortEnabled = autoSortEnabled)
                    }
                }
                result.onSuccess { summary ->
                    onPresetsMutated()
                    if (summary.imported.isNotEmpty()) {
                        Toast.makeText(context, summary.formatSummary(), Toast.LENGTH_LONG).show()
                        if (editorMode && summary.imported.size == 1) {
                            onSelectPreset(summary.imported.first().preset)
                        }
                    } else {
                        Toast.makeText(context, summary.errors.firstOrNull() ?: importFailedMsg, Toast.LENGTH_LONG).show()
                    }
                }.onFailure { err ->
                    if (err is CancellationException) throw err
                    Toast.makeText(context, err.message ?: importFailedMsg, Toast.LENGTH_LONG).show()
                }
            }
        }
    }

    val exportLauncher = rememberLauncherForActivityResult(ActivityResultContracts.CreateDocument("application/octet-stream")) { uri ->
        val target = exportingPreset
        exportingPreset = null
        if (uri != null && target != null) {
            scope.launch {
                val ok = withContext(Dispatchers.IO) {
                    runCatching {
                        context.contentResolver.openOutputStream(uri)?.use { out ->
                            store.exportPreset(target.id, out, MediaAccess.forApp(context))
                        } ?: error("Cannot open destination")
                        true
                    }.getOrDefault(false)
                }
                Toast.makeText(context, if (ok) exportedOkMsg else exportFailedMsg, Toast.LENGTH_SHORT).show()
            }
        }
    }

    val counts = remember(presets) {
        buildMap {
            put(PresetCategory.ALL, presets.size)
            for (cat in PresetCategory.assignable) {
                put(cat, presets.count { it.category == cat })
            }
        }
    }

    val filteredPresets = remember(presets, selectedCategory, debouncedQuery, sortOrder, catalog) {
        val terms = debouncedQuery.trim().lowercase(Locale.ROOT).split(Regex("\\s+")).filter { it.isNotEmpty() }
        val base = presets.filter { preset ->
            if (selectedCategory != PresetCategory.ALL && preset.category != selectedCategory) return@filter false
            if (sortOrder == PresetSortOrder.ImportedOnly && !preset.metadata.imported) return@filter false
            if (terms.isEmpty()) return@filter true
            val fields = buildList {
                add(preset.title.lowercase(Locale.ROOT))
                add(preset.category.badgeLabel.lowercase(Locale.ROOT))
                preset.metadata.autoSortNote?.let { add(it.lowercase(Locale.ROOT)) }
                for (fxId in preset.effectIds) {
                    add(fxId.lowercase(Locale.ROOT))
                    add(PresetAutoClassifier.normalizeEffectId(fxId))
                    catalog?.find(fxId)?.name?.let { add(it.lowercase(Locale.ROOT)) }
                }
            }
            terms.all { term -> fields.any { term in it } }
        }
        when (sortOrder) {
            PresetSortOrder.Newest -> base.sortedByDescending { maxOf(it.metadata.updatedAtMs, it.metadata.createdAtMs) }
            PresetSortOrder.NameAZ -> base.sortedWith(compareBy<SavedPreset> { it.title.lowercase(Locale.ROOT) }.thenBy { it.id })
            PresetSortOrder.ImportedOnly -> base.sortedByDescending { maxOf(it.metadata.updatedAtMs, it.metadata.createdAtMs) }
        }
    }

    val selectedPreset = remember(presets, selectedPresetId) {
        selectedPresetId?.let { id -> presets.firstOrNull { it.id == id } }
    }

    Column(
        modifier
            .fillMaxSize()
            .background(Am.TopBar),
    ) {
        // 1. Top Header
        Row(
            Modifier
                .fillMaxWidth()
                .height(56.dp)
                .padding(horizontal = 12.dp),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            if (onBack != null) {
                Box(
                    Modifier
                        .size(44.dp)
                        .clip(CircleShape)
                        .clickable(role = Role.Button, onClick = onBack),
                    contentAlignment = Alignment.Center,
                ) {
                    Icon(ChromeIcons.Back, stringResource(R.string.preset_back), Modifier.size(22.dp), tint = Am.OnDark)
                    HoldName(stringResource(R.string.preset_back))
                }
                Spacer(Modifier.width(4.dp))
            } else {
                Spacer(Modifier.width(4.dp))
            }
            Text(
                stringResource(R.string.preset_saved_presets_title),
                Modifier.weight(1f),
                color = Am.OnDark,
                fontSize = 20.sp,
                fontWeight = FontWeight.Bold,
                maxLines = 1,
                overflow = TextOverflow.Ellipsis,
            )
            headerExtraAction?.invoke()
            Spacer(Modifier.width(8.dp))
            Row(
                Modifier
                    .height(36.dp)
                    .clip(RoundedCornerShape(18.dp))
                    .background(Am.Accent)
                    .clickable(role = Role.Button) { importLauncher.launch(arrayOf("*/*")) }
                    .padding(horizontal = 14.dp),
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.spacedBy(6.dp),
            ) {
                Icon(HomeIcons.ImportFile, null, Modifier.size(16.dp), tint = Am.OnAccent)
                Text(
                    stringResource(R.string.preset_import_button),
                    color = Am.OnAccent,
                    fontSize = 13.sp,
                    fontWeight = FontWeight.SemiBold,
                    maxLines = 1,
                )
            }
        }

        // 2. Quick Actions & Auto-Sort Banner
        Row(
            Modifier
                .fillMaxWidth()
                .padding(horizontal = 16.dp, vertical = 4.dp),
            horizontalArrangement = Arrangement.spacedBy(10.dp),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            if (editorMode && onSavePreset != null) {
                Row(
                    Modifier
                        .height(38.dp)
                        .clip(RoundedCornerShape(19.dp))
                        .background(Am.Button)
                        .border(1.dp, Am.Line, RoundedCornerShape(19.dp))
                        .alpha(if (canSaveFromLayer) 1f else 0.42f)
                        .then(
                            if (canSaveFromLayer) Modifier.clickable(role = Role.Button) { saveDialogOpen = true }
                            else Modifier,
                        )
                        .padding(horizontal = 14.dp),
                    verticalAlignment = Alignment.CenterVertically,
                    horizontalArrangement = Arrangement.spacedBy(5.dp),
                ) {
                    Text(
                        stringResource(R.string.preset_save_pill),
                        color = Am.OnDark,
                        fontSize = 13.sp,
                        fontWeight = FontWeight.SemiBold,
                        maxLines = 1,
                    )
                }
            }
            Row(
                Modifier
                    .weight(1f)
                    .clip(RoundedCornerShape(12.dp))
                    .background(Am.Panel)
                    .border(1.dp, if (autoSortEnabled) Am.Accent.copy(alpha = 0.35f) else Am.Line, RoundedCornerShape(12.dp))
                    .clickable(role = Role.Switch) { onAutoSortChange(!autoSortEnabled) }
                    .padding(horizontal = 12.dp, vertical = 8.dp),
                verticalAlignment = Alignment.CenterVertically,
            ) {
                Column(Modifier.weight(1f)) {
                    Text(
                        stringResource(if (autoSortEnabled) R.string.preset_auto_sort_enabled else R.string.preset_auto_sort_disabled),
                        color = Am.OnDark,
                        fontSize = 12.sp,
                        fontWeight = FontWeight.SemiBold,
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis,
                    )
                    Text(
                        stringResource(R.string.preset_auto_sort_desc),
                        color = Am.OnDarkDim,
                        fontSize = 11.sp,
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis,
                    )
                }
                Spacer(Modifier.width(8.dp))
                ThinSwitch(on = autoSortEnabled, onChange = onAutoSortChange)
            }
        }

        // Optional live preview area (in Editor Picker mode when previewing)
        previewSlot?.invoke()

        // 3. Horizontal Category Filter Tabs (with Live Counts)
        LazyRow(
            Modifier.fillMaxWidth(),
            contentPadding = PaddingValues(horizontal = 16.dp, vertical = 8.dp),
            horizontalArrangement = Arrangement.spacedBy(8.dp),
        ) {
            items(PresetCategory.filterTabs, key = { it.key }) { cat ->
                val count = counts[cat] ?: 0
                val selected = selectedCategory == cat
                val catTint = presetCategoryColor(cat)
                Row(
                    Modifier
                        .height(34.dp)
                        .clip(RoundedCornerShape(17.dp))
                        .background(if (selected) catTint else Am.Panel)
                        .border(
                            1.dp,
                            if (selected) catTint else Am.Line,
                            RoundedCornerShape(17.dp),
                        )
                        .clickable(role = Role.Tab) { selectedCategory = cat }
                        .padding(horizontal = 12.dp),
                    verticalAlignment = Alignment.CenterVertically,
                ) {
                    Text(
                        stringResource(R.string.preset_cat_tab_count, stringResource(cat.labelRes), count),
                        color = if (selected) Color(0xFF121317) else Am.OnDark,
                        fontSize = 12.sp,
                        fontWeight = if (selected) FontWeight.Bold else FontWeight.Medium,
                        maxLines = 1,
                    )
                }
            }
        }

        // 4. Search & Sort Bar
        Row(
            Modifier
                .fillMaxWidth()
                .padding(horizontal = 16.dp, vertical = 4.dp),
            horizontalArrangement = Arrangement.spacedBy(8.dp),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            SearchField(
                text = search,
                onChange = { search = it },
                modifier = Modifier.weight(1f).height(40.dp),
                hint = stringResource(R.string.preset_search_hint),
                background = Am.Panel,
                content = Am.OnDark,
                faint = Am.OnDarkDim,
                autoFocus = false,
            )
            Box {
                Row(
                    Modifier
                        .height(40.dp)
                        .clip(RoundedCornerShape(8.dp))
                        .background(Am.Panel)
                        .border(1.dp, Am.Line, RoundedCornerShape(8.dp))
                        .clickable(role = Role.Button) { sortMenuOpen = true }
                        .padding(horizontal = 12.dp),
                    verticalAlignment = Alignment.CenterVertically,
                    horizontalArrangement = Arrangement.spacedBy(4.dp),
                ) {
                    Text(
                        stringResource(sortOrder.labelRes),
                        color = Am.OnDark,
                        fontSize = 12.sp,
                        fontWeight = FontWeight.Medium,
                        maxLines = 1,
                    )
                    Icon(HomeIcons.ChevronDown, null, Modifier.size(14.dp), tint = Am.OnDarkDim)
                }
                Presence(sortMenuOpen) {
                    MenuPopup(DropOrRise, { sortMenuOpen = false }) {
                        for (option in PresetSortOrder.entries) {
                            MenuRow(
                                stringResource(option.labelRes),
                                trailing = if (sortOrder == option) PanelIcons.Check else null,
                            ) {
                                sortOrder = option
                                sortMenuOpen = false
                            }
                        }
                    }
                }
            }
        }

        // 5. 2-Column Preset Card Grid
        Box(Modifier.weight(1f).fillMaxWidth()) {
            if (loaded && filteredPresets.isEmpty()) {
                Column(
                    Modifier
                        .fillMaxSize()
                        .padding(horizontal = 24.dp),
                    horizontalAlignment = Alignment.CenterHorizontally,
                    verticalArrangement = Arrangement.Center,
                ) {
                    Box(
                        Modifier
                            .size(58.dp)
                            .clip(CircleShape)
                            .background(Am.Panel),
                        contentAlignment = Alignment.Center,
                    ) {
                        Icon(HomeIcons.PresetsTab, null, Modifier.size(28.dp), tint = Am.Accent)
                    }
                    Spacer(Modifier.height(12.dp))
                    Text(
                        if (debouncedQuery.isNotBlank()) {
                            stringResource(R.string.search_no_presets, debouncedQuery)
                        } else if (selectedCategory != PresetCategory.ALL) {
                            stringResource(R.string.preset_empty_category, stringResource(selectedCategory.labelRes))
                        } else {
                            stringResource(R.string.no_presets_saved_yet)
                        },
                        color = Am.OnDark,
                        fontSize = 17.sp,
                        fontWeight = FontWeight.Bold,
                        textAlign = TextAlign.Center,
                    )
                    Spacer(Modifier.height(6.dp))
                    Text(
                        stringResource(R.string.preset_empty_library_hint),
                        color = Am.OnDarkDim,
                        fontSize = 13.sp,
                        textAlign = TextAlign.Center,
                    )
                }
            } else {
                LazyVerticalGrid(
                    columns = if (wide) GridCells.Adaptive(180.dp) else GridCells.Fixed(2),
                    modifier = Modifier.fillMaxSize(),
                    contentPadding = PaddingValues(start = 16.dp, end = 16.dp, top = 8.dp, bottom = 16.dp),
                    horizontalArrangement = Arrangement.spacedBy(12.dp),
                    verticalArrangement = Arrangement.spacedBy(12.dp),
                ) {
                    items(filteredPresets, key = { it.id }) { preset ->
                        PresetGridCard(
                            preset = preset,
                            selected = preset.id == selectedPresetId,
                            menuOpen = menuForId == preset.id,
                            engine = engine,
                            onClick = {
                                onSelectPreset(preset)
                                if (!editorMode) homePreviewPreset = preset
                            },
                            onMenuToggle = { open -> menuForId = if (open) preset.id else null },
                            onMoveCategory = { menuForId = null; movingPreset = preset },
                            onRename = { menuForId = null; renamingPreset = preset },
                            onExport = {
                                menuForId = null
                                exportingPreset = preset
                                val safeName = preset.title.replace(Regex("[^A-Za-z0-9._-]"), "_").ifBlank { "preset" }
                                exportLauncher.launch("$safeName.aetherpreset")
                            },
                            onDelete = { menuForId = null; deletingPreset = preset },
                        )
                    }
                }
            }
        }

        // 6. Sticky Bottom Apply Bar (Editor Picker Mode)
        if (editorMode && onApplyPreset != null) {
            StickyApplyBar(
                selected = selectedPreset,
                engine = engine,
                onApply = { selectedPreset?.let(onApplyPreset) },
            )
        }
    }

    // Save Preset Dialog
    if (saveDialogOpen && onSavePreset != null) {
        SavePresetDialog(
            initialName = defaultSaveName,
            autoDetected = autoDetectedSaveCategory,
            onConfirm = { name, chosenCategory ->
                saveDialogOpen = false
                onSavePreset(name, chosenCategory)
            },
            onDismiss = { saveDialogOpen = false },
        )
    }

    // Move Category Dialog
    movingPreset?.let { preset ->
        MoveCategoryDialog(
            currentCategory = preset.category,
            onSelect = { newCat ->
                movingPreset = null
                scope.launch {
                    val updated = withContext(Dispatchers.IO) { store.updateCategory(preset.id, newCat) }
                    onPresetsMutated()
                    if (updated != null) {
                        Toast.makeText(
                            context,
                            context.getString(R.string.preset_moved_category, context.getString(newCat.labelRes)),
                            Toast.LENGTH_SHORT,
                        ).show()
                    }
                }
            },
            onDismiss = { movingPreset = null },
        )
    }

    // Rename Dialog
    renamingPreset?.let { preset ->
        DarkRenamePresetDialog(
            title = preset.title,
            onDone = { newName ->
                renamingPreset = null
                onRenamePreset(preset, newName)
            },
            onDismiss = { renamingPreset = null },
        )
    }

    // Delete Confirmation Dialog
    deletingPreset?.let { preset ->
        AppDialog(
            onDismissRequest = { deletingPreset = null },
            title = { Text(stringResource(R.string.template_delete_preset), color = Am.OnDark) },
            confirmButton = {
                DialogPill(stringResource(R.string.delete)) {
                    val target = preset
                    deletingPreset = null
                    onDeletePreset(target)
                }
            },
            dismissButton = { DialogPill(stringResource(R.string.cancel), primary = false, editor = true) { deletingPreset = null } },
            containerColor = Am.Field,
            titleContentColor = Am.OnDark,
        )
    }

    // Home Preview Modal (when tapped outside Editor)
    homePreviewPreset?.let { preset ->
        HomePresetPreviewDialog(
            preset = preset,
            engine = engine,
            onMoveCategory = { homePreviewPreset = null; movingPreset = preset },
            onExport = {
                homePreviewPreset = null
                exportingPreset = preset
                val safeName = preset.title.replace(Regex("[^A-Za-z0-9._-]"), "_").ifBlank { "preset" }
                exportLauncher.launch("$safeName.aetherpreset")
            },
            onDismiss = { homePreviewPreset = null },
        )
    }
}

@Composable
private fun PresetGridCard(
    preset: SavedPreset,
    selected: Boolean,
    menuOpen: Boolean,
    engine: (() -> EngineThread)?,
    onClick: () -> Unit,
    onMenuToggle: (Boolean) -> Unit,
    onMoveCategory: () -> Unit,
    onRename: () -> Unit,
    onExport: () -> Unit,
    onDelete: () -> Unit,
) {
    val picture = rememberPresetPicture(preset, engine)
    val catColor = presetCategoryColor(preset.category)
    val shape = RoundedCornerShape(14.dp)
    val durationLabel = remember(preset.id, preset.durationMs, preset.scene.fps) {
        formatPresetDuration(preset.durationMs, preset.scene.fps)
    }
    val statusNote = remember(preset.metadata) {
        preset.metadata.autoSortNote?.takeIf { it.isNotBlank() }
            ?: if (preset.metadata.imported) "Imported" else null
    }

    Column(
        Modifier
            .fillMaxWidth()
            .clip(shape)
            .background(if (selected) Am.Field else Am.Panel)
            .border(
                width = if (selected) 1.5.dp else 1.dp,
                color = if (selected) catColor else Am.Line,
                shape = shape,
            )
            .clickable(role = Role.Button, onClick = onClick),
    ) {
        Box(
            Modifier
                .fillMaxWidth()
                .aspectRatio(1.35f)
                .background(
                    Brush.linearGradient(
                        listOf(catColor.copy(alpha = 0.22f), Am.PreviewBg),
                    ),
                ),
        ) {
            if (picture != null) {
                Image(picture, null, Modifier.fillMaxSize(), contentScale = ContentScale.Crop)
            } else {
                Icon(
                    HomeIcons.PresetsTab,
                    null,
                    Modifier.align(Alignment.Center).size(28.dp),
                    tint = catColor.copy(alpha = 0.85f),
                )
            }
            // Colored Category Pill
            Text(
                preset.category.badgeLabel,
                Modifier
                    .align(Alignment.TopStart)
                    .padding(8.dp)
                    .clip(RoundedCornerShape(6.dp))
                    .background(catColor)
                    .padding(horizontal = 7.dp, vertical = 2.dp),
                color = Color(0xFF101216),
                fontSize = 10.sp,
                fontWeight = FontWeight.Bold,
                maxLines = 1,
            )
            // Duration badge
            Text(
                durationLabel,
                Modifier
                    .align(Alignment.BottomStart)
                    .padding(8.dp)
                    .clip(RoundedCornerShape(5.dp))
                    .background(Color.Black.copy(alpha = 0.68f))
                    .padding(horizontal = 6.dp, vertical = 2.dp),
                color = Color.White,
                fontSize = 10.sp,
                fontWeight = FontWeight.Medium,
                maxLines = 1,
            )
            // Play / Preview indicator
            Box(
                Modifier
                    .align(Alignment.BottomEnd)
                    .padding(8.dp)
                    .size(26.dp)
                    .clip(CircleShape)
                    .background(if (selected) catColor else Color.Black.copy(alpha = 0.62f)),
                contentAlignment = Alignment.Center,
            ) {
                Icon(
                    ChromeIcons.Play,
                    stringResource(R.string.preset_play),
                    Modifier.size(13.dp),
                    tint = if (selected) Color(0xFF101216) else Color.White,
                )
            }
        }

        Row(
            Modifier
                .fillMaxWidth()
                .padding(start = 10.dp, end = 2.dp, top = 8.dp, bottom = 8.dp),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            Column(Modifier.weight(1f)) {
                Text(
                    preset.title,
                    color = Am.OnDark,
                    fontSize = 14.sp,
                    fontWeight = FontWeight.SemiBold,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis,
                )
                Spacer(Modifier.height(2.dp))
                Text(
                    statusNote ?: "${preset.effectIds.size} FX",
                    color = if (preset.metadata.autoCategorized) catColor else Am.OnDarkDim,
                    fontSize = 11.sp,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis,
                )
            }
            Box {
                Box(
                    Modifier
                        .size(36.dp)
                        .clip(CircleShape)
                        .clickable { onMenuToggle(true) },
                    contentAlignment = Alignment.Center,
                ) {
                    Icon(PanelIcons.More, stringResource(R.string.preset_more), Modifier.size(18.dp), tint = Am.OnDarkDim)
                    HoldName(stringResource(R.string.preset_more))
                }
                Presence(menuOpen) {
                    MenuPopup(DropOrRise, { onMenuToggle(false) }) {
                        MenuRow(stringResource(R.string.preset_move_category)) { onMoveCategory() }
                        MenuRow(stringResource(R.string.rename)) { onRename() }
                        MenuRow(stringResource(R.string.preset_export_action)) { onExport() }
                        MenuRow(stringResource(R.string.delete)) { onDelete() }
                    }
                }
            }
        }
    }
}

@Composable
private fun StickyApplyBar(
    selected: SavedPreset?,
    engine: (() -> EngineThread)?,
    onApply: () -> Unit,
) {
    val thumb = selected?.let { rememberPresetPicture(it, engine) }
    Row(
        Modifier
            .fillMaxWidth()
            .background(Am.Panel)
            .border(1.dp, Am.Line)
            .padding(horizontal = 16.dp, vertical = 10.dp),
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(12.dp),
    ) {
        Box(
            Modifier
                .size(44.dp)
                .clip(RoundedCornerShape(10.dp))
                .background(Am.PreviewBg),
            contentAlignment = Alignment.Center,
        ) {
            if (thumb != null) {
                Image(thumb, null, Modifier.fillMaxSize(), contentScale = ContentScale.Crop)
            } else {
                Icon(
                    HomeIcons.PresetsTab,
                    null,
                    Modifier.size(20.dp),
                    tint = selected?.let { presetCategoryColor(it.category) } ?: Am.OnDarkDim,
                )
            }
        }
        Column(Modifier.weight(1f)) {
            Text(
                selected?.title ?: stringResource(R.string.preset_select_to_apply),
                color = Am.OnDark,
                fontSize = 14.sp,
                fontWeight = FontWeight.SemiBold,
                maxLines = 1,
                overflow = TextOverflow.Ellipsis,
            )
            if (selected != null) {
                Text(
                    "${selected.category.badgeLabel} • ${formatPresetDuration(selected.durationMs, selected.scene.fps)}",
                    color = Am.OnDarkDim,
                    fontSize = 11.sp,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis,
                )
            }
        }
        Box(
            Modifier
                .height(42.dp)
                .clip(RoundedCornerShape(21.dp))
                .background(if (selected != null) ApplyCtaGreen else Am.Field)
                .alpha(if (selected != null) 1f else 0.5f)
                .then(if (selected != null) Modifier.clickable(role = Role.Button, onClick = onApply) else Modifier)
                .padding(horizontal = 20.dp),
            contentAlignment = Alignment.Center,
        ) {
            Text(
                stringResource(R.string.preset_apply_cta),
                color = if (selected != null) ApplyCtaInk else Am.OnDarkDim,
                fontSize = 14.sp,
                fontWeight = FontWeight.Bold,
                maxLines = 1,
            )
        }
    }
}

@Composable
private fun SavePresetDialog(
    initialName: String,
    autoDetected: PresetCategory,
    onConfirm: (name: String, category: PresetCategory) -> Unit,
    onDismiss: () -> Unit,
) {
    var name by remember { mutableStateOf(initialName) }
    var chosenCategory by remember { mutableStateOf(autoDetected.takeIf { it.isAssignable } ?: PresetCategory.CUSTOM) }

    AppDialog(
        onDismissRequest = onDismiss,
        title = { Text(stringResource(R.string.preset_save_dialog_title), color = Am.OnDark) },
        text = {
            Column(verticalArrangement = Arrangement.spacedBy(12.dp)) {
                BasicTextField(
                    value = name,
                    onValueChange = { name = it },
                    modifier = Modifier
                        .fillMaxWidth()
                        .clip(RoundedCornerShape(8.dp))
                        .background(Am.Panel)
                        .padding(12.dp),
                    textStyle = TextStyle(color = Am.OnDark, fontSize = 15.sp).withUiFont(),
                    singleLine = true,
                    cursorBrush = SolidColor(Am.Accent),
                    decorationBox = { field ->
                        Box {
                            if (name.isEmpty()) Text(stringResource(R.string.preset_save_name_hint), color = Am.OnDarkDim, fontSize = 15.sp)
                            field()
                        }
                    },
                )
                Column(verticalArrangement = Arrangement.spacedBy(6.dp)) {
                    Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                        Text(stringResource(R.string.preset_save_category_label), color = Am.OnDark, fontSize = 13.sp, fontWeight = FontWeight.SemiBold)
                        Text(
                            stringResource(R.string.preset_save_auto_detected, autoDetected.badgeLabel),
                            color = presetCategoryColor(autoDetected),
                            fontSize = 11.sp,
                            fontWeight = FontWeight.Medium,
                        )
                    }
                    LazyRow(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                        items(PresetCategory.assignable, key = { it.key }) { cat ->
                            val selected = chosenCategory == cat
                            val color = presetCategoryColor(cat)
                            Box(
                                Modifier
                                    .clip(RoundedCornerShape(14.dp))
                                    .background(if (selected) color else Am.Panel)
                                    .border(1.dp, if (selected) color else Am.Line, RoundedCornerShape(14.dp))
                                    .clickable { chosenCategory = cat }
                                    .padding(horizontal = 12.dp, vertical = 6.dp),
                            ) {
                                Text(
                                    stringResource(cat.labelRes),
                                    color = if (selected) Color(0xFF101216) else Am.OnDark,
                                    fontSize = 12.sp,
                                    fontWeight = FontWeight.SemiBold,
                                )
                            }
                        }
                    }
                }
            }
        },
        confirmButton = {
            DialogPill(stringResource(R.string.preset_save_confirm)) {
                onConfirm(name.trim().ifEmpty { initialName.ifBlank { "Preset" } }, chosenCategory)
            }
        },
        dismissButton = {
            DialogPill(stringResource(R.string.cancel), primary = false, editor = true, onClick = onDismiss)
        },
        containerColor = Am.Field,
        titleContentColor = Am.OnDark,
        textContentColor = Am.OnDark,
    )
}

@Composable
private fun MoveCategoryDialog(
    currentCategory: PresetCategory,
    onSelect: (PresetCategory) -> Unit,
    onDismiss: () -> Unit,
) {
    AppDialog(
        onDismissRequest = onDismiss,
        title = { Text(stringResource(R.string.preset_move_category_title), color = Am.OnDark) },
        text = {
            Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
                for (cat in PresetCategory.assignable) {
                    val isCurrent = cat == currentCategory
                    val color = presetCategoryColor(cat)
                    Row(
                        Modifier
                            .fillMaxWidth()
                            .clip(RoundedCornerShape(10.dp))
                            .background(if (isCurrent) color.copy(alpha = 0.2f) else Am.Panel)
                            .border(1.dp, if (isCurrent) color else Am.Line, RoundedCornerShape(10.dp))
                            .clickable { onSelect(cat) }
                            .padding(horizontal = 12.dp, vertical = 10.dp),
                        verticalAlignment = Alignment.CenterVertically,
                    ) {
                        Box(Modifier.size(10.dp).clip(CircleShape).background(color))
                        Spacer(Modifier.width(10.dp))
                        Text(stringResource(cat.labelRes), Modifier.weight(1f), color = Am.OnDark, fontSize = 14.sp, fontWeight = FontWeight.Medium)
                        if (isCurrent) {
                            Icon(PanelIcons.Check, null, Modifier.size(16.dp), tint = color)
                        }
                    }
                }
            }
        },
        confirmButton = {},
        dismissButton = { DialogPill(stringResource(R.string.cancel), primary = false, editor = true, onClick = onDismiss) },
        containerColor = Am.Field,
        titleContentColor = Am.OnDark,
    )
}

@Composable
private fun DarkRenamePresetDialog(title: String, onDone: (String) -> Unit, onDismiss: () -> Unit) {
    var text by remember { mutableStateOf(title) }
    AppDialog(
        onDismissRequest = onDismiss,
        title = { Text(stringResource(R.string.rename_preset), color = Am.OnDark) },
        text = {
            BasicTextField(
                text,
                { text = it },
                Modifier.fillMaxWidth().clip(RoundedCornerShape(6.dp)).background(Am.Panel).padding(12.dp),
                textStyle = TextStyle(color = Am.OnDark, fontSize = 16.sp).withUiFont(),
                singleLine = true,
                cursorBrush = SolidColor(Am.Accent),
                decorationBox = { field -> Box { if (text.isEmpty()) Text(title, color = Am.OnDarkDim, fontSize = 16.sp); field() } },
            )
        },
        confirmButton = { DialogPill(stringResource(R.string.done)) { onDone(text.ifBlank { title }) } },
        dismissButton = { DialogPill(stringResource(R.string.cancel), primary = false, editor = true, onClick = onDismiss) },
        containerColor = Am.Field,
        titleContentColor = Am.OnDark,
        textContentColor = Am.OnDark,
    )
}

@Composable
private fun HomePresetPreviewDialog(
    preset: SavedPreset,
    engine: (() -> EngineThread)?,
    onMoveCategory: () -> Unit,
    onExport: () -> Unit,
    onDismiss: () -> Unit,
) {
    val thumb = rememberPresetPicture(preset, engine)
    val catColor = presetCategoryColor(preset.category)
    AppDialog(
        onDismissRequest = onDismiss,
        title = {
            Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                Text(preset.title, Modifier.weight(1f), color = Am.OnDark, maxLines = 1, overflow = TextOverflow.Ellipsis)
                Text(
                    preset.category.badgeLabel,
                    Modifier.clip(RoundedCornerShape(6.dp)).background(catColor).padding(horizontal = 8.dp, vertical = 2.dp),
                    color = Color(0xFF101216),
                    fontSize = 11.sp,
                    fontWeight = FontWeight.Bold,
                )
            }
        },
        text = {
            Column(verticalArrangement = Arrangement.spacedBy(10.dp)) {
                Box(
                    Modifier
                        .fillMaxWidth()
                        .heightIn(min = 140.dp, max = 200.dp)
                        .clip(RoundedCornerShape(10.dp))
                        .background(Am.PreviewBg),
                    contentAlignment = Alignment.Center,
                ) {
                    if (thumb != null) {
                        Image(thumb, null, Modifier.fillMaxSize(), contentScale = ContentScale.Fit)
                    } else {
                        Icon(HomeIcons.PresetsTab, null, Modifier.size(36.dp), tint = catColor)
                    }
                }
                Text(
                    "${formatPresetDuration(preset.durationMs, preset.scene.fps)} • ${preset.effectIds.size} FX",
                    color = Am.OnDarkDim,
                    fontSize = 12.sp,
                )
                preset.metadata.autoSortNote?.let { note ->
                    Text(note, color = catColor, fontSize = 12.sp, fontWeight = FontWeight.Medium)
                }
            }
        },
        confirmButton = {
            DialogPill(stringResource(R.string.preset_export_action), onClick = onExport)
        },
        dismissButton = {
            DialogPill(stringResource(R.string.preset_move_category), primary = false, editor = true, onClick = onMoveCategory)
        },
        containerColor = Am.Field,
        titleContentColor = Am.OnDark,
        textContentColor = Am.OnDark,
    )
}
