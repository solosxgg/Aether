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
    Text3DMaterialMeta(
        index = 0,
        label = "Gold Metallic",
        swatchArgb = 0xFFF1B62A.toInt(),
        bevel2Argb = 0xFF4F2E05.toInt(),
        bevel3Argb = 0xFFFFF9D1.toInt(),
        bevel2On = true,
        bevel3On = true,
        hollow = false,
        texture = 0,
        profile = 0,
        bevel2Glow = 0f,
        glowBloom = 0f,
    ),
    Text3DMaterialMeta(
        index = 1,
        label = "Emerald Metal",
        swatchArgb = 0xFF15C761.toInt(),
        bevel2Argb = 0xFF042E17.toInt(),
        bevel3Argb = 0xFFDBFFEB.toInt(),
        bevel2On = true,
        bevel3On = true,
        hollow = false,
        texture = 0,
        profile = 0,
        bevel2Glow = 0f,
        glowBloom = 0f,
    ),
    Text3DMaterialMeta(
        index = 2,
        label = "Cyber Cyan Metal",
        swatchArgb = 0xFF1CCCF5.toInt(),
        bevel2Argb = 0xFF04253E.toInt(),
        bevel3Argb = 0xFFF0FFFF.toInt(),
        bevel2On = true,
        bevel3On = true,
        hollow = false,
        texture = 0,
        profile = 0,
        bevel2Glow = 0f,
        glowBloom = 0f,
    ),
    Text3DMaterialMeta(
        index = 3,
        label = "Chrome Steel",
        swatchArgb = 0xFFBDC8D7.toInt(),
        bevel2Argb = 0xFF2E3641.toInt(),
        bevel3Argb = 0xFFFFFFFF.toInt(),
        bevel2On = true,
        bevel3On = true,
        hollow = false,
        texture = 0,
        profile = 0,
        bevel2Glow = 0f,
        glowBloom = 0f,
    ),
    Text3DMaterialMeta(
        index = 4,
        label = "Royal Gold",
        swatchArgb = 0xFFDBA62D.toInt(),
        bevel2Argb = 0xFF422A05.toInt(),
        bevel3Argb = 0xFFFFF9D4.toInt(),
        bevel2On = true,
        bevel3On = true,
        hollow = false,
        texture = 1,
        profile = 0,
        bevel2Glow = 0f,
        glowBloom = 0f,
    ),
    Text3DMaterialMeta(
        index = 5,
        label = "Ruby Metallic",
        swatchArgb = 0xFFDB1C36.toInt(),
        bevel2Argb = 0xFF3B050D.toInt(),
        bevel3Argb = 0xFFFFE6EB.toInt(),
        bevel2On = true,
        bevel3On = true,
        hollow = false,
        texture = 0,
        profile = 0,
        bevel2Glow = 0f,
        glowBloom = 0f,
    ),
    Text3DMaterialMeta(
        index = 6,
        label = "Carbon + Chrome",
        swatchArgb = 0xFF22262F.toInt(),
        bevel2Argb = 0xFF424B59.toInt(),
        bevel3Argb = 0xFFEBF2FB.toInt(),
        bevel2On = true,
        bevel3On = true,
        hollow = false,
        texture = 2,
        profile = 0,
        bevel2Glow = 0f,
        glowBloom = 0f,
    ),
    Text3DMaterialMeta(
        index = 7,
        label = "Matte Black 3D",
        swatchArgb = 0xFF16171B.toInt(),
        bevel2Argb = 0xFF0E0F12.toInt(),
        bevel3Argb = 0xFFADB8C7.toInt(),
        bevel2On = true,
        bevel3On = true,
        hollow = false,
        texture = 0,
        profile = 0,
        bevel2Glow = 0f,
        glowBloom = 0f,
    ),
    Text3DMaterialMeta(
        index = 8,
        label = "Hollow Chrome Frame",
        swatchArgb = 0xFFC7D2E2.toInt(),
        bevel2Argb = 0xFF333C49.toInt(),
        bevel3Argb = 0xFFFFFFFF.toInt(),
        bevel2On = true,
        bevel3On = true,
        hollow = true,
        texture = 0,
        profile = 1,
        bevel2Glow = 0f,
        glowBloom = 0f,
    ),
    Text3DMaterialMeta(
        index = 9,
        label = "Purple Chrome",
        swatchArgb = 0xFFA836EB.toInt(),
        bevel2Argb = 0xFF26084A.toInt(),
        bevel3Argb = 0xFFF9E3FF.toInt(),
        bevel2On = true,
        bevel3On = true,
        hollow = false,
        texture = 0,
        profile = 0,
        bevel2Glow = 0f,
        glowBloom = 0f,
    ),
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
    return (effectParamRaw(instance = instance, layer = layer, param = param).finiteFloat() ?: fallback.toFloat()).roundToInt()
}

private fun paramBool3D(definition: EffectDefinition, instance: XmlNode, layer: Layer, id: String, fallback: Boolean): Boolean {
    val param = definition.params.firstOrNull { it.id == id } ?: return fallback
    return effectParamRaw(instance = instance, layer = layer, param = param) == "true"
}

private fun buildText3DProGroups(definition: EffectDefinition, instance: XmlNode, layer: Layer): Text3DProGroups {
    val byId = definition.params.associateBy { it.id }
    val hollowOn = paramBool3D(definition = definition, instance = instance, layer = layer, id = "hollowOutline", fallback = false)
    val bevel2On = paramBool3D(definition = definition, instance = instance, layer = layer, id = "bevel2Enabled", fallback = true)
    val bevel3On = paramBool3D(definition = definition, instance = instance, layer = layer, id = "bevel3Enabled", fallback = true)
    val motionVal = paramInt3D(definition = definition, instance = instance, layer = layer, id = "motion", fallback = 0).coerceIn(0, 8)
    val scopeVal = paramInt3D(definition = definition, instance = instance, layer = layer, id = "motionScope", fallback = 0).coerceIn(0, 1)
    val targetVal = paramInt3D(definition = definition, instance = instance, layer = layer, id = "targetLetter", fallback = 0).coerceIn(0, 20)
    val deformVal = paramInt3D(definition = definition, instance = instance, layer = layer, id = "deformMode", fallback = 0).coerceIn(0, 4)
    val morphVal = paramInt3D(definition = definition, instance = instance, layer = layer, id = "morphMode", fallback = 0).coerceIn(0, 4)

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
            var updated = applyFloatProp3D(node = node, definition = definition, id = "material", value = item.index.toFloat(), t = current.t, snap = current.snap)
            updated = applyTextProp3D(node = updated, definition = definition, id = "autoColor", value = "false", t = current.t, snap = current.snap)
            updated = applyTextProp3D(node = updated, definition = definition, id = "mainColor", value = formatColor(item.swatchArgb), t = current.t, snap = current.snap)
            updated = applyTextProp3D(node = updated, definition = definition, id = "bevel2Enabled", value = item.bevel2On.toString(), t = current.t, snap = current.snap)
            updated = applyTextProp3D(node = updated, definition = definition, id = "bevel2Color", value = formatColor(item.bevel2Argb), t = current.t, snap = current.snap)
            updated = applyFloatProp3D(node = updated, definition = definition, id = "bevel2Glow", value = item.bevel2Glow, t = current.t, snap = current.snap)
            updated = applyTextProp3D(node = updated, definition = definition, id = "bevel3Enabled", value = item.bevel3On.toString(), t = current.t, snap = current.snap)
            updated = applyTextProp3D(node = updated, definition = definition, id = "bevel3Color", value = formatColor(item.bevel3Argb), t = current.t, snap = current.snap)
            updated = applyTextProp3D(node = updated, definition = definition, id = "hollowOutline", value = item.hollow.toString(), t = current.t, snap = current.snap)
            updated = applyFloatProp3D(node = updated, definition = definition, id = "surfaceTexture", value = item.texture.toFloat(), t = current.t, snap = current.snap)
            updated = applyFloatProp3D(node = updated, definition = definition, id = "bevelProfile", value = item.profile.toFloat(), t = current.t, snap = current.snap)
            updated = applyFloatProp3D(node = updated, definition = definition, id = "glowBloom", value = item.glowBloom, t = current.t, snap = current.snap)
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
        modifier = Modifier
            .fillMaxWidth()
            .padding(horizontal = if (rail) 10.dp else 6.dp, vertical = 6.dp)
            .horizontalScroll(rememberScrollState())
            .alpha(if (enabled) 1f else 0.35f),
        horizontalArrangement = Arrangement.spacedBy(5.dp),
    ) {
        Text3DTabNames.forEachIndexed { idx, label ->
            val selected = activeTab == idx
            Box(
                modifier = Modifier
                    .height(if (rail) 33.dp else 29.dp)
                    .clip(ChipShape3D)
                    .background(if (selected) PanelDark else Am.FieldHi.copy(alpha = 0.35f))
                    .then(if (selected) Modifier.border(width = 1.dp, color = Am.Accent, shape = ChipShape3D) else Modifier)
                    .clickable(enabled = enabled) { Text3DProTabs.select(layerId = layerId, index = index, tab = idx) }
                    .padding(horizontal = 11.dp),
                contentAlignment = Alignment.Center,
            ) {
                Text(
                    text = label,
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
    Column(modifier = Modifier.fillMaxWidth().padding(top = 4.dp).alpha(if (enabled) 1f else 0.35f)) {
        Box(modifier = Modifier.fillMaxWidth().height(1.dp).background(Color(0x40000000)))
        Text(
            text = title,
            modifier = Modifier.padding(horizontal = if (rail) 12.dp else 8.dp, vertical = 5.dp),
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
    val currentMaterial = paramInt3D(definition = definition, instance = instance, layer = layer, id = "material", fallback = 0).coerceIn(0, 9)
    val autoColorOn = paramBool3D(definition = definition, instance = instance, layer = layer, id = "autoColor", fallback = false)
    val matOptions = remember(definition) { definition.params.firstOrNull { it.id == "material" }?.options.orEmpty() }

    Column(
        modifier = Modifier
            .fillMaxWidth()
            .padding(horizontal = if (rail) 10.dp else 6.dp, vertical = 4.dp)
            .alpha(if (enabled) 1f else 0.35f),
        verticalArrangement = Arrangement.spacedBy(5.dp),
    ) {
        Text3DMaterials.chunked(2).forEach { pair ->
            Row(modifier = Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(5.dp)) {
                pair.forEach { item ->
                    val selected = !autoColorOn && item.index == currentMaterial
                    val label = matOptions.getOrElse(item.index) { item.label }
                    Row(
                        modifier = Modifier
                            .weight(1f)
                            .height(if (rail) 35.dp else 31.dp)
                            .clip(PillShape3D)
                            .background(if (selected) PanelDark else Am.FieldHi.copy(alpha = 0.35f))
                            .then(if (selected) Modifier.border(width = 1.dp, color = Am.Accent, shape = PillShape3D) else Modifier)
                            .clickable(enabled = enabled) {
                                selectText3DMaterial(
                                    state = state,
                                    layer = layer,
                                    index = index,
                                    instance = instance,
                                    definition = definition,
                                    item = item,
                                )
                            }
                            .padding(horizontal = 8.dp),
                        verticalAlignment = Alignment.CenterVertically,
                        horizontalArrangement = Arrangement.spacedBy(7.dp),
                    ) {
                        Box(
                            modifier = Modifier
                                .size(if (rail) 11.dp else 9.dp)
                                .clip(CircleShape)
                                .background(Color(item.swatchArgb)),
                        )
                        Text(
                            text = label,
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
    val currentVal = paramInt3D(definition = definition, instance = instance, layer = layer, id = param.id, fallback = 0).coerceIn(options.indices)

    Column(
        modifier = Modifier
            .fillMaxWidth()
            .padding(horizontal = if (rail) 10.dp else 6.dp, vertical = 4.dp)
            .alpha(if (enabled) 1f else 0.35f),
        verticalArrangement = Arrangement.spacedBy(4.dp),
    ) {
        Text(
            text = param.label,
            modifier = Modifier.padding(horizontal = 2.dp),
            color = Am.Caption,
            fontSize = if (rail) 11.5.sp else 10.5.sp,
            fontWeight = FontWeight.Medium,
        )
        Row(
            modifier = Modifier
                .fillMaxWidth()
                .horizontalScroll(rememberScrollState()),
            horizontalArrangement = Arrangement.spacedBy(5.dp),
        ) {
            options.forEachIndexed { idx, label ->
                val selected = currentVal == idx
                Box(
                    modifier = Modifier
                        .height(if (rail) 31.dp else 27.dp)
                        .clip(ChipShape3D)
                        .background(if (selected) PanelDark else Am.FieldHi.copy(alpha = 0.35f))
                        .then(if (selected) Modifier.border(width = 1.dp, color = Am.Accent, shape = ChipShape3D) else Modifier)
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
                        text = label,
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
    val targetVal = paramInt3D(definition = definition, instance = instance, layer = layer, id = "targetLetter", fallback = 0).coerceIn(0, 20)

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
        modifier = Modifier
            .fillMaxWidth()
            .height(if (rail) 44.dp else 38.dp)
            .padding(horizontal = if (rail) 12.dp else 8.dp)
            .alpha(if (enabled) 1f else 0.35f),
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(6.dp),
    ) {
        Text(
            text = "Target Letter",
            modifier = Modifier.weight(1f),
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
                modifier = Modifier
                    .size(if (rail) 30.dp else 26.dp)
                    .clip(PillShape3D)
                    .background(Am.FieldHi.copy(alpha = 0.45f))
                    .clickable(enabled = enabled && targetVal > 0) { setTarget(targetVal - 1) },
                contentAlignment = Alignment.Center,
            ) {
                Text(
                    text = "-",
                    color = if (targetVal > 0) Am.OnDark else Am.Caption,
                    fontSize = 15.sp,
                    fontWeight = FontWeight.Bold,
                )
            }
            Box(
                modifier = Modifier
                    .width(if (rail) 84.dp else 76.dp)
                    .height(if (rail) 30.dp else 26.dp)
                    .clip(PillShape3D)
                    .background(if (targetVal > 0) PanelDark else Am.FieldHi.copy(alpha = 0.35f))
                    .then(if (targetVal > 0) Modifier.border(width = 1.dp, color = Am.Accent, shape = PillShape3D) else Modifier)
                    .clickable(enabled = enabled) { setTarget(if (targetVal > 0) 0 else 1) },
                contentAlignment = Alignment.Center,
            ) {
                Text(
                    text = if (targetVal == 0) "Off" else "Letter #$targetVal",
                    color = if (targetVal > 0) Am.Accent else Am.OnDark,
                    fontSize = if (rail) 12.sp else 11.sp,
                    fontWeight = FontWeight.Medium,
                    textAlign = TextAlign.Center,
                    maxLines = 1,
                )
            }
            Box(
                modifier = Modifier
                    .size(if (rail) 30.dp else 26.dp)
                    .clip(PillShape3D)
                    .background(Am.FieldHi.copy(alpha = 0.45f))
                    .clickable(enabled = enabled && targetVal < 20) { setTarget(targetVal + 1) },
                contentAlignment = Alignment.Center,
            ) {
                Text(
                    text = "+",
                    color = if (targetVal < 20) Am.OnDark else Am.Caption,
                    fontSize = 15.sp,
                    fontWeight = FontWeight.Bold,
                )
            }
            if (targetVal > 0) {
                Box(
                    modifier = Modifier
                        .height(if (rail) 30.dp else 26.dp)
                        .clip(PillShape3D)
                        .background(Am.FieldHi.copy(alpha = 0.45f))
                        .clickable(enabled = enabled) {
                            resetSingleLetterOffsets(
                                state = state,
                                layer = layer,
                                index = index,
                                instance = instance,
                                definition = definition,
                            )
                        }
                        .padding(horizontal = 8.dp),
                    contentAlignment = Alignment.Center,
                ) {
                    Text(
                        text = "Reset Letter",
                        color = Am.OnDark,
                        fontSize = if (rail) 11.sp else 10.sp,
                        maxLines = 1,
                    )
                }
            }
        }
    }
}

@Composable
private fun MorphHelperHint(enabled: Boolean) {
    val rail = LocalRail.current
    Text(
        text = "Separate words with | e.g. LAMBO | RAKHI | HUIYAN",
        modifier = Modifier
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
    val activeTab = Text3DProTabs.tabFor(layerId = layer.id, index = index)
    val groups = buildText3DProGroups(definition = definition, instance = instance, layer = layer)

    @Composable
    fun emitParams(list: List<EffectParam>) {
        list.forEach { param ->
            key(param.id) {
                Text3DParamRow(
                    state = state,
                    layer = layer,
                    instance = instance,
                    definition = definition,
                    param = param,
                    enabled = enabled,
                    active = active,
                    select = select,
                )
            }
        }
    }

    CompositionLocalProvider(LocalRowCut provides 0.dp) {
        Text3DTabBar(layerId = layer.id, index = index, activeTab = activeTab, enabled = enabled)
        when (activeTab) {
            0 -> {
                Text3DMaterialGrid(
                    state = state,
                    layer = layer,
                    instance = instance,
                    definition = definition,
                    enabled = enabled,
                )
                emitParams(groups.colorParams)
            }
            1 -> {
                emitParams(groups.geometryDepthParams)
                groups.bevelProfileParam?.let { p ->
                    Text3DChoiceStrip(
                        state = state,
                        layer = layer,
                        instance = instance,
                        definition = definition,
                        param = p,
                        enabled = enabled,
                        select = select,
                    )
                }
                emitParams(groups.geometryBevelParams)
            }
            2 -> {
                Text3DSectionHeader(title = "Bevel 2 (Backing / Rim)", enabled = enabled)
                emitParams(groups.bevel2Params)
                Text3DSectionHeader(title = "Bevel 3 (Front Chrome Rim)", enabled = enabled)
                emitParams(groups.bevel3Params)
            }
            3 -> {
                groups.surfaceTextureParam?.let { p ->
                    Text3DChoiceStrip(
                        state = state,
                        layer = layer,
                        instance = instance,
                        definition = definition,
                        param = p,
                        enabled = enabled,
                        select = select,
                    )
                }
                emitParams(groups.materialSurfaceParams)
                Text3DSectionHeader(title = "Environment Light Sweep", enabled = enabled)
                emitParams(groups.materialEnvParams)
            }
            else -> {
                Text3DSectionHeader(title = "3D Orientation", enabled = enabled)
                emitParams(groups.orientationParams)
                Text3DSectionHeader(title = "3D Motion & Multi-Object", enabled = enabled)
                groups.motionParam?.let { p ->
                    Text3DChoiceStrip(
                        state = state,
                        layer = layer,
                        instance = instance,
                        definition = definition,
                        param = p,
                        enabled = enabled,
                        select = select,
                    )
                }
                emitParams(groups.motionParams)
                Text3DSectionHeader(title = "Single Letter Move", enabled = enabled)
                groups.targetLetterParam?.let { targetParam ->
                    SingleLetterSelectorRow(
                        state = state,
                        layer = layer,
                        instance = instance,
                        definition = definition,
                        targetParam = targetParam,
                        enabled = enabled,
                        select = select,
                    )
                }
                emitParams(groups.singleLetterParams)
                Text3DSectionHeader(title = "3D Deformers", enabled = enabled)
                groups.deformModeParam?.let { p ->
                    Text3DChoiceStrip(
                        state = state,
                        layer = layer,
                        instance = instance,
                        definition = definition,
                        param = p,
                        enabled = enabled,
                        select = select,
                    )
                }
                groups.deformAmountParam?.let { p ->
                    key(p.id) {
                        Text3DParamRow(
                            state = state,
                            layer = layer,
                            instance = instance,
                            definition = definition,
                            param = p,
                            enabled = enabled,
                            active = active,
                            select = select,
                        )
                    }
                }
                Text3DSectionHeader(title = "Word Morph", enabled = enabled)
                groups.morphModeParam?.let { p ->
                    Text3DChoiceStrip(
                        state = state,
                        layer = layer,
                        instance = instance,
                        definition = definition,
                        param = p,
                        enabled = enabled,
                        select = select,
                    )
                }
                emitParams(groups.morphParams)
                if (groups.morphParams.isNotEmpty()) {
                    MorphHelperHint(enabled = enabled)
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
    val activeTab = Text3DProTabs.tabFor(layerId = layer.id, index = index)
    val groups = buildText3DProGroups(definition = definition, instance = instance, layer = layer)

    fun emitParam(param: EffectParam) {
        item(key = param.id) {
            CompositionLocalProvider(LocalRowCut provides 0.dp) {
                Text3DParamRow(
                    state = state,
                    layer = layer,
                    instance = instance,
                    definition = definition,
                    param = param,
                    enabled = enabled,
                    active = active,
                    select = select,
                )
            }
        }
    }

    fun emitStrip(param: EffectParam?) {
        param ?: return
        item(key = "text3dpro:strip:${param.id}") {
            Text3DChoiceStrip(
                state = state,
                layer = layer,
                instance = instance,
                definition = definition,
                param = param,
                enabled = enabled,
                select = select,
            )
        }
    }

    item(key = "text3dpro:tabs") {
        Text3DTabBar(layerId = layer.id, index = index, activeTab = activeTab, enabled = enabled)
    }

    when (activeTab) {
        0 -> {
            item(key = "text3dpro:materials") {
                Text3DMaterialGrid(
                    state = state,
                    layer = layer,
                    instance = instance,
                    definition = definition,
                    enabled = enabled,
                )
            }
            groups.colorParams.forEach(::emitParam)
        }
        1 -> {
            groups.geometryDepthParams.forEach(::emitParam)
            emitStrip(groups.bevelProfileParam)
            groups.geometryBevelParams.forEach(::emitParam)
        }
        2 -> {
            item(key = "text3dpro:bevel2-header") { Text3DSectionHeader(title = "Bevel 2 (Backing / Rim)", enabled = enabled) }
            groups.bevel2Params.forEach(::emitParam)
            item(key = "text3dpro:bevel3-header") { Text3DSectionHeader(title = "Bevel 3 (Front Chrome Rim)", enabled = enabled) }
            groups.bevel3Params.forEach(::emitParam)
        }
        3 -> {
            emitStrip(groups.surfaceTextureParam)
            groups.materialSurfaceParams.forEach(::emitParam)
            item(key = "text3dpro:env-header") { Text3DSectionHeader(title = "Environment Light Sweep", enabled = enabled) }
            groups.materialEnvParams.forEach(::emitParam)
        }
        else -> {
            item(key = "text3dpro:orient-header") { Text3DSectionHeader(title = "3D Orientation", enabled = enabled) }
            groups.orientationParams.forEach(::emitParam)
            item(key = "text3dpro:motion-header") { Text3DSectionHeader(title = "3D Motion & Multi-Object", enabled = enabled) }
            emitStrip(groups.motionParam)
            groups.motionParams.forEach(::emitParam)
            item(key = "text3dpro:single-header") { Text3DSectionHeader(title = "Single Letter Move", enabled = enabled) }
            groups.targetLetterParam?.let { targetParam ->
                item(key = "text3dpro:single-selector") {
                    SingleLetterSelectorRow(
                        state = state,
                        layer = layer,
                        instance = instance,
                        definition = definition,
                        targetParam = targetParam,
                        enabled = enabled,
                        select = select,
                    )
                }
            }
            groups.singleLetterParams.forEach(::emitParam)
            item(key = "text3dpro:deform-header") { Text3DSectionHeader(title = "3D Deformers", enabled = enabled) }
            emitStrip(groups.deformModeParam)
            groups.deformAmountParam?.let(::emitParam)
            item(key = "text3dpro:morph-header") { Text3DSectionHeader(title = "Word Morph", enabled = enabled) }
            emitStrip(groups.morphModeParam)
            groups.morphParams.forEach(::emitParam)
            if (groups.morphParams.isNotEmpty()) {
                item(key = "text3dpro:morph-hint") { MorphHelperHint(enabled = enabled) }
            }
        }
    }
}
