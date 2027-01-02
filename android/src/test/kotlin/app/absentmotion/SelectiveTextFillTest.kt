package app.absentmotion

import app.absentmotion.effects.EffectCatalog
import app.absentmotion.model.Keyframe
import app.absentmotion.model.Layer
import app.absentmotion.model.SELECTIVE_TEXT_FILL_ID
import app.absentmotion.model.Scene
import app.absentmotion.model.SelectionMode
import app.absentmotion.model.SelectiveFillSlot
import app.absentmotion.model.SelectiveTextFill
import app.absentmotion.model.XmlNode
import app.absentmotion.model.addEffect
import app.absentmotion.model.addLetterSlot
import app.absentmotion.model.addSelectiveLetterSlot
import app.absentmotion.model.addSelectiveWordSlot
import app.absentmotion.model.addWordLetterSlot
import app.absentmotion.model.addWordSlot
import app.absentmotion.model.clearSelectiveSlots
import app.absentmotion.model.effects
import app.absentmotion.model.removeSelectiveSlot
import app.absentmotion.model.selectiveFillEffectIndex
import app.absentmotion.model.selectiveFillSlots
import app.absentmotion.model.setSelectiveSlotEnabled
import app.absentmotion.model.updateSelectiveSlotColor
import app.absentmotion.model.withKeyframes
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertTrue
import org.junit.Test
import java.io.File

class SelectiveTextFillTest {
    private val pack = File("../shared/assets/effects").let { if (it.isDirectory) it else File("shared/assets/effects") }

    private fun textLayer(content: String, effect: XmlNode? = null): Layer {
        val children = buildList {
            add(XmlNode("content", text = content))
            if (effect != null) add(effect)
        }
        return Layer(
            XmlNode(
                "text",
                linkedMapOf("id" to "42", "startTime" to "0", "endTime" to "2000", "fillType" to "color"),
                children,
            ),
        )
    }

    @Test fun defaultInstanceHasEmptySlotsAndZeroAutoColor() {
        val catalog = EffectCatalog.parse { File(pack, it).inputStream() }
        val def = catalog.find(SELECTIVE_TEXT_FILL_ID)
        assertNotNull(def)
        assertEquals("Selective Text Fill", def!!.name)
        assertEquals("text", def.category)
        assertTrue("color" in def.alsoIn)

        val instance = def.instance()
        val slots = instance.selectiveFillSlots()
        assertTrue(slots.isEmpty())

        val text = "dil mere dil da"
        assertTrue(SelectiveTextFill.resolveGraphemeColors(text, slots).isEmpty())
        assertTrue(SelectiveTextFill.resolveUtf8ColorRuns(text, slots).isEmpty())
        assertTrue(SelectiveTextFill.resolveUtf16ColorSpans(text, slots).isEmpty())
    }

    @Test fun duplicateWordsTargetOnlyChosenPositionIndex() {
        val text = "dil mere dil da"
        val effect = XmlNode("effect", mapOf("id" to SELECTIVE_TEXT_FILL_ID))
            .addWordSlot(wordIndex = 2, colorArgb = 0xFFFF2D55.toInt(), cachedLabel = "dil")
        val slots = effect.selectiveFillSlots()
        assertEquals(1, slots.size)

        val tokens = SelectiveTextFill.tokenize(text)
        assertEquals(listOf("dil", "mere", "dil", "da"), tokens.words.map { it.text })

        val colors = SelectiveTextFill.resolveGraphemeColors(text, slots)
        assertEquals(setOf(9, 10, 11), colors.keys)
        assertEquals(0xFFFF2D55.toInt(), colors[9])
        assertFalse(0 in colors)
        assertFalse(1 in colors)
        assertFalse(2 in colors)

        val spans = SelectiveTextFill.resolveUtf16ColorSpans(text, slots)
        assertEquals(1, spans.size)
        assertEquals("dil", text.substring(spans[0].startUtf16, spans[0].endUtf16))
        assertEquals(9, spans[0].startUtf16)
        assertEquals(12, spans[0].endUtf16)
    }

    @Test fun gurmukhiPunjabiTokenizationPreservesMatrasAndTippi() {
        val punjabi = "ਪੰਜਾਬੀ ਗੀਤ ਦਿਲ"
        val tokens = SelectiveTextFill.tokenize(punjabi)
        assertEquals(listOf("ਪੰਜਾਬੀ", "ਗੀਤ", "ਦਿਲ"), tokens.words.map { it.text })
        assertEquals(9, tokens.graphemes.size)
        assertEquals("ਪੰ", tokens.graphemes[0].text)
        assertEquals("ਜਾ", tokens.graphemes[1].text)
        assertEquals("ਬੀ", tokens.graphemes[2].text)
        assertEquals("ਗੀ", tokens.graphemes[4].text)
        assertEquals("ਦਿ", tokens.graphemes[7].text)
        assertEquals("ਲ", tokens.graphemes[8].text)

        val effect = XmlNode("effect", mapOf("id" to SELECTIVE_TEXT_FILL_ID))
            .addWordSlot(wordIndex = 0, colorArgb = 0xFF00AAFF.toInt())
            .addWordLetterSlot(punjabi, wordIndex = 2, localStartGrapheme = 0, localEndGrapheme = 1, colorArgb = 0xFFFFCC00.toInt())

        val slots = effect.selectiveFillSlots()
        val utf16Spans = SelectiveTextFill.resolveUtf16ColorSpans(punjabi, slots)
        assertEquals(2, utf16Spans.size)
        assertEquals("ਪੰਜਾਬੀ", punjabi.substring(utf16Spans[0].startUtf16, utf16Spans[0].endUtf16))
        assertEquals("ਦਿ", punjabi.substring(utf16Spans[1].startUtf16, utf16Spans[1].endUtf16))

        val utf8Bytes = punjabi.toByteArray(Charsets.UTF_8)
        val utf8Runs = SelectiveTextFill.resolveUtf8ColorRuns(punjabi, slots)
        assertEquals(2, utf8Runs.size)
        assertEquals("ਪੰਜਾਬੀ", String(utf8Bytes, utf8Runs[0].startByte, utf8Runs[0].endByte - utf8Runs[0].startByte, Charsets.UTF_8))
        assertEquals("ਦਿ", String(utf8Bytes, utf8Runs[1].startByte, utf8Runs[1].endByte - utf8Runs[1].startByte, Charsets.UTF_8))
    }

    @Test fun devanagariConjunctsAndEmojiClustersStayIntact() {
        val text = "क्षि 👍🏽 👨‍👩‍👧"
        val tokens = SelectiveTextFill.tokenize(text)
        assertEquals(listOf("क्षि", "👍🏽", "👨‍👩‍👧"), tokens.words.map { it.text })
        assertEquals(5, tokens.graphemes.size)
        assertEquals("क्षि", tokens.graphemes[0].text)
        assertEquals("👍🏽", tokens.graphemes[2].text)
        assertEquals("👨‍👩‍👧", tokens.graphemes[4].text)

        val effect = XmlNode("effect", mapOf("id" to SELECTIVE_TEXT_FILL_ID))
            .addLetterSlot(2, 3, 0xFF34C759.toInt())
        val utf8Bytes = text.toByteArray(Charsets.UTF_8)
        val runs = SelectiveTextFill.resolveUtf8ColorRuns(text, effect.selectiveFillSlots())
        assertEquals(1, runs.size)
        assertEquals("👍🏽", String(utf8Bytes, runs[0].startByte, runs[0].endByte - runs[0].startByte, Charsets.UTF_8))
    }

    @Test fun overlappingWordAndLetterSlotsResolveDeterministically() {
        val text = "dil mere"
        val red = 0xFFFF0000.toInt()
        val blue = 0xFF0000FF.toInt()
        val gold = 0xFFFFD700.toInt()
        val green = 0xFF00FF00.toInt()

        val effect = XmlNode("effect", mapOf("id" to SELECTIVE_TEXT_FILL_ID))
            .addWordSlot(0, red)
            .addLetterSlot(1, 2, gold)
            .addWordSlot(0, blue)
            .addLetterSlot(1, 2, green)

        val colors = SelectiveTextFill.resolveGraphemeColors(text, effect.selectiveFillSlots())
        assertEquals(blue, colors[0])
        assertEquals(green, colors[1])
        assertEquals(blue, colors[2])
        assertFalse(4 in colors)

        val disabledLetter = effect.setSelectiveSlotEnabled(effect.selectiveFillSlots()[3].id, false)
        val afterDisable = SelectiveTextFill.resolveGraphemeColors(text, disabledLetter.selectiveFillSlots())
        assertEquals(gold, afterDisable[1])
        assertEquals(blue, afterDisable[0])
    }

    @Test fun outOfBoundsSlotsAfterTextShorteningSafelyNoOp() {
        val shortText = "hi"
        val slots = listOf(
            SelectiveFillSlot("s1", SelectionMode.WORD, wordIndex = 5, colorArgb = 0xFFFF0000.toInt()),
            SelectiveFillSlot("s2", SelectionMode.LETTER, startGrapheme = 10, endGrapheme = 15, colorArgb = 0xFF00FF00.toInt()),
            SelectiveFillSlot("s3", SelectionMode.LETTER, startGrapheme = -3, endGrapheme = 1, colorArgb = 0xFF0000FF.toInt()),
        )
        val colors = SelectiveTextFill.resolveGraphemeColors(shortText, slots)
        assertEquals(1, colors.size)
        assertEquals(0xFF0000FF.toInt(), colors[0])
        val tokens = SelectiveTextFill.tokenize(shortText)
        assertFalse(SelectiveTextFill.isSlotInBounds(slots[0], tokens))
        assertFalse(SelectiveTextFill.isSlotInBounds(slots[1], tokens))
    }

    @Test fun serializationRoundTripAndKeyframedColorsPreserveSlots() {
        val effect = XmlNode("effect", mapOf("id" to SELECTIVE_TEXT_FILL_ID))
            .addWordSlot(wordIndex = 1, colorArgb = 0xFFFF3B30.toInt(), cachedLabel = "mere", id = "slotA")
            .addLetterSlot(startGrapheme = 0, endGrapheme = 2, colorArgb = 0xFF34C759.toInt(), cachedLabel = "di", id = "slotB")

        val json = SelectiveTextFill.encodeSlots(effect.selectiveFillSlots())
        val reparsedJson = SelectiveTextFill.parseSlots(json)
        assertEquals(effect.selectiveFillSlots(), reparsedJson)

        val keyedColorProp = XmlNode("property", mapOf("name" to "slotColor_slotA", "type" to "color"))
            .withKeyframes(
                listOf(
                    Keyframe(0f, "#ffff0000"),
                    Keyframe(1f, "#ff0000ff"),
                ),
            )
        val effectWithKf = effect.copy(children = effect.children + keyedColorProp)
        val layer = textLayer("dil mere").addEffect(effectWithKf)
        val scene = sceneOf(layer.node)
        val xml = scene.toXml()
        val restored = Scene.parse(xml)
        val restoredEffect = restored.layer(42L)!!.effects.single()

        val restoredSlots = restoredEffect.selectiveFillSlots()
        assertEquals(2, restoredSlots.size)
        assertEquals("slotA", restoredSlots[0].id)
        assertEquals(SelectionMode.WORD, restoredSlots[0].mode)
        assertEquals(1, restoredSlots[0].wordIndex)
        assertEquals("mere", restoredSlots[0].cachedLabel)
        assertEquals("slotB", restoredSlots[1].id)
        assertEquals(SelectionMode.LETTER, restoredSlots[1].mode)
        assertEquals(0, restoredSlots[1].startGrapheme)
        assertEquals(2, restoredSlots[1].endGrapheme)

        assertEquals(0xFFFF0000.toInt(), SelectiveTextFill.slotColorAt(restoredEffect, restoredSlots[0], 0f))
        assertEquals(0xFF0000FF.toInt(), SelectiveTextFill.slotColorAt(restoredEffect, restoredSlots[0], 1f))
        assertEquals(0xFF800080.toInt(), SelectiveTextFill.slotColorAt(restoredEffect, restoredSlots[0], 0.5f))
    }

    @Test fun programmaticLayerApiUpdatesAndClearsSlots() {
        var layer = textLayer("dil mere dil da", XmlNode("effect", mapOf("id" to SELECTIVE_TEXT_FILL_ID)))
        val idx = layer.selectiveFillEffectIndex()
        assertEquals(0, idx)

        layer = layer.addSelectiveWordSlot(idx, wordIndex = 0, colorArgb = 0xFFFF0000.toInt())
        layer = layer.addSelectiveLetterSlot(idx, startGrapheme = 4, endGrapheme = 8, colorArgb = 0xFF00FF00.toInt())
        assertEquals(2, layer.effects[idx].selectiveFillSlots().size)

        val firstId = layer.effects[idx].selectiveFillSlots()[0].id
        val updated = layer.effects[idx].updateSelectiveSlotColor(firstId, 0xFF123456.toInt())
        assertEquals(0xFF123456.toInt(), updated.selectiveFillSlots()[0].colorArgb)

        val removed = updated.removeSelectiveSlot(firstId)
        assertEquals(1, removed.selectiveFillSlots().size)

        val cleared = layer.clearSelectiveSlots(idx)
        assertTrue(cleared.effects[idx].selectiveFillSlots().isEmpty())
    }
}
