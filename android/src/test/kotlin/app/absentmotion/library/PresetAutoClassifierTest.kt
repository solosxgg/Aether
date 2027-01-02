package app.absentmotion.library

import app.absentmotion.model.SELECTIVE_TEXT_FILL_ID
import app.absentmotion.model.Scene
import app.absentmotion.model.TEXT_ANIMATOR_TAG
import app.absentmotion.model.TEXT_ANIM_CONFIG
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

class PresetAutoClassifierTest {
    private fun sceneWithLayer(title: String, layerXml: String): Scene = Scene.parse(
        """
        <scene title="$title" width="1080" height="1920" fps="30" totalTime="2000">
            $layerXml
        </scene>
        """.trimIndent(),
    )

    @Test
    fun classifiesColorGradingEffectsAsCc() {
        val exposureCurves = sceneWithLayer(
            "Warm Cine",
            """
            <shape id="1" startTime="0" endTime="2000" fillType="color" s=".rect">
                <effect id="absent.exposure"><property name="exposure" value="0.45"/></effect>
                <effect id="absent.curves"/>
                <effect id="absent.vignette"/>
            </shape>
            """.trimIndent(),
        )
        val res1 = PresetAutoClassifier.classify(exposureCurves)
        assertEquals(PresetCategory.CC, res1.category)
        assertTrue(res1.confidence >= 0.55f)

        val lutAndHue = sceneWithLayer(
            "Look Pack",
            """
            <shape id="1" startTime="0" endTime="2000" fillType="color" s=".rect">
                <effect id="com.alightcreative.effects.lut"/>
                <effect id="absent.huesaturation"/>
                <effect id="absent.color_balance"/>
            </shape>
            """.trimIndent(),
        )
        assertEquals(PresetCategory.CC, PresetAutoClassifier.classify(lutAndHue).category)

        val glowLook = sceneWithLayer(
            "Soft Halation",
            """
            <shape id="1" startTime="0" endTime="2000" fillType="color" s=".rect">
                <effect id="absent.darkglow"/>
                <effect id="absent.vignette"/>
            </shape>
            """.trimIndent(),
        )
        assertEquals(PresetCategory.CC, PresetAutoClassifier.classify(glowLook).category)
    }

    @Test
    fun classifiesShakeEffectsAndOscillatingKeyframesAsShake() {
        val effectShake = sceneWithLayer(
            "Impact Hit",
            """
            <shape id="1" startTime="0" endTime="1500" fillType="color" s=".rect">
                <effect id="absent.oscillate"/>
                <effect id="absent.swing"/>
            </shape>
            """.trimIndent(),
        )
        assertEquals(PresetCategory.SHAKE, PresetAutoClassifier.classify(effectShake).category)

        val sapphireShake = sceneWithLayer(
            "Sapphire Style",
            """
            <shape id="1" startTime="0" endTime="1500" fillType="color" s=".rect">
                <effect id="s_shake"/>
            </shape>
            """.trimIndent(),
        )
        assertEquals(PresetCategory.SHAKE, PresetAutoClassifier.classify(sapphireShake).category)

        val keyframeShake = sceneWithLayer(
            "Camera Jolt",
            """
            <shape id="1" startTime="0" endTime="1000" fillType="color" s=".rect">
                <transform>
                    <location>
                        <kf t="0.0" v="540,960,0"/>
                        <kf t="0.1" v="585,930,0"/>
                        <kf t="0.2" v="500,990,0"/>
                        <kf t="0.3" v="565,945,0"/>
                        <kf t="0.4" v="520,975,0"/>
                        <kf t="0.6" v="540,960,0"/>
                    </location>
                    <rotation>
                        <kf t="0.0" v="0"/>
                        <kf t="0.1" v="8"/>
                        <kf t="0.2" v="-7"/>
                        <kf t="0.3" v="5"/>
                        <kf t="0.5" v="0"/>
                    </rotation>
                </transform>
            </shape>
            """.trimIndent(),
        )
        assertEquals(PresetCategory.SHAKE, PresetAutoClassifier.classify(keyframeShake).category)
    }

    @Test
    fun classifiesScaleAndZDepthCurvesAsZoom() {
        val bounceZoom = sceneWithLayer(
            "Bounce In",
            """
            <shape id="1" startTime="0" endTime="1200" fillType="color" s=".rect">
                <transform>
                    <scale>
                        <kf t="0.0" v="0.35,0.35"/>
                        <kf t="0.65" v="1.15,1.15" e="cubicBezier 0.2 1.35 0.4 1.0"/>
                        <kf t="1.0" v="1.0,1.0"/>
                    </scale>
                </transform>
            </shape>
            """.trimIndent(),
        )
        assertEquals(PresetCategory.ZOOM, PresetAutoClassifier.classify(bounceZoom).category)

        val zZoom = sceneWithLayer(
            "Dolly Depth",
            """
            <shape id="1" startTime="0" endTime="1200" fillType="color" s=".rect">
                <transform>
                    <location>
                        <kf t="0.0" v="540,960,-220"/>
                        <kf t="1.0" v="540,960,0"/>
                    </location>
                </transform>
            </shape>
            """.trimIndent(),
        )
        assertEquals(PresetCategory.ZOOM, PresetAutoClassifier.classify(zZoom).category)
    }

    @Test
    fun classifiesTileSweepsBlursGlitchAndClipInOutAsTransition() {
        val tileWhip = sceneWithLayer(
            "Whip Slide",
            """
            <shape id="1" startTime="0" endTime="1000" fillType="color" s=".rect">
                <transform>
                    <location>
                        <kf t="0.0" v="540,960,0"/>
                        <kf t="1.0" v="1620,960,0"/>
                    </location>
                    <scale>
                        <kf t="0.0" v="1.0,1.0"/>
                        <kf t="1.0" v="1.8,1.8"/>
                    </scale>
                </transform>
                <effect id="absent.tiles"/>
                <effect id="absent.motionblur"/>
            </shape>
            """.trimIndent(),
        )
        assertEquals(PresetCategory.TRANSITION, PresetAutoClassifier.classify(tileWhip).category)

        val glitchSplit = sceneWithLayer(
            "Cyber Cut",
            """
            <shape id="1" startTime="0" endTime="800" fillType="color" s=".rect">
                <effect id="absent.glitch"/>
                <effect id="absent.rgbsplit"/>
            </shape>
            """.trimIndent(),
        )
        assertEquals(PresetCategory.TRANSITION, PresetAutoClassifier.classify(glitchSplit).category)

        val clipOut = sceneWithLayer(
            "Fade Out",
            """
            <shape id="1" startTime="0" endTime="1000" fillType="color" s=".rect" genOut="fade"/>
            """.trimIndent(),
        )
        assertEquals(PresetCategory.TRANSITION, PresetAutoClassifier.classify(clipOut).category)
    }

    @Test
    fun classifiesTextPresetsAndSelectiveFillAsText() {
        val selectiveFill = sceneWithLayer(
            "Accent Words",
            """
            <text id="1" startTime="0" endTime="2000" fillType="color" size="48">
                <content>Hello World</content>
                <effect id="$SELECTIVE_TEXT_FILL_ID"/>
            </text>
            """.trimIndent(),
        )
        assertEquals(PresetCategory.TEXT, PresetAutoClassifier.classify(selectiveFill).category)

        val typewriter = sceneWithLayer(
            "Type Reveal",
            """
            <text id="1" startTime="0" endTime="2000" fillType="color" size="48">
                <content>Lyrics line</content>
                <effect id="absent.textprogress"/>
                <effect id="absent.textspacing"/>
            </text>
            """.trimIndent(),
        )
        assertEquals(PresetCategory.TEXT, PresetAutoClassifier.classify(typewriter).category)

        val animator3d = sceneWithLayer(
            "3D Text Pop",
            """
            <text id="1" startTime="0" endTime="2000" fillType="color" size="64">
                <content>3D</content>
                <$TEXT_ANIM_CONFIG perCharacter3D="true">
                    <$TEXT_ANIMATOR_TAG/>
                </$TEXT_ANIM_CONFIG>
            </text>
            """.trimIndent(),
        )
        assertEquals(PresetCategory.TEXT, PresetAutoClassifier.classify(animator3d).category)
    }

    @Test
    fun fallsBackToCustomWhenNoSignalCrossesThreshold() {
        val plain = sceneWithLayer(
            "Minimal Box",
            """
            <shape id="1" startTime="0" endTime="1000" fillType="color" s=".rect">
                <transform><opacity value="0.8"/></transform>
            </shape>
            """.trimIndent(),
        )
        val result = PresetAutoClassifier.classify(plain)
        assertEquals(PresetCategory.CUSTOM, result.category)
        assertTrue(result.confidence < 0.5f)
    }
}
