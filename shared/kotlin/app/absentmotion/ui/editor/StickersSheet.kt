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
import androidx.compose.foundation.layout.fillMaxHeight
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
import androidx.compose.foundation.lazy.grid.GridItemSpan
import androidx.compose.foundation.lazy.grid.LazyVerticalGrid
import androidx.compose.foundation.lazy.grid.items
import androidx.compose.foundation.lazy.grid.rememberLazyGridState
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.BasicTextField
import androidx.compose.foundation.text.KeyboardActions
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.Icon
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.derivedStateOf
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.draw.drawBehind
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.ImageBitmap
import androidx.compose.ui.graphics.SolidColor
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.platform.LocalFocusManager
import androidx.compose.ui.platform.LocalSoftwareKeyboardController
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.input.ImeAction
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.compose.ui.window.Dialog
import androidx.compose.ui.window.DialogProperties
import app.absentmotion.R
import app.absentmotion.editor.EditorState
import app.absentmotion.editor.addSticker
import app.absentmotion.editor.keepCopy
import app.absentmotion.media.imageDeclaration
import app.absentmotion.model.MediaDeclaration
import app.absentmotion.platform.ActivityResultContracts
import app.absentmotion.platform.LocalContext
import app.absentmotion.platform.Toast
import app.absentmotion.platform.Uri
import app.absentmotion.platform.rememberLauncherForActivityResult
import app.absentmotion.stickers.LocalSticker
import app.absentmotion.stickers.OnlineSticker
import app.absentmotion.stickers.StickerApiErrorKind
import app.absentmotion.stickers.StickerApiException
import app.absentmotion.stickers.StickerRepository
import app.absentmotion.ui.theme.Am
import app.absentmotion.ui.theme.withUiFont
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import java.io.File
import kotlin.math.ceil

private enum class StickerChip(val labelRes: Int, val query: String?, val localOnly: Boolean = false, val favoritesOnly: Boolean = false) {
    Trending(R.string.stickers_tab_trending, null),
    Downloaded(R.string.stickers_tab_downloaded, null, localOnly = true),
    Favorites(R.string.stickers_tab_favorites, null, localOnly = true, favoritesOnly = true),
    Fire(R.string.stickers_cat_fire, "fire"),
    Neon(R.string.stickers_cat_neon, "neon"),
    Sparkles(R.string.stickers_cat_sparkles, "sparkles"),
    Arrows(R.string.stickers_cat_arrows, "arrows"),
    Effects(R.string.stickers_cat_effects, "effects"),
    Anime(R.string.stickers_cat_anime, "anime"),
    Social(R.string.stickers_cat_social, "social"),
    Text(R.string.stickers_cat_text, "text"),
    Meme(R.string.stickers_cat_meme, "meme"),
}

private sealed class StickerMenuTarget {
    class Online(val sticker: OnlineSticker) : StickerMenuTarget()
    class Local(val sticker: LocalSticker) : StickerMenuTarget()
}

@Composable
internal fun StickersSheet(state: EditorState, onClose: () -> Unit) {
    val context = LocalContext.current
    val scope = rememberCoroutineScope()
    val focus = LocalFocusManager.current
    val keyboard = LocalSoftwareKeyboardController.current
    val gridState = rememberLazyGridState()

    var chip by remember { mutableStateOf(StickerChip.Trending) }
    var input by remember { mutableStateOf("") }
    var debouncedQuery by remember { mutableStateOf("") }
    var searchToken by remember { mutableIntStateOf(0) }
    var retryToken by remember { mutableIntStateOf(0) }
    var moreToken by remember { mutableIntStateOf(0) }

    var apiKey by remember { mutableStateOf(StickerRepository.effectiveApiKey(context)) }
    var setupKeyInput by remember { mutableStateOf("") }
    var keyDialogOpen by remember { mutableStateOf(false) }
    var dialogKeyInput by remember { mutableStateOf(StickerRepository.savedApiKey(context)) }

    var onlineItems by remember { mutableStateOf(emptyList<OnlineSticker>()) }
    var nextOffset by remember { mutableStateOf<Int?>(null) }
    var loading by remember { mutableStateOf(false) }
    var errorKind by remember { mutableStateOf<StickerApiErrorKind?>(null) }
    var loadingMore by remember { mutableStateOf(false) }
    var moreFailed by remember { mutableStateOf(false) }

    var localItems by remember { mutableStateOf(emptyList<LocalSticker>()) }
    var busyId by remember { mutableStateOf<String?>(null) }
    var menuTarget by remember { mutableStateOf<StickerMenuTarget?>(null) }

    val downloadedMap = remember(localItems) { localItems.associateBy { it.id } }
    val favoriteIds = remember(localItems) { localItems.filter { it.favorite }.mapTo(HashSet()) { it.id } }

    LaunchedEffect(Unit) {
        localItems = StickerRepository.listLocal(context)
    }

    LaunchedEffect(input) {
        val trimmed = input.trim()
        if (trimmed == debouncedQuery) return@LaunchedEffect
        delay(400)
        debouncedQuery = trimmed
    }

    val activeOnlineQuery = if (!chip.localOnly) {
        debouncedQuery.ifEmpty { chip.query.orEmpty() }
    } else ""

    LaunchedEffect(chip, activeOnlineQuery, apiKey, searchToken, retryToken) {
        if (chip.localOnly) {
            loading = false
            errorKind = null
            return@LaunchedEffect
        }
        if (apiKey.isBlank()) {
            onlineItems = emptyList()
            nextOffset = null
            loading = false
            errorKind = StickerApiErrorKind.MissingKey
            return@LaunchedEffect
        }
        loading = true
        errorKind = null
        moreFailed = false
        loadingMore = false
        onlineItems = emptyList()
        nextOffset = null
        try {
            val page = StickerRepository.fetchPage(apiKey, activeOnlineQuery, 0)
            onlineItems = page.items
            nextOffset = page.nextOffset
        } catch (e: CancellationException) {
            throw e
        } catch (e: StickerApiException) {
            errorKind = e.kind
        } catch (_: Exception) {
            errorKind = StickerApiErrorKind.Network
        }
        loading = false
    }

    val nearEnd by remember {
        derivedStateOf {
            val last = gridState.layoutInfo.visibleItemsInfo.lastOrNull()?.index ?: -1
            onlineItems.isNotEmpty() && last >= onlineItems.size - 6
        }
    }

    LaunchedEffect(nearEnd, nextOffset, loading, errorKind, moreFailed, moreToken, chip, activeOnlineQuery, apiKey) {
        if (chip.localOnly || !nearEnd || loading || errorKind != null || moreFailed || loadingMore) return@LaunchedEffect
        val offset = nextOffset ?: return@LaunchedEffect
        if (apiKey.isBlank()) return@LaunchedEffect
        loadingMore = true
        val page = try {
            StickerRepository.fetchPage(apiKey, activeOnlineQuery, offset)
        } catch (e: CancellationException) {
            loadingMore = false
            throw e
        } catch (_: Exception) {
            null
        }
        if (page == null) {
            moreFailed = true
        } else {
            onlineItems = (onlineItems + page.items).distinctBy { it.id }
            nextOffset = if (page.items.isEmpty()) null else page.nextOffset
        }
        loadingMore = false
    }

    val importLauncher = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri: Uri? ->
        if (uri == null) return@rememberLauncherForActivityResult
        scope.launch {
            val imported = try {
                StickerRepository.importLocalSticker(context, uri)
            } catch (e: CancellationException) {
                throw e
            } catch (_: Exception) {
                null
            }
            if (imported != null) {
                localItems = StickerRepository.listLocal(context)
            } else {
                Toast.makeText(context, context.getString(R.string.stickers_import_failed), Toast.LENGTH_SHORT).show()
            }
        }
    }

    suspend fun insertFile(file: File, title: String) {
        val raw = imageDeclaration(context, Uri.fromFile(file)) ?: return
        val labeled = MediaDeclaration(raw.node.with("title", title).with("filename", file.name))
        val kept = state.keepCopy(context, labeled, always = true)
        state.addSticker(kept)
    }

    fun selectOnline(sticker: OnlineSticker) {
        if (busyId != null) return
        busyId = sticker.id
        scope.launch {
            try {
                val local = StickerRepository.downloadSticker(context, sticker)
                localItems = StickerRepository.listLocal(context)
                insertFile(StickerRepository.localFile(context, local), local.title)
            } catch (e: CancellationException) {
                throw e
            } catch (_: Exception) {
                Toast.makeText(context, context.getString(R.string.stickers_download_failed), Toast.LENGTH_SHORT).show()
            } finally {
                busyId = null
            }
        }
    }

    fun selectLocal(sticker: LocalSticker) {
        if (busyId != null) return
        busyId = sticker.id
        scope.launch {
            try {
                localItems = StickerRepository.markUsed(context, sticker.id)
                insertFile(StickerRepository.localFile(context, sticker), sticker.title)
            } catch (e: CancellationException) {
                throw e
            } catch (_: Exception) {
                Toast.makeText(context, context.getString(R.string.stickers_download_failed), Toast.LENGTH_SHORT).show()
            } finally {
                busyId = null
            }
        }
    }

    fun submitSearch() {
        focus.clearFocus()
        keyboard?.hide()
        val text = input.trim()
        input = text
        debouncedQuery = text
        searchToken++
    }

    fun saveApiKey(raw: String) {
        StickerRepository.setSavedApiKey(context, raw)
        apiKey = StickerRepository.effectiveApiKey(context)
        dialogKeyInput = StickerRepository.savedApiKey(context)
        setupKeyInput = ""
        keyDialogOpen = false
        retryToken++
        if (apiKey.isNotBlank()) {
            Toast.makeText(context, context.getString(R.string.stickers_key_saved), Toast.LENGTH_SHORT).show()
        }
    }

    val shownLocal = remember(localItems, chip, debouncedQuery) {
        val base = if (chip.favoritesOnly) localItems.filter { it.favorite } else localItems
        if (debouncedQuery.isEmpty()) base else base.filter { it.title.contains(debouncedQuery, ignoreCase = true) }
    }

    Dialog(
        onDismissRequest = onClose,
        properties = DialogProperties(usePlatformDefaultWidth = false, decorFitsSystemWindows = false, dismissOnClickOutside = false),
    ) {
        Box(
            Modifier.fillMaxSize().background(Am.PanelInset)
                .windowInsetsPadding(WindowInsets.safeDrawing).imePadding(),
        ) {
            Column(Modifier.fillMaxSize()) {
                Row(
                    Modifier.fillMaxWidth().height(56.dp).background(Am.Panel).padding(horizontal = 6.dp),
                    verticalAlignment = Alignment.CenterVertically,
                ) {
                    StickerHeaderIconButton(ChromeIcons.CloseThick, stringResource(R.string.action_close)) { onClose() }
                    Column(Modifier.weight(1f), horizontalAlignment = Alignment.CenterHorizontally) {
                        Text(stringResource(R.string.stickers_title), color = Am.OnDark, fontSize = 18.sp, fontWeight = FontWeight.Bold, maxLines = 1)
                        Text(stringResource(R.string.stickers_powered), color = Am.Caption, fontSize = 11.sp, maxLines = 1)
                    }
                    Box(Modifier.size(42.dp), Alignment.Center) {
                        StickerHeaderIconButton(ChromeIcons.Key, stringResource(R.string.stickers_key_button)) {
                            dialogKeyInput = StickerRepository.savedApiKey(context)
                            keyDialogOpen = true
                        }
                        if (apiKey.isBlank()) {
                            Box(Modifier.align(Alignment.TopEnd).padding(8.dp).size(7.dp).clip(CircleShape).background(Am.Warning))
                        }
                    }
                }

                Row(
                    Modifier.fillMaxWidth().padding(horizontal = 12.dp, vertical = 8.dp).height(44.dp)
                        .clip(RoundedCornerShape(22.dp)).background(Am.Field).padding(start = 14.dp, end = 6.dp),
                    verticalAlignment = Alignment.CenterVertically,
                ) {
                    Icon(TextIcons.Search, null, Modifier.size(18.dp), tint = Am.Caption)
                    BasicTextField(
                        value = input,
                        onValueChange = { input = it },
                        modifier = Modifier.weight(1f).padding(start = 10.dp),
                        singleLine = true,
                        textStyle = TextStyle(color = Am.OnDark, fontSize = 15.sp).withUiFont(),
                        cursorBrush = SolidColor(Am.Accent),
                        keyboardOptions = KeyboardOptions(imeAction = ImeAction.Search),
                        keyboardActions = KeyboardActions(onSearch = { submitSearch() }),
                        decorationBox = { inner ->
                            Box(Modifier, Alignment.CenterStart) {
                                if (input.isEmpty()) Text(stringResource(R.string.stickers_search_hint), color = Am.Caption, fontSize = 15.sp, maxLines = 1)
                                inner()
                            }
                        },
                    )
                    if (input.isNotEmpty()) {
                        Box(
                            Modifier.size(32.dp).clip(CircleShape).clickable {
                                input = ""
                                debouncedQuery = ""
                                searchToken++
                            },
                            Alignment.Center,
                        ) {
                            Icon(ChromeIcons.CloseThick, stringResource(R.string.search_clear), Modifier.size(15.dp), tint = Am.Caption)
                        }
                    }
                }

                LazyRow(
                    Modifier.fillMaxWidth().height(46.dp),
                    contentPadding = PaddingValues(horizontal = 12.dp, vertical = 6.dp),
                    horizontalArrangement = Arrangement.spacedBy(8.dp),
                ) {
                    items(StickerChip.entries) { option ->
                        val selected = option == chip && (option.localOnly || debouncedQuery.isEmpty())
                        Box(
                            Modifier.fillMaxHeight().clip(RoundedCornerShape(17.dp))
                                .background(if (selected) Am.Accent else Am.Field)
                                .clickable {
                                    chip = option
                                    if (!option.localOnly && input.isNotEmpty()) {
                                        input = ""
                                        debouncedQuery = ""
                                    }
                                    searchToken++
                                }
                                .padding(horizontal = 14.dp),
                            Alignment.Center,
                        ) {
                            Text(
                                stringResource(option.labelRes),
                                color = if (selected) Am.OnAccent else Am.OnDark,
                                fontSize = 13.sp,
                                fontWeight = if (selected) FontWeight.Bold else FontWeight.Normal,
                                maxLines = 1,
                            )
                        }
                    }
                }

                Box(Modifier.weight(1f).fillMaxWidth()) {
                    if (chip.localOnly) {
                        Column(Modifier.fillMaxSize()) {
                            if (chip == StickerChip.Downloaded) {
                                Row(
                                    Modifier.fillMaxWidth().padding(horizontal = 12.dp, vertical = 4.dp),
                                    horizontalArrangement = Arrangement.End,
                                    verticalAlignment = Alignment.CenterVertically,
                                ) {
                                    StickerPillButton(stringResource(R.string.stickers_import), primary = false) {
                                        importLauncher.launch(arrayOf("image/png", "image/gif", "image/webp", "image/*"))
                                    }
                                }
                            }
                            if (shownLocal.isEmpty()) {
                                Box(Modifier.weight(1f).fillMaxWidth().padding(24.dp), Alignment.Center) {
                                    Text(
                                        stringResource(if (chip.favoritesOnly) R.string.stickers_empty_favorites else R.string.stickers_empty_downloaded),
                                        color = Am.Caption,
                                        fontSize = 14.sp,
                                        textAlign = TextAlign.Center,
                                    )
                                }
                            } else {
                                LazyVerticalGrid(
                                    columns = GridCells.Adaptive(92.dp),
                                    modifier = Modifier.weight(1f).fillMaxWidth(),
                                    contentPadding = PaddingValues(12.dp),
                                    horizontalArrangement = Arrangement.spacedBy(8.dp),
                                    verticalArrangement = Arrangement.spacedBy(8.dp),
                                ) {
                                    items(shownLocal, key = { it.id }) { sticker ->
                                        StickerTile(
                                            thumbKey = sticker.id,
                                            remoteUrl = sticker.previewUrl.ifBlank { null },
                                            localFile = StickerRepository.localFile(context, sticker),
                                            contentDescription = sticker.title,
                                            downloaded = true,
                                            favorite = sticker.favorite,
                                            busy = busyId == sticker.id,
                                            onClick = { selectLocal(sticker) },
                                            onLongClick = { menuTarget = StickerMenuTarget.Local(sticker) },
                                        )
                                    }
                                }
                            }
                        }
                    } else {
                        when {
                            apiKey.isBlank() || errorKind == StickerApiErrorKind.MissingKey -> {
                                ApiKeySetupCard(
                                    value = setupKeyInput,
                                    onValueChange = { setupKeyInput = it },
                                    onSave = { saveApiKey(setupKeyInput) },
                                    modifier = Modifier.align(Alignment.Center).padding(20.dp),
                                )
                            }
                            loading -> Box(Modifier.fillMaxSize(), Alignment.Center) {
                                CircularProgressIndicator(Modifier.size(28.dp), color = Am.Accent, strokeWidth = 3.dp)
                            }
                            errorKind != null -> {
                                val msgRes = when (errorKind) {
                                    StickerApiErrorKind.InvalidKey -> R.string.stickers_error_invalid_key
                                    StickerApiErrorKind.RateLimited -> R.string.stickers_error_rate_limit
                                    else -> R.string.stickers_error_offline
                                }
                                Column(Modifier.align(Alignment.Center).padding(24.dp), horizontalAlignment = Alignment.CenterHorizontally) {
                                    Text(stringResource(msgRes), color = Am.OnDark, fontSize = 14.sp, textAlign = TextAlign.Center)
                                    Spacer(Modifier.height(12.dp))
                                    Row(horizontalArrangement = Arrangement.spacedBy(10.dp)) {
                                        if (errorKind == StickerApiErrorKind.InvalidKey) {
                                            StickerPillButton(stringResource(R.string.stickers_key_button), primary = false) {
                                                dialogKeyInput = StickerRepository.savedApiKey(context)
                                                keyDialogOpen = true
                                            }
                                        }
                                        StickerPillButton(stringResource(R.string.stickers_retry), primary = true) { retryToken++ }
                                    }
                                }
                            }
                            onlineItems.isEmpty() -> Box(Modifier.fillMaxSize().padding(24.dp), Alignment.Center) {
                                Text(stringResource(R.string.stickers_empty_online), color = Am.Caption, fontSize = 14.sp, textAlign = TextAlign.Center)
                            }
                            else -> LazyVerticalGrid(
                                columns = GridCells.Adaptive(92.dp),
                                state = gridState,
                                modifier = Modifier.fillMaxSize(),
                                contentPadding = PaddingValues(12.dp),
                                horizontalArrangement = Arrangement.spacedBy(8.dp),
                                verticalArrangement = Arrangement.spacedBy(8.dp),
                            ) {
                                items(onlineItems, key = { it.id }) { sticker ->
                                    val cached = downloadedMap[sticker.id]
                                    StickerTile(
                                        thumbKey = sticker.id,
                                        remoteUrl = sticker.previewUrl,
                                        localFile = cached?.let { StickerRepository.localFile(context, it) },
                                        contentDescription = sticker.title,
                                        downloaded = cached != null,
                                        favorite = sticker.id in favoriteIds,
                                        busy = busyId == sticker.id,
                                        onClick = { selectOnline(sticker) },
                                        onLongClick = { menuTarget = StickerMenuTarget.Online(sticker) },
                                    )
                                }
                                if (loadingMore) {
                                    item(key = "stickers-loading-more", span = { GridItemSpan(maxLineSpan) }) {
                                        Box(Modifier.fillMaxWidth().height(44.dp), Alignment.Center) {
                                            CircularProgressIndicator(Modifier.size(20.dp), color = Am.Accent, strokeWidth = 2.dp)
                                        }
                                    }
                                }
                                if (moreFailed) {
                                    item(key = "stickers-more-failed", span = { GridItemSpan(maxLineSpan) }) {
                                        Row(
                                            Modifier.fillMaxWidth().padding(vertical = 8.dp),
                                            horizontalArrangement = Arrangement.Center,
                                            verticalAlignment = Alignment.CenterVertically,
                                        ) {
                                            Text(stringResource(R.string.stickers_error_offline), Modifier.weight(1f).padding(end = 10.dp), color = Am.Caption, fontSize = 12.sp, maxLines = 2)
                                            StickerPillButton(stringResource(R.string.stickers_retry), primary = false) {
                                                moreFailed = false
                                                moreToken++
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    if (keyDialogOpen) {
        Dialog(onDismissRequest = { keyDialogOpen = false }) {
            Column(
                Modifier.widthIn(max = 360.dp).fillMaxWidth().clip(RoundedCornerShape(16.dp)).background(Am.Panel)
                    .border(1.dp, Am.Line, RoundedCornerShape(16.dp)).padding(16.dp),
            ) {
                Text(stringResource(R.string.stickers_key_setup_title), color = Am.OnDark, fontSize = 16.sp, fontWeight = FontWeight.Bold)
                Spacer(Modifier.height(4.dp))
                Text(stringResource(R.string.stickers_key_setup_hint), color = Am.Caption, fontSize = 12.sp)
                Spacer(Modifier.height(12.dp))
                KeyInputField(dialogKeyInput, { dialogKeyInput = it })
                Spacer(Modifier.height(14.dp))
                Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.End) {
                    if (StickerRepository.savedApiKey(context).isNotEmpty()) {
                        StickerPillButton(stringResource(R.string.stickers_key_clear), primary = false) {
                            saveApiKey("")
                        }
                        Spacer(Modifier.width(8.dp))
                    }
                    StickerPillButton(stringResource(R.string.action_close), primary = false) { keyDialogOpen = false }
                    Spacer(Modifier.width(8.dp))
                    StickerPillButton(stringResource(R.string.stickers_key_save), primary = true) { saveApiKey(dialogKeyInput) }
                }
            }
        }
    }

    val currentTarget = menuTarget
    if (currentTarget != null) {
        val targetId = when (currentTarget) {
            is StickerMenuTarget.Online -> currentTarget.sticker.id
            is StickerMenuTarget.Local -> currentTarget.sticker.id
        }
        val isDownloaded = targetId in downloadedMap
        val isFav = targetId in favoriteIds
        Dialog(onDismissRequest = { menuTarget = null }) {
            Column(
                Modifier.widthIn(max = 280.dp).fillMaxWidth().clip(RoundedCornerShape(14.dp)).background(Am.Panel)
                    .border(1.dp, Am.Line, RoundedCornerShape(14.dp)).padding(vertical = 6.dp),
            ) {
                MenuRowButton(stringResource(R.string.stickers_insert)) {
                    menuTarget = null
                    when (currentTarget) {
                        is StickerMenuTarget.Online -> selectOnline(currentTarget.sticker)
                        is StickerMenuTarget.Local -> selectLocal(currentTarget.sticker)
                    }
                }
                MenuRowButton(stringResource(if (isFav) R.string.stickers_favorite_remove else R.string.stickers_favorite_add)) {
                    menuTarget = null
                    scope.launch {
                        try {
                            localItems = when (currentTarget) {
                                is StickerMenuTarget.Online -> StickerRepository.toggleFavoriteOnline(context, currentTarget.sticker)
                                is StickerMenuTarget.Local -> StickerRepository.toggleFavorite(context, currentTarget.sticker.id)
                            }
                        } catch (e: CancellationException) {
                            throw e
                        } catch (_: Exception) {
                            Toast.makeText(context, context.getString(R.string.stickers_download_failed), Toast.LENGTH_SHORT).show()
                        }
                    }
                }
                if (isDownloaded) {
                    MenuRowButton(stringResource(R.string.stickers_delete_local), color = Am.Warning) {
                        menuTarget = null
                        scope.launch {
                            localItems = StickerRepository.deleteLocal(context, targetId)
                        }
                    }
                }
            }
        }
    }
}

@Composable
private fun StickerTile(
    thumbKey: String,
    remoteUrl: String?,
    localFile: File?,
    contentDescription: String,
    downloaded: Boolean,
    favorite: Boolean,
    busy: Boolean,
    onClick: () -> Unit,
    onLongClick: () -> Unit,
) {
    val context = LocalContext.current
    var bitmap by remember(thumbKey, remoteUrl, localFile) { mutableStateOf(StickerRepository.cachedThumbnail(thumbKey)) }
    LaunchedEffect(thumbKey, remoteUrl, localFile) {
        if (bitmap == null) {
            bitmap = StickerRepository.loadThumbnail(context, thumbKey, remoteUrl, localFile)
        }
    }
    Box(
        Modifier.fillMaxWidth().aspectRatio(1f).clip(RoundedCornerShape(10.dp))
            .border(1.dp, Am.Line, RoundedCornerShape(10.dp))
            .stickerCheckerboard()
            .combinedClickable(onClick = onClick, onLongClick = onLongClick),
        contentAlignment = Alignment.Center,
    ) {
        val shown: ImageBitmap? = bitmap
        if (shown != null) {
            Image(shown, contentDescription, Modifier.fillMaxSize().padding(6.dp), contentScale = ContentScale.Fit)
        }
        if (favorite) {
            Icon(ChromeIcons.HeartFilled, null, Modifier.align(Alignment.TopStart).padding(6.dp).size(13.dp), tint = Am.Accent)
        }
        if (downloaded) {
            Box(Modifier.align(Alignment.TopEnd).padding(6.dp).size(7.dp).clip(CircleShape).background(Am.Accent))
        }
        if (busy) {
            Box(Modifier.matchParentSize().background(Color.Black.copy(alpha = 0.45f)), Alignment.Center) {
                CircularProgressIndicator(Modifier.size(22.dp), color = Am.Accent, strokeWidth = 2.dp)
            }
        }
    }
}

@Composable
private fun ApiKeySetupCard(
    value: String,
    onValueChange: (String) -> Unit,
    onSave: () -> Unit,
    modifier: Modifier = Modifier,
) {
    Column(
        modifier.widthIn(max = 360.dp).fillMaxWidth().clip(RoundedCornerShape(16.dp)).background(Am.Panel)
            .border(1.dp, Am.Line, RoundedCornerShape(16.dp)).padding(18.dp),
        horizontalAlignment = Alignment.CenterHorizontally,
    ) {
        Icon(ChromeIcons.Key, null, Modifier.size(28.dp), tint = Am.Accent)
        Spacer(Modifier.height(10.dp))
        Text(stringResource(R.string.stickers_key_setup_title), color = Am.OnDark, fontSize = 16.sp, fontWeight = FontWeight.Bold, textAlign = TextAlign.Center)
        Spacer(Modifier.height(4.dp))
        Text(stringResource(R.string.stickers_key_setup_hint), color = Am.Caption, fontSize = 12.sp, textAlign = TextAlign.Center)
        Spacer(Modifier.height(14.dp))
        KeyInputField(value, onValueChange)
        Spacer(Modifier.height(12.dp))
        StickerPillButton(stringResource(R.string.stickers_key_save), primary = true, onClick = onSave)
    }
}

@Composable
private fun KeyInputField(value: String, onValueChange: (String) -> Unit) {
    Box(
        Modifier.fillMaxWidth().height(42.dp).clip(RoundedCornerShape(10.dp)).background(Am.Field)
            .border(1.dp, Am.Line, RoundedCornerShape(10.dp)).padding(horizontal = 12.dp),
        Alignment.CenterStart,
    ) {
        BasicTextField(
            value = value,
            onValueChange = onValueChange,
            modifier = Modifier.fillMaxWidth(),
            singleLine = true,
            textStyle = TextStyle(color = Am.OnDark, fontSize = 14.sp).withUiFont(),
            cursorBrush = SolidColor(Am.Accent),
            decorationBox = { inner ->
                Box(Modifier, Alignment.CenterStart) {
                    if (value.isEmpty()) Text(stringResource(R.string.stickers_key_placeholder), color = Am.Caption, fontSize = 14.sp, maxLines = 1)
                    inner()
                }
            },
        )
    }
}

@Composable
private fun StickerHeaderIconButton(icon: ImageVector, description: String, onClick: () -> Unit) {
    Box(Modifier.size(42.dp).clip(CircleShape).clickable(onClick = onClick), Alignment.Center) {
        Icon(icon, description, Modifier.size(20.dp), tint = Am.OnDark)
    }
}

@Composable
private fun StickerPillButton(label: String, primary: Boolean, onClick: () -> Unit) {
    Box(
        Modifier.height(36.dp).clip(RoundedCornerShape(18.dp))
            .background(if (primary) Am.Accent else Am.Field)
            .border(if (primary) 0.dp else 1.dp, if (primary) Color.Transparent else Am.Line, RoundedCornerShape(18.dp))
            .clickable(onClick = onClick).padding(horizontal = 16.dp),
        Alignment.Center,
    ) {
        Text(label, color = if (primary) Am.OnAccent else Am.OnDark, fontSize = 13.sp, fontWeight = FontWeight.Bold, maxLines = 1)
    }
}

@Composable
private fun MenuRowButton(label: String, color: Color = Am.OnDark, onClick: () -> Unit) {
    Box(
        Modifier.fillMaxWidth().height(44.dp).clickable(onClick = onClick).padding(horizontal = 16.dp),
        Alignment.CenterStart,
    ) {
        Text(label, color = color, fontSize = 14.sp, maxLines = 1, overflow = TextOverflow.Ellipsis)
    }
}

private fun Modifier.stickerCheckerboard(): Modifier = drawBehind {
    val cell = 8.dp.toPx().coerceAtLeast(4f)
    val c0 = Color(0xFF1E1E22)
    val c1 = Color(0xFF27272C)
    drawRect(c0)
    val cols = ceil(size.width / cell).toInt()
    val rows = ceil(size.height / cell).toInt()
    for (r in 0 until rows) {
        for (c in 0 until cols) {
            if ((r + c) and 1 == 1) {
                drawRect(c1, Offset(c * cell, r * cell), Size(cell, cell))
            }
        }
    }
}
