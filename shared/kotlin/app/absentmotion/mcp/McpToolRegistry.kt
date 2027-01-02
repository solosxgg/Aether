package app.absentmotion.mcp

import org.json.JSONArray
import org.json.JSONObject

class McpToolRegistry(
    private val executor: McpSceneExecutor,
    private val onToolExecuted: (toolName: String, summary: String, success: Boolean) -> Unit = { _, _, _ -> },
    private val onClientActivity: (clientName: String?) -> Unit = {},
) : McpProtocolDelegate {

    internal val sceneExecutor: McpSceneExecutor get() = executor

    private val tools: List<McpToolSpec> = buildToolSpecs()
    private val resources: List<McpResourceSpec> = listOf(
        McpResourceSpec(
            uri = "aether://project/active",
            name = "Active Aether Project",
            description = "Live JSON hierarchy, layers, effects, keyframes, and markers for the active project.",
        ),
        McpResourceSpec(
            uri = "aether://presets/catalog",
            name = "Saved Presets Catalog",
            description = "User's saved Aether presets categorized into Shake, Zoom, Transition, CC, Text, and Custom.",
        ),
        McpResourceSpec(
            uri = "aether://effects/catalog",
            name = "Available Effects Catalog",
            description = "Full catalog of built-in Aether effects, parameters, defaults, and categories.",
        ),
    )

    override fun listTools(): List<McpToolSpec> = tools

    override fun callTool(name: String, arguments: JSONObject, clientName: String?): McpToolResult {
        onClientActivity(clientName)
        val result = executor.executeTool(name, arguments)
        val summary = buildActionSummary(name, arguments, result)
        onToolExecuted(name, summary, !result.isError)
        return result
    }

    override fun listResources(): List<McpResourceSpec> = resources

    override fun readResource(uri: String): McpResourceContent? {
        val text = when (uri) {
            "aether://project/active" -> executor.readProjectSummaryJson().toString(2)
            "aether://presets/catalog" -> executor.readPresetsCatalogJson().toString(2)
            "aether://effects/catalog" -> executor.readEffectsCatalogJson().toString(2)
            else -> return null
        }
        return McpResourceContent(uri = uri, mimeType = "application/json", text = text)
    }

    override fun onClientInitialized(clientName: String?) {
        onClientActivity(clientName)
    }

    private fun buildActionSummary(tool: String, args: JSONObject, result: McpToolResult): String {
        if (result.isError) {
            val err = result.structuredData?.optString("error")?.takeIf { it.isNotBlank() } ?: "Error"
            return "$tool failed: $err"
        }
        return when (tool) {
            "batch_edit" -> "Batch Edit (${args.optJSONArray("operations")?.length() ?: 0} ops)"
            "add_layer" -> "Added ${args.optString("type", "layer")} layer"
            "update_layer_transform" -> "Updated layer ${args.optLong("layerId")}"
            "set_parent" -> "Parented layer ${args.optLong("layerId")}"
            "set_vector_path" -> "Updated vector path on ${args.optLong("layerId")}"
            "add_keyframes" -> "Keyframed ${args.optString("property")} on ${args.optLong("layerId")}"
            "set_easing" -> "Set easing on ${args.optString("property")}"
            "add_effect" -> "Added effect ${args.optString("effectId")}"
            "set_selective_text_fill" -> "Colored ${args.optJSONArray("slots")?.length() ?: 0} text slot(s)"
            "apply_saved_preset" -> "Applied preset '${args.optString("presetIdOrName")}'"
            "import_lyrics_sync" -> "Imported ${args.optString("format", "lrc").uppercase()} lyrics"
            "detect_audio_beats" -> "Detected audio beats"
            "render_frame" -> "Inspected frame @ ${args.optInt("timeMs", 0)}ms"
            else -> tool
        }
    }

    private fun buildToolSpecs(): List<McpToolSpec> = listOf(
        tool("get_project_state", "Return active project metadata, full layer hierarchy, parent IDs, effects, keyframe counts, and timeline markers.", obj()),
        tool("get_layer_details", "Return full properties, transform curves, effects/parameters, text content, and selective fill slots for a layer.", obj("layerId" to integer("Layer ID")) { req("layerId") }),
        tool("create_project", "Create a new Aether project and activate it.", obj("title" to str("Project title"), "width" to integer("Canvas width"), "height" to integer("Canvas height"), "fps" to integer("Frames per second"), "bgColor" to str("Background hex (#AARRGGBB)"), "durationMs" to integer("Initial duration in ms"))),
        tool("list_projects", "List all projects in the active Aether workspace.", obj()),
        tool("open_project", "Open a project by ID in Aether.", obj("projectId" to str("Project ID")) { req("projectId") }),
        tool("save_project", "Save the active project to disk.", obj()),
        tool("undo", "Undo the last edit or AI batch.", obj()),
        tool("redo", "Redo the last undone edit.", obj()),
        tool(
            "batch_edit",
            "Execute a sequence of editing operations inside one single atomic Undo/Redo transaction.",
            obj(
                "operations" to arr(
                    obj(
                        "tool" to str("MCP tool name to execute"),
                        "arguments" to obj(),
                    ) { req("tool") },
                ),
            ) { req("operations") },
        ),
        tool(
            "add_layer",
            "Add a layer (text, shape, null, camera_3d, adjustment, vector_path, element_3d, or media) with timing, transform, and optional parentId.",
            obj(
                "type" to str("Layer type: text|shape|null|camera_3d|adjustment|vector_path|element_3d|media"),
                "label" to str("Layer label"),
                "startMs" to integer("Start time in ms"),
                "endMs" to integer("End time in ms"),
                "durationMs" to integer("Duration in ms if endMs omitted"),
                "parentId" to integer("Optional parent layer ID"),
                "position" to arr(num("coordinate")),
                "scale" to arr(num("scale component")),
                "rotation" to num("Rotation in degrees"),
                "opacity" to num("Opacity 0..1"),
                "text" to str("Text content for text layers"),
                "font" to str("Font spec or family name"),
                "size" to num("Text size"),
                "colorHex" to str("Fill color hex (#RRGGBB or #AARRGGBB)"),
                "shape" to str("Shape id e.g. .rect, .circle"),
                "mediaPath" to str("Local file path or URI for media/element_3d"),
                "closed" to bool("Closed vector path"),
                "is3d" to bool("Enable 3D transform"),
            ) { req("type") },
        ),
        tool(
            "update_layer_transform",
            "Update transform, timing, opacity, blend mode, text, or color on a layer.",
            obj(
                "layerId" to integer("Layer ID"),
                "position" to arr(num("x/y/z")),
                "rotation" to num("Z rotation degrees"),
                "tilt" to arr(num("rx/ry")),
                "scale" to arr(num("sx/sy")),
                "opacity" to num("Opacity 0..1"),
                "pivot" to arr(num("px/py/pz")),
                "blendMode" to str("Blend mode id"),
                "inMs" to integer("Start time in ms"),
                "outMs" to integer("End time in ms"),
                "is3d" to bool("Enable 3D"),
                "text" to str("Text content"),
                "fillColor" to str("Fill color hex"),
                "timeMs" to integer("Evaluation/keyframe time in ms"),
            ) { req("layerId") },
        ),
        tool(
            "set_parent",
            "Set or clear a layer's parentId (supports 3D Camera + Null rigs).",
            obj("layerId" to integer("Child layer ID"), "parentId" to integer("Parent layer ID or null to unparent")) { req("layerId") },
        ),
        tool(
            "set_vector_path",
            "Configure Bezier contours, stroke, fill, and optional trimStart/trimEnd on a vector path layer.",
            obj(
                "layerId" to integer("Layer ID"),
                "points" to arr(obj("x" to num("X"), "y" to num("Y"), "inX" to num("In handle X"), "inY" to num("In handle Y"), "outX" to num("Out handle X"), "outY" to num("Out handle Y"))),
                "closed" to bool("Closed contour"),
                "strokeColor" to str("Stroke color hex"),
                "strokeWidth" to num("Stroke width"),
                "fillColor" to str("Fill color hex or 'none'"),
                "trimStart" to num("Drawing progress start 0..1"),
                "trimEnd" to num("Drawing progress end 0..1"),
            ) { req("layerId", "points") },
        ),
        tool("duplicate_layer", "Duplicate an existing layer.", obj("layerId" to integer("Layer ID"), "label" to str("Optional new label")) { req("layerId") }),
        tool("delete_layer", "Delete a layer by ID.", obj("layerId" to integer("Layer ID")) { req("layerId") }),
        tool("reorder_layer", "Reorder a layer to a new stack index.", obj("layerId" to integer("Layer ID"), "index" to integer("Target index")) { req("layerId", "index") }),
        tool(
            "add_keyframes",
            "Add or update keyframes on a layer property (location, scale, rotation, opacity, fillColor, effect:<idx>:<param>, etc.).",
            obj(
                "layerId" to integer("Layer ID"),
                "property" to str("Property name"),
                "keyframes" to arr(obj("timeMs" to integer("Time in ms"), "value" to JSONObject().put("description", "Scalar, array, or color hex"), "easing" to JSONObject().put("description", "Optional [x1,y1,x2,y2] or preset name"))),
            ) { req("layerId", "property", "keyframes") },
        ),
        tool(
            "set_easing",
            "Set custom Cubic-Bezier [x1, y1, x2, y2] or named motion curve easing on a keyframe stretch.",
            obj(
                "layerId" to integer("Layer ID"),
                "property" to str("Property name"),
                "keyframeIndex" to integer("Keyframe index"),
                "cubicBezier" to arr(num("x1, y1, x2, y2")),
                "presetName" to str("Named curve: linear|ease_in_out_expo|overshoot_bounce|whip_in|whip_out|snappy_zoom"),
            ) { req("layerId", "property", "keyframeIndex") },
        ),
        tool("list_available_effects", "List available Aether effects by optional category and search query.", obj("category" to str("Category"), "query" to str("Search query"))),
        tool("add_effect", "Add an effect to a layer with optional parameter overrides.", obj("layerId" to integer("Layer ID"), "effectId" to str("Effect ID"), "params" to obj()) { req("layerId", "effectId") }),
        tool("update_effect_params", "Update parameters on an existing effect.", obj("layerId" to integer("Layer ID"), "effectIndex" to integer("Effect index"), "params" to obj()) { req("layerId", "effectIndex", "params") }),
        tool("remove_effect", "Remove an effect from a layer by index.", obj("layerId" to integer("Layer ID"), "effectIndex" to integer("Effect index")) { req("layerId", "effectIndex") }),
        tool(
            "set_selective_text_fill",
            "Manually color specific words or grapheme letter ranges on a text layer (Gurmukhi/Punjabi grapheme safe, optional keyframeTimeMs).",
            obj(
                "layerId" to integer("Text layer ID"),
                "slots" to arr(
                    obj(
                        "mode" to str("word or letter"),
                        "wordIndex" to integer("0-based word index"),
                        "startGrapheme" to integer("Start grapheme index"),
                        "endGrapheme" to integer("End grapheme index (exclusive)"),
                        "colorHex" to str("Color hex (#RRGGBB or #AARRGGBB)"),
                        "keyframeTimeMs" to integer("Optional keyframe time in ms"),
                        "enabled" to bool("Slot enabled"),
                    ) { req("mode", "colorHex") },
                ),
                "replaceExisting" to bool("Replace existing slots instead of appending"),
            ) { req("layerId", "slots") },
        ),
        tool("list_saved_presets", "List saved presets from PresetStore filtered by optional category or query.", obj("category" to str("Shake|Zoom|Transition|CC|Text|Custom|All"), "query" to str("Search query"))),
        tool("apply_saved_preset", "Apply a saved preset (by ID or name) from PresetStore to a layer.", obj("layerId" to integer("Target layer ID"), "presetIdOrName" to str("Preset ID or title")) { req("layerId", "presetIdOrName") }),
        tool("list_markers", "List all timeline markers.", obj()),
        tool("add_markers", "Add timeline markers.", obj("markers" to arr(obj("timeMs" to integer("Time in ms"), "label" to str("Label"), "colorHex" to str("Color hex"), "kind" to str("marker|beat|lyric")))) { req("markers") }),
        tool("clear_markers", "Clear all timeline markers.", obj()),
        tool(
            "import_lyrics_sync",
            "Parse LRC/SRT/JSON lyrics (UTF-8 / Punjabi / Gurmukhi safe) into timeline markers and optional text layers.",
            obj(
                "format" to str("lrc | srt | json"),
                "content" to str("Raw lyrics content"),
                "createMarkers" to bool("Create timeline markers"),
                "createTextLayers" to bool("Spawn timed text layers"),
                "fontName" to str("Optional font spec"),
                "textStyle" to obj("size" to num("Font size"), "colorHex" to str("Color hex"), "align" to str("left|center|right")),
            ) { req("format", "content") },
        ),
        tool(
            "detect_audio_beats",
            "Run pure-Kotlin spectral/energy-flux onset detection on a WAV file or audio layer ID.",
            obj(
                "wavPathOrAudioLayerId" to str("WAV file path or audio layer ID"),
                "sensitivity" to num("0..1 sensitivity"),
                "minIntervalMs" to integer("Minimum ms between beats"),
                "createMarkers" to bool("Add detected beats as timeline markers"),
            ) { req("wavPathOrAudioLayerId") },
        ),
        tool(
            "render_frame",
            "Render the active composition at timeMs to PNG and return an MCP image block for visual QA.",
            obj("timeMs" to integer("Render timestamp in ms"), "maxWidth" to integer("Max output width (default 720)")) { req("timeMs") },
        ),
    )

    private fun tool(name: String, description: String, schema: JSONObject) =
        McpToolSpec(name, description, schema)

    private class SchemaBuilder {
        val props = JSONObject()
        val required = JSONArray()
        fun req(vararg names: String) {
            names.forEach { required.put(it) }
        }
        fun build(): JSONObject = JSONObject()
            .put("type", "object")
            .put("properties", props)
            .apply { if (required.length() > 0) put("required", required) }
    }

    private fun obj(vararg fields: Pair<String, JSONObject>, init: SchemaBuilder.() -> Unit = {}): JSONObject {
        val b = SchemaBuilder()
        fields.forEach { (k, v) -> b.props.put(k, v) }
        b.init()
        return b.build()
    }

    private fun str(desc: String) = JSONObject().put("type", "string").put("description", desc)
    private fun integer(desc: String) = JSONObject().put("type", "integer").put("description", desc)
    private fun num(desc: String) = JSONObject().put("type", "number").put("description", desc)
    private fun bool(desc: String) = JSONObject().put("type", "boolean").put("description", desc)
    private fun arr(items: JSONObject) = JSONObject().put("type", "array").put("items", items)
}
