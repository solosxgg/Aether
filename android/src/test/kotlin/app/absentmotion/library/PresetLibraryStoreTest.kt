package app.absentmotion.library

import app.absentmotion.model.SELECTIVE_TEXT_FILL_ID
import app.absentmotion.model.Scene
import app.absentmotion.model.XmlNode
import app.absentmotion.model.effects
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.ByteArrayOutputStream
import java.io.File
import java.util.zip.ZipEntry
import java.util.zip.ZipOutputStream

class PresetLibraryStoreTest {
    @get:Rule val tmp = TemporaryFolder()

    private fun ccXml(title: String = "Cine Grade"): String = """
        <scene title="$title" width="1080" height="1920" fps="30" totalTime="2000">
            <shape id="1" label="$title" startTime="0" endTime="2000" fillType="color" s=".rect">
                <effect id="absent.exposure"><property name="exposure" value="0.3"/></effect>
                <effect id="absent.curves"/>
            </shape>
        </scene>
    """.trimIndent()

    private fun shakeXml(title: String = "Hard Shake"): String = """
        <scene title="$title" width="1080" height="1920" fps="30" totalTime="1500">
            <shape id="1" label="$title" startTime="0" endTime="1500" fillType="color" s=".rect">
                <effect id="absent.autoshake"/>
            </shape>
        </scene>
    """.trimIndent()

    @Test
    fun importAutoSortsWhenEnabledAndPlacesInCustomWhenDisabled() {
        val dir = tmp.newFolder("presets")
        val store = PresetStore(dir)
        val importer = PresetImporter(store)

        val xmlFile = File(tmp.root, "grade.xml").apply { writeText(ccXml("Teal Grade")) }
        val autoResult = importer.importPresets(xmlFile, autoSortEnabled = true)
        assertEquals(1, autoResult.count)
        assertEquals(PresetCategory.CC, autoResult.imported.single().preset.category)
        assertTrue(autoResult.imported.single().preset.metadata.autoCategorized)
        assertTrue(autoResult.imported.single().preset.metadata.imported)

        val customResult = importer.importPresets(xmlFile, autoSortEnabled = false)
        assertEquals(1, customResult.count)
        assertEquals(PresetCategory.CUSTOM, customResult.imported.single().preset.category)
        assertFalse(customResult.imported.single().preset.metadata.autoCategorized)
        assertTrue(customResult.imported.single().preset.metadata.imported)
    }

    @Test
    fun multiPresetXmlAndZipPackRouteEachEntryIndependently() {
        val dir = tmp.newFolder("multi")
        val store = PresetStore(dir)
        val importer = PresetImporter(store)

        // Multi-layer XML pack
        val multiLayerXml = File(tmp.root, "pack.xml").apply {
            writeText(
                """
                <scene title="Editor Pack" width="1080" height="1920" fps="30" totalTime="2000">
                    <shape id="1" label="Warm CC" startTime="0" endTime="2000" fillType="color" s=".rect">
                        <effect id="absent.exposure"/>
                        <effect id="absent.vignette"/>
                    </shape>
                    <shape id="2" label="Film CC" startTime="0" endTime="2000" fillType="color" s=".rect">
                        <effect id="absent.huesaturation"/>
                        <effect id="absent.colorbalance"/>
                    </shape>
                    <shape id="3" label="Hit Shake" startTime="0" endTime="1000" fillType="color" s=".rect">
                        <effect id="absent.oscillate"/>
                    </shape>
                </scene>
                """.trimIndent(),
            )
        }
        val summary = importer.importPresets(multiLayerXml, autoSortEnabled = true)
        assertEquals(3, summary.count)
        assertEquals(2, summary.imported.count { it.preset.category == PresetCategory.CC })
        assertEquals(1, summary.imported.count { it.preset.category == PresetCategory.SHAKE })
        assertTrue(summary.formatSummary().contains("Imported 3 presets"))

        // Zip pack containing multiple XML presets
        val zipFile = File(tmp.root, "bundle.zip")
        ZipOutputStream(zipFile.outputStream()).use { zip ->
            zip.putNextEntry(ZipEntry("cc/cine.xml"))
            zip.write(ccXml("Zip CC").toByteArray())
            zip.closeEntry()
            zip.putNextEntry(ZipEntry("shake/hit.xml"))
            zip.write(shakeXml("Zip Shake").toByteArray())
            zip.closeEntry()
        }
        val zipSummary = importer.importPresets(zipFile, autoSortEnabled = true)
        assertEquals(2, zipSummary.count)
        assertEquals(PresetCategory.CC, zipSummary.imported.first { it.preset.title == "Zip CC" }.preset.category)
        assertEquals(PresetCategory.SHAKE, zipSummary.imported.first { it.preset.title == "Zip Shake" }.preset.category)
    }

    @Test
    fun manualReassignmentSearchCountsAndExportRoundtripPersist() {
        val dir = tmp.newFolder("manage")
        val store = PresetStore(dir)

        val sceneCc = Scene.parse(ccXml("Night CC"))
        val savedCc = store.saveFromLayer(sceneCc, sceneCc.layers.single(), "Night CC")
        assertEquals(PresetCategory.CC, savedCc.category)

        val sceneText = Scene.parse(
            """
            <scene title="Lyric Glow" width="1080" height="1920" fps="30" totalTime="2000">
                <text id="1" label="Lyric Glow" startTime="0" endTime="2000" fillType="color" size="42">
                    <content>Hi</content>
                    <effect id="$SELECTIVE_TEXT_FILL_ID"/>
                </text>
            </scene>
            """.trimIndent(),
        )
        val savedText = store.saveFromLayer(sceneText, sceneText.layers.single(), "Lyric Glow")
        assertEquals(PresetCategory.TEXT, savedText.category)

        val counts = store.categoryCounts()
        assertEquals(2, counts[PresetCategory.ALL])
        assertEquals(1, counts[PresetCategory.CC])
        assertEquals(1, counts[PresetCategory.TEXT])
        assertEquals(0, counts[PresetCategory.SHAKE])

        // Search by contained effect id
        val byEffect = store.search("exposure")
        assertEquals(listOf(savedCc.id), byEffect.map { it.id })

        // Reassign category and verify persistence across reload
        val moved = store.updateCategory(savedCc.id, PresetCategory.CUSTOM)
        assertNotNull(moved)
        assertEquals(PresetCategory.CUSTOM, store.load(savedCc.id)!!.category)
        assertFalse(store.load(savedCc.id)!!.metadata.autoCategorized)

        // Export .aetherpreset and re-import into a clean store
        val exported = ByteArrayOutputStream().also { store.exportPreset(savedText.id, it) }.toByteArray()
        val targetStore = PresetStore(tmp.newFolder("reimport"))
        val reimported = PresetImporter(targetStore).importPresets(
            sourceName = "Lyric Glow.aetherpreset",
            autoSortEnabled = true,
        ) { exported.inputStream() }
        assertEquals(1, reimported.count)
        assertEquals("Lyric Glow", reimported.imported.single().preset.title)
        assertEquals(PresetCategory.TEXT, reimported.imported.single().preset.category)

        // Programmatic find & apply for MCP
        val found = targetStore.findByNameOrId("Lyric Glow")
        assertNotNull(found)
        val targetLayer = Scene.parse("""<scene width="1080" height="1920" fps="30"><text id="9" startTime="0" endTime="3000"><content>New</content></text></scene>""").layers.single()
        val applied = targetStore.applyPresetToLayer(targetLayer, found!!.id)
        assertNotNull(applied)
        assertEquals(listOf(SELECTIVE_TEXT_FILL_ID), applied!!.effects.map { it["id"] })
    }

    @Test
    fun legacyPresetsAutoClassifyOnLoadAndRespectWorkspaceIsolation() {
        val base = tmp.newFolder("files")
        val guestStore = PresetStore.forRoot(base, LOCAL_GUEST_ACCOUNT_ID)
        val legacyFile = File(WorkspacePaths.presetDir(base, LOCAL_GUEST_ACCOUNT_ID).apply { mkdirs() }, "legacy-shake.xml")
        val legacyXml = shakeXml("Legacy Shake")
        legacyFile.writeText(legacyXml)

        val loaded = guestStore.load("legacy-shake")
        assertNotNull(loaded)
        assertEquals(PresetCategory.SHAKE, loaded!!.category)
        // Legacy file on disk was not corrupted or deleted
        assertEquals(legacyXml, legacyFile.readText())

        // Account workspace remains strictly isolated
        val nsAccount = WorkspacePaths.namespaceForAccount("account-42")
        val accountStore = PresetStore.forRoot(base, nsAccount)
        assertTrue(accountStore.list().isEmpty())
        val accScene = Scene.parse(ccXml("Account CC"))
        accountStore.saveFromLayer(accScene, accScene.layers.single(), "Account CC")
        assertEquals(1, accountStore.list().size)
        assertEquals(1, guestStore.list().size)
        assertEquals("Legacy Shake", guestStore.list().single().title)
    }
}
