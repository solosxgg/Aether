package app.absentmotion.effects

import app.absentmotion.library.BuiltInTextAnimatorPresets
import app.absentmotion.library.TextAnimatorPresetStore
import app.absentmotion.model.AnchorPointGrouping
import app.absentmotion.model.Layer
import app.absentmotion.model.TEXT_ANIM_CONFIG
import app.absentmotion.model.TextAnimProp
import app.absentmotion.model.XmlNode
import app.absentmotion.model.anchorPointGrouping
import app.absentmotion.model.keyframes
import app.absentmotion.model.perCharacter3D
import app.absentmotion.model.textAnimators
import app.absentmotion.model.textPropNodes
import app.absentmotion.model.textSelectors
import app.absentmotion.model.withAnchorPointGrouping
import app.absentmotion.model.withPerCharacter3D
import app.absentmotion.model.withTextAnimatorAdded
import app.absentmotion.model.withTextSelectorAdded
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.File

class TextEffectsTest {
    @get:Rule val tmp = TemporaryFolder()
    private val pack = File("../shared/assets/effects")
    private val catalog = EffectCatalog.parse { File(pack, it).inputStream() }

    private fun property(effect: app.absentmotion.model.XmlNode, name: String) = effect.children.first { it["name"] == name }

    @Test fun theTextCategoryHoldsTheTextAnimators() {
        assertEquals("Text", EffectCatalog.Categories["text"])
        val animators = catalog.listed("text").filter { it.shortcut == null }
        assertEquals(setOf("textprogress", "texttransform", "textrandomizer", "textshake", "fontweight", "textspacing", "textblips", "countupdown", "timecode", "textpath", "ransomnote", "textexplosion"), animators.map { it.key }.toSet())
        assertEquals(listOf("text3d"), catalog.listed("text").mapNotNull { it.shortcut })
        assertTrue(animators.all { it.native && it.sksl == null && it.since == when (it.key) { "textpath" -> "4.2.0"; "textshake", "textblips", "fontweight" -> "5.0.0"; "textspacing" -> "5.3.2"; "ransomnote", "textexplosion" -> "5.6.3"; else -> "3.0.0" } })
        assertTrue(listOf("absent.drawingprogress", "absent.stroketaper").all { catalog.find(it)?.native == true })
        assertNull(catalog.find("absent.textanimator"))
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

    @Test fun dedicatedTextAnimatorBuiltInAndUserPresets() {
        val expected = listOf(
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
        assertEquals(expected, BuiltInTextAnimatorPresets.map { it.name })
        assertFalse(BuiltInTextAnimatorPresets.any { it.name == "3D Random Spike Tumble In" || it.name == "Word by Word" || it.name == "Blur Word by Word" })

        val fadeCfg = BuiltInTextAnimatorPresets.first { it.id == "fade_in" }.buildConfig(2000)
        assertEquals(TEXT_ANIM_CONFIG, fadeCfg.name)
        val fadeAnim = fadeCfg.children.first { it.name == "textAnimator" }
        val offsetKfs = fadeAnim.textSelectors().single().child("offset")!!.keyframes
        assertEquals(listOf(0f to -0.45f, 0.75f to 1f), offsetKfs.map { it.t to it.v.toFloat() })

        val layer = Layer(XmlNode("text", linkedMapOf("id" to "1", "startTime" to "0", "endTime" to "2000")))
            .withTextAnimatorAdded("Animator 1", listOf(TextAnimProp.ZRotation))
            .withTextSelectorAdded(0, wiggly = true)
            .withAnchorPointGrouping(AnchorPointGrouping.Word)
            .withPerCharacter3D(true)
        assertTrue(layer.perCharacter3D)
        assertEquals(AnchorPointGrouping.Word, layer.anchorPointGrouping)
        val anim = layer.textAnimators.single()
        assertEquals(2, anim.textSelectors().size)
        assertEquals("wiggly", anim.textSelectors()[1]["type"])
        assertEquals(
            listOf("xRotation", "yRotation", "zRotation"),
            anim.textPropNodes().map { it.name },
        )

        val presetFile = File(tmp.newFolder(), "text-animator-presets.json")
        val savedList = TextAnimatorPresetStore.saveSync(presetFile, "My Bounce", layer.node.child(TEXT_ANIM_CONFIG)!!)
        assertEquals(1, savedList.size)
        assertEquals("My Bounce", savedList[0].name)
        val reloaded = TextAnimatorPresetStore.readPresets(presetFile)
        assertEquals(savedList[0].id, reloaded[0].id)
        assertEquals("true", reloaded[0].config["perCharacter3D"])
        assertEquals("1", reloaded[0].config["anchorPointGrouping"])

        val renamed = TextAnimatorPresetStore.renameSync(presetFile, savedList[0].id, "Renamed Bounce")
        assertEquals("Renamed Bounce", renamed[0].name)
        val afterDelete = TextAnimatorPresetStore.deleteSync(presetFile, savedList[0].id)
        assertTrue(afterDelete.isEmpty())
    }
}
