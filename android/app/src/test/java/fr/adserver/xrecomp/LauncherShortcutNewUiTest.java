package fr.adserver.xrecomp;

import org.junit.Before;

/** The same checks with the new interface, the default, in its grid view: shortcuts. */
public class LauncherShortcutNewUiTest extends LauncherShortcutTest {
    @Before
    public void newInterface() {
        TestSupport.newUiGrid();
    }
}
