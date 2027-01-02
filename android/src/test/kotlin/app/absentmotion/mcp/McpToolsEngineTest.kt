package app.absentmotion.mcp

import app.absentmotion.library.PresetCategory
import app.absentmotion.library.PresetStore
import app.absentmotion.model.PropRef
import app.absentmotion.model.SELECTIVE_TEXT_FILL_ID
import app.absentmotion.model.Scene
import app.absentmotion.model.SelectiveTextFill
import app.absentmotion.model.content
import app.absentmotion.model.effects
import app.absentmotion.model.keyframes
import app.absentmotion.model.selectiveFillEffectIndex
import app.absentmotion.model.selectiveFillSlots
import app.absentmotion.model.stroke
import app.absentmotion.model.valueAt
import org.json.JSONArray
import org.json.JSONObject
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.ByteArrayOutputStream
import java.io.DataOutputStream
import java.io.File
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.util.Base64
import kotlin.math.PI
import kotlin.math.sin

class McpToolsEngineTest {
    @get:Rule val tmp = TemporaryFolder()

    private fun createExecutor(): Triple<McpHeadlessSession, PresetStore, McpSceneExecutor> {
        val presetDir = tmp.newFolder("presets")
        val presetStore = PresetStore(presetDir)
        val session = McpHeadlessSession(
            initialScene = Scene.create("Test Comp", 1080, 1920, 30, 0xFF101218.toInt()),
        )
        val executor = McpSceneExecutor(
            session = session,
            presetStoreProvider = { presetStore },
            assetsFallbackDir = File("shared/assets/effects").takeIf { it.isDirectory }
                ?: File("../shared/assets/effects").takeIf { it.isDirectory },
        )
        return Triple(session, presetStore, executor)
    }

    @Test
    fun batchEditIsAtomicAndRevertsInOneUndo() {
        val (session, _, executor) = createExecutor()

        val batchArgs = JSONObject().put(
            "operations",
            JSONArray()
                .put(
                    JSONObject()
                        .put("tool", "add_layer")
                        .put(
                            "arguments",
                            JSONObject()
                                .put("type", "null")
                                .put("label", "Master Rig Null")
                                .put("startMs", 0)
                                .put("endMs", 4000),
                        ),
                )
                .put(
                    JSONObject()
                        .put("tool", "add_layer")
                        .put(
                            "arguments",
                            JSONObject()
                                .put("type", "camera_3d")
                                .put("label", "Main Camera")
                                .put("startMs", 0)
                                .put("endMs", 4000),
                        ),
                ),
        )
        val res = executor.executeTool("batch_edit", batchArgs)
        assertFalse(res.isError)
        assertEquals(2, session.currentScene.layers.size)
        assertTrue(session.currentScene.depthOrder)
        assertTrue(session.canUndo)

        // 1-tap Undo reverts the entire AI batch cleanly
        assertTrue(session.undo())
        assertEquals(0, session.currentScene.layers.size)
        assertTrue(session.canRedo)
        assertTrue(session.redo())
        assertEquals(2, session.currentScene.layers.size)

        // Failing step inside batch_edit rolls back all earlier steps atomically
        val failingBatch = JSONObject().put(
            "operations",
            JSONArray()
                .put(
                    JSONObject()
                        .put("tool", "add_layer")
                        .put("arguments", JSONObject().put("type", "shape").put("label", "Temp Shape")),
                )
                .put(
                    JSONObject()
                        .put("tool", "set_parent")
                        .put("arguments", JSONObject().put("layerId", 999999999L).put("parentId", 1L)),
                ),
        )
        val failRes = executor.executeTool("batch_edit", failingBatch)
        assertTrue(failRes.isError)
        val failData = failRes.structuredData!!
        assertTrue(failData.getBoolean("rolledBack"))
        assertEquals(1, failData.getInt("failedStepIndex"))
        // Scene remains untouched at 2 layers
        assertEquals(2, session.currentScene.layers.size)
    }

    @Test
    fun cameraNullParentingAndCustomCubicBezierEasing() {
        val (session, _, executor) = createExecutor()

        val nullRes = executor.executeTool(
            "add_layer",
            JSONObject().put("type", "null").put("label", "Cam Null").put("startMs", 0).put("endMs", 2000),
        )
        val nullId = nullRes.structuredData!!.getLong("layerId")

        val camRes = executor.executeTool(
            "add_layer",
            JSONObject().put("type", "camera_3d").put("label", "3D Cam").put("startMs", 0).put("endMs", 2000),
        )
        val camId = camRes.structuredData!!.getLong("layerId")

        val parentRes = executor.executeTool(
            "set_parent",
            JSONObject().put("layerId", camId).put("parentId", nullId),
        )
        assertFalse(parentRes.isError)
        assertEquals("$nullId", session.currentScene.layer(camId)!!.node["parent"])

        // Keyframe null X/Y/Z location and apply custom cubic-bezier [0.16, 1.0, 0.3, 1.0]
        val kfRes = executor.executeTool(
            "add_keyframes",
            JSONObject()
                .put("layerId", nullId)
                .put("property", "location")
                .put(
                    "keyframes",
                    JSONArray()
                        .put(JSONObject().put("timeMs", 0).put("value", JSONArray(listOf(540, 960, 0))))
                        .put(JSONObject().put("timeMs", 2000).put("value", JSONArray(listOf(540, 960, -400)))),
                ),
        )
        assertFalse(kfRes.isError)

        val easeRes = executor.executeTool(
            "set_easing",
            JSONObject()
                .put("layerId", nullId)
                .put("property", "location")
                .put("keyframeIndex", 1)
                .put("cubicBezier", JSONArray(listOf(0.16, 1.0, 0.3, 1.0))),
        )
        assertFalse(easeRes.isError)

        val locElem = session.currentScene.layer(nullId)!!.element(PropRef.Location)!!
        assertEquals(2, locElem.keyframes.size)
        assertTrue(locElem.keyframes[1].e!!.startsWith("cubicBezier"))
        // At t=0.5, exponential ease-out [0.16, 1, 0.3, 1] is far past midpoint (Z < -300)
        val midZ = locElem.valueAt(0.5f)!!.split(',')[2].toFloat()
        assertTrue("Expected eased midZ < -300, was $midZ", midZ < -300f)

        // Named motion curves also resolve
        val namedRes = executor.executeTool(
            "set_easing",
            JSONObject()
                .put("layerId", nullId)
                .put("property", "location")
                .put("keyframeIndex", 1)
                .put("presetName", "overshoot_bounce"),
        )
        assertFalse(namedRes.isError)
        assertTrue(session.currentScene.layer(nullId)!!.element(PropRef.Location)!!.keyframes[1].e!!.contains("1.56"))
    }

    @Test
    fun vectorPathAndTrimProgress() {
        val (session, _, executor) = createExecutor()
        val addRes = executor.executeTool(
            "add_layer",
            JSONObject().put("type", "vector_path").put("label", "Saber Path"),
        )
        val layerId = addRes.structuredData!!.getLong("layerId")

        val pathRes = executor.executeTool(
            "set_vector_path",
            JSONObject()
                .put("layerId", layerId)
                .put(
                    "points",
                    JSONArray()
                        .put(JSONObject().put("x", 100).put("y", 200).put("outX", 150).put("outY", 150))
                        .put(JSONObject().put("x", 500).put("y", 600).put("inX", 450).put("inY", 650)),
                )
                .put("closed", false)
                .put("strokeColor", "#FF00E5FF")
                .put("strokeWidth", 10.0)
                .put("trimStart", 0.1)
                .put("trimEnd", 0.85),
        )
        assertFalse(pathRes.isError)
        val layer = session.currentScene.layer(layerId)!!
        assertEquals(1, layer.effects.count { it["id"] == "absent.drawingprogress" })
        assertEquals(10f, layer.stroke.width, 0.01f)
    }

    @Test
    fun selectiveTextFillOnPunjabiGurmukhiAndSavedPresetApplication() {
        val (session, presetStore, executor) = createExecutor()

        // Seed Phase 5 PresetStore with a Shake preset
        val shakeXml = """
            <scene title="AI Punch Shake" width="1080" height="1920" fps="30" totalTime="1500">
                <text id="1" label="Shake Preset" startTime="0" endTime="1500" fillType="color" s=".rect">
                    <effect id="absent.autoshake"/>
                </text>
            </scene>
        """.trimIndent()
        val savedPresetId = presetStore.save(Scene.parse(shakeXml))

        // Add Punjabi Gurmukhi text layer
        val punjabiText = "ਸਤਿ ਸ੍ਰੀ ਅਕਾਲ"
        val textRes = executor.executeTool(
            "add_layer",
            JSONObject()
                .put("type", "text")
                .put("label", "Punjabi Lyric")
                .put("text", punjabiText)
                .put("startMs", 0)
                .put("endMs", 4000),
        )
        val textLayerId = textRes.structuredData!!.getLong("layerId")

        // Apply saved preset from Phase 5
        val listPresetsRes = executor.executeTool("list_saved_presets", JSONObject().put("category", "Shake"))
        assertFalse(listPresetsRes.isError)
        assertEquals(1, listPresetsRes.structuredData!!.getInt("count"))

        val applyRes = executor.executeTool(
            "apply_saved_preset",
            JSONObject().put("layerId", textLayerId).put("presetIdOrName", savedPresetId),
        )
        assertFalse(applyRes.isError)
        assertEquals(PresetCategory.SHAKE.badgeLabel, applyRes.structuredData!!.getString("category"))
        assertTrue(session.currentScene.layer(textLayerId)!!.effects.any { it["id"] == "absent.autoshake" })

        // Apply Phase 4 Selective Text Fill on Punjabi Gurmukhi words & graphemes with keyframeTimeMs
        val fillRes = executor.executeTool(
            "set_selective_text_fill",
            JSONObject()
                .put("layerId", textLayerId)
                .put(
                    "slots",
                    JSONArray()
                        .put(
                            JSONObject()
                                .put("id", "s1")
                                .put("mode", "word")
                                .put("wordIndex", 0)
                                .put("colorHex", "#FFFFC107")
                                .put("keyframeTimeMs", 0),
                        )
                        .put(
                            JSONObject()
                                .put("id", "s1")
                                .put("mode", "word")
                                .put("wordIndex", 0)
                                .put("colorHex", "#FF00E5FF")
                                .put("keyframeTimeMs", 2000),
                        )
                        .put(
                            JSONObject()
                                .put("id", "s2")
                                .put("mode", "letter")
                                .put("startGrapheme", 5)
                                .put("endGrapheme", 7)
                                .put("colorHex", "#FFFF3366"),
                        ),
                ),
        )
        assertFalse(fillRes.isError)
        val layer = session.currentScene.layer(textLayerId)!!
        val idx = layer.selectiveFillEffectIndex()
        assertTrue(idx >= 0)
        val fx = layer.effects[idx]
        assertEquals(SELECTIVE_TEXT_FILL_ID, fx["id"])
        val slots = fx.selectiveFillSlots()
        assertEquals(2, slots.size)
        assertEquals("ਸਤਿ", slots[0].cachedLabel)
        // Verify keyframed color interpolation at t=0 vs t=0.5 (2000ms / 4000ms)
        assertEquals(0xFFFFC107.toInt(), SelectiveTextFill.slotColorAt(fx, slots[0], 0f))
        assertEquals(0xFF00E5FF.toInt(), SelectiveTextFill.slotColorAt(fx, slots[0], 0.5f))
    }

    @Test
    fun lyricsSyncImportWavBeatDetectionAndRenderFrameQa() {
        val (session, _, executor) = createExecutor()

        // 1. LRC import with Punjabi Gurmukhi UTF-8
        val lrc = """
            [00:01.00] ਤੇਰਾ ਨਾਮ ਸੱਜਣਾ
            [00:03.50] ਦਿਲ ਵਿੱਚ ਵੱਸਦਾ
        """.trimIndent()
        val lrcRes = executor.executeTool(
            "import_lyrics_sync",
            JSONObject()
                .put("format", "lrc")
                .put("content", lrc)
                .put("createMarkers", true)
                .put("createTextLayers", true),
        )
        assertFalse(lrcRes.isError)
        val lrcData = lrcRes.structuredData!!
        assertEquals(2, lrcData.getInt("cuesParsed"))
        assertEquals(2, lrcData.getInt("markersAdded"))
        assertEquals(2, session.currentScene.layers.count { it.kind == "text" })
        assertEquals("ਤੇਰਾ ਨਾਮ ਸੱਜਣਾ", session.currentScene.layers.first { it.kind == "text" }.content)

        // 2. SRT import
        val srt = """
            1
            00:00:05,000 --> 00:00:07,250
            Line Three SRT
        """.trimIndent()
        val srtRes = executor.executeTool(
            "import_lyrics_sync",
            JSONObject()
                .put("format", "srt")
                .put("content", srt)
                .put("createMarkers", true)
                .put("createTextLayers", false),
        )
        assertFalse(srtRes.isError)
        assertEquals(1, srtRes.structuredData!!.getInt("cuesParsed"))
        assertEquals(3, session.currentScene.bookmarks.size)

        // 3. Synthesize 16-bit PCM WAV with rhythmic drum impulses at 0.5s, 1.0s, 1.5s, 2.0s
        val wavFile = File(tmp.root, "beats_test.wav")
        writeImpulseWav(wavFile, sampleRate = 24000, durationSec = 2.5, beatTimesSec = listOf(0.5, 1.0, 1.5, 2.0))
        val beatRes = executor.executeTool(
            "detect_audio_beats",
            JSONObject()
                .put("wavPathOrAudioLayerId", wavFile.absolutePath)
                .put("sensitivity", 0.6)
                .put("minIntervalMs", 200)
                .put("createMarkers", true),
        )
        assertFalse(beatRes.isError)
        val beatData = beatRes.structuredData!!
        assertTrue(beatData.getInt("beatCount") >= 2)
        assertTrue(beatData.getInt("markersAdded") >= 2)

        // 4. Visual Frame QA: render_frame returns valid MCP image content block with PNG bytes
        val frameRes = executor.executeTool(
            "render_frame",
            JSONObject().put("timeMs", 1500).put("maxWidth", 360),
        )
        assertFalse(frameRes.isError)
        val imageBlock = frameRes.content.filterIsInstance<McpContent.Image>().firstOrNull()
        assertNotNull(imageBlock)
        assertEquals("image/png", imageBlock!!.mimeType)
        val pngBytes = Base64.getDecoder().decode(imageBlock.base64Data)
        assertTrue(pngBytes.size > 32)
        // PNG magic signature: 89 50 4E 47 0D 0A 1A 0A
        assertEquals(0x89.toByte(), pngBytes[0])
        assertEquals('P'.code.toByte(), pngBytes[1])
        assertEquals('N'.code.toByte(), pngBytes[2])
        assertEquals('G'.code.toByte(), pngBytes[3])
    }

    private fun writeImpulseWav(
        file: File,
        sampleRate: Int,
        durationSec: Double,
        beatTimesSec: List<Double>,
    ) {
        val totalSamples = (sampleRate * durationSec).toInt()
        val pcmBytes = ByteArray(totalSamples * 2)
        val bb = ByteBuffer.wrap(pcmBytes).order(ByteOrder.LITTLE_ENDIAN)
        for (i in 0 until totalSamples) {
            val t = i.toDouble() / sampleRate
            var sample = 0.0
            for (bt in beatTimesSec) {
                val dt = t - bt
                if (dt in 0.0..0.08) {
                    val env = kotlin.math.exp(-dt * 45.0)
                    sample += env * sin(2.0 * PI * 90.0 * dt) * 0.9
                }
            }
            val s16 = (sample * 32000.0).toInt().coerceIn(-32768, 32767).toShort()
            bb.putShort(s16)
        }

        val out = ByteArrayOutputStream()
        val dos = DataOutputStream(out)
        fun writeLeInt(v: Int) {
            dos.write(v and 0xFF)
            dos.write((v ushr 8) and 0xFF)
            dos.write((v ushr 16) and 0xFF)
            dos.write((v ushr 24) and 0xFF)
        }
        fun writeLeShort(v: Int) {
            dos.write(v and 0xFF)
            dos.write((v ushr 8) and 0xFF)
        }
        dos.writeBytes("RIFF")
        writeLeInt(36 + pcmBytes.size)
        dos.writeBytes("WAVE")
        dos.writeBytes("fmt ")
        writeLeInt(16)
        writeLeShort(1) // PCM
        writeLeShort(1) // mono
        writeLeInt(sampleRate)
        writeLeInt(sampleRate * 2)
        writeLeShort(2)
        writeLeShort(16)
        dos.writeBytes("data")
        writeLeInt(pcmBytes.size)
        dos.write(pcmBytes)
        dos.flush()
        file.writeBytes(out.toByteArray())
    }
}
