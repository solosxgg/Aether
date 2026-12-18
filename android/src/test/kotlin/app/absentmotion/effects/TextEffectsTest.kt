package app.absentmotion.effects

import app.absentmotion.model.keyframes
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import java.io.File

class TextEffectsTest {
    private val pack = File("../shared/assets/effects")
    private val catalog = EffectCatalog.parse { File(pack, it).inputStream() }

    private fun property(effect: app.absentmotion.model.XmlNode, name: String) = effect.children.first { it["name"] == name }

    @Test fun theTextCategoryHoldsTheTextAnimators() {
        assertEquals("Text", EffectCatalog.Categories["text"])
        val animators = catalog.listed("text").filter { it.shortcut == null }
        assertEquals(setOf("textprogress", "texttransform", "textrandomizer", "textshake", "fontweight", "textspacing", "textblips", "countupdown", "timecode", "textpath", "ransomnote", "textexplosion", "textanimator"), animators.map { it.key }.toSet())
        assertEquals(listOf("text3d"), catalog.listed("text").mapNotNull { it.shortcut })
        assertTrue(animators.all { it.native && it.sksl == null && it.since == when (it.key) { "textpath" -> "4.2.0"; "textshake", "textblips", "fontweight" -> "5.0.0"; "textspacing" -> "5.3.2"; "ransomnote", "textexplosion", "textanimator" -> "5.6.3"; else -> "3.0.0" } })
        assertTrue(listOf("absent.drawingprogress", "absent.stroketaper").all { catalog.find(it)?.native == true })
    }

    @Test fun textExplosionHasClassicAndFlickerPresets() {
        val explosion = catalog.find("absent.textexplosion")!!
        assertEquals(listOf("Classic Explosion", "Flicker Explosion"), explosion.presets.map { it.name })
        val classic = explosion.instance(explosion.presets[0], 2000)
        assertEquals(listOf(0.5f to 0f, 1f to 1f), property(classic, "progress").keyframes.map { it.t to it.v.toFloat() })
        assertEquals(0f, property(classic, "flicker")["value"]!!.toFloat(), 1e-5f)
        val flicker = explosion.instance(explosion.presets[1], 2000)
        assertEquals(listOf(0.5f to 0f, 1f to 1f), property(flicker, "progress").keyframes.map { it.t to it.v.toFloat() })
        assertEquals(0.85f, property(flicker, "flicker")["value"]!!.toFloat(), 1e-5f)
        assertEquals(16f, property(flicker, "flickerSpeed")["value"]!!.toFloat(), 1e-5f)
    }

    @Test fun theOneTapPresetsAreThere() {
        val names = catalog.definitions.flatMap { d -> d.presets.map { it.name } }.toSet()
        assertTrue(names.containsAll(listOf("Typewriter", "Fade In by Word", "Slide Up by Letter", "Pop In", "Scramble", "Wave")))
        for (effect in catalog.definitions) for (preset in effect.presets) {
            assertTrue("${effect.key}: ${preset.name}", (preset.values.keys + preset.keys.keys).all { id -> effect.params.any { it.id == id } })
            assertTrue("${effect.key}: ${preset.name} has a thumbnail", File(pack, effect.thumbnail(preset)).isFile)
        }
    }

    @Test fun presetKeyframesAreSecondsFromTheLayerStart() {
        val progress = catalog.find("absent.textprogress")!!
        val typewriter = progress.presets.first { it.name == "Typewriter" }
        val long = progress.instance(typewriter, 4000)
        assertEquals(listOf(0f to 0f, 0.5f to 1f), property(long, "progress").keyframes.map { it.t to it.v.toFloat() })
        assertNull(property(long, "progress")["value"])
        assertEquals(0f, property(long, "appearance")["value"]!!.toFloat())
        assertEquals(progress.instance().children.first { it["name"] == "softness" }, property(long, "softness"))
        val short = progress.instance(typewriter, 1000)
        assertEquals("a preset longer than the layer is squeezed into it", listOf(0f, 1f), property(short, "progress").keyframes.map { it.t })
        assertEquals(progress.instance(), progress.instance(null, 4000))
        val count = catalog.find("absent.countupdown")!!
        val eased = property(count.instance(count.presets.single(), 4000), "multiply").keyframes.last()
        assertEquals("cubicBezier 0 0 0.58 1", eased.e)
        val wave = catalog.find("absent.texttransform")!!.let { it.instance(it.presets.first { p -> p.name == "Wave" }, 3000) }
        assertEquals(listOf(0f, -40f), property(wave, "position")["value"]!!.split(',').map { it.toFloat() })
    }

    @Test fun textSettingsKeepTheirText() {
        val custom = catalog.find("absent.textrandomizer")!!.params.first { it.id == "characters" }
        assertEquals("text" to "string", custom.kind to custom.type)
        assertEquals("01", custom.default)
        assertEquals("01", property(catalog.find("absent.textrandomizer")!!.instance(), "characters")["value"])
        val percent = catalog.find("absent.textprogress")!!.params.first { it.id == "progress" }
        assertTrue(percent.percent && percent.min == 0f && percent.max == 1f)
        assertEquals("start", percent.after)
        val anchor = catalog.find("absent.texttransform")!!.params.first { it.id == "anchorTo" }
        assertEquals(listOf("Layer", "Component"), anchor.options)
        assertEquals("1.000000", anchor.default)
    }

    @Test fun textAnimatorHasNovaAndSignaturePresets() {
        val animator = catalog.find("absent.textanimator")!!
        val expected = listOf(
            "3D Random Spike Tumble In",
            "Word by Word",
            "Blur Word by Word",
            "Fade In",
            "Slide Up",
            "Slide Down",
            "Grow",
            "Pop",
            "Typewriter",
            "Rotate",
            "Hero",
            "Lift",
            "Burst",
            "Bounce Up",
            "Bounce Rotate",
            "Soft Bounce",
            "Iris",
        )
        assertEquals(expected, animator.presets.map { it.name })
        val spike = animator.instance(animator.presets.first { it.name == "3D Random Spike Tumble In" }, 2000)
        assertEquals("0.300000", property(spike, "scaleX")["value"])
        assertEquals("7.000000", property(spike, "scaleY")["value"])
        assertEquals("35.000000", property(spike, "rotateX")["value"])
        assertEquals("105.000000", property(spike, "rotateY")["value"])
        assertEquals("2.000000", property(spike, "blurX")["value"])
        assertEquals("38.000000", property(spike, "blurY")["value"])
        assertEquals("0.650000", property(spike, "tintAmount")["value"])
        assertEquals(listOf(0f to -0.4f, 0.75f to 1f), property(spike, "offset").keyframes.map { it.t to it.v.toFloat() })
    }
}
