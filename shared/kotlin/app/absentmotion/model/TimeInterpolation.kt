package app.absentmotion.model

import androidx.annotation.StringRes
import app.absentmotion.R
import app.absentmotion.export.FrameInterpolation
import app.absentmotion.export.Smoothing

/**
 * Nova's Time Interpolation for a clip, stored as the `timeInterp` attribute of the layer node.
 * Absent means [Off], so projects written before this existed load unchanged.
 */
enum class TimeInterpolation(@StringRes val label: Int, @StringRes val shortLabel: Int, @StringRes val help: Int, val xml: String) {
    Off(R.string.time_interp_off, R.string.time_interp_off, R.string.time_interp_off_help, "off"),
    FrameMix(R.string.time_interp_frame_mix, R.string.time_interp_mix_short, R.string.time_interp_frame_mix_help, "frame_mix"),
    PixelMotion(R.string.time_interp_pixel_motion, R.string.time_interp_motion_short, R.string.time_interp_pixel_motion_help, "pixel_motion"),
    OpticalFlow(R.string.time_interp_optical_flow, R.string.time_interp_flow_short, R.string.time_interp_optical_flow_help, "optical_flow");

    val active: Boolean get() = this != Off

    /** The export pipeline of Aether that draws this mode; `null` when the frames are shown as they are. */
    val method: FrameInterpolation? get() = when (this) {
        Off -> null
        FrameMix -> FrameInterpolation.Blend
        PixelMotion, OpticalFlow -> FrameInterpolation.Flow
    }

    companion object {
        private val Names = HashMap<String, TimeInterpolation>().apply {
            for (mode in TimeInterpolation.entries) {
                put(mode.xml, mode)
                put(mode.name.lowercase(java.util.Locale.ROOT), mode)
            }
            put("none", Off)
            put("nearest", Off)
            put("blend", FrameMix)
            put("mix", FrameMix)
            put("frame", FrameMix)
            put("frameblend", FrameMix)
            put("framemix", FrameMix)
            put("pixelmotion", PixelMotion)
            put("motion", PixelMotion)
            put("flow", OpticalFlow)
            put("optical", OpticalFlow)
            put("opticalflow", OpticalFlow)
            put("prepared", OpticalFlow)
            put("0", Off)
            put("1", FrameMix)
            put("2", PixelMotion)
            put("3", OpticalFlow)
        }

        fun of(value: String?): TimeInterpolation =
            value?.trim()?.lowercase(java.util.Locale.ROOT)?.replace('-', '_')?.let { Names[it] } ?: Off
    }
}

val Layer.timeInterpolation: TimeInterpolation get() = TimeInterpolation.of(node["timeInterp"])

fun Layer.withTimeInterpolation(mode: TimeInterpolation): Layer =
    copy(node = node.with("timeInterp", mode.xml.takeUnless { it == TimeInterpolation.Off.xml }))

/**
 * What the frame reader should do for a clip: the clip's own mode, or, when it is [TimeInterpolation.Off],
 * the smoothing the export screen asked for.
 */
fun Layer.smoothingAt(fallback: Smoothing): Smoothing = timeInterpolation.method
    ?.let { Smoothing(it, fallback.level, fallback.blur, fallback.blurScale) } ?: fallback
