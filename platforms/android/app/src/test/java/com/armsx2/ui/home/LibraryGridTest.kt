// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.ui.home

import com.armsx2.ui.home.LibraryItem.CategoryFilter
import com.armsx2.ui.home.LibraryItem.Divider
import com.armsx2.ui.home.LibraryItem.Recents
import com.armsx2.ui.home.LibraryItem.Search
import com.armsx2.ui.home.LibraryItem.Toolbar
import org.junit.Assert.assertEquals
import org.junit.Test

/** What the library draws above its games, and where a game is in the grid below it. */
class LibraryGridTest {
    private val favorites = LibraryItem.Category("Favorites", emptyList())
    private val racing = LibraryItem.Category("Racing", emptyList())

    /** A library with games, shown as the screen shows it: a search hides Recently Played. */
    private fun grid(
        layout: LibraryLayout,
        toolbarAtBottom: Boolean = false,
        query: String = "",
        recents: Boolean = query.isBlank(),
        categories: List<LibraryItem.Category> = emptyList(),
        loaded: Boolean = true,
        games: Boolean = loaded,
    ) = LibraryGrid(
        layout = layout,
        perShelf = 5,
        loaded = loaded,
        query = query,
        toolbarAtBottom = toolbarAtBottom,
        recents = recents,
        games = games,
        hasCategories = categories.isNotEmpty(),
        categories = { categories },
    )

    @Test fun gridAndShelfViewShowASectionForEachCategory() {
        for (layout in listOf(LibraryLayout.Grid, LibraryLayout.Shelf)) {
            assertEquals(
                listOf(Toolbar, Recents, favorites, racing, Divider),
                grid(layout, categories = listOf(favorites, racing)).aboveGames,
            )
            assertEquals(listOf(Toolbar, favorites), grid(layout, recents = false, categories = listOf(favorites)).aboveGames)
        }
    }

    @Test fun listViewShowsOneCategoryFilterInstead() {
        val categories = listOf(favorites, racing)
        assertEquals(listOf(Toolbar, CategoryFilter, Recents, Divider), grid(LibraryLayout.List, categories = categories).aboveGames)
        assertEquals(listOf(Toolbar, Recents, Divider), grid(LibraryLayout.List).aboveGames)
    }

    @Test fun aSearchHidesTheSections() {
        assertEquals(listOf(Toolbar, Search), grid(LibraryLayout.Grid, query = "gran", categories = listOf(racing)).aboveGames)
    }

    @Test fun aToolbarAtTheBottomIsNotInTheGridNorIsTheSearch() {
        assertEquals(listOf(Recents, Divider), grid(LibraryLayout.Grid, toolbarAtBottom = true).aboveGames)
        assertEquals(emptyList<LibraryItem>(), grid(LibraryLayout.Grid, toolbarAtBottom = true, query = "gran").aboveGames)
    }

    @Test fun nothingButTheToolbarAndRecentlyPlayedShowsBeforeTheLibraryIsLoaded() {
        val unloaded = grid(LibraryLayout.Grid, query = "", categories = listOf(racing), loaded = false)
        assertEquals(listOf(Toolbar, Recents), unloaded.aboveGames)
        assertEquals(listOf(Toolbar, Recents), grid(LibraryLayout.Grid, games = false).aboveGames)
    }

    @Test fun aGameIsAfterWhatIsAboveTheGames() {
        // Toolbar, Recently Played and the line are above.
        assertEquals(3, grid(LibraryLayout.Grid).itemOfGame(0))
        assertEquals(14, grid(LibraryLayout.Grid).itemOfGame(11))
        // The third shelf of five holds the twelfth game.
        assertEquals(5, grid(LibraryLayout.Shelf).itemOfGame(11))
        assertEquals(2, grid(LibraryLayout.Shelf, toolbarAtBottom = true).itemOfGame(4))
        assertEquals(13, grid(LibraryLayout.List, toolbarAtBottom = true).itemOfGame(11))
        assertEquals(15, grid(LibraryLayout.List, categories = listOf(racing)).itemOfGame(11))
        assertEquals(5, grid(LibraryLayout.Grid, categories = listOf(favorites, racing)).itemOfGame(0))
    }

    @Test fun aGameIsAfterWhatIsAboveTheGamesInEveryView() {
        for (layout in LibraryLayout.entries) for (atBottom in listOf(false, true)) for (query in listOf("", "gran")) {
            for (recents in listOf(false, true)) for (categories in listOf(emptyList(), listOf(favorites, racing))) {
                val grid = grid(layout, atBottom, query, recents && query.isBlank(), categories)
                val case = "$layout, toolbar at bottom $atBottom, search '$query', ${grid.aboveGames}"
                assertEquals(case, grid.aboveGames.size, grid.itemOfGame(0))
            }
        }
    }

    @Test fun upAndDownStepOverTheColumnsTheGridHas() {
        assertEquals(4, grid(LibraryLayout.Grid).gamesPerRow(4))
        assertEquals(1, grid(LibraryLayout.List).gamesPerRow(1))
        // One column of shelves, five games on each.
        assertEquals(5, grid(LibraryLayout.Shelf).gamesPerRow(1))
        // Before the grid is first laid out.
        assertEquals(1, grid(LibraryLayout.Grid).gamesPerRow(0))
    }
}
