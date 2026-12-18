package app.absentmotion.ui.editor.panels

import androidx.annotation.StringRes
import androidx.compose.animation.AnimatedVisibility
import androidx.compose.animation.expandVertically
import androidx.compose.animation.fadeIn
import androidx.compose.animation.fadeOut
import androidx.compose.animation.shrinkVertically
import androidx.compose.foundation.ScrollState
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.BasicTextField
import androidx.compose.material3.Icon
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.SideEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateMapOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.alpha
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.SolidColor
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.collapse
import androidx.compose.ui.semantics.expand
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import app.absentmotion.R
import app.absentmotion.editor.EditorState
import app.absentmotion.editor.KeyTarget
import app.absentmotion.editor.editSelected
import app.absentmotion.editor.hintEasing
import app.absentmotion.editor.onKeyframe
import app.absentmotion.editor.openEasing
import app.absentmotion.editor.stepBack
import app.absentmotion.editor.toggleKeyframe
import app.absentmotion.effects.EffectParam
import app.absentmotion.library.BuiltInTextAnimatorPreset
import app.absentmotion.library.BuiltInTextAnimatorPresets
import app.absentmotion.library.TextAnimatorPresetStore
import app.absentmotion.library.UserTextAnimatorPreset
import app.absentmotion.library.withTextAnimPresetApplied
import app.absentmotion.model.AnchorPointGrouping
import app.absentmotion.model.Layer
import app.absentmotion.model.PropRef
import app.absentmotion.model.TEXT_ANIM_CONFIG
import app.absentmotion.model.TextAnimProp
import app.absentmotion.model.XmlNode
import app.absentmotion.model.anchorPointGrouping
import app.absentmotion.model.defaultTextAnimConfigNode
import app.absentmotion.model.element
import app.absentmotion.model.finiteFloat
import app.absentmotion.model.formatFloats
import app.absentmotion.model.isKeyframed
import app.absentmotion.model.nextTextAnimatorName
import app.absentmotion.model.perCharacter3D
import app.absentmotion.model.textAnimGroupingAlignmentRef
import app.absentmotion.model.textAnimPropRef
import app.absentmotion.model.textAnimSelectorRef
import app.absentmotion.model.textAnimators
import app.absentmotion.model.textPropNodes
import app.absentmotion.model.textSelectors
import app.absentmotion.model.valueAt
import app.absentmotion.model.withAnchorPointGrouping
import app.absentmotion.model.withPerCharacter3D
import app.absentmotion.model.withTextAnimatorAdded
import app.absentmotion.model.withTextAnimatorDuplicated
import app.absentmotion.model.withTextAnimatorEnabled
import app.absentmotion.model.withTextAnimatorRemoved
import app.absentmotion.model.withTextAnimatorRenamed
import app.absentmotion.model.withTextPropRemoved
import app.absentmotion.model.withTextPropsAdded
import app.absentmotion.model.withTextSelectorAdded
import app.absentmotion.model.withTextSelectorAttr
import app.absentmotion.model.withTextSelectorRemoved
import app.absentmotion.model.withValue
import app.absentmotion.platform.LocalContext
import app.absentmotion.ui.AppDialog
import app.absentmotion.ui.HoldName
import app.absentmotion.ui.editor.DropOrRise
import app.absentmotion.ui.editor.LocalRail
import app.absentmotion.ui.editor.MenuPopup
import app.absentmotion.ui.editor.MenuRow
import app.absentmotion.ui.editor.MotionSheet
import app.absentmotion.ui.editor.PanelHeight
import app.absentmotion.ui.editor.PanelIcons
import app.absentmotion.ui.editor.RecordingKeyframeButton
import app.absentmotion.ui.editor.deskVerticalScroll
import app.absentmotion.ui.editor.effects.EffectIcons
import app.absentmotion.ui.home.DialogPill
import app.absentmotion.ui.theme.Am
import app.absentmotion.ui.theme.Motion
import app.absentmotion.ui.theme.Presence
import app.absentmotion.ui.theme.withUiFont
import kotlinx.coroutines.launch

private enum class AnimateSubMenu { None, FillColor, StrokeColor }

@Composable
internal fun TextAnimatorPanel(state: EditorState, modifier: Modifier) {
    val layer = state.selected ?: return
    if (layer.kind != "text") return

    var activeTarget by remember(layer.id) { mutableStateOf<KeyTarget?>(null) }
    val resolvedTarget = activeTarget?.takeIf { layer.element(it.ref) != null }
    SideEffect { state.keyTarget = resolvedTarget }
    DisposableEffect(layer.id) {
        onDispose {
            if (state.keyTarget === resolvedTarget) state.keyTarget = null
        }
    }

    if (state.easingOpen && !LocalRail.current) {
        EasingPanel(state, modifier)
        return
    }

    var presetSheetOpen by remember(layer.id) { mutableStateOf(false) }
    if (presetSheetOpen) {
        TextAnimatorPresetSheet(state, layer) { presetSheetOpen = false }
    }

    val content: @Composable (Modifier) -> Unit = { bodyModifier ->
        TextAnimatorBody(
            state = state,
            layer = layer,
            activeRef = resolvedTarget?.ref,
            onSelectTarget = { activeTarget = it },
            onOpenPresets = { presetSheetOpen = true },
            modifier = bodyModifier,
        )
    }

    if (LocalRail.current) {
        content(modifier.background(Am.Panel))
    } else {
        Row(modifier.background(Am.Panel)) {
            Column(Modifier.width(168.px).heightIn(max = PanelHeight).fillMaxHeight()) {
                EffectFrameButton(PanelIcons.Back, stringResource(R.string.topbar_back), Modifier.weight(1f)) { state.stepBack() }
                val onKey = resolvedTarget != null && layer.onKeyframe(resolvedTarget.ref)
                RecordingKeyframeButton(state, Modifier.weight(1f).fillMaxWidth(), resolvedTarget != null, { state.toggleKeyframe() }) {
                    val desc = stringResource(if (onKey) R.string.a11y_remove_keyframe else R.string.a11y_add_keyframe)
                    Icon(if (onKey) PanelIcons.KeyframeRemove else PanelIcons.Keyframe, desc, Modifier.size(24.dp), tint = Am.OnDark)
                    HoldName(desc)
                }
                EffectFrameButton(PanelIcons.Easing, stringResource(R.string.a11y_easing), Modifier.weight(1f), resolvedTarget != null) {
                    val current = resolvedTarget
                    if (current != null) state.openEasing(layer, current.ref) else state.hintEasing(0)
                }
            }
            content(Modifier.weight(1f).fillMaxHeight())
        }
    }
}

@Composable
private fun TextAnimatorBody(
    state: EditorState,
    layer: Layer,
    activeRef: PropRef?,
    onSelectTarget: (KeyTarget?) -> Unit,
    onOpenPresets: () -> Unit,
    modifier: Modifier,
) {
    val rail = LocalRail.current
    val animators = layer.textAnimators
    val perChar3D = layer.perCharacter3D
    val expandedMap = remember(layer.id) { mutableStateMapOf<String, Boolean>() }
    val scroll = remember(layer.id) { ScrollState(0) }

    var animateMenuOpen by remember { mutableStateOf(false) }
    var animateSubMenu by remember { mutableStateOf(AnimateSubMenu.None) }
    var renameIndex by remember { mutableStateOf<Int?>(null) }

    renameIndex?.let { idx ->
        val anim = animators.getOrNull(idx)
        if (anim != null) {
            TextAnimatorNameDialog(
                title = stringResource(R.string.text_animator_rename_title),
                initial = anim["name"].orEmpty(),
                confirmLabel = stringResource(R.string.done),
                onDismiss = { renameIndex = null },
                onConfirm = { next ->
                    state.editSelected { it.withTextAnimatorRenamed(idx, next) }
                    renameIndex = null
                },
            )
        } else {
            renameIndex = null
        }
    }

    Column(modifier) {
        Row(
            Modifier
                .fillMaxWidth()
                .height(if (rail) 48.dp else 42.dp)
                .background(Color(0x26000000))
                .padding(horizontal = 8.dp),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(8.dp),
        ) {
            HeaderPill(stringResource(R.string.text_animator_preset), Modifier.weight(1f), onClick = onOpenPresets)
            Box(Modifier.weight(1f)) {
                HeaderPill(stringResource(R.string.text_animator_animate), Modifier.fillMaxWidth()) {
                    animateSubMenu = AnimateSubMenu.None
                    animateMenuOpen = true
                }
                Presence(animateMenuOpen) {
                    val template = stringResource(R.string.text_animator_numbered, "%1\$s")
                    AddAnimatorMenu(
                        perChar3D = perChar3D,
                        subMenu = animateSubMenu,
                        includeSelectorActions = false,
                        onSubMenuChange = { animateSubMenu = it },
                        onTogglePerChar3D = {
                            state.editSelected { it.withPerCharacter3D(!it.perCharacter3D) }
                        },
                        onAddRangeSelector = {},
                        onAddWigglySelector = {},
                        onPickProps = { chosen ->
                            animateMenuOpen = false
                            animateSubMenu = AnimateSubMenu.None
                            val nextName = nextTextAnimatorName(layer.textAnimators) { n -> template.replace("%1\$s", n.toString()) }
                            state.editSelected { cur ->
                                val updated = cur.withTextAnimatorAdded(nextName, chosen)
                                val newIdx = updated.textAnimators.lastIndex
                                expandedMap[updated.textAnimators[newIdx]["id"] ?: "$newIdx"] = true
                                updated
                            }
                        },
                        onDismiss = {
                            animateMenuOpen = false
                            animateSubMenu = AnimateSubMenu.None
                        },
                    )
                }
            }
            if (perChar3D) {
                Box(
                    Modifier
                        .clip(RoundedCornerShape(6.dp))
                        .background(Am.Accent.copy(alpha = 0.2f))
                        .padding(horizontal = 7.dp, vertical = 4.dp),
                    contentAlignment = Alignment.Center,
                ) {
                    Text(stringResource(R.string.text_animator_3d_badge), color = Am.Accent, fontSize = 11.sp, fontWeight = FontWeight.Bold)
                }
            }
        }

        Column(Modifier.fillMaxWidth().weight(1f).deskVerticalScroll(scroll)) {
            val moreOpen = expandedMap["moreOptions"] ?: false
            SectionHeaderRow(
                title = stringResource(R.string.text_animator_more),
                open = moreOpen,
                onToggle = { expandedMap["moreOptions"] = !moreOpen },
            )
            AnimatedVisibility(
                visible = moreOpen,
                enter = expandVertically(tweenOut()) + fadeIn(tweenOut()),
                exit = shrinkVertically(tweenIn()) + fadeOut(tweenIn()),
            ) {
                Column(Modifier.fillMaxWidth().background(Color(0x12000000)).padding(bottom = 4.dp)) {
                    val groupingParam = EffectParam(
                        id = "anchorPointGrouping",
                        label = stringResource(R.string.text_animator_anchor_grouping),
                        type = "choice",
                        kind = "choice",
                        default = "0",
                        options = listOf(
                            stringResource(R.string.text_animator_group_character),
                            stringResource(R.string.text_animator_group_word),
                            stringResource(R.string.text_animator_group_line),
                            stringResource(R.string.text_animator_group_all),
                        ),
                    )
                    EffectChoice(groupingParam, layer.anchorPointGrouping.xml.toString(), true, "textanimator") { next ->
                        val g = AnchorPointGrouping.fromXml((next.finiteFloat() ?: 0f).toInt())
                        state.editSelected { it.withAnchorPointGrouping(g) }
                    }

                    val alignRef = textAnimGroupingAlignmentRef()
                    val alignParam = EffectParam(
                        id = "groupingAlignment",
                        label = stringResource(R.string.text_animator_grouping_alignment),
                        type = "vec2",
                        kind = "point",
                        default = "0.000000,0.000000",
                        min = -1f,
                        max = 1f,
                        step = 0.01f,
                        percent = true,
                    )
                    val alignNode = layer.element(alignRef)
                    val alignRaw = alignNode?.valueAt(layer.t) ?: "0.000000,0.000000"
                    EffectNumbers(
                        state = state,
                        param = alignParam,
                        raw = alignRaw,
                        enabled = true,
                        active = activeRef == alignRef,
                        select = { onSelectTarget(KeyTarget(alignRef, "0.000000,0.000000", "vec2")) },
                        keyframed = alignNode?.isKeyframed == true,
                    ) { next, gesture ->
                        val key = if (gesture) "textanim-group-align" else null
                        state.editSelected(key) { cur ->
                            val base = cur.textAnimConfig ?: defaultTextAnimConfigNode()
                            cur.copy(node = cur.node.withChild(TEXT_ANIM_CONFIG, base)).withValue(alignRef, next, "vec2")
                        }
                    }
                }
            }

            if (animators.isEmpty()) {
                Box(Modifier.fillMaxWidth().padding(horizontal = 20.dp, vertical = 28.dp), contentAlignment = Alignment.Center) {
                    Text(
                        stringResource(R.string.text_animator_empty),
                        color = Am.Caption,
                        fontSize = 13.sp,
                        textAlign = TextAlign.Center,
                        lineHeight = 18.sp,
                    )
                }
            }

            animators.forEachIndexed { animIdx, anim ->
                val animId = anim["id"] ?: "$animIdx"
                val animOpen = expandedMap[animId] ?: true
                val animEnabled = anim["enabled"] != "false"
                val animName = anim["name"]?.takeIf { it.isNotBlank() } ?: stringResource(R.string.text_animator_numbered, (animIdx + 1).toString())

                AnimatorCard(
                    state = state,
                    layer = layer,
                    anim = anim,
                    animIdx = animIdx,
                    animId = animId,
                    animName = animName,
                    animOpen = animOpen,
                    animEnabled = animEnabled,
                    perChar3D = perChar3D,
                    activeRef = activeRef,
                    expandedMap = expandedMap,
                    onToggleOpen = { expandedMap[animId] = !animOpen },
                    onToggleEnabled = { state.editSelected { it.withTextAnimatorEnabled(animIdx, !animEnabled) } },
                    onDuplicate = { state.editSelected { it.withTextAnimatorDuplicated(animIdx) } },
                    onRename = { renameIndex = animIdx },
                    onDelete = { state.editSelected { it.withTextAnimatorRemoved(animIdx) } },
                    onSelectTarget = onSelectTarget,
                )
            }
        }
    }
}

@Composable
private fun HeaderPill(label: String, modifier: Modifier, onClick: () -> Unit) {
    Box(
        modifier
            .height(30.dp)
            .clip(RoundedCornerShape(7.dp))
            .background(Am.FieldHi.copy(alpha = 0.55f))
            .clickable(role = Role.Button, onClick = onClick)
            .padding(horizontal = 10.dp),
        contentAlignment = Alignment.Center,
    ) {
        Text(label, color = Am.OnDark, fontSize = 13.sp, fontWeight = FontWeight.Medium, maxLines = 1, overflow = TextOverflow.Ellipsis)
    }
}

@Composable
private fun SectionHeaderRow(title: String, open: Boolean, onToggle: () -> Unit) {
    val rail = LocalRail.current
    Column(Modifier.fillMaxWidth()) {
        Box(Modifier.fillMaxWidth().height(1.dp).background(Color(0x40000000)))
        Row(
            Modifier
                .fillMaxWidth()
                .height(if (rail) 42.dp else 36.dp)
                .background(Color(0x1F000000))
                .semantics { if (open) collapse { onToggle(); true } else expand { onToggle(); true } }
                .clickable(role = Role.Button, onClick = onToggle)
                .padding(horizontal = if (rail) 12.dp else 8.dp),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            Icon(if (open) EffectIcons.Expanded else EffectIcons.Expand, null, Modifier.size(18.dp), tint = Am.OnDark)
            Text(title, Modifier.weight(1f).padding(start = 8.dp), color = Am.OnDark, fontSize = if (rail) 14.sp else 13.sp, maxLines = 1, overflow = TextOverflow.Ellipsis)
        }
    }
}

@Composable
private fun AnimatorCard(
    state: EditorState,
    layer: Layer,
    anim: XmlNode,
    animIdx: Int,
    animId: String,
    animName: String,
    animOpen: Boolean,
    animEnabled: Boolean,
    perChar3D: Boolean,
    activeRef: PropRef?,
    expandedMap: MutableMap<String, Boolean>,
    onToggleOpen: () -> Unit,
    onToggleEnabled: () -> Unit,
    onDuplicate: () -> Unit,
    onRename: () -> Unit,
    onDelete: () -> Unit,
    onSelectTarget: (KeyTarget?) -> Unit,
) {
    var addOpen by remember(animId) { mutableStateOf(false) }
    var subMenu by remember(animId) { mutableStateOf(AnimateSubMenu.None) }
    var moreOpen by remember(animId) { mutableStateOf(false) }
    val rail = LocalRail.current

    Column(Modifier.padding(horizontal = 8.dp, vertical = 5.dp).fillMaxWidth().clip(RoundedCornerShape(8.dp)).background(Am.Field)) {
        Row(
            Modifier
                .fillMaxWidth()
                .height(if (rail) 44.dp else 38.dp)
                .background(Color(0x28000000))
                .clickable(role = Role.Button, onClick = onToggleOpen)
                .padding(start = 8.dp, end = 4.dp),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            Icon(if (animOpen) EffectIcons.Expanded else EffectIcons.Expand, null, Modifier.size(18.dp), tint = Am.OnDark)
            Text(
                animName,
                Modifier.weight(1f).padding(start = 6.dp).alpha(if (animEnabled) 1f else 0.45f),
                color = Am.OnDark,
                fontSize = 14.sp,
                fontWeight = FontWeight.Medium,
                maxLines = 1,
                overflow = TextOverflow.Ellipsis,
            )
            Box(Modifier.size(32.dp).clickable(role = Role.Switch, onClick = onToggleEnabled), contentAlignment = Alignment.Center) {
                Icon(
                    if (animEnabled) EffectIcons.Eye else EffectIcons.EyeOff,
                    stringResource(R.string.effects_visibility),
                    Modifier.size(18.dp),
                    tint = if (animEnabled) Am.OnDark else Am.Caption,
                )
            }
            Box(Modifier.size(32.dp)) {
                Box(
                    Modifier.fillMaxSize().clickable(role = Role.Button) {
                        subMenu = AnimateSubMenu.None
                        addOpen = true
                    },
                    contentAlignment = Alignment.Center,
                ) {
                    Icon(EffectIcons.Add, stringResource(R.string.text_animator_add_property), Modifier.size(18.dp), tint = Am.Accent)
                }
                Presence(addOpen) {
                    AddAnimatorMenu(
                        perChar3D = perChar3D,
                        subMenu = subMenu,
                        includeSelectorActions = true,
                        onSubMenuChange = { subMenu = it },
                        onTogglePerChar3D = { state.editSelected { it.withPerCharacter3D(!it.perCharacter3D) } },
                        onAddRangeSelector = {
                            addOpen = false
                            state.editSelected { it.withTextSelectorAdded(animIdx, wiggly = false) }
                        },
                        onAddWigglySelector = {
                            addOpen = false
                            state.editSelected { it.withTextSelectorAdded(animIdx, wiggly = true) }
                        },
                        onPickProps = { chosen ->
                            addOpen = false
                            subMenu = AnimateSubMenu.None
                            state.editSelected { it.withTextPropsAdded(animIdx, chosen) }
                        },
                        onDismiss = {
                            addOpen = false
                            subMenu = AnimateSubMenu.None
                        },
                    )
                }
            }
            Box(Modifier.size(32.dp)) {
                Box(Modifier.fillMaxSize().clickable(role = Role.Button) { moreOpen = true }, contentAlignment = Alignment.Center) {
                    Icon(EffectIcons.MoreVert, stringResource(R.string.text_animator_animator_options), Modifier.size(18.dp), tint = Am.OnDark)
                }
                Presence(moreOpen) {
                    MenuPopup(DropOrRise, { moreOpen = false }) {
                        MenuRow(stringResource(R.string.text_animator_duplicate)) { moreOpen = false; onDuplicate() }
                        MenuRow(stringResource(R.string.rename)) { moreOpen = false; onRename() }
                        MenuRow(stringResource(R.string.delete), divider = true) { moreOpen = false; onDelete() }
                    }
                }
            }
        }

        AnimatedVisibility(
            visible = animOpen,
            enter = expandVertically(tweenOut()) + fadeIn(tweenOut()),
            exit = shrinkVertically(tweenIn()) + fadeOut(tweenIn()),
        ) {
            Column(Modifier.fillMaxWidth().padding(bottom = 6.dp).alpha(if (animEnabled) 1f else 0.5f)) {
                val selectors = anim.textSelectors()
                var rangeCount = 0
                var wigglyCount = 0
                selectors.forEachIndexed { selIdx, sel ->
                    val isWiggly = sel["type"] == "wiggly"
                    val labelNum = if (isWiggly) ++wigglyCount else ++rangeCount
                    val selKey = "$animId:sel:$selIdx"
                    val selOpen = expandedMap[selKey] ?: (selIdx == 0)
                    val selTitle = if (isWiggly) {
                        stringResource(R.string.text_animator_wiggly_selector, labelNum.toString())
                    } else {
                        stringResource(R.string.text_animator_range_selector, labelNum.toString())
                    }
                    Row(
                        Modifier
                            .fillMaxWidth()
                            .height(34.dp)
                            .background(Color(0x18000000))
                            .clickable(role = Role.Button) { expandedMap[selKey] = !selOpen }
                            .padding(start = 10.dp, end = 6.dp),
                        verticalAlignment = Alignment.CenterVertically,
                    ) {
                        Icon(if (selOpen) EffectIcons.Expanded else EffectIcons.Expand, null, Modifier.size(16.dp), tint = Am.OnDark)
                        Text(selTitle, Modifier.weight(1f).padding(start = 6.dp), color = Am.OnDark, fontSize = 13.sp, fontWeight = FontWeight.Medium)
                        Box(
                            Modifier.size(28.dp).clickable(role = Role.Button) {
                                state.editSelected { it.withTextSelectorRemoved(animIdx, selIdx) }
                            },
                            contentAlignment = Alignment.Center,
                        ) {
                            Icon(EffectIcons.Close, stringResource(R.string.text_animator_remove_selector), Modifier.size(14.dp), tint = Am.Caption)
                        }
                    }

                    AnimatedVisibility(
                        visible = selOpen,
                        enter = expandVertically(tweenOut()) + fadeIn(tweenOut()),
                        exit = shrinkVertically(tweenIn()) + fadeOut(tweenIn()),
                    ) {
                        if (isWiggly) {
                            WigglySelectorControls(state, layer, animIdx, selIdx, sel, activeRef, onSelectTarget)
                        } else {
                            RangeSelectorControls(state, layer, animIdx, animId, selIdx, sel, expandedMap, activeRef, onSelectTarget)
                        }
                    }
                }

                val props = anim.textPropNodes()
                for (propNode in props) {
                    val prop = TextAnimProp.byKey(propNode.name) ?: continue
                    if (prop.is3dOnly && !perChar3D) continue
                    AnimatorPropertyRow(
                        state = state,
                        layer = layer,
                        animIdx = animIdx,
                        prop = prop,
                        propNode = propNode,
                        perChar3D = perChar3D,
                        activeRef = activeRef,
                        onSelectTarget = onSelectTarget,
                        onRemove = { state.editSelected { it.withTextPropRemoved(animIdx, prop) } },
                    )
                }
            }
        }
    }
}

@Composable
private fun RangeSelectorControls(
    state: EditorState,
    layer: Layer,
    animIdx: Int,
    animId: String,
    selIdx: Int,
    sel: XmlNode,
    expandedMap: MutableMap<String, Boolean>,
    activeRef: PropRef?,
    onSelectTarget: (KeyTarget?) -> Unit,
) {
    val isIndex = (sel["units"]?.toIntOrNull() ?: 0) == 1
    Column(Modifier.fillMaxWidth()) {
        val startParam = if (isIndex) "startIndex" else "start"
        val endParam = if (isIndex) "endIndex" else "end"
        val offsetParam = if (isIndex) "offsetIndex" else "offset"
        val endMax = if (isIndex) 500f else 1f
        val endDefault = if (isIndex) "100.000000" else "1.000000"
        val offsetMin = if (isIndex) -500f else -1f
        val offsetMax = if (isIndex) 500f else 1f
        val step = if (isIndex) 1f else 0.01f
        val percent = !isIndex

        SelectorNumberRow(
            state, layer, animIdx, selIdx, sel, startParam,
            stringResource(R.string.text_animator_sel_start),
            0f, endMax, step, percent, "0.000000", 0f to endMax,
            activeRef, onSelectTarget,
        )
        SelectorNumberRow(
            state, layer, animIdx, selIdx, sel, endParam,
            stringResource(R.string.text_animator_sel_end),
            0f, endMax, step, percent, endDefault, 0f to endMax,
            activeRef, onSelectTarget,
        )
        SelectorNumberRow(
            state, layer, animIdx, selIdx, sel, offsetParam,
            stringResource(R.string.text_animator_sel_offset),
            offsetMin, offsetMax, step, percent, "0.000000", offsetMin to offsetMax,
            activeRef, onSelectTarget,
        )

        val advKey = "$animId:adv:$selIdx"
        val advOpen = expandedMap[advKey] ?: false
        Row(
            Modifier
                .fillMaxWidth()
                .height(32.dp)
                .clickable(role = Role.Button) { expandedMap[advKey] = !advOpen }
                .padding(horizontal = 12.dp),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            Icon(if (advOpen) EffectIcons.Expanded else EffectIcons.Expand, null, Modifier.size(15.dp), tint = Am.Caption)
            Text(stringResource(R.string.text_animator_advanced), Modifier.padding(start = 6.dp), color = Am.Caption, fontSize = 12.sp)
        }
        AnimatedVisibility(
            visible = advOpen,
            enter = expandVertically(tweenOut()) + fadeIn(tweenOut()),
            exit = shrinkVertically(tweenIn()) + fadeOut(tweenIn()),
        ) {
            Column(Modifier.fillMaxWidth().padding(bottom = 4.dp)) {
                SelectorChoiceRow(
                    label = stringResource(R.string.text_animator_sel_units),
                    options = listOf(stringResource(R.string.text_animator_sel_unit_percent), stringResource(R.string.text_animator_sel_unit_index)),
                    current = (sel["units"]?.toIntOrNull() ?: 0).toString(),
                ) { next -> state.editSelected { it.withTextSelectorAttr(animIdx, selIdx, "units", next) } }

                SelectorChoiceRow(
                    label = stringResource(R.string.text_animator_sel_based_on),
                    options = basedOnOptions(),
                    current = (sel["basedOn"]?.toIntOrNull() ?: 0).toString(),
                ) { next -> state.editSelected { it.withTextSelectorAttr(animIdx, selIdx, "basedOn", next) } }

                SelectorChoiceRow(
                    label = stringResource(R.string.text_animator_sel_mode),
                    options = selectorModeOptions(),
                    current = (sel["mode"]?.toIntOrNull() ?: 0).toString(),
                ) { next -> state.editSelected { it.withTextSelectorAttr(animIdx, selIdx, "mode", next) } }

                SelectorNumberRow(
                    state, layer, animIdx, selIdx, sel, "amount",
                    stringResource(R.string.text_animator_sel_amount),
                    -2f, 2f, 0.01f, true, "1.000000", -1f to 1f,
                    activeRef, onSelectTarget,
                )

                SelectorChoiceRow(
                    label = stringResource(R.string.text_animator_sel_shape),
                    options = listOf(
                        stringResource(R.string.text_animator_shape_square),
                        stringResource(R.string.text_animator_shape_ramp_up),
                        stringResource(R.string.text_animator_shape_ramp_down),
                        stringResource(R.string.text_animator_shape_triangle),
                        stringResource(R.string.text_animator_shape_round),
                        stringResource(R.string.text_animator_shape_smooth),
                    ),
                    current = (sel["shape"]?.toIntOrNull() ?: 0).toString(),
                ) { next -> state.editSelected { it.withTextSelectorAttr(animIdx, selIdx, "shape", next) } }

                SelectorNumberRow(
                    state, layer, animIdx, selIdx, sel, "smoothness",
                    stringResource(R.string.text_animator_sel_smoothness),
                    0f, 1f, 0.01f, true, "1.000000", 0f to 1f,
                    activeRef, onSelectTarget,
                )
                SelectorNumberRow(
                    state, layer, animIdx, selIdx, sel, "easeHigh",
                    stringResource(R.string.text_animator_sel_ease_high),
                    -1f, 1f, 0.01f, true, "0.000000", -1f to 1f,
                    activeRef, onSelectTarget,
                )
                SelectorNumberRow(
                    state, layer, animIdx, selIdx, sel, "easeLow",
                    stringResource(R.string.text_animator_sel_ease_low),
                    -1f, 1f, 0.01f, true, "0.000000", -1f to 1f,
                    activeRef, onSelectTarget,
                )
                Row(
                    Modifier.fillMaxWidth().height(38.dp).padding(horizontal = 8.dp),
                    verticalAlignment = Alignment.CenterVertically,
                ) {
                    Text(stringResource(R.string.text_animator_sel_randomize_order), Modifier.weight(1f), color = Am.OnDark, fontSize = 13.sp)
                    PanelSwitch(sel["randomizeOrder"] == "true") { on ->
                        state.editSelected { it.withTextSelectorAttr(animIdx, selIdx, "randomizeOrder", on.toString()) }
                    }
                }
                SelectorNumberRow(
                    state, layer, animIdx, selIdx, sel, "randomSeed",
                    stringResource(R.string.text_animator_sel_random_seed),
                    0f, 9999f, 1f, false, "0.000000", null,
                    activeRef, onSelectTarget,
                )
            }
        }
    }
}

@Composable
private fun WigglySelectorControls(
    state: EditorState,
    layer: Layer,
    animIdx: Int,
    selIdx: Int,
    sel: XmlNode,
    activeRef: PropRef?,
    onSelectTarget: (KeyTarget?) -> Unit,
) {
    Column(Modifier.fillMaxWidth()) {
        SelectorChoiceRow(
            label = stringResource(R.string.text_animator_sel_mode),
            options = selectorModeOptions(),
            current = (sel["mode"]?.toIntOrNull() ?: 2).toString(),
        ) { next -> state.editSelected { it.withTextSelectorAttr(animIdx, selIdx, "mode", next) } }

        SelectorNumberRow(
            state, layer, animIdx, selIdx, sel, "maxAmount",
            stringResource(R.string.text_animator_wiggly_max_amount),
            -2f, 2f, 0.01f, true, "1.000000", -2f to 2f,
            activeRef, onSelectTarget,
        )
        SelectorNumberRow(
            state, layer, animIdx, selIdx, sel, "minAmount",
            stringResource(R.string.text_animator_wiggly_min_amount),
            -2f, 2f, 0.01f, true, "-1.000000", -2f to 2f,
            activeRef, onSelectTarget,
        )
        SelectorChoiceRow(
            label = stringResource(R.string.text_animator_sel_based_on),
            options = basedOnOptions(),
            current = (sel["basedOn"]?.toIntOrNull() ?: 0).toString(),
        ) { next -> state.editSelected { it.withTextSelectorAttr(animIdx, selIdx, "basedOn", next) } }

        SelectorNumberRow(
            state, layer, animIdx, selIdx, sel, "wigglesPerSecond",
            stringResource(R.string.text_animator_wiggly_wps),
            0f, 50f, 0.1f, false, "2.000000", 0f to 20f,
            activeRef, onSelectTarget,
        )
        SelectorNumberRow(
            state, layer, animIdx, selIdx, sel, "correlation",
            stringResource(R.string.text_animator_wiggly_correlation),
            0f, 1f, 0.01f, true, "0.500000", 0f to 1f,
            activeRef, onSelectTarget,
        )
        SelectorNumberRow(
            state, layer, animIdx, selIdx, sel, "temporalPhase",
            stringResource(R.string.text_animator_wiggly_temporal_phase),
            -3600f, 3600f, 1f, false, "0.000000", -360f to 360f,
            activeRef, onSelectTarget, kind = "angle",
        )
        SelectorNumberRow(
            state, layer, animIdx, selIdx, sel, "spatialPhase",
            stringResource(R.string.text_animator_wiggly_spatial_phase),
            -3600f, 3600f, 1f, false, "0.000000", -360f to 360f,
            activeRef, onSelectTarget, kind = "angle",
        )
        Row(
            Modifier.fillMaxWidth().height(38.dp).padding(horizontal = 8.dp),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            Text(stringResource(R.string.text_animator_wiggly_lock_dimensions), Modifier.weight(1f), color = Am.OnDark, fontSize = 13.sp)
            PanelSwitch(sel["lockDimensions"] == "true") { on ->
                state.editSelected { it.withTextSelectorAttr(animIdx, selIdx, "lockDimensions", on.toString()) }
            }
        }
        SelectorNumberRow(
            state, layer, animIdx, selIdx, sel, "randomSeed",
            stringResource(R.string.text_animator_sel_random_seed),
            0f, 9999f, 1f, false, "0.000000", null,
            activeRef, onSelectTarget,
        )
    }
}

@Composable
private fun SelectorNumberRow(
    state: EditorState,
    layer: Layer,
    animIdx: Int,
    selIdx: Int,
    sel: XmlNode,
    paramKey: String,
    label: String,
    min: Float,
    max: Float,
    step: Float,
    percent: Boolean,
    defaultVal: String,
    slider: Pair<Float, Float>?,
    activeRef: PropRef?,
    onSelectTarget: (KeyTarget?) -> Unit,
    kind: String = "float",
) {
    val ref = textAnimSelectorRef(animIdx, selIdx, paramKey)
    val childNode = sel.child(paramKey)
    val raw = childNode?.valueAt(layer.t) ?: defaultVal
    val param = EffectParam(
        id = "$animIdx-$selIdx-$paramKey",
        label = label,
        type = if (kind == "angle") "angle" else "float",
        kind = kind,
        default = defaultVal,
        min = min,
        max = max,
        step = step,
        percent = percent,
        slider = slider,
    )
    EffectNumbers(
        state = state,
        param = param,
        raw = raw,
        enabled = true,
        active = activeRef == ref,
        select = { onSelectTarget(KeyTarget(ref, defaultVal, param.type)) },
        keyframed = childNode?.isKeyframed == true,
    ) { next, gesture ->
        val key = if (gesture) "textanim-$animIdx-$selIdx-$paramKey" else null
        state.editSelected(key) { cur -> cur.withValue(ref, next, param.type) }
    }
}

@Composable
private fun SelectorChoiceRow(label: String, options: List<String>, current: String, onPick: (String) -> Unit) {
    val param = EffectParam(id = label, label = label, type = "choice", kind = "choice", default = "0", options = options)
    EffectChoice(param, current, true, "textanimator") { next ->
        onPick((next.finiteFloat() ?: 0f).toInt().toString())
    }
}

@Composable
private fun AnimatorPropertyRow(
    state: EditorState,
    layer: Layer,
    animIdx: Int,
    prop: TextAnimProp,
    propNode: XmlNode,
    perChar3D: Boolean,
    activeRef: PropRef?,
    onSelectTarget: (KeyTarget?) -> Unit,
    onRemove: () -> Unit,
) {
    val label = stringResource(propLabelRes(prop))
    val ref = textAnimPropRef(animIdx, prop)
    val raw = propNode.valueAt(layer.t) ?: prop.defaultVal
    val kind = when (prop.type) {
        "color" -> "color"
        "choice" -> "choice"
        "angle" -> "angle"
        "vec2" -> "point"
        "vec3" -> if (prop.visibleComponents(perChar3D) >= 3) "xyz" else "point"
        else -> "float"
    }
    val options = when (prop) {
        TextAnimProp.CharacterRange -> listOf(
            stringResource(R.string.text_animator_char_range_preserve),
            stringResource(R.string.text_animator_char_range_full),
        )
        TextAnimProp.CharacterAlignment -> listOf(
            stringResource(R.string.text_animator_char_align_kerning),
            stringResource(R.string.text_animator_char_align_left),
            stringResource(R.string.text_animator_char_align_right),
        )
        else -> emptyList()
    }
    val param = EffectParam(
        id = "$animIdx-${prop.key}",
        label = label,
        type = prop.type,
        kind = kind,
        default = prop.defaultVal,
        min = prop.min,
        max = prop.max,
        step = prop.step,
        percent = prop.percent,
        pixels = prop == TextAnimProp.AnchorPoint || prop == TextAnimProp.Position || prop == TextAnimProp.StrokeWidth || prop == TextAnimProp.TrackingAmount || prop == TextAnimProp.Blur,
        slider = prop.slider,
        options = options,
    )

    Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
        Box(Modifier.weight(1f)) {
            when (kind) {
                "color" -> EffectColor(
                    state = state,
                    layerId = layer.id,
                    effectIndex = Int.MAX_VALUE,
                    keying = false,
                    param = param,
                    raw = raw,
                    enabled = true,
                    active = activeRef == ref,
                    keyed = propNode.isKeyframed,
                    select = { onSelectTarget(KeyTarget(ref, prop.defaultVal, prop.type)) },
                ) { next, gesture ->
                    val key = if (gesture) "textanim-$animIdx-${prop.key}" else null
                    state.editSelected(key) { cur -> cur.withValue(ref, next, prop.type) }
                }
                "choice" -> EffectChoice(param, raw, true, "textanimator") { next ->
                    state.editSelected { cur -> cur.withValue(ref, (next.finiteFloat() ?: 0f).toInt().toString(), prop.type) }
                }
                else -> EffectNumbers(
                    state = state,
                    param = param,
                    raw = raw,
                    enabled = true,
                    active = activeRef == ref,
                    select = { onSelectTarget(KeyTarget(ref, prop.defaultVal, prop.type)) },
                    keyframed = propNode.isKeyframed,
                ) { next, gesture ->
                    val stored = if (prop.type == "vec3" && kind == "point") {
                        val nextParts = next.split(',').map { it.trim().finiteFloat() ?: 0f }
                        val curZ = raw.split(',').getOrNull(2)?.trim()?.finiteFloat()
                            ?: if (prop == TextAnimProp.Scale) 1f else 0f
                        formatFloats(floatArrayOf(nextParts.getOrElse(0) { 0f }, nextParts.getOrElse(1) { 0f }, curZ))
                    } else {
                        next
                    }
                    val key = if (gesture) "textanim-$animIdx-${prop.key}" else null
                    state.editSelected(key) { cur -> cur.withValue(ref, stored, prop.type) }
                }
            }
        }
        Box(
            Modifier.size(30.dp).clickable(role = Role.Button, onClick = onRemove),
            contentAlignment = Alignment.Center,
        ) {
            Icon(EffectIcons.Close, stringResource(R.string.text_animator_remove_property, label), Modifier.size(14.dp), tint = Am.Caption)
        }
    }
}

@Composable
private fun AddAnimatorMenu(
    perChar3D: Boolean,
    subMenu: AnimateSubMenu,
    includeSelectorActions: Boolean,
    onSubMenuChange: (AnimateSubMenu) -> Unit,
    onTogglePerChar3D: () -> Unit,
    onAddRangeSelector: () -> Unit,
    onAddWigglySelector: () -> Unit,
    onPickProps: (List<TextAnimProp>) -> Unit,
    onDismiss: () -> Unit,
) {
    MenuPopup(DropOrRise, onDismiss) {
        when (subMenu) {
            AnimateSubMenu.FillColor -> {
                MenuRow(stringResource(R.string.topbar_back), divider = true) { onSubMenuChange(AnimateSubMenu.None) }
                MenuRow(stringResource(R.string.text_animator_prop_rgb)) { onPickProps(listOf(TextAnimProp.FillColor)) }
                MenuRow(stringResource(R.string.text_animator_prop_hue)) { onPickProps(listOf(TextAnimProp.FillHue)) }
                MenuRow(stringResource(R.string.text_animator_prop_saturation)) { onPickProps(listOf(TextAnimProp.FillSaturation)) }
                MenuRow(stringResource(R.string.text_animator_prop_brightness)) { onPickProps(listOf(TextAnimProp.FillBrightness)) }
                MenuRow(stringResource(R.string.text_animator_prop_opacity)) { onPickProps(listOf(TextAnimProp.FillOpacity)) }
            }
            AnimateSubMenu.StrokeColor -> {
                MenuRow(stringResource(R.string.topbar_back), divider = true) { onSubMenuChange(AnimateSubMenu.None) }
                MenuRow(stringResource(R.string.text_animator_prop_rgb)) { onPickProps(listOf(TextAnimProp.StrokeColor)) }
                MenuRow(stringResource(R.string.text_animator_prop_hue)) { onPickProps(listOf(TextAnimProp.StrokeHue)) }
                MenuRow(stringResource(R.string.text_animator_prop_saturation)) { onPickProps(listOf(TextAnimProp.StrokeSaturation)) }
                MenuRow(stringResource(R.string.text_animator_prop_brightness)) { onPickProps(listOf(TextAnimProp.StrokeBrightness)) }
                MenuRow(stringResource(R.string.text_animator_prop_opacity)) { onPickProps(listOf(TextAnimProp.StrokeOpacity)) }
            }
            AnimateSubMenu.None -> {
                Column(Modifier.heightIn(max = 310.dp).deskVerticalScroll()) {
                    if (includeSelectorActions) {
                        MenuRow(stringResource(R.string.text_animator_add_range_selector), onClick = onAddRangeSelector)
                        MenuRow(stringResource(R.string.text_animator_add_wiggly_selector), divider = true, onClick = onAddWigglySelector)
                    }
                    MenuRow(stringResource(R.string.text_animator_prop_anchor_point)) { onPickProps(listOf(TextAnimProp.AnchorPoint)) }
                    MenuRow(stringResource(R.string.text_animator_prop_position)) { onPickProps(listOf(TextAnimProp.Position)) }
                    MenuRow(stringResource(R.string.text_animator_prop_scale)) { onPickProps(listOf(TextAnimProp.Scale)) }
                    MenuRow(stringResource(R.string.text_animator_prop_skew)) { onPickProps(listOf(TextAnimProp.Skew)) }
                    MenuRow(stringResource(R.string.text_animator_prop_skew_axis)) { onPickProps(listOf(TextAnimProp.SkewAxis)) }
                    MenuRow(stringResource(R.string.text_animator_prop_rotation)) {
                        val rotProps = if (perChar3D) {
                            listOf(TextAnimProp.XRotation, TextAnimProp.YRotation, TextAnimProp.ZRotation)
                        } else {
                            listOf(TextAnimProp.ZRotation)
                        }
                        onPickProps(rotProps)
                    }
                    MenuRow(stringResource(R.string.text_animator_prop_opacity)) { onPickProps(listOf(TextAnimProp.Opacity)) }
                    MenuRow("${stringResource(R.string.text_animator_prop_fill_color)} \u203A") { onSubMenuChange(AnimateSubMenu.FillColor) }
                    MenuRow("${stringResource(R.string.text_animator_prop_stroke_color)} \u203A") { onSubMenuChange(AnimateSubMenu.StrokeColor) }
                    MenuRow(stringResource(R.string.text_animator_prop_stroke_width)) { onPickProps(listOf(TextAnimProp.StrokeWidth)) }
                    MenuRow(stringResource(R.string.text_animator_prop_tracking)) { onPickProps(listOf(TextAnimProp.TrackingAmount)) }
                    MenuRow(stringResource(R.string.text_animator_prop_char_offset)) { onPickProps(listOf(TextAnimProp.CharacterOffset)) }
                    MenuRow(stringResource(R.string.text_animator_prop_char_value)) { onPickProps(listOf(TextAnimProp.CharacterValue)) }
                    MenuRow(stringResource(R.string.text_animator_prop_char_range)) { onPickProps(listOf(TextAnimProp.CharacterRange)) }
                    MenuRow(stringResource(R.string.text_animator_prop_char_align)) { onPickProps(listOf(TextAnimProp.CharacterAlignment)) }
                    MenuRow(stringResource(R.string.text_animator_prop_blur), divider = true) { onPickProps(listOf(TextAnimProp.Blur)) }
                }
                Row(
                    Modifier
                        .fillMaxWidth()
                        .clickable(role = Role.Switch, onClick = onTogglePerChar3D)
                        .padding(horizontal = 14.dp, vertical = 10.dp),
                    verticalAlignment = Alignment.CenterVertically,
                    horizontalArrangement = Arrangement.spacedBy(10.dp),
                ) {
                    Text(stringResource(R.string.text_animator_enable_3d), Modifier.weight(1f), color = Am.OnDark, fontSize = 13.sp, maxLines = 1, overflow = TextOverflow.Ellipsis)
                    PanelSwitch(perChar3D) { onTogglePerChar3D() }
                }
            }
        }
    }
}

@Composable
private fun TextAnimatorPresetSheet(state: EditorState, layer: Layer, onClose: () -> Unit) {
    val context = LocalContext.current
    val scope = rememberCoroutineScope()
    var userPresets by remember { mutableStateOf<List<UserTextAnimatorPreset>>(emptyList()) }
    var savingDialog by remember { mutableStateOf(false) }
    var renamingPreset by remember { mutableStateOf<UserTextAnimatorPreset?>(null) }

    LaunchedEffect(Unit) {
        userPresets = TextAnimatorPresetStore.load(context)
    }

    val currentConfig = layer.textAnimConfig ?: defaultTextAnimConfigNode()
    val canSave = layer.perCharacter3D || layer.textAnimators.isNotEmpty()

    if (savingDialog) {
        TextAnimatorNameDialog(
            title = stringResource(R.string.text_animator_save_preset),
            initial = layer.label.takeIf { it.isNotBlank() } ?: stringResource(R.string.text_animator_title),
            confirmLabel = stringResource(R.string.text_animator_save_action),
            onDismiss = { savingDialog = false },
            onConfirm = { name ->
                savingDialog = false
                scope.launch { userPresets = TextAnimatorPresetStore.save(context, name, currentConfig) }
            },
        )
    }

    renamingPreset?.let { preset ->
        TextAnimatorNameDialog(
            title = stringResource(R.string.rename),
            initial = preset.name,
            confirmLabel = stringResource(R.string.done),
            onDismiss = { renamingPreset = null },
            onConfirm = { next ->
                renamingPreset = null
                scope.launch { userPresets = TextAnimatorPresetStore.rename(context, preset.id, next) }
            },
        )
    }

    MotionSheet(stringResource(R.string.text_animator_presets_title), onClose) {
        Text(
            stringResource(R.string.text_animator_my_presets),
            Modifier.padding(bottom = 8.dp),
            color = Am.Accent,
            fontSize = 13.sp,
            fontWeight = FontWeight.SemiBold,
        )
        Box(
            Modifier
                .fillMaxWidth()
                .height(42.dp)
                .clip(RoundedCornerShape(8.dp))
                .background(if (canSave) Am.Accent.copy(alpha = 0.22f) else Am.FieldHi.copy(alpha = 0.35f))
                .clickable(enabled = canSave, role = Role.Button) { savingDialog = true }
                .padding(horizontal = 14.dp),
            contentAlignment = Alignment.CenterStart,
        ) {
            Text(
                stringResource(R.string.text_animator_save_preset),
                color = if (canSave) Am.Accent else Am.Caption,
                fontSize = 14.sp,
                fontWeight = FontWeight.Medium,
            )
        }
        Spacer(Modifier.height(8.dp))

        for (preset in userPresets) {
            UserPresetRow(
                preset = preset,
                onApply = {
                    state.editSelected { it.withTextAnimPresetApplied(preset.config) }
                    onClose()
                },
                onRename = { renamingPreset = preset },
                onDelete = { scope.launch { userPresets = TextAnimatorPresetStore.delete(context, preset.id) } },
            )
        }

        Text(
            stringResource(R.string.text_animator_builtin_presets),
            Modifier.padding(top = 12.dp, bottom = 8.dp),
            color = Am.Caption,
            fontSize = 13.sp,
            fontWeight = FontWeight.SemiBold,
        )

        Column(verticalArrangement = Arrangement.spacedBy(6.dp)) {
            BuiltInTextAnimatorPresets.chunked(2).forEach { pair ->
                Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    for (preset in pair) {
                        BuiltInPresetTile(preset, Modifier.weight(1f)) {
                            val durMs = (layer.endTime - layer.startTime).coerceAtLeast(1)
                            val cfg = preset.buildConfig(durMs)
                            state.editSelected { it.withTextAnimPresetApplied(cfg) }
                            onClose()
                        }
                    }
                    if (pair.size == 1) Spacer(Modifier.weight(1f))
                }
            }
        }
        Spacer(Modifier.height(16.dp))
    }
}

@Composable
private fun UserPresetRow(
    preset: UserTextAnimatorPreset,
    onApply: () -> Unit,
    onRename: () -> Unit,
    onDelete: () -> Unit,
) {
    var menu by remember(preset.id) { mutableStateOf(false) }
    Row(
        Modifier
            .fillMaxWidth()
            .padding(vertical = 3.dp)
            .clip(RoundedCornerShape(8.dp))
            .background(Am.Field)
            .clickable(role = Role.Button, onClick = onApply)
            .padding(start = 14.dp, end = 6.dp, top = 8.dp, bottom = 8.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Text(preset.name, Modifier.weight(1f), color = Am.OnDark, fontSize = 14.sp, maxLines = 1, overflow = TextOverflow.Ellipsis)
        Box(Modifier.size(32.dp)) {
            Box(Modifier.fillMaxSize().clickable(role = Role.Button) { menu = true }, contentAlignment = Alignment.Center) {
                Icon(EffectIcons.MoreVert, stringResource(R.string.text_animator_animator_options), Modifier.size(18.dp), tint = Am.OnDark)
            }
            Presence(menu) {
                MenuPopup(DropOrRise, { menu = false }) {
                    MenuRow(stringResource(R.string.rename)) { menu = false; onRename() }
                    MenuRow(stringResource(R.string.delete), divider = true) { menu = false; onDelete() }
                }
            }
        }
    }
}

@Composable
private fun BuiltInPresetTile(preset: BuiltInTextAnimatorPreset, modifier: Modifier, onApply: () -> Unit) {
    Box(
        modifier
            .height(42.dp)
            .clip(RoundedCornerShape(8.dp))
            .background(Am.Field)
            .clickable(role = Role.Button, onClick = onApply)
            .padding(horizontal = 12.dp),
        contentAlignment = Alignment.CenterStart,
    ) {
        Text(preset.name, color = Am.OnDark, fontSize = 13.sp, maxLines = 1, overflow = TextOverflow.Ellipsis)
    }
}

@Composable
private fun TextAnimatorNameDialog(
    title: String,
    initial: String,
    confirmLabel: String,
    onDismiss: () -> Unit,
    onConfirm: (String) -> Unit,
) {
    var text by remember(initial) { mutableStateOf(initial) }
    val hint = stringResource(R.string.text_animator_preset_name_hint)
    AppDialog(
        onDismissRequest = onDismiss,
        title = { Text(title, color = Am.OnDark) },
        text = {
            BasicTextField(
                text,
                { text = it.take(64) },
                Modifier.fillMaxWidth().clip(RoundedCornerShape(6.dp)).background(Am.Panel).padding(12.dp),
                textStyle = TextStyle(color = Am.OnDark, fontSize = 16.sp).withUiFont(),
                singleLine = true,
                cursorBrush = SolidColor(Am.Accent),
                decorationBox = { field ->
                    Box {
                        if (text.isEmpty()) Text(hint, color = Am.OnDarkDim, fontSize = 16.sp)
                        field()
                    }
                },
            )
        },
        confirmButton = { DialogPill(confirmLabel, enabled = text.isNotBlank()) { onConfirm(text.trim()) } },
        dismissButton = { DialogPill(stringResource(R.string.cancel), primary = false, editor = true, onClick = onDismiss) },
        containerColor = Am.Field,
        titleContentColor = Am.OnDark,
        textContentColor = Am.OnDark,
    )
}

@Composable
private fun basedOnOptions(): List<String> = listOf(
    stringResource(R.string.text_animator_sel_chars),
    stringResource(R.string.text_animator_sel_chars_no_spaces),
    stringResource(R.string.text_animator_sel_words),
    stringResource(R.string.text_animator_sel_lines),
)

@Composable
private fun selectorModeOptions(): List<String> = listOf(
    stringResource(R.string.text_animator_mode_add),
    stringResource(R.string.text_animator_mode_subtract),
    stringResource(R.string.text_animator_mode_intersect),
    stringResource(R.string.text_animator_mode_min),
    stringResource(R.string.text_animator_mode_max),
    stringResource(R.string.text_animator_mode_difference),
)

@StringRes
private fun propLabelRes(prop: TextAnimProp): Int = when (prop) {
    TextAnimProp.AnchorPoint -> R.string.text_animator_prop_anchor_point
    TextAnimProp.Position -> R.string.text_animator_prop_position
    TextAnimProp.Scale -> R.string.text_animator_prop_scale
    TextAnimProp.Skew -> R.string.text_animator_prop_skew
    TextAnimProp.SkewAxis -> R.string.text_animator_prop_skew_axis
    TextAnimProp.XRotation -> R.string.text_animator_prop_x_rotation
    TextAnimProp.YRotation -> R.string.text_animator_prop_y_rotation
    TextAnimProp.ZRotation -> R.string.text_animator_prop_z_rotation
    TextAnimProp.Opacity -> R.string.text_animator_prop_opacity
    TextAnimProp.FillColor -> R.string.text_animator_prop_fill_rgb
    TextAnimProp.FillHue -> R.string.text_animator_prop_fill_hue
    TextAnimProp.FillSaturation -> R.string.text_animator_prop_fill_saturation
    TextAnimProp.FillBrightness -> R.string.text_animator_prop_fill_brightness
    TextAnimProp.FillOpacity -> R.string.text_animator_prop_fill_opacity
    TextAnimProp.StrokeColor -> R.string.text_animator_prop_stroke_rgb
    TextAnimProp.StrokeHue -> R.string.text_animator_prop_stroke_hue
    TextAnimProp.StrokeSaturation -> R.string.text_animator_prop_stroke_saturation
    TextAnimProp.StrokeBrightness -> R.string.text_animator_prop_stroke_brightness
    TextAnimProp.StrokeOpacity -> R.string.text_animator_prop_stroke_opacity
    TextAnimProp.StrokeWidth -> R.string.text_animator_prop_stroke_width
    TextAnimProp.TrackingAmount -> R.string.text_animator_prop_tracking
    TextAnimProp.LineSpacing -> R.string.text_animator_prop_line_spacing
    TextAnimProp.CharacterOffset -> R.string.text_animator_prop_char_offset
    TextAnimProp.CharacterValue -> R.string.text_animator_prop_char_value
    TextAnimProp.CharacterRange -> R.string.text_animator_prop_char_range
    TextAnimProp.CharacterAlignment -> R.string.text_animator_prop_char_align
    TextAnimProp.Blur -> R.string.text_animator_prop_blur
}

private fun <T> tweenOut() = androidx.compose.animation.core.tween<T>(180, easing = Motion.EaseOut)
private fun <T> tweenIn() = androidx.compose.animation.core.tween<T>(150, easing = Motion.EaseIn)
