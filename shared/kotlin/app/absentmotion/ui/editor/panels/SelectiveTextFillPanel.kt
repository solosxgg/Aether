package app.absentmotion.ui.editor.panels

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.gestures.awaitEachGesture
import androidx.compose.foundation.gestures.awaitFirstDown
import androidx.compose.foundation.gestures.drag
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.lazy.LazyListScope
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.selection.selectable
import androidx.compose.foundation.selection.selectableGroup
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Icon
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.getValue
import androidx.compose.runtime.key
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.alpha
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.CornerRadius
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import app.absentmotion.R
import app.absentmotion.editor.EditorState
import app.absentmotion.editor.KeyTarget
import app.absentmotion.effects.EffectDefinition
import app.absentmotion.effects.EffectParam
import app.absentmotion.model.Layer
import app.absentmotion.model.PropRef
import app.absentmotion.model.SelectionMode
import app.absentmotion.model.SelectiveFillSlot
import app.absentmotion.model.SelectiveTextFill
import app.absentmotion.model.TokenizedText
import app.absentmotion.model.XmlNode
import app.absentmotion.model.addLetterSlot
import app.absentmotion.model.addWordSlot
import app.absentmotion.model.formatColor
import app.absentmotion.model.isKeyframed
import app.absentmotion.model.removeSelectiveSlot
import app.absentmotion.model.setSelectiveSlotEnabled
import app.absentmotion.model.updateSelectiveSlotColor
import app.absentmotion.model.withEffect
import app.absentmotion.model.withEffectProperty
import app.absentmotion.model.withKeyframeToggled
import app.absentmotion.ui.editor.ChromeIcons
import app.absentmotion.ui.editor.LocalRail
import app.absentmotion.ui.editor.PanelIcons
import app.absentmotion.ui.theme.Am
import app.absentmotion.ui.theme.withUiFont
import kotlin.math.max
import kotlin.math.min

private val ModeBarShape = RoundedCornerShape(6.dp)
private val SelectorChipShape = RoundedCornerShape(7.dp)
private val SlotCardShape = RoundedCornerShape(7.dp)

private val QuickSlotPalette = listOf(
    0xFFFF3B30.toInt(),
    0xFFFF9500.toInt(),
    0xFFFFCC00.toInt(),
    0xFF34C759.toInt(),
    0xFF00C7BE.toInt(),
    0xFF007AFF.toInt(),
    0xFFAF52DE.toInt(),
    0xFFFF2D55.toInt(),
    0xFFFFFFFF.toInt(),
    0xFF1C1C1E.toInt(),
)

private fun nextDefaultSlotColor(existingCount: Int): Int =
    QuickSlotPalette[existingCount % (QuickSlotPalette.size - 2)]

private fun slotColorParam(slot: SelectiveFillSlot, label: String, colorArgb: Int): EffectParam =
    EffectParam(
        id = SelectiveTextFill.slotColorPropName(slot.id),
        label = label,
        kind = "color",
        default = formatColor(colorArgb),
    )

@Composable
private fun slotDisplayLabel(slot: SelectiveFillSlot, tokens: TokenizedText): String {
    if (slot.mode == SelectionMode.WORD) {
        val word = tokens.words.getOrNull(slot.wordIndex)
        val wordText = word?.text ?: slot.cachedLabel.orEmpty()
        return stringResource(R.string.selective_fill_word_slot_label, slot.wordIndex + 1, wordText)
    }
    val lo = slot.startGrapheme.coerceAtLeast(0)
    val hi = slot.endGrapheme.coerceAtMost(tokens.graphemes.size)
    if (lo < hi) {
        val firstWordIdx = tokens.graphemes[lo].wordIndex
        val word = if (firstWordIdx >= 0) tokens.words.getOrNull(firstWordIdx) else null
        if (word != null && hi <= word.endGrapheme) {
            val localStart = lo - word.startGrapheme + 1
            val localEnd = hi - word.startGrapheme
            return if (localStart == localEnd) {
                stringResource(R.string.selective_fill_letter_slot_single, localStart, word.text)
            } else {
                stringResource(R.string.selective_fill_letter_slot_range, localStart, localEnd, word.text)
            }
        }
        val slice = tokens.graphemes.subList(lo, hi).joinToString("") { it.text }
        return stringResource(R.string.selective_fill_letter_slot_range, lo + 1, hi, slice)
    }
    val fallback = slot.cachedLabel
    return if (!fallback.isNullOrEmpty()) {
        stringResource(R.string.selective_fill_letter_slot_range, slot.startGrapheme + 1, max(slot.startGrapheme + 1, slot.endGrapheme), fallback)
    } else {
        stringResource(R.string.selective_fill_letter_slot_global, slot.startGrapheme + 1, max(slot.startGrapheme + 1, slot.endGrapheme))
    }
}

private fun editSelectiveFill(
    state: EditorState,
    layer: Layer,
    index: Int,
    instance: XmlNode,
    gestureKey: String? = null,
    transform: (XmlNode, Layer) -> XmlNode,
) {
    if (state.selectedId != layer.id || state.effectIndex != index) return
    if (state.selected?.effects?.getOrNull(index)?.get("id") != instance["id"]) return
    state.editSelected(gestureKey) { current ->
        current.withEffect(index) { node -> transform(node, current) }
    }
}

@Composable
private fun SelectiveTextFillModeBar(
    mode: SelectionMode,
    enabled: Boolean,
    onModeChange: (SelectionMode) -> Unit,
) {
    val rail = LocalRail.current
    val options = listOf(
        SelectionMode.WORD to stringResource(R.string.selective_fill_mode_word),
        SelectionMode.LETTER to stringResource(R.string.selective_fill_mode_letter),
    )
    Row(
        Modifier
            .fillMaxWidth()
            .padding(horizontal = if (rail) 10.dp else 8.dp, vertical = 6.dp)
            .height(if (rail) 36.dp else 32.dp)
            .clip(ModeBarShape)
            .alpha(if (enabled) 1f else 0.35f)
            .selectableGroup(),
        horizontalArrangement = Arrangement.spacedBy(2.dp),
    ) {
        options.forEach { (itemMode, label) ->
            val selected = mode == itemMode
            Box(
                Modifier
                    .weight(1f)
                    .fillMaxHeight()
                    .clip(ModeBarShape)
                    .background(if (selected) PanelDark else Am.FieldHi.copy(alpha = 0.3f))
                    .then(if (selected) Modifier.border(1.dp, Am.Accent, ModeBarShape) else Modifier)
                    .selectable(selected, enabled, Role.RadioButton) { onModeChange(itemMode) }
                    .padding(horizontal = 8.dp),
                contentAlignment = Alignment.Center,
            ) {
                Text(
                    label,
                    color = if (selected) Am.Accent else Am.OnDark,
                    fontSize = if (rail) 13.5.sp else 12.5.sp,
                    fontWeight = if (selected) FontWeight.Medium else FontWeight.Normal,
                    maxLines = 1,
                )
            }
        }
    }
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
private fun SelectiveWordSelectorSection(
    tokens: TokenizedText,
    slots: List<SelectiveFillSlot>,
    effectiveColors: Map<String, Int>,
    selectedWordIndex: Int?,
    enabled: Boolean,
    onSelectWord: (Int) -> Unit,
    onAddWordSlot: (Int) -> Unit,
) {
    val rail = LocalRail.current
    val duplicateCounts = remember(tokens) { tokens.words.groupingBy { it.text }.eachCount() }
    val activeWordColors = remember(slots, effectiveColors) {
        buildMap {
            for (slot in slots) {
                if (slot.enabled && slot.mode == SelectionMode.WORD) {
                    put(slot.wordIndex, effectiveColors[slot.id] ?: slot.colorArgb)
                }
            }
        }
    }
    Column(
        Modifier
            .fillMaxWidth()
            .padding(horizontal = if (rail) 10.dp else 8.dp, vertical = 4.dp)
            .alpha(if (enabled) 1f else 0.35f),
        verticalArrangement = Arrangement.spacedBy(8.dp),
    ) {
        FlowRow(
            modifier = Modifier.fillMaxWidth(),
            horizontalArrangement = Arrangement.spacedBy(6.dp),
            verticalArrangement = Arrangement.spacedBy(6.dp),
        ) {
            tokens.words.forEach { word ->
                val isSelected = selectedWordIndex == word.wordIndex
                val activeColor = activeWordColors[word.wordIndex]
                val isDuplicate = (duplicateCounts[word.text] ?: 0) > 1
                Row(
                    Modifier
                        .clip(SelectorChipShape)
                        .background(if (isSelected) PanelDark else Am.FieldHi.copy(alpha = 0.32f))
                        .then(
                            when {
                                isSelected -> Modifier.border(1.2.dp, Am.Accent, SelectorChipShape)
                                activeColor != null -> Modifier.border(1.dp, Color(activeColor).copy(alpha = 0.75f), SelectorChipShape)
                                else -> Modifier
                            },
                        )
                        .clickable(enabled = enabled) { onSelectWord(word.wordIndex) }
                        .padding(horizontal = 9.dp, vertical = 6.dp),
                    verticalAlignment = Alignment.CenterVertically,
                    horizontalArrangement = Arrangement.spacedBy(5.dp),
                ) {
                    if (activeColor != null) {
                        Box(
                            Modifier
                                .size(8.dp)
                                .clip(CircleShape)
                                .background(Color(activeColor))
                                .border(0.5.dp, Color.White.copy(alpha = 0.4f), CircleShape),
                        )
                    }
                    Text(
                        word.text,
                        color = if (isSelected) Am.Accent else Am.OnDark,
                        fontSize = if (rail) 13.5.sp else 12.5.sp,
                        fontWeight = if (isSelected || activeColor != null) FontWeight.Medium else FontWeight.Normal,
                        style = androidx.compose.ui.text.TextStyle().withUiFont(),
                    )
                    if (isDuplicate) {
                        Text(
                            "#${word.wordIndex + 1}",
                            color = if (isSelected) Am.Accent.copy(alpha = 0.85f) else Am.Caption,
                            fontSize = 10.sp,
                        )
                    }
                }
            }
        }
        val chosenWord = selectedWordIndex?.let { tokens.words.getOrNull(it) }
        val addLabel = if (chosenWord != null) {
            val tag = if ((duplicateCounts[chosenWord.text] ?: 0) > 1) "${chosenWord.text} #${chosenWord.wordIndex + 1}" else chosenWord.text
            stringResource(R.string.selective_fill_add_word_named, tag)
        } else {
            stringResource(R.string.selective_fill_add_word)
        }
        Row(
            Modifier.fillMaxWidth(),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(8.dp),
        ) {
            Box(
                Modifier
                    .weight(1f)
                    .height(if (rail) 36.dp else 32.dp)
                    .clip(SelectorChipShape)
                    .background(if (chosenWord != null && enabled) Am.Accent else Am.FieldHi.copy(alpha = 0.28f))
                    .clickable(enabled = enabled && chosenWord != null) {
                        chosenWord?.let { onAddWordSlot(it.wordIndex) }
                    }
                    .padding(horizontal = 10.dp),
                contentAlignment = Alignment.Center,
            ) {
                Text(
                    addLabel,
                    color = if (chosenWord != null && enabled) Am.OnAccent else Am.Caption,
                    fontSize = if (rail) 13.sp else 12.sp,
                    fontWeight = FontWeight.Medium,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis,
                )
            }
        }
        if (chosenWord == null) {
            Text(
                stringResource(R.string.selective_fill_pick_word_hint),
                color = Am.Caption,
                fontSize = 11.5.sp,
                lineHeight = 14.sp,
            )
        }
    }
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
private fun SelectiveLetterSelectorSection(
    tokens: TokenizedText,
    slots: List<SelectiveFillSlot>,
    effectiveColors: Map<String, Int>,
    anchorGrapheme: Int?,
    focusGrapheme: Int?,
    enabled: Boolean,
    onTapGrapheme: (Int) -> Unit,
    onClearSelection: () -> Unit,
    onAddLetterSlot: (Int, Int) -> Unit,
) {
    val rail = LocalRail.current
    val resolvedMap = remember(tokens, slots, effectiveColors) {
        SelectiveTextFill.resolveGraphemeColors(tokens, slots) { s -> effectiveColors[s.id] ?: s.colorArgb }
    }
    val rangeStart = if (anchorGrapheme != null && focusGrapheme != null) min(anchorGrapheme, focusGrapheme) else null
    val rangeEnd = if (anchorGrapheme != null && focusGrapheme != null) max(anchorGrapheme, focusGrapheme) + 1 else null
    Column(
        Modifier
            .fillMaxWidth()
            .padding(horizontal = if (rail) 10.dp else 8.dp, vertical = 4.dp)
            .alpha(if (enabled) 1f else 0.35f),
        verticalArrangement = Arrangement.spacedBy(8.dp),
    ) {
        FlowRow(
            modifier = Modifier.fillMaxWidth(),
            horizontalArrangement = Arrangement.spacedBy(10.dp),
            verticalArrangement = Arrangement.spacedBy(8.dp),
        ) {
            tokens.words.forEach { word ->
                Row(
                    horizontalArrangement = Arrangement.spacedBy(3.dp),
                    verticalAlignment = Alignment.CenterVertically,
                ) {
                    for (gIdx in word.startGrapheme until word.endGrapheme) {
                        val g = tokens.graphemes[gIdx]
                        val selected = rangeStart != null && rangeEnd != null && gIdx in rangeStart until rangeEnd
                        val activeColor = resolvedMap[gIdx]
                        Box(
                            Modifier
                                .clip(RoundedCornerShape(5.dp))
                                .background(if (selected) PanelDark else Am.FieldHi.copy(alpha = 0.28f))
                                .then(
                                    when {
                                        selected -> Modifier.border(1.2.dp, Am.Accent, RoundedCornerShape(5.dp))
                                        activeColor != null -> Modifier.border(1.dp, Color(activeColor).copy(alpha = 0.8f), RoundedCornerShape(5.dp))
                                        else -> Modifier
                                    },
                                )
                                .clickable(enabled = enabled) { onTapGrapheme(gIdx) }
                                .padding(horizontal = 7.dp, vertical = 5.dp),
                            contentAlignment = Alignment.Center,
                        ) {
                            Column(horizontalAlignment = Alignment.CenterHorizontally) {
                                Text(
                                    g.text,
                                    color = if (selected) Am.Accent else Am.OnDark,
                                    fontSize = if (rail) 14.sp else 13.sp,
                                    fontWeight = if (selected) FontWeight.SemiBold else FontWeight.Normal,
                                    style = androidx.compose.ui.text.TextStyle().withUiFont(),
                                )
                                if (activeColor != null) {
                                    Spacer(Modifier.height(2.dp))
                                    Box(
                                        Modifier
                                            .width(12.dp)
                                            .height(2.dp)
                                            .clip(RoundedCornerShape(1.dp))
                                            .background(Color(activeColor)),
                                    )
                                }
                            }
                        }
                    }
                }
            }
        }
        val sliceLabel = if (rangeStart != null && rangeEnd != null && rangeStart < rangeEnd && rangeEnd <= tokens.graphemes.size) {
            tokens.graphemes.subList(rangeStart, rangeEnd).joinToString("") { it.text }
        } else null
        val addLabel = if (sliceLabel != null) {
            stringResource(R.string.selective_fill_add_letters_named, sliceLabel)
        } else {
            stringResource(R.string.selective_fill_add_letters)
        }
        Row(
            Modifier.fillMaxWidth(),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(6.dp),
        ) {
            Box(
                Modifier
                    .weight(1f)
                    .height(if (rail) 36.dp else 32.dp)
                    .clip(SelectorChipShape)
                    .background(if (sliceLabel != null && enabled) Am.Accent else Am.FieldHi.copy(alpha = 0.28f))
                    .clickable(enabled = enabled && rangeStart != null && rangeEnd != null) {
                        if (rangeStart != null && rangeEnd != null) onAddLetterSlot(rangeStart, rangeEnd)
                    }
                    .padding(horizontal = 10.dp),
                contentAlignment = Alignment.Center,
            ) {
                Text(
                    addLabel,
                    color = if (sliceLabel != null && enabled) Am.OnAccent else Am.Caption,
                    fontSize = if (rail) 13.sp else 12.sp,
                    fontWeight = FontWeight.Medium,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis,
                )
            }
            if (rangeStart != null) {
                Box(
                    Modifier
                        .height(if (rail) 36.dp else 32.dp)
                        .clip(SelectorChipShape)
                        .background(Am.FieldHi.copy(alpha = 0.3f))
                        .clickable(enabled = enabled) { onClearSelection() }
                        .padding(horizontal = 10.dp),
                    contentAlignment = Alignment.Center,
                ) {
                    Text(
                        stringResource(R.string.selective_fill_clear_selection),
                        color = Am.OnDark,
                        fontSize = if (rail) 12.5.sp else 11.5.sp,
                    )
                }
            }
        }
        if (sliceLabel == null) {
            Text(
                stringResource(R.string.selective_fill_pick_letter_hint),
                color = Am.Caption,
                fontSize = 11.5.sp,
                lineHeight = 14.sp,
            )
        }
    }
}

@Composable
private fun InlineSlotColorControls(
    state: EditorState,
    layer: Layer,
    effectIndex: Int,
    slot: SelectiveFillSlot,
    slotLabel: String,
    colorArgb: Int,
    keyed: Boolean,
    enabled: Boolean,
    onSelectKeyTarget: () -> Unit,
    onColorChange: (Int, Boolean) -> Unit,
) {
    val rail = LocalRail.current
    var held by remember(slot.id) { mutableStateOf<Hsva?>(null) }
    val hsva = held?.takeIf { it.toArgb() == colorArgb } ?: Hsva.from(colorArgb)
    val param = remember(slot.id, slotLabel, colorArgb) { slotColorParam(slot, slotLabel, colorArgb) }
    fun applyHsva(next: Hsva, drag: Boolean) {
        held = next
        onColorChange(next.toArgb(), drag)
    }
    Column(
        Modifier
            .fillMaxWidth()
            .padding(top = 6.dp),
        verticalArrangement = Arrangement.spacedBy(6.dp),
    ) {
        EffectColor(
            state = state,
            layerId = layer.id,
            effectIndex = effectIndex,
            keying = false,
            param = param,
            raw = formatColor(colorArgb),
            enabled = enabled,
            active = true,
            keyed = keyed,
            select = onSelectKeyTarget,
        ) { hexText, gesture ->
            val parsed = app.absentmotion.model.parseColor(hexText) ?: colorArgb
            onColorChange(parsed, gesture)
        }

        Row(
            Modifier
                .fillMaxWidth()
                .padding(horizontal = if (rail) 8.dp else 4.dp),
            horizontalArrangement = Arrangement.spacedBy(5.dp),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            QuickSlotPalette.forEach { swatch ->
                val active = (colorArgb and 0xFFFFFF) == (swatch and 0xFFFFFF)
                Box(
                    Modifier
                        .weight(1f)
                        .height(22.dp)
                        .clip(RoundedCornerShape(4.dp))
                        .background(Color(swatch))
                        .border(if (active) 1.5.dp else 0.5.dp, if (active) Am.Accent else Color.White.copy(alpha = 0.25f), RoundedCornerShape(4.dp))
                        .clickable(enabled = enabled) {
                            onSelectKeyTarget()
                            val keepAlpha = colorArgb and 0xFF000000.toInt()
                            val combined = if (keepAlpha == 0) swatch else keepAlpha or (swatch and 0xFFFFFF)
                            held = null
                            onColorChange(combined, false)
                        },
                )
            }
        }

        InlineColorBar(
            label = stringResource(R.string.selective_fill_hue),
            fraction = (hsva.h / 360f).coerceIn(0f, 1f),
            brush = Brush.horizontalGradient(
                List(7) { idx -> Color(app.absentmotion.platform.Color.HSVToColor(floatArrayOf(idx * 60f % 360f, 1f, 1f))) },
            ),
            enabled = enabled,
            onEnd = { state.endGesture() },
        ) { f ->
            onSelectKeyTarget()
            applyHsva(hsva.copy(h = (f * 360f).coerceIn(0f, 359.9f)), true)
        }

        InlineColorBar(
            label = stringResource(R.string.selective_fill_sat),
            fraction = hsva.s.coerceIn(0f, 1f),
            brush = Brush.horizontalGradient(
                listOf(
                    Color(app.absentmotion.platform.Color.HSVToColor(floatArrayOf(hsva.h % 360f, 0f, hsva.v))),
                    Color(app.absentmotion.platform.Color.HSVToColor(floatArrayOf(hsva.h % 360f, 1f, hsva.v))),
                ),
            ),
            enabled = enabled,
            onEnd = { state.endGesture() },
        ) { f ->
            onSelectKeyTarget()
            applyHsva(hsva.copy(s = f), true)
        }

        InlineColorBar(
            label = stringResource(R.string.selective_fill_bri),
            fraction = hsva.v.coerceIn(0f, 1f),
            brush = Brush.horizontalGradient(
                listOf(
                    Color.Black,
                    Color(app.absentmotion.platform.Color.HSVToColor(floatArrayOf(hsva.h % 360f, hsva.s, 1f))),
                ),
            ),
            enabled = enabled,
            onEnd = { state.endGesture() },
        ) { f ->
            onSelectKeyTarget()
            applyHsva(hsva.copy(v = f), true)
        }

        InlineColorBar(
            label = stringResource(R.string.selective_fill_alpha),
            fraction = hsva.a.coerceIn(0f, 1f),
            brush = Brush.horizontalGradient(
                listOf(hsva.opaque().copy(alpha = 0f), hsva.opaque()),
            ),
            enabled = enabled,
            onEnd = { state.endGesture() },
        ) { f ->
            onSelectKeyTarget()
            applyHsva(hsva.copy(a = f), true)
        }
    }
}

@Composable
private fun InlineColorBar(
    label: String,
    fraction: Float,
    brush: Brush,
    enabled: Boolean,
    onEnd: () -> Unit,
    onFraction: (Float) -> Unit,
) {
    val latestFraction by rememberUpdatedState(onFraction)
    val latestEnd by rememberUpdatedState(onEnd)
    Row(
        Modifier
            .fillMaxWidth()
            .height(24.dp)
            .padding(horizontal = 6.dp),
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(8.dp),
    ) {
        Text(label, Modifier.width(38.dp), color = Am.Caption, fontSize = 11.sp, maxLines = 1)
        Box(
            Modifier
                .weight(1f)
                .height(16.dp)
                .clip(RoundedCornerShape(8.dp))
                .pointerInput(enabled) {
                    if (!enabled) return@pointerInput
                    awaitEachGesture {
                        val down = awaitFirstDown(requireUnconsumed = false)
                        down.consume()
                        val w = size.width.toFloat().coerceAtLeast(1f)
                        latestFraction((down.position.x / w).coerceIn(0f, 1f))
                        try {
                            drag(down.id) { change ->
                                change.consume()
                                latestFraction((change.position.x / w).coerceIn(0f, 1f))
                            }
                        } finally {
                            latestEnd()
                        }
                    }
                },
        ) {
            Canvas(Modifier.fillMaxSize()) {
                val r = CornerRadius(size.height / 2f, size.height / 2f)
                drawRoundRect(Color(0xFF4A4A4F), cornerRadius = r)
                drawRoundRect(brush, cornerRadius = r)
                val x = (fraction.coerceIn(0f, 1f) * size.width).coerceIn(6.dp.toPx(), (size.width - 6.dp.toPx()).coerceAtLeast(6.dp.toPx()))
                drawCircle(Color.Black.copy(alpha = 0.7f), 6.dp.toPx(), Offset(x, size.height / 2f))
                drawCircle(Color.White, 4.5.dp.toPx(), Offset(x, size.height / 2f))
            }
        }
    }
}

@Composable
private fun SelectiveFillSlotCard(
    state: EditorState,
    layer: Layer,
    effectIndex: Int,
    instance: XmlNode,
    slot: SelectiveFillSlot,
    tokens: TokenizedText,
    colorArgb: Int,
    expanded: Boolean,
    enabled: Boolean,
    onToggleExpand: () -> Unit,
    onSelectKeyTarget: (String) -> Unit,
    onToggleKeyframe: (String) -> Unit,
    onToggleEnabled: () -> Unit,
    onRemove: () -> Unit,
    onColorChange: (Int, Boolean) -> Unit,
) {
    val rail = LocalRail.current
    val label = slotDisplayLabel(slot, tokens)
    val inBounds = remember(slot, tokens) { SelectiveTextFill.isSlotInBounds(slot, tokens) }
    val colorProp = instance.effectProperty(SelectiveTextFill.slotColorPropName(slot.id))
    val isKeyframed = colorProp?.isKeyframed == true
    val onKeyframe = layer.onKeyframe(SelectiveTextFill.slotColorRef(effectIndex, slot.id))
    val toggleDesc = stringResource(R.string.selective_fill_toggle_slot)
    val deleteDesc = stringResource(R.string.selective_fill_delete_slot)
    val kfDesc = stringResource(if (onKeyframe) R.string.a11y_remove_keyframe else R.string.a11y_add_keyframe)

    Column(
        Modifier
            .fillMaxWidth()
            .padding(horizontal = if (rail) 10.dp else 8.dp, vertical = 3.dp)
            .clip(SlotCardShape)
            .background(Color(0x2A000000))
            .then(if (expanded) Modifier.border(1.dp, Am.Accent.copy(alpha = 0.55f), SlotCardShape) else Modifier)
            .alpha(if (enabled) 1f else 0.35f)
            .padding(horizontal = 8.dp, vertical = 6.dp),
    ) {
        Row(
            Modifier.fillMaxWidth(),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(8.dp),
        ) {
            Box(
                Modifier
                    .size(if (rail) 26.dp else 24.dp)
                    .clip(RoundedCornerShape(5.dp))
                    .background(Color(colorArgb))
                    .border(1.dp, Color.White.copy(alpha = 0.45f), RoundedCornerShape(5.dp))
                    .clickable(enabled = enabled) {
                        onSelectKeyTarget(label)
                        onToggleExpand()
                    },
            )
            Column(
                Modifier
                    .weight(1f)
                    .clickable(enabled = enabled) {
                        onSelectKeyTarget(label)
                        onToggleExpand()
                    },
            ) {
                Text(
                    label,
                    color = if (slot.enabled) Am.OnDark else Am.Caption,
                    fontSize = if (rail) 13.5.sp else 12.5.sp,
                    fontWeight = FontWeight.Medium,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis,
                    style = androidx.compose.ui.text.TextStyle().withUiFont(),
                )
                if (!inBounds) {
                    Text(
                        stringResource(R.string.selective_fill_out_of_range),
                        color = Am.Caption,
                        fontSize = 10.5.sp,
                        maxLines = 1,
                    )
                }
            }
            Box(
                Modifier
                    .size(28.dp)
                    .clip(RoundedCornerShape(5.dp))
                    .clickable(enabled = enabled, role = Role.Button) { onToggleKeyframe(label) },
                contentAlignment = Alignment.Center,
            ) {
                Icon(
                    if (onKeyframe) PanelIcons.KeyframeRemove else PanelIcons.Keyframe,
                    kfDesc,
                    Modifier.size(16.dp),
                    tint = if (onKeyframe || isKeyframed) Am.Accent else Am.Caption,
                )
            }
            Box(Modifier.semantics { contentDescription = toggleDesc }) {
                PanelSwitch(slot.enabled) {
                    if (enabled) onToggleEnabled()
                }
            }
            Box(
                Modifier
                    .size(28.dp)
                    .clip(RoundedCornerShape(5.dp))
                    .clickable(enabled = enabled, role = Role.Button) { onRemove() },
                contentAlignment = Alignment.Center,
            ) {
                Icon(ChromeIcons.Trash, deleteDesc, Modifier.size(16.dp), tint = Am.Caption)
            }
        }
        if (expanded) {
            InlineSlotColorControls(
                state = state,
                layer = layer,
                effectIndex = effectIndex,
                slot = slot,
                slotLabel = label,
                colorArgb = colorArgb,
                keyed = isKeyframed,
                enabled = enabled,
                onSelectKeyTarget = { onSelectKeyTarget(label) },
                onColorChange = onColorChange,
            )
        }
    }
}

@Composable
private fun SlotsHeaderRow(count: Int, enabled: Boolean) {
    val rail = LocalRail.current
    Column(
        Modifier
            .fillMaxWidth()
            .padding(top = 4.dp)
            .alpha(if (enabled) 1f else 0.35f),
    ) {
        Box(Modifier.fillMaxWidth().height(1.dp).background(Color(0x40000000)))
        Text(
            stringResource(R.string.selective_fill_slots_header, count),
            Modifier.padding(horizontal = if (rail) 12.dp else 8.dp, vertical = 5.dp),
            color = Am.Caption,
            fontSize = if (rail) 12.sp else 11.sp,
            fontWeight = FontWeight.Medium,
        )
    }
}

@Composable
internal fun SelectiveTextFillSettingsColumn(
    state: EditorState,
    layer: Layer,
    instance: XmlNode,
    definition: EffectDefinition,
    enabled: Boolean,
    active: EffectParam?,
    select: (EffectParam?) -> Unit,
) {
    val index = state.effectIndex
    if (layer.kind != "text") {
        Text(
            stringResource(R.string.selective_fill_text_only),
            Modifier.padding(horizontal = 12.dp, vertical = 10.dp),
            color = Am.Caption,
            fontSize = 12.5.sp,
        )
        return
    }
    val text = layer.content
    val tokens = remember(text) { SelectiveTextFill.tokenize(text) }
    val slots = remember(instance) { SelectiveTextFill.slotsFromEffect(instance) }
    val effectiveColors = remember(instance, layer.t) {
        slots.associate { it.id to SelectiveTextFill.slotColorAt(instance, it, layer.t) }
    }
    var mode by remember(layer.id, index) { mutableStateOf(SelectionMode.WORD) }
    var selectedWordIndex by remember(layer.id, index, text) { mutableStateOf<Int?>(null) }
    var letterAnchor by remember(layer.id, index, text) { mutableStateOf<Int?>(null) }
    var letterFocus by remember(layer.id, index, text) { mutableStateOf<Int?>(null) }
    var expandedSlotId by remember(layer.id, index) { mutableStateOf<String?>(null) }

    CompositionLocalProvider(LocalRowCut provides 0.dp) {
        SelectiveTextFillModeBar(mode, enabled) { next ->
            mode = next
        }
        if (tokens.words.isEmpty()) {
            Text(
                stringResource(R.string.selective_fill_empty_text),
                Modifier.padding(horizontal = 12.dp, vertical = 8.dp),
                color = Am.Caption,
                fontSize = 12.5.sp,
            )
        } else if (mode == SelectionMode.WORD) {
            SelectiveWordSelectorSection(
                tokens = tokens,
                slots = slots,
                effectiveColors = effectiveColors,
                selectedWordIndex = selectedWordIndex,
                enabled = enabled,
                onSelectWord = { wi ->
                    selectedWordIndex = wi
                    slots.lastOrNull { it.mode == SelectionMode.WORD && it.wordIndex == wi }?.let {
                        expandedSlotId = it.id
                    }
                },
                onAddWordSlot = { wi ->
                    val wordText = tokens.words.getOrNull(wi)?.text
                    val defaultColor = nextDefaultSlotColor(slots.size)
                    val newId = SelectiveTextFill.newSlotId(slots)
                    editSelectiveFill(state, layer, index, instance) { node, _ ->
                        node.addWordSlot(wi, defaultColor, cachedLabel = wordText, id = newId)
                    }
                    expandedSlotId = newId
                },
            )
        } else {
            SelectiveLetterSelectorSection(
                tokens = tokens,
                slots = slots,
                effectiveColors = effectiveColors,
                anchorGrapheme = letterAnchor,
                focusGrapheme = letterFocus,
                enabled = enabled,
                onTapGrapheme = { g ->
                    if (letterAnchor == null || letterFocus != letterAnchor) {
                        letterAnchor = g
                        letterFocus = g
                    } else {
                        letterFocus = g
                    }
                },
                onClearSelection = {
                    letterAnchor = null
                    letterFocus = null
                },
                onAddLetterSlot = { lo, hi ->
                    val label = if (lo < hi && hi <= tokens.graphemes.size) {
                        tokens.graphemes.subList(lo, hi).joinToString("") { it.text }
                    } else null
                    val defaultColor = nextDefaultSlotColor(slots.size)
                    val newId = SelectiveTextFill.newSlotId(slots)
                    editSelectiveFill(state, layer, index, instance) { node, _ ->
                        node.addLetterSlot(lo, hi, defaultColor, cachedLabel = label, id = newId)
                    }
                    expandedSlotId = newId
                    letterAnchor = null
                    letterFocus = null
                },
            )
        }

        SlotsHeaderRow(slots.size, enabled)
        if (slots.isEmpty()) {
            Text(
                stringResource(R.string.selective_fill_empty_slots),
                Modifier.padding(horizontal = 12.dp, vertical = 10.dp),
                color = Am.Caption,
                fontSize = 12.5.sp,
                lineHeight = 16.sp,
            )
        } else {
            slots.forEach { slot ->
                key(slot.id) {
                    val colorArgb = effectiveColors[slot.id] ?: slot.colorArgb
                    SelectiveFillSlotCard(
                        state = state,
                        layer = layer,
                        effectIndex = index,
                        instance = instance,
                        slot = slot,
                        tokens = tokens,
                        colorArgb = colorArgb,
                        expanded = expandedSlotId == slot.id,
                        enabled = enabled,
                        onToggleExpand = {
                            expandedSlotId = if (expandedSlotId == slot.id) null else slot.id
                        },
                        onSelectKeyTarget = { lbl ->
                            select(slotColorParam(slot, lbl, colorArgb))
                        },
                        onToggleKeyframe = { lbl ->
                            select(slotColorParam(slot, lbl, colorArgb))
                            val ref = SelectiveTextFill.slotColorRef(index, slot.id)
                            state.editSelected { cur ->
                                val liveColor = cur.effects.getOrNull(index)?.let { eff ->
                                    SelectiveTextFill.slotColorAt(eff, slot, cur.t)
                                } ?: colorArgb
                                val withProp = if (cur.element(ref) != null) cur else cur.withEffect(index) { eff ->
                                    eff.withEffectProperty(ref.name, "color", formatColor(liveColor), cur.t, cur.snap)
                                }
                                withProp.withKeyframeToggled(ref, formatColor(liveColor))
                            }
                        },
                        onToggleEnabled = {
                            editSelectiveFill(state, layer, index, instance) { node, _ ->
                                node.setSelectiveSlotEnabled(slot.id, !slot.enabled)
                            }
                        },
                        onRemove = {
                            if (expandedSlotId == slot.id) expandedSlotId = null
                            if (active?.id == SelectiveTextFill.slotColorPropName(slot.id)) select(null)
                            editSelectiveFill(state, layer, index, instance) { node, _ ->
                                node.removeSelectiveSlot(slot.id)
                            }
                        },
                        onColorChange = { nextColor, drag ->
                            editSelectiveFill(
                                state,
                                layer,
                                index,
                                instance,
                                gestureKey = if (drag) "selective-fill-$index-${slot.id}" else null,
                            ) { node, cur ->
                                node.updateSelectiveSlotColor(slot.id, nextColor, cur.t, cur.snap)
                            }
                        },
                    )
                }
            }
        }
    }
}

internal fun LazyListScope.selectiveTextFillSettingsItems(
    state: EditorState,
    layer: Layer,
    instance: XmlNode,
    definition: EffectDefinition,
    enabled: Boolean,
    active: EffectParam?,
    select: (EffectParam?) -> Unit,
) {
    if (layer.kind != "text") {
        item(key = "selective_fill:text_only") {
            Text(
                stringResource(R.string.selective_fill_text_only),
                Modifier.padding(horizontal = 12.dp, vertical = 10.dp),
                color = Am.Caption,
                fontSize = 12.5.sp,
            )
        }
        return
    }
    item(key = "selective_fill:panel") {
        SelectiveTextFillSettingsColumn(
            state = state,
            layer = layer,
            instance = instance,
            definition = definition,
            enabled = enabled,
            active = active,
            select = select,
        )
    }
}
