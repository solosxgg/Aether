package app.absentmotion.model

import java.util.Locale

internal const val TEXT_ANIM_CONFIG = "textAnimConfig"
internal const val TEXT_ANIMATOR_TAG = "textAnimator"
internal const val TEXT_SELECTOR_TAG = "selector"
internal const val TEXT_PROPS_TAG = "properties"

enum class AnchorPointGrouping(val xml: Int) {
    Character(0),
    Word(1),
    Line(2),
    All(3),
    ;

    companion object {
        fun fromXml(v: Int): AnchorPointGrouping = entries.firstOrNull { it.xml == v } ?: Character
    }
}

enum class SelectorMode(val xml: Int) {
    Add(0),
    Subtract(1),
    Intersect(2),
    Min(3),
    Max(4),
    Difference(5),
    ;

    companion object {
        fun fromXml(v: Int, fallback: SelectorMode = Add): SelectorMode = entries.firstOrNull { it.xml == v } ?: fallback
    }
}

enum class SelectorBasedOn(val xml: Int) {
    Characters(0),
    CharactersExcludingSpaces(1),
    Words(2),
    Lines(3),
    ;

    companion object {
        fun fromXml(v: Int): SelectorBasedOn = entries.firstOrNull { it.xml == v } ?: Characters
    }
}

enum class RangeUnits(val xml: Int) {
    Percentage(0),
    Index(1),
    ;

    companion object {
        fun fromXml(v: Int): RangeUnits = entries.firstOrNull { it.xml == v } ?: Percentage
    }
}

enum class RangeShape(val xml: Int) {
    Square(0),
    RampUp(1),
    RampDown(2),
    Triangle(3),
    Round(4),
    Smooth(5),
    ;

    companion object {
        fun fromXml(v: Int): RangeShape = entries.firstOrNull { it.xml == v } ?: Square
    }
}

enum class CharRangeMode(val xml: Int) {
    PreserveCaseDigits(0),
    FullUnicode(1),
}

enum class CharAlignMode(val xml: Int) {
    AdjustKerning(0),
    Left(1),
    Right(2),
}

enum class TextAnimProp(
    val key: String,
    val type: String,
    val defaultVal: String,
    val min: Float,
    val max: Float,
    val step: Float,
    val percent: Boolean = false,
    val is3dOnly: Boolean = false,
    val components2d: Int = 1,
    val components3d: Int = 1,
    val slider: Pair<Float, Float>? = null,
) {
    AnchorPoint("anchorPoint", "vec3", "0.000000,0.000000,0.000000", -4000f, 4000f, 1f, components2d = 2, components3d = 3),
    Position("position", "vec3", "0.000000,0.000000,0.000000", -4000f, 4000f, 1f, components2d = 2, components3d = 3),
    Scale("scale", "vec3", "1.000000,1.000000,1.000000", -10f, 10f, 0.01f, percent = true, components2d = 2, components3d = 3),
    Skew("skew", "angle", "0.000000", -85f, 85f, 1f, slider = -85f to 85f),
    SkewAxis("skewAxis", "angle", "0.000000", -360f, 360f, 1f),
    XRotation("xRotation", "angle", "0.000000", -3600f, 3600f, 1f, is3dOnly = true),
    YRotation("yRotation", "angle", "0.000000", -3600f, 3600f, 1f, is3dOnly = true),
    ZRotation("zRotation", "angle", "0.000000", -3600f, 3600f, 1f),
    Opacity("opacity", "float", "1.000000", 0f, 1f, 0.01f, percent = true, slider = 0f to 1f),
    FillColor("fillColor", "color", "#ffff0000", 0f, 1f, 0.01f),
    FillHue("fillHue", "angle", "0.000000", -360f, 360f, 1f, slider = -360f to 360f),
    FillSaturation("fillSaturation", "float", "0.000000", -1f, 1f, 0.01f, percent = true, slider = -1f to 1f),
    FillBrightness("fillBrightness", "float", "0.000000", -1f, 1f, 0.01f, percent = true, slider = -1f to 1f),
    FillOpacity("fillOpacity", "float", "1.000000", 0f, 1f, 0.01f, percent = true, slider = 0f to 1f),
    StrokeColor("strokeColor", "color", "#ffff0000", 0f, 1f, 0.01f),
    StrokeHue("strokeHue", "angle", "0.000000", -360f, 360f, 1f, slider = -360f to 360f),
    StrokeSaturation("strokeSaturation", "float", "0.000000", -1f, 1f, 0.01f, percent = true, slider = -1f to 1f),
    StrokeBrightness("strokeBrightness", "float", "0.000000", -1f, 1f, 0.01f, percent = true, slider = -1f to 1f),
    StrokeOpacity("strokeOpacity", "float", "1.000000", 0f, 1f, 0.01f, percent = true, slider = 0f to 1f),
    StrokeWidth("strokeWidth", "float", "0.000000", -100f, 200f, 0.5f),
    TrackingAmount("trackingAmount", "float", "0.000000", -200f, 400f, 0.5f),
    LineSpacing("lineSpacing", "float", "0.000000", -200f, 400f, 0.5f),
    CharacterOffset("characterOffset", "float", "0.000000", -200f, 200f, 1f),
    CharacterValue("characterValue", "float", "0.000000", 0f, 65535f, 1f),
    CharacterRange("characterRange", "choice", "0", 0f, 1f, 1f),
    CharacterAlignment("characterAlignment", "choice", "0", 0f, 2f, 1f),
    Blur("blur", "vec2", "0.000000,0.000000", 0f, 200f, 0.5f, components2d = 2, components3d = 2),
    ;

    fun visibleComponents(perChar3D: Boolean): Int = if (perChar3D) components3d else components2d

    companion object {
        fun byKey(key: String): TextAnimProp? = entries.firstOrNull { it.key == key }
    }
}

fun textAnimGroupingAlignmentRef(): PropRef = PropRef(PropRef.Kind.Child, "$TEXT_ANIM_CONFIG/groupingAlignment")

fun textAnimSelectorRef(animIndex: Int, selIndex: Int, param: String): PropRef =
    PropRef(PropRef.Kind.Child, "$TEXT_ANIM_CONFIG/$TEXT_ANIMATOR_TAG[$animIndex]/$TEXT_SELECTOR_TAG[$selIndex]/$param")

fun textAnimPropRef(animIndex: Int, prop: TextAnimProp): PropRef =
    PropRef(PropRef.Kind.Child, "$TEXT_ANIM_CONFIG/$TEXT_ANIMATOR_TAG[$animIndex]/$TEXT_PROPS_TAG/${prop.key}")

fun defaultRangeSelectorNode(motionCurve: Int = 0): XmlNode = XmlNode(
    TEXT_SELECTOR_TAG,
    linkedMapOf(
        "type" to "range",
        "mode" to "0",
        "basedOn" to "0",
        "units" to "0",
        "shape" to "0",
        "randomizeOrder" to "false",
    ).apply { if (motionCurve != 0) put("motionCurve", motionCurve.toString()) },
    listOf(
        XmlNode("start", mapOf("value" to "0.000000")),
        XmlNode("end", mapOf("value" to "1.000000")),
        XmlNode("offset", mapOf("value" to "0.000000")),
        XmlNode("startIndex", mapOf("value" to "0.000000")),
        XmlNode("endIndex", mapOf("value" to "100.000000")),
        XmlNode("offsetIndex", mapOf("value" to "0.000000")),
        XmlNode("amount", mapOf("value" to "1.000000")),
        XmlNode("smoothness", mapOf("value" to "1.000000")),
        XmlNode("easeHigh", mapOf("value" to "0.000000")),
        XmlNode("easeLow", mapOf("value" to "0.000000")),
        XmlNode("randomSeed", mapOf("value" to "0.000000")),
    ),
)

fun defaultWigglySelectorNode(): XmlNode = XmlNode(
    TEXT_SELECTOR_TAG,
    linkedMapOf(
        "type" to "wiggly",
        "mode" to "${SelectorMode.Intersect.xml}",
        "basedOn" to "0",
        "lockDimensions" to "false",
    ),
    listOf(
        XmlNode("maxAmount", mapOf("value" to "1.000000")),
        XmlNode("minAmount", mapOf("value" to "-1.000000")),
        XmlNode("wigglesPerSecond", mapOf("value" to "2.000000")),
        XmlNode("correlation", mapOf("value" to "0.500000")),
        XmlNode("temporalPhase", mapOf("value" to "0.000000")),
        XmlNode("spatialPhase", mapOf("value" to "0.000000")),
        XmlNode("randomSeed", mapOf("value" to "0.000000")),
    ),
)

fun defaultTextAnimConfigNode(): XmlNode = XmlNode(
    TEXT_ANIM_CONFIG,
    linkedMapOf("perCharacter3D" to "false", "anchorPointGrouping" to "0"),
    listOf(XmlNode("groupingAlignment", mapOf("value" to "0.000000,0.000000"))),
)

val Layer.textAnimConfig: XmlNode? get() = node.child(TEXT_ANIM_CONFIG)

val Layer.perCharacter3D: Boolean get() = textAnimConfig?.get("perCharacter3D") == "true"

val Layer.anchorPointGrouping: AnchorPointGrouping
    get() = AnchorPointGrouping.fromXml(textAnimConfig?.get("anchorPointGrouping")?.toIntOrNull() ?: 0)

val Layer.groupingAlignment: FloatArray
    get() = floats(element(textAnimGroupingAlignmentRef())?.valueAt(t), floatArrayOf(0f, 0f))

val Layer.textAnimators: List<XmlNode>
    get() = textAnimConfig?.children?.filter { it.name == TEXT_ANIMATOR_TAG } ?: emptyList()

val Layer.hasActiveTextAnimator: Boolean
    get() = kind == "text" && (perCharacter3D || textAnimators.any { it["enabled"] != "false" })

fun XmlNode.textSelectors(): List<XmlNode> = children.filter { it.name == TEXT_SELECTOR_TAG }

fun XmlNode.textPropNodes(): List<XmlNode> = child(TEXT_PROPS_TAG)?.children.orEmpty()

fun Layer.withTextAnimConfig(cfg: XmlNode): Layer = copy(node = node.withChild(TEXT_ANIM_CONFIG, cfg))

fun Layer.withPerCharacter3D(on: Boolean): Layer {
    val base = textAnimConfig ?: defaultTextAnimConfigNode()
    val updatedChildren = base.children.map { child ->
        if (!on || child.name != TEXT_ANIMATOR_TAG) child
        else {
            val props = child.child(TEXT_PROPS_TAG) ?: return@map child
            val hasZ = props.child(TextAnimProp.ZRotation.key) != null
            if (!hasZ) child
            else {
                val expanded = ArrayList<XmlNode>(props.children.size + 2)
                for (p in props.children) {
                    if (p.name == TextAnimProp.ZRotation.key) {
                        if (props.child(TextAnimProp.XRotation.key) == null && expanded.none { it.name == TextAnimProp.XRotation.key }) {
                            expanded += XmlNode(TextAnimProp.XRotation.key, mapOf("value" to TextAnimProp.XRotation.defaultVal))
                        }
                        if (props.child(TextAnimProp.YRotation.key) == null && expanded.none { it.name == TextAnimProp.YRotation.key }) {
                            expanded += XmlNode(TextAnimProp.YRotation.key, mapOf("value" to TextAnimProp.YRotation.defaultVal))
                        }
                    }
                    expanded += p
                }
                child.withChild(TEXT_PROPS_TAG, props.copy(children = expanded))
            }
        }
    }
    return withTextAnimConfig(base.with("perCharacter3D", if (on) "true" else "false").copy(children = updatedChildren))
}

fun Layer.withAnchorPointGrouping(grouping: AnchorPointGrouping): Layer {
    val base = textAnimConfig ?: defaultTextAnimConfigNode()
    return withTextAnimConfig(base.with("anchorPointGrouping", grouping.xml.toString()))
}

fun Layer.withTextAnimatorAdded(
    name: String,
    initialProps: List<TextAnimProp>,
    selector: XmlNode = defaultRangeSelectorNode(),
): Layer {
    val base = textAnimConfig ?: defaultTextAnimConfigNode()
    val propNodes = initialProps.distinct().map { p -> XmlNode(p.key, mapOf("value" to p.defaultVal)) }
    val anim = XmlNode(
        TEXT_ANIMATOR_TAG,
        linkedMapOf("id" to "${Layer.newId()}", "name" to name, "enabled" to "true"),
        listOf(selector, XmlNode(TEXT_PROPS_TAG, children = propNodes)),
    )
    return withTextAnimConfig(base.copy(children = base.children + anim))
}

private fun Layer.mapTextAnimator(index: Int, transform: (XmlNode) -> XmlNode?): Layer {
    val cfg = textAnimConfig ?: return this
    var cur = -1
    val nextChildren = cfg.children.mapNotNull { child ->
        if (child.name != TEXT_ANIMATOR_TAG) child
        else if (++cur == index) transform(child)
        else child
    }
    return withTextAnimConfig(cfg.copy(children = nextChildren))
}

fun Layer.withTextAnimatorEnabled(index: Int, enabled: Boolean): Layer =
    mapTextAnimator(index) { it.with("enabled", if (enabled) "true" else "false") }

fun Layer.withTextAnimatorRenamed(index: Int, name: String): Layer {
    val clean = name.trim().ifEmpty { return this }
    return mapTextAnimator(index) { it.with("name", clean) }
}

fun Layer.withTextAnimatorRemoved(index: Int): Layer = mapTextAnimator(index) { null }

fun Layer.withTextAnimatorDuplicated(index: Int): Layer {
    val cfg = textAnimConfig ?: return this
    var cur = -1
    val nextChildren = ArrayList<XmlNode>(cfg.children.size + 1)
    for (child in cfg.children) {
        nextChildren += child
        if (child.name == TEXT_ANIMATOR_TAG && ++cur == index) {
            val baseName = child["name"]?.takeIf { it.isNotBlank() } ?: "Animator"
            nextChildren += child.with("id", "${Layer.newId()}").with("name", "$baseName Copy")
        }
    }
    return withTextAnimConfig(cfg.copy(children = nextChildren))
}

fun Layer.withTextSelectorAdded(animIndex: Int, wiggly: Boolean): Layer = mapTextAnimator(animIndex) { anim ->
    val sel = if (wiggly) defaultWigglySelectorNode() else defaultRangeSelectorNode()
    val propsIdx = anim.children.indexOfFirst { it.name == TEXT_PROPS_TAG }
    val children = if (propsIdx < 0) anim.children + sel
    else anim.children.take(propsIdx) + sel + anim.children.drop(propsIdx)
    anim.copy(children = children)
}

fun Layer.withTextSelectorRemoved(animIndex: Int, selIndex: Int): Layer = mapTextAnimator(animIndex) { anim ->
    var cur = -1
    anim.copy(children = anim.children.filterNot { it.name == TEXT_SELECTOR_TAG && ++cur == selIndex })
}

fun Layer.withTextSelectorAttr(animIndex: Int, selIndex: Int, attr: String, value: String): Layer = mapTextAnimator(animIndex) { anim ->
    var cur = -1
    anim.copy(children = anim.children.map {
        if (it.name == TEXT_SELECTOR_TAG && ++cur == selIndex) it.with(attr, value) else it
    })
}

fun Layer.withTextPropAdded(animIndex: Int, prop: TextAnimProp): Layer = mapTextAnimator(animIndex) { anim ->
    val props = anim.child(TEXT_PROPS_TAG) ?: XmlNode(TEXT_PROPS_TAG)
    if (props.child(prop.key) != null) anim
    else anim.withChild(TEXT_PROPS_TAG, props.copy(children = props.children + XmlNode(prop.key, mapOf("value" to prop.defaultVal))))
}

fun Layer.withTextPropsAdded(animIndex: Int, toAdd: List<TextAnimProp>): Layer =
    toAdd.fold(this) { acc, p -> acc.withTextPropAdded(animIndex, p) }

fun Layer.withTextPropRemoved(animIndex: Int, prop: TextAnimProp): Layer = mapTextAnimator(animIndex) { anim ->
    val props = anim.child(TEXT_PROPS_TAG) ?: return@mapTextAnimator anim
    anim.withChild(TEXT_PROPS_TAG, props.copy(children = props.children.filterNot { it.name == prop.key }))
}

fun nextTextAnimatorName(existing: List<XmlNode>, template: (Int) -> String = { "Animator $it" }): String {
    val taken = existing.mapNotNull { it["name"] }.toSet()
    var n = existing.size + 1
    while (template(n) in taken) n++
    return template(n)
}

fun Layer.textAnimKeyframedRefs(): List<PropRef> {
    val cfg = textAnimConfig ?: return emptyList()
    val refs = ArrayList<PropRef>()
    if (cfg.child("groupingAlignment")?.isKeyframed == true) refs += textAnimGroupingAlignmentRef()
    var animIdx = 0
    for (anim in cfg.children) {
        if (anim.name != TEXT_ANIMATOR_TAG) continue
        var selIdx = 0
        for (child in anim.children) {
            if (child.name == TEXT_SELECTOR_TAG) {
                for (param in child.children) {
                    if (param.isKeyframed) refs += textAnimSelectorRef(animIdx, selIdx, param.name)
                }
                selIdx++
            } else if (child.name == TEXT_PROPS_TAG) {
                for (propNode in child.children) {
                    if (propNode.isKeyframed) {
                        TextAnimProp.byKey(propNode.name)?.let { refs += textAnimPropRef(animIdx, it) }
                    }
                }
            }
        }
        animIdx++
    }
    return refs
}

fun formatNumberLocale(v: Float): String = String.format(Locale.US, "%.6f", if (v.isFinite()) v else 0f)
