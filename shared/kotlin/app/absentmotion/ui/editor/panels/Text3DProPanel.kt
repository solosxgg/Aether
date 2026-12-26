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
import androidx.compose.runtime.mutableStateMapOf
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
import app.absentmotion.globalState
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

private data class Text3DMaterialMeta(
    val index: Int,
    val label: String,
    val swatchArgb: Int,
    val bevel2Argb: Int,
    val bevel3Argb: Int,
    val bevel2On: Boolean,
    val bevel3On: Boolean,
    val hollow: Boolean,
    val texture: Int,
    val profile: Int,
    val bevel2Glow: Float,
    val glowBloom: Float,
)

private val Text3DMaterials = listOf(
    Text3DMaterialMeta(0, "Gold Neon", 0xFFFFD24A.toInt(), 0xFFFFEA8A.toInt(), 0xFFFFFFFF.toInt(), true, true, false, 0, 1, 0.75f, 0.85f),
    Text3DMaterialMeta(1, "Emerald Neon", 0xFF19F068.toInt(), 0xFFA6FF5E.toInt(), 0xFFE0FFF0.toInt(), true, true, false, 0, 1, 0.80f, 0.90f),
    Text3DMaterialMeta(2, "Cyber Cyan", 0xFF1CE8FF.toInt(), 0xFFE0FFFF.toInt(), 0xFFFFFFFF.toInt(), true, true, false, 0, 1, 0.85f, 0.95f),
    Text3DMaterialMeta(3, "Ruby Neon", 0xFFFF2B4A.toInt(), 0xFFFF7A90.toInt(), 0xFFFFE4E8.toInt(), true, true, false, 0, 1, 0.80f, 0.90f),
    Text3DMaterialMeta(4, "Chrome Silver", 0xFFD4DEE8.toInt(), 0xFF8C9BA8.toInt(), 0xFFFFFFFF.toInt(), true, true, false, 0, 0, 0.15f, 0.25f),
    Text3DMaterialMeta(5, "Royal Gold Metal", 0xFFE8B432.toInt(), 0xFFB37D14.toInt(), 0xFFFFF6D6.toInt(), true, true, false, 1, 0, 0.20f, 0.35f),
    Text3DMaterialMeta(6, "Carbon + Neon", 0xFF242832.toInt(), 0xFF00F0FF.toInt(), 0xFFDCE8F2.toInt(), true, true, false, 2, 0, 1.10f, 0.85f),
    Text3DMaterialMeta(7, "Hollow Neon Frame", 0xFF20F2FF.toInt(), 0xFFFF2FE0.toInt(), 0xFFFFFFFF.toInt(), true, true, true, 0, 1, 1.00f, 1.15f),
    Text3DMaterialMeta(8, "Stepped Cinema", 0xFFD2D8E2.toInt(), 0xFF4C5668.toInt(), 0xFFFFFFFF.toInt(), true, true, false, 1, 2, 0.15f, 0.20f),
    Text3DMaterialMeta(9, "Purple Vapor", 0xFFD13BFF.toInt(), 0xFFFF7CF5.toInt(), 0xFFFCE6FF.toInt(), true, true, false, 0, 1, 0.85f, 0.95f),
)

private val Text3DTabNames = listOf("Presets", "Geometry", "Multi-Bevel", "Material", "Animate")

private val ChipShape3D = RoundedCornerShape(14.dp)
private val PillShape3D = RoundedCornerShape(6.dp)

private val ColorParamIds3D = listOf("autoColor", "mainColor")
private val GeometryDepthIds3D = listOf("depth", "perspective")
private val GeometryBevelIds3D = listOf("bevelSize", "bevelDepth", "bevelCurve", "expandEdges", "hollowOutline", "outlineWidth", "spikeBuster")
private val Bevel2ParamIds3D = listOf("bevel2Enabled", "bevel2ZOffset", "bevel2Expand", "bevel2Color", "bevel2Glow")
private val Bevel3ParamIds3D = listOf("bevel3Enabled", "bevel3Expand", "bevel3Color")
private val MaterialSurfaceIds3D = listOf("uvScale", "uvOffset", "bevelGloss", "sideShading")
private val MaterialEnvIds3D = listOf("envRotation", "envSweepSpeed", "envIntensity", "glowBloom")
private val OrientationIds3D = listOf("rotateX", "rotateY", "rotateZ")
private val MotionParamIds3D = listOf("motionScope", "letterStagger", "motionSpeed", "multiObjectScatter", "letterSpread")
private val SingleLetterParamIds3D = listOf("letterMoveX", "letterMoveY", "letterMoveZ", "letterTilt")
private val MorphParamIds3D = listOf("morphAuto", "morphProgress")

private object Text3DProTabs {
    private val selected = globalState { mutableStateMapOf<String, Int>() }

    fun tabFor(layerId: Long, index: Int): Int =
        (selected["$layerId:$index"] ?: 0).coerceIn(0, 4)

    fun select(layerId: Long, index: Int, tab: Int) {
        if (selected.size > 128) selected.clear()
        selected["$layerId:$index"] = tab.coerceIn(0, 4)
    }
}

private data class Text3DProGroups(
    val colorParams: List<EffectParam>,
    val geometryDepthParams: List<EffectParam>,
    val bevelProfileParam: EffectParam?,
    val geometryBevelParams: List<EffectParam>,
    val bevel2Params: List<EffectParam>,
    val bevel3Params: List<EffectParam>,
    val surfaceTextureParam: EffectParam?,
    val materialSurfaceParams: List<EffectParam>,
    val materialEnvParams: List<EffectParam>,
    val orientationParams: List<EffectParam>,
    val motionParam: EffectParam?,
    val motionParams: List<EffectParam>,
    val targetLetterParam: EffectParam?,
    val singleLetterParams: List<EffectParam>,
    val deformModeParam: EffectParam?,
    val deformAmountParam: EffectParam?,
    val morphModeParam: EffectParam?,
    val morphParams: List<EffectParam>,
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
    val hollowOn = paramBool3D(definition, instance, layer, "hollowOutline", false)
    val bevel2On = paramBool3D(definition, instance, layer, "bevel2Enabled", true)
    val bevel3On = paramBool3D(definition, instance, layer, "bevel3Enabled", true)
    val motionVal = paramInt3D(definition, instance, layer, "motion", 0).coerceIn(0, 6)
    val scopeVal = paramInt3D(definition, instance, layer, "motionScope", 0).coerceIn(0, 1)
    val targetVal = paramInt3D(definition, instance, layer, "targetLetter", 0).coerceIn(0, 20)
    val deformVal = paramInt3D(definition, instance, layer, "deformMode", 0).coerceIn(0, 4)
    val morphVal = paramInt3D(definition, instance, layer, "morphMode", 0).coerceIn(0, 3)

    fun showMotionParam(id: String): Boolean = when (id) {
        "motionScope" -> motionVal != 0
        "letterStagger" -> motionVal != 0 && scopeVal == 0
        "motionSpeed" -> motionVal != 0
        else -> true
    }

    return Text3DProGroups(
        colorParams = ColorParamIds3D.mapNotNull { byId[it] },
        geometryDepthParams = GeometryDepthIds3D.mapNotNull { byId[it] },
        bevelProfileParam = byId["bevelProfile"],
        geometryBevelParams = GeometryBevelIds3D.mapNotNull { id ->
            byId[id]?.takeIf { id != "outlineWidth" || hollowOn }
        },
        bevel2Params = Bevel2ParamIds3D.mapNotNull { id ->
            byId[id]?.takeIf { id == "bevel2Enabled" || bevel2On }
        },
        bevel3Params = Bevel3ParamIds3D.mapNotNull { id ->
            byId[id]?.takeIf { id == "bevel3Enabled" || bevel3On }
        },
        surfaceTextureParam = byId["surfaceTexture"],
        materialSurfaceParams = MaterialSurfaceIds3D.mapNotNull { byId[it] },
        materialEnvParams = MaterialEnvIds3D.mapNotNull { byId[it] },
        orientationParams = OrientationIds3D.mapNotNull { byId[it] },
        motionParam = byId["motion"],
        motionParams = MotionParamIds3D.mapNotNull { id -> byId[id]?.takeIf { showMotionParam(id) } },
        targetLetterParam = byId["targetLetter"],
        singleLetterParams = if (targetVal > 0) SingleLetterParamIds3D.mapNotNull { byId[it] } else emptyList(),
        deformModeParam = byId["deformMode"],
        deformAmountParam = if (deformVal != 0) byId["deformAmount"] else null,
        morphModeParam = byId["morphMode"],
        morphParams = if (morphVal != 0) MorphParamIds3D.mapNotNull { byId[it] } else emptyList(),
    )
}

private fun applyFloatProp3D(
    node: XmlNode,
    definition: EffectDefinition,
    id: String,
    value: Float,
    t: Float,
    snap: ClosedFloatingPointRange<Float>,
): XmlNode {
    val p = definition.params.firstOrNull { it.id == id } ?: return node
    return node.withEffectProperty(
        name = p.id,
        type = p.type,
        value = formatFloats(floatArrayOf(value)),
        t = t,
        snap = snap,
    )
}

private fun applyTextProp3D(
    node: XmlNode,
    definition: EffectDefinition,
    id: String,
    value: String,
    t: Float,
    snap: ClosedFloatingPointRange<Float>,
): XmlNode {
    val p = definition.params.firstOrNull { it.id == id } ?: return node
    return node.withEffectProperty(
        name = p.id,
        type = p.type,
        value = value,
        t = t,
        snap = snap,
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
    state.editSelected { current ->
        current.withEffect(index) { node ->
            var updated = applyFloatProp3D(node, definition, "material", item.index.toFloat(), current.t, current.snap)
            updated = applyTextProp3D(updated, definition, "autoColor", "false", current.t, current.snap)
            updated = applyTextProp3D(updated, definition, "mainColor", formatColor(item.swatchArgb), current.t, current.snap)
            updated = applyTextProp3D(updated, definition, "bevel2Enabled", item.bevel2On.toString(), current.t, current.snap)
            updated = applyTextProp3D(updated, definition, "bevel2Color", formatColor(item.bevel2Argb), current.t, current.snap)
            updated = applyFloatProp3D(updated, definition, "bevel2Glow", item.bevel2Glow, current.t, current.snap)
            updated = applyTextProp3D(updated, definition, "bevel3Enabled", item.bevel3On.toString(), current.t, current.snap)
            updated = applyTextProp3D(updated, definition, "bevel3Color", formatColor(item.bevel3Argb), current.t, current.snap)
            updated = applyTextProp3D(updated, definition, "hollowOutline", item.hollow.toString(), current.t, current.snap)
            updated = applyFloatProp3D(updated, definition, "surfaceTexture", item.texture.toFloat(), current.t, current.snap)
            updated = applyFloatProp3D(updated, definition, "bevelProfile", item.profile.toFloat(), current.t, current.snap)
            updated = applyFloatProp3D(updated, definition, "glowBloom", item.glowBloom, current.t, current.snap)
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
                acc.withEffectProperty(
                    name = param.id,
                    type = param.type,
                    value = formatFloats(floatArrayOf(0f)),
                    t = current.t,
                    snap = current.snap,
                )
            }
        }
    }
}

@Composable
private fun Text3DTabBar(
    layerId: Long,
    index: Int,
    activeTab: Int,
    enabled: Boolean,
) {
    val rail = LocalRail.current
    Row(
        Modifier
            .fillMaxWidth()
            .padding(horizontal = if (rail) 10.dp else 6.dp, vertical = 6.dp)
            .horizontalScroll(rememberScrollState())
            .alpha(if (enabled) 1f else 0.35f),
        horizontalArrangement = Arrangement.spacedBy(5.dp),
    ) {
        Text3DTabNames.forEachIndexed { idx, label ->
            val selected = activeTab == idx
            Box(
                Modifier
                    .height(if (rail) 33.dp else 29.dp)
                    .clip(ChipShape3D)
                    .background(if (selected) PanelDark else Am.FieldHi.copy(alpha = 0.35f))
                    .then(if (selected) Modifier.border(1.dp, Am.Accent, ChipShape3D) else Modifier)
                    .clickable(enabled = enabled) { Text3DProTabs.select(layerId, index, idx) }
                    .padding(horizontal = 11.dp),
                contentAlignment = Alignment.Center,
            ) {
                Text(
                    label,
                    color = if (selected) Am.Accent else Am.OnDark,
                    fontSize = if (rail) 12.5.sp else 11.5.sp,
                    fontWeight = if (selected) FontWeight.SemiBold else FontWeight.Medium,
                    maxLines = 1,
                )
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
    val currentMaterial = paramInt3D(definition, instance, layer, "material", 0).coerceIn(0, 9)
    val autoColorOn = paramBool3D(definition, instance, layer, "autoColor", false)
    val matOptions = remember(definition) { definition.params.firstOrNull { it.id == "material" }?.options.orEmpty() }

    Column(
        Modifier
            .fillMaxWidth()
            .padding(horizontal = if (rail) 10.dp else 6.dp, vertical = 4.dp)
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
                if (pair.size == 1) Spacer(Modifier.weight(1f))
            }
        }
    }
}

@Composable
private fun Text3DChoiceStrip(
    state: EditorState,
    layer: Layer,
    instance: XmlNode,
    definition: EffectDefinition,
    param: EffectParam,
    enabled: Boolean,
    select: (EffectParam?) -> Unit,
) {
    val index = state.effectIndex
    val rail = LocalRail.current
    val options = param.options
    if (options.isEmpty()) return
    val currentVal = paramInt3D(definition, instance, layer, param.id, 0).coerceIn(options.indices)

    Column(
        Modifier
            .fillMaxWidth()
            .padding(horizontal = if (rail) 10.dp else 6.dp, vertical = 4.dp)
            .alpha(if (enabled) 1f else 0.35f),
        verticalArrangement = Arrangement.spacedBy(4.dp),
    ) {
        Text(
            param.label,
            Modifier.padding(horizontal = 2.dp),
            color = Am.Caption,
            fontSize = if (rail) 11.5.sp else 10.5.sp,
            fontWeight = FontWeight.Medium,
        )
        Row(
            Modifier
                .fillMaxWidth()
                .horizontalScroll(rememberScrollState()),
            horizontalArrangement = Arrangement.spacedBy(5.dp),
        ) {
            options.forEachIndexed { idx, label ->
                val selected = currentVal == idx
                Box(
                    Modifier
                        .height(if (rail) 31.dp else 27.dp)
                        .clip(ChipShape3D)
                        .background(if (selected) PanelDark else Am.FieldHi.copy(alpha = 0.35f))
                        .then(if (selected) Modifier.border(1.dp, Am.Accent, ChipShape3D) else Modifier)
                        .clickable(enabled = enabled) {
                            applyEffectParam(
                                state = state,
                                layer = layer,
                                index = index,
                                instance = instance,
                                select = select,
                                param = param,
                                text = formatFloats(floatArrayOf(idx.toFloat())),
                                gesture = false,
                            )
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
        applyEffectParam(
            state = state,
            layer = layer,
            index = index,
            instance = instance,
            select = select,
            param = targetParam,
            text = formatFloats(floatArrayOf(clamped.toFloat())),
            gesture = false,
        )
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
private fun MorphHelperHint(enabled: Boolean) {
    val rail = LocalRail.current
    Text(
        "Separate words with | e.g. LAMBO | LAMBU",
        Modifier
            .fillMaxWidth()
            .padding(horizontal = if (rail) 12.dp else 8.dp, vertical = 4.dp)
            .alpha(if (enabled) 0.78f else 0.30f),
        color = Am.Caption,
        fontSize = if (rail) 11.5.sp else 10.5.sp,
        maxLines = 1,
        overflow = TextOverflow.Ellipsis,
    )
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
    EffectRow(
        state = state,
        layer = layer,
        instance = instance,
        definition = definition,
        param = param,
        raw = effectParamRaw(instance = instance, layer = layer, param = param),
        enabled = enabled,
        active = active,
        select = select,
    ) { p, text, gesture ->
        applyEffectParam(
            state = state,
            layer = layer,
            index = index,
            instance = instance,
            select = select,
            param = p,
            text = text,
            gesture = gesture,
        )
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
    val index = state.effectIndex
    val activeTab = Text3DProTabs.tabFor(layer.id, index)
    val groups = buildText3DProGroups(definition, instance, layer)

    @Composable
    fun emitParams(list: List<EffectParam>) {
        list.forEach { param ->
            key(param.id) { Text3DParamRow(state, layer, instance, definition, param, enabled, active, select) }
        }
    }

    CompositionLocalProvider(LocalRowCut provides 0.dp) {
        Text3DTabBar(layer.id, index, activeTab, enabled)
        when (activeTab) {
            0 -> {
                Text3DMaterialGrid(state, layer, instance, definition, enabled)
                emitParams(groups.colorParams)
            }
            1 -> {
                emitParams(groups.geometryDepthParams)
                groups.bevelProfileParam?.let { p -> Text3DChoiceStrip(state, layer, instance, definition, p, enabled, select) }
                emitParams(groups.geometryBevelParams)
            }
            2 -> {
                Text3DSectionHeader("Bevel 2 (Inset / Neon Rim)", enabled)
                emitParams(groups.bevel2Params)
                Text3DSectionHeader("Bevel 3 (Front Chrome Rim)", enabled)
                emitParams(groups.bevel3Params)
            }
            3 -> {
                groups.surfaceTextureParam?.let { p -> Text3DChoiceStrip(state, layer, instance, definition, p, enabled, select) }
                emitParams(groups.materialSurfaceParams)
                Text3DSectionHeader("Environment Light Sweep", enabled)
                emitParams(groups.materialEnvParams)
            }
            else -> {
                Text3DSectionHeader("3D Orientation", enabled)
                emitParams(groups.orientationParams)
                Text3DSectionHeader("3D Motion & Multi-Object", enabled)
                groups.motionParam?.let { p -> Text3DChoiceStrip(state, layer, instance, definition, p, enabled, select) }
                emitParams(groups.motionParams)
                Text3DSectionHeader("Single Letter Move", enabled)
                groups.targetLetterParam?.let { targetParam ->
                    SingleLetterSelectorRow(state, layer, instance, definition, targetParam, enabled, select)
                }
                emitParams(groups.singleLetterParams)
                Text3DSectionHeader("3D Deformers", enabled)
                groups.deformModeParam?.let { p -> Text3DChoiceStrip(state, layer, instance, definition, p, enabled, select) }
                groups.deformAmountParam?.let { p ->
                    key(p.id) { Text3DParamRow(state, layer, instance, definition, p, enabled, active, select) }
                }
                Text3DSectionHeader("Word Morph", enabled)
                groups.morphModeParam?.let { p -> Text3DChoiceStrip(state, layer, instance, definition, p, enabled, select) }
                emitParams(groups.morphParams)
                if (groups.morphParams.isNotEmpty()) {
                    MorphHelperHint(enabled)
                }
            }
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
    val index = state.effectIndex
    val activeTab = Text3DProTabs.tabFor(layer.id, index)
    val groups = buildText3DProGroups(definition, instance, layer)

    fun emitParam(param: EffectParam) {
        item(key = param.id) {
            CompositionLocalProvider(LocalRowCut provides 0.dp) {
                Text3DParamRow(state, layer, instance, definition, param, enabled, active, select)
            }
        }
    }

    fun emitStrip(param: EffectParam?) {
        param ?: return
        item(key = "text3dpro:strip:${param.id}") {
            Text3DChoiceStrip(state, layer, instance, definition, param, enabled, select)
        }
    }

    item(key = "text3dpro:tabs") {
        Text3DTabBar(layer.id, index, activeTab, enabled)
    }

    when (activeTab) {
        0 -> {
            item(key = "text3dpro:materials") {
                Text3DMaterialGrid(state, layer, instance, definition, enabled)
            }
            groups.colorParams.forEach(::emitParam)
        }
        1 -> {
            groups.geometryDepthParams.forEach(::emitParam)
            emitStrip(groups.bevelProfileParam)
            groups.geometryBevelParams.forEach(::emitParam)
        }
        2 -> {
            item(key = "text3dpro:bevel2-header") { Text3DSectionHeader("Bevel 2 (Inset / Neon Rim)", enabled) }
            groups.bevel2Params.forEach(::emitParam)
            item(key = "text3dpro:bevel3-header") { Text3DSectionHeader("Bevel 3 (Front Chrome Rim)", enabled) }
            groups.bevel3Params.forEach(::emitParam)
        }
        3 -> {
            emitStrip(groups.surfaceTextureParam)
            groups.materialSurfaceParams.forEach(::emitParam)
            item(key = "text3dpro:env-header") { Text3DSectionHeader("Environment Light Sweep", enabled) }
            groups.materialEnvParams.forEach(::emitParam)
        }
        else -> {
            item(key = "text3dpro:orient-header") { Text3DSectionHeader("3D Orientation", enabled) }
            groups.orientationParams.forEach(::emitParam)
            item(key = "text3dpro:motion-header") { Text3DSectionHeader("3D Motion & Multi-Object", enabled) }
            emitStrip(groups.motionParam)
            groups.motionParams.forEach(::emitParam)
            item(key = "text3dpro:single-header") { Text3DSectionHeader("Single Letter Move", enabled) }
            groups.targetLetterParam?.let { targetParam ->
                item(key = "text3dpro:single-selector") {
                    SingleLetterSelectorRow(state, layer, instance, definition, targetParam, enabled, select)
                }
            }
            groups.singleLetterParams.forEach(::emitParam)
            item(key = "text3dpro:deform-header") { Text3DSectionHeader("3D Deformers", enabled) }
            emitStrip(groups.deformModeParam)
            groups.deformAmountParam?.let(::emitParam)
            item(key = "text3dpro:morph-header") { Text3DSectionHeader("Word Morph", enabled) }
            emitStrip(groups.morphModeParam)
            groups.morphParams.forEach(::emitParam)
            if (groups.morphParams.isNotEmpty()) {
                item(key = "text3dpro:morph-hint") { MorphHelperHint(enabled) }
            }
        }
    }
}
