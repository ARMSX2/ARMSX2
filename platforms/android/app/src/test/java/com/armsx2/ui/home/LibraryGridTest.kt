// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.ui.home

import androidx.compose.foundation.lazy.grid.LazyGridItemInfo
import androidx.compose.foundation.lazy.grid.LazyGridLayoutInfo
import androidx.compose.ui.unit.IntOffset
import androidx.compose.ui.unit.IntSize
import com.armsx2.ui.home.LibraryItem.CategoryFilter
import com.armsx2.ui.home.LibraryItem.Divider
import com.armsx2.ui.home.LibraryItem.Recents
import com.armsx2.ui.home.LibraryItem.Search
import com.armsx2.ui.home.LibraryItem.Toolbar
import java.lang.reflect.Proxy
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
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
        assertEquals(listOf(Toolbar, Recents), grid(LibraryLayout.List, categories = listOf(racing), loaded = false).aboveGames)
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

    /** Down through the library and back up, scrolling to the selected game only when the grid does not show it. */
    @Test fun theSelectedGameIsNeverCutByTheScreenOrTheToolbar() {
        // List and Grid view's rows; the toolbar at the top, at the bottom, and there with the search.
        for (rowHeight in listOf(89, 189)) for (screen in listOf(411, 548)) for (bottom in listOf(16, 84, 148)) {
            val rows = Rows(count = 13, rowHeight, screen, top = if (bottom == 16) 0 else 8, bottom)
            for (row in (0..12) + (11 downTo 0)) {
                if (!rows.layoutInfo().shows(row)) rows.scrollTo(row)
                val edges = rows.onScreen(row)
                assertTrue(
                    "row $row of $rowHeight is at $edges, the screen ends at $screen and $bottom of it is covered",
                    edges.first >= 0 && edges.last <= screen - bottom,
                )
            }
        }
    }

    @Test fun aGameInSightDoesNotMoveTheView() {
        val rows = Rows(count = 13, height = 89, screen = 548, top = 8, bottom = 84)
        // Four rows fit above the toolbar and the fifth is partly behind it.
        assertEquals(listOf(0, 1, 2, 3), (0..12).filter { rows.layoutInfo().shows(it) })
        rows.scrollTo(6)
        assertEquals(listOf(6, 7, 8, 9), (0..12).filter { rows.layoutInfo().shows(it) })
        // The end of the list, where the last row stops at the toolbar.
        rows.scrollTo(12)
        assertEquals(listOf(9, 10, 11, 12), (0..12).filter { rows.layoutInfo().shows(it) })
    }

    @Test fun noGameShowsBeforeTheGridIsLaidOut() {
        assertFalse(Rows(count = 0, height = 89, screen = 548, top = 8, bottom = 84).layoutInfo().shows(0))
    }

    /** Rows of one game each, laid out as LazyVerticalGrid does it, in a [screen] whose [top] and [bottom] are the
     *  grid's padding. */
    private class Rows(val count: Int, val height: Int, val screen: Int, val top: Int, val bottom: Int) {
        private val gap = 12
        private val room = screen - top - bottom
        private var scrolled = 0

        /** To the top of [row], or as far as the rows go. */
        fun scrollTo(row: Int) {
            scrolled = minOf(row * (height + gap), count * (height + gap) - gap - room).coerceAtLeast(0)
        }

        private fun offset(row: Int) = row * (height + gap) - scrolled

        /** The upper and lower edge of [row]. */
        fun onScreen(row: Int) = top + offset(row)..top + offset(row) + height

        /** A row is laid out while it, or the gap below it, is in the grid or its padding. */
        fun layoutInfo(): LazyGridLayoutInfo = stub(
            "visibleItemsInfo" to (0 until count).filter { offset(it) + height + gap > -top && offset(it) < room + bottom }.map {
                stub<LazyGridItemInfo>(
                    "index" to it,
                    "offset" to IntOffset(0, offset(it)).packedValue,
                    "size" to IntSize(400, height).packedValue,
                )
            },
            "viewportStartOffset" to -top,
            "viewportEndOffset" to room + bottom,
            "beforeContentPadding" to top,
            "afterContentPadding" to bottom,
        )
    }
}

/** One of Compose's layout descriptions, which only Compose can implement, with these [properties]. */
private inline fun <reified T> stub(vararg properties: Pair<String, Any>): T {
    val values = properties.toMap()
    return Proxy.newProxyInstance(T::class.java.classLoader, arrayOf(T::class.java)) { _, method, _ ->
        // The getter of an offset or a size has a suffix after its name and returns the packed value.
        values.getValue(method.name.removePrefix("get").substringBefore('-').replaceFirstChar(Char::lowercase))
    } as T
}
