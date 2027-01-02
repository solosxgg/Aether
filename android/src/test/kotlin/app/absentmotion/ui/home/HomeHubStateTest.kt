package app.absentmotion.ui.home

import app.absentmotion.library.LOCAL_GUEST_ACCOUNT_ID
import app.absentmotion.library.ProjectInfo
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import java.util.Locale

class HomeHubStateTest {
    @Test fun defaultProvidersExposeCleanInitialStates() {
        val mcp = DefaultMcpStatusProvider()
        assertEquals(McpConnectionPhase.Disconnected, mcp.status.value.phase)
        assertFalse(mcp.status.value.phase.isRunning)
        assertTrue(McpConnectionPhase.Listening.isRunning)
        assertTrue(McpConnectionPhase.Connected.isRunning)
        mcp.setLanMode(true)
        assertTrue(mcp.status.value.lanMode)
        assertTrue(mcp.buildClientConfigJson().contains("Authorization"))

        val cloud = DefaultCloudSyncState()
        assertEquals(CloudSyncPhase.Disconnected, cloud.state.value.phase)
        assertFalse(cloud.state.value.settings.autoBackupEnabled)
        assertTrue(cloud.state.value.settings.wifiOnly)
        assertFalse(cloud.state.value.settings.includeHeavyMedia)

        val drive1 = CloudDriveSummary("d1", "one@gmail.com", "One", storageUsedBytes = 3_000_000_000L, storageLimitBytes = 15_000_000_000L, isDefault = false)
        val drive2 = CloudDriveSummary("d2", "two@gmail.com", "Two", storageUsedBytes = 1_000_000_000L, storageLimitBytes = 15_000_000_000L, isDefault = true)
        val cloudConnected = CloudSyncData(
            phase = CloudSyncPhase.Synced,
            drives = listOf(drive1, drive2),
        )
        assertEquals("d2", cloudConnected.defaultDrive?.driveId)
        assertEquals(14_000_000_000L, cloudConnected.defaultDrive?.storageAvailableBytes)

        val account = DefaultAccountState(
            initial = AccountData(
                signedIn = false,
                availableAccounts = listOf(AccountProfile("1", "Alex Mercer", "alex@example.com")),
            ),
        )
        assertFalse(account.state.value.signedIn)
        account.switchAccount("1")
        assertTrue(account.state.value.signedIn)
        assertEquals("AM", account.state.value.activeAccount?.initials)
        account.signOut()
        assertFalse(account.state.value.signedIn)
        assertEquals(LOCAL_GUEST_ACCOUNT_ID, account.activeAccountId.value)
        assertEquals(LOCAL_GUEST_ACCOUNT_ID, account.state.value.workspaceNamespace)
    }

    @Test fun multiAccountFallbackAndNamespaceDerivation() {
        val a = AccountProfile("sub-1", "Alice Doe", "alice@gmail.com")
        val b = AccountProfile("sub-2", "Bob Smith", "bob@gmail.com")
        val state = DefaultAccountState(
            initial = AccountData(
                activeAccountId = "sub-1",
                signedIn = true,
                activeAccount = a,
                accounts = listOf(a, b),
            ),
        )
        assertEquals("acc_sub-1", state.state.value.workspaceNamespace)
        state.signOutAccount("sub-1")
        assertEquals("sub-2", state.activeAccountId.value)
        assertTrue(state.state.value.signedIn)
        state.signOutAccount("sub-2")
        assertEquals(LOCAL_GUEST_ACCOUNT_ID, state.activeAccountId.value)
        assertFalse(state.state.value.signedIn)
    }

    @Test fun projectSortOrdersByDurationDescendingThenModified() {
        val p1 = ProjectInfo("1", "Short", 1080, 1920, 30, 3000, 100L, 1000L, null, false)
        val p2 = ProjectInfo("2", "Long", 1080, 1920, 30, 12000, 100L, 500L, null, false)
        val p3 = ProjectInfo("3", "Medium", 1080, 1920, 30, 6000, 100L, 2000L, null, false)
        val sorted = sortedProjectRows(listOf(p1, p2, p3), ProjectSort.Duration, dateHeader(Locale.ENGLISH))
            .map { (it as ListRow.Card).info.id }
        assertEquals(listOf("2", "3", "1"), sorted)
    }
}
