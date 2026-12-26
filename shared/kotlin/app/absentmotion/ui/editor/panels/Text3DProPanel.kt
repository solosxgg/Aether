package app.absentmotion.ui.editor.panels

import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.lazy.LazyListScope
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.key
import androidx.compose.runtime.remember
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.alpha
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import app.absentmotion.editor.EditorState
import app.absentmotion.effects.EffectDefinition
import app.absentmotion.effects.EffectParam
import app.absentmotion.model.Layer
import app.absentmotion.model.XmlNode
import app.absentmotion.model.effects
import app.absentmotion.model.finiteFloat
import app.absentmotion.model.formatColor
import app.absentmotion.model.formatFloats
import app.absentmotion.model.withEffect
import app.absentmotion.model.withEffectProperty
import app.absentmotion.ui.editor.LocalRail
import app.absentmotion.ui.theme.Am
import kotlin.math.roundToInt

private data class Text3DMaterialMeta(val index: Int, val label: String, val swatchArgb: Int)

private val Text3DMaterials = listOf(
    Text3DMaterialMeta(0, "Gold Neon", 0xFFFFD24A.toInt()),
    Text3DMaterialMeta(1, "Emerald Neon", 0xFF19F068.toInt()),
    Text3DMaterialMeta(2, "Cyber Cyan", 0xFF1CE8FF.toInt()),
    Text3DMaterialMeta(3, "Ruby Neon", 0xFFFF2B4A.toInt()),
    Text3DMaterialMeta(4, "Chrome Silver", 0xFFD4DEE8.toInt()),
    Text3DMaterialMeta(5, "Royal Gold Metal", 0xFFE8B432.toInt()),
    Text3DMaterialMeta(6, "Purple Vapor", 0xFFD13BFF.toInt()),
    Text3DMaterialMeta(7, "Matte Cinema", 0xFFD2D8E2.toInt()),
)

private val ChipShape3D = RoundedCornerShape(14.dp)
private val PillShape3D = RoundedCornerShape(6.dp)

private val ColorParamIds3D = listOf("autoColor", "mainColor")
private val GeometryParamIds3D = listOf("depth", "perspective", "rotateX", "rotateY", "rotateZ")
private val SurfaceParamIds3D = listOf("bevelGloss", "sideShading", "lightAngle", "glowBloom")
private val MotionParamIds3D = listOf("motionScope", "letterStagger", "motionSpeed", "letterSpread")
private val SingleLetterParamIds3D = listOf("letterMoveX", "letterMoveY", "letterMoveZ", "letterTilt")

private data class Text3DProGroups(
    val colorParams: List<EffectParam>,
    val geometryParams: List<EffectParam>,
    val surfaceParams: List<EffectParam>,
    val motionParams: List<EffectParam>,
    val singleLetterParams: List<EffectParam>,
    val targetLetterParam: EffectParam?,
    val motionParam: EffectParam?,
)

private fun paramInt3D(definition: EffectDefinition, instance: XmlNode, layer: Layer, id: String, fallback: Int): Int {
    val param = definition.params.firstOrNull { it.id == id } ?: return fallback
    return (effectParamRaw(instance, layer, param).finiteFloat() ?: fallback.toFloat()).roundToInt()
}

private fun paramBool3D(definition: EffectDefinition, instance: XmlNode, layer: Layer, id: String, fallback: Boolean): Boolean {
    val param = definition.params.firstOrNull { it.id == id } ?: return fallback
    return effectParamRaw(instance, layer, param) == "true"
}

private fun buildText3DProGroups(definition: EffectDefinition, instance: XmlNode, layer: Layer): Text3DProGroups {
    val byId = definition.params.associateBy { it.id }
    val motionVal = paramInt3D(definition, instance, layer, "motion", 0).coerceIn(0, 6)
    val scopeVal = paramInt3D(definition, instance, layer, "motionScope", 0).coerceIn(0, 1)
    val targetVal = paramInt3D(definition, instance, layer, "targetLetter", 0).coerceIn(0, 20)

    fun showMotionParam(id: String): Boolean = when (id) {
        "letterStagger" -> motionVal != 0 && scopeVal == 0
        "motionSpeed" -> motionVal != 0
        else -> true
    }

    return Text3DProGroups(
        colorParams = ColorParamIds3D.mapNotNull { byId[it] },
        geometryParams = GeometryParamIds3D.mapNotNull { byId[it] },
        surfaceParams = SurfaceParamIds3D.mapNotNull { byId[it] },
        motionParams = MotionParamIds3D.mapNotNull { id -> byId[id]?.takeIf { showMotionParam(id) } },
        singleLetterParams = if (targetVal > 0) SingleLetterParamIds3D.mapNotNull { byId[it] } else emptyList(),
        targetLetterParam = byId["targetLetter"],
        motionParam = byId["motion"],
    )
}

private fun selectText3DMaterial(
    state: EditorState,
    layer: Layer,
    index: Int,
    instance: XmlNode,
    definition: EffectDefinition,
    item: Text3DMaterialMeta,
) {
    if (state.selectedId != layer.id || state.effectIndex != index || state.selected?.effects?.getOrNull(index)?.get("id") != instance["id"]) return
    val matParam = definition.params.firstOrNull { it.id == "material" } ?: return
    val autoParam = definition.params.firstOrNull { it.id == "autoColor" }
    val colorParam = definition.params.firstOrNull { it.id == "mainColor" }
    state.editSelected { current ->
        current.withEffect(index) { node ->
            var updated = node.withEffectProperty(
                matParam.id,
                matParam.type,
                formatFloats(floatArrayOf(item.index.toFloat())),
                current.t,
                current.snap,
            )
            if (autoParam != null) {
                updated = updated.withEffectProperty(
                    autoParam.id,
                    autoParam.type,
                    "false",
                    current.t,
                    current.snap,
                )
            }
            if (colorParam != null) {
                updated = updated.withEffectProperty(
                    colorParam.id,
                    colorParam.type,
                    formatColor(item.swatchArgb),
                    current.t,
                    current.snap,
                )
            }
            updated
        }
    }
}

private fun resetSingleLetterOffsets(
    state: EditorState,
    layer: Layer,
    index: Int,
    instance: XmlNode,
    definition: EffectDefinition,
) {
    if (state.selectedId != layer.id || state.effectIndex != index || state.selected?.effects?.getOrNull(index)?.get("id") != instance["id"]) return
    val params = SingleLetterParamIds3D.mapNotNull { id -> definition.params.firstOrNull { it.id == id } }
    if (params.isEmpty()) return
    state.editSelected { current ->
        current.withEffect(index) { node ->
            params.fold(node) { acc, param ->
                acc.withEffectProperty(param.id, param.type, formatFloats(floatArrayOf(0f)), current.t, current.snap)
            }
        }
    }
}

@Composable
private fun Text3DSectionHeader(title: String, enabled: Boolean) {
    val rail = LocalRail.current
    Column(Modifier.fillMaxWidth().padding(top = 4.dp).alpha(if (enabled) 1f else 0.35f)) {
        Box(Modifier.fillMaxWidth().height(1.dp).background(Color(0x40000000)))
        Text(
            title,
            Modifier.padding(horizontal = if (rail) 12.dp else 8.dp, vertical = 5.dp),
            color = Am.Caption,
            fontSize = if (rail) 12.sp else 11.sp,
            fontWeight = FontWeight.Medium,
        )
    }
}

@Composable
private fun Text3DMaterialGrid(
    state: EditorState,
    layer: Layer,
    instance: XmlNode,
    definition: EffectDefinition,
    enabled: Boolean,
) {
    val index = state.effectIndex
    val rail = LocalRail.current
    val currentMaterial = paramInt3D(definition, instance, layer, "material", 0).coerceIn(0, 7)
    val autoColorOn = paramBool3D(definition, instance, layer, "autoColor", false)
    val matOptions = remember(definition) { definition.params.firstOrNull { it.id == "material" }?.options.orEmpty() }

    Column(
        Modifier
            .fillMaxWidth()
            .padding(horizontal = if (rail) 10.dp else 6.dp, vertical = 6.dp)
            .alpha(if (enabled) 1f else 0.35f),
        verticalArrangement = Arrangement.spacedBy(5.dp),
    ) {
        Text3DMaterials.chunked(2).forEach { pair ->
            Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(5.dp)) {
                pair.forEach { item ->
                    val selected = !autoColorOn && item.index == currentMaterial
                    val label = matOptions.getOrElse(item.index) { item.label }
                    Row(
                        Modifier
                            .weight(1f)
                            .height(if (rail) 35.dp else 31.dp)
                            .clip(PillShape3D)
                            .background(if (selected) PanelDark else Am.FieldHi.copy(alpha = 0.35f))
                            .then(if (selected) Modifier.border(1.dp, Am.Accent, PillShape3D) else Modifier)
                            .clickable(enabled = enabled) {
                                selectText3DMaterial(state, layer, index, instance, definition, item)
                            }
                            .padding(horizontal = 8.dp),
                        verticalAlignment = Alignment.CenterVertically,
                        horizontalArrangement = Arrangement.spacedBy(7.dp),
                    ) {
                        Box(
                            Modifier
                                .size(if (rail) 11.dp else 9.dp)
                                .clip(CircleShape)
                                .background(Color(item.swatchArgb))
                        )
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
            }
        }
    }
}

@Composable
private fun Text3DMotionStrip(
    state: EditorState,
    layer: Layer,
    instance: XmlNode,
    definition: EffectDefinition,
    motionParam: EffectParam,
    enabled: Boolean,
    select: (EffectParam?) -> Unit,
) {
    val index = state.effectIndex
    val rail = LocalRail.current
    val currentMotion = paramInt3D(definition, instance, layer, "motion", 0).coerceIn(0, 6)
    val options = motionParam.options

    Row(
        Modifier
            .fillMaxWidth()
            .padding(horizontal = if (rail) 10.dp else 6.dp, vertical = 4.dp)
            .horizontalScroll(rememberScrollState())
            .alpha(if (enabled) 1f else 0.35f),
        horizontalArrangement = Arrangement.spacedBy(5.dp),
    ) {
        options.forEachIndexed { idx, label ->
            val selected = currentMotion == idx
            Box(
                Modifier
                    .height(if (rail) 31.dp else 27.dp)
                    .clip(ChipShape3D)
                    .background(if (selected) PanelDark else Am.FieldHi.copy(alpha = 0.35f))
                    .then(if (selected) Modifier.border(1.dp, Am.Accent, ChipShape3D) else Modifier)
                    .clickable(enabled = enabled) {
                        applyEffectParam(state, layer, index, instance, select, motionParam, formatFloats(floatArrayOf(idx.toFloat())), false)
                    }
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
}

@Composable
private fun SingleLetterSelectorRow(
    state: EditorState,
    layer: Layer,
    instance: XmlNode,
    definition: EffectDefinition,
    targetParam: EffectParam,
    enabled: Boolean,
    select: (EffectParam?) -> Unit,
) {
    val index = state.effectIndex
    val rail = LocalRail.current
    val targetVal = paramInt3D(definition, instance, layer, "targetLetter", 0).coerceIn(0, 20)

    fun setTarget(next: Int) {
        val clamped = next.coerceIn(0, 20)
        applyEffectParam(state, layer, index, instance, select, targetParam, formatFloats(floatArrayOf(clamped.toFloat())), false)
    }

    Row(
        Modifier
            .fillMaxWidth()
            .height(if (rail) 44.dp else 38.dp)
            .padding(horizontal = if (rail) 12.dp else 8.dp)
            .alpha(if (enabled) 1f else 0.35f),
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(6.dp),
    ) {
        Text(
            "Target Letter",
            Modifier.weight(1f),
            color = Am.OnDark,
            fontSize = if (rail) 14.sp else 13.sp,
            maxLines = 1,
            overflow = TextOverflow.Ellipsis,
        )
        Row(
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(4.dp),
        ) {
            Box(
                Modifier
                    .size(if (rail) 30.dp else 26.dp)
                    .clip(PillShape3D)
                    .background(Am.FieldHi.copy(alpha = 0.45f))
                    .clickable(enabled = enabled && targetVal > 0) { setTarget(targetVal - 1) },
                contentAlignment = Alignment.Center,
            ) {
                Text("-", color = if (targetVal > 0) Am.OnDark else Am.Caption, fontSize = 15.sp, fontWeight = FontWeight.Bold)
            }
            Box(
                Modifier
                    .width(if (rail) 84.dp else 76.dp)
                    .height(if (rail) 30.dp else 26.dp)
                    .clip(PillShape3D)
                    .background(if (targetVal > 0) PanelDark else Am.FieldHi.copy(alpha = 0.35f))
                    .then(if (targetVal > 0) Modifier.border(1.dp, Am.Accent, PillShape3D) else Modifier)
                    .clickable(enabled = enabled) { setTarget(if (targetVal > 0) 0 else 1) },
                contentAlignment = Alignment.Center,
            ) {
                Text(
                    if (targetVal == 0) "Off" else "Letter #$targetVal",
                    color = if (targetVal > 0) Am.Accent else Am.OnDark,
                    fontSize = if (rail) 12.sp else 11.sp,
                    fontWeight = FontWeight.Medium,
                    textAlign = TextAlign.Center,
                    maxLines = 1,
                )
            }
            Box(
                Modifier
                    .size(if (rail) 30.dp else 26.dp)
                    .clip(PillShape3D)
                    .background(Am.FieldHi.copy(alpha = 0.45f))
                    .clickable(enabled = enabled && targetVal < 20) { setTarget(targetVal + 1) },
                contentAlignment = Alignment.Center,
            ) {
                Text("+", color = if (targetVal < 20) Am.OnDark else Am.Caption, fontSize = 15.sp, fontWeight = FontWeight.Bold)
            }
            if (targetVal > 0) {
                Box(
                    Modifier
                        .height(if (rail) 30.dp else 26.dp)
                        .clip(PillShape3D)
                        .background(Am.FieldHi.copy(alpha = 0.45f))
                        .clickable(enabled = enabled) { resetSingleLetterOffsets(state, layer, index, instance, definition) }
                        .padding(horizontal = 8.dp),
                    contentAlignment = Alignment.Center,
                ) {
                    Text("Reset Letter", color = Am.OnDark, fontSize = if (rail) 11.sp else 10.sp, maxLines = 1)
                }
            }
        }
    }
}

@Composable
private fun Text3DParamRow(
    state: EditorState,
    layer: Layer,
    instance: XmlNode,
    definition: EffectDefinition,
    param: EffectParam,
    enabled: Boolean,
    active: EffectParam?,
    select: (EffectParam?) -> Unit,
) {
    val index = state.effectIndex
    EffectRow(state, layer, instance, definition, param, effectParamRaw(instance, layer, param), enabled, active, select) { p, text, gesture ->
        applyEffectParam(state, layer, index, instance, select, p, text, gesture)
    }
}

@Composable
internal fun Text3DProSettingsColumn(
    state: EditorState,
    layer: Layer,
    instance: XmlNode,
    definition: EffectDefinition,
    enabled: Boolean,
    active: EffectParam?,
    select: (EffectParam?) -> Unit,
) {
    val groups = buildText3DProGroups(definition, instance, layer)

    CompositionLocalProvider(LocalRowCut provides 0.dp) {
        Text3DMaterialGrid(state, layer, instance, definition, enabled)
        groups.colorParams.forEach { param ->
            key(param.id) { Text3DParamRow(state, layer, instance, definition, param, enabled, active, select) }
        }
        Text3DSectionHeader("3D Geometry", enabled)
        groups.geometryParams.forEach { param ->
            key(param.id) { Text3DParamRow(state, layer, instance, definition, param, enabled, active, select) }
        }
        Text3DSectionHeader("Surface & Glow", enabled)
        groups.surfaceParams.forEach { param ->
            key(param.id) { Text3DParamRow(state, layer, instance, definition, param, enabled, active, select) }
        }
        Text3DSectionHeader("3D Motion & Per-Letter", enabled)
        groups.motionParam?.let { motionParam ->
            Text3DMotionStrip(state, layer, instance, definition, motionParam, enabled, select)
        }
        groups.motionParams.forEach { param ->
            key(param.id) { Text3DParamRow(state, layer, instance, definition, param, enabled, active, select) }
        }
        Text3DSectionHeader("Single Letter Move", enabled)
        groups.targetLetterParam?.let { targetParam ->
            SingleLetterSelectorRow(state, layer, instance, definition, targetParam, enabled, select)
        }
        groups.singleLetterParams.forEach { param ->
            key(param.id) { Text3DParamRow(state, layer, instance, definition, param, enabled, active, select) }
        }
    }
}

internal fun LazyListScope.text3DProSettingsItems(
    state: EditorState,
    layer: Layer,
    instance: XmlNode,
    definition: EffectDefinition,
    enabled: Boolean,
    active: EffectParam?,
    select: (EffectParam?) -> Unit,
) {
    val groups = buildText3DProGroups(definition, instance, layer)

    fun emitParam(param: EffectParam) {
        item(key = param.id) {
            CompositionLocalProvider(LocalRowCut provides 0.dp) {
                Text3DParamRow(state, layer, instance, definition, param, enabled, active, select)
            }
        }
    }

    item(key = "text3dpro:materials") {
        Text3DMaterialGrid(state, layer, instance, definition, enabled)
    }
    groups.colorParams.forEach(::emitParam)
    item(key = "text3dpro:geometry-header") { Text3DSectionHeader("3D Geometry", enabled) }
    groups.geometryParams.forEach(::emitParam)
    item(key = "text3dpro:surface-header") { Text3DSectionHeader("Surface & Glow", enabled) }
    groups.surfaceParams.forEach(::emitParam)
    item(key = "text3dpro:motion-header") { Text3DSectionHeader("3D Motion & Per-Letter", enabled) }
    groups.motionParam?.let { motionParam ->
        item(key = "text3dpro:motion-strip") {
            Text3DMotionStrip(state, layer, instance, definition, motionParam, enabled, select)
        }
    }
    groups.motionParams.forEach(::emitParam)
    item(key = "text3dpro:single-header") { Text3DSectionHeader("Single Letter Move", enabled) }
    groups.targetLetterParam?.let { targetParam ->
        item(key = "text3dpro:single-selector") {
            SingleLetterSelectorRow(state, layer, instance, definition, targetParam, enabled, select)
        }
    }
    groups.singleLetterParams.forEach(::emitParam)
}
