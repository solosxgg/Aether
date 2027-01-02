package app.absentmotion.ui.home

import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.combinedClickable
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.offset
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.grid.GridCells
import androidx.compose.foundation.lazy.grid.GridItemSpan
import androidx.compose.foundation.lazy.grid.LazyVerticalGrid
import androidx.compose.foundation.lazy.grid.itemsIndexed as gridItemsIndexed
import androidx.compose.foundation.lazy.grid.rememberLazyGridState
import androidx.compose.foundation.lazy.itemsIndexed
import androidx.compose.foundation.lazy.rememberLazyListState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.BasicTextField
import androidx.compose.material3.Icon
import androidx.compose.material3.RadioButton
import androidx.compose.material3.RadioButtonDefaults
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.produceState
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.draw.drawBehind
import androidx.compose.ui.geometry.CornerRadius
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Rect
import androidx.compose.ui.geometry.RoundRect
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.ImageBitmap
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.PathFillType
import androidx.compose.ui.graphics.SolidColor
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.layout.LayoutCoordinates
import androidx.compose.ui.layout.boundsInRoot
import androidx.compose.ui.layout.onGloballyPositioned
import androidx.compose.ui.layout.positionInRoot
import androidx.compose.ui.platform.LocalConfiguration
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import app.absentmotion.R
import app.absentmotion.library.AppSettings
import app.absentmotion.library.ProjectInfo
import app.absentmotion.platform.LocalContext
import app.absentmotion.ui.AppDialog
import app.absentmotion.ui.editor.ChromeIcons
import app.absentmotion.ui.editor.NoMatches
import app.absentmotion.ui.editor.PanelIcons
import app.absentmotion.ui.editor.SearchField
import app.absentmotion.ui.editor.debounced
import app.absentmotion.ui.editor.matchesSearch
import app.absentmotion.ui.editor.scrollShade
import app.absentmotion.ui.theme.Am
import app.absentmotion.ui.theme.Motion
import app.absentmotion.ui.theme.animatedColor
import app.absentmotion.ui.theme.enterFade
import app.absentmotion.ui.theme.enterOnce
import app.absentmotion.ui.theme.withUiFont
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext

@Composable
internal fun ProjectsHubTab(
    modifier: Modifier,
    projects: List<ProjectInfo>,
    loaded: Boolean,
    filterTab: Int,
    onFilterTab: (Int) -> Unit,
    settings: AppSettings,
    version: Int,
    onOpen: (String) -> Unit,
    onExport: (String) -> Unit,
    onUpload: () -> Unit,
    onImportNova: () -> Unit,
    onImportLink: (() -> Unit)?,
    onRename: (String, String) -> Unit,
    onDuplicate: (String) -> Unit,
    onDelete: (String) -> Unit,
    onHistory: (ProjectInfo) -> Unit,
    onCollect: (String) -> Unit,
    wide: Boolean,
    usedBy: (String) -> List<String>,
    chosen: Set<String>,
    onChosen: (Set<String>) -> Unit,
    scrollStateValues: IntArray,
) {
    var search by rememberSaveable { mutableStateOf("") }
    val query = debounced(search)
    var gridView by rememberSaveable { mutableStateOf(wide) }
    val shown = remember(projects, filterTab, query) {
        projects.filter { info ->
            val matchesKind = when (filterTab) {
                1 -> !info.isElement
                2 -> info.isElement
                else -> true
            }
            matchesKind && matchesSearch(query, info.title)
        }
    }
    val thumbs = remember {
        object : LinkedHashMap<String, Thumb>(16, 0.75f, true) {
            override fun removeEldestEntry(eldest: MutableMap.MutableEntry<String, Thumb>?) = size > 64
        }
    }
    val seen = remember { HashSet<Any>() }
    val listState = rememberLazyListState(scrollStateValues[0], scrollStateValues[1])
    val gridState = rememberLazyGridState(scrollStateValues[0], scrollStateValues[1])
    DisposableEffect(gridView) {
        onDispose {
            scrollStateValues[0] = if (gridView) gridState.firstVisibleItemIndex else listState.firstVisibleItemIndex
            scrollStateValues[1] = if (gridView) gridState.firstVisibleItemScrollOffset else listState.firstVisibleItemScrollOffset
        }
    }
    val context = LocalContext.current
    var menu by remember { mutableStateOf<Pair<String, Rect>?>(null) }
    var deleting by remember { mutableStateOf<ProjectInfo?>(null) }
    var renaming by remember { mutableStateOf<ProjectInfo?>(null) }
    var origin by remember { mutableStateOf(Offset.Zero) }
    val sort = ProjectSort.fromSetting(settings.sortBy)
    val locale = LocalConfiguration.current.locales[0]
    val rows = remember(shown, sort, locale) {
        if (listState.firstVisibleItemIndex == 0 && listState.firstVisibleItemScrollOffset == 0) listState.requestScrollToItem(0)
        if (gridState.firstVisibleItemIndex == 0 && gridState.firstVisibleItemScrollOffset == 0) gridState.requestScrollToItem(0)
        sortedProjectRows(shown, sort, dateHeader(locale))
    }

    val listCard: @Composable (ProjectInfo, Int, Modifier) -> Unit = { info, i, itemModifier ->
        ProjectCard(
            info, version, thumbs, itemModifier.enterOnce(seen, info.id, i), menuOpen = menu?.first == info.id,
            onMenu = { menu = info.id to it },
            onDismissMenu = { menu = null },
            onOpen = { if (info.damaged) onHistory(info) else onOpen(info.id) },
            onRename = { menu = null; renaming = info },
            onExport = { menu = null; onExport(info.id) },
            onDuplicate = { menu = null; onDuplicate(info.id) },
            onDelete = { menu = null; deleting = info },
            onHistory = { menu = null; onHistory(info) },
            onCollect = { menu = null; onCollect(info.id) },
            onSend = { menu = null; DeviceSend.scan(context, info) },
            vibrate = settings.vibration,
            selecting = chosen.isNotEmpty(),
            selected = info.id in chosen,
            onChoose = { menu = null; onChosen(if (info.id in chosen) chosen - info.id else chosen + info.id) },
        )
    }

    val gridCard: @Composable (ProjectInfo, Int, Modifier) -> Unit = { info, i, itemModifier ->
        ProjectGridCard(
            info, version, thumbs, itemModifier.enterOnce(seen, info.id, i), menuOpen = menu?.first == info.id,
            onMenu = { menu = info.id to it },
            onDismissMenu = { menu = null },
            onOpen = { if (info.damaged) onHistory(info) else onOpen(info.id) },
            onRename = { menu = null; renaming = info },
            onExport = { menu = null; onExport(info.id) },
            onDuplicate = { menu = null; onDuplicate(info.id) },
            onDelete = { menu = null; deleting = info },
            onHistory = { menu = null; onHistory(info) },
            onCollect = { menu = null; onCollect(info.id) },
            onSend = { menu = null; DeviceSend.scan(context, info) },
            vibrate = settings.vibration,
            selecting = chosen.isNotEmpty(),
            selected = info.id in chosen,
            onChoose = { menu = null; onChosen(if (info.id in chosen) chosen - info.id else chosen + info.id) },
        )
    }

    Box(modifier.fillMaxWidth().onGloballyPositioned { origin = it.positionInRoot() }) {
        Column(Modifier.fillMaxSize()) {
            Spacer(Modifier.height(8.dp))
            SearchField(
                search,
                { search = it },
                Modifier.padding(horizontal = 16.dp).fillMaxWidth().height(42.dp),
                hint = stringResource(R.string.home_search_hint),
                background = Am.Card,
                content = Am.Navy,
                faint = Am.HomeDim,
                autoFocus = false,
            )
            Spacer(Modifier.height(12.dp))
            Row(
                Modifier.fillMaxWidth().padding(horizontal = 16.dp),
                horizontalArrangement = Arrangement.spacedBy(8.dp),
                verticalAlignment = Alignment.CenterVertically,
            ) {
                Chip(stringResource(R.string.projects_tab_all), filterTab == 0, crisp = true) { onFilterTab(0) }
                Chip(stringResource(R.string.home_tab_projects), filterTab == 1, crisp = true) { onFilterTab(1) }
                Chip(stringResource(R.string.home_tab_assets), filterTab == 2, crisp = true) { onFilterTab(2) }
                Spacer(Modifier.weight(1f))
                Box(
                    Modifier
                        .size(36.dp)
                        .clip(RoundedCornerShape(8.dp))
                        .background(Am.Card)
                        .border(1.dp, Am.HomeLine, RoundedCornerShape(8.dp))
                        .clickable(role = Role.Button) { gridView = !gridView },
                    contentAlignment = Alignment.Center,
                ) {
                    Icon(
                        if (gridView) HomeIcons.ListView else HomeIcons.GridView,
                        stringResource(if (gridView) R.string.projects_toggle_list else R.string.projects_toggle_grid),
                        Modifier.size(18.dp),
                        tint = Am.Navy,
                    )
                }
            }
            if (shown.isNotEmpty()) {
                Spacer(Modifier.height(8.dp))
                ProjectsSortHeader(
                    title = stringResource(if (filterTab == 2) R.string.home_tab_assets else R.string.home_your_projects),
                    count = shown.size,
                    sort = sort,
                    onSort = { settings.sortBy = it.settingValue },
                )
            }
            val assets = filterTab == 2
            if (settings.xmlUpload || (!assets && onImportLink != null)) {
                HomeImportRow(
                    assets,
                    onUpload.takeIf { settings.xmlUpload },
                    Modifier.padding(start = 16.dp, end = 16.dp, top = 8.dp).then(if (wide) WideCard else Modifier),
                    onImportLink,
                    onImportNova = onImportNova,
                )
            }
            if (shown.isNotEmpty()) {
                if (gridView) {
                    LazyVerticalGrid(
                        GridCells.Fixed(if (wide) 3 else 2),
                        Modifier.fillMaxSize().scrollShade(gridState.canScrollBackward, gridState.canScrollForward, depth = 32.dp, color = Am.HomeBg),
                        gridState,
                        contentPadding = PaddingValues(start = 16.dp, end = 16.dp, top = 12.dp, bottom = 28.dp),
                        horizontalArrangement = Arrangement.spacedBy(12.dp),
                        verticalArrangement = Arrangement.spacedBy(12.dp),
                    ) {
                        gridItemsIndexed(
                            rows,
                            key = { _, r -> if (r is ListRow.Card) "g-" + r.info.id else "gdate-${(r as ListRow.Date).text}" },
                            span = { _, r -> GridItemSpan(if (r is ListRow.Date) maxLineSpan else 1) },
                        ) { i, row ->
                            when (row) {
                                is ListRow.Date -> DateLabel(row.text, first = i == 0, Modifier.animateItem(fadeInSpec = Motion.fast(), placementSpec = Motion.enter(), fadeOutSpec = Motion.exit()))
                                is ListRow.Card -> gridCard(row.info, i, Modifier.animateItem(fadeInSpec = Motion.fast(), placementSpec = Motion.enter(), fadeOutSpec = Motion.exit()))
                            }
                        }
                    }
                } else {
                    LazyColumn(
                        Modifier.fillMaxSize().scrollShade(listState.canScrollBackward, listState.canScrollForward, depth = 32.dp, color = Am.HomeBg),
                        listState,
                        contentPadding = PaddingValues(start = 16.dp, end = 16.dp, top = 12.dp, bottom = 28.dp),
                    ) {
                        itemsIndexed(rows, key = { _, r -> if (r is ListRow.Card) "p-" + r.info.id else "date-${(r as ListRow.Date).text}" }) { i, row ->
                            when (row) {
                                is ListRow.Date -> DateLabel(row.text, first = i == 0, Modifier.animateItem(fadeInSpec = Motion.fast(), placementSpec = Motion.enter(), fadeOutSpec = Motion.exit()))
                                is ListRow.Card -> listCard(row.info, i, Modifier.animateItem(fadeInSpec = Motion.fast(), placementSpec = Motion.enter(), fadeOutSpec = Motion.exit()))
                            }
                        }
                    }
                }
            }
        }
        if (loaded && shown.isEmpty() && query.isNotBlank()) {
            NoMatches(query, if (filterTab == 2) R.string.search_no_assets else R.string.search_no_projects, Modifier.fillMaxWidth().padding(top = 180.dp), Am.Navy, 17.sp)
        } else if (loaded && shown.isEmpty()) {
            EmptyState(element = filterTab == 2)
        }
        menu?.let { (_, bounds) ->
            Box(
                Modifier.fillMaxSize().enterFade()
                    .drawBehind {
                        val hole = Path().apply {
                            fillType = PathFillType.EvenOdd
                            addRect(Rect(Offset.Zero, size))
                            addRoundRect(RoundRect(bounds.translate(-origin), CornerRadius(12.dp.toPx())))
                        }
                        drawPath(hole, Am.MenuScrim)
                    }
                    .pointerInput(Unit) { detectTapGestures { menu = null } },
            )
        }
    }

    deleting?.let { target ->
        val users by produceState(emptyList<String>(), target.id) { if (target.isElement) value = withContext(Dispatchers.IO) { usedBy(target.id) } }
        AppDialog(
            onDismissRequest = { deleting = null },
            title = { Text(stringResource(if (target.isElement) R.string.home_delete_asset_title else R.string.home_delete_project_title), color = Am.Navy) },
            text = if (users.isEmpty()) null else { { Text(stringResource(R.string.home_delete_asset_used, users.take(6).joinToString(", ") + if (users.size > 6) ", …" else ""), color = Am.Navy) } },
            dismissButton = { DialogPill(stringResource(R.string.cancel), primary = false) { deleting = null } },
            confirmButton = { DialogPill(stringResource(R.string.delete)) { deleting = null; onDelete(target.id) } },
            containerColor = Am.Card,
        )
    }

    renaming?.let { target ->
        ProjectRenameDialog(
            initial = target.title,
            onDone = { newName ->
                val clean = newName.trim()
                renaming = null
                if (clean.isNotEmpty() && clean != target.title) {
                    onRename(target.id, clean)
                }
            },
            onDismiss = { renaming = null },
        )
    }
}

@Composable
private fun ProjectsSortHeader(
    title: String,
    count: Int,
    sort: ProjectSort,
    onSort: (ProjectSort) -> Unit,
) {
    var open by remember { mutableStateOf(false) }
    Row(
        Modifier.fillMaxWidth().heightIn(min = 42.dp).padding(horizontal = 16.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Text("$title ($count)", Modifier.weight(1f), color = Am.Navy, fontSize = 16.sp, fontWeight = FontWeight.Bold, maxLines = 1)
        Box {
            Row(Modifier.height(40.dp).clip(RoundedCornerShape(8.dp)).clickable { open = true }.padding(horizontal = 8.dp), verticalAlignment = Alignment.CenterVertically) {
                Text(
                    stringResource(
                        when (sort) {
                            ProjectSort.LastEdited -> R.string.home_sort_by_date
                            ProjectSort.Name -> R.string.home_sort_by_name
                            ProjectSort.Duration -> R.string.projects_sort_by_duration
                        },
                    ),
                    color = Am.Navy,
                    fontSize = 14.sp,
                )
                Icon(HomeIcons.ChevronDown, null, Modifier.size(20.dp), tint = Am.Navy)
            }
            RefMenu(open, { open = false }, Am.Card, RoundedCornerShape(14.dp), Modifier.width(216.dp)) {
                ProjectSortRow(stringResource(R.string.projects_sort_last_edited), sort == ProjectSort.LastEdited) { open = false; onSort(ProjectSort.LastEdited) }
                ProjectSortRow(stringResource(R.string.projects_sort_name), sort == ProjectSort.Name) { open = false; onSort(ProjectSort.Name) }
                ProjectSortRow(stringResource(R.string.projects_sort_duration), sort == ProjectSort.Duration) { open = false; onSort(ProjectSort.Duration) }
            }
        }
    }
}

@Composable
private fun ProjectSortRow(label: String, selected: Boolean, onClick: () -> Unit) {
    Row(Modifier.fillMaxWidth().height(48.dp).clickable(onClick = onClick).padding(start = 16.dp), verticalAlignment = Alignment.CenterVertically) {
        Text(label, Modifier.weight(1f), color = Am.HomeInk, fontSize = 15.sp)
        RadioButton(
            selected,
            onClick,
            colors = RadioButtonDefaults.colors(selectedColor = Am.Navy, unselectedColor = Am.HomeDim),
        )
    }
}

@Composable
private fun ProjectGridCard(
    info: ProjectInfo,
    version: Int,
    thumbs: MutableMap<String, Thumb>,
    modifier: Modifier,
    menuOpen: Boolean,
    onMenu: (Rect) -> Unit,
    onDismissMenu: () -> Unit,
    onOpen: () -> Unit,
    onRename: () -> Unit,
    onExport: () -> Unit,
    onDuplicate: () -> Unit,
    onDelete: () -> Unit,
    onHistory: () -> Unit,
    onCollect: () -> Unit,
    onSend: () -> Unit,
    vibrate: Boolean,
    selecting: Boolean,
    selected: Boolean,
    onChoose: () -> Unit,
) {
    val coords = remember { arrayOfNulls<LayoutCoordinates>(1) }
    val pick = remember { HoldPick() }
    val bitmap by produceState<ImageBitmap?>(thumbs[info.id]?.image, info.id, info.modified, info.thumbnail, version) {
        val file = info.thumbnail
        if (file == null) {
            value = null
            return@produceState
        }
        val stamp = withContext(Dispatchers.IO) { file.lastModified() }
        thumbs[info.id]?.takeIf { it.stamp == stamp }?.let { value = it.image; return@produceState }
        val decoded = withContext(Dispatchers.IO) { decodeThumbnail(file) }
        if (decoded != null) {
            thumbs[info.id] = Thumb(stamp, decoded)
            value = decoded
        }
    }
    val shape = RoundedCornerShape(12.dp)
    Box(
        modifier
            .fillMaxWidth()
            .onGloballyPositioned { coords[0] = it }
            .clip(shape)
            .background(Am.Card)
            .border(if (selected) 2.dp else 1.dp, animatedColor(if (selected) Am.Accent else Am.HomeLine), shape)
            .combinedClickable(onLongClick = onChoose, onClick = if (selecting) onChoose else onOpen),
    ) {
        Column(Modifier.fillMaxWidth()) {
            Box(Modifier.fillMaxWidth().height(100.dp).background(Am.HomePanel)) {
                val thumb = bitmap
                if (thumb != null) {
                    Image(thumb, null, Modifier.fillMaxSize(), contentScale = ContentScale.Crop)
                } else {
                    Icon(HomeIcons.ProjectsTabOff, null, Modifier.align(Alignment.Center).size(28.dp), tint = Am.HomeDim)
                }
                if (!info.damaged) {
                    Text(
                        duration(info.durationMs),
                        Modifier.align(Alignment.BottomStart).padding(6.dp).clip(RoundedCornerShape(5.dp)).background(Color.Black.copy(alpha = 0.68f)).padding(horizontal = 5.dp, vertical = 2.dp),
                        color = Color.White,
                        fontSize = 10.sp,
                        fontWeight = FontWeight.SemiBold,
                        maxLines = 1,
                    )
                }
                if (selecting) {
                    Box(
                        Modifier.align(Alignment.TopEnd).padding(6.dp).size(22.dp).clip(CircleShape)
                            .background(animatedColor(if (selected) Am.Accent else Color.Black.copy(alpha = 0.45f)))
                            .border(1.5.dp, animatedColor(if (selected) Am.Accent else Color.White), CircleShape),
                        contentAlignment = Alignment.Center,
                    ) {
                        if (selected) Icon(PanelIcons.Check, null, Modifier.size(14.dp), tint = Am.OnAccent)
                    }
                }
            }
            Row(Modifier.fillMaxWidth().padding(start = 10.dp, end = 2.dp, top = 8.dp, bottom = 8.dp), verticalAlignment = Alignment.CenterVertically) {
                Column(Modifier.weight(1f)) {
                    Text(info.title, color = Am.Navy, fontSize = 14.sp, fontWeight = FontWeight.Bold, maxLines = 1, overflow = TextOverflow.Ellipsis)
                    Spacer(Modifier.height(2.dp))
                    Text(
                        if (info.damaged) stringResource(R.string.damaged_restore_a_version) else "${minOf(info.width, info.height)}p • ${info.fps}fps",
                        color = if (info.damaged) Am.Accent else Am.HomeDim,
                        fontSize = 11.sp,
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis,
                    )
                }
                if (!selecting) {
                    Box(
                        Modifier.size(34.dp).clickable { coords[0]?.let { onMenu(it.boundsInRoot()) } }
                            .holdToPick(pick, vibrate) { coords[0]?.let { onMenu(it.boundsInRoot()) } },
                        contentAlignment = Alignment.Center,
                    ) {
                        Icon(HomeIcons.More, stringResource(R.string.home_more), Modifier.size(18.dp), tint = Am.HomeDim)
                    }
                }
            }
        }
        Box(Modifier.align(Alignment.BottomEnd).offset(y = 8.dp)) {
            RefMenu(menuOpen, onDismissMenu, Am.Card, RoundedCornerShape(14.dp), Modifier.width(240.dp)) {
                if (!info.damaged) {
                    MenuRow(stringResource(R.string.rename), HomeIcons.Pencil, onRename, pick)
                    MenuRow(stringResource(R.string.export), HomeIcons.Export, onExport, pick)
                    MenuRow(stringResource(if (info.isElement) R.string.home_duplicate_asset else R.string.home_duplicate), HomeIcons.Duplicate, onDuplicate, pick)
                    MenuRow(stringResource(R.string.home_collect_media), HomeIcons.Folder, onCollect, pick)
                }
                MenuRow(stringResource(R.string.version_history), ChromeIcons.Undo, onHistory, pick)
                if (!info.damaged && app.absentmotion.platform.PlatformFeatures.deviceSend) MenuRow(stringResource(R.string.send_to_device), HomeIcons.Devices, onSend, pick)
                MenuRow(stringResource(if (info.isElement) R.string.home_delete_asset else R.string.delete), HomeIcons.Delete, onDelete, pick)
            }
        }
    }
}

@Composable
private fun ProjectRenameDialog(initial: String, onDone: (String) -> Unit, onDismiss: () -> Unit) {
    var text by remember { mutableStateOf(initial) }
    AppDialog(
        onDismissRequest = onDismiss,
        title = { Text(stringResource(R.string.rename), color = Am.Navy) },
        text = {
            BasicTextField(
                text,
                { text = it },
                Modifier.fillMaxWidth().clip(RoundedCornerShape(6.dp)).background(Am.HomeBg).padding(12.dp),
                textStyle = TextStyle(color = Am.Navy, fontSize = 16.sp).withUiFont(),
                singleLine = true,
                cursorBrush = SolidColor(Am.Navy),
            )
        },
        confirmButton = { DialogPill(stringResource(R.string.done)) { onDone(text.ifBlank { initial }) } },
        dismissButton = { DialogPill(stringResource(R.string.cancel), primary = false, onClick = onDismiss) },
        containerColor = Am.Card,
    )
}
