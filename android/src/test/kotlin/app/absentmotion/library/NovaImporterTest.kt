package app.absentmotion.library

import app.absentmotion.R
import app.absentmotion.i18n.txt
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.ByteArrayInputStream
import java.io.ByteArrayOutputStream
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.util.Base64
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

    @Test fun importsNovaTextLayerWithXmlEffectsAndFallbackFont() {
        val projectJson = """
        {
          "name": "Wizard Text Test",
          "width": 1080,
          "height": 1080,
          "fpsNumerator": 60,
          "fpsDenominator": 1,
          "durationUs": 2766667,
          "background": [0.0, 0.0, 0.0, 1.0],
          "layers": [
            {
              "id": "wiz1",
              "name": "WIZARD AMZ",
              "startUs": 766667,
              "endUs": 2766667,
              "visible": true,
              "locked": false,
              "blendMode": 0,
              "content": {
                "kind": "text",
                "text": "WIZARD AMZ",
                "fontSize": {"kind": "FLOAT", "staticValue": [96.0], "keys": []},
                "fontFamily": "arquivo:/data/user/0/com.novavision.editor.apk/files/fontes/Helvetica-Bold.ttf",
                "alignment": "CENTER",
                "color": {"kind": "COLOR", "staticValue": [1.0, 1.0, 1.0, 1.0], "keys": []},
                "letterSpacing": {"kind": "FLOAT", "staticValue": [0.0], "keys": []},
                "lineHeight": {"kind": "FLOAT", "staticValue": [1.15], "keys": []}
              },
              "transform": {
                "position": {"kind": "VEC2", "staticValue": [0.0, -25.69], "keys": []},
                "scale": {"kind": "VEC2", "staticValue": [1.22, 1.22], "keys": []},
                "rotation": {"kind": "ANGLE", "staticValue": [0.0], "keys": []},
                "opacity": {"kind": "FLOAT", "staticValue": [1.0], "keys": []}
              },
              "effects": [
                {"manifestId": "nova.effect.stextureplasma", "enabled": true, "values": {"glowBrightness": {"kind": "FLOAT", "staticValue": [3.86], "keys": []}}},
                {"manifestId": "nova.effect.pedg", "enabled": true, "values": {"radius": {"kind": "FLOAT", "staticValue": [500.0], "keys": []}, "exposure": {"kind": "FLOAT", "staticValue": [0.3], "keys": []}}},
                {"manifestId": "nova.effect.turbulentdisplace", "enabled": true, "values": {"quantidade": {"kind": "FLOAT", "staticValue": [54.1], "keys": []}, "tamanho": {"kind": "FLOAT", "staticValue": [100.0], "keys": []}}},
                {"manifestId": "nova.effect.aedropshadow", "enabled": true, "values": {"shadowDistance": {"kind": "FLOAT", "staticValue": [10.0], "keys": []}, "softness": {"kind": "FLOAT", "staticValue": [30.0], "keys": []}}},
                {"manifestId": "nova.effect.aeopticalflares", "enabled": true, "values": {"brightness": {"kind": "FLOAT", "staticValue": [283.1], "keys": []}, "renderMode": {"kind": "INT", "staticValue": [0.0], "keys": []}}},
                {"manifestId": "nova.effect.fractalnoise", "enabled": true, "values": {"contrast": {"kind": "FLOAT", "staticValue": [6.0], "keys": []}}},
                {"manifestId": "nova.effect.ae4colorgradient", "enabled": true, "values": {"blend": {"kind": "FLOAT", "staticValue": [100.0], "keys": []}, "blendingMode": {"kind": "INT", "staticValue": [0.0], "keys": []}}},
                {"manifestId": "nova.effect.plasma", "enabled": true, "values": {"scale": {"kind": "FLOAT", "staticValue": [40.0], "keys": []}}},
                {"manifestId": "nova.effect.bccprism", "enabled": true, "values": {"sampleCount": {"kind": "FLOAT", "staticValue": [199.0], "keys": []}, "prismAmount": {"kind": "FLOAT", "staticValue": [100.0], "keys": []}}}
              ]
            }
          ]
        }
        """.trimIndent()
        val archive = zip(listOf("nova-project" to ByteArray(0), "projeto.json" to projectJson.toByteArray()))
        val store = ProjectStore(tmp.newFolder())
        val supported = setOf(
            "nova.effect.stextureplasma",
            "nova.effect.pedg",
            "nova.effect.turbulentdisplace",
            "nova.effect.aedropshadow",
            "nova.effect.aeopticalflares",
            "nova.effect.fractalnoise",
            "nova.effect.ae4colorgradient",
            "nova.effect.plasma",
            "nova.effect.bccprism",
        )
        val importer = Importer(
            store,
            exists = { true },
            canRun = { it in supported },
            hasFont = { false },
        )
        val report = importer.import { ByteArrayInputStream(archive) }.single()
        val scene = store.load(report.id)!!.node
        val wiz = scene.children.first { it["label"] == "WIZARD AMZ" }
        assertEquals("color", wiz["fillType"])
        assertEquals("pixel", wiz["textMetrics"])
        assertEquals("32.000000", wiz["size"])
        assertEquals("1080", wiz["wrapWidth"])
        assertEquals("imported?name=Helvetica-Bold.ttf", wiz["font"])
        assertEquals("WIZARD AMZ", wiz.child("content")?.text)
        assertEquals("#ffffffff", wiz.child("fillColor")?.get("value"))
        val fxIds = wiz.children.filter { it.name == "effect" }.mapNotNull { it["id"] }
        assertTrue(supported.all { it in fxIds })
        assertFalse("absent.textspacing" in fxIds)
        assertEquals(null, wiz["_letterSpacing"])
        assertEquals("1.150000", wiz["_lineSpacing"])
        assertFalse(report.sections.any { it.first == txt(R.string.library_report_cannot_run) })
    }

    @Test fun extractsEmbeddedNlutForMblooksLutWithoutWarnings() {
        val header = java.nio.ByteBuffer.allocate(44 + 2 * 2 * 2 * 12).order(java.nio.ByteOrder.LITTLE_ENDIAN)
        header.put(byteArrayOf('N'.code.toByte(), 'L'.code.toByte(), 'U'.code.toByte(), 'T'.code.toByte()))
        header.putInt(2)
        header.putInt(3)
        header.putInt(2)
        header.putInt(4)
        header.putFloat(0f).putFloat(0f).putFloat(0f)
        header.putFloat(1f).putFloat(1f).putFloat(1f)
        for (b in 0..1) for (g in 0..1) for (r in 0..1) header.putFloat(r.toFloat()).putFloat(g.toFloat()).putFloat(b.toFloat())
        val nlutBase64 = java.util.Base64.getEncoder().encodeToString(header.array())
        val projectJson = """
        {
          "name": "LutTest",
          "width": 1080,
          "height": 1920,
          "fpsNumerator": 30,
          "fpsDenominator": 1,
          "durationUs": 1000000,
          "background": [0.0, 0.0, 0.0, 1.0],
          "layers": [
            {
              "id": "adj1",
              "name": "ColorGrade",
              "startUs": 0,
              "endUs": 1000000,
              "visible": true,
              "locked": false,
              "blendMode": 0,
              "content": {"kind": "adjustment"},
              "transform": {},
              "effects": [
                {
                  "manifestId": "nova.effect.mblooks.lut",
                  "enabled": true,
                  "values": {
                    "menu": {"kind": "INT", "staticValue": [0.0], "keys": []},
                    "strength": {"kind": "FLOAT", "staticValue": [85.0], "keys": []}
                  },
                  "luts": {
                    "lut": {"nome": "BlueUnity", "tamanho": 2, "dados": "$nlutBase64"}
                  }
                }
              ]
            }
          ]
        }
        """.trimIndent()
        val archive = zip(listOf("nova-project" to ByteArray(0), "projeto.json" to projectJson.toByteArray()))
        val store = ProjectStore(tmp.newFolder())
        val supported = setOf("absent.backdrop", "nova.effect.mblooks.lut")
        val importer = Importer(store, exists = { true }, canRun = { it in supported }, hasFont = { true })
        val report = importer.import { ByteArrayInputStream(archive) }.single()
        val scene = store.load(report.id)!!.node
        val adj = scene.children.first { it["label"] == "ColorGrade" }
        val lutFx = adj.children.first { it.name == "effect" && it["id"] == "nova.effect.mblooks.lut" }
        val lutFileProp = lutFx.children.firstOrNull { it["name"] == "lutFile" }
        assertNotNull(lutFileProp)
        val extracted = java.io.File(lutFileProp!!["value"]!!)
        assertTrue(extracted.isFile)
        assertTrue(extracted.name.endsWith(".nlut"))
        assertEquals(header.capacity().toLong(), extracted.length())
        assertEquals("85.000000", lutFx.children.first { it["name"] == "strength" }["value"])
        assertEquals(null, report.sections.firstOrNull { it.first == txt(R.string.library_report_unknown) })
        assertEquals(null, report.sections.firstOrNull { it.first == txt(R.string.library_report_cannot_run) })
    }

    @Test fun importsRansomNoteTextEffectBeforeDownstreamEffects() {
        val projectJson = """
        {
          "name": "New project 7",
          "width": 1080,
          "height": 1350,
          "fpsNumerator": 60,
          "fpsDenominator": 1,
          "durationUs": 2000000,
          "background": [0.0, 0.0, 0.0, 1.0],
          "layers": [
            {
              "id": "r1",
              "name": "WIZARD AMZ",
              "startUs": 0,
              "endUs": 2000000,
              "visible": true,
              "locked": false,
              "blendMode": 0,
              "content": {
                "kind": "text",
                "text": "WIZARD AMZ",
                "fontSize": {"kind": "FLOAT", "staticValue": [96.0], "keys": []},
                "fontFamily": "arquivo:/data/user/0/com.novavision.editor.apk/files/fontes/Helvetica-Bold.ttf",
                "alignment": "CENTER",
                "color": {"kind": "COLOR", "staticValue": [1.0, 1.0, 1.0, 1.0], "keys": []},
                "letterSpacing": {"kind": "FLOAT", "staticValue": [0.25], "keys": []},
                "lineHeight": {"kind": "FLOAT", "staticValue": [1.15], "keys": []},
                "notaDeResgate": {
                  "semente": null,
                  "sementeAnimada": {"kind": "FLOAT", "staticValue": [3.0], "keys": []},
                  "rotacaoMaxGraus": 12.0,
                  "escalaVariacao": 0.15,
                  "deslocamentoMaxPx": 6.0,
                  "mostrarRetalho": true,
                  "animado": true,
                  "intervaloUs": 200000
                }
              },
              "transform": {
                "position": {"kind": "VEC2", "staticValue": [0.0, 0.0], "keys": []},
                "scale": {"kind": "VEC2", "staticValue": [1.0, 1.0], "keys": []},
                "rotation": {"kind": "ANGLE", "staticValue": [0.0], "keys": []},
                "opacity": {"kind": "FLOAT", "staticValue": [1.0], "keys": []}
              },
              "effects": [
                {"manifestId": "absent.turbulentdisplace", "enabled": true, "values": {}},
                {"manifestId": "absent.deepglow", "enabled": true, "values": {}}
              ]
            }
          ]
        }
        """.trimIndent()
        val archive = zip(listOf("nova-project" to ByteArray(0), "projeto.json" to projectJson.toByteArray()))
        val store = ProjectStore(tmp.newFolder())
        val supported = setOf("absent.ransomnote", "absent.turbulentdisplace", "absent.deepglow", "absent.textspacing")
        val importer = Importer(store, exists = { true }, canRun = { it in supported }, hasFont = { true })
        val report = importer.import { ByteArrayInputStream(archive) }.single()
        val scene = store.load(report.id)!!.node
        val textNode = scene.children.first { it.name == "text" }
        val effects = textNode.children.filter { it.name == "effect" }
        assertEquals(listOf("absent.ransomnote", "absent.textspacing", "absent.turbulentdisplace", "absent.deepglow"), effects.map { it["id"] })
        val ransom = effects.first()
        fun prop(name: String): String? = ransom.children.firstOrNull { it["name"] == name }?.get("value")
        assertEquals("3.000000", prop("seed"))
        assertEquals("0.250000", prop("letterSpacing"))
        assertEquals("12.000000", prop("maxRotation"))
        assertEquals("0.150000", prop("scaleVariation"))
        assertEquals("6.000000", prop("maxOffset"))
        assertEquals("true", prop("paperScraps"))
        assertEquals("true", prop("stopMotion"))
        assertEquals("0.200000", prop("interval"))
    }

    @Test fun textAnimatorsAndTextAnimationImportFromNova() {
        val projectJson = """
        {
          "name": "Text Animator Nova Test",
          "width": 1080,
          "height": 1920,
          "fps": 30,
          "durationUs": 2000000,
          "backgroundColor": [0, 0, 0, 1],
          "layers": [
            {
              "uuid": "txt-1",
              "name": "Title",
              "kind": "text",
              "startUs": 0,
              "endUs": 2000000,
              "transform": {
                "position": {"kind": "VEC2", "staticValue": [540.0, 960.0], "keys": []},
                "scale": {"kind": "VEC2", "staticValue": [1.0, 1.0], "keys": []},
                "rotation": {"kind": "ANGLE", "staticValue": [0.0], "keys": []},
                "opacity": {"kind": "FLOAT", "staticValue": [1.0], "keys": []}
              },
              "content": {
                "text": "HELLO NOVA",
                "fontFamily": "Inter",
                "fontSize": {"kind": "FLOAT", "staticValue": [162.0], "keys": []},
                "color": {"kind": "COLOR", "staticValue": [1.0, 1.0, 1.0, 1.0], "keys": []},
                "animadoresDeTexto": [
                  {
                    "nome": "Spike",
                    "ligado": true,
                    "seletores": [
                      {
                        "tipo": "faixa",
                        "base": "LETRAS",
                        "unidade": "PORCENTAGEM",
                        "modo": "SOMAR",
                        "forma": "RAMPA_SOBE",
                        "aleatorio": true,
                        "inicio": {"kind": "FLOAT", "staticValue": [0.0], "keys": []},
                        "fim": {"kind": "FLOAT", "staticValue": [40.0], "keys": []},
                        "deslocamento": {"kind": "FLOAT", "staticValue": [0.0], "keys": [
                          {"timeUs": 0, "value": [-40.0], "easing": {"kind": "bezier", "x1": 0.0, "y1": 0.0, "x2": 0.58, "y2": 1.0}},
                          {"timeUs": 1500000, "value": [100.0]}
                        ]},
                        "facilidadeAlta": {"kind": "FLOAT", "staticValue": [50.0], "keys": []},
                        "semente": {"kind": "FLOAT", "staticValue": [3.0], "keys": []}
                      }
                    ],
                    "escala": {"kind": "VEC2", "staticValue": [30.0, 700.0], "keys": []},
                    "rotacaoX": {"kind": "FLOAT", "staticValue": [35.0], "keys": []},
                    "rotacaoY": {"kind": "FLOAT", "staticValue": [105.0], "keys": []},
                    "desfoque": {"kind": "VEC2", "staticValue": [2.0, 38.0], "keys": []},
                    "opacidade": {"kind": "FLOAT", "staticValue": [0.0], "keys": []},
                    "corDoPreenchimento": {"kind": "COLOR", "staticValue": [0.847, 0.722, 0.416, 1.0], "keys": []}
                  }
                ]
              }
            }
          ]
        }
        """.trimIndent()
        val archive = zip(listOf("nova-project" to ByteArray(0), "projeto.json" to projectJson.toByteArray()))
        val store = ProjectStore(tmp.newFolder())
        val importer = Importer(store, exists = { true }, canRun = { true }, hasFont = { true })
        val report = importer.import { ByteArrayInputStream(archive) }.single()
        val scene = store.load(report.id)!!.node
        val textNode = scene.children.first { it.name == "text" }
        assertTrue(textNode.children.none { it.name == "effect" && it["id"] == "absent.textanimator" })
        val cfg = textNode.children.single { it.name == "textAnimConfig" }
        assertEquals("true", cfg["perCharacter3D"])
        val anim = cfg.children.single { it.name == "textAnimator" }
        assertEquals("Spike", anim["name"])
        val sel = anim.children.single { it.name == "selector" }
        assertEquals("range", sel["type"])
        assertEquals("1", sel["shape"])
        assertEquals("true", sel["randomizeOrder"])
        val props = anim.children.single { it.name == "properties" }
        fun prop(name: String): String? = props.children.firstOrNull { it.name == name }?.get("value")
        assertEquals("0.300000,7.000000,1.000000", prop("scale"))
        assertEquals("35.000000", prop("xRotation"))
        assertEquals("105.000000", prop("yRotation"))
        assertEquals("2.000000,38.000000", prop("blur"))
        assertEquals("0.000000", prop("opacity"))
        assertNotNull(prop("fillColor"))
        assertNull(props.children.firstOrNull { it.name == "position" })
        val offsetKfs = sel.children.first { it.name == "offset" }.children.filter { it.name == "kf" }
        assertEquals(2, offsetKfs.size)
        assertEquals("-0.400000", offsetKfs[0]["v"])
        assertEquals("1.000000", offsetKfs[1]["v"])
        assertEquals("cubicBezier 0.000000 0.000000 0.580000 1.000000", offsetKfs[1]["e"])
    }

    @Test fun importsElement3dKeyframesSteepBezierAndEms4Material() {
        val ems = ByteArrayOutputStream()
        ems.write("EMS".toByteArray(Charsets.US_ASCII))
        ems.write(4)
        fun writeTagFloat(tag: Int, v: Float) {
            val b = ByteBuffer.allocate(8).order(ByteOrder.LITTLE_ENDIAN)
            b.putShort(tag.toShort()).putShort(4.toShort()).putFloat(v)
            ems.write(b.array())
        }
        fun writeTagInt(tag: Int, v: Int) {
            val b = ByteBuffer.allocate(8).order(ByteOrder.LITTLE_ENDIAN)
            b.putShort(tag.toShort()).putShort(4.toShort()).putInt(v)
            ems.write(b.array())
        }
        fun writeTagRgba(tag: Int, r: Int, g: Int, bCh: Int, a: Int) {
            val b = ByteBuffer.allocate(8).order(ByteOrder.LITTLE_ENDIAN)
            b.putShort(tag.toShort()).putShort(4.toShort())
                .put(r.toByte()).put(g.toByte()).put(bCh.toByte()).put(a.toByte())
            ems.write(b.array())
        }
        fun writeTagStr(tag: Int, s: String) {
            val bytes = s.toByteArray(Charsets.US_ASCII)
            val b = ByteBuffer.allocate(4).order(ByteOrder.LITTLE_ENDIAN)
            b.putShort(tag.toShort()).putShort(bytes.size.toShort())
            ems.write(b.array())
            ems.write(bytes)
        }
        writeTagFloat(500, 0f)
        writeTagFloat(650, 1f)
        writeTagRgba(652, 139, 13, 30, 255)
        writeTagRgba(653, 255, 220, 220, 255)
        writeTagFloat(654, 0.14f)
        writeTagFloat(655, 1.2f)
        writeTagFloat(656, 1.0f)
        writeTagFloat(100, 0f)
        writeTagStr(101, "Extrusion Model")
        writeTagInt(160, 0)
        writeTagFloat(161, 2.2f)
        writeTagInt(200, 0)

        val sceneB64 = Base64.getEncoder().encodeToString(ems.toByteArray())
        val paramsB64 = Base64.getEncoder().encodeToString("306 0 777\n1254 0 10\n1257 0 135\n1277 0 2.2\n".toByteArray())
        val projectJson = """
        {
          "name": "E3D",
          "width": 1080,
          "height": 1920,
          "fpsNumerator": 60,
          "fpsDenominator": 1,
          "durationUs": 2000000,
          "layers": [
            {
              "id": "t1",
              "name": "Title",
              "startUs": 0,
              "endUs": 2000000,
              "visible": true,
              "locked": false,
              "blendMode": 0,
              "content": {
                "kind": "text",
                "text": "AETHER",
                "fontSize": {"kind": "FLOAT", "staticValue": [96.0], "keys": []},
                "color": {"kind": "COLOR", "staticValue": [1.0, 1.0, 1.0, 1.0], "keys": []}
              },
              "transform": {},
              "effects": [
                {
                  "manifestId": "nova.effect.aeelement",
                  "enabled": true,
                  "values": {
                    "diffuseColor": {"kind": "COLOR", "staticValue": [1.0, 1.0, 1.0, 1.0], "keys": []},
                    "moDisplace": {
                      "kind": "FLOAT",
                      "staticValue": [0.0],
                      "keys": [
                        {"timeUs": 2000000, "value": [0.0]},
                        {"timeUs": 0, "value": [2.5], "easing": {"kind": "bezier", "x1": 1.0, "y1": 1.1e-8, "x2": 0.9999, "y2": 1.0}}
                      ]
                    },
                    "moRotRandom": {
                      "kind": "FLOAT",
                      "staticValue": [0.0],
                      "keys": [
                        {"timeUs": 0, "value": [90.0], "easing": {"kind": "bezier", "x1": 0.3333333, "y1": 0.0, "x2": 0.0, "y2": 1.0000055}},
                        {"timeUs": 2000000, "value": [0.0]}
                      ]
                    },
                    "extrude": {
                      "kind": "FLOAT",
                      "staticValue": [1.0],
                      "keys": [
                        {"timeUs": 0, "value": [1.0]},
                        {"timeUs": 2000000, "value": [4.0]}
                      ]
                    }
                  },
                  "cenas": {
                    "scene": "$sceneB64",
                    "parametros": "$paramsB64"
                  }
                }
              ]
            }
          ]
        }
        """.trimIndent()
        val archive = zip(listOf("nova-project" to ByteArray(0), "projeto.json" to projectJson.toByteArray()))
        val store = ProjectStore(tmp.newFolder())
        val importer = Importer(store, exists = { true }, canRun = { true }, hasFont = { true })
        val report = importer.import { ByteArrayInputStream(archive) }.single()
        val scene = store.load(report.id)!!.node
        val textNode = scene.children.first { it.name == "text" }
        val fx = textNode.children.single { it.name == "effect" && it["id"] == "nova.effect.aeelement" }

        fun prop(name: String) = fx.children.firstOrNull { it.name == "property" && it["name"] == name }
        assertEquals("string", prop("sceneData")?.get("type"))
        assertEquals(sceneB64, prop("sceneData")?.get("value"))
        assertEquals("true", prop("moEnable")?.get("value"))
        assertEquals("#ff8b0d1e", prop("diffuseColor")?.get("value"))
        assertEquals("#ffffdcdc", prop("specularColor")?.get("value"))
        assertEquals("1.000000", prop("metallic")?.get("value"))
        assertEquals("0.140000", prop("roughness")?.get("value"))
        assertEquals("1.200000", prop("reflectivity")?.get("value"))
        assertEquals("777.000000", prop("moSeed")?.get("value"))
        assertEquals("10", prop("lighting")?.get("value"))
        assertEquals("135.000000", prop("lightBrightness")?.get("value"))

        val dispKfs = prop("moDisplace")!!.children.filter { it.name == "kf" }
        assertEquals(2, dispKfs.size)
        assertEquals("0.000000", dispKfs[0]["t"])
        assertEquals("2.500000", dispKfs[0]["v"])
        assertEquals("1.000000", dispKfs[1]["t"])
        assertEquals("0.000000", dispKfs[1]["v"])
        assertEquals("cubicBezier 1.000000 0.000000 0.999900 1.000000", dispKfs[1]["e"])

        val rotKfs = prop("moRotRandom")!!.children.filter { it.name == "kf" }
        assertEquals(2, rotKfs.size)
        assertEquals("0.000000", rotKfs[1]["v"])
        assertEquals("cubicBezier 0.333333 0.000000 0.000000 1.000006", rotKfs[1]["e"])

        val extKfs = prop("extrude")!!.children.filter { it.name == "kf" }
        assertEquals(2, extKfs.size)
        assertEquals("4.000000", extKfs[1]["v"])

        val goldEms = ByteArrayOutputStream()
        goldEms.write("EMS4".toByteArray(Charsets.US_ASCII))
        fun wFloat(tag: Int, v: Float) {
            val b = ByteBuffer.allocate(8).order(ByteOrder.LITTLE_ENDIAN)
            b.putShort(tag.toShort()).putShort(4.toShort()).putFloat(v)
            goldEms.write(b.array())
        }
        fun wInt(tag: Int, v: Int) {
            val b = ByteBuffer.allocate(8).order(ByteOrder.LITTLE_ENDIAN)
            b.putShort(tag.toShort()).putShort(4.toShort()).putInt(v)
            goldEms.write(b.array())
        }
        fun wRgba(tag: Int, r: Int, g: Int, bCh: Int, a: Int) {
            val b = ByteBuffer.allocate(8).order(ByteOrder.LITTLE_ENDIAN)
            b.putShort(tag.toShort()).putShort(4.toShort())
                .put(r.toByte()).put(g.toByte()).put(bCh.toByte()).put(a.toByte())
            goldEms.write(b.array())
        }
        fun wStr(tag: Int, s: String) {
            val bytes = s.toByteArray(Charsets.US_ASCII)
            val b = ByteBuffer.allocate(4).order(ByteOrder.LITTLE_ENDIAN)
            b.putShort(tag.toShort()).putShort(bytes.size.toShort())
            goldEms.write(b.array())
            goldEms.write(bytes)
        }
        wFloat(500, 0f)
        wFloat(650, 1f)
        wRgba(652, 0, 0, 0, 255)
        wRgba(653, 212, 175, 55, 255)
        wFloat(654, 0.2f)
        wFloat(655, 1.0f)
        wFloat(656, 1.0f)
        wFloat(100, 0f)
        wStr(101, "Extrusion Model")
        wInt(200, 0)
        val goldSceneB64 = Base64.getEncoder().encodeToString(goldEms.toByteArray())
        val goldProjectJson = """
        {
          "name": "E3DGold",
          "width": 1080,
          "height": 1920,
          "fpsNumerator": 60,
          "fpsDenominator": 1,
          "durationUs": 1000000,
          "layers": [
            {
              "id": "t1",
              "name": "Title",
              "startUs": 0,
              "endUs": 1000000,
              "visible": true,
              "locked": false,
              "blendMode": 0,
              "content": {
                "kind": "text",
                "text": "GOLD",
                "fontSize": {"kind": "FLOAT", "staticValue": [96.0], "keys": []},
                "color": {"kind": "COLOR", "staticValue": [1.0, 1.0, 1.0, 1.0], "keys": []}
              },
              "transform": {},
              "effects": [
                {
                  "manifestId": "nova.effect.aeelement",
                  "enabled": true,
                  "values": {},
                  "cenas": {
                    "scene": "$goldSceneB64"
                  }
                }
              ]
            }
          ]
        }
        """.trimIndent()
        val goldArchive = zip(listOf("nova-project" to ByteArray(0), "projeto.json" to goldProjectJson.toByteArray()))
        val goldReport = importer.import { ByteArrayInputStream(goldArchive) }.single()
        val goldScene = store.load(goldReport.id)!!.node
        val goldFx = goldScene.children.first { it.name == "text" }.children.single { it.name == "effect" && it["id"] == "nova.effect.aeelement" }
        fun gProp(name: String) = goldFx.children.firstOrNull { it.name == "property" && it["name"] == name }
        assertEquals("string", gProp("sceneData")?.get("type"))
        assertEquals(goldSceneB64, gProp("sceneData")?.get("value"))
        assertEquals("#ff000000", gProp("diffuseColor")?.get("value"))
        assertEquals("#ffd4af37", gProp("specularColor")?.get("value"))
    }
}
