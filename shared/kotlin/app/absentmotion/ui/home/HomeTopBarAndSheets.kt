package app.absentmotion.ui.home

import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ColumnScope
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.navigationBars
import androidx.compose.foundation.layout.offset
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.layout.windowInsetsPadding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.selection.toggleable
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Icon
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.produceState
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.alpha
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.ImageBitmap
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.res.pluralStringResource
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.clearAndSetSemantics
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.TextUnit
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import app.absentmotion.R
import app.absentmotion.account.AccountAvatarCache
import app.absentmotion.ai.LocalAiCopilot
import app.absentmotion.export.formatBytes
import app.absentmotion.library.LOCAL_GUEST_ACCOUNT_ID
import app.absentmotion.platform.BackHandler
import app.absentmotion.platform.LocalContext
import app.absentmotion.ui.AppDialog
import app.absentmotion.ui.HoldName
import app.absentmotion.ui.adaptive.AppLogo
import app.absentmotion.ui.adaptive.scrimTap
import app.absentmotion.ui.editor.AiCopilotIcons
import app.absentmotion.ui.editor.ChromeIcons
import app.absentmotion.ui.editor.LocalTablet
import app.absentmotion.ui.editor.PanelIcons
import app.absentmotion.ui.editor.panels.NativeOverlayLayer
import app.absentmotion.ui.editor.panels.ThinSwitch
import app.absentmotion.ui.theme.Am
import app.absentmotion.ui.theme.LocalPresence
import app.absentmotion.ui.theme.presence
import app.absentmotion.ui.theme.presenceScrim

@Composable
internal fun GlobalTopBar(
    mcpStatus: McpStatusState,
    cloudSync: CloudSyncData,
    account: AccountData,
    onLogoClick: () -> Unit,
    onMcpClick: () -> Unit,
    onCloudClick: () -> Unit,
    onNotificationsClick: () -> Unit,
    onAccountClick: () -> Unit,
) {
    Row(
        Modifier.fillMaxWidth().height(58.dp).padding(horizontal = 16.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Row(
            Modifier.clip(RoundedCornerShape(10.dp)).clickable(role = Role.Button, onClick = onLogoClick).padding(vertical = 4.dp, horizontal = 2.dp),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            AppLogo(28.dp)
            Spacer(Modifier.width(9.dp))
            Text(
                stringResource(R.string.home_wordmark),
                color = Am.Navy,
                fontSize = 17.sp,
                fontWeight = FontWeight.Bold,
                letterSpacing = 1.6.sp,
                maxLines = 1,
            )
        }
        Spacer(Modifier.weight(1f))
        Row(
            horizontalArrangement = Arrangement.spacedBy(6.dp),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            McpStatusPill(mcpStatus, onMcpClick)
            TopBarIconAction(
                icon = HomeIcons.Cloud,
                label = stringResource(R.string.home_cloud_title),
                badgeColor = when (cloudSync.phase) {
                    CloudSyncPhase.Synced -> Color(0xFF22C55E)
                    CloudSyncPhase.Syncing -> Am.Cool
                    CloudSyncPhase.Error -> Am.Warning
                    CloudSyncPhase.Disconnected -> null
                },
                onClick = onCloudClick,
            )
            TopBarIconAction(
                icon = HomeIcons.Bell,
                label = stringResource(R.string.home_notifications_title),
                badgeColor = null,
                onClick = onNotificationsClick,
            )
            ProfileAvatarButton(account, onAccountClick)
        }
    }
}

@Composable
private fun McpStatusPill(mcpStatus: McpStatusState, onClick: () -> Unit) {
    val dotColor = when (mcpStatus.phase) {
        McpConnectionPhase.Connected -> Color(0xFF22C55E)
        McpConnectionPhase.Listening, McpConnectionPhase.Connecting -> Am.Gold
        McpConnectionPhase.Error -> Am.Warning
        McpConnectionPhase.Disconnected, McpConnectionPhase.Stopped -> Am.HomeDim
    }
    val shape = CircleShape
    Row(
        Modifier
            .height(32.dp)
            .clip(shape)
            .background(Am.Card)
            .border(1.dp, if (mcpStatus.phase == McpConnectionPhase.Connected) dotColor.copy(alpha = 0.6f) else Am.HomeLine, shape)
            .clickable(role = Role.Button, onClick = onClick)
            .padding(horizontal = 10.dp),
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(6.dp),
    ) {
        Box(Modifier.size(7.dp).background(dotColor, CircleShape))
        Icon(HomeIcons.McpLink, null, Modifier.size(15.dp), tint = Am.Navy)
        Text(
            stringResource(R.string.home_mcp_pill),
            color = Am.Navy,
            fontSize = 12.sp,
            fontWeight = FontWeight.SemiBold,
            maxLines = 1,
        )
    }
}

@Composable
private fun TopBarIconAction(
    icon: ImageVector,
    label: String,
    badgeColor: Color?,
    onClick: () -> Unit,
) {
    Box(
        Modifier.size(38.dp).clip(CircleShape).clickable(role = Role.Button, onClick = onClick),
        contentAlignment = Alignment.Center,
    ) {
        Icon(icon, label, Modifier.size(21.dp), tint = Am.Navy)
        if (badgeColor != null) {
            Box(Modifier.align(Alignment.TopEnd).padding(top = 6.dp, end = 6.dp).size(7.dp).background(badgeColor, CircleShape))
        }
        HoldName(label)
    }
}

@Composable
private fun ProfileAvatarButton(account: AccountData, onClick: () -> Unit) {
    val label = stringResource(R.string.home_account_title)
    val active = account.activeAccount
    val accountCount = account.accounts.size
    Box(Modifier.size(40.dp).clickable(role = Role.Button, onClick = onClick), contentAlignment = Alignment.Center) {
        AccountAvatarCircle(
            profile = active,
            signedIn = account.signedIn,
            size = 32.dp,
            fontSize = 12.sp,
            iconSize = 17.dp,
        )
        Box(
            Modifier
                .align(Alignment.BottomEnd)
                .offset(x = (-1).dp, y = (-1).dp)
                .size(14.dp)
                .clip(CircleShape)
                .background(if (accountCount > 1) Am.Accent else Am.Card)
                .border(1.dp, if (accountCount > 1) Am.Accent else Am.HomeLine, CircleShape),
            contentAlignment = Alignment.Center,
        ) {
            if (accountCount > 1) {
                Text(
                    accountCount.coerceAtMost(9).toString(),
                    color = Am.OnAccent,
                    fontSize = 8.sp,
                    fontWeight = FontWeight.Bold,
                    maxLines = 1,
                )
            } else {
                Icon(HomeIcons.ChevronDown, null, Modifier.size(9.dp), tint = Am.HomeMid)
            }
        }
        HoldName(label)
    }
}

@Composable
private fun AccountAvatarCircle(
    profile: AccountProfile?,
    signedIn: Boolean,
    size: Dp,
    fontSize: TextUnit,
    iconSize: Dp,
) {
    val context = LocalContext.current
    val avatarUrl = if (signedIn) profile?.avatarUrl else null
    val avatarBitmap by produceState<ImageBitmap?>(AccountAvatarCache.cached(avatarUrl), avatarUrl) {
        value = AccountAvatarCache.load(context, avatarUrl)
    }
    val gradient = remember(profile?.id) {
        avatarGradientColors(profile?.id)
    }
    val modifier = if (signedIn && profile != null) {
        Modifier
            .size(size)
            .clip(CircleShape)
            .background(Brush.linearGradient(gradient))
            .border(1.dp, Am.Accent.copy(alpha = 0.7f), CircleShape)
    } else {
        Modifier
            .size(size)
            .clip(CircleShape)
            .background(Am.HomePanel)
            .border(1.dp, Am.HomeLine, CircleShape)
    }
    Box(modifier, contentAlignment = Alignment.Center) {
        val loaded = avatarBitmap
        when {
            signedIn && loaded != null -> Image(
                bitmap = loaded,
                contentDescription = profile?.displayName,
                modifier = Modifier.fillMaxSize(),
                contentScale = ContentScale.Crop,
            )
            signedIn && profile != null -> Text(
                profile.initials,
                color = Color.White,
                fontSize = fontSize,
                fontWeight = FontWeight.Bold,
            )
            else -> Icon(HomeIcons.User, null, Modifier.size(iconSize), tint = Am.Navy)
        }
    }
}

private fun avatarGradientColors(accountId: String?): List<Color> {
    val palettes = listOf(
        listOf(Color(0xFF6366F1), Color(0xFFEC4899)),
        listOf(Color(0xFF0EA5E9), Color(0xFF6366F1)),
        listOf(Color(0xFF10B981), Color(0xFF0EA5E9)),
        listOf(Color(0xFFF59E0B), Color(0xFFEF4444)),
        listOf(Color(0xFF8B5CF6), Color(0xFF06B6D4)),
    )
    val index = Math.floorMod(accountId.orEmpty().hashCode(), palettes.size)
    return palettes[index]
}

@Composable
internal fun HostBottomSheet(
    title: String,
    onClose: () -> Unit,
    content: @Composable ColumnScope.() -> Unit,
) {
    BackHandler(onBack = onClose)
    val card = LocalTablet.current
    val presence = LocalPresence.current
    val dismiss = { if (presence?.leaving != true) onClose() }
    NativeOverlayLayer {
        Box(Modifier.fillMaxSize()) {
            Box(Modifier.fillMaxSize().presenceScrim(Color.Black.copy(alpha = 0.7f)).scrimTap(dismiss))
            Column(
                if (card) Modifier.align(Alignment.Center).padding(24.dp).widthIn(max = 420.dp).fillMaxWidth()
                    .clip(RoundedCornerShape(22.dp)).background(Am.SheetBg).presence(scaleFrom = 0.96f)
                else Modifier.align(Alignment.BottomCenter).widthIn(max = 480.dp).fillMaxWidth()
                    .clip(RoundedCornerShape(topStart = 22.dp, topEnd = 22.dp)).background(Am.SheetBg)
                    .windowInsetsPadding(WindowInsets.navigationBars).presence(slide = 1f, fade = false),
            ) {
                Column(Modifier.fillMaxWidth().verticalScroll(rememberScrollState()).padding(horizontal = 20.dp, vertical = 18.dp)) {
                    Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
                        Text(title, Modifier.weight(1f), color = Am.Navy, fontSize = 19.sp, fontWeight = FontWeight.Bold, maxLines = 1, overflow = TextOverflow.Ellipsis)
                        Box(Modifier.size(36.dp).clip(CircleShape).background(Am.HomePanel).clickable(onClick = onClose), contentAlignment = Alignment.Center) {
                            Icon(HomeIcons.Close, stringResource(R.string.action_close), Modifier.size(18.dp), tint = Am.Navy)
                        }
                    }
                    Spacer(Modifier.height(14.dp))
                    content()
                    Spacer(Modifier.height(8.dp))
                }
            }
        }
    }
}

@Composable
internal fun McpStatusSheet(
    status: McpStatusState,
    onConnect: () -> Unit,
    onDisconnect: () -> Unit,
    onSetLanMode: (Boolean) -> Unit = {},
    onSetRequireLocalhostToken: (Boolean) -> Unit = {},
    onRegeneratePin: () -> Unit = {},
    onDisconnectClient: (String) -> Unit = {},
    onUndoLastBatch: () -> Unit = {},
    onBuildConfigJson: () -> String = { "" },
    onOpenAiCopilot: () -> Unit = {},
    onClose: () -> Unit,
) {
    val context = LocalContext.current
    val aiCopilot = LocalAiCopilot.current
    @Suppress("DEPRECATION")
    val clipboard = androidx.compose.ui.platform.LocalClipboardManager.current
    val running = status.phase.isRunning

    HostBottomSheet(stringResource(R.string.home_mcp_title), onClose) {
        val statusText = when (status.phase) {
            McpConnectionPhase.Disconnected, McpConnectionPhase.Stopped -> stringResource(R.string.home_mcp_ready)
            McpConnectionPhase.Connecting -> stringResource(R.string.home_mcp_connecting)
            McpConnectionPhase.Listening -> stringResource(R.string.home_mcp_listening, status.mcpEndpoint ?: status.endpoint ?: "127.0.0.1:47821")
            McpConnectionPhase.Connected -> stringResource(R.string.home_mcp_connected, status.hostName ?: "Desktop")
            McpConnectionPhase.Error -> status.lastError ?: stringResource(R.string.home_mcp_error)
        }
        SheetInfoCard(HomeIcons.McpLink, statusText, stringResource(R.string.home_mcp_sheet_subtitle))

        if (aiCopilot != null) {
            val aiState by aiCopilot.state.collectAsState()
            Spacer(Modifier.height(10.dp))
            Row(
                Modifier
                    .fillMaxWidth()
                    .clip(RoundedCornerShape(14.dp))
                    .background(Am.Card)
                    .border(1.dp, Am.Accent.copy(alpha = 0.45f), RoundedCornerShape(14.dp))
                    .clickable(role = Role.Button, onClick = onOpenAiCopilot)
                    .padding(12.dp),
                verticalAlignment = Alignment.CenterVertically,
            ) {
                Box(
                    Modifier.size(36.dp).background(Am.Accent.copy(alpha = 0.14f), CircleShape),
                    contentAlignment = Alignment.Center,
                ) {
                    Icon(AiCopilotIcons.Sparkle, null, Modifier.size(18.dp), tint = Am.HomeAccent)
                }
                Spacer(Modifier.width(10.dp))
                Column(Modifier.weight(1f)) {
                    Text(
                        stringResource(R.string.ai_copilot_home_cta),
                        color = Am.Navy,
                        fontSize = 13.sp,
                        fontWeight = FontWeight.SemiBold,
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis,
                    )
                    val desc = if (aiState.config.isConfigured) {
                        stringResource(R.string.ai_copilot_home_cta_configured, aiState.config.effectiveModelId)
                    } else {
                        stringResource(R.string.ai_copilot_home_cta_unconfigured)
                    }
                    Text(desc, color = Am.HomeDim, fontSize = 11.sp, maxLines = 2, overflow = TextOverflow.Ellipsis)
                }
                Spacer(Modifier.width(8.dp))
                Icon(HomeIcons.ChevronRight, null, Modifier.size(16.dp), tint = Am.HomeDim)
            }
        }

        // 1. Server Start / Stop + Localhost vs LAN Paired PC Toggle
        Spacer(Modifier.height(12.dp))
        Column(
            Modifier
                .fillMaxWidth()
                .clip(RoundedCornerShape(14.dp))
                .background(Am.Card)
                .border(1.dp, Am.HomeLine, RoundedCornerShape(14.dp))
                .padding(vertical = 4.dp),
        ) {
            CloudSettingSwitchRow(
                title = stringResource(R.string.mcp_server_toggle_title),
                subtitle = stringResource(if (running) R.string.mcp_server_running_desc else R.string.mcp_server_stopped_desc),
                checked = running,
                enabled = true,
                onChange = { enable -> if (enable) onConnect() else onDisconnect() },
            )
            CloudSettingSwitchRow(
                title = stringResource(R.string.mcp_lan_mode_title),
                subtitle = stringResource(if (status.lanMode) R.string.mcp_lan_mode_on_desc else R.string.mcp_lan_mode_off_desc),
                checked = status.lanMode,
                enabled = true,
                onChange = onSetLanMode,
            )
            if (!status.lanMode) {
                CloudSettingSwitchRow(
                    title = stringResource(R.string.mcp_localhost_token_title),
                    subtitle = stringResource(R.string.mcp_localhost_token_desc),
                    checked = status.requireTokenInLocalhost,
                    enabled = true,
                    onChange = onSetRequireLocalhostToken,
                )
            }
        }

        // 2. Live Endpoint URL + 1-tap Copy URL & Copy MCP Config JSON
        val primaryUrl = status.mcpEndpoint ?: status.endpoint
        if (running && primaryUrl != null) {
            Spacer(Modifier.height(12.dp))
            Column(
                Modifier
                    .fillMaxWidth()
                    .clip(RoundedCornerShape(14.dp))
                    .background(Am.Card)
                    .border(1.dp, Am.HomeLine, RoundedCornerShape(14.dp))
                    .padding(12.dp),
                verticalArrangement = Arrangement.spacedBy(8.dp),
            ) {
                Text(stringResource(R.string.mcp_endpoints_header), color = Am.HomeMid, fontSize = 11.sp, fontWeight = FontWeight.SemiBold)
                Text(primaryUrl, color = Am.Navy, fontSize = 13.sp, fontWeight = FontWeight.SemiBold, maxLines = 1, overflow = TextOverflow.Ellipsis)
                status.endpoint?.takeIf { it != primaryUrl }?.let { sse ->
                    Text("SSE: $sse", color = Am.HomeDim, fontSize = 11.sp, maxLines = 1, overflow = TextOverflow.Ellipsis)
                }
                Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    AccentPill(
                        text = stringResource(R.string.mcp_copy_url),
                        modifier = Modifier.weight(1f),
                        primary = false,
                        fill = Am.HomePanel,
                        ink = Am.Navy,
                        onClick = {
                            @Suppress("DEPRECATION")
                            clipboard.setText(androidx.compose.ui.text.AnnotatedString(primaryUrl))
                            app.absentmotion.platform.Toast.makeText(context, context.getString(R.string.mcp_copied_toast), app.absentmotion.platform.Toast.LENGTH_SHORT).show()
                        },
                    )
                    AccentPill(
                        text = stringResource(R.string.mcp_copy_config_json),
                        modifier = Modifier.weight(1f),
                        primary = true,
                        onClick = {
                            @Suppress("DEPRECATION")
                            clipboard.setText(androidx.compose.ui.text.AnnotatedString(onBuildConfigJson()))
                            app.absentmotion.platform.Toast.makeText(context, context.getString(R.string.mcp_copied_toast), app.absentmotion.platform.Toast.LENGTH_SHORT).show()
                        },
                    )
                }
            }
        }

        // 3. 6-digit Pairing PIN (visible in LAN mode or when token auth is active)
        if ((status.lanMode || status.requireTokenInLocalhost) && status.pairingPin.isNotEmpty()) {
            Spacer(Modifier.height(12.dp))
            Row(
                Modifier
                    .fillMaxWidth()
                    .clip(RoundedCornerShape(14.dp))
                    .background(Am.Card)
                    .border(1.dp, Am.Accent.copy(alpha = 0.45f), RoundedCornerShape(14.dp))
                    .padding(12.dp),
                verticalAlignment = Alignment.CenterVertically,
            ) {
                Column(Modifier.weight(1f)) {
                    Text(stringResource(R.string.mcp_pairing_pin_label), color = Am.HomeMid, fontSize = 11.sp, fontWeight = FontWeight.SemiBold)
                    Spacer(Modifier.height(2.dp))
                    Text(
                        status.pairingPin.toCharArray().joinToString(" "),
                        color = Am.Navy,
                        fontSize = 22.sp,
                        fontWeight = FontWeight.Bold,
                        letterSpacing = 2.sp,
                    )
                    Text(stringResource(R.string.mcp_pairing_pin_hint), color = Am.HomeDim, fontSize = 11.sp)
                }
                Spacer(Modifier.width(10.dp))
                Box(
                    Modifier
                        .clip(CircleShape)
                        .background(Am.HomePanel)
                        .border(1.dp, Am.HomeLine, CircleShape)
                        .clickable(role = Role.Button, onClick = onRegeneratePin)
                        .padding(horizontal = 12.dp, vertical = 7.dp),
                ) {
                    Text(stringResource(R.string.mcp_regenerate_pin), color = Am.Navy, fontSize = 12.sp, fontWeight = FontWeight.SemiBold)
                }
            }
        }

        // 4. Connected Clients
        if (status.connectedClients.isNotEmpty()) {
            Spacer(Modifier.height(14.dp))
            Text(
                stringResource(R.string.mcp_connected_clients, status.connectedClients.size),
                color = Am.HomeMid,
                fontSize = 12.sp,
                fontWeight = FontWeight.SemiBold,
            )
            Spacer(Modifier.height(6.dp))
            Column(verticalArrangement = Arrangement.spacedBy(6.dp)) {
                for (client in status.connectedClients) {
                    Row(
                        Modifier
                            .fillMaxWidth()
                            .clip(RoundedCornerShape(12.dp))
                            .background(Am.Card)
                            .border(1.dp, Am.HomeLine, RoundedCornerShape(12.dp))
                            .padding(horizontal = 12.dp, vertical = 9.dp),
                        verticalAlignment = Alignment.CenterVertically,
                    ) {
                        Box(Modifier.size(8.dp).background(Color(0xFF22C55E), CircleShape))
                        Spacer(Modifier.width(10.dp))
                        Column(Modifier.weight(1f)) {
                            Text(client.name, color = Am.Navy, fontSize = 13.sp, fontWeight = FontWeight.SemiBold, maxLines = 1, overflow = TextOverflow.Ellipsis)
                            Text("${client.remoteAddress} • ${client.transport}", color = Am.HomeDim, fontSize = 11.sp, maxLines = 1)
                        }
                        Text(
                            stringResource(R.string.home_mcp_disconnect),
                            color = Am.Warning,
                            fontSize = 12.sp,
                            fontWeight = FontWeight.SemiBold,
                            modifier = Modifier
                                .clip(RoundedCornerShape(6.dp))
                                .clickable(role = Role.Button) { onDisconnectClient(client.id) }
                                .padding(horizontal = 8.dp, vertical = 4.dp),
                        )
                    }
                }
            }
        }

        // 5. Live AI Activity Log + Undo Last AI Batch
        Spacer(Modifier.height(14.dp))
        Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
            Text(
                stringResource(R.string.mcp_activity_log_header),
                Modifier.weight(1f),
                color = Am.HomeMid,
                fontSize = 12.sp,
                fontWeight = FontWeight.SemiBold,
            )
            if (status.canUndoLastBatch) {
                Text(
                    stringResource(R.string.mcp_undo_batch),
                    color = Am.HomeAccent,
                    fontSize = 12.sp,
                    fontWeight = FontWeight.SemiBold,
                    modifier = Modifier
                        .clip(RoundedCornerShape(6.dp))
                        .clickable(role = Role.Button, onClick = onUndoLastBatch)
                        .padding(horizontal = 8.dp, vertical = 4.dp),
                )
            }
        }
        Spacer(Modifier.height(6.dp))
        if (status.activityLog.isEmpty()) {
            Box(
                Modifier
                    .fillMaxWidth()
                    .clip(RoundedCornerShape(12.dp))
                    .background(Am.Card)
                    .border(1.dp, Am.HomeLine, RoundedCornerShape(12.dp))
                    .padding(12.dp),
            ) {
                Text(stringResource(R.string.mcp_activity_empty), color = Am.HomeDim, fontSize = 12.sp)
            }
        } else {
            Column(
                Modifier
                    .fillMaxWidth()
                    .clip(RoundedCornerShape(12.dp))
                    .background(Am.Card)
                    .border(1.dp, Am.HomeLine, RoundedCornerShape(12.dp))
                    .padding(horizontal = 12.dp, vertical = 8.dp),
                verticalArrangement = Arrangement.spacedBy(6.dp),
            ) {
                for (entry in status.activityLog.take(8)) {
                    Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
                        Box(
                            Modifier
                                .size(6.dp)
                                .background(if (entry.success) Color(0xFF22C55E) else Am.Warning, CircleShape),
                        )
                        Spacer(Modifier.width(8.dp))
                        Text(
                            entry.summary,
                            Modifier.weight(1f),
                            color = Am.Navy,
                            fontSize = 12.sp,
                            maxLines = 1,
                            overflow = TextOverflow.Ellipsis,
                        )
                        val rel = formatRelativeTime(entry.timestampMs)
                        if (rel.isNotEmpty()) {
                            Spacer(Modifier.width(8.dp))
                            Text(rel, color = Am.HomeDim, fontSize = 10.sp)
                        }
                    }
                }
            }
        }
    }
}

@Composable
internal fun CloudSyncSheet(
    cloud: CloudSyncData,
    onSync: () -> Unit,
    onLinkDrive: () -> Unit,
    onUnlinkDrive: (String) -> Unit = {},
    onSetDefaultDrive: (String) -> Unit = {},
    onUpdateSettings: (CloudSyncSettings) -> Unit = {},
    onScanBackups: (String?) -> Unit = {},
    onRestoreProject: (String, String) -> Unit = { _, _ -> },
    onRestoreAll: (String) -> Unit = {},
    onClearNotice: () -> Unit = {},
    onClose: () -> Unit,
) {
    var confirmUnlinkDrive by remember { mutableStateOf<CloudDriveSummary?>(null) }
    var restoreExpanded by remember { mutableStateOf(false) }
    var selectedRestoreDriveId by remember(cloud.drives) {
        mutableStateOf(cloud.defaultDrive?.driveId ?: cloud.drives.firstOrNull()?.driveId)
    }
    val isBusy = cloud.phase == CloudSyncPhase.Syncing || cloud.isRestoring

    HostBottomSheet(stringResource(R.string.home_cloud_title), onClose) {
        Text(
            stringResource(R.string.home_cloud_sheet_subtitle),
            color = Am.HomeDim,
            fontSize = 12.sp,
            lineHeight = 17.sp,
        )

        // Setup notice / error / status banner
        val noticeText = cloud.setupNotice ?: cloud.lastError ?: cloud.statusMessage
        if (noticeText != null) {
            Spacer(Modifier.height(10.dp))
            CloudNoticeBanner(
                title = if (cloud.setupNotice != null) stringResource(R.string.home_cloud_setup_title) else null,
                body = if (cloud.quotaExceeded) "${noticeText}\n${stringResource(R.string.home_cloud_quota_hint)}" else noticeText,
                isError = cloud.lastError != null,
                isSetup = cloud.setupNotice != null,
                onDismiss = onClearNotice,
            )
        }

        // Live sync / restore progress card
        if (isBusy) {
            Spacer(Modifier.height(12.dp))
            CloudProgressCard(cloud)
        }

        // Linked Google Drives section
        Spacer(Modifier.height(14.dp))
        Text(
            stringResource(R.string.home_cloud_linked_drives),
            color = Am.HomeMid,
            fontSize = 12.sp,
            fontWeight = FontWeight.SemiBold,
        )
        Spacer(Modifier.height(8.dp))
        if (cloud.drives.isEmpty()) {
            SheetInfoCard(
                HomeIcons.Cloud,
                stringResource(R.string.home_cloud_no_drives_title),
                stringResource(R.string.home_cloud_no_drives_body),
            )
        } else {
            Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
                cloud.drives.forEach { drive ->
                    LinkedDriveCard(
                        drive = drive,
                        enabled = !isBusy,
                        onSetDefault = { onSetDefaultDrive(drive.driveId) },
                        onUnlink = { confirmUnlinkDrive = drive },
                    )
                }
            }
        }

        // + Add Google Drive CTA
        Spacer(Modifier.height(12.dp))
        AccentPill(
            text = stringResource(if (cloud.isLinkingDrive) R.string.home_cloud_linking_drive else R.string.home_cloud_add_drive),
            modifier = Modifier.fillMaxWidth(),
            enabled = !cloud.isLinkingDrive && !isBusy,
            primary = cloud.drives.isEmpty(),
            fill = if (cloud.drives.isEmpty()) Am.Accent else Am.Card,
            ink = if (cloud.drives.isEmpty()) Am.OnAccent else Am.Navy,
            onClick = { if (!cloud.isLinkingDrive && !isBusy) onLinkDrive() },
        )

        // Primary Actions: Backup Now & Restore from Drive
        if (cloud.drives.isNotEmpty()) {
            Spacer(Modifier.height(10.dp))
            Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(10.dp)) {
                AccentPill(
                    text = stringResource(
                        when {
                            cloud.isRestoring -> R.string.home_cloud_restoring
                            cloud.phase == CloudSyncPhase.Syncing -> R.string.home_cloud_backing_up
                            else -> R.string.home_cloud_backup_now
                        },
                    ),
                    modifier = Modifier.weight(1f),
                    enabled = !isBusy,
                    primary = true,
                    onClick = onSync,
                )
                AccentPill(
                    text = stringResource(R.string.home_cloud_restore_from_drive),
                    modifier = Modifier.weight(1f),
                    enabled = !isBusy && !cloud.isScanningBackups,
                    primary = false,
                    fill = Am.Card,
                    ink = Am.Navy,
                    onClick = {
                        restoreExpanded = !restoreExpanded
                        if (restoreExpanded) {
                            val targetId = selectedRestoreDriveId ?: cloud.defaultDrive?.driveId
                            selectedRestoreDriveId = targetId
                            onScanBackups(targetId)
                        }
                    },
                )
            }
        }

        // Expandable Remote Backup & Restore Browser
        if (restoreExpanded && cloud.drives.isNotEmpty()) {
            Spacer(Modifier.height(12.dp))
            CloudRestoreSection(
                cloud = cloud,
                selectedDriveId = selectedRestoreDriveId ?: cloud.defaultDrive?.driveId.orEmpty(),
                isBusy = isBusy,
                onSelectDrive = { id ->
                    selectedRestoreDriveId = id
                    onScanBackups(id)
                },
                onRestoreProject = onRestoreProject,
                onRestoreAll = onRestoreAll,
            )
        }

        // Sync Settings Toggles
        Spacer(Modifier.height(16.dp))
        Text(
            stringResource(R.string.home_cloud_settings_section),
            color = Am.HomeMid,
            fontSize = 12.sp,
            fontWeight = FontWeight.SemiBold,
        )
        Spacer(Modifier.height(6.dp))
        Column(
            Modifier
                .fillMaxWidth()
                .clip(RoundedCornerShape(14.dp))
                .background(Am.Card)
                .border(1.dp, Am.HomeLine, RoundedCornerShape(14.dp))
                .padding(vertical = 4.dp),
        ) {
            CloudSettingSwitchRow(
                title = stringResource(R.string.home_cloud_setting_auto_backup),
                subtitle = stringResource(R.string.home_cloud_setting_auto_backup_desc),
                checked = cloud.settings.autoBackupEnabled,
                enabled = cloud.drives.isNotEmpty() && !isBusy,
                onChange = { onUpdateSettings(cloud.settings.copy(autoBackupEnabled = it)) },
            )
            CloudSettingSwitchRow(
                title = stringResource(R.string.home_cloud_setting_wifi_only),
                subtitle = stringResource(R.string.home_cloud_setting_wifi_only_desc),
                checked = cloud.settings.wifiOnly,
                enabled = !isBusy,
                onChange = { onUpdateSettings(cloud.settings.copy(wifiOnly = it)) },
            )
            CloudSettingSwitchRow(
                title = stringResource(R.string.home_cloud_setting_heavy_media),
                subtitle = stringResource(R.string.home_cloud_setting_heavy_media_desc),
                checked = cloud.settings.includeHeavyMedia,
                enabled = !isBusy,
                onChange = { onUpdateSettings(cloud.settings.copy(includeHeavyMedia = it)) },
            )
        }
    }

    confirmUnlinkDrive?.let { target ->
        AppDialog(
            onDismissRequest = { confirmUnlinkDrive = null },
            title = { Text(stringResource(R.string.home_cloud_unlink_confirm_title), color = Am.Navy) },
            text = {
                Text(
                    stringResource(R.string.home_cloud_unlink_confirm_body, target.email.ifBlank { target.displayName }),
                    color = Am.HomeMid,
                    fontSize = 14.sp,
                    lineHeight = 20.sp,
                )
            },
            dismissButton = {
                DialogPill(stringResource(R.string.cancel), primary = false) { confirmUnlinkDrive = null }
            },
            confirmButton = {
                DialogPill(stringResource(R.string.home_cloud_unlink)) {
                    confirmUnlinkDrive = null
                    onUnlinkDrive(target.driveId)
                }
            },
            containerColor = Am.Card,
        )
    }
}

@Composable
private fun CloudNoticeBanner(
    title: String?,
    body: String,
    isError: Boolean,
    isSetup: Boolean,
    onDismiss: () -> Unit,
) {
    val borderTint = when {
        isError -> Am.Warning.copy(alpha = 0.6f)
        isSetup -> Am.Gold.copy(alpha = 0.65f)
        else -> Am.Accent.copy(alpha = 0.55f)
    }
    Row(
        Modifier
            .fillMaxWidth()
            .clip(RoundedCornerShape(12.dp))
            .background(Am.Card)
            .border(1.dp, borderTint, RoundedCornerShape(12.dp))
            .padding(horizontal = 12.dp, vertical = 10.dp),
        verticalAlignment = Alignment.Top,
    ) {
        Column(Modifier.weight(1f)) {
            if (title != null) {
                Text(title, color = Am.Navy, fontSize = 13.sp, fontWeight = FontWeight.SemiBold)
                Spacer(Modifier.height(2.dp))
            }
            Text(body, color = Am.HomeMid, fontSize = 12.sp, lineHeight = 17.sp)
        }
        Spacer(Modifier.width(8.dp))
        Text(
            stringResource(R.string.home_account_dismiss),
            color = Am.HomeAccent,
            fontSize = 12.sp,
            fontWeight = FontWeight.SemiBold,
            modifier = Modifier.clip(RoundedCornerShape(6.dp)).clickable(onClick = onDismiss).padding(horizontal = 6.dp, vertical = 3.dp),
        )
    }
}

@Composable
private fun CloudProgressCard(cloud: CloudSyncData) {
    val title = if (cloud.isRestoring) {
        stringResource(R.string.home_cloud_restoring)
    } else if (cloud.totalFiles > 0) {
        stringResource(R.string.home_cloud_strip_syncing_progress, cloud.currentFileIndex, cloud.totalFiles)
    } else {
        stringResource(R.string.home_cloud_backing_up)
    }
    Column(
        Modifier
            .fillMaxWidth()
            .clip(RoundedCornerShape(12.dp))
            .background(Am.Card)
            .border(1.dp, Am.Cool.copy(alpha = 0.5f), RoundedCornerShape(12.dp))
            .padding(12.dp),
        verticalArrangement = Arrangement.spacedBy(6.dp),
    ) {
        Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
            Text(title, Modifier.weight(1f), color = Am.Navy, fontSize = 13.sp, fontWeight = FontWeight.SemiBold, maxLines = 1)
            cloud.currentItemLabel?.let { item ->
                Text(item, color = Am.HomeDim, fontSize = 11.sp, maxLines = 1, overflow = TextOverflow.Ellipsis, modifier = Modifier.widthIn(max = 150.dp))
            }
        }
        Box(
            Modifier
                .fillMaxWidth()
                .height(6.dp)
                .clip(CircleShape)
                .background(Am.HomePanel),
        ) {
            Box(
                Modifier
                    .fillMaxHeight()
                    .fillMaxWidth(cloud.progressFraction.coerceIn(0.05f, 1f))
                    .clip(CircleShape)
                    .background(Am.Cool),
            )
        }
    }
}

@Composable
private fun LinkedDriveCard(
    drive: CloudDriveSummary,
    enabled: Boolean,
    onSetDefault: () -> Unit,
    onUnlink: () -> Unit,
) {
    val usageFraction = if (drive.storageLimitBytes > 0L) {
        (drive.storageUsedBytes.toFloat() / drive.storageLimitBytes.toFloat()).coerceIn(0f, 1f)
    } else {
        0f
    }
    val syncedLabel = drive.lastSyncedAtMs?.let { ts ->
        val rel = formatRelativeTime(ts)
        if (rel.isNotEmpty()) stringResource(R.string.home_cloud_last_synced, rel) else null
    } ?: stringResource(R.string.home_cloud_never_synced)

    Column(
        Modifier
            .fillMaxWidth()
            .clip(RoundedCornerShape(14.dp))
            .background(Am.Card)
            .border(1.dp, if (drive.isDefault) Am.Accent.copy(alpha = 0.6f) else Am.HomeLine, RoundedCornerShape(14.dp))
            .padding(12.dp),
        verticalArrangement = Arrangement.spacedBy(8.dp),
    ) {
        Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
            Box(Modifier.size(34.dp).background(Am.HomePanel, CircleShape), contentAlignment = Alignment.Center) {
                Icon(HomeIcons.Cloud, null, Modifier.size(18.dp), tint = if (drive.isDefault) Am.Accent else Am.Navy)
            }
            Spacer(Modifier.width(10.dp))
            Column(Modifier.weight(1f)) {
                Text(
                    drive.email.ifBlank { drive.displayName },
                    color = Am.Navy,
                    fontSize = 14.sp,
                    fontWeight = FontWeight.SemiBold,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis,
                )
                Text(syncedLabel, color = Am.HomeDim, fontSize = 11.sp, maxLines = 1, overflow = TextOverflow.Ellipsis)
            }
            Spacer(Modifier.width(8.dp))
            if (drive.isDefault) {
                Box(
                    Modifier
                        .clip(CircleShape)
                        .background(Am.Accent.copy(alpha = 0.16f))
                        .padding(horizontal = 9.dp, vertical = 4.dp),
                ) {
                    Text(
                        stringResource(R.string.home_cloud_default_badge),
                        color = Am.HomeAccent,
                        fontSize = 11.sp,
                        fontWeight = FontWeight.SemiBold,
                    )
                }
            } else {
                Box(
                    Modifier
                        .clip(CircleShape)
                        .background(Am.HomePanel)
                        .border(1.dp, Am.HomeLine, CircleShape)
                        .clickable(enabled = enabled, role = Role.Button, onClick = onSetDefault)
                        .padding(horizontal = 9.dp, vertical = 4.dp),
                ) {
                    Text(
                        stringResource(R.string.home_cloud_set_default),
                        color = Am.Navy,
                        fontSize = 11.sp,
                        fontWeight = FontWeight.Medium,
                    )
                }
            }
        }

        // Storage usage bar
        Column(verticalArrangement = Arrangement.spacedBy(4.dp)) {
            Box(
                Modifier
                    .fillMaxWidth()
                    .height(6.dp)
                    .clip(CircleShape)
                    .background(Am.HomePanel),
            ) {
                if (drive.storageLimitBytes > 0L) {
                    Box(
                        Modifier
                            .fillMaxHeight()
                            .fillMaxWidth(usageFraction.coerceAtLeast(0.02f))
                            .clip(CircleShape)
                            .background(if (usageFraction >= 0.9f) Am.Warning else Am.Accent),
                    )
                }
            }
            Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
                Text(
                    if (drive.storageLimitBytes > 0L) {
                        stringResource(
                            R.string.home_cloud_storage_usage,
                            formatBytes(drive.storageUsedBytes),
                            formatBytes(drive.storageLimitBytes),
                            formatBytes(drive.storageAvailableBytes),
                        )
                    } else {
                        stringResource(R.string.home_cloud_storage_unknown)
                    },
                    Modifier.weight(1f),
                    color = Am.HomeDim,
                    fontSize = 11.sp,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis,
                )
                Spacer(Modifier.width(8.dp))
                Text(
                    stringResource(R.string.home_cloud_unlink),
                    color = Am.Warning,
                    fontSize = 11.sp,
                    fontWeight = FontWeight.SemiBold,
                    modifier = Modifier
                        .alpha(if (enabled) 1f else 0.4f)
                        .clip(RoundedCornerShape(6.dp))
                        .clickable(enabled = enabled, role = Role.Button, onClick = onUnlink)
                        .padding(horizontal = 6.dp, vertical = 2.dp),
                )
            }
        }
    }
}

@Composable
private fun CloudRestoreSection(
    cloud: CloudSyncData,
    selectedDriveId: String,
    isBusy: Boolean,
    onSelectDrive: (String) -> Unit,
    onRestoreProject: (String, String) -> Unit,
    onRestoreAll: (String) -> Unit,
) {
    Column(
        Modifier
            .fillMaxWidth()
            .clip(RoundedCornerShape(14.dp))
            .background(Am.Card)
            .border(1.dp, Am.HomeLine, RoundedCornerShape(14.dp))
            .padding(12.dp),
        verticalArrangement = Arrangement.spacedBy(10.dp),
    ) {
        if (cloud.drives.size > 1) {
            Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                cloud.drives.forEach { drive ->
                    val chosen = drive.driveId == selectedDriveId
                    Box(
                        Modifier
                            .weight(1f)
                            .clip(CircleShape)
                            .background(if (chosen) Am.Accent.copy(alpha = 0.16f) else Am.HomePanel)
                            .border(1.dp, if (chosen) Am.Accent else Am.HomeLine, CircleShape)
                            .clickable(enabled = !isBusy && !cloud.isScanningBackups, role = Role.Button) { onSelectDrive(drive.driveId) }
                            .padding(horizontal = 10.dp, vertical = 6.dp),
                        contentAlignment = Alignment.Center,
                    ) {
                        Text(
                            drive.email.ifBlank { drive.displayName },
                            color = if (chosen) Am.HomeAccent else Am.Navy,
                            fontSize = 11.sp,
                            fontWeight = FontWeight.SemiBold,
                            maxLines = 1,
                            overflow = TextOverflow.Ellipsis,
                        )
                    }
                }
            }
        }

        val catalog = cloud.remoteCatalog?.takeIf { it.driveId == selectedDriveId }
        when {
            cloud.isScanningBackups -> {
                Text(stringResource(R.string.home_cloud_scanning), color = Am.HomeMid, fontSize = 12.sp)
            }
            catalog == null -> {
                Text(stringResource(R.string.home_cloud_scanning), color = Am.HomeDim, fontSize = 12.sp)
            }
            catalog.projects.isEmpty() && catalog.presetsCount == 0 && catalog.fontsCount == 0 -> {
                Text(stringResource(R.string.home_cloud_remote_empty), color = Am.HomeDim, fontSize = 12.sp)
            }
            else -> {
                Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
                    Text(
                        stringResource(
                            R.string.home_cloud_remote_summary,
                            catalog.projects.size,
                            catalog.presetsCount,
                            catalog.fontsCount,
                        ),
                        Modifier.weight(1f),
                        color = Am.HomeMid,
                        fontSize = 12.sp,
                        fontWeight = FontWeight.SemiBold,
                    )
                    Box(
                        Modifier
                            .clip(CircleShape)
                            .background(Am.Accent)
                            .clickable(enabled = !isBusy, role = Role.Button) { onRestoreAll(catalog.driveId) }
                            .padding(horizontal = 12.dp, vertical = 6.dp),
                    ) {
                        Text(
                            stringResource(R.string.home_cloud_restore_all),
                            color = Am.OnAccent,
                            fontSize = 11.sp,
                            fontWeight = FontWeight.SemiBold,
                        )
                    }
                }

                Column(verticalArrangement = Arrangement.spacedBy(6.dp)) {
                    catalog.projects.forEach { project ->
                        RemoteProjectRow(
                            project = project,
                            enabled = !isBusy,
                            onRestore = { onRestoreProject(catalog.driveId, project.id) },
                        )
                    }
                }
            }
        }
    }
}

@Composable
private fun RemoteProjectRow(
    project: RemoteBackupProject,
    enabled: Boolean,
    onRestore: () -> Unit,
) {
    val statusLabel = stringResource(
        when (project.status) {
            RemoteProjectStatus.CloudOnly -> R.string.home_cloud_status_cloud_only
            RemoteProjectStatus.NewerOnCloud -> R.string.home_cloud_status_newer
            RemoteProjectStatus.UpToDate -> R.string.home_cloud_status_uptodate
        },
    )
    val statusTint = when (project.status) {
        RemoteProjectStatus.CloudOnly -> Am.Cool
        RemoteProjectStatus.NewerOnCloud -> Am.Gold
        RemoteProjectStatus.UpToDate -> Color(0xFF22C55E)
    }
    val timeText = formatRelativeTime(project.updatedAtMs)
    val metaLine = listOfNotNull(
        timeText.takeIf { it.isNotEmpty() },
        formatBytes(project.sizeBytes),
    ).joinToString(" • ")

    Row(
        Modifier
            .fillMaxWidth()
            .clip(RoundedCornerShape(10.dp))
            .background(Am.HomePanel)
            .padding(horizontal = 10.dp, vertical = 8.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Column(Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(2.dp)) {
            Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                Text(
                    project.title,
                    color = Am.Navy,
                    fontSize = 13.sp,
                    fontWeight = FontWeight.SemiBold,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis,
                    modifier = Modifier.weight(1f, fill = false),
                )
                Box(
                    Modifier
                        .clip(CircleShape)
                        .background(statusTint.copy(alpha = 0.16f))
                        .padding(horizontal = 6.dp, vertical = 2.dp),
                ) {
                    Text(statusLabel, color = statusTint, fontSize = 9.sp, fontWeight = FontWeight.SemiBold, maxLines = 1)
                }
            }
            Text(metaLine, color = Am.HomeDim, fontSize = 11.sp, maxLines = 1)
        }
        Spacer(Modifier.width(8.dp))
        Box(
            Modifier
                .clip(CircleShape)
                .background(Am.Card)
                .border(1.dp, Am.HomeLine, CircleShape)
                .clickable(enabled = enabled, role = Role.Button, onClick = onRestore)
                .padding(horizontal = 10.dp, vertical = 5.dp),
        ) {
            Text(stringResource(R.string.home_cloud_restore_one), color = Am.Navy, fontSize = 11.sp, fontWeight = FontWeight.SemiBold)
        }
    }
}

@Composable
private fun CloudSettingSwitchRow(
    title: String,
    subtitle: String,
    checked: Boolean,
    enabled: Boolean,
    onChange: (Boolean) -> Unit,
) {
    Row(
        Modifier
            .fillMaxWidth()
            .alpha(if (enabled) 1f else 0.45f)
            .toggleable(value = checked, enabled = enabled, role = Role.Switch, onValueChange = onChange)
            .padding(horizontal = 12.dp, vertical = 8.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Column(Modifier.weight(1f)) {
            Text(title, color = Am.Navy, fontSize = 13.sp, fontWeight = FontWeight.SemiBold, maxLines = 1)
            Text(subtitle, color = Am.HomeDim, fontSize = 11.sp, lineHeight = 15.sp)
        }
        Spacer(Modifier.width(10.dp))
        ThinSwitch(
            on = checked,
            modifier = Modifier.clearAndSetSemantics {},
            enabled = enabled,
            offTrack = Am.SwitchOff,
            onTrack = Am.HomeAccent.copy(alpha = 0.5f),
            onThumb = Am.HomeAccent,
            onChange = onChange,
        )
    }
}

@Composable
internal fun NotificationsSheet(onClose: () -> Unit) {
    HostBottomSheet(stringResource(R.string.home_notifications_title), onClose) {
        SheetInfoCard(HomeIcons.Bell, stringResource(R.string.home_notifications_title), stringResource(R.string.home_notifications_empty))
    }
}

@Composable
internal fun AccountBottomSheet(
    account: AccountData,
    cloudSync: CloudSyncData = CloudSyncData(),
    onSignIn: (addAnother: Boolean) -> Unit,
    onSwitchAccount: (String) -> Unit,
    onSignOutAccount: (String) -> Unit,
    onImportLocal: (String) -> Unit,
    onClearNotice: () -> Unit,
    onOpenCloudStorage: () -> Unit,
    onOpenSettings: () -> Unit,
    onOpenDrawer: () -> Unit,
    onClose: () -> Unit,
) {
    HostBottomSheet(stringResource(R.string.home_account_title), onClose) {
        val active = account.activeAccount
        val isGuest = !account.signedIn || active == null || account.activeAccountId == LOCAL_GUEST_ACCOUNT_ID

        // 1. Active Account Header
        Row(
            Modifier
                .fillMaxWidth()
                .clip(RoundedCornerShape(14.dp))
                .background(Am.Card)
                .border(1.dp, if (!isGuest) Am.Accent.copy(alpha = 0.55f) else Am.HomeLine, RoundedCornerShape(14.dp))
                .padding(14.dp),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            AccountAvatarCircle(
                profile = active,
                signedIn = !isGuest,
                size = 44.dp,
                fontSize = 15.sp,
                iconSize = 22.dp,
            )
            Spacer(Modifier.width(12.dp))
            Column(Modifier.weight(1f)) {
                Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                    Text(
                        if (!isGuest) active.displayName else stringResource(R.string.home_account_local_workspace),
                        color = Am.Navy,
                        fontSize = 15.sp,
                        fontWeight = FontWeight.Bold,
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis,
                        modifier = Modifier.weight(1f, fill = false),
                    )
                    Box(
                        Modifier
                            .clip(CircleShape)
                            .background(if (!isGuest) Am.Accent.copy(alpha = 0.16f) else Am.HomePanel)
                            .padding(horizontal = 8.dp, vertical = 2.dp),
                    ) {
                        Text(
                            stringResource(if (!isGuest) R.string.home_account_active_badge else R.string.home_account_guest_badge),
                            color = if (!isGuest) Am.HomeAccent else Am.HomeMid,
                            fontSize = 10.sp,
                            fontWeight = FontWeight.SemiBold,
                            maxLines = 1,
                        )
                    }
                }
                Spacer(Modifier.height(3.dp))
                Text(
                    if (!isGuest && active.email != null) active.email else stringResource(R.string.home_account_local_subtitle),
                    color = Am.HomeDim,
                    fontSize = 12.sp,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis,
                )
            }
            if (!isGuest) {
                Spacer(Modifier.width(8.dp))
                Box(
                    Modifier
                        .clip(CircleShape)
                        .background(Am.HomePanel)
                        .border(1.dp, Am.HomeLine, CircleShape)
                        .clickable(role = Role.Button) { onSignOutAccount(active.id) }
                        .padding(horizontal = 10.dp, vertical = 6.dp),
                ) {
                    Text(
                        stringResource(R.string.home_account_signout),
                        color = Am.Navy,
                        fontSize = 11.sp,
                        fontWeight = FontWeight.SemiBold,
                        maxLines = 1,
                    )
                }
            }
        }

        // Setup notice / error / migration message
        val noticeText = account.setupNotice ?: account.lastError ?: account.statusMessage
        if (noticeText != null) {
            Spacer(Modifier.height(10.dp))
            val isNoticeError = account.lastError != null
            val isSetup = account.setupNotice != null
            val borderTint = when {
                isNoticeError -> Am.Warning.copy(alpha = 0.6f)
                isSetup -> Am.Gold.copy(alpha = 0.65f)
                else -> Am.Accent.copy(alpha = 0.55f)
            }
            Row(
                Modifier
                    .fillMaxWidth()
                    .clip(RoundedCornerShape(12.dp))
                    .background(Am.Card)
                    .border(1.dp, borderTint, RoundedCornerShape(12.dp))
                    .padding(horizontal = 12.dp, vertical = 10.dp),
                verticalAlignment = Alignment.Top,
            ) {
                Column(Modifier.weight(1f)) {
                    if (isSetup) {
                        Text(
                            stringResource(R.string.home_account_setup_title),
                            color = Am.Navy,
                            fontSize = 13.sp,
                            fontWeight = FontWeight.SemiBold,
                        )
                        Spacer(Modifier.height(2.dp))
                    }
                    Text(noticeText, color = Am.HomeMid, fontSize = 12.sp, lineHeight = 17.sp)
                }
                Spacer(Modifier.width(8.dp))
                Text(
                    stringResource(R.string.home_account_dismiss),
                    color = Am.HomeAccent,
                    fontSize = 12.sp,
                    fontWeight = FontWeight.SemiBold,
                    modifier = Modifier.clip(RoundedCornerShape(6.dp)).clickable(onClick = onClearNotice).padding(horizontal = 6.dp, vertical = 3.dp),
                )
            }
        }

        // 2. Switch Accounts Section
        if (account.accounts.isNotEmpty()) {
            Spacer(Modifier.height(14.dp))
            Text(
                stringResource(R.string.home_account_switch_section),
                color = Am.HomeMid,
                fontSize = 12.sp,
                fontWeight = FontWeight.SemiBold,
            )
            Spacer(Modifier.height(6.dp))
            account.accounts.forEach { profile ->
                val isCurrent = profile.id == account.activeAccountId
                Row(
                    Modifier
                        .fillMaxWidth()
                        .padding(vertical = 3.dp)
                        .clip(RoundedCornerShape(12.dp))
                        .background(Am.Card)
                        .border(1.dp, if (isCurrent) Am.Accent.copy(alpha = 0.65f) else Am.HomeLine, RoundedCornerShape(12.dp))
                        .clickable(role = Role.Button) { onSwitchAccount(profile.id); onClose() }
                        .padding(horizontal = 12.dp, vertical = 9.dp),
                    verticalAlignment = Alignment.CenterVertically,
                ) {
                    AccountAvatarCircle(
                        profile = profile,
                        signedIn = true,
                        size = 34.dp,
                        fontSize = 12.sp,
                        iconSize = 16.dp,
                    )
                    Spacer(Modifier.width(10.dp))
                    Column(Modifier.weight(1f)) {
                        Text(
                            profile.displayName,
                            color = Am.Navy,
                            fontSize = 14.sp,
                            fontWeight = FontWeight.SemiBold,
                            maxLines = 1,
                            overflow = TextOverflow.Ellipsis,
                        )
                        profile.email?.let {
                            Text(it, color = Am.HomeDim, fontSize = 12.sp, maxLines = 1, overflow = TextOverflow.Ellipsis)
                        }
                    }
                    if (isCurrent) {
                        Icon(PanelIcons.Check, null, Modifier.size(18.dp), tint = Am.Accent)
                        Spacer(Modifier.width(6.dp))
                    }
                    Box(
                        Modifier
                            .size(28.dp)
                            .clip(CircleShape)
                            .background(Am.HomePanel)
                            .clickable(role = Role.Button) { onSignOutAccount(profile.id) },
                        contentAlignment = Alignment.Center,
                    ) {
                        Icon(
                            HomeIcons.Close,
                            stringResource(R.string.home_account_signout_account, profile.displayName),
                            Modifier.size(14.dp),
                            tint = Am.HomeMid,
                        )
                    }
                }
            }
        }

        // 3. + Add Google Account / Sign In with Google CTA
        Spacer(Modifier.height(12.dp))
        AccentPill(
            text = when {
                account.isSigningIn -> stringResource(R.string.home_account_signing_in)
                account.accounts.isNotEmpty() -> stringResource(R.string.home_account_add_google)
                else -> stringResource(R.string.home_account_signin_google)
            },
            modifier = Modifier.fillMaxWidth(),
            primary = isGuest || account.accounts.isEmpty(),
            onClick = { if (!account.isSigningIn) onSignIn(true) },
        )

        // 4. Local Workspace Option + optional Guest -> Account migration
        Spacer(Modifier.height(10.dp))
        val guestActive = account.activeAccountId == LOCAL_GUEST_ACCOUNT_ID
        Row(
            Modifier
                .fillMaxWidth()
                .clip(RoundedCornerShape(12.dp))
                .background(Am.Card)
                .border(1.dp, if (guestActive) Am.Accent.copy(alpha = 0.65f) else Am.HomeLine, RoundedCornerShape(12.dp))
                .clickable(role = Role.Button) { onSwitchAccount(LOCAL_GUEST_ACCOUNT_ID); onClose() }
                .padding(horizontal = 12.dp, vertical = 10.dp),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            Box(Modifier.size(32.dp).background(Am.HomePanel, CircleShape), contentAlignment = Alignment.Center) {
                Icon(HomeIcons.User, null, Modifier.size(16.dp), tint = Am.Navy)
            }
            Spacer(Modifier.width(10.dp))
            Column(Modifier.weight(1f)) {
                Text(stringResource(R.string.home_account_use_local), color = Am.Navy, fontSize = 13.sp, fontWeight = FontWeight.SemiBold, maxLines = 1, overflow = TextOverflow.Ellipsis)
                Text(stringResource(R.string.home_account_local_desc), color = Am.HomeDim, fontSize = 11.sp, maxLines = 1, overflow = TextOverflow.Ellipsis)
            }
            if (guestActive) {
                Icon(PanelIcons.Check, null, Modifier.size(18.dp), tint = Am.Accent)
            }
        }

        if (account.canImportLocalToActive && active != null && !isGuest) {
            Spacer(Modifier.height(8.dp))
            Row(
                Modifier
                    .fillMaxWidth()
                    .clip(RoundedCornerShape(12.dp))
                    .background(Am.Accent.copy(alpha = 0.12f))
                    .border(1.dp, Am.Accent.copy(alpha = 0.4f), RoundedCornerShape(12.dp))
                    .clickable(role = Role.Button) { onImportLocal(active.id) }
                    .padding(horizontal = 12.dp, vertical = 10.dp),
                verticalAlignment = Alignment.CenterVertically,
            ) {
                Icon(HomeIcons.Folder, null, Modifier.size(17.dp), tint = Am.HomeAccent)
                Spacer(Modifier.width(10.dp))
                Text(
                    stringResource(R.string.home_account_copy_local),
                    color = Am.HomeAccent,
                    fontSize = 13.sp,
                    fontWeight = FontWeight.SemiBold,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis,
                )
            }
        }

        // 5. Decoupled Cloud Storage Entry Row
        Spacer(Modifier.height(10.dp))
        Row(
            Modifier
                .fillMaxWidth()
                .clip(RoundedCornerShape(12.dp))
                .background(Am.Card)
                .border(1.dp, Am.HomeLine, RoundedCornerShape(12.dp))
                .clickable(role = Role.Button) { onClose(); onOpenCloudStorage() }
                .padding(horizontal = 12.dp, vertical = 10.dp),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            Box(Modifier.size(32.dp).background(Am.HomePanel, CircleShape), contentAlignment = Alignment.Center) {
                Icon(HomeIcons.Cloud, null, Modifier.size(16.dp), tint = Am.Navy)
            }
            Spacer(Modifier.width(10.dp))
            Column(Modifier.weight(1f)) {
                Text(stringResource(R.string.home_account_cloud_title), color = Am.Navy, fontSize = 13.sp, fontWeight = FontWeight.SemiBold, maxLines = 1, overflow = TextOverflow.Ellipsis)
                val cloudSubtitle = if (cloudSync.drives.isNotEmpty()) {
                    val drivesText = pluralStringResource(R.plurals.home_cloud_drives_count, cloudSync.drives.size, cloudSync.drives.size)
                    val modeText = stringResource(if (cloudSync.settings.autoBackupEnabled) R.string.home_cloud_mode_auto else R.string.home_cloud_mode_manual)
                    stringResource(R.string.home_account_cloud_connected, modeText, drivesText)
                } else {
                    stringResource(R.string.home_account_cloud_subtitle)
                }
                Text(cloudSubtitle, color = Am.HomeDim, fontSize = 11.sp, maxLines = 1, overflow = TextOverflow.Ellipsis)
            }
            Icon(HomeIcons.ChevronRight, null, Modifier.size(16.dp), tint = Am.HomeDim)
        }

        // 6. Quick Links
        Spacer(Modifier.height(10.dp))
        Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(10.dp)) {
            SheetActionTile(ChromeIcons.Gear, stringResource(R.string.home_account_settings), Modifier.weight(1f)) {
                onClose()
                onOpenSettings()
            }
            SheetActionTile(HomeIcons.Menu, stringResource(R.string.home_account_drawer), Modifier.weight(1f)) {
                onClose()
                onOpenDrawer()
            }
        }
    }
}

@Composable
private fun SheetInfoCard(icon: ImageVector, heading: String, body: String) {
    Row(
        Modifier.fillMaxWidth().clip(RoundedCornerShape(14.dp)).background(Am.Card).border(1.dp, Am.HomeLine, RoundedCornerShape(14.dp)).padding(14.dp),
        verticalAlignment = Alignment.Top,
    ) {
        Box(Modifier.size(40.dp).background(Am.HomePanel, CircleShape), contentAlignment = Alignment.Center) {
            Icon(icon, null, Modifier.size(20.dp), tint = Am.Accent)
        }
        Spacer(Modifier.width(12.dp))
        Column(Modifier.weight(1f)) {
            Text(heading, color = Am.Navy, fontSize = 15.sp, fontWeight = FontWeight.SemiBold)
            Spacer(Modifier.height(4.dp))
            Text(body, color = Am.HomeDim, fontSize = 13.sp, lineHeight = 18.sp)
        }
    }
}

@Composable
private fun SheetActionTile(icon: ImageVector, label: String, modifier: Modifier = Modifier, onClick: () -> Unit) {
    Row(
        modifier.heightIn(min = 46.dp).clip(RoundedCornerShape(12.dp)).background(Am.Card).border(1.dp, Am.HomeLine, RoundedCornerShape(12.dp))
            .clickable(role = Role.Button, onClick = onClick).padding(horizontal = 12.dp, vertical = 10.dp),
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.Center,
    ) {
        Icon(icon, null, Modifier.size(17.dp), tint = Am.Navy)
        Spacer(Modifier.width(7.dp))
        Text(label, color = Am.Navy, fontSize = 13.sp, fontWeight = FontWeight.Medium, maxLines = 1, overflow = TextOverflow.Ellipsis)
    }
}
