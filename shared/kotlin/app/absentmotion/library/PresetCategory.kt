package app.absentmotion.library

import app.absentmotion.R

/**
 * Preset library categories in exact filter tab order.
 */
enum class PresetCategory(
    val key: String,
    val labelRes: Int,
    val badgeLabel: String,
) {
    ALL("all", R.string.preset_cat_all, "ALL"),
    SHAKE("shake", R.string.preset_cat_shake, "SHAKE"),
    ZOOM("zoom", R.string.preset_cat_zoom, "ZOOM"),
    TRANSITION("transition", R.string.preset_cat_transition, "TRANSITION"),
    CC("cc", R.string.preset_cat_cc, "CC"),
    TEXT("text", R.string.preset_cat_text, "TEXT"),
    CUSTOM("custom", R.string.preset_cat_custom, "CUSTOM");

    val isAssignable: Boolean get() = this != ALL

    companion object {
        val filterTabs: List<PresetCategory> = entries
        val assignable: List<PresetCategory> = entries.filter { it.isAssignable }

        fun fromKey(raw: String?): PresetCategory? {
            val clean = raw?.trim()?.lowercase() ?: return null
            return entries.firstOrNull { it.key == clean || it.name.lowercase() == clean }
        }
    }
}

data class PresetClassificationResult(
    val category: PresetCategory,
    val reason: String,
    val confidence: Float,
)

data class PresetMetadata(
    val id: String,
    val name: String,
    val category: PresetCategory,
    val autoCategorized: Boolean = false,
    val autoSortNote: String? = null,
    val imported: Boolean = false,
    val durationMs: Int = 0,
    val effectIds: List<String> = emptyList(),
    val thumbnailPath: String? = null,
    val createdAtMs: Long = 0L,
    val updatedAtMs: Long = 0L,
    val isFavorite: Boolean = false,
)

enum class PresetSortOrder(val labelRes: Int) {
    Newest(R.string.preset_sort_newest),
    NameAZ(R.string.preset_sort_name_az),
    ImportedOnly(R.string.preset_sort_imported),
}
