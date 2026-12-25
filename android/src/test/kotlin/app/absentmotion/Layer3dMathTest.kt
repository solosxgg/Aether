package app.absentmotion

import androidx.compose.ui.geometry.Offset
import app.absentmotion.editor.Gizmo3dAxis
import app.absentmotion.editor.Gizmo3dMode
import app.absentmotion.editor.Vec3d
import app.absentmotion.editor.applyGizmoMove
import app.absentmotion.editor.applyGizmoRotate
import app.absentmotion.editor.buildGizmoMoveLayout
import app.absentmotion.editor.buildGizmoRotateLayout
import app.absentmotion.editor.formatGizmoHud
import app.absentmotion.editor.hitTestMoveGizmo
import app.absentmotion.editor.hitTestRotateGizmo
import app.absentmotion.editor.livePivotCanvas
import app.absentmotion.editor.projectPoint3d
import app.absentmotion.editor.rotateRingDeltaDeg
import app.absentmotion.editor.usesAsyncPlacement
import app.absentmotion.editor.view3d
import app.absentmotion.model.Easing
import app.absentmotion.model.PropRef
import app.absentmotion.model.Scene
import app.absentmotion.model.XmlNode
import app.absentmotion.model.copyLayers
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import kotlin.math.abs

class Layer3dMathTest {
    private fun baseScene(threeD: Boolean = true, x: Float = 540f, y: Float = 960f, z: Float = 0f): Scene {
        val attrs = linkedMapOf("id" to "1", "startTime" to "0", "endTime" to "2000", "s" to ".rect")
        if (threeD) attrs["threeD"] = "true"
        val node = XmlNode(
            "shape",
            attrs,
            listOf(
                XmlNode(
                    "transform",
                    children = listOf(XmlNode("location", mapOf("value" to "$x,$y,$z"))),
                ),
            ),
        )
        return sceneOf(node, width = 1080, height = 1920)
    }

    @Test
    fun is3dDefaultsFalseOmittedInXmlAndRoundTripsWithKeyframes() {
        val flat = baseScene(threeD = false).layer(1)!!
        assertFalse(flat.is3d)
        assertNull(flat.node["threeD"])

        val enabled = flat.with3d(true)
            .at(0, 30)
            .withPosZ(-120f)
            .withKeyframeToggled(PropRef.Location, "540,960,0")
            .withRotX(15f)
            .withRotY(-25f)
            .withKeyframeToggled(PropRef.Tilt, "0,0")
            .at(1000, 30)
            .withPosZ(80f)
            .withRotX(-30f)
            .withRotY(45f)
            .withEasing(PropRef.Tilt, Easing("cubicBezier", listOf(0.42f, 0f, 0.58f, 1f)))

        val saved = Scene.parse(baseScene(threeD = false).update(1) { enabled }.toXml())
        val loaded = saved.layer(1)!!
        assertTrue(loaded.is3d)
        assertEquals("true", loaded.node["threeD"])
        assertEquals(-120f, loaded.at(0, 30).posZ, 1e-3f)
        assertEquals(80f, loaded.at(1000, 30).posZ, 1e-3f)
        assertEquals(15f, loaded.at(0, 30).rotX, 1e-3f)
        assertEquals(-25f, loaded.at(0, 30).rotY, 1e-3f)
        assertEquals(-30f, loaded.at(1000, 30).rotX, 1e-3f)
        assertEquals(45f, loaded.at(1000, 30).rotY, 1e-3f)
        assertEquals("cubicBezier", loaded.at(1000, 30).easing(PropRef.Tilt)?.type)

        val duplicated = copyLayers(listOf(loaded), newId = saved.freeLayerIds()).single()
        assertTrue(duplicated.is3d)
        assertEquals(-120f, duplicated.at(0, 30).posZ, 1e-3f)
        assertEquals(45f, duplicated.at(1000, 30).rotY, 1e-3f)

        val turnedOff = loaded.with3d(false)
        assertFalse(turnedOff.is3d)
        assertNull(turnedOff.node["threeD"])
    }

    @Test
    fun zeroZAndZeroTiltMatch2dPixelLayoutAndPerspectiveIsMonotonic() {
        val scene = baseScene(threeD = true, x = 270f, y = 480f, z = 0f)
        val view = scene.view3d(0, cameraMode = false)

        val atZero = projectPoint3d(view, Vec3d(270f, 480f, 0f))
        assertTrue(atZero.visible)
        assertEquals(270f, atZero.scene.x, 1e-4f)
        assertEquals(480f, atZero.scene.y, 1e-4f)

        val offsetZero = projectPoint3d(view, Vec3d(740f, 960f, 0f))
        val closer = projectPoint3d(view, Vec3d(740f, 960f, -300f))
        val farther = projectPoint3d(view, Vec3d(740f, 960f, 300f))
        assertTrue(closer.visible && farther.visible)
        assertTrue((closer.scene.x - 540f) > (offsetZero.scene.x - 540f))
        assertTrue((farther.scene.x - 540f) < (offsetZero.scene.x - 540f))

        val behindCamera = projectPoint3d(view, Vec3d(540f, 960f, view.eye.z - 10f))
        assertFalse(behindCamera.visible)
    }

    @Test
    fun moveGizmoHitTestsAndMovesOnlyGrabbedAxis() {
        val scene = baseScene(threeD = true, x = 700f, y = 960f, z = 0f)
        val layer = scene.layer(1)!!.at(0, 30)
        val view = scene.view3d(0, cameraMode = false)
        val layout = scene.buildGizmoMoveLayout(layer, 0, view, scale = 0.5f, offset = Offset.Zero, arrowScreenLenPx = 64f, minArrowScreenPx = 18f)
        assertNotNull(layout)
        val moveLayout = layout!!

        assertEquals(Gizmo3dAxis.XY, hitTestMoveGizmo(moveLayout, moveLayout.pivotCanvas, arrowHitRadiusPx = 26f, pivotHitRadiusPx = 18f))

        val xArrow = moveLayout.arrows.first { it.axis == Gizmo3dAxis.X }
        assertEquals(Gizmo3dAxis.X, hitTestMoveGizmo(moveLayout, xArrow.tipCanvas, arrowHitRadiusPx = 26f, pivotHitRadiusPx = 18f))
        val movedX = scene.applyGizmoMove(layer, 0, Gizmo3dAxis.X, Offset(50f, 35f), moveLayout, scale = 0.5f)
        assertEquals(700f + 100f, movedX.location[0], 1e-2f)
        assertEquals(960f, movedX.location[1], 1e-4f)
        assertEquals(0f, movedX.location[2], 1e-4f)

        val zArrow = moveLayout.arrows.first { it.axis == Gizmo3dAxis.Z }
        assertEquals(Gizmo3dAxis.Z, hitTestMoveGizmo(moveLayout, zArrow.tipCanvas, arrowHitRadiusPx = 26f, pivotHitRadiusPx = 18f))
        val movedZ = scene.applyGizmoMove(layer, 0, Gizmo3dAxis.Z, zArrow.unitDir * 20f, moveLayout, scale = 0.5f)
        assertEquals(700f, movedZ.location[0], 1e-4f)
        assertEquals(960f, movedZ.location[1], 1e-4f)
        assertTrue(movedZ.posZ < 0f)
        assertTrue(formatGizmoHud(Gizmo3dAxis.Z, Gizmo3dMode.Move, movedZ).startsWith("Pos Z:"))
    }

    @Test
    fun rotateGizmoHitTestsRingsAndRotatesOnlyGrabbedAxis() {
        val scene = baseScene(threeD = true, x = 540f, y = 960f, z = 0f)
        val layer = scene.layer(1)!!.at(0, 30)
        val view = scene.view3d(0, cameraMode = false)
        val layout = scene.buildGizmoRotateLayout(layer, 0, view, scale = 0.5f, offset = Offset.Zero, ringScreenRadiusPx = 60f)
        assertNotNull(layout)
        val rotLayout = layout!!

        val zRing = rotLayout.rings.first { it.axis == Gizmo3dAxis.Z }
        val zHitPoint = zRing.points[3]
        val hit = scene.hitTestRotateGizmo(rotLayout, layer, 0, view, scale = 0.5f, offset = Offset.Zero, point = zHitPoint, ringHitRadiusPx = 22f)
        assertNotNull(hit)
        assertEquals(Gizmo3dAxis.Z, hit!!.axis)

        val deg = rotateRingDeltaDeg(hit, hit.tangentDir * 30f)
        assertTrue(abs(deg) > 10f)
        val rotated = applyGizmoRotate(layer, hit.axis, deg)
        assertEquals(deg, rotated.rotZ, 1e-3f)
        assertEquals(0f, rotated.rotX, 1e-4f)
        assertEquals(0f, rotated.rotY, 1e-4f)
        assertTrue(formatGizmoHud(Gizmo3dAxis.Z, Gizmo3dMode.Rotate, rotated).startsWith("Rot Z:"))
    }

    @Test
    fun toggling3dOffPreservesSpatialTracksAndRoundTripsExplicitFalse() {
        val tilted = baseScene(threeD = true).layer(1)!!
            .withRotX(22f)
            .withRotY(-18f)
            .withPosZ(-90f)
        assertTrue(tilted.is3d)

        val flattened = tilted.with3d(false)
        assertFalse(flattened.is3d)
        assertEquals("false", flattened.node["threeD"])
        assertEquals(22f, flattened.rotX, 1e-3f)
        assertEquals(-18f, flattened.rotY, 1e-3f)
        assertEquals(-90f, flattened.posZ, 1e-3f)

        val reloaded = Scene.parse(baseScene(threeD = true).update(1) { flattened }.toXml()).layer(1)!!
        assertFalse(reloaded.is3d)
        assertEquals("false", reloaded.node["threeD"])
        assertEquals(22f, reloaded.rotX, 1e-3f)
        assertEquals(-18f, reloaded.rotY, 1e-3f)
        assertEquals(-90f, reloaded.posZ, 1e-3f)

        val restored = reloaded.with3d(true)
        assertTrue(restored.is3d)
        assertEquals("true", restored.node["threeD"])
        assertEquals(22f, restored.rotX, 1e-3f)

        val legacyNode = XmlNode(
            "shape",
            mapOf("id" to "2", "startTime" to "0", "endTime" to "2000", "s" to ".rect"),
            listOf(XmlNode("transform", children = listOf(XmlNode("tilt", mapOf("value" to "15,0"))))),
        )
        val legacyLayer = sceneOf(legacyNode, width = 1080, height = 1920).layer(2)!!
        assertTrue(legacyLayer.is3d)
    }

    @Test
    fun livePivotCanvasTracks2dTransformAndParentedHierarchyWithoutLag() {
        val parent = XmlNode(
            "shape",
            mapOf("id" to "1", "startTime" to "0", "endTime" to "2000", "s" to ".rect"),
            listOf(
                XmlNode(
                    "transform",
                    children = listOf(
                        XmlNode("location", mapOf("value" to "540,675,0")),
                        XmlNode("pivot", mapOf("value" to "40,-20")),
                        XmlNode("scale", mapOf("value" to "2,0.5")),
                        XmlNode("rotation", mapOf("value" to "90")),
                    ),
                ),
            ),
        )
        val child = XmlNode(
            "image",
            mapOf("id" to "2", "parent" to "1", "startTime" to "0", "endTime" to "2000", "s" to ".rect"),
            listOf(
                XmlNode(
                    "transform",
                    children = listOf(
                        XmlNode("location", mapOf("value" to "100,0,0")),
                    ),
                ),
            ),
        )
        val scene = sceneOf(parent, child, width = 1080, height = 1350)
        val parentPivot = scene.livePivotCanvas(scene.layer(1)!!, 0, cameraMode = false)
        assertNotNull(parentPivot)
        assertEquals(540f, parentPivot!!.x, 1e-3f)
        assertEquals(675f, parentPivot.y, 1e-3f)

        val childPivot = scene.livePivotCanvas(scene.layer(2)!!, 0, cameraMode = false)
        assertNotNull(childPivot)
        assertEquals(540f, childPivot!!.x, 1e-2f)
        assertEquals(875f, childPivot.y, 1e-2f)
        assertFalse(scene.usesAsyncPlacement(scene.layer(1)!!))

        val animated = scene.update(1) {
            it.copy(
                node = it.node.copy(
                    children = it.node.children + XmlNode(
                        "effect",
                        mapOf("id" to "absent.oscillate"),
                    ),
                ),
            )
        }
        assertTrue(animated.usesAsyncPlacement(animated.layer(1)!!))
        assertTrue(animated.usesAsyncPlacement(animated.layer(2)!!))
    }
}
