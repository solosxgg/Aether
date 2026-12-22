package app.absentmotion.library

import app.absentmotion.export.SmoothLevel
import app.absentmotion.model.FlowMotionBlur
import app.absentmotion.model.Scene
import app.absentmotion.model.effects
import app.absentmotion.model.flowMotionBlur
import app.absentmotion.model.flowQuality
import app.absentmotion.model.layerIdSet
import app.absentmotion.model.posZ
import app.absentmotion.model.remapped
import app.absentmotion.model.tilt
import app.absentmotion.model.timeInterpolation
import app.absentmotion.model.TimeInterpolation
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.File

class ClipLibraryTest {
    @get:Rule val tmp = TemporaryFolder()
    private lateinit var root: File
    private lateinit var mediaSource: File
    private var nowMs = 1_000L

    @Before fun setUp() {
        root = tmp.newFolder("files", "clip_library")
        val src = tmp.newFolder("source")
        mediaSource = File(src, "anime_clip.mp4").apply { writeBytes(byteArrayOf(1, 2, 3, 4, 5, 6, 7, 8)) }
        nowMs = 1_000L
    }

    private fun newLibrary(): ClipLibrary = ClipLibrary(
        root = root,
        freeSpace = { 100L * 1024L * 1024L },
        clock = { nowMs++ },
    )

    private fun twixtorSceneXml(videoUri: String): String =
        """
        <scene title="Test" width="1080" height="1920" fps="60" totalTime="5000">
          <media uri="$videoUri" filename="anime_clip.mp4" title="Anime" type="video/mp4" width="1080" height="1920" duration="5000000" fps="60.0"/>
          <shape id="10" label="Gojo Twixtor" startTime="1200" endTime="3200" fillType="media" fillVideo="$videoUri" mediaFillMode="fill" inTime="500" outTime="2500" threeD="true" timeInterp="optical_flow" flowQuality="high" flowMotionBlur="high" crop="0.1,0.1,0.9,0.9" s=".rect">
            <transform>
              <location value="540,960,-120">
                <kf t="0" v="540,960,-120" e="cubicBezier 0.42 0.0 0.58 1.0"/>
                <kf t="1" v="620,880,-40"/>
              </location>
              <rotation value="18"/>
              <tilt value="12,-8"/>
              <scale value="1.25,1.25"/>
            </transform>
            <speedMap>
              <kf t="0" v="0.4"/>
              <kf t="1" v="2.5"/>
            </speedMap>
            <effect id="app.absentmotion.twixtor.flow"/>
            <property name="size" type="vec2" value="540,960"/>
          </shape>
        </scene>
        """.trimIndent()

    @Test fun indexRoundTripAndCorruptBackupRecovery() {
        val library = newLibrary()
        val scene = Scene.parse(twixtorSceneXml(mediaSource.toURI().toString()))
        val layer = scene.layer(10)!!
        val saved = library.saveFromLayer(
            layer = layer,
            hostScene = scene,
            name = "Gojo Slowmo",
            tags = listOf("JJK", "Twixtor", "jjk"),
            thumbBytes = byteArrayOf(9, 8, 7),
        )
        val firstBackup = File(root, "index.json.bak")
        assertTrue(firstBackup.isFile)
        assertEquals(listOf("JJK", "Twixtor"), saved.tags)

        val second = library.saveFromLayer(layer, scene, name = "Second Entry")
        assertEquals(2, newLibrary().list().size)

        val indexFile = File(root, "index.json")
        indexFile.writeText("{corrupted-json!!!")

        val reloaded = newLibrary().list()
        assertEquals(2, reloaded.size)
        assertEquals(setOf(saved.id, second.id), reloaded.map { it.id }.toSet())
        assertTrue(File(root, "index.json.corrupt").isFile)

        indexFile.writeText("broken")
        firstBackup.writeText("also broken")
        assertTrue(newLibrary().list().isEmpty())
    }

    @Test fun filterSearchFavoriteAndSortModes() {
        val library = newLibrary()
        val plainScene = Scene.parse(
            """
            <scene title="S" width="1080" height="1920" fps="30" totalTime="5000">
              <media uri="${mediaSource.toURI()}" filename="anime_clip.mp4" type="video/mp4" width="1080" height="1920" duration="4000000" fps="30"/>
              <shape id="1" label="Beta Plain" startTime="0" endTime="1000" fillType="media" fillVideo="${mediaSource.toURI()}" s=".rect"/>
              <shape id="2" label="Alpha Twx" startTime="0" endTime="3500" timeInterp="optical_flow" fillType="media" fillVideo="${mediaSource.toURI()}" s=".rect"/>
              <shape id="3" label="Gamma Overlay" startTime="0" endTime="2000" fillType="color" s=".rect"/>
            </scene>
            """.trimIndent(),
        )
        val b = library.saveFromLayer(plainScene.layer(1)!!, plainScene, name = "Beta Plain", category = SavedClipCategory.CLIP, tags = listOf("AMV"))
        val a = library.saveFromLayer(plainScene.layer(2)!!, plainScene, name = "Alpha Twx", category = SavedClipCategory.TWIXTOR, tags = listOf("Flow", "JJK"))
        val c = library.saveFromLayer(plainScene.layer(3)!!, plainScene, name = "Gamma Overlay", category = SavedClipCategory.OVERLAY, tags = listOf("Light"))

        library.toggleFavorite(a.id)
        library.markUsed(c.id)
        library.markUsed(c.id)
        library.markUsed(b.id)

        assertEquals(listOf(a.id), library.list(category = SavedClipCategory.TWIXTOR).map { it.id })
        assertEquals(listOf(a.id), library.list(favoritesOnly = true).map { it.id })
        assertEquals(listOf(a.id), library.list(query = "jjk").map { it.id })
        assertEquals(listOf(c.id), library.list(query = "gamma").map { it.id })
        assertEquals(listOf(a.id, b.id, c.id), library.list(sortOrder = SavedClipSort.NAME).map { it.id })
        assertEquals(listOf(a.id, c.id, b.id), library.list(sortOrder = SavedClipSort.DURATION).map { it.id })
        assertEquals(listOf(c.id, b.id, a.id), library.list(sortOrder = SavedClipSort.MOST_USED).map { it.id })
        assertEquals(listOf(b.id, c.id, a.id), library.list(sortOrder = SavedClipSort.RECENT).map { it.id })
    }

    @Test fun autoDetectsTwixtorAndSpeedRemapVariants() {
        val flow = Scene.parse("""<scene><shape id="1" timeInterp="optical_flow" s=".rect"/></scene>""").layer(1)!!
        val remap = Scene.parse("""<scene><shape id="1" s=".rect"><timeRemap><kf t="0" v="0"/><kf t="1" v="500"/></timeRemap></shape></scene>""").layer(1)!!
        val speedKeyframed = Scene.parse("""<scene><shape id="1" s=".rect"><speedMap><kf t="0" v="0.5"/><kf t="1" v="2"/></speedMap></shape></scene>""").layer(1)!!
        val aiSmooth = Scene.parse("""<scene><shape id="1" s=".rect"><aiMark kind="smooth" original="a" result="b"/></shape></scene>""").layer(1)!!
        val effect = Scene.parse("""<scene><shape id="1" s=".rect"><effect id="com.reel.twixtor.pro"/></shape></scene>""").layer(1)!!
        val nested = Scene.parse("""<scene><embedScene id="1" startTime="0" endTime="1000"><scene><shape id="2" timeInterp="optical_flow" s=".rect"/></scene></embedScene></scene>""").layer(1)!!
        val plain = Scene.parse("""<scene><shape id="1" startTime="0" endTime="1000" s=".rect"/></scene>""").layer(1)!!

        assertTrue(detectTwixtorOrSpeedRemap(flow))
        assertTrue(detectTwixtorOrSpeedRemap(remap))
        assertTrue(detectTwixtorOrSpeedRemap(speedKeyframed))
        assertTrue(detectTwixtorOrSpeedRemap(aiSmooth))
        assertTrue(detectTwixtorOrSpeedRemap(effect))
        assertTrue(detectTwixtorOrSpeedRemap(nested))
        assertFalse(detectTwixtorOrSpeedRemap(plain))
    }

    @Test fun buildInsertableLayerRemapsIdsPreservesPropertiesAndShiftsTimestamp() {
        val library = newLibrary()
        val scene = Scene.parse(twixtorSceneXml(mediaSource.toURI().toString()))
        val saved = library.saveFromLayer(scene.layer(10)!!, scene, name = "Flow3D")
        assertTrue(saved.hasTwixtorOrSpeedRemap)
        assertEquals(SavedClipCategory.TWIXTOR, saved.category)

        mediaSource.delete()
        val managed = library.mediaFile(saved)!!
        assertTrue(managed.isFile)

        val existingIds = mutableSetOf(1L, 10L)
        val firstResult = library.buildInsertableLayer(saved, insertAtUs = 2_500_000L, existingLayerIds = existingIds, targetScene = scene)
        val firstClip = (firstResult as ClipBuildResult.Ready).clip
        existingIds += firstClip.layer.node.layerIdSet()

        val secondResult = library.buildInsertableLayer(saved, insertAtUs = 6_000_000L, existingLayerIds = existingIds, targetScene = scene)
        val secondClip = (secondResult as ClipBuildResult.Ready).clip

        assertNotEquals(10L, firstClip.layer.id)
        assertNotEquals(firstClip.layer.id, secondClip.layer.id)
        assertEquals(2500, firstClip.layer.startTime)
        assertEquals(4500, firstClip.layer.endTime)
        assertEquals(6000, secondClip.layer.startTime)
        assertEquals(8000, secondClip.layer.endTime)
        assertTrue(firstClip.layer.is3d)
        assertEquals(-120f, firstClip.layer.posZ, 1e-3f)
        assertEquals(12f, firstClip.layer.tilt.first, 1e-3f)
        assertEquals(-8f, firstClip.layer.tilt.second, 1e-3f)
        assertEquals(TimeInterpolation.OpticalFlow, firstClip.layer.timeInterpolation)
        assertEquals(SmoothLevel.High, firstClip.layer.flowQuality)
        assertEquals(FlowMotionBlur.High, firstClip.layer.flowMotionBlur)
        assertTrue(firstClip.layer.node.child("speedMap") != null)
        assertTrue(firstClip.layer.effects.any { it["id"] == "app.absentmotion.twixtor.flow" })
        assertEquals("0.1,0.1,0.9,0.9", firstClip.layer.node["crop"])
        assertEquals(managed.toURI().toString(), firstClip.layer.mediaFill?.uri)
        assertTrue(firstClip.media.any { it.uri == managed.toURI().toString() })

        val nestedScene = Scene.parse(
            """
            <scene width="1080" height="1920" fps="30">
              <embedScene id="40" startTime="0" endTime="1500">
                <scene width="1080" height="1920" fps="30" totalTime="1500">
                  <shape id="41" startTime="0" endTime="1500" s=".rect"/>
                </scene>
              </embedScene>
            </scene>
            """.trimIndent(),
        )
        val savedGroup = library.saveFromLayer(nestedScene.layer(40)!!, nestedScene, name = "Group")
        val used = mutableSetOf(40L, 41L)
        val g1 = (library.buildInsertableLayer(savedGroup, 0L, used) as ClipBuildResult.Ready).clip
        val g1Ids = g1.layer.node.layerIdSet()
        assertTrue(g1Ids.none { it in used })
        used += g1Ids
        val g2 = (library.buildInsertableLayer(savedGroup, 1_000_000L, used) as ClipBuildResult.Ready).clip
        assertTrue(g2.layer.node.layerIdSet().none { it in used })
    }

    @Test fun orphanSafeDeletePreservesSharedMediaUntilLastReference() {
        val library = newLibrary()
        val scene = Scene.parse(twixtorSceneXml(mediaSource.toURI().toString()))
        val original = library.saveFromLayer(
            layer = scene.layer(10)!!,
            hostScene = scene,
            name = "Original",
            thumbBytes = byteArrayOf(4, 5, 6),
        )
        val copy = library.duplicate(original.id)!!
        val sharedMedia = library.mediaFile(original)!!
        val sharedThumb = library.thumbFile(original)!!
        assertTrue(sharedMedia.isFile)
        assertTrue(sharedThumb.isFile)

        assertTrue(library.delete(original.id))
        assertTrue(sharedMedia.isFile)
        assertTrue(sharedThumb.isFile)
        assertFalse(library.elementFile(original)!!.exists())
        assertNotNull(library.get(copy.id))

        val copyInsert = library.buildInsertableLayer(copy, 0L, emptySet())
        assertTrue(copyInsert is ClipBuildResult.Ready)

        assertTrue(library.delete(copy.id))
        assertFalse(sharedMedia.exists())
        assertFalse(sharedThumb.exists())
        assertFalse(library.elementFile(copy)!!.exists())
    }

    @Test fun missingMediaAndCorruptXmlFailGracefully() {
        val library = newLibrary()
        val scene = Scene.parse(twixtorSceneXml(mediaSource.toURI().toString()))
        val saved = library.saveFromLayer(scene.layer(10)!!, scene, name = "BrokenCheck")
        val managedMedia = library.mediaFile(saved)!!
        assertTrue(managedMedia.delete())

        val missing = library.buildInsertableLayer(saved, 0L, emptySet())
        assertTrue(missing is ClipBuildResult.MissingMedia)
        assertEquals(managedMedia.name, (missing as ClipBuildResult.MissingMedia).fileName)

        val xml = library.elementFile(saved)!!
        xml.writeText("<not-valid-xml")
        assertTrue(library.buildInsertableLayer(saved, 0L, emptySet()) is ClipBuildResult.InvalidClip)
    }

    @Test fun importedRawClipInTwixtorCategoryDoesNotAttachFakeEffectsAndMediaAccessAllowsManagedMedia() {
        val library = newLibrary()
        val imported = library.importMediaClip(
            sourcePath = mediaSource.toURI().toString(),
            name = "Raw Twixtor Base",
            category = SavedClipCategory.TWIXTOR,
            tags = listOf("base"),
            durationUs = 3_000_000L,
            width = 1080,
            height = 1920,
            fps = 60f,
            isVideo = true,
        )
        assertFalse(imported.hasTwixtorOrSpeedRemap)
        assertEquals(SavedClipCategory.TWIXTOR, imported.category)

        val target = Scene.create("Host", 1080, 1920, 60, 0)
        val built = library.buildInsertableLayer(imported, 1_500_000L, emptySet(), target) as ClipBuildResult.Ready
        assertTrue(built.clip.layer.effects.isEmpty())
        assertEquals(TimeInterpolation.Off, built.clip.layer.timeInterpolation)
        assertFalse(built.clip.layer.remapped)
        assertEquals(1500, built.clip.layer.startTime)
        assertEquals(4500, built.clip.layer.endTime)

        val filesRoot = root.parentFile!!
        val access = MediaAccess.forPhone(filesRoot)
        val managedFile = library.mediaFile(imported)!!
        assertTrue(access.allows(managedFile.toURI().toString()))
        assertFalse(access.allows(File(root, "index.json").toURI().toString()))
        assertFalse(access.allows(library.elementFile(imported)!!.toURI().toString()))
    }

    @Test fun preservesLowAndHighFlowQualityThroughSaveAndGroupInsert() {
        val library = newLibrary()
        val scene = Scene.parse(
            """
            <scene title="S" width="1080" height="1920" fps="60" totalTime="5000">
              <media uri="${mediaSource.toURI()}" filename="anime_clip.mp4" type="video/mp4" width="1080" height="1920" duration="4000000" fps="60"/>
              <shape id="1" label="LowFlow" startTime="0" endTime="2000" fillType="media" fillVideo="${mediaSource.toURI()}" timeInterp="optical_flow" flowQuality="low" flowMotionBlur="medium" s=".rect"/>
              <embedScene id="2" startTime="0" endTime="2000">
                <scene width="1080" height="1920" fps="60" totalTime="2000">
                  <shape id="3" label="HighFlow" startTime="0" endTime="2000" fillType="media" fillVideo="${mediaSource.toURI()}" timeInterp="optical_flow" flowQuality="high" s=".rect"/>
                </scene>
              </embedScene>
            </scene>
            """.trimIndent(),
        )
        val lowSaved = library.saveFromLayer(scene.layer(1)!!, scene, name = "LowFlow")
        val lowReady = (library.buildInsertableLayer(lowSaved, 0L, setOf(1L, 2L, 3L), scene) as ClipBuildResult.Ready).clip
        assertEquals(TimeInterpolation.OpticalFlow, lowReady.layer.timeInterpolation)
        assertEquals(SmoothLevel.Low, lowReady.layer.flowQuality)
        assertEquals(FlowMotionBlur.Medium, lowReady.layer.flowMotionBlur)

        val groupSaved = library.saveFromLayer(scene.layer(2)!!, scene, name = "GroupHighFlow")
        val groupReady = (library.buildInsertableLayer(groupSaved, 500_000L, setOf(1L, 2L, 3L), scene) as ClipBuildResult.Ready).clip
        val nestedLayer = groupReady.layer.nested!!.layers.single()
        assertEquals(TimeInterpolation.OpticalFlow, nestedLayer.timeInterpolation)
        assertEquals(SmoothLevel.High, nestedLayer.flowQuality)
    }
}
