package com.armsx2.ui.ps2

import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.produceState
import androidx.compose.ui.platform.LocalContext
import androidx.lifecycle.viewmodel.compose.viewModel
import com.armsx2.News
import com.armsx2.i18n.I18n
import com.armsx2.i18n.str
import com.armsx2.ui.about.AboutViewModel
import com.armsx2.ui.about.LicenseDocs
import com.armsx2.ui.news.NewsViewModel
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext

/**
 * What's new as PS2 Mode shows it: each release a row with its date, opening as a page of its
 * notes with their pictures, who published it and who it credits. The News screen's own view
 * model and cache.
 */
@Composable
internal fun ps2NewsNode(): Ps2Node.Folder {
    val vm: NewsViewModel = viewModel()
    val context = LocalContext.current
    val title = str("news.title")
    val loading = str("news.loading")
    val unavailable = str("news.unavailable")
    val offline = str("news.offline")
    val refresh = str("news.refresh")
    val noNotes = str("news.noNotes")
    val prerelease = str("news.prerelease")
    val contributors = str("news.contributors")

    fun page(item: News.Item): Ps2Node.Folder = Ps2Node.Folder(
        "news:${item.tag}", item.title.ifBlank { item.tag }, sub = listOf(item.tag, item.published).filter { it.isNotBlank() }.joinToString("  "),
        layout = Ps2Layout.TEXT,
    ) {
        buildList {
            val head = buildList {
                add(item.tag)
                if (item.published.isNotBlank()) add(item.published)
                if (item.authorLogin.isNotBlank()) add(item.authorLogin)
                if (item.prerelease) add(prerelease)
            }.joinToString("  ")
            add(Ps2Node.Line("news.head", head, Ps2LineStyle.DIM))
            if (item.blocks.isEmpty()) {
                if (item.notes.isNotBlank()) addAll(ps2Paragraphs("news.notes", item.notes)) else add(Ps2Node.Line("news.none", noNotes, Ps2LineStyle.DIM))
            }
            item.blocks.forEachIndexed { i, block ->
                when (block) {
                    is News.Block.Text -> addAll(ps2Paragraphs("news.text$i", block.text.replace(Regex("^#+\\s*", RegexOption.MULTILINE), "")))
                    is News.Block.Image -> add(Ps2Node.Line("news.image$i", "", Ps2LineStyle.IMAGE, Ps2Art.Image("news:${block.url}") { netPicture(context, block.url) }))
                }
            }
            if (item.credited.isNotEmpty()) {
                add(Ps2Node.Line("news.credited", contributors, Ps2LineStyle.HEADING))
                add(Ps2Node.Line("news.creditedNames", item.credited.joinToString(", ") { it.login }, Ps2LineStyle.BODY))
            }
        }
    }

    return Ps2Node.Folder("news", title, layout = Ps2Layout.ROWS, live = true, host = { LaunchedEffect(Unit) { vm.load() } }) {
        val s = vm.state.value
        buildList {
            when {
                s.loading && s.items.isEmpty() -> add(Ps2Node.Line("news.loading", loading, Ps2LineStyle.DIM))
                s.items.isEmpty() -> add(Ps2Node.Line("news.unavailable", unavailable, Ps2LineStyle.DIM))
                else -> {
                    if (s.fromCache) add(Ps2Node.Line("news.offline", offline, Ps2LineStyle.DIM))
                    s.items.forEach { add(page(it)) }
                }
            }
            add(Ps2Node.Action("news.refresh", refresh) { vm.load(force = true) })
        }
    }
}

/**
 * About ARMSX2 as PS2 Mode pages: the build and this device as rows (Version Information's own
 * shape), the projects with their links, ARMSX2's license and every library's notice to read, and
 * the music and sound credits. The About screen's own view model and license files.
 */
@Composable
internal fun ps2AboutNode(): Ps2Node.Folder {
    val vm: AboutViewModel = viewModel()
    val context = LocalContext.current
    val components by produceState<Pair<List<com.armsx2.ui.about.LicenseEntry>, List<com.armsx2.ui.about.LicenseEntry>>?>(null) {
        value = withContext(Dispatchers.IO) { runCatching { LicenseDocs.components(context) }.getOrNull() }
    }
    val title = str("about.title")
    val tagline = str("about.tagline")
    val buildTitle = str("about.build.title")
    val hardwareTitle = str("about.hardware.title")
    val repoTitle = str("about.repository.title")
    val repoDesc = str("about.repository.description")
    val pcsx2Title = str("about.pcsx2.title")
    val pcsx2Desc = str("about.pcsx2.description")
    val licenseTitle = str("about.license.title")
    val licenseName = str("about.license.name")
    val licenseDesc = str("about.license.description")
    val ossTitle = str("about.oss.title")
    val ossAndroid = str("about.oss.android")
    val ossPcsx2 = str("about.oss.pcsx2")
    val credits = listOf(str("app.credits.music"), str("app.credits.museumMusic"), str("app.credits.texturesMusic"), str("app.credits.sfx"))
    val discord = str("about.discord")
    val github = str("about.github")
    val website = str("about.website")

    fun row(key: String, label: String, value: String) = Ps2Node.Action(key, label, sub = value) {}

    fun textPage(key: String, name: String, text: String, url: String?): Ps2Node.Folder =
        Ps2Node.Folder(key, name, layout = Ps2Layout.TEXT) {
            buildList {
                if (url != null) add(Ps2Node.Action("$key.url", url) { ps2OpenUrl(context, url) })
                addAll(ps2Paragraphs(key, text, Ps2LineStyle.DIM))
            }
        }

    return Ps2Node.Folder("about", title, layout = Ps2Layout.ROWS, live = true, host = { LaunchedEffect(Unit) { vm.load() } }) {
        val s = vm.state.value
        buildList {
            add(Ps2Node.Line("about.tagline", tagline, Ps2LineStyle.DIM))
            add(
                Ps2Node.Folder("about.build", buildTitle, layout = Ps2Layout.ROWS, live = true) {
                    val n = vm.state.value
                    listOf(row("about.app", I18n.get("about.appVersion"), n.appVersion), row("about.core", I18n.get("about.coreVersion"), n.coreVersion))
                },
            )
            add(
                Ps2Node.Folder("about.hardware", hardwareTitle, layout = Ps2Layout.ROWS, live = true) {
                    val n = vm.state.value
                    listOf(
                        row("about.device", I18n.get("about.device"), n.device),
                        row("about.android", I18n.get("about.androidVersion"), n.androidVersion),
                        row("about.soc", I18n.get("about.soc"), n.soc),
                        row("about.gpu", I18n.get("about.gpu"), n.gpu),
                        row("about.cpu", I18n.get("about.cpuCores"), n.cpu),
                        row("about.memory", I18n.get("about.memory"), n.memory),
                        row("about.display", I18n.get("about.display"), n.display),
                        row("about.arch", I18n.get("about.architecture"), n.architecture),
                        row("about.page", I18n.get("about.pageSize"), n.pageSize),
                    )
                },
            )
            add(textPage("about.repo", repoTitle, repoDesc, "https://github.com/ARMSX2/ARMSX2"))
            add(textPage("about.pcsx2", pcsx2Title, pcsx2Desc, "https://github.com/PCSX2/pcsx2"))
            add(
                Ps2Node.Folder("about.license", licenseTitle, sub = licenseName, layout = Ps2Layout.TEXT) {
                    buildList {
                        add(Ps2Node.Line("about.license.head", "${com.armsx2.ui.about.ArmsCopyright}. $licenseDesc", Ps2LineStyle.BODY))
                        addAll(ps2Paragraphs("about.gpl", runCatching { LicenseDocs.gpl(context) }.getOrDefault(""), Ps2LineStyle.DIM))
                    }
                },
            )
            components?.let { (android, pcsx2) ->
                add(
                    Ps2Node.Folder("about.oss", ossTitle, layout = Ps2Layout.ROWS) {
                        buildList {
                            add(Ps2Node.Line("about.oss.android", ossAndroid, Ps2LineStyle.DIM))
                            android.forEach { e -> add(textPage("about.oss.a.${e.id}", e.name, e.text, e.url)) }
                            add(Ps2Node.Line("about.oss.pcsx2", ossPcsx2, Ps2LineStyle.DIM))
                            pcsx2.forEach { e -> add(textPage("about.oss.p.${e.id}", e.name, e.text, e.url)) }
                        }
                    },
                )
            }
            add(Ps2Node.Action("about.discordLink", discord) { ps2OpenUrl(context, com.armsx2.navigation.DiscordUrl) })
            add(Ps2Node.Action("about.githubLink", github) { ps2OpenUrl(context, "https://github.com/ARMSX2/ARMSX2") })
            add(Ps2Node.Action("about.websiteLink", website) { ps2OpenUrl(context, "https://armsx2.net/") })
            credits.forEachIndexed { i, c -> add(Ps2Node.Line("about.credit$i", c, Ps2LineStyle.DIM)) }
            @Suppress("UNUSED_EXPRESSION") s
        }
    }
}
