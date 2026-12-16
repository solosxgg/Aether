package app.absentmotion.library

import app.absentmotion.R
import app.absentmotion.i18n.txt
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.ByteArrayInputStream
import java.io.ByteArrayOutputStream
import java.util.zip.ZipEntry
import java.util.zip.ZipOutputStream

class NovaImporterTest {
    @get:Rule val tmp = TemporaryFolder()

    private fun zip(entries: List<Pair<String, ByteArray>>): ByteArray {
        val out = ByteArrayOutputStream()
        ZipOutputStream(out).use { z ->
            for ((name, bytes) in entries) {
                z.putNextEntry(ZipEntry(name))
                z.write(bytes)
                z.closeEntry()
            }
        }
        return out.toByteArray()
    }

    @Test fun importsNovaProjectWithLayersGroupsCurvesAndReportsMissing() {
        val projectJson = """
        {
          "name": "%D0%9F%D1%80%D0%BE%D0%B5%D0%BA%D1%82%20Nova",
          "width": 1080,
          "height": 1920,
          "fpsNumerator": 60,
          "fpsDenominator": 1,
          "durationUs": 2000000,
          "background": [0.0, 0.0, 0.0, 1.0],
          "usaCamera": true,
          "camera": {
            "position": {"kind": "VEC3", "staticValue": [0.0, 0.0, 0.0], "keys": []},
            "focalLength": {"kind": "FLOAT", "staticValue": [1200.0], "keys": []},
            "rotation": {"kind": "VEC3", "staticValue": [0.0, 0.0, 0.0], "keys": []}
          },
          "layers": [
            {
              "id": "m1",
              "name": "Photo",
              "startUs": 0,
              "endUs": 2000000,
              "visible": true,
              "locked": false,
              "blendMode": 0,
              "groupId": "g1",
              "content": {"kind": "media", "uri": "file:///orig/pic.png", "mediaKind": "IMAGE"},
              "transform": {
                "position": {"kind": "VEC2", "staticValue": [10.0, -20.0], "keys": []},
                "scale": {"kind": "VEC2", "staticValue": [1.0, 1.0], "keys": []},
                "rotation": {"kind": "ANGLE", "staticValue": [0.0], "keys": [
                  {"timeUs": 0, "value": [0.0], "easing": {"kind": "bezier", "x1": 0.25, "y1": 0.1, "x2": 0.25, "y2": 1.0}},
                  {"timeUs": 1000000, "value": [45.0], "easing": {"kind": "linear", "x1": 0.0, "y1": 0.0, "x2": 0.0, "y2": 0.0}}
                ]},
                "skew": {"kind": "VEC2", "staticValue": [15.0, 0.0], "keys": []},
                "opacity": {"kind": "FLOAT", "staticValue": [1.0], "keys": []}
              },
              "effects": [
                {
                  "manifestId": "nova.effect.curves",
                  "enabled": true,
                  "values": {"keepLuma": {"kind": "BOOL", "staticValue": [0.0], "keys": []}},
                  "curves": {"curve": {"master": [0.0, 0.0, 0.5, 0.75, 1.0, 1.0], "red": [0.0, 0.0, 1.0, 1.0]}}
                },
                {
                  "manifestId": "com.alightcreative.effects.gaussianblurplus",
                  "enabled": false,
                  "values": {"strength": {"kind": "FLOAT", "staticValue": [0.2], "keys": []}}
                }
              ]
            },
            {
              "id": "t1",
              "name": "Title",
              "startUs": 500000,
              "endUs": 1500000,
              "visible": true,
              "locked": true,
              "blendMode": 2,
              "groupId": "g1",
              "parentId": "m1",
              "content": {
                "kind": "text",
                "text": "Hello",
                "fontSize": {"kind": "FLOAT", "staticValue": [96.0], "keys": []},
                "fontFamily": "galeria:Montserrat-Bold.ttf",
                "alignment": "CENTER",
                "color": {"kind": "COLOR", "staticValue": [1.0, 1.0, 1.0, 1.0], "keys": []},
                "letterSpacing": {"kind": "FLOAT", "staticValue": [0.25], "keys": []},
                "lineHeight": {"kind": "FLOAT", "staticValue": [1.15], "keys": []}
              },
              "transform": {
                "position": {"kind": "VEC2", "staticValue": [0.0, 0.0], "keys": []},
                "scale": {"kind": "VEC2", "staticValue": [1.0, 1.0], "keys": []},
                "rotation": {"kind": "ANGLE", "staticValue": [0.0], "keys": []},
                "opacity": {"kind": "FLOAT", "staticValue": [1.0], "keys": []}
              },
              "effects": []
            },
            {
              "id": "g1",
              "name": "MaskGrp",
              "startUs": 0,
              "endUs": 2000000,
              "visible": true,
              "locked": false,
              "blendMode": 0,
              "mascaraDoGrupo": "MASCARA",
              "content": {"kind": "group"},
              "transform": {
                "position": {"kind": "VEC2", "staticValue": [0.0, 0.0], "keys": []},
                "scale": {"kind": "VEC2", "staticValue": [1.0, 1.0], "keys": []},
                "rotation": {"kind": "ANGLE", "staticValue": [0.0], "keys": []},
                "opacity": {"kind": "FLOAT", "staticValue": [1.0], "keys": []}
              },
              "effects": []
            },
            {
              "id": "adj1",
              "name": "Adj",
              "startUs": 0,
              "endUs": 2000000,
              "visible": true,
              "locked": false,
              "blendMode": 0,
              "content": {"kind": "adjustment"},
              "transform": {},
              "effects": [
                {"manifestId": "nova.effect.mblooks.lut", "enabled": true, "values": {"strength": {"kind": "FLOAT", "staticValue": [100.0], "keys": []}}}
              ]
            },
            {
              "id": "ext1",
              "name": "MissingClip",
              "startUs": 0,
              "endUs": 1000000,
              "visible": true,
              "locked": false,
              "blendMode": 0,
              "content": {"kind": "media", "uri": "content://media/external/video/media/999", "mediaKind": "VIDEO", "muted": true},
              "transform": {},
              "effects": []
            },
            {
              "id": "sq1",
              "name": "SquareOutline",
              "startUs": 0,
              "endUs": 1000000,
              "visible": true,
              "locked": false,
              "blendMode": 0,
              "content": {
                "kind": "shape",
                "shapeId": "nova.shape.rect",
                "params": {
                  "width": {"kind": "FLOAT", "staticValue": [502.0], "keys": []},
                  "height": {"kind": "FLOAT", "staticValue": [500.0], "keys": []}
                },
                "fill": {"kind": "COLOR", "staticValue": [1.0, 0.82, 0.25, 1.0], "keys": []},
                "strokeColor": {"kind": "COLOR", "staticValue": [1.0, 1.0, 1.0, 1.0], "keys": []},
                "strokeWidth": {"kind": "FLOAT", "staticValue": [17.5], "keys": []},
                "formaModo": "NENHUM"
              },
              "transform": {},
              "effects": [
                {
                  "manifestId": "nova.effect.swarppuddle",
                  "enabled": true,
                  "values": {
                    "center": {"kind": "VEC2", "staticValue": [0.5, 0.5], "keys": []},
                    "radius": {"kind": "FLOAT", "staticValue": [0.38], "keys": []},
                    "rippleAmount": {"kind": "FLOAT", "staticValue": [0.4], "keys": []},
                    "rippleCount": {"kind": "FLOAT", "staticValue": [18.0], "keys": []},
                    "speed": {"kind": "FLOAT", "staticValue": [1.0], "keys": []}
                  }
                }
              ]
            }
          ]
        }
        """.trimIndent()
        val manifestoJson = """{"midias":[{"caminho":"midia/0001-pic.png","uriOriginal":"file:///orig/pic.png"}]}"""
        val pngBytes = byteArrayOf(0x89.toByte(), 'P'.code.toByte(), 'N'.code.toByte(), 'G'.code.toByte(), 0, 0, 0, 0)
        val archive = zip(
            listOf(
                "nova-project" to ByteArray(0),
                "projeto.json" to projectJson.toByteArray(),
                "manifesto.json" to manifestoJson.toByteArray(),
                "midia/0001-pic.png" to pngBytes,
                "capa.png" to pngBytes,
            ),
        )
        val store = ProjectStore(tmp.newFolder())
        val supported = setOf("absent.backdrop", "absent.gaussianblur", "nova.effect.curves")
        val importer = Importer(
            store,
            exists = { it.startsWith("file:") },
            canRun = { it in supported },
            hasFont = { it.startsWith("googlefonts?") },
        )
        val report = importer.import { ByteArrayInputStream(archive) }.single()
        assertFalse(report.template)
        assertEquals("Проект Nova", report.title)
        assertTrue(store.thumbnailFile(report.id).isFile)

        val scene = store.load(report.id)!!.node
        assertEquals("1080", scene["width"])
        assertEquals("1920", scene["height"])
        assertEquals("60", scene["fps"])

        val embed = scene.children.first { it.name == "embedScene" }
        val inner = embed.child("scene")!!
        val photo = inner.children.first { it["label"] == "Photo" }
        val title = inner.children.first { it["label"] == "Title" }
        assertTrue(photo["fillImage"]!!.endsWith("0001-pic.png"))
        assertEquals("true", title["clippingMask"])
        assertEquals("multiply", title["blending"])
        assertEquals(photo["id"], title["parent"])
        assertEquals("all", title["lock"])
        assertEquals("color", title["fillType"])
        assertEquals("fill", title["mediaFillMode"])
        assertEquals("pixel", title["textMetrics"])
        assertEquals("googlefonts?name=Montserrat&weight=700", title["font"])
        val spacingFx = title.children.firstOrNull { it.name == "effect" && it["id"] == "absent.textspacing" }
        assertNotNull(spacingFx)
        assertEquals("0.250000", spacingFx!!.children.first { it["name"] == "letterspacing" }["value"])
        assertEquals("1.150000", spacingFx.children.first { it["name"] == "linespacing" }["value"])

        val square = scene.children.first { it["label"] == "SquareOutline" }
        assertEquals("none", square["fillType"])
        assertEquals(null, square.child("fillColor"))
        assertNotNull(square.child("path-stroke"))
        val puddleFx = square.children.first { it.name == "effect" && it["id"] == "nova.effect.swarppuddle" }
        assertEquals("0.100000", puddleFx.children.first { it["name"] == "amplitude" }["value"])
        assertEquals("18.000000", puddleFx.children.first { it["name"] == "frequency" }["value"])
        assertEquals("570.000000", puddleFx.children.first { it["name"] == "outerRadius" }["value"])

        val rotKeys = photo.child("transform")!!.child("rotation")!!.children.filter { it.name == "kf" }
        assertEquals(2, rotKeys.size)
        assertEquals("cubicBezier 0.250000 0.100000 0.250000 1.000000", rotKeys[1]["e"])

        val curveFx = photo.children.first { it.name == "effect" && it["id"] == "nova.effect.curves" }
        assertNotNull(curveFx.children.firstOrNull { it["name"] == "novaCurveMaster" })
        val blurFx = photo.children.first { it.name == "effect" && it["id"] == "absent.gaussianblur" }
        assertEquals("true", blurFx["hidden"])

        val adj = scene.children.first { it["label"] == "Adj" }
        val adjFx = adj.children.filter { it.name == "effect" }
        assertEquals("absent.backdrop", adjFx.first()["id"])

        assertNotNull(scene.children.firstOrNull { it.name == "camera" })
        assertEquals(null, report.sections.firstOrNull { it.first == txt(R.string.library_report_unknown) })
        assertTrue(report.sections.any { it.first == txt(R.string.library_report_cannot_run) })
        assertTrue(report.sections.any { it.first == txt(R.string.library_report_media) })
    }
}
