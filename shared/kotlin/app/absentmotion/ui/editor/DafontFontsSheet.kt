package app.absentmotion.ui.editor

import android.content.Context
import android.graphics.BitmapFactory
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
import androidx.compose.foundation.layout.WindowInsets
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
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.LazyRow
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.lazy.rememberLazyListState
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
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.derivedStateOf
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.produceState
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.ImageBitmap
import androidx.compose.ui.graphics.SolidColor
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.platform.LocalContext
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
import app.absentmotion.fonts.DaFontCategory
import app.absentmotion.fonts.DaFontClient
import app.absentmotion.fonts.DaFontEntry
import app.absentmotion.fonts.FontLibrary
import app.absentmotion.platform.asImageBitmap
import app.absentmotion.ui.home.HomeIcons
import app.absentmotion.ui.theme.Am
import app.absentmotion.ui.theme.withUiFont
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import org.json.JSONObject

private enum class DownloadStatus { Downloading, Failed }

private data class InstalledFonts(val names: Set<String>, val byLabel: Map<String, String>)

private object DaFontPreviewCache {
    private val entries = object : LinkedHashMap<String, ImageBitmap>(64, 0.75f, true) {
        override fun removeEldestEntry(eldest: MutableMap.MutableEntry<String, ImageBitmap>): Boolean = size > 60
    }

    fun get(key: String): ImageBitmap? = synchronized(entries) { entries[key] }

    fun put(key: String, value: ImageBitmap) {
        synchronized(entries) { entries[key] = value }
    }
}

private fun installedKey(value: String): String = value.lowercase().filter { it.isLetterOrDigit() }

private fun readDaFontImports(context: Context): Map<String, String> = runCatching {
    val prefs = context.getSharedPreferences("fonts", Context.MODE_PRIVATE)
    val json = JSONObject(prefs.getString("dafontImports", "{}") ?: "{}")
    json.keys().asSequence().associateWith { json.optString(it) }.filterValues { it.isNotBlank() }
}.getOrDefault(emptyMap())

private fun storeDaFontImport(context: Context, current: Map<String, String>, url: String, font: String): Map<String, String> {
    val next = current + (url to font)
    val json = JSONObject()
    next.forEach { (key, value) -> json.put(key, value) }
    context.getSharedPreferences("fonts", Context.MODE_PRIVATE).edit().putString("dafontImports", json.toString()).apply()
    return next
}

@Composable
internal fun DafontFontsSheet(library: FontLibrary, onSelect: (String) -> Unit, onClose: () -> Unit) {
    val context = LocalContext.current
    val scope = rememberCoroutineScope()
    val focus = LocalFocusManager.current
    val keyboard = LocalSoftwareKeyboardController.current
    val listState = rememberLazyListState()
    val libraryRevision by library.revision.collectAsState()
    val installed by produceState(InstalledFonts(emptySet(), emptyMap()), libraryRevision) {
        value = withContext(Dispatchers.IO) {
            val fonts = library.importedFonts()
            InstalledFonts(fonts.map { it.xml }.toSet(), fonts.associate { installedKey(it.label) to it.xml })
        }
    }
    var savedImports by remember { mutableStateOf(readDaFontImports(context)) }
    var category by remember { mutableStateOf(DaFontCategory.Top) }
    var input by remember { mutableStateOf("") }
    var query by remember { mutableStateOf("") }
    var searchToken by remember { mutableIntStateOf(0) }
    var retryToken by remember { mutableIntStateOf(0) }
    var entries by remember { mutableStateOf(emptyList<DaFontEntry>()) }
    var nextPage by remember { mutableStateOf<Int?>(null) }
    var loading by remember { mutableStateOf(true) }
    var failed by remember { mutableStateOf(false) }
    var loadingMore by remember { mutableStateOf(false) }
    var moreFailed by remember { mutableStateOf(false) }
    var moreToken by remember { mutableIntStateOf(0) }
    var statuses by remember { mutableStateOf(emptyMap<String, DownloadStatus>()) }

    val submitSearch = {
        focus.clearFocus()
        keyboard?.hide()
        val text = input.trim()
        input = text
        query = text
        searchToken++
    }

    fun install(entry: DaFontEntry) {
        val key = entry.downloadUrl
        if (statuses[key] == DownloadStatus.Downloading) return
        statuses = statuses + (key to DownloadStatus.Downloading)
        scope.launch {
            val downloaded = try {
                DaFontClient.download(entry)
            } catch (e: CancellationException) {
                statuses = statuses - key
                throw e
            } catch (_: Exception) {
                null
            } catch (_: OutOfMemoryError) {
                null
            } catch (_: LinkageError) {
                null
            }
            if (downloaded == null) {
                statuses = statuses + (key to DownloadStatus.Failed)
                return@launch
            }
            val result = try {
                withContext(Dispatchers.IO) { library.importFontFiles(downloaded) }
            } catch (e: CancellationException) {
                statuses = statuses - key
                throw e
            } catch (_: Exception) {
                null
            } catch (_: OutOfMemoryError) {
                null
            }
            if (result != null && result.fonts.isNotEmpty()) {
                savedImports = storeDaFontImport(context, savedImports, key, result.fonts.first().xml)
                statuses = statuses - key
            } else {
                statuses = statuses + (key to DownloadStatus.Failed)
            }
        }
    }

    LaunchedEffect(category, query, searchToken, retryToken) {
        loading = true
        failed = false
        moreFailed = false
        loadingMore = false
        entries = emptyList()
        nextPage = null
        try {
            val result = DaFontClient.load(category, query, 1)
            entries = result.entries
            nextPage = result.nextPage
        } catch (e: CancellationException) {
            throw e
        } catch (_: Exception) {
            failed = true
        }
        loading = false
    }

    val nearEnd by remember {
        derivedStateOf {
            val last = listState.layoutInfo.visibleItemsInfo.lastOrNull()?.index ?: -1
            entries.isNotEmpty() && last >= entries.size - 4
        }
    }

    LaunchedEffect(nearEnd, nextPage, loading, failed, moreFailed, moreToken, category, query) {
        if (!nearEnd || loading || failed || moreFailed || loadingMore) return@LaunchedEffect
        val target = nextPage ?: return@LaunchedEffect
        loadingMore = true
        val result = try {
            DaFontClient.load(category, query, target)
        } catch (e: CancellationException) {
            loadingMore = false
            throw e
        } catch (_: Exception) {
            null
        }
        if (result == null) {
            moreFailed = true
        } else {
            entries = (entries + result.entries).distinctBy { it.downloadUrl }
            nextPage = if (result.entries.isEmpty()) null else result.nextPage
        }
        loadingMore = false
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
                    FontIconButton(ChromeIcons.CloseThick, stringResource(R.string.action_close)) { onClose() }
                    Column(Modifier.weight(1f), horizontalAlignment = Alignment.CenterHorizontally) {
                        Text(stringResource(R.string.dafont_title), color = Am.OnDark, fontSize = 18.sp, fontWeight = FontWeight.Bold, maxLines = 1)
                        Text(stringResource(R.string.dafont_powered), color = Am.Caption, fontSize = 11.sp, maxLines = 1)
                    }
                    Spacer(Modifier.size(42.dp))
                }
                Row(
                    Modifier.fillMaxWidth().padding(horizontal = 12.dp, vertical = 8.dp).height(46.dp)
                        .clip(RoundedCornerShape(23.dp)).background(Am.Field).padding(start = 14.dp, end = 4.dp),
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
                                if (input.isEmpty()) Text(stringResource(R.string.dafont_search_hint), color = Am.Caption, fontSize = 15.sp, maxLines = 1)
                                inner()
                            }
                        },
                    )
                    if (input.isNotEmpty()) {
                        Box(
                            Modifier.size(32.dp).clip(CircleShape).clickable {
                                input = ""
                                if (query.isNotEmpty()) {
                                    query = ""
                                    searchToken++
                                }
                            },
                            Alignment.Center,
                        ) {
                            Icon(ChromeIcons.CloseThick, stringResource(R.string.search_clear), Modifier.size(15.dp), tint = Am.Caption)
                        }
                    }
                    Box(
                        Modifier.size(34.dp).clip(CircleShape).background(Am.Accent).clickable { submitSearch() },
                        Alignment.Center,
                    ) {
                        Icon(HomeIcons.ArrowRight, stringResource(R.string.font_search), Modifier.size(18.dp), tint = Am.OnAccent)
                    }
                }
                LazyRow(
                    Modifier.fillMaxWidth().height(48.dp),
                    contentPadding = PaddingValues(horizontal = 12.dp, vertical = 7.dp),
                    horizontalArrangement = Arrangement.spacedBy(8.dp),
                ) {
                    items(DaFontCategory.entries) { option ->
                        val selected = option == category && query.isEmpty()
                        Box(
                            Modifier.fillMaxHeight().clip(RoundedCornerShape(17.dp)).background(if (selected) Am.Accent else Am.Field).clickable {
                                category = option
                                query = ""
                                input = ""
                                searchToken++
                            }.padding(horizontal = 14.dp),
                            Alignment.Center,
                        ) {
                            Text(
                                stringResource(option.label),
                                color = if (selected) Am.OnAccent else Am.OnDark,
                                fontSize = 13.sp,
                                fontWeight = if (selected) FontWeight.Bold else FontWeight.Normal,
                                maxLines = 1,
                            )
                        }
                    }
                }
                Box(Modifier.weight(1f).fillMaxWidth()) {
                    when {
                        loading -> Column(Modifier.align(Alignment.Center), horizontalAlignment = Alignment.CenterHorizontally) {
                            CircularProgressIndicator(Modifier.size(28.dp), color = Am.Accent, strokeWidth = 3.dp)
                            Spacer(Modifier.height(12.dp))
                            Text(stringResource(R.string.dafont_loading), color = Am.Caption, fontSize = 14.sp)
                        }
                        failed -> Column(Modifier.align(Alignment.Center).padding(24.dp), horizontalAlignment = Alignment.CenterHorizontally) {
                            Text(stringResource(R.string.dafont_error), color = Am.OnDark, fontSize = 15.sp, textAlign = TextAlign.Center)
                            Spacer(Modifier.height(12.dp))
                            Action(stringResource(R.string.dafont_retry), Modifier.widthIn(min = 120.dp), primary = true) { retryToken++ }
                        }
                        entries.isEmpty() -> Text(stringResource(R.string.dafont_empty), Modifier.align(Alignment.Center), color = Am.Caption, fontSize = 15.sp)
                        else -> LazyColumn(
                            state = listState,
                            modifier = Modifier.fillMaxSize(),
                            contentPadding = PaddingValues(start = 12.dp, end = 12.dp, top = 4.dp, bottom = 24.dp),
                            verticalArrangement = Arrangement.spacedBy(10.dp),
                        ) {
                            items(entries, key = { it.downloadUrl }) { entry ->
                                val installedName = savedImports[entry.downloadUrl]?.takeIf { it in installed.names }
                                    ?: installed.byLabel[installedKey(entry.name)]
                                val status = statuses[entry.downloadUrl]
                                val downloading = status == DownloadStatus.Downloading
                                val failedDownload = status == DownloadStatus.Failed && installedName == null
                                val licenseFallback = stringResource(R.string.dafont_license_unknown)
                                val installedLabel = stringResource(R.string.dafont_installed)
                                val downloadLabel = stringResource(R.string.dafont_download)
                                val failedLabel = stringResource(R.string.dafont_download_failed)
                                Column(
                                    Modifier.fillMaxWidth().clip(RoundedCornerShape(14.dp)).background(Am.Panel)
                                        .border(1.dp, if (installedName != null) Am.Accent.copy(alpha = 0.65f) else Am.Line, RoundedCornerShape(14.dp))
                                        .clickable(enabled = installedName != null) {
                                            if (installedName != null) {
                                                onSelect(installedName)
                                                onClose()
                                            }
                                        }.padding(10.dp),
                                ) {
                                    Box(
                                        Modifier.fillMaxWidth().height(78.dp).clip(RoundedCornerShape(10.dp)).background(Color.White).padding(horizontal = 12.dp, vertical = 8.dp),
                                        Alignment.Center,
                                    ) {
                                        DaFontPreview(entry.previewUrl, Modifier.fillMaxSize())
                                    }
                                    Spacer(Modifier.height(10.dp))
                                    Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
                                        Column(Modifier.weight(1f)) {
                                            Text(entry.name, color = Am.OnDark, fontSize = 16.sp, fontWeight = FontWeight.Bold, maxLines = 1, overflow = TextOverflow.Ellipsis)
                                            Spacer(Modifier.height(2.dp))
                                            Text(entry.license.ifBlank { licenseFallback }, color = Am.Caption, fontSize = 12.sp, maxLines = 2, overflow = TextOverflow.Ellipsis)
                                            if (installedName != null) {
                                                Spacer(Modifier.height(2.dp))
                                                Text(installedLabel, color = Am.Accent, fontSize = 11.sp, fontWeight = FontWeight.Bold, maxLines = 1)
                                            } else if (failedDownload) {
                                                Spacer(Modifier.height(2.dp))
                                                Text(failedLabel, color = Am.Warning, fontSize = 11.sp, maxLines = 2, overflow = TextOverflow.Ellipsis)
                                            }
                                        }
                                        Spacer(Modifier.width(10.dp))
                                        Box(
                                            Modifier.size(42.dp).clip(CircleShape).background(Am.Accent).clickable(enabled = !downloading) {
                                                if (installedName != null) {
                                                    onSelect(installedName)
                                                    onClose()
                                                } else {
                                                    install(entry)
                                                }
                                            },
                                            Alignment.Center,
                                        ) {
                                            when {
                                                downloading -> CircularProgressIndicator(Modifier.size(20.dp), color = Am.OnAccent, strokeWidth = 2.dp)
                                                installedName != null -> Icon(TextIcons.Tick, installedLabel, Modifier.size(20.dp), tint = Am.OnAccent)
                                                else -> Icon(HomeIcons.Download, downloadLabel, Modifier.size(20.dp), tint = Am.OnAccent)
                                            }
                                        }
                                    }
                                }
                            }
                            if (loadingMore) item(key = "dafont-loading-more") {
                                Row(
                                    Modifier.fillMaxWidth().height(44.dp),
                                    horizontalArrangement = Arrangement.Center,
                                    verticalAlignment = Alignment.CenterVertically,
                                ) {
                                    CircularProgressIndicator(Modifier.size(18.dp), color = Am.Accent, strokeWidth = 2.dp)
                                }
                            }
                            if (moreFailed) item(key = "dafont-more-failed") {
                                Row(
                                    Modifier.fillMaxWidth().padding(vertical = 8.dp),
                                    horizontalArrangement = Arrangement.Center,
                                    verticalAlignment = Alignment.CenterVertically,
                                ) {
                                    Text(stringResource(R.string.dafont_error), Modifier.weight(1f).padding(end = 10.dp), color = Am.Caption, fontSize = 12.sp, maxLines = 2, overflow = TextOverflow.Ellipsis)
                                    Action(stringResource(R.string.dafont_retry), Modifier.widthIn(min = 92.dp)) {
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

@Composable
private fun DaFontPreview(url: String?, modifier: Modifier = Modifier) {
    val initial = remember(url) { url?.let { DaFontPreviewCache.get(it) } }
    var bitmap by remember(url) { mutableStateOf(initial) }
    var loading by remember(url) { mutableStateOf(url != null && initial == null) }
    var failed by remember(url) { mutableStateOf(url == null) }
    LaunchedEffect(url) {
        if (url == null) {
            loading = false
            failed = true
            return@LaunchedEffect
        }
        val existing = DaFontPreviewCache.get(url)
        if (existing != null) {
            bitmap = existing
            loading = false
            return@LaunchedEffect
        }
        loading = true
        failed = false
        val decoded = try {
            withContext(Dispatchers.IO) {
                val bytes = DaFontClient.preview(url)
                BitmapFactory.decodeByteArray(bytes, 0, bytes.size)?.asImageBitmap()
            }
        } catch (e: CancellationException) {
            throw e
        } catch (_: Exception) {
            null
        } catch (_: OutOfMemoryError) {
            null
        }
        if (decoded != null) {
            DaFontPreviewCache.put(url, decoded)
            bitmap = decoded
        } else {
            failed = true
        }
        loading = false
    }
    Box(modifier, Alignment.Center) {
        val shown = bitmap
        when {
            shown != null -> Image(shown, null, Modifier.fillMaxSize(), contentScale = ContentScale.Fit)
            loading -> CircularProgressIndicator(Modifier.size(20.dp), color = Am.Accent, strokeWidth = 2.dp)
            failed -> Text(stringResource(R.string.dafont_no_preview), color = Am.Caption, fontSize = 12.sp)
        }
    }
}
