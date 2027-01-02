package app.absentmotion.ui.home

import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Icon
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.produceState
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import app.absentmotion.R
import app.absentmotion.engine.EngineThread
import app.absentmotion.library.AppSettings
import app.absentmotion.library.PresetStore
import app.absentmotion.library.SavedPreset
import app.absentmotion.model.Scene
import app.absentmotion.platform.LocalContext
import app.absentmotion.platform.Toast
import app.absentmotion.ui.editor.ChromeIcons
import app.absentmotion.ui.editor.SearchField
import app.absentmotion.ui.editor.debounced
import app.absentmotion.ui.theme.Am
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

@Composable
internal fun PresetsTabHost(
    version: Int,
    onTemplate: (String) -> Unit,
    onTemplateProject: (Scene) -> Unit,
    modifier: Modifier = Modifier,
    engine: (() -> EngineThread)? = null,
    workspaceNamespace: String = app.absentmotion.library.AccountWorkspace.currentNamespace,
    settings: AppSettings? = null,
) {
    val context = LocalContext.current
    val scope = rememberCoroutineScope()
    val presetStore = remember(workspaceNamespace) { PresetStore(context, workspaceNamespace) }
    var rev by remember { mutableIntStateOf(0) }
    val storeRev by PresetStore.revision.collectAsState()
    val loaded by produceState<List<SavedPreset>?>(
        null,
        version,
        rev,
        storeRev,
        workspaceNamespace,
        app.absentmotion.ui.export.PresetSharing.revision,
    ) {
        value = withContext(Dispatchers.IO) {
            presetStore.list(runCatching { app.absentmotion.compat.EffectMigration.read(context) }.getOrNull())
        }
    }
    val presets = loaded.orEmpty()
    var showTemplates by rememberSaveable { mutableStateOf(false) }
    var fallbackAutoSort by rememberSaveable { mutableStateOf(true) }
    val autoSortEnabled = settings?.presetAutoSort ?: fallbackAutoSort
    var templateQuery by rememberSaveable { mutableStateOf("") }
    val debouncedTemplateQuery = debounced(templateQuery)

    if (showTemplates) {
        Column(modifier.fillMaxSize()) {
            Spacer(Modifier.height(8.dp))
            Row(
                Modifier
                    .fillMaxWidth()
                    .padding(horizontal = 16.dp),
                verticalAlignment = Alignment.CenterVertically,
            ) {
                Row(
                    Modifier
                        .height(38.dp)
                        .clip(RoundedCornerShape(19.dp))
                        .background(Am.Card)
                        .border(1.dp, Am.HomeLine, RoundedCornerShape(19.dp))
                        .clickable(role = Role.Button) { showTemplates = false }
                        .padding(horizontal = 12.dp),
                    verticalAlignment = Alignment.CenterVertically,
                ) {
                    Icon(ChromeIcons.Back, null, Modifier.size(16.dp), tint = Am.Navy)
                    Spacer(Modifier.width(6.dp))
                    Text(stringResource(R.string.preset_back_to_library), color = Am.Navy, fontSize = 12.sp, fontWeight = FontWeight.SemiBold)
                }
                Spacer(Modifier.width(8.dp))
                SearchField(
                    templateQuery,
                    { templateQuery = it },
                    Modifier.weight(1f).height(40.dp),
                    hint = stringResource(R.string.home_search_templates_hint),
                    background = Am.Card,
                    content = Am.Navy,
                    faint = Am.HomeDim,
                    autoFocus = false,
                )
            }
            TemplatesTab(
                version = version,
                onTemplate = onTemplate,
                onProject = onTemplateProject,
                modifier = Modifier.weight(1f).fillMaxWidth(),
                query = debouncedTemplateQuery,
                engine = engine,
                initialSub = 0,
                workspaceNamespace = workspaceNamespace,
            )
        }
        return
    }

    SavedPresetsScreen(
        presets = presets,
        loaded = loaded != null,
        store = presetStore,
        autoSortEnabled = autoSortEnabled,
        onAutoSortChange = { next ->
            if (settings != null) settings.presetAutoSort = next else fallbackAutoSort = next
        },
        engine = engine,
        editorMode = false,
        onRenamePreset = { preset, title ->
            scope.launch {
                val ok = withContext(Dispatchers.IO) { runCatching { presetStore.rename(preset.id, title) }.isSuccess }
                if (!ok) Toast.makeText(context, context.getString(R.string.preset_rename_failed), Toast.LENGTH_SHORT).show()
                rev++
            }
        },
        onDeletePreset = { preset ->
            scope.launch {
                withContext(Dispatchers.IO) { presetStore.delete(preset.id) }
                rev++
                Toast.makeText(context, context.getString(R.string.preset_deleted), Toast.LENGTH_SHORT).show()
            }
        },
        onPresetsMutated = { rev++ },
        headerExtraAction = {
            Box(
                Modifier
                    .height(34.dp)
                    .clip(RoundedCornerShape(17.dp))
                    .background(Am.Panel)
                    .border(1.dp, Am.Line, RoundedCornerShape(17.dp))
                    .clickable(role = Role.Button) { showTemplates = true }
                    .padding(horizontal = 10.dp),
                contentAlignment = Alignment.Center,
            ) {
                Text(
                    stringResource(R.string.preset_templates_switch),
                    color = Am.OnDarkDim,
                    fontSize = 11.sp,
                    fontWeight = FontWeight.Medium,
                    maxLines = 1,
                )
            }
        },
        modifier = modifier.fillMaxSize(),
    )
}
