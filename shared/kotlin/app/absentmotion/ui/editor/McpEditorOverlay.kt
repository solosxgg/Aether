package app.absentmotion.ui.editor

import androidx.compose.animation.AnimatedVisibility
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Icon
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import app.absentmotion.R
import app.absentmotion.ai.LocalAiCopilot
import app.absentmotion.ui.home.HomeIcons
import app.absentmotion.ui.home.LocalMcpStatusProvider
import app.absentmotion.ui.home.McpConnectionPhase
import app.absentmotion.ui.theme.Am

@Composable
internal fun McpEditorOverlay(
    modifier: Modifier = Modifier,
    onOpenAiCopilot: (() -> Unit)? = null,
) {
    val provider = LocalMcpStatusProvider.current ?: return
    val hasAiCopilot = LocalAiCopilot.current != null && onOpenAiCopilot != null
    val status by provider.status.collectAsState()
    if (status.phase != McpConnectionPhase.Connected && status.phase != McpConnectionPhase.Listening) {
        return
    }
    var expanded by remember { mutableStateOf(false) }
    val liveGreen = Color(0xFF22C55E)
    val dotColor = if (status.phase == McpConnectionPhase.Connected) liveGreen else Am.Gold
    val title = if (status.phase == McpConnectionPhase.Connected) {
        stringResource(R.string.mcp_overlay_paired_live)
    } else {
        stringResource(R.string.mcp_overlay_listening)
    }

    Column(
        modifier
            .widthIn(max = 310.dp)
            .clip(RoundedCornerShape(14.dp))
            .background(Am.Field.copy(alpha = 0.94f))
            .border(1.dp, dotColor.copy(alpha = 0.45f), RoundedCornerShape(14.dp))
            .padding(horizontal = 10.dp, vertical = 7.dp),
    ) {
        Row(
            Modifier
                .clip(RoundedCornerShape(8.dp))
                .clickable(role = Role.Button) { expanded = !expanded },
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(7.dp),
        ) {
            Box(Modifier.size(7.dp).background(dotColor, CircleShape))
            Icon(HomeIcons.McpLink, null, Modifier.size(14.dp), tint = Am.OnDark)
            Column(Modifier.weight(1f, fill = false)) {
                Text(
                    title,
                    color = Am.OnDark,
                    fontSize = 11.sp,
                    fontWeight = FontWeight.SemiBold,
                    maxLines = 1,
                )
                status.lastActionSummary?.let { ticker ->
                    Text(
                        ticker,
                        color = Am.OnDarkDim,
                        fontSize = 10.sp,
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis,
                    )
                }
            }
            Icon(
                if (expanded) HomeIcons.ChevronUp else HomeIcons.ChevronDown,
                null,
                Modifier.size(14.dp),
                tint = Am.OnDarkDim,
            )
        }

        AnimatedVisibility(visible = expanded) {
            Column(Modifier.padding(top = 8.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
                val recent = status.activityLog.take(4)
                if (recent.isNotEmpty()) {
                    Column(
                        Modifier
                            .fillMaxWidth()
                            .clip(RoundedCornerShape(8.dp))
                            .background(Color.Black.copy(alpha = 0.25f))
                            .padding(horizontal = 8.dp, vertical = 6.dp),
                        verticalArrangement = Arrangement.spacedBy(3.dp),
                    ) {
                        for (entry in recent) {
                            Text(
                                "• ${entry.summary}",
                                color = if (entry.success) Am.OnDarkDim else Am.Warning,
                                fontSize = 10.sp,
                                maxLines = 1,
                                overflow = TextOverflow.Ellipsis,
                            )
                        }
                    }
                }
                Row(
                    Modifier.fillMaxWidth(),
                    horizontalArrangement = Arrangement.spacedBy(6.dp),
                    verticalAlignment = Alignment.CenterVertically,
                ) {
                    if (hasAiCopilot) {
                        OverlayChip(
                            label = "✨ ${stringResource(R.string.ai_copilot_pill_label)}",
                            bg = Am.Cool.copy(alpha = 0.22f),
                            fg = Am.OnDark,
                            modifier = Modifier.weight(1f),
                            onClick = {
                                expanded = false
                                onOpenAiCopilot?.invoke()
                            },
                        )
                    }
                    if (status.canUndoLastBatch) {
                        OverlayChip(
                            label = stringResource(R.string.mcp_undo_batch),
                            bg = Am.Accent.copy(alpha = 0.22f),
                            fg = Am.OnDark,
                            modifier = Modifier.weight(1f),
                            onClick = { provider.undoLastBatch() },
                        )
                    }
                    OverlayChip(
                        label = stringResource(R.string.home_mcp_disconnect),
                        bg = Am.Warning.copy(alpha = 0.20f),
                        fg = Am.OnDark,
                        modifier = Modifier.weight(1f),
                        onClick = {
                            expanded = false
                            provider.disconnect()
                        },
                    )
                }
                Spacer(Modifier.height(1.dp))
            }
        }
    }
}

@Composable
private fun OverlayChip(
    label: String,
    bg: Color,
    fg: Color,
    modifier: Modifier = Modifier,
    onClick: () -> Unit,
) {
    Box(
        modifier
            .clip(RoundedCornerShape(8.dp))
            .background(bg)
            .clickable(role = Role.Button, onClick = onClick)
            .padding(horizontal = 8.dp, vertical = 5.dp),
        contentAlignment = Alignment.Center,
    ) {
        Text(
            label,
            color = fg,
            fontSize = 11.sp,
            fontWeight = FontWeight.SemiBold,
            maxLines = 1,
            overflow = TextOverflow.Ellipsis,
        )
    }
}
