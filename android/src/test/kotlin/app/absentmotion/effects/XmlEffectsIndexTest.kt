package app.absentmotion.effects

import org.json.JSONArray
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertTrue
import org.junit.Test
import java.io.File

class XmlEffectsIndexTest {
    private val assetsRoot = File("../shared/assets")
    private val xmlDir = File(assetsRoot, "xml_effects")

    @Test fun xmlEffectsIndexParsesAllEntriesAndMatchesAssets() {
        val indexFile = File(xmlDir, "index.json")
        assertTrue("xml_effects/index.json exists", indexFile.isFile)
        val array = JSONArray(indexFile.readText())
        assertTrue("xml_effects/index.json has entries", array.length() > 0)

        val ids = HashSet<String>(array.length())
        val files = HashSet<String>(array.length())
        for (i in 0 until array.length()) {
            val obj = array.getJSONObject(i)
            val def = EffectDefinition.parseXmlIndexEntry(obj)
            assertNotNull("entry $i parses", def)
            def!!
            assertTrue("unique id ${def.id}", ids.add(def.id))
            val relFile = obj.getString("file")
            assertTrue("unique file $relFile", files.add(relFile))
            assertTrue("xml exists: $relFile", File(xmlDir, relFile).isFile)
            assertEquals("xml_effects/$relFile", def.xmlAsset)
            assertTrue("isXmlEffect", def.isXmlEffect)
            if (def.xmlThumb != null) {
                assertTrue("thumb exists: ${def.xmlThumb}", File(assetsRoot, def.xmlThumb).isFile)
                assertEquals(def.xmlThumb, def.thumbnail)
            } else {
                assertEquals("", def.thumbnail)
            }
        }

        val pedg = EffectDefinition.parseXmlIndexEntry(
            (0 until array.length()).map { array.getJSONObject(it) }.first { it.getString("file") == "deep-glow-ae.xml" },
        )!!
        assertEquals("nova.effect.pedg", pedg.id)
        assertEquals("ae", pedg.xmlPack)
        assertEquals("xml_effects/thumb/deep-glow-ae.webp", pedg.thumbnail)
        assertTrue(pedg.params.isNotEmpty())
    }
}
