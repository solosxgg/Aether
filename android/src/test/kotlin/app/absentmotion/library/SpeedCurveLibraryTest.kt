package app.absentmotion.library

import app.absentmotion.model.CurvePoint
import app.absentmotion.model.Layer
import app.absentmotion.model.XmlNode
import app.absentmotion.model.curvesMatch
import app.absentmotion.model.speedCurve
import app.absentmotion.model.withSpeedCurve
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.File

class SpeedCurveLibraryTest {
    @get:Rule val tmp = TemporaryFolder()
    private lateinit var root: File
    private var nowMs = 10_000L

    @Before fun setUp() {
        root = tmp.newFolder("files", "curve_presets")
        nowMs = 10_000L
    }

    private fun newStore(): SpeedCurveLibrary = SpeedCurveLibrary(root = root, clock = { nowMs++ })

    private fun sampleCurve(peak: Float = 4f): List<CurvePoint> = listOf(
        CurvePoint(0f, 1f, null),
        CurvePoint(0.35f, peak, "cubicBezier 0.42 0 0.58 1"),
        CurvePoint(1f, 0.5f, "linear"),
    )

    @Test fun saveReloadBackupRecoveryAndCrud() {
        val store = newStore()
        val first = store.save("Whip In", sampleCurve(4f))!!
        val second = store.save("Slow Drop", sampleCurve(0.3f))!!

        val reloaded = newStore().list()
        assertEquals(2, reloaded.size)
        assertEquals("Slow Drop", reloaded[0].name)
        assertEquals("Whip In", reloaded[1].name)
        assertTrue(curvesMatch(sampleCurve(4f), reloaded.first { it.id == first.id }.points))

        val indexFile = File(root, "index.json")
        val backupFile = File(root, "index.json.bak")
        assertTrue(indexFile.isFile)
        assertTrue(backupFile.isFile)
        indexFile.writeText("{corrupt json!!")

        val recovered = newStore().list()
        assertEquals(2, recovered.size)
        assertTrue(File(root, "index.json.corrupt").isFile)
        assertNotNull(newStore().get(second.id))

        val overwritten = store.save("whip in", sampleCurve(6f), overwriteExisting = true)!!
        assertEquals(first.id, overwritten.id)
        assertEquals(2, store.list().size)
        assertEquals(6f, store.get(first.id)!!.points[1].speed, 1e-4f)

        val renamed = store.rename(first.id, "Turbo Whip")!!
        assertEquals("Turbo Whip", renamed.name)
        assertNull(store.rename(first.id, "   "))
        assertEquals(first.id, store.findByName("turbo whip")!!.id)
        assertEquals(1, store.nextDefaultIndex { "Custom $it" })

        assertTrue(store.delete(second.id))
        assertFalse(store.delete(second.id))
        assertEquals(1, store.list().size)
    }

    @Test fun applyingSavedPresetAcrossClipDurationsDoesNotMutatePreset() {
        val store = newStore()
        val saved = store.save("Flow Ramp", sampleCurve(3.5f))!!
        val originalPoints = saved.points.map { it.copy() }

        val shortClip = Layer(XmlNode("shape", linkedMapOf(
            "id" to "1", "startTime" to "0", "endTime" to "1500", "fillType" to "media",
            "fillVideo" to "content://short", "inTime" to "0", "outTime" to "1500", "s" to ".rect",
        )))
        val longClip = Layer(XmlNode("shape", linkedMapOf(
            "id" to "2", "startTime" to "0", "endTime" to "8000", "fillType" to "media",
            "fillVideo" to "content://long", "inTime" to "0", "outTime" to "8000", "s" to ".rect",
        )))

        val appliedShort = shortClip.withSpeedCurve(saved.points.map { it.copy() })
        val appliedLong = longClip.withSpeedCurve(saved.points.map { it.copy() })

        assertTrue(curvesMatch(originalPoints, appliedShort.speedCurve()!!))
        assertTrue(curvesMatch(originalPoints, appliedLong.speedCurve()!!))
        assertTrue(curvesMatch(originalPoints, store.get(saved.id)!!.points))
    }
}
