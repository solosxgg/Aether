package app.absentmotion.model

import androidx.annotation.StringRes
import app.absentmotion.Feature
import app.absentmotion.R
import app.absentmotion.Tier
import app.absentmotion.export.FrameInterpolation
import app.absentmotion.export.MotionBlur
import app.absentmotion.export.SmoothLevel
import app.absentmotion.export.Smoothing
import java.util.Locale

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

enum class FlowMotionBlur(
    @StringRes val label: Int,
    @StringRes val shortLabel: Int,
    val xml: String,
    val motionBlur: MotionBlur,
) {
    Off(R.string.time_interp_blur_off, R.string.time_interp_blur_off, "off", MotionBlur.Off),
    Low(R.string.time_interp_blur_low, R.string.time_interp_blur_low_short, "low", MotionBlur.Low),
    Medium(R.string.time_interp_blur_medium, R.string.time_interp_blur_medium_short, "medium", MotionBlur.Medium),
    High(R.string.time_interp_blur_high, R.string.time_interp_blur_high_short, "high", MotionBlur.High);

    companion object {
        private val Names = HashMap<String, FlowMotionBlur>().apply {
            for (level in FlowMotionBlur.entries) {
                put(level.xml, level)
                put(level.name.lowercase(Locale.ROOT), level)
            }
            put("none", Off)
            put("med", Medium)
            put("0", Off)
            put("1", Low)
            put("2", Medium)
            put("3", High)
        }

        fun of(value: String?): FlowMotionBlur =
            value?.trim()?.lowercase(Locale.ROOT)?.replace('-', '_')?.let { Names[it] } ?: Off
    }
}

val SmoothLevel.flowQualityXml: String
    get() = when (this) {
        SmoothLevel.Low -> "low"
        SmoothLevel.Medium -> "medium"
        SmoothLevel.High -> "high"
    }

fun flowQualityOf(value: String?): SmoothLevel =
    when (value?.trim()?.lowercase(Locale.ROOT)?.replace('-', '_')) {
        "low" -> SmoothLevel.Low
        "high" -> SmoothLevel.High
        else -> SmoothLevel.Medium
    }

val Layer.timeInterpolation: TimeInterpolation get() = TimeInterpolation.of(node["timeInterp"])

fun Layer.withTimeInterpolation(mode: TimeInterpolation): Layer =
    copy(node = node.with("timeInterp", mode.xml.takeUnless { it == TimeInterpolation.Off.xml }))

val Layer.flowQuality: SmoothLevel get() = flowQualityOf(node["flowQuality"])

fun Layer.withFlowQuality(quality: SmoothLevel): Layer =
    copy(node = node.with("flowQuality", quality.flowQualityXml.takeUnless { it == SmoothLevel.Medium.flowQualityXml }))

val Layer.flowMotionBlur: FlowMotionBlur get() = FlowMotionBlur.of(node["flowMotionBlur"])

fun Layer.withFlowMotionBlur(blur: FlowMotionBlur): Layer =
    copy(node = node.with("flowMotionBlur", blur.xml.takeUnless { it == FlowMotionBlur.Off.xml }))

fun Layer.withTimeInterpolationSettings(
    mode: TimeInterpolation,
    quality: SmoothLevel = flowQuality,
    blur: FlowMotionBlur = flowMotionBlur,
): Layer = copy(
    node = node
        .with("timeInterp", mode.xml.takeUnless { it == TimeInterpolation.Off.xml })
        .with("flowQuality", quality.flowQualityXml.takeUnless { it == SmoothLevel.Medium.flowQualityXml })
        .with("flowMotionBlur", blur.xml.takeUnless { it == FlowMotionBlur.Off.xml }),
)

fun Layer.withTimeInterpolationAndBlur(mode: TimeInterpolation, blur: FlowMotionBlur): Layer =
    withTimeInterpolationSettings(mode, flowQuality, blur)

fun Layer.opticalFlowParams(
    medium: FloatArray,
    allowHigh: Boolean = Tier.runs(Feature.FlowHigh) || (timeInterpolation == TimeInterpolation.OpticalFlow && flowQuality == SmoothLevel.High),
): FloatArray = smoothingAt(Smoothing()).flowParams(medium, allowHigh)

/**
 * What the frame reader should do for a clip: the clip's own mode, or, when it is [TimeInterpolation.Off],
 * the smoothing the export screen asked for.
 */
fun Layer.smoothingAt(fallback: Smoothing): Smoothing = timeInterpolation.method
    ?.let {
        val level = if (timeInterpolation == TimeInterpolation.OpticalFlow) flowQuality else fallback.level
        val blur = if (timeInterpolation == TimeInterpolation.OpticalFlow && flowMotionBlur != FlowMotionBlur.Off) {
            flowMotionBlur.motionBlur
        } else {
            fallback.blur
        }
        Smoothing(it, level, blur, fallback.blurScale)
    } ?: fallback
