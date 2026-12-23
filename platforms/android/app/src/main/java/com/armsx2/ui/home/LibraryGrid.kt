// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.ui.home

import androidx.compose.foundation.lazy.grid.LazyGridLayoutInfo
import com.armsx2.GameInfo

/** Something the library draws above its games, across the whole width. */
internal sealed interface LibraryItem {
    data object Toolbar : LibraryItem
    /** The search text, while there is one. */
    data object Search : LibraryItem
    /** List view's choice of one category. */
    data object CategoryFilter : LibraryItem
    data object Recents : LibraryItem
    /** Grid and Shelf view's section for one category. */
    class Category(val name: String, val games: List<GameInfo>) : LibraryItem
    /** The line between Recently Played and the games. */
    data object Divider : LibraryItem
}

/**
 * What the library's grid holds: the items [aboveGames], in the order they are drawn, then an item for each game, or in
 * Shelf view for each shelf of [perShelf] games.
 *
 * [recents] and [games] say whether there are any to show, [hasCategories] whether the player has made any category.
 * [categories] gives those with games in them.
 */
internal class LibraryGrid(
    private val layout: LibraryLayout,
    private val perShelf: Int,
    loaded: Boolean,
    query: String,
    toolbarAtBottom: Boolean,
    recents: Boolean,
    games: Boolean,
    hasCategories: Boolean,
    categories: () -> List<LibraryItem.Category>,
) {
    val aboveGames: List<LibraryItem> = buildList {
        // At the bottom, both are pinned over the grid instead.
        if (!toolbarAtBottom) {
            add(LibraryItem.Toolbar)
            if (loaded && query.isNotEmpty()) add(LibraryItem.Search)
        }
        // Sections stacked in a one-column list would only make a longer list, so List view narrows it instead.
        if (loaded && layout == LibraryLayout.List && hasCategories) add(LibraryItem.CategoryFilter)
        if (recents) add(LibraryItem.Recents)
        // A search shows its matches, not the matches sorted into sections.
        if (loaded && layout != LibraryLayout.List && query.isBlank()) addAll(categories())
        if (loaded && recents && games) add(LibraryItem.Divider)
    }

    /** The place in the grid of the item that holds the game at [index]. */
    fun itemOfGame(index: Int): Int =
        aboveGames.size + if (layout == LibraryLayout.Shelf) index / perShelf else index

    /** How many games Up and Down step over. [gridColumns] is the grid's own column count, 0 before it is first laid
     *  out; Shelf view is one column of shelves. */
    fun gamesPerRow(gridColumns: Int): Int =
        if (layout == LibraryLayout.Shelf) perShelf else gridColumns.coerceAtLeast(1)
}

/**
 * Whether all of the item at [index] is in sight. The grid also lays out what is only in its padding, and at the bottom
 * that is behind the pinned toolbar and search.
 */
internal fun LazyGridLayoutInfo.shows(index: Int): Boolean {
    val item = visibleItemsInfo.find { it.index == index } ?: return false
    return item.offset.y >= 0 && item.offset.y + item.size.height <= viewportEndOffset - afterContentPadding
}
