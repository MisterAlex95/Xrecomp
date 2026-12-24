package fr.adserver.xrecomp;

import org.junit.Before;

/** The same checks with the new interface, the default, in its grid view: covers. */
public class LauncherCoverArtNewUiTest extends LauncherCoverArtTest {
    @Before
    public void newInterface() {
        TestSupport.newUiGrid();
    }
}
