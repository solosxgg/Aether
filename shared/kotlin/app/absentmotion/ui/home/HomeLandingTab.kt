package app.absentmotion.ui.home

import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.lazy.LazyRow
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Icon
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.produceState
import androidx.compose.runtime.remember
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.draw.shadow
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.ImageBitmap
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.res.pluralStringResource
import androidx.compose.ui.res.stringResource
import app.absentmotion.export.formatBytes
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import app.absentmotion.R
import app.absentmotion.ai.LocalAiCopilot
import app.absentmotion.engine.EngineThread
import app.absentmotion.library.PresetStore
import app.absentmotion.library.ProjectInfo
import app.absentmotion.library.SavedPreset
import app.absentmotion.platform.LocalContext
import app.absentmotion.ui.editor.AiCopilotIcons
import app.absentmotion.ui.editor.scrollShade
import app.absentmotion.ui.theme.Am
import app.absentmotion.ui.theme.pressScale
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext

private data class QuickAspectPill(
    val aspectKey: String,
    val ratioLabel: String,
    val nameRes: Int,
    val iconW: Int,
    val iconH: Int,
)

private val QuickAspects = listOf(
    QuickAspectPill("9:16", "9:16", R.string.home_ratio_vertical, 9, 16),
    QuickAspectPill("16:9", "16:9", R.string.home_ratio_landscape, 16, 9),
    QuickAspectPill("1:1", "1:1", R.string.home_ratio_square, 12, 12),
    QuickAspectPill("4:5", "4:5", R.string.home_ratio_social, 11, 14),
)

@Composable
internal fun HomeLandingTab(
    modifier: Modifier,
    projects: List<ProjectInfo>,
    loaded: Boolean,
    version: Int,
    mcpStatus: McpStatusState,
    cloudSync: CloudSyncData,
    engine: (() -> EngineThread)?,
    onNewProject: (aspect: String?, element: Boolean) -> Unit,
    onOpenProject: (ProjectInfo) -> Unit,
    onConnectMcp: () -> Unit,
    onOpenMcpSheet: () -> Unit,
    onOpenAiCopilot: () -> Unit = {},
    onOpenLyrics: () -> Unit,
    onGoProjects: () -> Unit,
    onGoPresets: () -> Unit,
    onOpenCloudSheet: () -> Unit,
    workspaceNamespace: String = app.absentmotion.library.AccountWorkspace.currentNamespace,
) {
    val context = LocalContext.current
    val presetsStore = remember(workspaceNamespace) { PresetStore(context, workspaceNamespace) }
    val presetRev by PresetStore.revision.collectAsState()
    val savedPresets by produceState(
        emptyList<SavedPreset>(),
        version,
        presetRev,
        workspaceNamespace,
        app.absentmotion.ui.export.PresetSharing.revision,
    ) {
        value = withContext(Dispatchers.IO) { presetsStore.list() }
    }
    val recentProjects = remember(projects) {
        projects.sortedByDescending { it.modified }.take(12)
    }
    val spotlightItems = remember(savedPresets) {
        if (savedPresets.isEmpty()) DefaultSpotlightPresets
        else savedPresets.take(10).map { preset ->
            PresetSpotlightItem(
                id = preset.id,
                title = preset.title,
                category = preset.category.badgeLabel,
                subtitle = formatPresetDuration(preset.durationMs, preset.scene.fps),
                badge = preset.category.badgeLabel,
                savedPreset = preset,
            )
        }
    }
    val thumbs = remember {
        object : LinkedHashMap<String, Thumb>(16, 0.75f, true) {
            override fun removeEldestEntry(eldest: MutableMap.MutableEntry<String, Thumb>?) = size > 32
        }
    }
    val scroll = rememberScrollState()

    Column(
        modifier
            .fillMaxSize()
            .scrollShade(scroll.canScrollBackward, scroll.canScrollForward, depth = 24.dp, color = Am.HomeBg)
            .verticalScroll(scroll)
            .padding(top = 8.dp, bottom = 20.dp),
        verticalArrangement = Arrangement.spacedBy(18.dp),
    ) {
        CreateProjectHeroCard(
            modifier = Modifier.padding(horizontal = 16.dp),
            onCreateClick = { onNewProject(null, false) },
            onAspectClick = { aspect -> onNewProject(aspect, false) },
        )

        McpLiveEditBar(
            status = mcpStatus,
            modifier = Modifier.padding(horizontal = 16.dp),
            onConnect = onConnectMcp,
            onOpenSheet = onOpenMcpSheet,
            onOpenAiCopilot = onOpenAiCopilot,
        )

        SmartShortcutsRow(
            modifier = Modifier.padding(horizontal = 16.dp),
            onElements3d = { onNewProject(null, true) },
            onLyricsBeats = onOpenLyrics,
            onPresetLibrary = onGoPresets,
            onVelocityShake = onGoPresets,
        )

        RecentProjectsSection(
            totalCount = projects.size,
            recent = recentProjects,
            loaded = loaded,
            version = version,
            thumbs = thumbs,
            onSeeAll = onGoProjects,
            onOpenProject = onOpenProject,
            onCreateClick = { onNewProject(null, false) },
        )

        PresetsSpotlightSection(
            items = spotlightItems,
            engine = engine,
            onExplore = onGoPresets,
            onItemClick = { onGoPresets() },
        )

        CloudStatusStrip(
            cloud = cloudSync,
            modifier = Modifier.padding(horizontal = 16.dp),
            onClick = onOpenCloudSheet,
        )
    }
}

@Composable
private fun CreateProjectHeroCard(
    modifier: Modifier = Modifier,
    onCreateClick: () -> Unit,
    onAspectClick: (String) -> Unit,
) {
    val shape = RoundedCornerShape(20.dp)
    val heroStart = if (Am.homeIsLight) Am.TopBar else Color(0xFF1D2230)
    val heroEnd = if (Am.homeIsLight) Am.PreviewBg else Color(0xFF141822)
    val heroGlow = Am.Accent.copy(alpha = 0.22f)
    val heroInk = Am.OnDark
    val heroSub = Am.OnDarkDim
    val press = remember { androidx.compose.foundation.interaction.MutableInteractionSource() }

    Box(
        modifier
            .fillMaxWidth()
            .shadow(10.dp, shape, ambientColor = Am.Accent.copy(alpha = 0.25f), spotColor = Am.Accent.copy(alpha = 0.25f))
            .clip(shape)
            .background(Brush.linearGradient(listOf(heroStart, heroEnd)))
            .background(Brush.radialGradient(listOf(heroGlow, Color.Transparent), radius = 520f))
            .border(1.dp, Am.Accent.copy(alpha = 0.35f), shape)
            .padding(18.dp),
    ) {
        Column(verticalArrangement = Arrangement.spacedBy(16.dp)) {
            Row(
                Modifier.fillMaxWidth().clickable(role = Role.Button, onClick = onCreateClick),
                verticalAlignment = Alignment.CenterVertically,
            ) {
                Column(Modifier.weight(1f)) {
                    Text(
                        stringResource(R.string.home_hero_title),
                        color = heroInk,
                        fontSize = 20.sp,
                        fontWeight = FontWeight.Bold,
                    )
                    Spacer(Modifier.height(4.dp))
                    Text(
                        stringResource(R.string.home_hero_subtitle),
                        color = heroSub,
                        fontSize = 13.sp,
                        lineHeight = 18.sp,
                    )
                }
                Spacer(Modifier.width(12.dp))
                Box(
                    Modifier
                        .size(52.dp)
                        .pressScale(press)
                        .shadow(14.dp, CircleShape, ambientColor = Am.Accent, spotColor = Am.Accent)
                        .clip(CircleShape)
                        .background(Am.Accent)
                        .clickable(interactionSource = press, indication = null, onClick = onCreateClick),
                    contentAlignment = Alignment.Center,
                ) {
                    Icon(HomeIcons.Plus, stringResource(R.string.home_new_project), Modifier.size(24.dp), tint = Am.OnAccent)
                }
            }

            Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                QuickAspects.forEach { pill ->
                    val pillShape = RoundedCornerShape(12.dp)
                    Column(
                        Modifier
                            .weight(1f)
                            .clip(pillShape)
                            .background(Color.White.copy(alpha = 0.08f))
                            .border(1.dp, Color.White.copy(alpha = 0.14f), pillShape)
                            .clickable(role = Role.Button) { onAspectClick(pill.aspectKey) }
                            .padding(vertical = 10.dp, horizontal = 6.dp),
                        horizontalAlignment = Alignment.CenterHorizontally,
                    ) {
                        Box(
                            Modifier.size(18.dp),
                            contentAlignment = Alignment.Center,
                        ) {
                            Box(
                                Modifier
                                    .size(pill.iconW.dp, pill.iconH.dp)
                                    .border(1.5.dp, Am.Accent, RoundedCornerShape(2.dp)),
                            )
                        }
                        Spacer(Modifier.height(6.dp))
                        Text(pill.ratioLabel, color = heroInk, fontSize = 12.sp, fontWeight = FontWeight.Bold, maxLines = 1)
                        Text(stringResource(pill.nameRes), color = heroSub, fontSize = 10.sp, maxLines = 1, overflow = TextOverflow.Ellipsis)
                    }
                }
            }
        }
    }
}

@Composable
private fun McpLiveEditBar(
    status: McpStatusState,
    modifier: Modifier = Modifier,
    onConnect: () -> Unit,
    onOpenSheet: () -> Unit,
    onOpenAiCopilot: () -> Unit = {},
) {
    val aiCopilot = LocalAiCopilot.current
    val running = status.phase.isRunning
    val dotColor = when (status.phase) {
        McpConnectionPhase.Connected -> Color(0xFF22C55E)
        McpConnectionPhase.Listening, McpConnectionPhase.Connecting -> Am.Gold
        McpConnectionPhase.Error -> Am.Warning
        McpConnectionPhase.Disconnected, McpConnectionPhase.Stopped -> Am.HomeDim
    }
    val subtitle = when (status.phase) {
        McpConnectionPhase.Disconnected, McpConnectionPhase.Stopped -> stringResource(R.string.home_mcp_ready)
        McpConnectionPhase.Connecting -> stringResource(R.string.home_mcp_connecting)
        McpConnectionPhase.Listening -> stringResource(R.string.home_mcp_listening, status.mcpEndpoint ?: status.endpoint ?: "127.0.0.1:47821")
        McpConnectionPhase.Connected -> stringResource(R.string.home_mcp_connected, status.hostName ?: "Desktop")
        McpConnectionPhase.Error -> status.lastError ?: stringResource(R.string.home_mcp_error)
    }
    val shape = RoundedCornerShape(14.dp)
    Column(
        modifier
            .fillMaxWidth()
            .clip(shape)
            .background(Am.Card)
            .border(1.dp, Am.HomeLine, shape),
    ) {
        Row(
            Modifier
                .fillMaxWidth()
                .clickable(role = Role.Button, onClick = onOpenSheet)
                .padding(horizontal = 14.dp, vertical = 12.dp),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            Box(Modifier.size(36.dp).clip(RoundedCornerShape(10.dp)).background(Am.HomePanel), contentAlignment = Alignment.Center) {
                Icon(HomeIcons.McpLink, null, Modifier.size(19.dp), tint = Am.Navy)
            }
            Spacer(Modifier.width(12.dp))
            Column(Modifier.weight(1f)) {
                Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                    Box(Modifier.size(7.dp).background(dotColor, CircleShape))
                    Text(stringResource(R.string.home_mcp_title), color = Am.Navy, fontSize = 14.sp, fontWeight = FontWeight.SemiBold, maxLines = 1)
                }
                Text(subtitle, color = Am.HomeDim, fontSize = 12.sp, maxLines = 1, overflow = TextOverflow.Ellipsis)
            }
            Spacer(Modifier.width(10.dp))
            Box(
                Modifier
                    .clip(CircleShape)
                    .background(if (running) Am.HomePanel else Am.Accent.copy(alpha = 0.16f))
                    .border(1.dp, if (running) Am.HomeLine else Am.Accent.copy(alpha = 0.45f), CircleShape)
                    .clickable(role = Role.Button, onClick = onConnect)
                    .padding(horizontal = 14.dp, vertical = 7.dp),
            ) {
                Text(
                    stringResource(if (running) R.string.home_mcp_disconnect else R.string.home_mcp_connect),
                    color = if (running) Am.Navy else Am.HomeAccent,
                    fontSize = 12.sp,
                    fontWeight = FontWeight.SemiBold,
                )
            }
        }
        if (aiCopilot != null) {
            val aiState by aiCopilot.state.collectAsState()
            Box(Modifier.fillMaxWidth().height(1.dp).background(Am.HomeLine))
            Row(
                Modifier
                    .fillMaxWidth()
                    .clickable(role = Role.Button, onClick = onOpenAiCopilot)
                    .padding(horizontal = 14.dp, vertical = 9.dp),
                verticalAlignment = Alignment.CenterVertically,
            ) {
                Icon(AiCopilotIcons.Sparkle, null, Modifier.size(15.dp), tint = Am.HomeAccent)
                Spacer(Modifier.width(8.dp))
                Text(
                    stringResource(R.string.ai_copilot_home_cta),
                    Modifier.weight(1f),
                    color = Am.Navy,
                    fontSize = 12.sp,
                    fontWeight = FontWeight.SemiBold,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis,
                )
                val badge = if (aiState.config.isConfigured) {
                    stringResource(R.string.ai_copilot_home_cta_configured, aiState.config.effectiveModelId)
                } else {
                    stringResource(R.string.ai_copilot_setup_needed)
                }
                Text(
                    badge,
                    color = if (aiState.config.isConfigured) Am.HomeAccent else Am.HomeDim,
                    fontSize = 11.sp,
                    fontWeight = FontWeight.Medium,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis,
                )
                Spacer(Modifier.width(4.dp))
                Icon(HomeIcons.ChevronRight, null, Modifier.size(14.dp), tint = Am.HomeDim)
            }
        }
    }
}

@Composable
private fun SmartShortcutsRow(
    modifier: Modifier = Modifier,
    onElements3d: () -> Unit,
    onLyricsBeats: () -> Unit,
    onPresetLibrary: () -> Unit,
    onVelocityShake: () -> Unit,
) {
    Row(modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(10.dp)) {
        ShortcutTile(HomeIcons.Cube3d, stringResource(R.string.home_shortcut_3d_elements), Am.Cool, Modifier.weight(1f), onElements3d)
        ShortcutTile(HomeIcons.Lyrics, stringResource(R.string.home_shortcut_lyrics_beats), Am.Bookmark, Modifier.weight(1f), onLyricsBeats)
        ShortcutTile(HomeIcons.PresetsTab, stringResource(R.string.home_shortcut_preset_library), Am.Accent, Modifier.weight(1f), onPresetLibrary)
        ShortcutTile(HomeIcons.Bolt, stringResource(R.string.home_shortcut_velocity_shake), Am.Gold, Modifier.weight(1f), onVelocityShake)
    }
}

@Composable
private fun ShortcutTile(
    icon: ImageVector,
    label: String,
    tint: Color,
    modifier: Modifier = Modifier,
    onClick: () -> Unit,
) {
    val shape = RoundedCornerShape(14.dp)
    Column(
        modifier
            .clip(shape)
            .background(Am.Card)
            .border(1.dp, Am.HomeLine, shape)
            .clickable(role = Role.Button, onClick = onClick)
            .padding(horizontal = 6.dp, vertical = 12.dp),
        horizontalAlignment = Alignment.CenterHorizontally,
    ) {
        Box(
            Modifier.size(38.dp).clip(RoundedCornerShape(11.dp)).background(tint.copy(alpha = 0.14f)),
            contentAlignment = Alignment.Center,
        ) {
            Icon(icon, null, Modifier.size(20.dp), tint = tint)
        }
        Spacer(Modifier.height(8.dp))
        Text(
            label,
            color = Am.Navy,
            fontSize = 11.sp,
            lineHeight = 14.sp,
            fontWeight = FontWeight.Medium,
            textAlign = TextAlign.Center,
            maxLines = 2,
            overflow = TextOverflow.Ellipsis,
        )
    }
}

@Composable
private fun SectionHeader(
    title: String,
    actionLabel: String,
    onAction: () -> Unit,
) {
    Row(
        Modifier.fillMaxWidth().padding(horizontal = 16.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Text(title, Modifier.weight(1f), color = Am.Navy, fontSize = 17.sp, fontWeight = FontWeight.Bold, maxLines = 1)
        Row(
            Modifier.clip(RoundedCornerShape(8.dp)).clickable(role = Role.Button, onClick = onAction).padding(horizontal = 6.dp, vertical = 4.dp),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(4.dp),
        ) {
            Text(actionLabel, color = Am.HomeAccent, fontSize = 13.sp, fontWeight = FontWeight.SemiBold)
            Icon(HomeIcons.ArrowRight, null, Modifier.size(14.dp), tint = Am.HomeAccent)
        }
    }
}

@Composable
private fun RecentProjectsSection(
    totalCount: Int,
    recent: List<ProjectInfo>,
    loaded: Boolean,
    version: Int,
    thumbs: MutableMap<String, Thumb>,
    onSeeAll: () -> Unit,
    onOpenProject: (ProjectInfo) -> Unit,
    onCreateClick: () -> Unit,
) {
    Column(verticalArrangement = Arrangement.spacedBy(10.dp)) {
        SectionHeader(
            title = stringResource(R.string.home_recent_projects),
            actionLabel = stringResource(R.string.home_see_all_count, totalCount),
            onAction = onSeeAll,
        )
        if (loaded && recent.isEmpty()) {
            Row(
                Modifier
                    .padding(horizontal = 16.dp)
                    .fillMaxWidth()
                    .clip(RoundedCornerShape(14.dp))
                    .background(Am.Card)
                    .border(1.dp, Am.HomeLine, RoundedCornerShape(14.dp))
                    .clickable(role = Role.Button, onClick = onCreateClick)
                    .padding(16.dp),
                verticalAlignment = Alignment.CenterVertically,
            ) {
                Box(Modifier.size(44.dp).background(Am.Accent.copy(alpha = 0.14f), CircleShape), contentAlignment = Alignment.Center) {
                    Icon(HomeIcons.Plus, null, Modifier.size(22.dp), tint = Am.HomeAccent)
                }
                Spacer(Modifier.width(12.dp))
                Column(Modifier.weight(1f)) {
                    Text(stringResource(R.string.home_empty_projects), color = Am.Navy, fontSize = 15.sp, fontWeight = FontWeight.SemiBold)
                    Spacer(Modifier.height(2.dp))
                    Text(stringResource(R.string.home_empty_projects_body), color = Am.HomeDim, fontSize = 12.sp, lineHeight = 17.sp)
                }
            }
        } else {
            LazyRow(
                contentPadding = PaddingValues(horizontal = 16.dp),
                horizontalArrangement = Arrangement.spacedBy(12.dp),
            ) {
                items(recent, key = { it.id }) { info ->
                    RecentProjectCard(info, version, thumbs) { onOpenProject(info) }
                }
            }
        }
    }
}

@Composable
private fun RecentProjectCard(
    info: ProjectInfo,
    version: Int,
    thumbs: MutableMap<String, Thumb>,
    onClick: () -> Unit,
) {
    val bitmap by produceState<ImageBitmap?>(thumbs[info.id]?.image, info.id, info.modified, info.thumbnail, version) {
        val file = info.thumbnail
        if (file == null) {
            value = null
            return@produceState
        }
        val stamp = withContext(Dispatchers.IO) { file.lastModified() }
        thumbs[info.id]?.takeIf { it.stamp == stamp }?.let { value = it.image; return@produceState }
        val decoded = withContext(Dispatchers.IO) { decodeThumbnail(file) }
        if (decoded != null) {
            thumbs[info.id] = Thumb(stamp, decoded)
            value = decoded
        }
    }
    val shape = RoundedCornerShape(14.dp)
    val resLabel = if (info.width > 0 && info.height > 0) "${minOf(info.width, info.height)}p • ${info.fps}fps" else null
    val timeLabel = remember(info.modified) { formatRelativeTime(info.modified) }

    Column(
        Modifier
            .width(178.dp)
            .clip(shape)
            .background(Am.Card)
            .border(1.dp, Am.HomeLine, shape)
            .clickable(role = Role.Button, onClick = onClick),
    ) {
        Box(Modifier.fillMaxWidth().height(106.dp).background(Am.HomePanel)) {
            val thumb = bitmap
            if (thumb != null) {
                Image(thumb, null, Modifier.fillMaxSize(), contentScale = ContentScale.Crop)
            } else {
                Icon(HomeIcons.ProjectsTabOff, null, Modifier.align(Alignment.Center).size(28.dp), tint = Am.HomeDim)
            }
            if (resLabel != null && !info.damaged) {
                Text(
                    resLabel,
                    Modifier.align(Alignment.TopStart).padding(6.dp).clip(RoundedCornerShape(6.dp)).background(Color.Black.copy(alpha = 0.62f)).padding(horizontal = 6.dp, vertical = 2.dp),
                    color = Color.White,
                    fontSize = 10.sp,
                    fontWeight = FontWeight.Medium,
                    maxLines = 1,
                )
            }
            if (!info.damaged) {
                Text(
                    duration(info.durationMs),
                    Modifier.align(Alignment.BottomEnd).padding(6.dp).clip(RoundedCornerShape(6.dp)).background(Color.Black.copy(alpha = 0.68f)).padding(horizontal = 6.dp, vertical = 2.dp),
                    color = Color.White,
                    fontSize = 10.sp,
                    fontWeight = FontWeight.SemiBold,
                    maxLines = 1,
                )
            }
        }
        Column(Modifier.padding(10.dp)) {
            Text(
                info.title,
                color = Am.Navy,
                fontSize = 14.sp,
                fontWeight = FontWeight.SemiBold,
                maxLines = 1,
                overflow = TextOverflow.Ellipsis,
            )
            Spacer(Modifier.height(3.dp))
            Text(
                if (info.damaged) stringResource(R.string.damaged_restore_a_version) else timeLabel,
                color = if (info.damaged) Am.Accent else Am.HomeDim,
                fontSize = 11.sp,
                maxLines = 1,
                overflow = TextOverflow.Ellipsis,
            )
        }
    }
}

@Composable
private fun PresetsSpotlightSection(
    items: List<PresetSpotlightItem>,
    engine: (() -> EngineThread)?,
    onExplore: () -> Unit,
    onItemClick: (PresetSpotlightItem) -> Unit,
) {
    Column(verticalArrangement = Arrangement.spacedBy(10.dp)) {
        SectionHeader(
            title = stringResource(R.string.home_presets_spotlight),
            actionLabel = stringResource(R.string.home_explore),
            onAction = onExplore,
        )
        LazyRow(
            contentPadding = PaddingValues(horizontal = 16.dp),
            horizontalArrangement = Arrangement.spacedBy(12.dp),
        ) {
            items(items, key = { it.id }) { item ->
                PresetSpotlightCard(item, engine) { onItemClick(item) }
            }
        }
    }
}

@Composable
private fun PresetSpotlightCard(
    item: PresetSpotlightItem,
    engine: (() -> EngineThread)?,
    onClick: () -> Unit,
) {
    val picture = if (item.savedPreset != null) rememberPresetPicture(item.savedPreset, engine) else null
    val shape = RoundedCornerShape(14.dp)
    val accent = item.savedPreset?.let { presetCategoryColor(it.category) } ?: when (Math.floorMod(item.id.hashCode(), 4)) {
        0 -> Am.Accent
        1 -> Am.Cool
        2 -> Am.Bookmark
        else -> Am.Gold
    }
    val badgeBg = if (item.savedPreset != null) accent else Color.Black.copy(alpha = 0.6f)
    val badgeFg = if (item.savedPreset != null) Color(0xFF101216) else Color.White
    Column(
        Modifier
            .width(156.dp)
            .clip(shape)
            .background(Am.Card)
            .border(1.dp, Am.HomeLine, shape)
            .clickable(role = Role.Button, onClick = onClick),
    ) {
        Box(
            Modifier
                .fillMaxWidth()
                .height(82.dp)
                .background(Brush.linearGradient(listOf(accent.copy(alpha = 0.24f), Am.HomePanel))),
        ) {
            if (picture != null) {
                Image(picture, null, Modifier.fillMaxSize(), contentScale = ContentScale.Crop)
            } else {
                Icon(HomeIcons.PresetsTab, null, Modifier.align(Alignment.Center).size(26.dp), tint = accent)
            }
            Text(
                item.badge,
                Modifier.align(Alignment.TopEnd).padding(6.dp).clip(RoundedCornerShape(6.dp)).background(badgeBg).padding(horizontal = 6.dp, vertical = 2.dp),
                color = badgeFg,
                fontSize = 10.sp,
                fontWeight = FontWeight.Bold,
                maxLines = 1,
            )
        }
        Column(Modifier.padding(10.dp)) {
            Text(item.title, color = Am.Navy, fontSize = 13.sp, fontWeight = FontWeight.SemiBold, maxLines = 1, overflow = TextOverflow.Ellipsis)
            Spacer(Modifier.height(2.dp))
            Text("${item.category} • ${item.subtitle}", color = Am.HomeDim, fontSize = 11.sp, maxLines = 1, overflow = TextOverflow.Ellipsis)
        }
    }
}

@Composable
private fun CloudStatusStrip(
    cloud: CloudSyncData,
    modifier: Modifier = Modifier,
    onClick: () -> Unit,
) {
    val label = when (cloud.phase) {
        CloudSyncPhase.Disconnected -> stringResource(R.string.home_cloud_strip_disconnected)
        CloudSyncPhase.Syncing -> if (cloud.totalFiles > 0) {
            stringResource(R.string.home_cloud_strip_syncing_progress, cloud.currentFileIndex, cloud.totalFiles)
        } else {
            stringResource(R.string.home_cloud_strip_syncing)
        }
        CloudSyncPhase.Synced -> {
            if (cloud.drives.isEmpty()) {
                stringResource(R.string.home_cloud_strip_synced)
            } else {
                val mode = stringResource(if (cloud.settings.autoBackupEnabled) R.string.home_cloud_mode_auto else R.string.home_cloud_mode_manual)
                val drivesText = pluralStringResource(R.plurals.home_cloud_drives_count, cloud.drives.size, cloud.drives.size)
                val activeDrive = cloud.defaultDrive
                if (activeDrive != null && activeDrive.storageLimitBytes > 0L) {
                    val storage = stringResource(
                        R.string.home_cloud_strip_available,
                        formatBytes(activeDrive.storageAvailableBytes),
                        formatBytes(activeDrive.storageLimitBytes),
                    )
                    "Google Drive: $mode • $storage • $drivesText"
                } else {
                    "Google Drive: $mode • $drivesText"
                }
            }
        }
        CloudSyncPhase.Error -> cloud.lastError ?: stringResource(R.string.home_cloud_strip_error)
    }
    val tint = when (cloud.phase) {
        CloudSyncPhase.Synced -> Color(0xFF22C55E)
        CloudSyncPhase.Syncing -> Am.Cool
        CloudSyncPhase.Error -> Am.Warning
        CloudSyncPhase.Disconnected -> Am.HomeDim
    }
    val shape = RoundedCornerShape(12.dp)
    Row(
        modifier
            .fillMaxWidth()
            .clip(shape)
            .background(Am.Card.copy(alpha = 0.85f))
            .border(1.dp, Am.HomeLine, shape)
            .clickable(role = Role.Button, onClick = onClick)
            .padding(horizontal = 14.dp, vertical = 11.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Icon(HomeIcons.Cloud, null, Modifier.size(18.dp), tint = tint)
        Spacer(Modifier.width(10.dp))
        Text(label, Modifier.weight(1f), color = Am.HomeMid, fontSize = 12.sp, maxLines = 1, overflow = TextOverflow.Ellipsis)
        Icon(HomeIcons.ChevronRight, null, Modifier.size(16.dp), tint = Am.HomeDim)
    }
}
