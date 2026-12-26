package app.absentmotion.ui.editor.panels

import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.lazy.LazyListScope
import androidx.compose.foundation.selection.selectable
import androidx.compose.foundation.selection.selectableGroup
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.getValue
import androidx.compose.runtime.key
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.alpha
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import app.absentmotion.ai.BackgroundRemoval
import app.absentmotion.editor.EditorState
import app.absentmotion.effects.EffectDefinition
import app.absentmotion.effects.EffectParam
import app.absentmotion.model.Layer
import app.absentmotion.model.XmlNode
import app.absentmotion.model.finiteFloat
import app.absentmotion.model.formatFloats
import app.absentmotion.ui.editor.LocalRail
import app.absentmotion.ui.theme.Am
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.launch
import kotlin.math.roundToInt

private val BgRemoveModeShape = RoundedCornerShape(6.dp)

private val BgModeParamIds = listOf(
    "solidFill",
    "threshold",
    "edgeShift",
    "edgeFeather",
    "temporalSmooth",
    "edgeClean",
    "invert",
    "showMask",
)

private val ObjModeShapeParamIds = listOf(
    "objShape",
    "objX",
    "objY",
    "objWidth",
    "objHeight",
    "objRotation",
    "objFeather",
    "inpaintQuality",
    "objPreviewMask",
)

private val ObjModeBrushParamIds = listOf(
    "objShape",
    "objWidth",
    "objFeather",
    "inpaintQuality",
    "objPreviewMask",
)

private fun bgParamInt(definition: EffectDefinition, instance: XmlNode, layer: Layer, id: String, fallback: Int): Int {
    val param = definition.params.firstOrNull { it.id == id } ?: return fallback
    return (effectParamRaw(instance, layer, param).finiteFloat() ?: fallback.toFloat()).roundToInt()
}

private fun visibleBgRemoveParams(definition: EffectDefinition, instance: XmlNode, layer: Layer): List<EffectParam> {
    val byId = definition.params.associateBy { it.id }
    val mode = bgParamInt(definition, instance, layer, "mode", 0).coerceIn(0, 1)
    if (mode == 0) {
        return BgModeParamIds.mapNotNull(byId::get)
    }
    val shape = bgParamInt(definition, instance, layer, "objShape", 0).coerceIn(0, 2)
    val ids = if (shape == 2) ObjModeBrushParamIds else ObjModeShapeParamIds
    return ids.mapNotNull(byId::get)
}

@Composable
private fun BgRemoveModeTabs(
    state: EditorState,
    layer: Layer,
    instance: XmlNode,
    definition: EffectDefinition,
    enabled: Boolean,
    select: (EffectParam?) -> Unit,
) {
    val index = state.effectIndex
    val rail = LocalRail.current
    val modeParam = definition.params.firstOrNull { it.id == "mode" } ?: return
    val currentMode = bgParamInt(definition, instance, layer, "mode", 0).coerceIn(0, 1)
    val labels = listOf("Remove BG", "Remove Object")
    Row(
        modifier = Modifier
            .fillMaxWidth()
            .padding(horizontal = if (rail) 10.dp else 8.dp, vertical = 6.dp)
            .height(if (rail) 38.dp else 32.dp)
            .clip(BgRemoveModeShape)
            .background(Color(0x28000000))
            .padding(2.dp)
            .alpha(if (enabled) 1f else 0.35f)
            .selectableGroup(),
        horizontalArrangement = Arrangement.spacedBy(2.dp),
    ) {
        labels.forEachIndexed { modeIdx, title ->
            val on = currentMode == modeIdx
            Box(
                modifier = Modifier
                    .weight(1f)
                    .fillMaxHeight()
                    .clip(PanelShape)
                    .background(if (on) PanelDark else Am.FieldHi.copy(alpha = 0.25f))
                    .then(if (on) Modifier.border(width = 1.dp, color = Am.Accent, shape = PanelShape) else Modifier)
                    .selectable(selected = on, enabled = enabled, role = Role.RadioButton) {
                        if (!on) {
                            applyEffectParam(
                                state = state,
                                layer = layer,
                                index = index,
                                instance = instance,
                                select = select,
                                param = modeParam,
                                text = formatFloats(floatArrayOf(modeIdx.toFloat())),
                                gesture = false,
                            )
                        }
                    },
                contentAlignment = Alignment.Center,
            ) {
                Text(
                    text = title,
                    color = if (on) Am.Accent else Am.OnDark,
                    fontSize = if (rail) 13.sp else 12.sp,
                    fontWeight = if (on) FontWeight.SemiBold else FontWeight.Normal,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis,
                )
            }
        }
    }
}

@Composable
private fun BgModelReadyRow(state: EditorState, enabled: Boolean) {
    val context = LocalContext.current
    val scope = rememberCoroutineScope()
    val rail = LocalRail.current
    var missing by remember { mutableStateOf(BackgroundRemoval.missingBytes(context)) }
    if (missing <= 0L) return
    var loading by remember { mutableStateOf(false) }
    var progress by remember { mutableFloatStateOf(0f) }
    var errorText by remember { mutableStateOf<String?>(null) }

    Column(
        modifier = Modifier
            .fillMaxWidth()
            .padding(horizontal = if (rail) 10.dp else 8.dp, vertical = 4.dp)
            .clip(BgRemoveModeShape)
            .background(Color(0x28000000))
            .padding(horizontal = 10.dp, vertical = 8.dp)
            .alpha(if (enabled) 1f else 0.35f),
        verticalArrangement = Arrangement.spacedBy(6.dp),
    ) {
        Row(
            modifier = Modifier.fillMaxWidth(),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(8.dp),
        ) {
            Text(
                text = if (loading) "Downloading AI Matting Model…" else "AI Matting Model Required (2.9 MB)",
                modifier = Modifier.weight(1f),
                color = Am.OnDark,
                fontSize = if (rail) 12.5.sp else 11.5.sp,
                maxLines = 2,
                overflow = TextOverflow.Ellipsis,
            )
            Box(
                modifier = Modifier
                    .clip(PanelShape)
                    .background(if (loading) Am.FieldHi.copy(alpha = 0.4f) else Am.Accent)
                    .clickable(enabled = enabled && !loading) {
                        loading = true
                        errorText = null
                        progress = 0f
                        scope.launch {
                            try {
                                val ok = BackgroundRemoval.ensureReady(context) { fraction ->
                                    progress = fraction.coerceIn(0f, 1f)
                                }
                                missing = BackgroundRemoval.missingBytes(context)
                                if (ok) state.engine.setScene(state.scene)
                            } catch (e: CancellationException) {
                                throw e
                            } catch (e: Exception) {
                                errorText = e.message ?: "Download failed"
                            } finally {
                                loading = false
                            }
                        }
                    }
                    .padding(horizontal = 10.dp, vertical = 5.dp),
                contentAlignment = Alignment.Center,
            ) {
                Text(
                    text = if (loading) "${(progress * 100f).roundToInt()}%" else "Download",
                    color = if (loading) Am.OnDark else Am.OnAccent,
                    fontSize = 11.5.sp,
                    fontWeight = FontWeight.SemiBold,
                    maxLines = 1,
                )
            }
        }
        if (loading) {
            LinearProgressIndicator(
                progress = { progress },
                modifier = Modifier.fillMaxWidth().clip(RoundedCornerShape(4.dp)),
                color = Am.Accent,
            )
        }
        errorText?.let { err ->
            Text(text = err, color = Am.Warning, fontSize = 11.sp, maxLines = 2)
        }
    }
}

@Composable
private fun ObjectHintRow(
    state: EditorState,
    layer: Layer,
    instance: XmlNode,
    definition: EffectDefinition,
    enabled: Boolean,
    select: (EffectParam?) -> Unit,
) {
    val index = state.effectIndex
    val rail = LocalRail.current
    val shape = bgParamInt(definition, instance, layer, "objShape", 0).coerceIn(0, 2)
    val pathParam = definition.params.firstOrNull { it.id == "objPath" }
    val hasPath = pathParam != null && effectParamRaw(instance, layer, pathParam).isNotBlank()
    Row(
        modifier = Modifier
            .fillMaxWidth()
            .padding(horizontal = if (rail) 12.dp else 8.dp, vertical = 5.dp)
            .alpha(if (enabled) 1f else 0.35f),
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(8.dp),
    ) {
        Text(
            text = if (shape == 2) "Drag on preview to paint over object" else "Keyframe X/Y to follow moving objects in video",
            modifier = Modifier.weight(1f),
            color = Am.Caption,
            fontSize = if (rail) 12.sp else 11.sp,
            lineHeight = 14.sp,
            maxLines = 2,
        )
        if (shape == 2 && pathParam != null) {
            Box(
                modifier = Modifier
                    .clip(PanelShape)
                    .background(if (hasPath) Color(0x33FF3B30) else Am.FieldHi.copy(alpha = 0.25f))
                    .clickable(enabled = enabled && hasPath) {
                        applyEffectParam(state, layer, index, instance, select, pathParam, "", false)
                    }
                    .padding(horizontal = 9.dp, vertical = 5.dp),
                contentAlignment = Alignment.Center,
            ) {
                Text(
                    text = "Clear Path",
                    color = if (hasPath) Color(0xFFFF6B63) else Am.Caption,
                    fontSize = 11.sp,
                    fontWeight = FontWeight.Medium,
                    maxLines = 1,
                )
            }
        }
    }
}

@Composable
internal fun BgRemoveSettingsColumn(
    state: EditorState,
    layer: Layer,
    instance: XmlNode,
    definition: EffectDefinition,
    enabled: Boolean,
    active: EffectParam?,
    select: (EffectParam?) -> Unit,
) {
    val index = state.effectIndex
    val mode = bgParamInt(definition, instance, layer, "mode", 0).coerceIn(0, 1)
    val params = visibleBgRemoveParams(definition, instance, layer)
    CompositionLocalProvider(LocalRowCut provides 0.dp) {
        BgRemoveModeTabs(state, layer, instance, definition, enabled, select)
        if (mode == 0) {
            BgModelReadyRow(state, enabled)
        } else {
            ObjectHintRow(state, layer, instance, definition, enabled, select)
        }
        params.forEach { param ->
            key(param.id) {
                EffectRow(
                    state = state,
                    layer = layer,
                    instance = instance,
                    definition = definition,
                    param = param,
                    raw = effectParamRaw(instance, layer, param),
                    enabled = enabled,
                    active = active,
                    select = select,
                ) { p, text, gesture ->
                    applyEffectParam(state, layer, index, instance, select, p, text, gesture)
                }
            }
        }
    }
}

internal fun LazyListScope.bgRemoveSettingsItems(
    state: EditorState,
    layer: Layer,
    instance: XmlNode,
    definition: EffectDefinition,
    enabled: Boolean,
    active: EffectParam?,
    select: (EffectParam?) -> Unit,
) {
    val index = state.effectIndex
    val mode = bgParamInt(definition, instance, layer, "mode", 0).coerceIn(0, 1)
    val params = visibleBgRemoveParams(definition, instance, layer)
    item(key = "bgremove:mode") {
        BgRemoveModeTabs(state, layer, instance, definition, enabled, select)
    }
    if (mode == 0) {
        item(key = "bgremove:model") {
            BgModelReadyRow(state, enabled)
        }
    } else {
        item(key = "bgremove:hint") {
            ObjectHintRow(state, layer, instance, definition, enabled, select)
        }
    }
    params.forEach { param ->
        item(key = param.id) {
            CompositionLocalProvider(LocalRowCut provides 0.dp) {
                EffectRow(
                    state = state,
                    layer = layer,
                    instance = instance,
                    definition = definition,
                    param = param,
                    raw = effectParamRaw(instance, layer, param),
                    enabled = enabled,
                    active = active,
                    select = select,
                ) { p, text, gesture ->
                    applyEffectParam(state, layer, index, instance, select, p, text, gesture)
                }
            }
        }
    }
}
