package app.absentmotion.lyrics

import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import org.json.JSONArray
import java.io.IOException
import java.net.HttpURLConnection
import java.net.URL
import java.net.URLEncoder

internal object LrclibClient {
    private const val ENDPOINT = "https://lrclib.net/api/search"
    private const val TIMEOUT_MS = 10_000

    suspend fun search(songName: String, artistName: String): Result<List<LyricSearchResult>> = withContext(Dispatchers.IO) {
        runCatching {
            val cleanSong = songName.trim()
            val cleanArtist = artistName.trim()
            require(cleanSong.isNotEmpty()) { "Song name is empty" }

            val primaryParams = buildList {
                add("track_name=${encode(cleanSong)}")
                if (cleanArtist.isNotEmpty()) add("artist_name=${encode(cleanArtist)}")
            }.joinToString("&")
            val primary = fetch("$ENDPOINT?$primaryParams")
            if (primary.isNotEmpty()) return@runCatching primary

            val combined = if (cleanArtist.isNotEmpty()) "$cleanSong $cleanArtist" else cleanSong
            fetch("$ENDPOINT?q=${encode(combined)}")
        }
    }

    private fun encode(value: String): String = URLEncoder.encode(value, "UTF-8")

    private fun fetch(urlString: String): List<LyricSearchResult> {
        val conn = (URL(urlString).openConnection() as HttpURLConnection).apply {
            requestMethod = "GET"
            connectTimeout = TIMEOUT_MS
            readTimeout = TIMEOUT_MS
            setRequestProperty("User-Agent", "AbsentMotion/1.0 (https://absentmotion.app)")
            setRequestProperty("Accept", "application/json")
        }
        try {
            val code = conn.responseCode
            val stream = if (code in 200..299) conn.inputStream else conn.errorStream
            val body = stream?.bufferedReader(Charsets.UTF_8)?.use { it.readText() }.orEmpty()
            if (code !in 200..299) throw IOException("LRCLIB HTTP $code")
            if (body.isBlank()) return emptyList()
            val arr = JSONArray(body)
            return buildList(arr.length()) {
                for (i in 0 until arr.length()) {
                    val obj = arr.optJSONObject(i) ?: continue
                    val track = obj.optString("trackName").trim()
                    if (track.isEmpty()) continue
                    val synced = obj.optString("syncedLyrics").takeIf { it.isNotBlank() && it != "null" }
                    val plain = obj.optString("plainLyrics").takeIf { it.isNotBlank() && it != "null" }
                    if (synced == null && plain == null) continue
                    add(
                        LyricSearchResult(
                            id = obj.optLong("id", i.toLong()),
                            trackName = track,
                            artistName = obj.optString("artistName").trim(),
                            albumName = obj.optString("albumName").trim(),
                            durationSec = obj.optDouble("duration", 0.0).takeIf { !it.isNaN() } ?: 0.0,
                            syncedLyrics = synced,
                            plainLyrics = plain,
                        ),
                    )
                }
            }.sortedByDescending { it.isSynced }
        } finally {
            conn.disconnect()
        }
    }
}
