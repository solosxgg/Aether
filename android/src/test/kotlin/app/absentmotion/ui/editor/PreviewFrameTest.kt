package app.absentmotion.ui.editor

import androidx.compose.ui.geometry.Offset
import org.junit.Assert.assertEquals
import org.junit.Test

class PreviewFrameTest {
    @Test fun theOverlayAndThePreviewShareTheSameOriginWithAReservedColumn() {
        val (scale, dx, dy) = previewFrame(1280f, 352f, 384f, 1080f, 1920f, 1f, Offset.Zero)
        assertEquals(352f / 1920f, scale, 1e-4f)
        assertEquals(0f, dy, 0.01f)
        assertEquals(minOf(640f, 896f - 1080f * scale / 2f) - 540f * scale, dx, 0.01f)
    }

    @Test fun withoutAReserveTheSceneIsCentred() {
        val (scale, dx, _) = previewFrame(1000f, 500f, 0f, 1000f, 1000f, 1f, Offset.Zero)
        assertEquals(0.5f, scale, 1e-4f)
        assertEquals(250f, dx, 0.01f)
    }

    @Test fun aScaleOfZeroCanGrowAgain() {
        assertEquals(0.02f, grownScale(0f, 2f), 1e-5f)
        assertEquals(0f, grownScale(0f, 0.5f), 0f)
        assertEquals(3f, grownScale(1.5f, 2f), 1e-5f)
    }

    @Test fun canvasViewportUnifiesRectAndRoundTripsScreenCoordinates() {
        val (scale, dx, dy) = previewFrame(1280f, 352f, 384f, 1080f, 1920f, 1f, Offset.Zero)
        val viewport = CanvasViewport(scale, Offset(dx, dy), 1080f, 1920f)
        assertEquals(dx, viewport.rect.left, 1e-4f)
        assertEquals(dy, viewport.rect.top, 1e-4f)
        assertEquals(1080f * scale, viewport.rect.width, 1e-3f)
        assertEquals(1920f * scale, viewport.rect.height, 1e-3f)

        val canvasCenter = Offset(540f, 960f)
        val screenCenter = viewport.canvasToScreen(canvasCenter)
        assertEquals(viewport.canvasToScreen(540f, 960f), screenCenter)
        assertEquals(dx + 540f * scale, screenCenter.x, 1e-4f)
        assertEquals(dy + 960f * scale, screenCenter.y, 1e-4f)
        val roundTrip = viewport.screenToCanvas(screenCenter)
        assertEquals(canvasCenter.x, roundTrip.x, 1e-3f)
        assertEquals(canvasCenter.y, roundTrip.y, 1e-3f)
    }
}
