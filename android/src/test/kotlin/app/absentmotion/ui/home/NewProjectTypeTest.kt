package app.absentmotion.ui.home

import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class NewProjectTypeTest {
    @Test fun newProjectFollowsTheVisibleLibraryTab() {
        assertFalse(newProjectIsAsset(HomePage.Home, 2))
        assertFalse(newProjectIsAsset(HomePage.Projects, 0))
        assertFalse(newProjectIsAsset(HomePage.Projects, 1))
        assertTrue(newProjectIsAsset(HomePage.Projects, 2))
        assertFalse(newProjectIsAsset(HomePage.Presets, 2))
        assertFalse(newProjectIsAsset(HomePage.Tools, 2))
    }
}
