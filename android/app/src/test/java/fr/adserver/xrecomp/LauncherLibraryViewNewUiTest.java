package fr.adserver.xrecomp;

import org.junit.Before;

/** The same checks with the new interface, the default, in its grid view: favourites, sorting, filters and search. */
public class LauncherLibraryViewNewUiTest extends LauncherLibraryViewTest {
    @Before
    public void newInterface() {
        TestSupport.newUiGrid();
    }
}
