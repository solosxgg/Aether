package app.absentmotion.ui.editor

import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.combinedClickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.aspectRatio
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.imePadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.safeDrawing
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.layout.windowInsetsPadding
import androidx.compose.foundation.lazy.LazyRow
import androidx.compose.foundation.lazy.grid.GridCells
import androidx.compose.foundation.lazy.grid.LazyVerticalGrid
import androidx.compose.foundation.lazy.grid.items
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.BasicTextField
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.Icon
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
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
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.ImageBitmap
import androidx.compose.ui.graphics.SolidColor
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.compose.ui.window.Dialog
import androidx.compose.ui.window.DialogProperties
import androidx.compose.ui.window.Popup
import androidx.compose.ui.window.PopupProperties
import app.absentmotion.R
import app.absentmotion.editor.ClipLibraryState
import app.absentmotion.editor.EditorState
import app.absentmotion.editor.formatClipDuration
import app.absentmotion.editor.importUriToClipLibrary
import app.absentmotion.editor.insertSavedClip
import app.absentmotion.editor.parseClipTags
import app.absentmotion.editor.saveLayerToClipLibrary
import app.absentmotion.library.ClipLibrary
import app.absentmotion.library.SavedClipCategory
import app.absentmotion.library.SavedClipItem
import app.absentmotion.library.SavedClipSort
import app.absentmotion.library.detectTwixtorOrSpeedRemap
import app.absentmotion.model.shownName
import app.absentmotion.platform.BackHandler
import app.absentmotion.platform.LocalContext
import app.absentmotion.platform.Toast
import app.absentmotion.platform.Uri
import app.absentmotion.platform.rememberMediaPicker
import app.absentmotion.ui.AppDialog
import app.absentmotion.ui.home.DialogPill
import app.absentmotion.ui.home.decodeThumbnail
import app.absentmotion.ui.theme.Am
import app.absentmotion.ui.theme.withUiFont
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import kotlin.math.roundToInt

private enum class ClipFilter(val labelRes: Int, val category: SavedClipCategory? = null, val favoritesOnly: Boolean = false) {
    ALL(R.string.clip_library_filter_all),
    CLIPS(R.string.clip_library_filter_clips, SavedClipCategory.CLIP),
    TWIXTOR(R.string.clip_library_filter_twixtor, SavedClipCategory.TWIXTOR),
    OVERLAYS(R.string.clip_library_filter_overlays, SavedClipCategory.OVERLAY),
    ELEMENTS(R.string.clip_library_filter_elements, SavedClipCategory.ELEMENT),
    FAVORITES(R.string.clip_library_filter_favorites, favoritesOnly = true),
}

private val ClipThumbCache = object : LinkedHashMap<String, ImageBitmap>(64, 0.75f, true) {
    override fun removeEldestEntry(eldest: MutableMap.MutableEntry<String, ImageBitmap>): Boolean = size > 64
}

private fun cachedClipThumb(key: String): ImageBitmap? = synchronized(ClipThumbCache) { ClipThumbCache[key] }

private fun putClipThumb(key: String, bitmap: ImageBitmap) {
    synchronized(ClipThumbCache) { ClipThumbCache[key] = bitmap }
}

private fun categoryLabelRes(category: SavedClipCategory): Int = when (category) {
    SavedClipCategory.CLIP -> R.string.clip_library_cat_clip
    SavedClipCategory.TWIXTOR -> R.string.clip_library_cat_twixtor
    SavedClipCategory.OVERLAY -> R.string.clip_library_cat_overlay
    SavedClipCategory.ELEMENT -> R.string.clip_library_cat_element
}

private fun sortLabelRes(sort: SavedClipSort): Int = when (sort) {
    SavedClipSort.RECENT -> R.string.clip_library_sort_recent
    SavedClipSort.NAME -> R.string.clip_library_sort_name
    SavedClipSort.DURATION -> R.string.clip_library_sort_duration
    SavedClipSort.MOST_USED -> R.string.clip_library_sort_most_used
}

@Composable
internal fun SaveClipToLibraryDialog(
    state: EditorState,
    layerId: Long,
    onDismiss: () -> Unit,
) {
    val layer = state.scene.layer(layerId)
    if (layer == null) {
        LaunchedEffect(layerId) { onDismiss() }
        return
    }
    val context = LocalContext.current
    val scope = rememberCoroutineScope()
    val library = remember(context) { ClipLibrary(context.applicationContext) }
    val hasTwx = remember(layer.node) { detectTwixtorOrSpeedRemap(layer) }
    val defaultCategory = remember(layer.node, hasTwx) {
        when {
            hasTwx -> SavedClipCategory.TWIXTOR
            layer.kind == "embedScene" -> SavedClipCategory.ELEMENT
            else -> SavedClipCategory.CLIP
        }
    }
    var name by remember(layerId) { mutableStateOf(layer.shownName().ifBlank { "Clip" }) }
    var category by remember(layerId) { mutableStateOf(defaultCategory) }
    var tagsText by remember(layerId) { mutableStateOf("") }
    var saving by remember { mutableStateOf(false) }

    val durationUs = (layer.endTime - layer.startTime).coerceAtLeast(0).toLong() * 1000L
    val decl = remember(layer.node, state.scene.node) {
        val uri = layer.mediaFill?.uri ?: layer.node["src"]
        uri?.let { state.scene.media(it) ?: layer.nested?.media(it) }
    }
    val resText = remember(decl, state.scene.fps) {
        val w = decl?.width?.takeIf { it > 0 } ?: state.scene.width
        val h = decl?.height?.takeIf { it > 0 } ?: state.scene.height
        val fps = (decl?.fps ?: state.scene.fps.toFloat()).roundToInt()
        "${minOf(w, h)}p · ${fps}fps"
    }

    Dialog(onDismissRequest = { if (!saving) onDismiss() }) {
        Column(
            Modifier.widthIn(max = 380.dp).fillMaxWidth().clip(RoundedCornerShape(16.dp)).background(Am.Panel)
                .border(1.dp, Am.Line, RoundedCornerShape(16.dp)).padding(16.dp),
            verticalArrangement = Arrangement.spacedBy(10.dp),
        ) {
            Text(stringResource(R.string.clip_library_save_title), color = Am.OnDark, fontSize = 16.sp, fontWeight = FontWeight.Bold)
            Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                Text("${formatClipDuration(durationUs)} · $resText", color = Am.OnDarkDim, fontSize = 12.sp)
                if (hasTwx) {
                    TwxBadge()
                }
            }
            if (hasTwx) {
                Text(stringResource(R.string.clip_library_twx_detected), color = Am.Accent, fontSize = 11.sp, fontWeight = FontWeight.Medium)
            }
            DarkInputField(name, { name = it }, stringResource(R.string.clip_library_name_hint))
            CategoryChipStrip(category) { category = it }
            DarkInputField(tagsText, { tagsText = it }, stringResource(R.string.clip_library_tags_hint))
            Row(Modifier.fillMaxWidth().padding(top = 4.dp), horizontalArrangement = Arrangement.End, verticalAlignment = Alignment.CenterVertically) {
                ClipPillButton(stringResource(R.string.cancel), primary = false, enabled = !saving) { onDismiss() }
                Spacer(Modifier.width(8.dp))
                ClipPillButton(stringResource(if (saving) R.string.clip_library_saving else R.string.clip_library_save_btn), primary = true, enabled = !saving) {
                    saving = true
                    scope.launch {
                        try {
                            val saved = saveLayerToClipLibrary(
                                context = context.applicationContext,
                                engine = state.engine,
                                hostScene = state.scene,
                                layer = layer,
                                library = library,
                                name = name,
                                category = category,
                                tags = parseClipTags(tagsText),
                            )
                            Toast.makeText(context, context.getString(R.string.clip_library_saved, saved.name), Toast.LENGTH_SHORT).show()
                            onDismiss()
                        } catch (e: CancellationException) {
                            throw e
                        } catch (_: Exception) {
                            saving = false
                            Toast.makeText(context, context.getString(R.string.clip_library_save_failed), Toast.LENGTH_LONG).show()
                        }
                    }
                }
            }
        }
    }
}

@Composable
internal fun ClipLibrarySheet(state: EditorState, onClose: () -> Unit) {
    BackHandler { onClose() }
    Dialog(
        onDismissRequest = onClose,
        properties = DialogProperties(usePlatformDefaultWidth = false, decorFitsSystemWindows = false, dismissOnClickOutside = false),
    ) {
        Box(
            Modifier.fillMaxSize().background(Am.PanelInset)
                .windowInsetsPadding(WindowInsets.safeDrawing).imePadding(),
        ) {
            ClipLibraryBrowser(
                state = state,
                embedded = false,
                onClose = onClose,
            )
        }
    }
}

@Composable
internal fun ClipLibraryBrowser(
    state: EditorState?,
    embedded: Boolean,
    externalQuery: String = "",
    onClose: (() -> Unit)? = null,
) {
    val context = LocalContext.current
    val scope = rememberCoroutineScope()
    val library = remember(context) { ClipLibrary(context.applicationContext) }

    var filter by remember { mutableStateOf(ClipFilter.ALL) }
    var sortOrder by remember { mutableStateOf(SavedClipSort.RECENT) }
    var sortMenuOpen by remember { mutableStateOf(false) }
    var search by remember { mutableStateOf("") }
    var items by remember { mutableStateOf<List<SavedClipItem>>(emptyList()) }
    var loaded by remember { mutableStateOf(false) }
    var insertingId by remember { mutableStateOf<String?>(null) }

    var importPendingUri by remember { mutableStateOf<Uri?>(null) }
    var menuTarget by remember { mutableStateOf<SavedClipItem?>(null) }
    var renameTarget by remember { mutableStateOf<SavedClipItem?>(null) }
    var categoryTarget by remember { mutableStateOf<SavedClipItem?>(null) }
    var tagsTarget by remember { mutableStateOf<SavedClipItem?>(null) }
    var deleteTarget by remember { mutableStateOf<SavedClipItem?>(null) }

    val activeQuery = if (embedded && externalQuery.isNotBlank() && search.isBlank()) externalQuery else search
    val settledQuery = debounced(activeQuery)
    val rev = ClipLibraryState.revision

    LaunchedEffect(rev, filter, settledQuery, sortOrder) {
        items = withContext(Dispatchers.IO) {
            library.list(
                category = filter.category,
                query = settledQuery,
                favoritesOnly = filter.favoritesOnly,
                sortOrder = sortOrder,
            )
        }
        loaded = true
    }

    val picker = rememberMediaPicker(videoOnly = false) { uri ->
        if (uri != null) importPendingUri = uri
    }

    fun insertClip(item: SavedClipItem) {
        val editor = state ?: run {
            menuTarget = item
            return
        }
        if (insertingId != null || editor.addingMedia) return
        insertingId = item.id
        scope.launch {
            try {
                val err = editor.insertSavedClip(context, library, item)
                if (err != null) {
                    Toast.makeText(context, err, Toast.LENGTH_LONG).show()
                } else {
                    Toast.makeText(context, context.getString(R.string.clip_library_inserted, item.name), Toast.LENGTH_SHORT).show()
                    onClose?.invoke()
                }
            } catch (e: CancellationException) {
                throw e
            } catch (_: Exception) {
                Toast.makeText(context, context.getString(R.string.clip_library_corrupt_clip), Toast.LENGTH_LONG).show()
            } finally {
                insertingId = null
            }
        }
    }

    Column(
        Modifier.fillMaxSize()
            .then(if (embedded) Modifier.padding(horizontal = 12.dp, vertical = 4.dp).clip(RoundedCornerShape(16.dp)) else Modifier)
            .background(Am.PanelInset),
    ) {
        if (!embedded) {
            Row(
                Modifier.fillMaxWidth().height(56.dp).background(Am.Panel).padding(horizontal = 8.dp),
                verticalAlignment = Alignment.CenterVertically,
            ) {
                if (onClose != null) {
                    Box(Modifier.size(40.dp).clip(CircleShape).clickable(onClick = onClose), Alignment.Center) {
                        Icon(ChromeIcons.CloseThick, stringResource(R.string.action_close), Modifier.size(18.dp), tint = Am.OnDark)
                    }
                }
                Column(Modifier.weight(1f).padding(horizontal = 8.dp), horizontalAlignment = Alignment.CenterHorizontally) {
                    Text(stringResource(R.string.clip_library_title), color = Am.OnDark, fontSize = 17.sp, fontWeight = FontWeight.Bold, maxLines = 1)
                    Text(stringResource(R.string.clip_library_subtitle), color = Am.Caption, fontSize = 11.sp, maxLines = 1)
                }
                ClipPillButton(stringResource(R.string.clip_library_import), primary = true) { picker.launch() }
            }
        } else {
            Row(
                Modifier.fillMaxWidth().background(Am.Panel).padding(horizontal = 12.dp, vertical = 10.dp),
                verticalAlignment = Alignment.CenterVertically,
            ) {
                Column(Modifier.weight(1f)) {
                    Text(stringResource(R.string.clip_library_title), color = Am.OnDark, fontSize = 15.sp, fontWeight = FontWeight.Bold, maxLines = 1)
                    Text(stringResource(R.string.clip_library_subtitle), color = Am.Caption, fontSize = 11.sp, maxLines = 1)
                }
                ClipPillButton(stringResource(R.string.clip_library_import), primary = true) { picker.launch() }
            }
        }

        Row(
            Modifier.fillMaxWidth().padding(horizontal = 12.dp, vertical = 8.dp),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(8.dp),
        ) {
            Row(
                Modifier.weight(1f).height(40.dp).clip(RoundedCornerShape(20.dp)).background(Am.Field).padding(start = 12.dp, end = 6.dp),
                verticalAlignment = Alignment.CenterVertically,
            ) {
                Icon(TextIcons.Search, null, Modifier.size(16.dp), tint = Am.Caption)
                BasicTextField(
                    value = search,
                    onValueChange = { search = it },
                    modifier = Modifier.weight(1f).padding(start = 8.dp),
                    singleLine = true,
                    textStyle = TextStyle(color = Am.OnDark, fontSize = 14.sp).withUiFont(),
                    cursorBrush = SolidColor(Am.Accent),
                    decorationBox = { inner ->
                        Box(Modifier, Alignment.CenterStart) {
                            if (search.isEmpty()) Text(stringResource(R.string.clip_library_search_hint), color = Am.Caption, fontSize = 14.sp, maxLines = 1)
                            inner()
                        }
                    },
                )
                if (search.isNotEmpty()) {
                    Box(Modifier.size(28.dp).clip(CircleShape).clickable { search = "" }, Alignment.Center) {
                        Icon(ChromeIcons.CloseThick, stringResource(R.string.search_clear), Modifier.size(14.dp), tint = Am.Caption)
                    }
                }
            }
            Box {
                Row(
                    Modifier.height(40.dp).clip(RoundedCornerShape(20.dp)).background(Am.Field).clickable { sortMenuOpen = true }.padding(horizontal = 12.dp),
                    verticalAlignment = Alignment.CenterVertically,
                    horizontalArrangement = Arrangement.spacedBy(4.dp),
                ) {
                    Text(stringResource(sortLabelRes(sortOrder)), color = Am.OnDark, fontSize = 12.sp, fontWeight = FontWeight.Medium, maxLines = 1)
                    Icon(ChromeIcons.ChevronDown, null, Modifier.size(14.dp), tint = Am.Caption)
                }
                if (sortMenuOpen) {
                    Popup(alignment = Alignment.TopEnd, onDismissRequest = { sortMenuOpen = false }, properties = PopupProperties(focusable = true)) {
                        Column(
                            Modifier.width(164.dp).clip(RoundedCornerShape(10.dp)).background(Am.Field)
                                .border(1.dp, Am.Line, RoundedCornerShape(10.dp)).padding(vertical = 4.dp),
                        ) {
                            for (option in SavedClipSort.entries) {
                                Row(
                                    Modifier.fillMaxWidth().height(38.dp).clickable { sortOrder = option; sortMenuOpen = false }.padding(horizontal = 12.dp),
                                    verticalAlignment = Alignment.CenterVertically,
                                ) {
                                    Text(stringResource(sortLabelRes(option)), Modifier.weight(1f), color = Am.OnDark, fontSize = 13.sp, maxLines = 1)
                                    if (option == sortOrder) Icon(PanelIcons.Check, null, Modifier.size(16.dp), tint = Am.Accent)
                                }
                            }
                        }
                    }
                }
            }
        }

        LazyRow(
            Modifier.fillMaxWidth().height(42.dp),
            contentPadding = PaddingValues(horizontal = 12.dp, vertical = 4.dp),
            horizontalArrangement = Arrangement.spacedBy(8.dp),
        ) {
            items(ClipFilter.entries, key = { it.name }) { option ->
                val selected = option == filter
                Box(
                    Modifier.height(32.dp).clip(CircleShape)
                        .background(if (selected) Am.Accent else Am.Field)
                        .clickable { filter = option }
                        .padding(horizontal = 14.dp),
                    Alignment.Center,
                ) {
                    Text(
                        stringResource(option.labelRes),
                        color = if (selected) Am.OnAccent else Am.OnDark,
                        fontSize = 12.sp,
                        fontWeight = if (selected) FontWeight.Bold else FontWeight.Medium,
                        maxLines = 1,
                    )
                }
            }
        }

        Box(Modifier.weight(1f).fillMaxWidth()) {
            when {
                !loaded -> Box(Modifier.fillMaxSize(), Alignment.Center) {
                    CircularProgressIndicator(Modifier.size(28.dp), color = Am.Accent, strokeWidth = 3.dp)
                }
                items.isEmpty() -> {
                    val hasActiveFilters = filter != ClipFilter.ALL || activeQuery.isNotBlank()
                    Column(
                        Modifier.fillMaxSize().padding(28.dp),
                        horizontalAlignment = Alignment.CenterHorizontally,
                        verticalArrangement = Arrangement.Center,
                    ) {
                        Icon(ChromeIcons.ClipLibrary, null, Modifier.size(44.dp), tint = Am.OnDarkDim)
                        Spacer(Modifier.height(12.dp))
                        Text(
                            stringResource(if (hasActiveFilters) R.string.clip_library_empty_filtered else R.string.clip_library_empty),
                            color = Am.Caption,
                            fontSize = 13.sp,
                            textAlign = TextAlign.Center,
                            modifier = Modifier.widthIn(max = 320.dp),
                        )
                        Spacer(Modifier.height(16.dp))
                        Row(horizontalArrangement = Arrangement.spacedBy(10.dp)) {
                            if (hasActiveFilters) {
                                ClipPillButton(stringResource(R.string.clip_library_clear_filters), primary = false) {
                                    filter = ClipFilter.ALL
                                    search = ""
                                }
                            }
                            ClipPillButton(stringResource(R.string.clip_library_import), primary = true) { picker.launch() }
                        }
                    }
                }
                else -> LazyVerticalGrid(
                    columns = GridCells.Adaptive(148.dp),
                    modifier = Modifier.fillMaxSize(),
                    contentPadding = PaddingValues(12.dp),
                    horizontalArrangement = Arrangement.spacedBy(10.dp),
                    verticalArrangement = Arrangement.spacedBy(10.dp),
                ) {
                    items(items, key = { it.id }) { item ->
                        SavedClipCard(
                            item = item,
                            library = library,
                            busy = insertingId == item.id,
                            onClick = { insertClip(item) },
                            onLongClick = { menuTarget = item },
                            onToggleFavorite = {
                                scope.launch {
                                    withContext(Dispatchers.IO) { library.toggleFavorite(item.id) }
                                    ClipLibraryState.revision++
                                }
                            },
                            onOverflow = { menuTarget = item },
                        )
                    }
                }
            }
        }
    }

    importPendingUri?.let { uri ->
        ImportClipDialog(
            uri = uri,
            initialCategory = if (filter == ClipFilter.TWIXTOR) SavedClipCategory.TWIXTOR else if (filter == ClipFilter.OVERLAYS) SavedClipCategory.OVERLAY else SavedClipCategory.CLIP,
            onDismiss = { importPendingUri = null },
            onImported = { item ->
                importPendingUri = null
                Toast.makeText(context, context.getString(R.string.clip_library_imported, item.name), Toast.LENGTH_SHORT).show()
            },
            onFailed = {
                importPendingUri = null
                Toast.makeText(context, context.getString(R.string.clip_library_import_failed), Toast.LENGTH_LONG).show()
            },
        )
    }

    menuTarget?.let { target ->
        Dialog(onDismissRequest = { menuTarget = null }) {
            Column(
                Modifier.widthIn(max = 280.dp).fillMaxWidth().clip(RoundedCornerShape(14.dp)).background(Am.Panel)
                    .border(1.dp, Am.Line, RoundedCornerShape(14.dp)).padding(vertical = 6.dp),
            ) {
                Text(target.name, Modifier.padding(horizontal = 16.dp, vertical = 8.dp), color = Am.OnDarkDim, fontSize = 12.sp, fontWeight = FontWeight.Medium, maxLines = 1, overflow = TextOverflow.Ellipsis)
                if (state != null) {
                    ClipMenuRow(stringResource(R.string.clip_library_insert)) {
                        menuTarget = null
                        insertClip(target)
                    }
                }
                ClipMenuRow(stringResource(if (target.favorite) R.string.clip_library_favorite_remove else R.string.clip_library_favorite_add)) {
                    menuTarget = null
                    scope.launch {
                        withContext(Dispatchers.IO) { library.toggleFavorite(target.id) }
                        ClipLibraryState.revision++
                    }
                }
                ClipMenuRow(stringResource(R.string.clip_library_rename)) {
                    menuTarget = null
                    renameTarget = target
                }
                ClipMenuRow(stringResource(R.string.clip_library_change_category)) {
                    menuTarget = null
                    categoryTarget = target
                }
                ClipMenuRow(stringResource(R.string.clip_library_edit_tags)) {
                    menuTarget = null
                    tagsTarget = target
                }
                ClipMenuRow(stringResource(R.string.clip_library_duplicate)) {
                    menuTarget = null
                    scope.launch {
                        withContext(Dispatchers.IO) { runCatching { library.duplicate(target.id) } }
                        ClipLibraryState.revision++
                    }
                }
                ClipMenuRow(stringResource(R.string.clip_library_delete), color = Am.Warning) {
                    menuTarget = null
                    deleteTarget = target
                }
            }
        }
    }

    renameTarget?.let { target ->
        var text by remember(target.id) { mutableStateOf(target.name) }
        AppDialog(
            onDismissRequest = { renameTarget = null },
            title = { Text(stringResource(R.string.clip_library_rename), color = Am.OnDark) },
            text = { DarkInputField(text, { text = it }, stringResource(R.string.clip_library_name_hint)) },
            confirmButton = {
                DialogPill(stringResource(R.string.done), editor = true) {
                    val trimmed = text.trim()
                    renameTarget = null
                    if (trimmed.isNotEmpty()) {
                        scope.launch {
                            withContext(Dispatchers.IO) { library.rename(target.id, trimmed) }
                            ClipLibraryState.revision++
                        }
                    }
                }
            },
            dismissButton = { DialogPill(stringResource(R.string.cancel), primary = false, editor = true) { renameTarget = null } },
            containerColor = Am.Field,
        )
    }

    categoryTarget?.let { target ->
        var picked by remember(target.id) { mutableStateOf(target.category) }
        AppDialog(
            onDismissRequest = { categoryTarget = null },
            title = { Text(stringResource(R.string.clip_library_change_category), color = Am.OnDark) },
            text = { CategoryChipStrip(picked) { picked = it } },
            confirmButton = {
                DialogPill(stringResource(R.string.done), editor = true) {
                    categoryTarget = null
                    scope.launch {
                        withContext(Dispatchers.IO) { library.setCategory(target.id, picked) }
                        ClipLibraryState.revision++
                    }
                }
            },
            dismissButton = { DialogPill(stringResource(R.string.cancel), primary = false, editor = true) { categoryTarget = null } },
            containerColor = Am.Field,
        )
    }

    tagsTarget?.let { target ->
        var text by remember(target.id) { mutableStateOf(target.tags.joinToString(", ")) }
        AppDialog(
            onDismissRequest = { tagsTarget = null },
            title = { Text(stringResource(R.string.clip_library_edit_tags), color = Am.OnDark) },
            text = { DarkInputField(text, { text = it }, stringResource(R.string.clip_library_tags_hint)) },
            confirmButton = {
                DialogPill(stringResource(R.string.done), editor = true) {
                    val parsed = parseClipTags(text)
                    tagsTarget = null
                    scope.launch {
                        withContext(Dispatchers.IO) { library.setTags(target.id, parsed) }
                        ClipLibraryState.revision++
                    }
                }
            },
            dismissButton = { DialogPill(stringResource(R.string.cancel), primary = false, editor = true) { tagsTarget = null } },
            containerColor = Am.Field,
        )
    }

    deleteTarget?.let { target ->
        AppDialog(
            onDismissRequest = { deleteTarget = null },
            title = { Text(stringResource(R.string.clip_library_delete), color = Am.OnDark) },
            text = { Text(stringResource(R.string.clip_library_delete_confirm, target.name), color = Am.OnDark) },
            confirmButton = {
                DialogPill(stringResource(R.string.clip_library_delete), editor = true) {
                    deleteTarget = null
                    scope.launch {
                        withContext(Dispatchers.IO) { library.delete(target.id) }
                        ClipLibraryState.revision++
                    }
                }
            },
            dismissButton = { DialogPill(stringResource(R.string.cancel), primary = false, editor = true) { deleteTarget = null } },
            containerColor = Am.Field,
        )
    }
}

@Composable
private fun ImportClipDialog(
    uri: Uri,
    initialCategory: SavedClipCategory,
    onDismiss: () -> Unit,
    onImported: (SavedClipItem) -> Unit,
    onFailed: () -> Unit,
) {
    val context = LocalContext.current
    val scope = rememberCoroutineScope()
    val library = remember(context) { ClipLibrary(context.applicationContext) }
    val initialName = remember(uri) {
        uri.lastPathSegment?.substringAfterLast('/')?.substringBeforeLast('.')?.takeIf { it.isNotBlank() } ?: "Clip"
    }
    var name by remember(uri) { mutableStateOf(initialName) }
    var category by remember(uri) { mutableStateOf(initialCategory) }
    var tagsText by remember(uri) { mutableStateOf("") }
    var importing by remember { mutableStateOf(false) }

    Dialog(onDismissRequest = { if (!importing) onDismiss() }) {
        Column(
            Modifier.widthIn(max = 380.dp).fillMaxWidth().clip(RoundedCornerShape(16.dp)).background(Am.Panel)
                .border(1.dp, Am.Line, RoundedCornerShape(16.dp)).padding(16.dp),
            verticalArrangement = Arrangement.spacedBy(10.dp),
        ) {
            Text(stringResource(R.string.clip_library_import_title), color = Am.OnDark, fontSize = 16.sp, fontWeight = FontWeight.Bold)
            DarkInputField(name, { name = it }, stringResource(R.string.clip_library_name_hint))
            CategoryChipStrip(category) { category = it }
            DarkInputField(tagsText, { tagsText = it }, stringResource(R.string.clip_library_tags_hint))
            Row(Modifier.fillMaxWidth().padding(top = 4.dp), horizontalArrangement = Arrangement.End, verticalAlignment = Alignment.CenterVertically) {
                ClipPillButton(stringResource(R.string.cancel), primary = false, enabled = !importing) { onDismiss() }
                Spacer(Modifier.width(8.dp))
                ClipPillButton(stringResource(if (importing) R.string.clip_library_importing else R.string.clip_library_import_btn), primary = true, enabled = !importing) {
                    importing = true
                    scope.launch {
                        try {
                            val imported = importUriToClipLibrary(
                                context = context.applicationContext,
                                library = library,
                                uri = uri,
                                name = name,
                                category = category,
                                tags = parseClipTags(tagsText),
                            )
                            if (imported != null) onImported(imported) else onFailed()
                        } catch (e: CancellationException) {
                            throw e
                        } catch (_: Exception) {
                            onFailed()
                        }
                    }
                }
            }
        }
    }
}

@Composable
private fun SavedClipCard(
    item: SavedClipItem,
    library: ClipLibrary,
    busy: Boolean,
    onClick: () -> Unit,
    onLongClick: () -> Unit,
    onToggleFavorite: () -> Unit,
    onOverflow: () -> Unit,
) {
    val thumbFile = remember(item.id, item.thumbFileName) { library.thumbFile(item) }
    val cacheKey = remember(item.id, item.thumbFileName) { "${item.id}|${item.thumbFileName}" }
    val bitmap by produceState<ImageBitmap?>(cachedClipThumb(cacheKey), cacheKey, thumbFile) {
        val file = thumbFile
        if (file == null) {
            value = null
            return@produceState
        }
        cachedClipThumb(cacheKey)?.let { value = it; return@produceState }
        val decoded = withContext(Dispatchers.IO) {
            if (file.isFile) decodeThumbnail(file, 320) else null
        }
        if (decoded != null) {
            putClipThumb(cacheKey, decoded)
            value = decoded
        }
    }

    val isTwx = item.hasTwixtorOrSpeedRemap || item.category == SavedClipCategory.TWIXTOR
    val shape = RoundedCornerShape(12.dp)

    Column(
        Modifier.fillMaxWidth().clip(shape).background(Am.Panel).border(1.dp, Am.Line, shape)
            .combinedClickable(enabled = !busy, onClick = onClick, onLongClick = onLongClick),
    ) {
        Box(Modifier.fillMaxWidth().aspectRatio(1.45f).background(Am.Well)) {
            val thumb = bitmap
            if (thumb != null) {
                Image(thumb, item.name, Modifier.fillMaxSize(), contentScale = ContentScale.Crop)
            } else {
                Icon(ChromeIcons.MediaTab, null, Modifier.align(Alignment.Center).size(30.dp), tint = Am.OnDarkDim)
            }
            if (isTwx) {
                TwxBadge(Modifier.align(Alignment.TopStart).padding(6.dp))
            }
            Box(
                Modifier.align(Alignment.TopEnd).padding(4.dp).size(26.dp).clip(CircleShape)
                    .background(Color(0x88000000)).clickable(onClick = onToggleFavorite),
                Alignment.Center,
            ) {
                Icon(
                    if (item.favorite) PanelIcons.StarFilled else PanelIcons.Star,
                    stringResource(if (item.favorite) R.string.clip_library_favorite_remove else R.string.clip_library_favorite_add),
                    Modifier.size(14.dp),
                    tint = if (item.favorite) Am.Favorite else Am.OnDark,
                )
            }
            if (item.durationUs > 0L) {
                Text(
                    formatClipDuration(item.durationUs),
                    Modifier.align(Alignment.BottomStart).padding(6.dp).clip(RoundedCornerShape(4.dp))
                        .background(Color(0xB3000000)).padding(horizontal = 5.dp, vertical = 2.dp),
                    color = Color.White,
                    fontSize = 10.sp,
                    fontWeight = FontWeight.Medium,
                    maxLines = 1,
                )
            }
            Box(
                Modifier.align(Alignment.BottomEnd).padding(4.dp).size(26.dp).clip(CircleShape)
                    .background(Color(0x88000000)).clickable(onClick = onOverflow),
                Alignment.Center,
            ) {
                Icon(PanelIcons.More, stringResource(R.string.effects_more), Modifier.size(14.dp), tint = Color.White)
            }
            if (busy) {
                Box(Modifier.fillMaxSize().background(Color(0x88000000)), Alignment.Center) {
                    CircularProgressIndicator(Modifier.size(22.dp), color = Am.Accent, strokeWidth = 2.dp)
                }
            }
        }
        Column(Modifier.fillMaxWidth().padding(horizontal = 8.dp, vertical = 7.dp), verticalArrangement = Arrangement.spacedBy(2.dp)) {
            Text(item.name, color = Am.OnDark, fontSize = 13.sp, fontWeight = FontWeight.SemiBold, maxLines = 1, overflow = TextOverflow.Ellipsis)
            val meta = buildString {
                if (item.width > 0 && item.height > 0) {
                    append("${minOf(item.width, item.height)}p")
                } else {
                    append(stringResource(categoryLabelRes(item.category)))
                }
                if (item.fps > 0f && item.sourceKind != "xml") {
                    append(" · ${item.fps.roundToInt()}fps")
                }
                if (item.tags.isNotEmpty()) {
                    append(" · #${item.tags.first()}")
                }
            }
            Text(meta, color = Am.OnDarkDim, fontSize = 11.sp, maxLines = 1, overflow = TextOverflow.Ellipsis)
        }
    }
}

@Composable
private fun TwxBadge(modifier: Modifier = Modifier) {
    Text(
        stringResource(R.string.clip_library_badge_twx),
        modifier.clip(RoundedCornerShape(4.dp)).background(Am.Accent).padding(horizontal = 5.dp, vertical = 2.dp),
        color = Am.OnAccent,
        fontSize = 10.sp,
        fontWeight = FontWeight.ExtraBold,
        maxLines = 1,
    )
}

@Composable
private fun CategoryChipStrip(selected: SavedClipCategory, onSelect: (SavedClipCategory) -> Unit) {
    Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(6.dp)) {
        for (cat in SavedClipCategory.entries) {
            val active = cat == selected
            Box(
                Modifier.weight(1f).height(32.dp).clip(RoundedCornerShape(8.dp))
                    .background(if (active) Am.Accent else Am.Field)
                    .clickable { onSelect(cat) },
                Alignment.Center,
            ) {
                Text(
                    stringResource(categoryLabelRes(cat)),
                    color = if (active) Am.OnAccent else Am.OnDark,
                    fontSize = 11.sp,
                    fontWeight = if (active) FontWeight.Bold else FontWeight.Medium,
                    maxLines = 1,
                )
            }
        }
    }
}

@Composable
private fun DarkInputField(value: String, onChange: (String) -> Unit, hint: String) {
    BasicTextField(
        value = value,
        onValueChange = onChange,
        modifier = Modifier.fillMaxWidth().clip(RoundedCornerShape(8.dp)).background(Am.Field).padding(horizontal = 12.dp, vertical = 10.dp),
        singleLine = true,
        textStyle = TextStyle(color = Am.OnDark, fontSize = 14.sp).withUiFont(),
        cursorBrush = SolidColor(Am.Accent),
        decorationBox = { inner ->
            Box(Modifier, Alignment.CenterStart) {
                if (value.isEmpty()) Text(hint, color = Am.Caption, fontSize = 14.sp, maxLines = 1)
                inner()
            }
        },
    )
}

@Composable
private fun ClipPillButton(label: String, primary: Boolean, enabled: Boolean = true, onClick: () -> Unit) {
    Box(
        Modifier.height(34.dp).alpha(if (enabled) 1f else 0.4f).clip(CircleShape)
            .background(if (primary) Am.Accent else Am.Field)
            .clickable(enabled = enabled, onClick = onClick)
            .padding(horizontal = 14.dp),
        Alignment.Center,
    ) {
        Text(
            label,
            color = if (primary) Am.OnAccent else Am.OnDark,
            fontSize = 12.sp,
            fontWeight = FontWeight.Bold,
            maxLines = 1,
        )
    }
}

@Composable
private fun ClipMenuRow(label: String, color: Color = Am.OnDark, onClick: () -> Unit) {
    Box(Modifier.fillMaxWidth().height(42.dp).clickable(onClick = onClick).padding(horizontal = 16.dp), Alignment.CenterStart) {
        Text(label, color = color, fontSize = 14.sp, maxLines = 1, overflow = TextOverflow.Ellipsis)
    }
}
