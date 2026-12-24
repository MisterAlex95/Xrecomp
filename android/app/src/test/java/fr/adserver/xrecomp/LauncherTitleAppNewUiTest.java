package fr.adserver.xrecomp;

import org.junit.Before;

/** The same checks with the new interface, the default, in its grid view: a game's own app. */
public class LauncherTitleAppNewUiTest extends LauncherTitleAppTest {
    @Before
    public void newInterface() {
        TestSupport.newUiGrid();
    }
}
