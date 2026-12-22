package app.absentmotion.library

import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.setValue
import app.absentmotion.model.CURVE_FASTEST
import app.absentmotion.model.CURVE_MOST_POINTS
import app.absentmotion.model.CURVE_SLOWEST
import app.absentmotion.model.CurvePoint
import app.absentmotion.platform.Context
import org.json.JSONArray
import org.json.JSONObject
import java.io.File
import java.util.Locale
import java.util.UUID

data class SavedSpeedCurve(
    val id: String,
    val name: String,
    val points: List<CurvePoint>,
    val createdAtMs: Long,
    val lastUsedAtMs: Long,
)

object SpeedCurveLibraryState {
    var revision by mutableIntStateOf(0)
}

class SpeedCurveLibrary(
    val root: File,
    private val clock: () -> Long = System::currentTimeMillis,
) {
    constructor(context: Context) : this(File(context.filesDir, "curve_presets"))

    private val lock = Any()
    private val indexFile = File(root, "index.json")
    private val backupIndexFile = File(root, "index.json.bak")
    private val corruptIndexFile = File(root, "index.json.corrupt")

    fun list(): List<SavedSpeedCurve> = synchronized(lock) {
        loadItemsLocked().map { it.copy(points = it.points.map { p -> p.copy() }) }
    }

    fun get(id: String): SavedSpeedCurve? = synchronized(lock) {
        loadItemsLocked().firstOrNull { it.id == id }?.let { it.copy(points = it.points.map { p -> p.copy() }) }
    }

    fun findByName(name: String): SavedSpeedCurve? {
        val clean = cleanPresetName(name)
        if (clean.isEmpty()) return null
        return synchronized(lock) {
            loadItemsLocked().firstOrNull { it.name.equals(clean, ignoreCase = true) }
        }
    }

    fun save(name: String, points: List<CurvePoint>, overwriteExisting: Boolean = false): SavedSpeedCurve? {
        val clean = cleanPresetName(name)
        if (clean.isEmpty()) return null
        val normalized = normalizePoints(points) ?: return null
        val now = clock()
        return synchronized(lock) {
            val items = loadItemsLocked()
            val existing = if (overwriteExisting) items.firstOrNull { it.name.equals(clean, ignoreCase = true) } else null
            val saved = if (existing != null) {
                existing.copy(name = clean, points = normalized, lastUsedAtMs = now)
            } else {
                SavedSpeedCurve(
                    id = UUID.randomUUID().toString(),
                    name = clean,
                    points = normalized,
                    createdAtMs = now,
                    lastUsedAtMs = now,
                )
            }
            val next = if (existing != null) {
                items.map { if (it.id == existing.id) saved else it }
            } else {
                listOf(saved) + items
            }
            saveItemsLocked(next)
            saved.copy(points = saved.points.map { it.copy() })
        }
    }

    fun update(id: String, points: List<CurvePoint>): SavedSpeedCurve? {
        val normalized = normalizePoints(points) ?: return null
        val now = clock()
        return synchronized(lock) {
            val items = loadItemsLocked()
            var updated: SavedSpeedCurve? = null
            val next = items.map { item ->
                if (item.id == id) {
                    item.copy(points = normalized, lastUsedAtMs = now).also { updated = it }
                } else {
                    item
                }
            }
            val result = updated ?: return null
            saveItemsLocked(next)
            result.copy(points = result.points.map { it.copy() })
        }
    }

    fun markUsed(id: String): SavedSpeedCurve? {
        val now = clock()
        return synchronized(lock) {
            val items = loadItemsLocked()
            var updated: SavedSpeedCurve? = null
            val next = items.map { item ->
                if (item.id == id) {
                    item.copy(lastUsedAtMs = now).also { updated = it }
                } else {
                    item
                }
            }
            val result = updated ?: return null
            saveItemsLocked(next)
            result.copy(points = result.points.map { it.copy() })
        }
    }

    fun rename(id: String, newName: String): SavedSpeedCurve? {
        val clean = cleanPresetName(newName)
        if (clean.isEmpty()) return null
        return synchronized(lock) {
            val items = loadItemsLocked()
            var updated: SavedSpeedCurve? = null
            val next = items.map { item ->
                if (item.id == id) item.copy(name = clean).also { updated = it } else item
            }
            val result = updated ?: return null
            saveItemsLocked(next)
            result.copy(points = result.points.map { it.copy() })
        }
    }

    fun delete(id: String): Boolean = synchronized(lock) {
        val items = loadItemsLocked()
        val next = items.filterNot { it.id == id }
        if (next.size == items.size) return false
        saveItemsLocked(next)
        true
    }

    fun nextDefaultIndex(format: (Int) -> String): Int {
        val used = list().mapTo(HashSet()) { it.name.lowercase(Locale.ROOT) }
        var index = 1
        while (format(index).trim().lowercase(Locale.ROOT) in used) index++
        return index
    }

    private fun loadItemsLocked(): List<SavedSpeedCurve> {
        if (indexFile.isFile) {
            val primary = runCatching { parseIndex(indexFile.readText()) }.getOrNull()
            if (primary != null) return primary
            if (corruptIndexFile.exists()) corruptIndexFile.delete()
            indexFile.renameTo(corruptIndexFile)
        }
        if (backupIndexFile.isFile) {
            val recovered = runCatching { parseIndex(backupIndexFile.readText()) }.getOrNull()
            if (recovered != null) {
                runCatching { writeAtomically(indexFile, serializeIndex(recovered)) }
                return recovered
            }
        }
        return emptyList()
    }

    private fun saveItemsLocked(items: List<SavedSpeedCurve>) {
        root.mkdirs()
        if (indexFile.isFile) {
            val existing = runCatching { indexFile.readText() }.getOrNull()
            if (existing != null && runCatching { parseIndex(existing) }.isSuccess) {
                runCatching { writeAtomically(backupIndexFile, existing) }
            }
        }
        val json = serializeIndex(items)
        writeAtomically(indexFile, json)
        runCatching { writeAtomically(backupIndexFile, json) }
    }

    private fun parseIndex(text: String): List<SavedSpeedCurve> {
        if (text.isBlank()) throw IllegalArgumentException("Empty index")
        val obj = JSONObject(text)
        val array = obj.optJSONArray("items") ?: JSONArray()
        val out = ArrayList<SavedSpeedCurve>(array.length())
        val seen = HashSet<String>()
        for (i in 0 until array.length()) {
            val entry = array.optJSONObject(i) ?: continue
            val id = entry.optString("id").takeIf { it.isNotBlank() && safeSegment(it) && seen.add(it) } ?: continue
            val name = cleanPresetName(entry.optString("name")).ifEmpty { continue }
            val pointsArr = entry.optJSONArray("points") ?: continue
            val rawPoints = ArrayList<CurvePoint>(pointsArr.length())
            for (j in 0 until pointsArr.length()) {
                val pt = pointsArr.optJSONObject(j) ?: continue
                val u = pt.optDouble("u", Double.NaN).toFloat()
                val speed = pt.optDouble("speed", Double.NaN).toFloat()
                if (!u.isFinite() || !speed.isFinite()) continue
                val ease = if (pt.isNull("ease")) null else pt.optString("ease").takeIf { it.isNotBlank() }
                rawPoints += CurvePoint(u, speed, ease)
            }
            val normalized = normalizePoints(rawPoints) ?: continue
            out += SavedSpeedCurve(
                id = id,
                name = name,
                points = normalized,
                createdAtMs = entry.optLong("createdAtMs", 0L).coerceAtLeast(0L),
                lastUsedAtMs = entry.optLong("lastUsedAtMs", 0L).coerceAtLeast(0L),
            )
        }
        return out
    }

    private fun serializeIndex(items: List<SavedSpeedCurve>): String {
        val array = JSONArray()
        for (item in items) {
            val pts = JSONArray()
            for (p in item.points) {
                pts.put(
                    JSONObject()
                        .put("u", p.u.toDouble())
                        .put("speed", p.speed.toDouble())
                        .put("ease", p.ease ?: JSONObject.NULL),
                )
            }
            array.put(
                JSONObject()
                    .put("id", item.id)
                    .put("name", item.name)
                    .put("points", pts)
                    .put("createdAtMs", item.createdAtMs)
                    .put("lastUsedAtMs", item.lastUsedAtMs),
            )
        }
        return JSONObject().put("version", INDEX_VERSION).put("items", array).toString(2)
    }

    companion object {
        private const val INDEX_VERSION = 1
        private const val MAX_NAME_LENGTH = 40

        private fun cleanPresetName(raw: String): String =
            raw.replace('\n', ' ').trim().take(MAX_NAME_LENGTH)

        private fun normalizePoints(points: List<CurvePoint>): List<CurvePoint>? {
            val finite = points.filter { it.u.isFinite() && it.speed.isFinite() }
            if (finite.size < 2) return null
            val sorted = finite
                .take(CURVE_MOST_POINTS)
                .map { CurvePoint(it.u.coerceIn(0f, 1f), it.speed.coerceIn(CURVE_SLOWEST, CURVE_FASTEST), it.ease) }
                .sortedBy { it.u }
            val result = ArrayList<CurvePoint>(sorted.size)
            for (i in sorted.indices) {
                val p = sorted[i]
                val u = when (i) {
                    0 -> 0f
                    sorted.lastIndex -> 1f
                    else -> p.u.coerceIn(result.last().u, 1f)
                }
                result += p.copy(u = u, ease = if (i == 0) null else p.ease)
            }
            return result
        }
    }
}
