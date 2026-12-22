package app.absentmotion.editor

import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.setValue
import app.absentmotion.R
import app.absentmotion.engine.EngineThread
import app.absentmotion.globalState
import app.absentmotion.library.ClipBuildResult
import app.absentmotion.library.ClipLibrary
import app.absentmotion.library.SavedClipCategory
import app.absentmotion.library.SavedClipItem
import app.absentmotion.library.openableUri
import app.absentmotion.media.imageDeclaration
import app.absentmotion.media.mediaDeclaration
import app.absentmotion.media.mediaThumbnail
import app.absentmotion.media.videoDeclaration
import app.absentmotion.model.Layer
import app.absentmotion.model.Scene
import app.absentmotion.model.layerIdSet
import app.absentmotion.model.mediaUris
import app.absentmotion.platform.Bitmap
import app.absentmotion.platform.Context
import app.absentmotion.platform.Uri
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import java.io.ByteArrayOutputStream
import java.io.File
import java.util.Locale

object ClipLibraryState {
    var revision by globalState { mutableIntStateOf(0) }
}

fun parseClipTags(raw: String): List<String> =
    raw.split(',').map { it.trim() }.filter { it.isNotEmpty() }.distinctBy { it.lowercase(Locale.ROOT) }

fun formatClipDuration(durationUs: Long): String {
    val totalTenths = (durationUs.coerceAtLeast(0L) + 50_000L) / 100_000L
    val tenths = totalTenths % 10L
    val totalSeconds = totalTenths / 10L
    val seconds = totalSeconds % 60L
    val minutes = totalSeconds / 60L
    return if (minutes > 0L) {
        String.format(Locale.US, "%d:%02d.%d", minutes, seconds, tenths)
    } else {
        String.format(Locale.US, "0:%02d.%d", seconds, tenths)
    }
}

suspend fun saveLayerToClipLibrary(
    context: Context,
    engine: EngineThread?,
    hostScene: Scene,
    layer: Layer,
    library: ClipLibrary,
    name: String,
    category: SavedClipCategory,
    tags: List<String>,
): SavedClipItem {
    val thumbBytes = withContext(Dispatchers.IO) {
        renderLayerThumbnailBytes(context, engine, hostScene, layer)
            ?: fallbackMediaThumbnailBytes(context, layer)
    }
    val item = withContext(Dispatchers.IO) {
        library.saveFromLayer(
            layer = layer,
            hostScene = hostScene,
            name = name,
            category = category,
            tags = tags,
            thumbBytes = thumbBytes,
        )
    }
    ClipLibraryState.revision++
    return item
}

suspend fun importUriToClipLibrary(
    context: Context,
    library: ClipLibrary,
    uri: Uri,
    name: String,
    category: SavedClipCategory,
    tags: List<String>,
): SavedClipItem? {
    val decl = withContext(Dispatchers.IO) {
        mediaDeclaration(context, uri) ?: videoDeclaration(context, uri) ?: imageDeclaration(context, uri)
    } ?: return null
    val isVideo = decl.type.startsWith("video/") || decl.duration > 0L
    val thumbBytes = withContext(Dispatchers.IO) {
        mediaThumbnail(context, uri, isVideo)?.let(::bitmapToThumbPng)
    }
    val fallbackTitle = decl.title.ifBlank { decl.filename.substringBeforeLast('.') }.ifBlank { "Clip" }
    val item = withContext(Dispatchers.IO) {
        library.importMediaClip(
            sourcePath = uri.toString(),
            name = name.ifBlank { fallbackTitle },
            category = category,
            tags = tags,
            durationUs = decl.duration.coerceAtLeast(0L),
            width = decl.width,
            height = decl.height,
            fps = decl.fps ?: 30f,
            isVideo = isVideo,
            orientation = decl.orientation,
            mimeType = decl.type.ifBlank { null },
            thumbBytes = thumbBytes,
        )
    }
    ClipLibraryState.revision++
    return item
}

suspend fun EditorState.insertSavedClip(
    context: Context,
    library: ClipLibrary,
    item: SavedClipItem,
): String? {
    if (addingMedia) return null
    addingMedia = true
    try {
        val insertAtUs = scene.frameStart(frame).coerceAtLeast(0).toLong() * 1000L
        val existingIds = scene.node.layerIdSet()
        val built = withContext(Dispatchers.IO) {
            library.buildInsertableLayer(item, insertAtUs, existingIds, scene)
        }
        return when (built) {
            is ClipBuildResult.MissingMedia -> context.getString(R.string.clip_library_missing_media, built.fileName)
            is ClipBuildResult.InvalidClip -> context.getString(R.string.clip_library_corrupt_clip)
            is ClipBuildResult.Ready -> {
                withContext(Dispatchers.IO) { runCatching { library.markUsed(item.id) } }
                ClipLibraryState.revision++
                val clip = built.clip
                edit { it.add(clip.layer, clip.media) }
                selectedId = clip.layer.id
                panel = EditorPanel.Tools
                clipLibraryOpen = false
                addOpen = false
                null
            }
        }
    } finally {
        addingMedia = false
    }
}

private suspend fun renderLayerThumbnailBytes(
    context: Context,
    engine: EngineThread?,
    hostScene: Scene,
    layer: Layer,
): ByteArray? {
    if (engine == null) return null
    val cleanLayer = layer.copy(node = layer.node.with("parent", null)).movedTo(0)
    val duration = (cleanLayer.endTime - cleanLayer.startTime).coerceAtLeast(1)
    val sampleMs = (duration / 4).coerceIn(0, maxOf(duration - 1, 0))
    val base = Scene.create(cleanLayer.label, hostScene.width, hostScene.height, hostScene.fps, 0)
    val previewScene = cleanLayer.node.mediaUris()
        .mapNotNull { hostScene.media(it) ?: layer.nested?.media(it) }
        .fold(base) { acc, media -> acc.withMedia(media) }
        .add(cleanLayer)
    val longSide = maxOf(hostScene.width, hostScene.height, 1)
    val w = (320 * hostScene.width / longSide).coerceAtLeast(1)
    val h = (320 * hostScene.height / longSide).coerceAtLeast(1)
    val temp = File.createTempFile("clipthumb-", ".png", context.cacheDir)
    return try {
        if (engine.stillPng(previewScene, sampleMs, w, h, temp) && temp.isFile && temp.length() > 0L) {
            temp.readBytes()
        } else {
            null
        }
    } catch (e: kotlinx.coroutines.CancellationException) {
        throw e
    } catch (_: Exception) {
        null
    } finally {
        temp.delete()
    }
}

private suspend fun fallbackMediaThumbnailBytes(context: Context, layer: Layer): ByteArray? {
    val fill = layer.mediaFill ?: return null
    val uri = runCatching { Uri.parse(openableUri(fill.uri)) }.getOrNull() ?: return null
    return runCatching { mediaThumbnail(context, uri, fill.video)?.let(::bitmapToThumbPng) }.getOrNull()
}

private fun bitmapToThumbPng(bitmap: Bitmap): ByteArray? {
    val longSide = maxOf(bitmap.width, bitmap.height, 1)
    val scaled = if (longSide > 320) {
        val w = (bitmap.width * 320 / longSide).coerceAtLeast(1)
        val h = (bitmap.height * 320 / longSide).coerceAtLeast(1)
        Bitmap.createScaledBitmap(bitmap, w, h, true)
    } else {
        bitmap
    }
    return try {
        ByteArrayOutputStream().use { out ->
            if (scaled.compress(android.graphics.Bitmap.CompressFormat.PNG, 90, out)) out.toByteArray() else null
        }
    } finally {
        if (scaled !== bitmap) scaled.recycle()
    }
}
