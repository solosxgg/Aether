package app.absentmotion.model

import org.json.JSONArray
import org.json.JSONObject
import java.text.BreakIterator
import java.util.Locale

const val SELECTIVE_TEXT_FILL_ID = "absent.selective_text_fill"

enum class SelectionMode {
    WORD,
    LETTER,
}

data class SelectiveFillSlot(
    val id: String,
    val mode: SelectionMode,
    val wordIndex: Int = 0,
    val startGrapheme: Int = 0,
    val endGrapheme: Int = 0,
    val colorArgb: Int,
    val enabled: Boolean = true,
    val cachedLabel: String? = null,
)

data class GraphemeToken(
    val index: Int,
    val text: String,
    val startUtf16: Int,
    val endUtf16: Int,
    val startUtf8: Int,
    val endUtf8: Int,
    val isWhitespace: Boolean,
    val wordIndex: Int,
)

data class WordToken(
    val wordIndex: Int,
    val text: String,
    val startGrapheme: Int,
    val endGrapheme: Int,
    val startUtf16: Int,
    val endUtf16: Int,
    val startUtf8: Int,
    val endUtf8: Int,
)

data class TokenizedText(
    val source: String,
    val graphemes: List<GraphemeToken>,
    val words: List<WordToken>,
)

data class Utf8ColorRun(
    val startByte: Int,
    val endByte: Int,
    val colorArgb: Int,
)

data class Utf16ColorSpan(
    val startUtf16: Int,
    val endUtf16: Int,
    val colorArgb: Int,
)

object SelectiveTextFill {
    private const val PROP_SLOTS = "slots"
    private const val PROP_COLOR_PREFIX = "slotColor_"

    fun slotColorPropName(slotId: String): String = PROP_COLOR_PREFIX + slotId

    fun slotColorRef(effectIndex: Int, slotId: String): PropRef =
        PropRef.effect(effectIndex, slotColorPropName(slotId))

    fun slotColorAt(effect: XmlNode, slot: SelectiveFillSlot, t: Float): Int =
        effect.effectProperty(slotColorPropName(slot.id))?.valueAt(t)?.let(::parseColor) ?: slot.colorArgb

    fun resolveEffectiveSlots(effect: XmlNode, t: Float): List<SelectiveFillSlot> =
        slotsFromEffect(effect).map { slot ->
            slot.copy(colorArgb = slotColorAt(effect, slot, t))
        }

    fun tokenize(text: String): TokenizedText {
        if (text.isEmpty()) return TokenizedText(text, emptyList(), emptyList())
        val breaker = BreakIterator.getCharacterInstance(Locale.ROOT)
        breaker.setText(text)
        val rawRanges = ArrayList<Int>(text.length * 2)
        var start = breaker.first()
        var end = breaker.next()
        while (end != BreakIterator.DONE) {
            if (end > start) {
                rawRanges.add(start)
                rawRanges.add(end)
            }
            start = end
            end = breaker.next()
        }
        if (rawRanges.isEmpty()) return TokenizedText(text, emptyList(), emptyList())

        val merged = ArrayList<Int>(rawRanges.size)
        var curStart = rawRanges[0]
        var curEnd = rawRanges[1]
        var regionalCount = if (isRegional(Character.codePointAt(text, curStart))) 1 else 0
        var i = 2
        while (i < rawRanges.size) {
            val nextStart = rawRanges[i]
            val nextEnd = rawRanges[i + 1]
            val prevCp = Character.codePointBefore(text, curEnd)
            val nextCp = Character.codePointAt(text, nextStart)
            val joins = joinsWithPrevious(prevCp, nextCp, regionalCount)
            if (joins) {
                curEnd = nextEnd
                regionalCount = if (isRegional(nextCp)) regionalCount + 1 else 0
            } else {
                merged.add(curStart)
                merged.add(curEnd)
                curStart = nextStart
                curEnd = nextEnd
                regionalCount = if (isRegional(nextCp)) 1 else 0
            }
            i += 2
        }
        merged.add(curStart)
        merged.add(curEnd)

        val graphemes = ArrayList<GraphemeToken>(merged.size / 2)
        val words = ArrayList<WordToken>()
        var utf8Cursor = 0
        var wordStartG = -1
        var wordStart16 = 0
        var wordStart8 = 0
        var wordIndex = 0
        var gIdx = 0
        var m = 0
        while (m < merged.size) {
            val s16 = merged[m]
            val e16 = merged[m + 1]
            val s8 = utf8Cursor
            val e8 = s8 + utf8Length(text, s16, e16)
            utf8Cursor = e8
            val firstCp = Character.codePointAt(text, s16)
            val ws = isSpace(firstCp)
            if (ws) {
                if (wordStartG >= 0) {
                    val prev = graphemes.last()
                    words.add(
                        WordToken(
                            wordIndex = wordIndex,
                            text = text.substring(wordStart16, prev.endUtf16),
                            startGrapheme = wordStartG,
                            endGrapheme = gIdx,
                            startUtf16 = wordStart16,
                            endUtf16 = prev.endUtf16,
                            startUtf8 = wordStart8,
                            endUtf8 = prev.endUtf8,
                        ),
                    )
                    wordIndex++
                    wordStartG = -1
                }
            } else if (wordStartG < 0) {
                wordStartG = gIdx
                wordStart16 = s16
                wordStart8 = s8
            }
            graphemes.add(
                GraphemeToken(
                    index = gIdx,
                    text = text.substring(s16, e16),
                    startUtf16 = s16,
                    endUtf16 = e16,
                    startUtf8 = s8,
                    endUtf8 = e8,
                    isWhitespace = ws,
                    wordIndex = if (ws) -1 else wordIndex,
                ),
            )
            gIdx++
            m += 2
        }
        if (wordStartG >= 0 && graphemes.isNotEmpty()) {
            val last = graphemes.last()
            words.add(
                WordToken(
                    wordIndex = wordIndex,
                    text = text.substring(wordStart16, last.endUtf16),
                    startGrapheme = wordStartG,
                    endGrapheme = gIdx,
                    startUtf16 = wordStart16,
                    endUtf16 = last.endUtf16,
                    startUtf8 = wordStart8,
                    endUtf8 = last.endUtf8,
                ),
            )
        }
        return TokenizedText(text, graphemes, words)
    }

    fun parseSlots(raw: String?): List<SelectiveFillSlot> {
        val trimmed = raw?.trim().orEmpty()
        if (trimmed.isEmpty() || trimmed == "[]") return emptyList()
        val array = runCatching { JSONArray(trimmed) }.getOrNull() ?: return emptyList()
        val out = ArrayList<SelectiveFillSlot>(array.length())
        for (i in 0 until array.length()) {
            val obj = array.optJSONObject(i) ?: continue
            val modeRaw = obj.optString("mode", "WORD")
            val mode = if (modeRaw.equals("LETTER", ignoreCase = true)) SelectionMode.LETTER else SelectionMode.WORD
            val id = obj.optString("id").takeIf { it.isNotBlank() } ?: "slot_${i + 1}"
            val colorStr = obj.optString("color").takeIf { it.isNotBlank() }
            val colorArgb = colorStr?.let(::parseAnyColor)
                ?: if (obj.has("colorArgb")) obj.optInt("colorArgb", 0xFFFFFFFF.toInt()) else 0xFFFFFFFF.toInt()
            val label = if (obj.has("cachedLabel") && !obj.isNull("cachedLabel")) obj.optString("cachedLabel").takeIf { it.isNotEmpty() } else null
            out.add(
                SelectiveFillSlot(
                    id = id,
                    mode = mode,
                    wordIndex = obj.optInt("wordIndex", 0),
                    startGrapheme = obj.optInt("startGrapheme", 0),
                    endGrapheme = obj.optInt("endGrapheme", 0),
                    colorArgb = colorArgb,
                    enabled = obj.optBoolean("enabled", true),
                    cachedLabel = label,
                ),
            )
        }
        return out
    }

    fun encodeSlots(slots: List<SelectiveFillSlot>): String {
        if (slots.isEmpty()) return "[]"
        val array = JSONArray()
        for (slot in slots) {
            val obj = JSONObject()
            obj.put("id", slot.id)
            obj.put("mode", slot.mode.name)
            obj.put("wordIndex", slot.wordIndex)
            obj.put("startGrapheme", slot.startGrapheme)
            obj.put("endGrapheme", slot.endGrapheme)
            obj.put("color", formatColor(slot.colorArgb))
            obj.put("colorArgb", slot.colorArgb)
            obj.put("enabled", slot.enabled)
            if (!slot.cachedLabel.isNullOrEmpty()) {
                obj.put("cachedLabel", slot.cachedLabel)
            }
            array.put(obj)
        }
        return array.toString()
    }

    fun slotsFromEffect(effect: XmlNode): List<SelectiveFillSlot> =
        parseSlots(effect.effectProperty(PROP_SLOTS)?.valueAt(0f))

    fun newSlotId(existing: List<SelectiveFillSlot>): String {
        val taken = existing.mapTo(HashSet()) { it.id }
        var n = existing.size + 1
        while ("s$n" in taken) n++
        return "s$n"
    }

    fun resolveGraphemeColors(
        text: String,
        slots: List<SelectiveFillSlot>,
        colorForSlot: (SelectiveFillSlot) -> Int = { it.colorArgb },
    ): Map<Int, Int> {
        if (text.isEmpty() || slots.isEmpty() || slots.none { it.enabled }) return emptyMap()
        val tokens = tokenize(text)
        if (tokens.graphemes.isEmpty()) return emptyMap()
        val resolved = IntArray(tokens.graphemes.size)
        val hasColor = BooleanArray(tokens.graphemes.size)

        for (slot in slots) {
            if (!slot.enabled || slot.mode != SelectionMode.WORD) continue
            val word = tokens.words.getOrNull(slot.wordIndex) ?: continue
            val color = colorForSlot(slot)
            for (g in word.startGrapheme until word.endGrapheme) {
                resolved[g] = color
                hasColor[g] = true
            }
        }
        for (slot in slots) {
            if (!slot.enabled || slot.mode != SelectionMode.LETTER) continue
            val lo = slot.startGrapheme.coerceAtLeast(0)
            val hi = slot.endGrapheme.coerceAtMost(tokens.graphemes.size)
            if (lo >= hi) continue
            val color = colorForSlot(slot)
            for (g in lo until hi) {
                resolved[g] = color
                hasColor[g] = true
            }
        }

        val out = LinkedHashMap<Int, Int>()
        for (g in tokens.graphemes.indices) {
            if (hasColor[g]) out[g] = resolved[g]
        }
        return out
    }

    fun resolveUtf8ColorRuns(
        text: String,
        slots: List<SelectiveFillSlot>,
        colorForSlot: (SelectiveFillSlot) -> Int = { it.colorArgb },
    ): List<Utf8ColorRun> {
        if (text.isEmpty() || slots.isEmpty() || slots.none { it.enabled }) return emptyList()
        val tokens = tokenize(text)
        val colors = resolveGraphemeColors(tokens, slots, colorForSlot)
        if (colors.isEmpty()) return emptyList()
        val runs = ArrayList<Utf8ColorRun>()
        var activeStart = -1
        var activeEnd = -1
        var activeColor = 0
        for (g in tokens.graphemes) {
            val c = colors[g.index]
            if (c == null) {
                if (activeStart >= 0) {
                    runs.add(Utf8ColorRun(activeStart, activeEnd, activeColor))
                    activeStart = -1
                }
            } else if (activeStart < 0) {
                activeStart = g.startUtf8
                activeEnd = g.endUtf8
                activeColor = c
            } else if (c == activeColor && g.startUtf8 == activeEnd) {
                activeEnd = g.endUtf8
            } else {
                runs.add(Utf8ColorRun(activeStart, activeEnd, activeColor))
                activeStart = g.startUtf8
                activeEnd = g.endUtf8
                activeColor = c
            }
        }
        if (activeStart >= 0) runs.add(Utf8ColorRun(activeStart, activeEnd, activeColor))
        return runs
    }

    fun resolveUtf16ColorSpans(
        text: String,
        slots: List<SelectiveFillSlot>,
        colorForSlot: (SelectiveFillSlot) -> Int = { it.colorArgb },
    ): List<Utf16ColorSpan> {
        if (text.isEmpty() || slots.isEmpty() || slots.none { it.enabled }) return emptyList()
        val tokens = tokenize(text)
        val colors = resolveGraphemeColors(tokens, slots, colorForSlot)
        if (colors.isEmpty()) return emptyList()
        val spans = ArrayList<Utf16ColorSpan>()
        var activeStart = -1
        var activeEnd = -1
        var activeColor = 0
        for (g in tokens.graphemes) {
            val c = colors[g.index]
            if (c == null) {
                if (activeStart >= 0) {
                    spans.add(Utf16ColorSpan(activeStart, activeEnd, activeColor))
                    activeStart = -1
                }
            } else if (activeStart < 0) {
                activeStart = g.startUtf16
                activeEnd = g.endUtf16
                activeColor = c
            } else if (c == activeColor && g.startUtf16 == activeEnd) {
                activeEnd = g.endUtf16
            } else {
                spans.add(Utf16ColorSpan(activeStart, activeEnd, activeColor))
                activeStart = g.startUtf16
                activeEnd = g.endUtf16
                activeColor = c
            }
        }
        if (activeStart >= 0) spans.add(Utf16ColorSpan(activeStart, activeEnd, activeColor))
        return spans
    }

    internal fun resolveGraphemeColors(
        tokens: TokenizedText,
        slots: List<SelectiveFillSlot>,
        colorForSlot: (SelectiveFillSlot) -> Int = { it.colorArgb },
    ): Map<Int, Int> {
        if (tokens.graphemes.isEmpty() || slots.isEmpty() || slots.none { it.enabled }) return emptyMap()
        val resolved = IntArray(tokens.graphemes.size)
        val hasColor = BooleanArray(tokens.graphemes.size)
        for (slot in slots) {
            if (!slot.enabled || slot.mode != SelectionMode.WORD) continue
            val word = tokens.words.getOrNull(slot.wordIndex) ?: continue
            val color = colorForSlot(slot)
            for (g in word.startGrapheme until word.endGrapheme) {
                resolved[g] = color
                hasColor[g] = true
            }
        }
        for (slot in slots) {
            if (!slot.enabled || slot.mode != SelectionMode.LETTER) continue
            val lo = slot.startGrapheme.coerceAtLeast(0)
            val hi = slot.endGrapheme.coerceAtMost(tokens.graphemes.size)
            if (lo >= hi) continue
            val color = colorForSlot(slot)
            for (g in lo until hi) {
                resolved[g] = color
                hasColor[g] = true
            }
        }
        val out = LinkedHashMap<Int, Int>()
        for (g in tokens.graphemes.indices) {
            if (hasColor[g]) out[g] = resolved[g]
        }
        return out
    }

    fun isSlotInBounds(slot: SelectiveFillSlot, tokens: TokenizedText): Boolean = when (slot.mode) {
        SelectionMode.WORD -> slot.wordIndex in tokens.words.indices
        SelectionMode.LETTER -> slot.startGrapheme < tokens.graphemes.size && slot.endGrapheme > 0 && slot.startGrapheme < slot.endGrapheme
    }

    private fun parseAnyColor(raw: String): Int? {
        val hex = raw.trim().removePrefix("#")
        return when (hex.length) {
            8 -> hex.toLongOrNull(16)?.toInt()
            6 -> hex.toLongOrNull(16)?.toInt()?.let { it or 0xFF000000.toInt() }
            else -> null
        }
    }

    private fun utf8Length(text: String, startUtf16: Int, endUtf16: Int): Int {
        var bytes = 0
        var i = startUtf16
        while (i < endUtf16) {
            val cp = Character.codePointAt(text, i)
            bytes += when {
                cp < 0x80 -> 1
                cp < 0x800 -> 2
                cp < 0x10000 -> 3
                else -> 4
            }
            i += Character.charCount(cp)
        }
        return bytes
    }

    private fun isIndic(c: Int): Boolean = c in 0x0900..0x0DFF

    private fun isIndicVirama(c: Int): Boolean = isIndic(c) && (c and 0x7F) == 0x4D

    private fun isIndicConsonant(c: Int): Boolean =
        isIndic(c) && ((c and 0x7F) in 0x15..0x39 || (c and 0x7F) in 0x58..0x5F)

    private fun isRegional(c: Int): Boolean = c in 0x1F1E6..0x1F1FF

    private fun isExtends(c: Int): Boolean {
        if (isIndic(c)) {
            val b = c and 0x7F
            return b <= 0x03 || b == 0x3C || b in 0x3E..0x4F || b in 0x51..0x57 || b == 0x62 || b == 0x63 ||
                c == 0x093A || c == 0x093B || c == 0x0A70 || c == 0x0A71 || c == 0x0A75
        }
        return c in 0x0300..0x036F || c in 0x0483..0x0489 || c in 0x0591..0x05BD || c == 0x05BF ||
            c == 0x05C1 || c == 0x05C2 || c == 0x05C4 || c == 0x05C5 || c == 0x05C7 || c in 0x0610..0x061A ||
            c in 0x064B..0x065F || c == 0x0670 || c in 0x06D6..0x06DC || c in 0x06DF..0x06E4 ||
            c == 0x06E7 || c == 0x06E8 || c in 0x06EA..0x06ED || c == 0x0E31 || c in 0x0E34..0x0E3A ||
            c in 0x0E47..0x0E4E || c == 0x0EB1 || c in 0x0EB4..0x0EBC || c in 0x0EC8..0x0ECE ||
            c in 0x1160..0x11FF || c in 0x1AB0..0x1AFF || c in 0x1DC0..0x1DFF || c == 0x200C ||
            c == 0x200D || c in 0x20D0..0x20FF || c in 0x302A..0x302F || c == 0x3099 || c == 0x309A ||
            c in 0xFE00..0xFE0F || c in 0xFE20..0xFE2F || c in 0x1F3FB..0x1F3FF ||
            c in 0xE0020..0xE007F || c in 0xE0100..0xE01EF
    }

    private fun joinsWithPrevious(prevCp: Int, nextCp: Int, regionalCount: Int): Boolean =
        isExtends(nextCp) || prevCp == 0x200D || (isIndicVirama(prevCp) && isIndicConsonant(nextCp)) ||
            (prevCp == '\r'.code && nextCp == '\n'.code) || (isRegional(nextCp) && regionalCount % 2 == 1)

    private fun isSpace(c: Int): Boolean =
        c == ' '.code || c == '\t'.code || c == '\n'.code || c == '\r'.code || c == 0x0B || c == 0x0C || c == 0x85 || c == 0xA0 ||
            c == 0x1680 || c in 0x2000..0x200A || c == 0x2028 || c == 0x2029 || c == 0x202F || c == 0x205F || c == 0x3000
}

fun XmlNode.selectiveFillSlots(): List<SelectiveFillSlot> = SelectiveTextFill.slotsFromEffect(this)

fun XmlNode.withSelectiveFillSlots(slots: List<SelectiveFillSlot>): XmlNode {
    val encoded = SelectiveTextFill.encodeSlots(slots)
    val liveIds = slots.mapTo(HashSet()) { SelectiveTextFill.slotColorPropName(it.id) }
    val updated = withEffectProperty("slots", "string", encoded, 0f, 0f..0f)
    return updated.copy(
        children = updated.children.filterNot {
            it.name == "property" && (it["name"]?.startsWith("slotColor_") == true) && it["name"] !in liveIds
        },
    )
}

fun XmlNode.addWordSlot(
    wordIndex: Int,
    colorArgb: Int,
    cachedLabel: String? = null,
    id: String? = null,
): XmlNode {
    val current = selectiveFillSlots()
    val slotId = id ?: SelectiveTextFill.newSlotId(current)
    val next = current + SelectiveFillSlot(
        id = slotId,
        mode = SelectionMode.WORD,
        wordIndex = wordIndex,
        colorArgb = colorArgb,
        enabled = true,
        cachedLabel = cachedLabel,
    )
    return withSelectiveFillSlots(next)
}

fun XmlNode.addLetterSlot(
    startGrapheme: Int,
    endGrapheme: Int,
    colorArgb: Int,
    cachedLabel: String? = null,
    id: String? = null,
): XmlNode {
    val current = selectiveFillSlots()
    val slotId = id ?: SelectiveTextFill.newSlotId(current)
    val lo = minOf(startGrapheme, endGrapheme)
    val hi = maxOf(startGrapheme, endGrapheme)
    val next = current + SelectiveFillSlot(
        id = slotId,
        mode = SelectionMode.LETTER,
        startGrapheme = lo,
        endGrapheme = hi,
        colorArgb = colorArgb,
        enabled = true,
        cachedLabel = cachedLabel,
    )
    return withSelectiveFillSlots(next)
}

fun XmlNode.addWordLetterSlot(
    text: String,
    wordIndex: Int,
    localStartGrapheme: Int,
    localEndGrapheme: Int,
    colorArgb: Int,
    id: String? = null,
): XmlNode {
    val tokens = SelectiveTextFill.tokenize(text)
    val word = tokens.words.getOrNull(wordIndex)
    val absStart = if (word != null) word.startGrapheme + localStartGrapheme else localStartGrapheme
    val absEnd = if (word != null) word.startGrapheme + localEndGrapheme else localEndGrapheme
    val label = if (word != null) {
        val lo = absStart.coerceIn(word.startGrapheme, word.endGrapheme)
        val hi = absEnd.coerceIn(lo, word.endGrapheme)
        if (lo < hi) tokens.graphemes.subList(lo, hi).joinToString("") { it.text } else word.text
    } else null
    return addLetterSlot(absStart, absEnd, colorArgb, cachedLabel = label, id = id)
}

fun XmlNode.updateSelectiveSlotColor(
    slotId: String,
    colorArgb: Int,
    t: Float = 0f,
    snap: ClosedFloatingPointRange<Float> = t..t,
): XmlNode {
    val current = selectiveFillSlots()
    if (current.none { it.id == slotId }) return this
    val propName = SelectiveTextFill.slotColorPropName(slotId)
    val colorProp = effectProperty(propName)
    val isKeyed = colorProp?.isKeyframed == true
    var updated = if (isKeyed) this else withSelectiveFillSlots(
        current.map { if (it.id == slotId) it.copy(colorArgb = colorArgb) else it },
    )
    if (colorProp != null) {
        updated = updated.withEffectProperty(propName, "color", formatColor(colorArgb), t, snap)
    }
    return updated
}

fun XmlNode.setSelectiveSlotEnabled(slotId: String, enabled: Boolean): XmlNode =
    withSelectiveFillSlots(selectiveFillSlots().map { if (it.id == slotId) it.copy(enabled = enabled) else it })

fun XmlNode.removeSelectiveSlot(slotId: String): XmlNode =
    withSelectiveFillSlots(selectiveFillSlots().filterNot { it.id == slotId })

fun XmlNode.clearSelectiveSlots(): XmlNode = withSelectiveFillSlots(emptyList())

fun Layer.selectiveFillEffectIndex(): Int =
    effects.indexOfFirst { it["id"] == SELECTIVE_TEXT_FILL_ID }

fun Layer.addSelectiveWordSlot(effectIndex: Int, wordIndex: Int, colorArgb: Int): Layer {
    val word = SelectiveTextFill.tokenize(content).words.getOrNull(wordIndex)
    return withEffect(effectIndex) { it.addWordSlot(wordIndex, colorArgb, cachedLabel = word?.text) }
}

fun Layer.addSelectiveLetterSlot(effectIndex: Int, startGrapheme: Int, endGrapheme: Int, colorArgb: Int): Layer {
    val tokens = SelectiveTextFill.tokenize(content)
    val lo = minOf(startGrapheme, endGrapheme).coerceIn(0, tokens.graphemes.size)
    val hi = maxOf(startGrapheme, endGrapheme).coerceIn(lo, tokens.graphemes.size)
    val label = if (lo < hi) tokens.graphemes.subList(lo, hi).joinToString("") { it.text } else null
    return withEffect(effectIndex) { it.addLetterSlot(startGrapheme, endGrapheme, colorArgb, cachedLabel = label) }
}

fun Layer.clearSelectiveSlots(effectIndex: Int): Layer =
    withEffect(effectIndex) { it.clearSelectiveSlots() }
