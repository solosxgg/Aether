package app.absentmotion.editor

import androidx.compose.ui.geometry.Offset
import app.absentmotion.model.Layer
import app.absentmotion.model.Scene
import app.absentmotion.model.cameraFov
import app.absentmotion.model.effects
import kotlin.math.PI
import kotlin.math.abs
import kotlin.math.cos
import kotlin.math.max
import kotlin.math.sin
import kotlin.math.tan

internal data class Vec3d(val x: Float, val y: Float, val z: Float) {
    operator fun plus(other: Vec3d) = Vec3d(x + other.x, y + other.y, z + other.z)
    operator fun minus(other: Vec3d) = Vec3d(x - other.x, y - other.y, z - other.z)
    operator fun times(s: Float) = Vec3d(x * s, y * s, z * s)
}

internal data class Projected3d(val scene: Offset, val depth: Float, val visible: Boolean)

internal class View3d(
    val eye: Vec3d,
    val middle: Offset,
    val rotation: Float,
    val focal: Float,
    val orthographic: Boolean,
    val tiltTransposed: DoubleArray,
)

internal enum class Gizmo3dMode { Move, Rotate }

internal enum class Gizmo3dAxis { X, Y, Z, XY }

internal data class GizmoMoveArrow(
    val axis: Gizmo3dAxis,
    val tipCanvas: Offset,
    val unitDir: Offset,
    val pxPerLocalUnit: Float,
    val axisSign: Float,
    val foreshortened: Boolean,
)

internal data class GizmoMoveLayout(
    val pivotCanvas: Offset,
    val arrows: List<GizmoMoveArrow>,
)

internal data class GizmoRing(
    val axis: Gizmo3dAxis,
    val points: List<Offset>,
    val depths: List<Float>,
    val visible: List<Boolean>,
    val labelAt: Offset?,
)

internal data class GizmoRotateLayout(
    val pivotCanvas: Offset,
    val pivotDepth: Float,
    val ringRadiusPx: Float,
    val rings: List<GizmoRing>,
)

internal data class GizmoRotateHit(
    val axis: Gizmo3dAxis,
    val tangentDir: Offset,
    val ringRadiusPx: Float,
)

private val IDENTITY_3X3 = doubleArrayOf(
    1.0, 0.0, 0.0,
    0.0, 1.0, 0.0,
    0.0, 0.0, 1.0,
)

private const val DEFAULT_FOV = 60f
private const val NEAR_PLANE = 1f
private const val RING_SEGMENTS = 48

internal fun focalLength3d(width: Float, height: Float, fovDeg: Float = DEFAULT_FOV): Float {
    val halfRad = fovDeg.coerceIn(0.1f, 179.9f) * 0.5 * PI / 180.0
    return (max(width, height) / (2.0 * tan(halfRad))).toFloat()
}

internal fun Scene.view3d(timeMs: Int, cameraMode: Boolean): View3d {
    val w = width.toFloat()
    val h = height.toFloat()
    val cam = if (cameraMode) viewedCamera(timeMs) else null
    if (cam == null) {
        val f = focalLength3d(w, h, DEFAULT_FOV)
        val center = Offset(w * 0.5f, h * 0.5f)
        return View3d(Vec3d(center.x, center.y, -f), center, 0f, f, false, IDENTITY_3X3)
    }
    val camPose = pose(cam, timeMs)
    val camAt = cam.at(timeMs, fps)
    val f = focalLength3d(w, h, camAt.cameraFov)
    val ortho = cam.node["type"] == "orthographic"
    val tilt = if (depthOrder) stripZRotation(camPose.place.rot, camPose.turn).transposed3x3() else IDENTITY_3X3
    return View3d(
        eye = Vec3d(camPose.place.x, camPose.place.y, camPose.place.z),
        middle = Offset(w * 0.5f, h * 0.5f),
        rotation = camPose.place.rot,
        focal = f,
        orthographic = ortho,
        tiltTransposed = tilt,
    )
}

private fun stripZRotation(rotDeg: Float, m: DoubleArray): DoubleArray {
    val r = Math.toRadians(-rotDeg.toDouble())
    val c = cos(r)
    val s = sin(r)
    val rz = doubleArrayOf(c, -s, 0.0, s, c, 0.0, 0.0, 0.0, 1.0)
    return mul3x3(rz, m)
}

private fun mul3x3(a: DoubleArray, b: DoubleArray): DoubleArray = DoubleArray(9) { i ->
    val row = i / 3
    val col = i % 3
    a[row * 3] * b[col] + a[row * 3 + 1] * b[3 + col] + a[row * 3 + 2] * b[6 + col]
}

private fun DoubleArray.transposed3x3(): DoubleArray = DoubleArray(9) { i -> this[(i % 3) * 3 + i / 3] }

private fun DoubleArray.transformVec(v: Vec3d): Vec3d = Vec3d(
    (this[0] * v.x + this[1] * v.y + this[2] * v.z).toFloat(),
    (this[3] * v.x + this[4] * v.y + this[5] * v.z).toFloat(),
    (this[6] * v.x + this[7] * v.y + this[8] * v.z).toFloat(),
)

private fun rotateZ2d(x: Float, y: Float, deg: Float): Offset {
    if (deg == 0f) return Offset(x, y)
    val r = Math.toRadians(deg.toDouble())
    val c = cos(r).toFloat()
    val s = sin(r).toFloat()
    return Offset(x * c - y * s, x * s + y * c)
}

internal fun projectPoint3d(view: View3d, worldPt: Vec3d): Projected3d {
    val dx = worldPt.x - view.eye.x
    val dy = worldPt.y - view.eye.y
    val dz = worldPt.z - view.eye.z
    val rot = rotateZ2d(dx, dy, -view.rotation)
    val camPt = view.tiltTransposed.transformVec(Vec3d(rot.x, rot.y, dz))
    val depth = camPt.z
    val visible = depth.isFinite() && depth >= NEAR_PLANE
    val safeDepth = if (depth.isFinite()) max(depth, NEAR_PLANE) else NEAR_PLANE
    val denom = if (view.orthographic) max(-view.eye.z, NEAR_PLANE) else safeDepth
    val k = view.focal / denom
    return Projected3d(Offset(view.middle.x + camPt.x * k, view.middle.y + camPt.y * k), depth, visible)
}

internal fun projectToCanvas(view: View3d, worldPt: Vec3d, scale: Float, offset: Offset): Pair<Offset, Projected3d> {
    val proj = projectPoint3d(view, worldPt)
    return (proj.scene * scale + offset) to proj
}

internal fun Scene.buildGizmoMoveLayout(
    layer: Layer,
    timeMs: Int,
    view: View3d,
    scale: Float,
    offset: Offset,
    arrowScreenLenPx: Float,
    minArrowScreenPx: Float,
): GizmoMoveLayout? {
    val layerPose = pose(layer, timeMs)
    val pivotWorld = Vec3d(layerPose.place.x, layerPose.place.y, layerPose.place.z)
    val (pivotCanvas, pivotProj) = projectToCanvas(view, pivotWorld, scale, offset)
    if (!pivotProj.visible || !pivotCanvas.x.isFinite() || !pivotCanvas.y.isFinite()) return null

    val parentPose = parentOf(layer)?.let { pose(it, timeMs) }
    val parentTurn = parentPose?.turn ?: IDENTITY_3X3
    val parentSx = parentPose?.place?.sx ?: 1f
    val parentSy = parentPose?.place?.sy ?: 1f
    val depthDenom = if (view.orthographic) max(-view.eye.z, NEAR_PLANE) else max(pivotProj.depth, NEAR_PLANE)
    val approxPxPerUnit = ((view.focal / depthDenom) * scale).coerceAtLeast(1e-4f)
    val localLen = (arrowScreenLenPx / approxPxPerUnit).coerceIn(1f, 50_000f)

    val specs = listOf(
        Triple(Gizmo3dAxis.X, Vec3d(parentSx, 0f, 0f), 1f),
        Triple(Gizmo3dAxis.Y, Vec3d(0f, parentSy, 0f), 1f),
        Triple(Gizmo3dAxis.Z, Vec3d(0f, 0f, -1f), -1f),
    )
    val arrows = specs.map { (axis, localDir, axisSign) ->
        val worldDir = parentTurn.transformVec(localDir)
        val (tipRaw, tipProj) = projectToCanvas(view, pivotWorld + worldDir * localLen, scale, offset)
        val delta = tipRaw - pivotCanvas
        val dist = delta.getDistance()
        if (tipProj.visible && dist.isFinite() && dist >= minArrowScreenPx) {
            val unitDir = delta / dist
            val clampedLen = dist.coerceIn(minArrowScreenPx, arrowScreenLenPx * 1.25f)
            val pxPerLocalUnit = (dist / localLen).coerceAtLeast(1e-5f)
            GizmoMoveArrow(axis, pivotCanvas + unitDir * clampedLen, unitDir, pxPerLocalUnit, axisSign, false)
        } else {
            val fallbackDir = when (axis) {
                Gizmo3dAxis.X -> Offset(1f, 0f)
                Gizmo3dAxis.Y -> Offset(0f, 1f)
                else -> Offset(-0.62f, 0.62f).let { it / it.getDistance() }
            }
            val unitScale = when (axis) {
                Gizmo3dAxis.X -> abs(parentSx).coerceAtLeast(1e-4f)
                Gizmo3dAxis.Y -> abs(parentSy).coerceAtLeast(1e-4f)
                else -> 1f
            }
            GizmoMoveArrow(axis, pivotCanvas + fallbackDir * (arrowScreenLenPx * 0.88f), fallbackDir, approxPxPerUnit * unitScale, axisSign, true)
        }
    }
    return GizmoMoveLayout(pivotCanvas, arrows)
}

internal fun hitTestMoveGizmo(
    layout: GizmoMoveLayout,
    point: Offset,
    arrowHitRadiusPx: Float,
    pivotHitRadiusPx: Float,
): Gizmo3dAxis? {
    if ((point - layout.pivotCanvas).getDistance() <= pivotHitRadiusPx) return Gizmo3dAxis.XY
    var bestAxis: Gizmo3dAxis? = null
    var bestDist = arrowHitRadiusPx
    for (arrow in layout.arrows) {
        val tipDist = (point - arrow.tipCanvas).getDistance()
        val segDist = pointToSegmentDistance(point, layout.pivotCanvas, arrow.tipCanvas)
        val d = minOf(tipDist * 0.8f, segDist)
        if (d <= bestDist) {
            bestDist = d
            bestAxis = arrow.axis
        }
    }
    return bestAxis
}

internal fun moveAxisDeltaUnits(arrow: GizmoMoveArrow, dragDeltaPx: Offset): Float {
    val alongPx = dragDeltaPx.x * arrow.unitDir.x + dragDeltaPx.y * arrow.unitDir.y
    return (alongPx / arrow.pxPerLocalUnit) * arrow.axisSign
}

internal fun Scene.applyGizmoMove(
    startLayer: Layer,
    timeMs: Int,
    axis: Gizmo3dAxis,
    totalDragPx: Offset,
    layout: GizmoMoveLayout,
    scale: Float,
): Layer {
    val startLoc = startLayer.location
    if (axis == Gizmo3dAxis.XY) {
        val worldDelta = totalDragPx / scale.coerceAtLeast(1e-4f)
        val stepToOwn = screenStepToOwn(startLayer, timeMs)
        val (dx, dy) = stepToOwn(worldDelta.x, worldDelta.y)
        return startLayer.withTransform("location", startLoc[0] + dx, startLoc[1] + dy, startLoc[2])
    }
    val arrow = layout.arrows.firstOrNull { it.axis == axis } ?: return startLayer
    val units = moveAxisDeltaUnits(arrow, totalDragPx)
    return when (axis) {
        Gizmo3dAxis.X -> startLayer.withTransform("location", startLoc[0] + units, startLoc[1], startLoc[2])
        Gizmo3dAxis.Y -> startLayer.withTransform("location", startLoc[0], startLoc[1] + units, startLoc[2])
        Gizmo3dAxis.Z -> startLayer.withTransform("location", startLoc[0], startLoc[1], startLoc[2] + units)
        Gizmo3dAxis.XY -> startLayer
    }
}

internal fun Scene.buildGizmoRotateLayout(
    layer: Layer,
    timeMs: Int,
    view: View3d,
    scale: Float,
    offset: Offset,
    ringScreenRadiusPx: Float,
): GizmoRotateLayout? {
    val layerPose = pose(layer, timeMs)
    val pivotWorld = Vec3d(layerPose.place.x, layerPose.place.y, layerPose.place.z)
    val (pivotCanvas, pivotProj) = projectToCanvas(view, pivotWorld, scale, offset)
    if (!pivotProj.visible || !pivotCanvas.x.isFinite() || !pivotCanvas.y.isFinite()) return null

    val depthDenom = if (view.orthographic) max(-view.eye.z, NEAR_PLANE) else max(pivotProj.depth, NEAR_PLANE)
    val approxPxPerUnit = ((view.focal / depthDenom) * scale).coerceAtLeast(1e-4f)
    val radiusWorld = (ringScreenRadiusPx / approxPxPerUnit).coerceIn(1f, 50_000f)
    val turn = layerPose.turn

    val rings = listOf(Gizmo3dAxis.X, Gizmo3dAxis.Y, Gizmo3dAxis.Z).map { axis ->
        val pts = ArrayList<Offset>(RING_SEGMENTS)
        val depths = ArrayList<Float>(RING_SEGMENTS)
        val vis = ArrayList<Boolean>(RING_SEGMENTS)
        var frontIdx = -1
        var bestDepth = Float.POSITIVE_INFINITY
        for (i in 0 until RING_SEGMENTS) {
            val angle = 2.0 * PI * i / RING_SEGMENTS
            val c = cos(angle).toFloat() * radiusWorld
            val s = sin(angle).toFloat() * radiusWorld
            val localPt = when (axis) {
                Gizmo3dAxis.X -> Vec3d(0f, c, s)
                Gizmo3dAxis.Y -> Vec3d(c, 0f, s)
                else -> Vec3d(c, s, 0f)
            }
            val worldPt = pivotWorld + turn.transformVec(localPt)
            val (canvasPt, proj) = projectToCanvas(view, worldPt, scale, offset)
            pts += canvasPt
            depths += proj.depth
            vis += proj.visible
            if (proj.visible && proj.depth < bestDepth) {
                bestDepth = proj.depth
                frontIdx = i
            }
        }
        val labelAt = frontIdx.takeIf { it >= 0 }?.let { pts[it] }
        GizmoRing(axis, pts, depths, vis, labelAt)
    }
    return GizmoRotateLayout(pivotCanvas, pivotProj.depth, ringScreenRadiusPx, rings)
}

internal fun Scene.hitTestRotateGizmo(
    layout: GizmoRotateLayout,
    layer: Layer,
    timeMs: Int,
    view: View3d,
    scale: Float,
    offset: Offset,
    point: Offset,
    ringHitRadiusPx: Float,
): GizmoRotateHit? {
    var bestAxis: Gizmo3dAxis? = null
    var bestSeg = -1
    var bestScore = ringHitRadiusPx

    for (ring in layout.rings) {
        val n = ring.points.size
        for (i in 0 until n) {
            val j = (i + 1) % n
            if (!ring.visible[i] || !ring.visible[j]) continue
            val d = pointToSegmentDistance(point, ring.points[i], ring.points[j])
            val frontBias = if ((ring.depths[i] + ring.depths[j]) * 0.5f <= layout.pivotDepth + 1e-2f) 0.85f else 1.15f
            val score = d * frontBias
            if (d <= ringHitRadiusPx && score < bestScore) {
                bestScore = score
                bestAxis = ring.axis
                bestSeg = i
            }
        }
    }
    val hitAxis = bestAxis ?: return null
    val tangent = computeRingTangent(layer, timeMs, view, scale, offset, layout.ringRadiusPx, hitAxis, bestSeg)
    return GizmoRotateHit(hitAxis, tangent, layout.ringRadiusPx)
}

private fun Scene.computeRingTangent(
    layer: Layer,
    timeMs: Int,
    view: View3d,
    scale: Float,
    offset: Offset,
    ringScreenRadiusPx: Float,
    axis: Gizmo3dAxis,
    segIdx: Int,
): Offset {
    val basePose = pose(layer, timeMs)
    val pivotWorld = Vec3d(basePose.place.x, basePose.place.y, basePose.place.z)
    val pivotProj = projectPoint3d(view, pivotWorld)
    val depthDenom = if (view.orthographic) max(-view.eye.z, NEAR_PLANE) else max(pivotProj.depth, NEAR_PLANE)
    val approxPxPerUnit = ((view.focal / depthDenom) * scale).coerceAtLeast(1e-4f)
    val radiusWorld = (ringScreenRadiusPx / approxPxPerUnit).coerceIn(1f, 50_000f)
    val angle = 2.0 * PI * (segIdx + 0.5) / RING_SEGMENTS
    val c = cos(angle).toFloat() * radiusWorld
    val s = sin(angle).toFloat() * radiusWorld
    val localPt = when (axis) {
        Gizmo3dAxis.X -> Vec3d(0f, c, s)
        Gizmo3dAxis.Y -> Vec3d(c, 0f, s)
        else -> Vec3d(c, s, 0f)
    }
    val p0 = projectToCanvas(view, pivotWorld + basePose.turn.transformVec(localPt), scale, offset).first
    val steppedLayer = applyGizmoRotate(layer, axis, 1f)
    val steppedPose = pose(steppedLayer, timeMs)
    val p1 = projectToCanvas(view, pivotWorld + steppedPose.turn.transformVec(localPt), scale, offset).first
    val diff = p1 - p0
    val len = diff.getDistance()
    return if (len.isFinite() && len > 1e-3f) diff / len else Offset(1f, 0f)
}

internal fun rotateRingDeltaDeg(hit: GizmoRotateHit, totalDragPx: Offset): Float {
    val along = totalDragPx.x * hit.tangentDir.x + totalDragPx.y * hit.tangentDir.y
    val pxPerDeg = (hit.ringRadiusPx * PI.toFloat() / 180f).coerceAtLeast(0.1f)
    return along / pxPerDeg
}

internal fun applyGizmoRotate(startLayer: Layer, axis: Gizmo3dAxis, deltaDeg: Float): Layer = when (axis) {
    Gizmo3dAxis.X -> startLayer.withRotX(startLayer.rotX + deltaDeg)
    Gizmo3dAxis.Y -> startLayer.withRotY(startLayer.rotY + deltaDeg)
    Gizmo3dAxis.Z -> startLayer.withRotation(startLayer.rotation + deltaDeg)
    Gizmo3dAxis.XY -> startLayer
}

internal fun pointToSegmentDistance(p: Offset, a: Offset, b: Offset): Float {
    val ab = b - a
    val lenSq = ab.x * ab.x + ab.y * ab.y
    if (lenSq <= 1e-6f) return (p - a).getDistance()
    val t = (((p.x - a.x) * ab.x + (p.y - a.y) * ab.y) / lenSq).coerceIn(0f, 1f)
    val closest = Offset(a.x + ab.x * t, a.y + ab.y * t)
    return (p - closest).getDistance()
}

internal fun formatGizmoHud(axis: Gizmo3dAxis, mode: Gizmo3dMode, layer: Layer): String = when (mode) {
    Gizmo3dMode.Move -> when (axis) {
        Gizmo3dAxis.X -> "Pos X: ${formatHudValue(layer.location[0])}"
        Gizmo3dAxis.Y -> "Pos Y: ${formatHudValue(layer.location[1])}"
        Gizmo3dAxis.Z -> "Pos Z: ${formatHudValue(layer.location[2])}"
        Gizmo3dAxis.XY -> "Pos: ${formatHudValue(layer.location[0])}, ${formatHudValue(layer.location[1])}"
    }
    Gizmo3dMode.Rotate -> when (axis) {
        Gizmo3dAxis.X -> "Rot X: ${formatHudValue(layer.rotX)}\u00B0"
        Gizmo3dAxis.Y -> "Rot Y: ${formatHudValue(layer.rotY)}\u00B0"
        Gizmo3dAxis.Z -> "Rot Z: ${formatHudValue(layer.rotZ)}\u00B0"
        Gizmo3dAxis.XY -> ""
    }
}

private fun formatHudValue(v: Float): String {
    val rounded = kotlin.math.round(v * 10f) / 10f
    return if (abs(rounded) < 0.05f) "0.0" else (if (rounded > 0f) "+" else "") + String.format(java.util.Locale.US, "%.1f", rounded)
}

private val ASYNC_PLACEMENT_EFFECTS = setOf(
    "absent.movealongpath",
    "absent.autoshake",
    "absent.randomdisplace",
    "absent.randomjitter",
    "absent.oscillate",
    "absent.facetrack",
    "absent.objecttrack",
)

internal fun Scene.usesAsyncPlacement(layer: Layer): Boolean = chain(layer).any { ancestor ->
    ancestor.effects.any { it["hidden"] != "true" && it["id"] in ASYNC_PLACEMENT_EFFECTS } ||
        ancestor.node.child("transform")?.children?.any { prop -> prop.children.any { it.name == "valueLink" } } == true
}

internal fun Scene.livePivotCanvas(layer: Layer, timeMs: Int, cameraMode: Boolean): Offset? {
    val p = pose(layer, timeMs)
    val z = if (layer.is3d || layer.kind == "model") p.place.z else 0f
    val needsProjection = layer.is3d || layer.kind == "model" || (cameraMode && viewedCamera(timeMs) != null) ||
        layers.any { (it.is3d || it.kind == "model") && it.activeAt(timeMs) }
    if (!needsProjection) return Offset(p.place.x, p.place.y).takeIf { it.x.isFinite() && it.y.isFinite() }
    val proj = projectPoint3d(view3d(timeMs, cameraMode), Vec3d(p.place.x, p.place.y, z))
    return proj.scene.takeIf { proj.visible && it.x.isFinite() && it.y.isFinite() }
}
