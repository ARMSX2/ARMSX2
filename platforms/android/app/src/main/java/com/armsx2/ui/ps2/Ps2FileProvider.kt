package com.armsx2.ui.ps2

import androidx.core.content.FileProvider

/**
 * Serves the files picked in PS2 Mode's own file browser to the app's import code (see Ps2Picker).
 * Its own class so it stands beside the updater's FileProvider, which the GitHub build declares.
 */
class Ps2FileProvider : FileProvider()
