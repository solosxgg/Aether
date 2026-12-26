package app.absentmotion.ui.editor.panels

import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.lazy.LazyListScope
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.getValue
import androidx.compose.runtime.key
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.alpha
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import app.absentmotion.editor.EditorState
import app.absentmotion.effects.EffectDefinition
import app.absentmotion.effects.EffectParam
import app.absentmotion.model.Layer
import app.absentmotion.model.XmlNode
import app.absentmotion.model.effectProperty
import app.absentmotion.model.effects
import app.absentmotion.model.finiteFloat
import app.absentmotion.model.formatFloats
import app.absentmotion.model.valueAt
import app.absentmotion.model.withEffect
import app.absentmotion.model.withEffectProperty
import app.absentmotion.ui.editor.LocalRail
import app.absentmotion.ui.theme.Am
import kotlin.math.roundToInt

private data class TextPresetMeta(val index: Int, val label: String, val category: Int)

private val TextPresetCategories = listOf("All", "Blur & Lyric", "Wave", "Beat & Caption")

private val TextPresetItems = listOf(
    TextPresetMeta(0, "Blur Focus", 1),
    TextPresetMeta(1, "Blur Rise", 1),
    TextPresetMeta(2, "Masked Rise", 1),
    TextPresetMeta(3, "Soft Subtitle Blur", 1),
    TextPresetMeta(4, "Depth Focus Pull", 1),
    TextPresetMeta(5, "Cinematic Tracking", 1),
    TextPresetMeta(6, "Wave Path Reveal", 2),
    TextPresetMeta(7, "Arc Curve Reveal", 2),
    TextPresetMeta(8, "Float Wave", 2),
    TextPresetMeta(9, "Glow Flash Pop", 3),
    TextPresetMeta(10, "Whip Motion Blur", 3),
    TextPresetMeta(11, "3D Flip Rise", 3),
    TextPresetMeta(12, "Drop Bounce", 3),
    TextPresetMeta(13, "Neon Flicker", 3),
    TextPresetMeta(14, "Karaoke Highlight", 3),
    TextPresetMeta(15, "Typewriter", 3),
)

private val ChipShape = RoundedCornerShape(14.dp)
private val PillShape = RoundedCornerShape(6.dp)
private val AutoLoopByEffect = HashMap<String, Boolean>()

private val CoreParamIds = listOf(
    "phase",
    "splitBy",
    "order",
    "inDuration",
    "outDuration",
    "stagger",
    "intensity",
    "blurAmount",
    "glowAmount",
    "glowColor",
    "speed",
)

private val AccentParamIds = listOf(
    "accentMode",
    "accentColor",
    "accentWordIndex",
)

private data class TextPresetParamGroups(
    val core: List<EffectParam>,
    val accent: List<EffectParam>,
)

private fun paramInt(definition: EffectDefinition, instance: XmlNode, layer: Layer, id: String, fallback: Int): Int {
    val param = definition.params.firstOrNull { it.id == id } ?: return fallback
    return (effectParamRaw(instance, layer, param).finiteFloat() ?: fallback.toFloat()).roundToInt()
}

private fun visibleTextPresetParams(definition: EffectDefinition, instance: XmlNode, layer: Layer): TextPresetParamGroups {
    val byId = definition.params.associateBy { it.id }
    val presetVal = paramInt(definition, instance, layer, "preset", 0).coerceIn(0, 15)
    val phaseVal = paramInt(definition, instance, layer, "phase", 0).coerceIn(0, 3)
    val accentVal = paramInt(definition, instance, layer, "accentMode", 0).coerceIn(0, 4)

    fun showParam(id: String): Boolean = when (id) {
        "inDuration" -> phaseVal == 0 || phaseVal == 2
        "outDuration" -> phaseVal == 1 || phaseVal == 2
        "speed" -> phaseVal == 3 || presetVal == 6 || presetVal == 8
        "accentColor" -> accentVal != 0 || presetVal == 14
        "accentWordIndex" -> accentVal == 4
        else -> true
    }

    return TextPresetParamGroups(
        core = CoreParamIds.mapNotNull { id -> byId[id]?.takeIf { showParam(id) } },
        accent = AccentParamIds.mapNotNull { id -> byId[id]?.takeIf { showParam(id) } },
    )
}

private fun selectTextPreset(
    state: EditorState,
    layer: Layer,
    index: Int,
    instance: XmlNode,
    definition: EffectDefinition,
    targetPreset: Int,
) {
    if (state.selectedId != layer.id || state.effectIndex != index || state.selected?.effects?.getOrNull(index)?.get("id") != instance["id"]) return
    val presetParam = definition.params.firstOrNull { it.id == "preset" } ?: return
    val phaseParam = definition.params.firstOrNull { it.id == "phase" }
    val currentPhase = (instance.effectProperty("phase")?.valueAt(layer.t)?.finiteFloat() ?: 0f).roundToInt()
    val loopKey = "${layer.id}:$index"
    val wasAutoLoop = AutoLoopByEffect[loopKey] == true
    var nextPhase: Int? = null
    if (targetPreset == 8) {
        if (currentPhase != 3) {
            nextPhase = 3
            if (AutoLoopByEffect.size > 256) AutoLoopByEffect.clear()
            AutoLoopByEffect[loopKey] = true
        }
    } else if (wasAutoLoop && currentPhase == 3) {
        nextPhase = 0
        AutoLoopByEffect.remove(loopKey)
    } else {
        AutoLoopByEffect.remove(loopKey)
    }
    state.editSelected { current ->
        current.withEffect(index) { node ->
            var updated = node.withEffectProperty(
                presetParam.id,
                presetParam.type,
                formatFloats(floatArrayOf(targetPreset.toFloat())),
                current.t,
                current.snap,
            )
            if (phaseParam != null && nextPhase != null) {
                updated = updated.withEffectProperty(
                    phaseParam.id,
                    phaseParam.type,
                    formatFloats(floatArrayOf(nextPhase.toFloat())),
                    current.t,
                    current.snap,
                )
            }
            updated
        }
    }
}

@Composable
private fun TextPresetPicker(
    state: EditorState,
    layer: Layer,
    instance: XmlNode,
    definition: EffectDefinition,
    enabled: Boolean,
) {
    val index = state.effectIndex
    val rail = LocalRail.current
    var category by remember(layer.id, index) { mutableIntStateOf(0) }
    val currentPreset = paramInt(definition, instance, layer, "preset", 0).coerceIn(0, 15)
    val presetOptions = remember(definition) { definition.params.firstOrNull { it.id == "preset" }?.options.orEmpty() }
    val filtered = remember(category) {
        if (category == 0) TextPresetItems else TextPresetItems.filter { it.category == category }
    }

    Column(
        Modifier
            .fillMaxWidth()
            .padding(horizontal = if (rail) 10.dp else 6.dp, vertical = 6.dp)
            .alpha(if (enabled) 1f else 0.35f),
        verticalArrangement = Arrangement.spacedBy(6.dp),
    ) {
        Row(
            Modifier
                .fillMaxWidth()
                .horizontalScroll(rememberScrollState()),
            horizontalArrangement = Arrangement.spacedBy(5.dp),
        ) {
            TextPresetCategories.forEachIndexed { catIndex, label ->
                val selected = category == catIndex
                Box(
                    Modifier
                        .height(if (rail) 30.dp else 26.dp)
                        .clip(ChipShape)
                        .background(if (selected) PanelDark else Am.FieldHi.copy(alpha = 0.35f))
                        .then(if (selected) Modifier.border(1.dp, Am.Accent, ChipShape) else Modifier)
                        .clickable(enabled = enabled) { category = catIndex }
                        .padding(horizontal = 10.dp),
                    contentAlignment = Alignment.Center,
                ) {
                    Text(
                        label,
                        color = if (selected) Am.Accent else Am.OnDark,
                        fontSize = if (rail) 12.sp else 11.sp,
                        fontWeight = if (selected) FontWeight.Medium else FontWeight.Normal,
                        maxLines = 1,
                    )
                }
            }
        }

        Column(verticalArrangement = Arrangement.spacedBy(5.dp)) {
            filtered.chunked(2).forEach { pair ->
                Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(5.dp)) {
                    pair.forEach { item ->
                        val selected = item.index == currentPreset
                        val label = presetOptions.getOrElse(item.index) { item.label }
                        Box(
                            Modifier
                                .weight(1f)
                                .height(if (rail) 35.dp else 31.dp)
                                .clip(PillShape)
                                .background(if (selected) PanelDark else Am.FieldHi.copy(alpha = 0.35f))
                                .then(if (selected) Modifier.border(1.dp, Am.Accent, PillShape) else Modifier)
                                .clickable(enabled = enabled) {
                                    selectTextPreset(state, layer, index, instance, definition, item.index)
                                }
                                .padding(horizontal = 8.dp),
                            contentAlignment = Alignment.CenterStart,
                        ) {
                            Text(
                                label,
                                color = if (selected) Am.Accent else Am.OnDark,
                                fontSize = if (rail) 12.5.sp else 11.5.sp,
                                fontWeight = if (selected) FontWeight.Medium else FontWeight.Normal,
                                maxLines = 1,
                                overflow = TextOverflow.Ellipsis,
                            )
                        }
                    }
                    if (pair.size == 1) Spacer(Modifier.weight(1f))
                }
            }
        }
    }
}

@Composable
private fun AccentWordHeader(enabled: Boolean) {
    val rail = LocalRail.current
    Column(Modifier.fillMaxWidth().padding(top = 4.dp).alpha(if (enabled) 1f else 0.35f)) {
        Box(Modifier.fillMaxWidth().height(1.dp).background(Color(0x40000000)))
        Text(
            "Accent Word",
            Modifier.padding(horizontal = if (rail) 12.dp else 8.dp, vertical = 5.dp),
            color = Am.Caption,
            fontSize = if (rail) 12.sp else 11.sp,
            fontWeight = FontWeight.Medium,
        )
    }
}

@Composable
internal fun TextPresetsSettingsColumn(
    state: EditorState,
    layer: Layer,
    instance: XmlNode,
    definition: EffectDefinition,
    enabled: Boolean,
    active: EffectParam?,
    select: (EffectParam?) -> Unit,
) {
    val index = state.effectIndex
    val loopKey = "${layer.id}:$index"
    val groups = visibleTextPresetParams(definition, instance, layer)

    CompositionLocalProvider(LocalRowCut provides 0.dp) {
        TextPresetPicker(state, layer, instance, definition, enabled)
        groups.core.forEach { param ->
            key(param.id) {
                EffectRow(state, layer, instance, definition, param, effectParamRaw(instance, layer, param), enabled, active, select) { p, text, gesture ->
                    if (p.id == "phase") AutoLoopByEffect.remove(loopKey)
                    applyEffectParam(state, layer, index, instance, select, p, text, gesture)
                }
            }
        }
        AccentWordHeader(enabled)
        groups.accent.forEach { param ->
            key(param.id) {
                EffectRow(state, layer, instance, definition, param, effectParamRaw(instance, layer, param), enabled, active, select) { p, text, gesture ->
                    applyEffectParam(state, layer, index, instance, select, p, text, gesture)
                }
            }
        }
    }
}

internal fun LazyListScope.textPresetsSettingsItems(
    state: EditorState,
    layer: Layer,
    instance: XmlNode,
    definition: EffectDefinition,
    enabled: Boolean,
    active: EffectParam?,
    select: (EffectParam?) -> Unit,
) {
    val index = state.effectIndex
    val loopKey = "${layer.id}:$index"
    val groups = visibleTextPresetParams(definition, instance, layer)

    item(key = "textpresets:picker") {
        TextPresetPicker(state, layer, instance, definition, enabled)
    }
    groups.core.forEach { param ->
        item(key = param.id) {
            CompositionLocalProvider(LocalRowCut provides 0.dp) {
                EffectRow(state, layer, instance, definition, param, effectParamRaw(instance, layer, param), enabled, active, select) { p, text, gesture ->
                    if (p.id == "phase") AutoLoopByEffect.remove(loopKey)
                    applyEffectParam(state, layer, index, instance, select, p, text, gesture)
                }
            }
        }
    }
    item(key = "textpresets:accent-header") {
        AccentWordHeader(enabled)
    }
    groups.accent.forEach { param ->
        item(key = param.id) {
            CompositionLocalProvider(LocalRowCut provides 0.dp) {
                EffectRow(state, layer, instance, definition, param, effectParamRaw(instance, layer, param), enabled, active, select) { p, text, gesture ->
                    applyEffectParam(state, layer, index, instance, select, p, text, gesture)
                }
            }
        }
    }
}
