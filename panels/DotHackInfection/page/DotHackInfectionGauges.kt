// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** Tap a party member for status and equipment, or a skill for its cost and effect. */
internal class DotHackInfectionGauges : GameGauges() {
    override val showsIdle = true

    private data class ViewBeforeBattle(
        val guide: Boolean, val offset: Int, val close: Boolean,
        val slot: Int, val member: Int, val gear: Boolean
    )
    override val bar = BarColours(NIGHT, PAPER, AQUA)
    private var close = false
    private var prior = false
    private val terrain = FieldTerrain()
    private var guide = false
    private var offset = 0
    private var native = false
    private var memberSlot = -1
    private var selectedMember = 0
    private var gear = false
    private var effectPage = 0
    private var battle = false
    private var area = -1
    private var floor = -1
    private var beforeBattle: ViewBeforeBattle? = null
    private var pick = -1
    private var pickedId = -1

    private fun clearChoice() {
        pick = -1
        pickedId = -1
    }

    override fun draws(pictures: Pictures) = setOf(Item.Party)

    override fun reset() {
        clearChoice()
        close = false
        prior = false
        guide = false
        offset = 0
        memberSlot = -1
        selectedMember = 0
        gear = false
        effectPage = 0
        area = -1
        floor = -1
        battle = false
        beforeBattle = null
        terrain.reset()
    }

    // Match the gameplay page while the disc is identified but the party is absent.
    private fun Pen.idle() {
        val cx = (left + right) * .5f
        val cy = (top + bottom) * .5f
        val w = minOf((right - left) * .56f, (bottom - top) * 1.06f)
        val h = w * 47f / 142f
        val x = cx - w * .5f
        val y = cy - h * .5f
        picture("dh-world", 0f, at(0f), 1280f, 800f * tall)
        if (picture("dh-logo", x + 3f, y + 6f, w, h, SHADOW))
            picture("dh-logo", x, y, w, h)
        else
            label("The World", cx, cy + w * .036f, w * .12f, HONEY, Pen.CENTER)
    }

    override fun Pen.ground() {
        box(left, top, right - left, bottom - top, NIGHT, 0f)
    }

    // Keep the letters readable against the ribbed glass at handheld scale.
    private fun Pen.caption(text: String, x: Float, y: Float, size: Float, colour: Int = PAPER,
        align: android.graphics.Paint.Align = android.graphics.Paint.Align.LEFT,
        width: Float = Float.MAX_VALUE, bold: Boolean = false) {
        if (native && text.isNotBlank() && text.all { it.code in 32..126 }) {
            val advance = minOf(size * 0.60f, width / text.length)
            val start = when (align) {
                Pen.CENTER -> x - text.length * advance * 0.5f
                Pen.RIGHT -> x - text.length * advance
                else -> x
            }
            val ink = if (colour == PAPER) 0 else colour
            for ((index, c) in text.withIndex()) {
                if (c == ' ') continue
                val left = start + (index - 0.14f) * advance
                val baseline = y - size * 0.78f
                val name = "dh-type-" + c.code
                picture(name, left + 3, baseline + 3, 1.28f * advance, size, SHADOW)
                picture(name, left, baseline, 1.28f * advance, size, ink)
            }
            return
        }
        label(text, x + 2, y + 3, size, SHADOW, align, bold, width)
        label(text, x, y, size, colour, align, bold, width)
    }

    private fun Pen.window(x: Float, y: Float, w: Float, h: Float, header: Float = 0f) {
        if (native) {
            val cx = minOf(30f, w * 0.25f)
            val cy = minOf(32f, h * 0.33f)
            val columns = floatArrayOf(x, x + cx, x + w - cx, x + w)
            val rows = floatArrayOf(y, y + cy, y + h - cy, y + h)
            for (i in SLICES.indices) {
                val u = i % 3
                val v = i / 3
                picture("dh-window-" + SLICES[i], columns[u], rows[v],
                    columns[u + 1] - columns[u], rows[v + 1] - rows[v])
            }
            return
        }
        box(x, y, w, h, SHADOW, 13f)
        box(x + 3, y + 3, w - 6, h - 6, EDGE, 10f)
        box(x + 6, y + 6, w - 12, h - 12, GLASS, 7f)
        if (header > 0) {
            box(x + 6, y + 6, w - 12, header - 6, STRIPE, 4f)
            for (i in 1..10) {
                val row = y + 6 + (header - 6) * i / 10
                line(x + 7, row, x + w - 7, row, 0x4499d4eb, 1.5f)
            }
        }
        line(x + 11, y + 7, x + w - 11, y + 7, RIM, 3f)
        line(x + 10, y + h - 10, x + w - 10, y + h - 10, BEVEL, 9f)
        line(x + 11, y + h - 9, x + w - 11, y + h - 9, 0xff30719a.toInt(), 3f)
    }

    private fun Pen.tab(x: Float, y: Float, w: Float) {
        box(x, y, w, 51f, SHADOW, 15f)
        box(x + 3, y + 3, w - 6, 45f, 0xff035681.toInt(), 12f)
        box(x + 5, y + 15, w - 10, 29f, 0xff007f9f.toInt(), 9f)
        line(x + 12, y + 7, x + w - 12, y + 7, 0xff74defd.toInt(), 3f)
        line(x + 11, y + 44, x + w - 11, y + 44, 0xff0cbecb.toInt(), 4f)
    }

    private fun Pen.jewel(x: Float, y: Float) {
        rotated(45f, x, y) {
            box(x - 11, y - 11, 22f, 22f, SHADOW, 2f)
            box(x - 9, y - 9, 18f, 18f, HONEY, 1f)
            box(x - 5, y - 5, 10f, 10f, BEVEL, 0f)
        }
    }

    // Only switch panels at boundaries. A deliberate map tap during combat
    // must survive the next reading, even when the party is taking damage.
    private fun followScene(d: DotHackInfectionFrame) {
        val fight = d.inFight == 1
        if (d.area != area || (d.mapKind == 2 && floor != d.floorIndex)) {
            clearChoice()
            area = d.area
            floor = if (d.mapKind == 2) d.floorIndex else -1
            guide = false
            close = false
            prior = false
            battle = false
            beforeBattle = null
            memberSlot = -1
            offset = 0
        }
        if (!hasPrevious(d)) prior = false
        if (offset >= d.skillCount) offset = 0
        // Changing gear can replace a skill in the same row.
        if (pick >= 0 && (pick >= d.skillCount || d.skillId(pick) != pickedId)) clearChoice()
        if (battle == fight) return
        clearChoice()
        prior = false
        effectPage = 0
        if (fight) {
            beforeBattle = ViewBeforeBattle(guide, offset, close, memberSlot, selectedMember, gear)
            memberSlot = -1
            guide = d.skillCount > 0
            offset = 0
        } else {
            val old = beforeBattle
            beforeBattle = null
            guide = old?.guide == true && d.skillCount > 0
            offset = old?.offset?.takeIf { guide && it < d.skillCount } ?: 0
            close = old?.close == true
            memberSlot = -1
            // Restore the sheet only if that slot still belongs to the same
            // party member. Leave skill details closed after combat.
            if (old != null && old.slot in 0..2 && old.member != 0 && d.who(old.slot) == old.member) {
                memberSlot = old.slot
                selectedMember = old.member
                gear = old.gear
            }
        }
        battle = fight
    }

    override fun Pen.draw(v: GamePanelFrame) {
        val data = DotHackInfectionFrame(v)
        if (data.members == 0) {
            idle()
            return
        }
        followScene(data)
        native = picture("dh-world", 0f, at(0f), 1280f, 800f * tall)
        if (memberSlot >= 0 && data.who(memberSlot) != selectedMember) memberSlot = -1
        if (native) {
            worldPage(data)
            return
        }
        val location = when {
            data.area == 0 -> "Root town"
            data.area == 1 -> "Field"
            data.mapKind == 2 -> "Dungeon   B${data.floorIndex + 1}"
            else -> "Dungeon"
        }
        val cy = at(40f)
        window(31f, cy - 26, 1218f, 63f)
        tab(43f, cy - 31, 356f)
        val fieldInfo = if (data.area in 1..2 && data.battleLevel in 1..99 && data.attribute in 1..6)
            (if (data.mapKind == 2) "B${data.floorIndex + 1}   " else "") +
                ATTRIBUTES[data.attribute - 1] + "  Lv " + data.battleLevel else location
        caption(fieldInfo, 221f, cy + 9, 41f, PAPER, Pen.CENTER, 324f, true)
        if (data.mapKind != 0 && !guide && memberSlot < 0 && !prior) {
            val zoom = if (close) "2×   −" else if (data.mapKind == 2) "Fit   +" else "1×   +"
            caption(zoom, 577f, cy + 15, 38f, HONEY, Pen.RIGHT, bold = true)
        }
        tab(628f, cy - 31, 279f)
        caption("PARTY   ${data.members}/3", 768f, cy + 8, 36f, PAPER, Pen.CENTER, 251f, true)
        caption(if (data.inFight == 1) "BATTLE" else "THE WORLD", 1220f, cy + 15, 35f,
            if (data.inFight == 1) HONEY else MUTED, Pen.RIGHT, bold = true)

        val mapTop = at(367f) - 278f
        if (memberSlot >= 0) {
            memberSheet(data, mapTop)
        } else if (guide) {
            skillGuide(data, mapTop)
        } else if (data.mapKind in 1..2) {
            map(data, mapTop)
            mapTaps(data, mapTop)
        } else {
            window(32f, mapTop, 556f, 556f)
            line(152f, mapTop + 227, 468f, mapTop + 227, RIM)
            jewel(310f, mapTop + 227)
            caption(if (data.area == 0) "Town map on main screen" else "Map unavailable",
                310f, mapTop + 290f, 38f, PAPER, Pen.CENTER, 498f)
        }
        for (i in 0..2) member(data, i)
        partyTaps(data)
        footer(data)
    }

    // Artwork and lettering are resolved by name from the mounted disc.
    private fun Pen.worldPage(d: DotHackInfectionFrame) {
        box(0f, at(0f), 1280f, 800f * tall, 0x28000e22, 0f)
        val area = (0..2).map { d.areaWord(it).trim() }.filter { it.isNotEmpty() }
        val name = when {
            area.size == 3 -> area.joinToString(" ")
            area.size == 1 && d.area == 0 -> area.first()
            d.area == 0 -> "Root town"
            d.area == 1 -> "Field"
            else -> "Dungeon"
        }
        val type = when {
            d.inFight != 0 -> "BATTLE"
            d.area == 0 -> "ROOT TOWN"
            d.area == 1 -> "FIELD"
            d.mapKind == 2 -> "DUNGEON B" + (d.floorIndex + 1)
            else -> "DUNGEON"
        }
        val center = at(43f)
        val sigil = when (d.server) { 1 -> "Δ"; 2 -> "Θ"; else -> "" }
        // The gate's Battle Level and attribute describe the area, including
        // its dungeon. They are independent of Kite's and the target's level.
        if (d.area in 1..2 && d.battleLevel in 1..99 && d.attribute in 1..6) {
            val element = ATTRIBUTES[d.attribute - 1].uppercase()
            // At minimum height the EQUIPPED tab starts at y=70.
            val compact = tall < 1.06f
            val h = if (compact) 31f else 39f
            val labelY = center + if (compact) 16f else 33f
            val size = if (compact) 28f else 32f
            val width = (element.length + 2) * 18f
            val x = 190f - width / 2
            box(70f, labelY - size * .80f, 212f, size * 1.03f, 0x90000913.toInt(), 7f)
            picture("dh-element-" + (d.attribute - 1), x - 36, center - 39, 34f, h)
            tabWord(element, x, center - 39f, width, h)
            caption("Battle Lv " + d.battleLevel, 176f, labelY, size, PAPER, Pen.CENTER, 200f)
        }
        val titleX = 330f
        if (sigil.isNotEmpty()) {
            if (d.server == 1) picture("dh-delta", titleX - 40, center - 21, 41f, 51f)
            else caption(sigil, titleX - 22, center + 16, 43f, PAPER, Pen.CENTER)
        }
        caption(name, titleX + 6f, center + 16, 41f, width = 613f)
        if (d.inFight != 0 || !picture("dh-logo", 978f, center - 40f, 245f, 81f))
            tabWord(type, 965f, center - 25, 267f, 50f)

        val y = at(362f) - 278f
        if (memberSlot >= 0) memberSheet(d, y)
        else if (guide) skillGuide(d, y)
        else if (d.area == 0) town(d, y)
        else if (d.mapKind in 1..2) {
            map(d, y)
            mapTaps(d, y)
        } else {
            window(32f, y, 556f, 556f)
            caption("Map unavailable", 310f, y + 290, 39f, PAPER, Pen.CENTER, 510f)
        }

        for (i in 0..2) {
            val row = at(87f + 189f * i)
            when {
                d.who(i) != 0 -> facePanel(d, i, row)
                d.area == 0 && ((i == 1 && d.who(2) == 0) || (i == 2 && d.who(1) != 0)) -> townStatus(d, row)
                i == 2 && !guide && d.skillCount > 0 && d.area != 0 -> quickList(d, row)
                i == 2 && battle -> battleStatus(d, row)
                i == 1 || d.who(1) != 0 || d.area == 0 -> commands(row)
            }
        }
        partyTaps(d)
        footer(d)
    }

    private fun Pen.tabWord(word: String, x: Float, y: Float, w: Float, h: Float) {
        val step = w / (word.length + 2)
        picture("dh-tab-26", x, y, step + 0.6f, h)
        for ((i, c) in word.withIndex()) {
            val glyph = when (c) {
                in 'A'..'Z' -> c - 'A'
                in '0'..'9' -> c - '0' + 28
                else -> 38
            }
            picture("dh-tab-" + glyph, x + (i + 1) * step, y, step + 0.6f, h)
        }
        picture("dh-tab-27", x + w - step, y, step, h)
    }

    // Let the straight portions of the gauge absorb the extra width when
    // ARMSX2 reserves some height for its controls. Keep the portrait round.
    private fun Pen.facePanel(d: DotHackInfectionFrame, i: Int, y: Float) {
        val x = 628f
        val sy = tall * 1.98f
        val stretch = (618f - 96f * sy) / 120f
        fun dx(u: Float) = x + minOf(u, 96f) * sy + maxOf(0f, u - 96f) * stretch
        fun stamp(key: String, left: Float, top: Float, w: Float, h: Float) =
            picture("dh-" + key, dx(left), y + top * sy, dx(left + w) - dx(left), sy * h)
        val id = if (i == 0) d.kiteFace else d.who(i) - 1
        if (!stamp("face-" + id, 0f, 0f, 96f, 96f)) {
            disc(dx(44f), y + 45 * sy, 39 * sy, GLASS)
            jewel(dx(43f), y + 48 * sy)
        }
        stamp("base", 0f, 44f, 90f, 44f)
        stamp("top", 0f, 0f, 90f, 44f)
        val name = d.name(i).ifBlank { if (i == 0) "Player" else "Member " + (i + 1) }
        val shade = (name.length * 9f - 8f).coerceIn(16f, 101f)
        stamp("name", 50f, 0f, shade + 0.4f, 24f)
        stamp("fade", 50f + shade, 0f, 16.4f, 24f)
        stamp("band", 66f + shade, 0f, 142.4f - shade, 24f)
        stamp("end", 208f, 0f, 8f, 24f)
        caption(name, dx(52f), y + 18.7f * sy, minOf(42f, 19f * sy), width = 277f)
        val mask = d.conditions(i)
        val effects = EFFECTS.filter { mask and (1 shl it.first) != 0 }
        val status = when {
            d.hp(i) == 0 || mask and 1 != 0 -> "Down"
            effects.isNotEmpty() -> effects.first().second + if (effects.size > 1) " +" + (effects.size - 1) else ""
            d.level(i) > 0 -> "Lv " + d.level(i)
            else -> ""
        }
        caption(status, dx(207f), y + 18 * sy, 34f, if (effects.isEmpty() && d.hp(i) > 0) PAPER else HONEY,
            Pen.RIGHT, dx(207f) - dx(52f) - 288f)
        if (effects.isNotEmpty()) {
            val statusIcon = when (effects.first().first) {
                13 -> 0; 14 -> 1; 16 -> 2; 11 -> 3; 10 -> 4; 9 -> 5; 8 -> 6; 12 -> 20; 7 -> 21; 15 -> 22; else -> -1
            }
            if (statusIcon >= 0) stamp("status-" + statusIcon, 2f, 57f, 29f, 29f)
        }

        fun bar(hp: Boolean, value: Int, cap: Int) {
            val top = if (hp) 24f else 53f
            val start = if (hp) 76f else 83f
            val spread = if (hp) 135f else 121f
            stamp("l", start, top + 6, 8.4f, 26f)
            stamp("mid", start + 8, top + 6, spread - 15.6f, 26f)
            stamp("r", start + spread - 8, top + 6, 8f, 26f)
            stamp(if (hp) "hp" else "sp", 80f, top, 29.4f, 16f)
            stamp("track", 109f, top, 95.5f, 16f)
            stamp("edge", 204f, top, 2f, 16f)
            val ratio = value.coerceAtLeast(0) / cap.coerceAtLeast(1).toFloat()
            val left = dx(109f)
            val baseY = y + (top + 4) * sy
            box(left, baseY, 95f * stretch, 8 * sy, 0xffc64246.toInt(), 0f)
            if (ratio > 0) box(left, baseY, 95 * stretch * ratio.coerceAtMost(1f), 8 * sy,
                if (hp) 0xff60ffa0.toInt() else 0xff60a0ff.toInt(), 0f)
            val ink = when {
                ratio < .2f -> 0xffff3028.toInt()
                ratio < .4f -> 0xffffa020.toInt()
                ratio < .6f -> 0xffffff00.toInt()
                else -> 0xffffff90.toInt()
            }
            val digits = maxOf(2, cap.toString().length)
            number(value.toString().padStart(digits) + "/" + cap.toString().padStart(digits),
                (dx(83f) + dx(204f)) / 2, y + (top + 20.5f) * sy, 14.4f * sy, 13.6f * sy, ink)
        }
        bar(true, d.hp(i), d.hpMax(i))
        bar(false, d.sp(i), d.spMax(i))
    }

    private fun Pen.number(s: String, cx: Float, cy: Float, step: Float, h: Float, ink: Int) {
        val x = cx - s.length * step * .5f
        for ((i, c) in s.withIndex()) if (c != ' ')
            picture("dh-num-" + c.code, x + step * i, cy - h * .5f, step, h, ink)
    }

    private fun Pen.quickList(d: DotHackInfectionFrame, y: Float) {
        window(632f, y + 14f, 608f, tall * 161f)
        tabWord("SKILLS", 650f, y - 5f, 216f, 46f)
        caption("SP", 1198f, y + 33f, 32f, PAPER, Pen.RIGHT)
        for (i in 0 until minOf(d.skillCount, 3)) {
            val cost = d.skillCost(i)
            val low = cost > d.sp(0)
            val base = y + 32f + (i + 1) * 40 * tall
            caption(d.skillName(i), 671f, base, 36f, width = 408f)
            number(if (low) "! $cost" else cost.toString(), 1160f, base - 13, 25f, 29f,
                if (low) CORAL else 0xffffff90.toInt())
        }
        // This compact list is one large way into the full-size chooser.
        onTap(632f, y, 608f, 175f * tall, false) {
            clearChoice()
            memberSlot = -1
            guide = true
            offset = 0
        }
    }

    private fun Pen.commands(y: Float) {
        window(632f, y + 14f, 608f, 161f * tall)
        tabWord("COMMAND", 650f, y - 5, 244f, 46f)
        val base = y + 32f + 40 * tall
        picture("dh-tri", 699f, base - 33, 42f, 42f)
        caption("Personal menu", 800f, base, 34f, PAPER)
        picture("dh-square", 699f, base - 33 + 40 * tall, 42f, 42f)
        caption("Party commands", 800f, base + 40 * tall, 34f, PAPER)
        picture("dh-select", 661f, base - 27 + 80 * tall, 118f, 27f)
        caption("Map display", 800f, base + 80 * tall, 34f, PAPER)
    }

    private fun Pen.townStatus(d: DotHackInfectionFrame, y: Float) {
        window(632f, y + 14, 608f, tall * 161)
        tabWord("PERSONAL", 650f, y - 5f, 252f, 46f)
        caption("GP", 667f, y + 72 * tall, 35f, MUTED)
        caption(if (d.details(0)) d.gpA.toString() else "--", 1205f, y + 72 * tall, 38f, HONEY, Pen.RIGHT)
        caption("EXP", 667f, y + 113 * tall, 35f, MUTED)
        caption(if (d.details(0)) d.exp(0).toString() + "/1000" else "--", 1205f, y + 113 * tall, 38f, HONEY, Pen.RIGHT)
        caption("Status & equipment", 667f, y + 153 * tall, 34f, PAPER)
        onTap(630f, y, 610f, 175f * tall, false) { inspect(d, 0) }
    }

    private fun target(d: DotHackInfectionFrame): String {
        if (!battle || d.targetMax !in 1..9999 || d.targetHp !in 1..d.targetMax) return ""
        return d.frame.text(Field.Ailments.ordinal - Field.Points.ordinal, DotHackInfectionFrame.TARGET_WORDS)
            .takeIf { it.isNotBlank() && it.length < 20 && it.all { c -> c.code in 32..126 } }.orEmpty()
    }

    private fun Pen.battleStatus(d: DotHackInfectionFrame, y: Float) {
        window(632f, y + 14, 608f, tall * 161)
        val enemy = target(d)
        if (enemy.isNotEmpty()) {
            tabWord("TARGET", 650f, y - 5f, 221f, 46f)
            caption(enemy, 667f, y + 87 * tall, 43f, PAPER, width = 525f)
            val top = y + 108 * tall
            picture("dh-hp", 662f, top, 67f, 36f)
            picture("dh-track", 729f, top, 230f, 36f)
            picture("dh-edge", 957f, top, 5f, 36f)
            box(729f, top + 9, 228f, 18f, 0xff622535.toInt(), 0f)
            box(729f, top + 9, 228f * d.targetHp / d.targetMax, 18f, 0xff60ffa0.toInt(), 0f)
            number("${d.targetHp}/${d.targetMax}", 1091f, top + 18, 25f, 30f, 0xffffff90.toInt())
            return
        }
        tabWord("BATTLE", 650f, y - 5f, 221f, 46f)
        val lowest = (0..2).filter { d.who(it) != 0 }.minByOrNull {
            d.hp(it).toFloat() / maxOf(1, d.hpMax(it))
        } ?: return
        val pct = 100 * d.hp(lowest) / maxOf(1, d.hpMax(lowest))
        caption("Lowest HP", 666f, y + 82 * tall, 32f, MUTED)
        caption(d.name(lowest) + "  " + pct + "%", 1202f, y + 82 * tall, 35f,
            if (pct < 20) CORAL else PAPER, Pen.RIGHT, 322f)
        val n = (0 until d.skillCount).count { d.skillCost(it) <= d.sp(0) }
        caption("Within SP", 666f, y + 137 * tall, 32f, MUTED)
        caption(n.toString() + " / " + d.skillCount, 1202f, y + 137 * tall, 37f, HONEY, Pen.RIGHT)
    }

    private fun Pen.playerArrow(x: Float, y: Float, degrees: Float) {
        rotated(degrees + 180f, x, y) {
            if (!picture("dh-arrow", x - 25, y - 25, 50f, 50f)) {
                line(x - 12, y - 10, x, y + 13, CORAL, 8f)
                line(x + 12, y - 10, x, y + 13, CORAL, 8f)
            }
        }
    }

    internal fun townOrigin(position: Int, size: Int, visible: Int) =
        ((position * size + 499) / 999 - visible / 2).coerceIn(0, size - visible)

    private fun Pen.town(d: DotHackInfectionFrame, y: Float) {
        window(32f, y, 556f, 556f)
        val sheet = "dh-town-" + d.server
        if (d.server !in 1..2 || sheet !in pictures) {
            caption("Town map on main screen", 310f, y + 292, 36f, PAPER, Pen.CENTER, 482f)
            return
        }
        val wide = if (close) 132 else 140
        val high = if (close) 128 else 256
        val x0 = townOrigin(d.playerX, 140, wide)
        val y0 = townOrigin(d.playerY, 256, high)
        val scale = 524f / high
        val x = 310f - wide * scale / 2
        pictures.part(canvas, sheet, x0, y0, x0 + wide, y0 + high, x, y + 16, wide * scale, 524f)
        if (d.playerX > 0 || d.playerY > 0) {
            val px = x + (d.playerX * 140f / 999 - x0) * scale
            val py = y + 16 + (d.playerY * 256f / 999 - y0) * scale
            playerArrow(px, py, d.heading.toFloat())
        }
        if (!close) caption("1x +", 556f, y + 52, 33f, PAPER, Pen.RIGHT)
        mapTaps(d, y)
    }

    private fun Pen.member(d: DotHackInfectionFrame, i: Int) {
        val y = 89f + 191f * i
        val slot = d.who(i)
        // Keep the map visible while the first three skill costs fit beside a
        // smaller party. A third party member always takes priority.
        if (i == 2 && slot == 0 && d.skillCount > 0 && !guide) {
            window(622f, at(y), 626f, 174f * tall, 47f * tall)
            jewel(650f, at(y + 25))
            caption("EQUIPPED", 674f, at(y + 25) + 12, 32f, bold = true)
            caption("SP", 1224f, at(y + 25) + 12, 32f, HONEY, Pen.RIGHT, bold = true)
            for (index in 0 until minOf(3, d.skillCount)) {
                val cost = d.skillCost(index)
                val baseline = at(y + 68 + 36 * index) + 12
                val short = cost > d.sp(0)
                caption(d.skillName(index), 648f, baseline, 33f, width = 418f)
                caption(if (short) "!  $cost" else cost.toString(), 1224f, baseline,
                    33f, if (short) CORAL else PAPER, Pen.RIGHT, 130f, true)
            }
            return
        }
        window(622f, at(y), 626f, 174f * tall, if (slot != 0) 62f * tall else 0f)
        if (slot == 0) {
            caption("Empty slot", 935f, at(y + 99), 38f, MUTED, Pen.CENTER)
            return
        }
        val name = d.name(i).ifBlank { if (i == 0) "Player" else "Member ${i + 1}" }
        val mask = d.conditions(i)
        val effects = EFFECTS.filter { mask and (1 shl it.first) != 0 }
        val status = when {
            d.hp(i) == 0 || mask and 1 != 0 -> "Down"
            effects.isNotEmpty() -> effects.first().second + if (effects.size > 1) " +${effects.size - 1}" else ""
            d.level(i) > 0 -> "Lv ${d.level(i)}"
            else -> ""
        }
        jewel(650f, at(y + 34))
        caption(name, 674f, at(y + 34) + 16, 46f, width = 304f, bold = true)
        caption(status, 1224f, at(y + 34) + 13, 37f, if (effects.isEmpty() && d.hp(i) > 0) PAPER else HONEY,
            Pen.RIGHT, 228f)
        meter("HP", at(y + 90), d.hp(i), d.hpMax(i), HEALTH)
        meter("SP", at(y + 134), d.sp(i), d.spMax(i), SPIRIT)
    }

    private fun Pen.gauge(x: Float, y: Float, w: Float, value: Int, cap: Int, colour: Int) {
        box(x - 3, y - 14, w + 6, 28f, SHADOW, 4f)
        box(x, y - 11, w, 22f, TRACK, 1f)
        if (cap > 0 && value > 0) {
            val fill = w * value.coerceAtMost(cap) / cap
            box(x, y - 11, fill, 22f, colour, 1f)
            box(x, y - 9, fill, 5f, 0x60ffffff, 0f)
            box(x, y + 6, fill, 5f, 0x50002339, 0f)
        }
    }

    private fun Pen.meter(tag: String, y: Float, value: Int, cap: Int, colour: Int) {
        val number = when {
            value * 5 < cap -> CORAL
            value * 5 < cap * 2 -> 0xffffb667.toInt()
            value * 5 < cap * 3 -> HONEY
            else -> PAPER
        }
        caption(tag, 644f, y + 12, 34f, PAPER, bold = true)
        gauge(714f, y, 279f, value, cap, colour)
        caption("$value / $cap", 1224f, y + 13, 38f, number, Pen.RIGHT, 213f, true)
    }

    private fun hasPrevious(d: DotHackInfectionFrame) =
        d.mapKind == 2 && d.floorIndex in 1..9 && d.rectCount in 1..255 &&
            d.previousCount in 1..(256 - d.rectCount)

    private fun Pen.mapTaps(d: DotHackInfectionFrame, y: Float) {
        val top = at(80f)
        if (hasPrevious(d) && !prior) {
            val bottom = maxOf(at(184f), y + 74f)
            onTap(26f, top, 296f, bottom - top, false) { prior = true }
            onTap(324f, top, 274f, bottom - top, false) { close = !close }
            onTap(26f, bottom + 2, 572f, at(651f) - bottom - 2, false) { close = !close }
        } else {
            onTap(26f, top, 572f, 571f * tall, false) {
                if (prior) prior = false else close = !close
            }
        }
    }

    // DrawKeyObjectOnMiniMap and DrawSubObjectOnMiniMap use a 320-pixel
    // field. The zoomed viewport spans 160 pixels, including partial sprites.
    private fun fieldOrigin(position: Int) = ((position.coerceIn(0, 999) * 320 + 500) / 1000 - 80)
        .coerceIn(0, 160)

    internal fun scenerySize(type: Int, u: Int, v: Int): Int {
        if (type !in 0..10 || type == 4) return 0
        return when {
            type == 0 && v == 0 && (u == 132 || u == 144) -> 18
            type == 1 && v == 12 && (u == 228 || u == 240) -> 12
            v == 0 && u in 96..240 && u % 12 == 0 -> 12
            v == 12 && u in 114..168 && (u - 114) % 18 == 0 -> 18
            else -> 0
        }
    }

    // Default Map numbers tile centres from 0 to 79, unlike Overall Map.
    // Decode the entrance's normalized coordinates before scaling like the scenery.
    internal fun closeColumn(column: Int) = (79 - column) * 4
    internal fun gateCell(value: Int) = (value * 80 + 499) / 999

    private fun Pen.fieldScenery(d: DotHackInfectionFrame, y: Float, x0: Int, y0: Int) {
        if (d.markerCount !in 1..DotHackInfectionFrame.MARKERS) return
        val sheet = "dh-scenery-" + d.fieldType
        if (pictures.widthOf(sheet) != 160 || pictures.heightOf(sheet) != 30) return
        val scale = 544f / 160f
        for (i in 0 until d.markerCount) {
            val packed = d.frame.values[Field.Criticals.ordinal + i]
            val u = (packed ushr 16) and 255
            val v = packed ushr 24
            val size = scenerySize(d.fieldType, u, v)
            if (size == 0) continue
            val x = closeColumn(packed and 255) - x0 - size / 2
            val top = ((packed ushr 8) and 255) * 4 - y0 - size / 2
            val left = maxOf(0, -x)
            val up = maxOf(0, -top)
            val right = minOf(size, 160 - x)
            val bottom = minOf(size, 160 - top)
            if (left >= right || up >= bottom) continue
            pictures.part(canvas, sheet, u - 96 + left, v + up, u - 96 + right, v + bottom,
                38f + (x + left) * scale, y + 6 + (top + up) * scale,
                (right - left) * scale, (bottom - up) * scale)
        }
    }

    private fun Pen.map(d: DotHackInfectionFrame, y: Float) {
        val field = d.mapKind == 1
        val palette = if (field) HEIGHTS else if (native) FLOOR else ROOMS
        val canLookBack = hasPrevious(d)
        val history = prior && canLookBack
        val zoom = close && !history
        val first = if (history) d.rectCount else 0
        val count = when {
            history -> d.previousCount
            !field && d.rectCount in 1..256 -> d.rectCount
            else -> 0
        }
        val grid = if (count != 0) 200 else 64
        val playerCol = d.playerX * grid / 1000
        val playerRow = d.playerY * grid / 1000
        // Fit just the visited cells on a floor we have left.
        var loX = if (history) grid else playerCol
        var hiX = if (history) -1 else playerCol
        var loY = if (history) grid else playerRow
        var hiY = if (history) -1 else playerRow
        if (count > 0) {
            for (i in 0 until count) {
                val r = d.roomRect(first + i)
                val x = r and 255
                val row = (r ushr 8) and 255
                loX = minOf(loX, x)
                loY = minOf(loY, row)
                hiX = maxOf(hiX, x + ((r ushr 16) and 127))
                hiY = maxOf(hiY, row + ((r ushr 23) and 127))
            }
        } else if (!field) {
            for (i in 0 until 4096) {
                if (d.cell(i) == 0) continue
                loX = minOf(loX, i % 64)
                hiX = maxOf(hiX, i % 64)
                loY = minOf(loY, i / 64)
                hiY = maxOf(hiY, i / 64)
            }
        }
        val span = maxOf(hiX - loX, hiY - loY) + 1
        val margin = if (count == 0) 2 else maxOf(4, span / 8)
        val fit = if (field) 64 else ((span + 2 * margin + 1) / 2 * 2).coerceIn(14, grid)
        val side = if (zoom) fit / 2 else fit
        // Leave a strip of parchment above the map for the floor switch.
        val chart = if (canLookBack) 480f else 544f
        val leftEdge = 310f - chart / 2
        val topEdge = y + 550 - chart
        val unit = chart / side
        fun start(player: Int, low: Int, high: Int) =
            (if (zoom) player - side / 2 else (low + high + 1 - side) / 2).coerceIn(0, grid - side)
        val x0 = start(playerCol, loX, hiX)
        val y0 = start(playerRow, loY, hiY)
        if (native) {
            box(33f, y + 1, 554f, 554f, 0xe1000910.toInt(), 0f)
            box(38f, y + 6, 544f, 544f, 0xff9b8b65.toInt(), 0f)
            picture("dh-scroll", 38f, y + 6, 544f, 544f)
            if (!field) box(38f, y + 6, 544f, 544f, 0x684b4023, 0f)
        } else {
            window(32f, y, 556f, 556f)
            box(38f, y + 6, 544f, 544f, CHART, 0f)
        }
        val fieldX = if (zoom) fieldOrigin(d.playerX) else 0
        val fieldY = if (zoom) fieldOrigin(d.playerY) else 0
        val scenery = native && field && zoom
        if (native && field) {
            terrain.draw(this, d, y, fieldX, fieldY, if (zoom) 160 else 320)
            if (zoom) fieldScenery(d, y, fieldX, fieldY)
        } else if (count > 0) {
            // Two passes join the outlines of adjoining spans. Doors keep their
            // orientation and stairs retain a stepped pattern at either scale.
            for (pass in 0..2) for (i in 0 until count) {
                val r = d.roomRect(first + i)
                val kind = r ushr 30
                if (kind == 0 || (pass == 2) != (kind > 1)) continue
                val left = (r and 255) - x0
                val top = ((r ushr 8) and 255) - y0
                val w = ((r ushr 16) and 127) + 1
                val h = ((r ushr 23) and 127) + 1
                val pad = if (pass == 0) 2.4f else 0.35f
                val x = leftEdge + maxOf(0f, left * unit - pad)
                val v = topEdge + maxOf(0f, top * unit - pad)
                val width = leftEdge + minOf(chart, (left + w) * unit + pad) - x
                val height = topEdge + minOf(chart, (top + h) * unit + pad) - v
                if (width <= 0 || height <= 0) continue
                if (pass == 0) box(x, v, width, height, 0xb32c1705.toInt(), 1f)
                else if (kind == 1) box(x, v, width, height, palette[1], 0f)
                else if (kind == 2) {
                    val horiz = w >= h
                    val bandW = if (horiz) width else minOf(width, 10f)
                    val bandH = if (horiz) minOf(height, 10f) else height
                    val l = x + (width - bandW) / 2
                    val t = v + (height - bandH) / 2
                    box(x, v, width, height, palette[1], 0f)
                    box(l, t, bandW, bandH, 0xffc32f12.toInt(), 1f)
                    box(l, t, bandW, minOf(2.5f, bandH), 0xffff9957.toInt(), 0f)
                } else {
                    box(x, v, width, height, 0xff143c88.toInt(), 1f)
                    if (width > 7 && height > 7) for (step in 1..3)
                        box(x + width * (4 - step) * 0.18f, v + height * step / 4,
                            width * step * 0.18f, minOf(3f, height / 8), 0xff9edaff.toInt(), 0f)
                }
            }
        } else for (row in 0 until side) {
            val offset = (row + y0) * 64 + x0
            var col = 0
            while (col < side) {
                val tile = d.cell(offset + col)
                var end = col + 1
                while (end < side && d.cell(offset + end) == tile) end++
                if (tile != 0) box(38f + col * unit, y + 6 + row * unit, (end - col) * unit, unit, palette[tile], 0f)
                col = end
            }
        }
        if (!native) for (i in 0..8) {
            val t = i * 68f
            line(38f + t, y + 6, 38f + t, y + 550, GRID, 1.5f)
            line(38f, y + 6 + t, 582f, y + 6 + t, GRID, 1.5f)
        }
        if (!native) for (x in listOf(38f, 582f)) {
            for (v in listOf(y + 6, y + 550)) {
                line(x, v, x + if (x < 310f) 26f else -26f, v, HONEY, 4f)
                line(x, v, x, v + if (v < y + 278) 26f else -26f, HONEY, 4f)
            }
        }
        fun coord(v: Int, start: Int) = (v * grid.toFloat() / 1000 - start) * unit
        fun chartX(value: Int) = if (scenery) (value * .32f - fieldX) * 3.4f else coord(value, x0)
        fun chartY(value: Int) = if (scenery) (value * .32f - fieldY) * 3.4f else coord(value, y0)
        if (!field && !history) for (i in 0 until d.markerCount.coerceIn(0, DotHackInfectionFrame.MARKERS)) {
            val marker = d.frame.values[Field.Criticals.ordinal + i]
            val dx = coord(marker and 1023, x0)
            val dy = coord((marker ushr 10) and 1023, y0)
            if (dx !in 0f..chart || dy !in 0f..chart) continue
            // A player standing on the stairs should not cover the up/down indicator.
            val under = kotlin.math.abs(dx - coord(d.playerX, x0)) < 32 &&
                kotlin.math.abs(dy - coord(d.playerY, y0)) < 32
            val shift = if (!under) 0f else if (dx < chart / 2) 40f else -40f
            val x = leftEdge + (dx + shift).coerceIn(16f, chart - 16f)
            val v = topEdge + dy.coerceIn(16f, chart - 16f)
            if (under) line(leftEdge + dx, v, x, v, PAPER, 2f)
            when (marker ushr 20) {
                1, 2 -> {
                    val sign = if (marker ushr 20 == 1) -1f else 1f
                    disc(x, v, 15f, 0xff163a76.toInt())
                    line(x, v - sign * 9f, x, v + sign * 8f, PAPER, 3f)
                    for (k in intArrayOf(-1, 1)) line(x + k * 7f, v, x, v + sign * 8f, PAPER, 3f)
                }
                3 -> if (!native || !picture("dh-portal-" + d.fieldType, x - 14, v - 14, 28f, 28f)) jewel(x, v)
                4 -> {
                    box(x - 14, v - 11, 28f, 22f, SHADOW, 3f)
                    box(x - 12, v - 9, 24f, 18f, 0xff98461a.toInt(), 3f)
                    line(x - 12, v - 2, x + 12, v - 2, HONEY, 3f)
                    box(x - 3, v - 3, 6f, 7f, PAPER, 1f)
                }
                5 -> jewel(x, v)
            }
        }
        if (native && field) {
            // Icons use native 80-square coordinates. Zero means no visible object.
            fun mark(pair: Int, sprite: String, size: Float) {
                val a = (pair and 255) - 1
                val b = ((pair ushr 8) and 255) - 1
                if (a !in 0..79 || b !in 0..79) return
                val dx = if (scenery) (closeColumn(a) - fieldX) * 3.4f else ((80 - a) * .8f - x0) * unit
                val dy = if (scenery) (b * 4 - fieldY) * 3.4f else (b * .8f - y0) * unit
                if (dx !in 0f..544f || dy !in 0f..544f) return
                val half = size * 0.5f
                picture(sprite + "-" + d.fieldType, 38f + dx.coerceIn(half, 544 - half) - half,
                    y + 6 + dy.coerceIn(half, 544 - half) - half, size, size)
            }
            for (i in 0 until 8) {
                val pair = d.portal(i)
                mark(pair, "dh-portal", if (close) 38f else 22f)
                mark(pair ushr 16, "dh-portal", if (close) 38f else 22f)
            }
            mark(d.spring, "dh-spring", if (close) 47f else 32f)
        }
        if (field && d.gateX >= 0 && d.gateY >= 0) {
            val gx = if (scenery) (closeColumn(80 - gateCell(d.gateX)) - fieldX) * 3.4f else chartX(d.gateX)
            val gy = if (scenery) (gateCell(d.gateY) * 4 - fieldY) * 3.4f else chartY(d.gateY)
            if (gx in 0f..544f && gy in 0f..544f) {
                val x = 38f + gx.coerceIn(20f, 524f)
                val v = y + 6 + gy.coerceIn(20f, 524f)
                val icon = if (close) 46f else 28f
                if (native && picture("dh-stairs-" + d.fieldType, x - icon / 2, v - icon / 2, icon, icon)) {
                    picture("dh-go", x - icon / 3, v - icon, icon * 2 / 3, icon * 5 / 6)
                } else {
                    disc(x, v, 20f, NIGHT)
                    disc(x, v, 16f, HONEY)
                    disc(x, v, 10f, BEVEL)
                    disc(x, v, 5f, AQUA)
                }
            }
        }
        if (canLookBack) {
            val label = if (history) "B${d.floorIndex}   Back to B${d.floorIndex + 1}"
                else "B${d.floorIndex + 1}   View B${d.floorIndex}"
            if (native) {
                picture("dh-sel0", 46f, y + 14, 42f, 54f)
                picture("dh-sel1", 88f, y + 14, 182f, 54f)
                picture("dh-sel2", 270f, y + 14, 42f, 54f)
                picture("dh-pointer", 39f, y + 6, 43f, 43f)
            } else {
                box(48f, y + 14, 267f, 53f, SHADOW, 6f)
                box(51f, y + 17, 261f, 47f, SELECT, 4f)
                line(57f, y + 17, 306f, y + 17, RIM, 2f)
            }
            caption(label, 191f, y + 53, 35f, PAPER, Pen.CENTER, 218f)
            if (history) {
                caption("Explored", 556f, y + 52, 33f, PAPER, Pen.RIGHT)
                return
            }
        }
        val px = leftEdge + chartX(d.playerX).coerceIn(14f, chart - 14f)
        val py = topEdge + chartY(d.playerY).coerceIn(14f, chart - 14f)
        if (native) {
            val title = if (field) (if (close) "Default Map" else "Overall Map") else "B " + (d.floorIndex + 1)
            if (!canLookBack) caption(title, 63f, y + 52f, 38f, PAPER, width = 370f)
            caption(if (close) "2x -" else if (field) "1x +" else "Fit +", 556f, y + 52, 33f, PAPER, Pen.RIGHT)
            playerArrow(px, py, d.heading.toFloat())
            return
        }
        disc(px, py, 23f, NIGHT)
        rotated(d.heading.toFloat(), px, py) {
            line(px - 12, py + 10, px, py - 13, PAPER, 8f)
            line(px + 12, py + 10, px, py - 13, PAPER, 8f)
        }
    }

    private fun Pen.memberSheet(d: DotHackInfectionFrame, y: Float) {
        val i = memberSlot
        window(32f, y, 556f, 556f, 64f)
        val title = if (gear) "EQUIPMENT" else "STATUS"
        if (native) tabWord(title, 48f, y - 13, if (gear) 275f else 212f, 51f)
        else caption(title, 61f, y + 43, 37f, AQUA, bold = true)
        caption(d.name(i).ifBlank { "Member " + (i + 1) }, 558f, y + 43, 39f, PAPER, Pen.RIGHT,
            if (gear) 214f else 260f)
        val info = d.details(i)
        val stats = d.stats(i)
        val job = if (info) JOBS.getOrNull(d.job(i)) else null
        val level = if (d.level(i) > 0) "Lv " + d.level(i) else ""
        caption(job ?: "Party", 59f, y + 91, 37f, PAPER, width = 348f)
        caption(level, 558f, y + 91, 37f, HONEY, Pen.RIGHT)
        if (gear) {
            for (slot in 0 until DotHackInfectionFrame.GEAR_COUNT) {
                val first = Field.Height.ordinal - Field.Points.ordinal +
                    (i * DotHackInfectionFrame.GEAR_COUNT + slot) * DotHackInfectionFrame.GEAR_WORDS
                val label = d.frame.text(first, DotHackInfectionFrame.GEAR_WORDS).ifBlank { "--" }
                val baseline = y + 137 + slot * 38
                caption(GEAR[slot], 59f, baseline, 32f, MUTED, width = 118f)
                caption(label, 558f, baseline, 36f, PAPER, Pen.RIGHT, 353f)
            }
            line(54f, y + 307, 566f, y + 307, RIM)
            if (stats) {
                val elements = intArrayOf(d.earth(i), d.water(i), d.fire(i), d.wood(i),
                    d.thunder(i), d.dark(i), d.bodyRes(i), d.mindRes(i))
                for (index in elements.indices) {
                    val x = 59f + (index % 2) * 267
                    val v = y + 340 + (index / 2) * 33
                    if (native && index < 6) picture("dh-element-" + index, x, v - 24, 26f, 30f)
                    val indent = if (native) 32f else 0f
                    caption(ELEMENTS[index], x + indent, v, 30f, MUTED, width = 158f - indent)
                    caption(elements[index].toString(), x + 226, v, 31f, HONEY, Pen.RIGHT, 68f)
                }
            } else caption("Resistances unavailable", 310f, y + 402, 34f, MUTED, Pen.CENTER)
        } else {
            val gp = when (i) { 0 -> d.gpA; 1 -> d.gpB; else -> d.gpC }
            val exp = if (info) d.exp(i).toString() + "/1000" else "--"
            caption("EXP", 59f, y + 141, 32f, MUTED)
            caption(exp, 304f, y + 141, 34f, HONEY, Pen.RIGHT, 176f)
            caption("GP", 335f, y + 141, 32f, MUTED)
            caption(if (info) gp.toString() else "--", 558f, y + 141, 34f, HONEY, Pen.RIGHT, 172f)
            if (info) gauge(62f, y + 166, 493f, d.exp(i), 1000, AQUA)
            if (stats) {
                val physical = intArrayOf(d.atk(i), d.def(i), d.acc(i), d.eva(i))
                val magical = intArrayOf(d.magicAtk(i), d.magicDef(i), d.magicAcc(i), d.magicEva(i))
                for (k in 0 until 4) {
                    val x = 257f + k * 89
                    caption(STATS[k], x, y + 225, 33f, MUTED, Pen.CENTER)
                    caption(physical[k].toString(), x, y + 271, 36f, HONEY, Pen.CENTER, 84f)
                    caption(magical[k].toString(), x, y + 315, 36f, HONEY, Pen.CENTER, 84f)
                }
                caption("Physical", 58f, y + 271, 33f, PAPER, width = 144f)
                caption("Magic", 58f, y + 315, 33f, PAPER)
            } else caption("Parameters unavailable", 310f, y + 274, 35f, MUTED, Pen.CENTER)
            line(54f, y + 342, 566f, y + 342, RIM)
            val effects = EFFECTS.filter { d.conditions(i) and (1 shl it.first) != 0 }.map { it.second }.toMutableList()
            if (d.hp(i) == 0 && "Down" !in effects) effects.add(0, "Down")
            if (effects.isEmpty()) caption("Normal", 310f, y + 403, 38f, HEALTH, Pen.CENTER)
            else {
                // Never compress all eleven conditions into a single line.
                val pages = (effects.size + 3) / 4
                val page = effectPage % pages
                effects.drop(page * 4).take(4).forEachIndexed { k, effect ->
                    caption(effect, 61f + (k % 2) * 248, y + 382 + (k / 2) * 41, 33f, HONEY, width = 201f)
                }
                if (pages > 1) {
                    caption("+", 552f, y + 400, 42f, HONEY, Pen.RIGHT)
                    onTap(40f, y + 340, 539f, 102f, false) { effectPage = (page + 1) % pages }
                }
            }
        }
        box(53f, y + 456, 513f, 75f, SELECT, 3f)
        line(54f, y + 456, 565f, y + 456, RIM)
        line(54f, y + 531, 565f, y + 531, RIM)
        if (native) picture("dh-pointer", 70f, y + 458, 56f, 56f) else jewel(91f, y + 494)
        caption(if (gear) "Status" else "Equipment", 316f, y + 509, 40f, PAPER, Pen.CENTER)
        onTap(36f, y + 443, 548f, 105f, false) { gear = !gear }
    }

    private fun inspect(d: DotHackInfectionFrame, i: Int) {
        clearChoice()
        // Compare loadouts without reopening Equipment for each portrait.
        gear = gear && memberSlot >= 0 && memberSlot != i
        memberSlot = if (memberSlot == i) -1 else i
        selectedMember = d.who(i)
        effectPage = 0
    }

    private fun Pen.partyTaps(d: DotHackInfectionFrame) {
        for (i in 0..2) if (d.who(i) != 0) {
            val y = at(87f + 189f * i)
            if (memberSlot == i) {
                if (native) picture("dh-pointer", 596f, y + 54 * tall, 57f, 57f)
                else jewel(613f, y + 84 * tall)
            }
            onTap(628f, y, 613f, 177f * tall, false) { inspect(d, i) }
        }
    }

    private val actionTitle: String
        get() = when {
            memberSlot >= 0 -> if (guide) "Back to skills" else "Back to map"
            guide -> "Back to map"
            else -> "Skills"
        }

    private fun changePage() {
        clearChoice()
        if (memberSlot >= 0) memberSlot = -1
        else {
            guide = !guide
            offset = 0
        }
    }

    // Mirrors ReadHelp. Only touch a record after its ID was checked against
    // this frame. Do not show fragments if an entry is absent or incomplete.
    internal fun helpText(d: DotHackInfectionFrame, index: Int): String {
        val count = d.skillCount
        if (count !in 1..20 || index !in 0 until count) return ""
        val first = (Field.Scene.ordinal - Field.Vehicle.ordinal) * 4
        val scalar = first + (Field.InFight.ordinal - Field.Miles.ordinal) * 4
        val capacity = scalar + 24 * (20 - count)
        fun byte(i: Int): Int {
            val word = when {
                i < first -> Field.Vehicle.ordinal + i / 4
                i < scalar -> Field.Miles.ordinal + (i - first) / 4
                else -> Field.Points.ordinal + GamePanelFrame.POINT_COUNT + 256 + count * 6 + (i - scalar) / 4
            }
            return (d.frame.values[word] ushr (i % 4 * 8)) and 255
        }
        var pos = count
        for (i in 0 until index) pos += byte(i)
        val size = byte(index)
        if (size !in 1..95 || pos + size > capacity) return ""
        return buildString {
            for (i in pos until pos + size) {
                val c = byte(i)
                if (c !in 32..126) return ""
                append(c.toChar())
            }
        }
    }

    private fun Pen.effect(text: String, y: Float, height: Float) {
        window(38f, y, 787f, height)
        if (native) tabWord("EFFECT", 56f, y - 15, 196f, 42f)
        val split = if (text.length > 33)
            text.indices.filter { text[it] == ' ' }.minByOrNull { kotlin.math.abs(it * 2 - text.length) } else null
        if (split == null) {
            caption(text, 431f, y + height * .68f, 38f, PAPER, Pen.CENTER, 728f)
        } else {
            caption(text.substring(0, split), 431f, y + height * .49f, 33f, PAPER, Pen.CENTER, 726f)
            caption(text.substring(split + 1), 431f, y + height * .81f, 33f, PAPER, Pen.CENTER, 726f)
        }
    }

    private fun Pen.bracelet(d: DotHackInfectionFrame, y: Float, h: Float) {
        window(38f, y, 334f, h)
        tabWord("INFECTION", 56f, y - 15, 250f, 46f)
        val pct = d.infection
        if (pct < 0) caption("--", 204f, y + h * .59f, 38f, PAPER, Pen.CENTER)
        else number(pct.toString() + "%", 205f, y + h * .45f, 32f, 34f, if (pct >= 75) CORAL else HONEY)
        gauge(70f, y + h * .75f, 268f, pct, 100, if (pct >= 75) CORAL else HEALTH)
        window(392f, y, 433f, h)
        // Use the core window only if the regular target row is occupied.
        val enemy = if (d.who(2) != 0 || (!guide && d.skillCount > 0)) target(d) else ""
        if (enemy.isNotEmpty()) {
            tabWord("TARGET", 410f, y - 15, 217f, 46f)
            caption(enemy, 607f, y + h * .56f, 34f, PAPER, Pen.CENTER, 372f)
            caption("HP", 428f, y + h * .87f, 30f, MUTED)
            number("${d.targetHp}/${d.targetMax}", 662f, y + h * .77f, 24f, 26f, HONEY)
            return
        }
        tabWord("VIRUS CORE", 410f, y - 15, 277f, 46f)
        for (i in 0..2) {
            val cx = 432f + 134f * i
            val cy = y + h * .58f
            caption(('A' + i).toString(), cx, cy + 15, 39f, PAPER, Pen.CENTER)
            number(if (d.cores(i) < 0) "-" else d.cores(i).toString(), cx + 63, cy, 29f, 33f, HONEY)
        }
    }

    private fun Pen.footer(d: DotHackInfectionFrame) {
        val help = if (guide && pick in 0 until d.skillCount && pickedId == d.skillId(pick))
            helpText(d, pick) else ""
        if (native) {
            val y = at(672f)
            val h = 102f * tall
            if (help.isEmpty()) bracelet(d, y, h) else effect(help, y, h)
            window(846f, y, 390f, h)
            val cy = y + h / 2
            picture("dh-sel0", 863f, cy - 33, 52f, 66f)
            picture("dh-sel1", 915f, cy - 33, 252f, 66f)
            picture("dh-sel2", 1167f, cy - 33, 52f, 66f)
            picture("dh-pointer", 837f, cy - 55, 62f, 62f)
            caption(actionTitle, 1050f, cy + 17, 44f, PAPER, Pen.CENTER, 296f)
            onTap(834f, at(662f), 414f, 125f * tall, false) { changePage() }
            return
        }
        if (help.isNotEmpty()) effect(help, at(670f), 121f * tall) else fallbackBracelet(d)
        fallbackButton()
    }

    private fun Pen.fallbackBracelet(d: DotHackInfectionFrame) {
        window(32f, at(670f), 775f, 121f * tall)
        val risk = d.infection
        val colour = if (risk >= 75) CORAL else HONEY
        caption("INFECTION", 55f, at(719f), 32f, PAPER, width = 172f, bold = true)
        caption(if (risk < 0) "—" else "$risk%", 362f, at(721f), 44f, colour, Pen.RIGHT, 125f, true)
        gauge(55f, at(751f), 307f, risk, 100, colour)
        line(389f, at(688f), 389f, at(765f), RIM)
        val enemy = target(d)
        if (enemy.isNotEmpty()) {
            caption(enemy, 414f, at(716f), 33f, PAPER, width = 350f, bold = true)
            caption("HP  ${d.targetHp} / ${d.targetMax}", 414f, at(765f), 34f, HONEY, width = 350f)
            return
        }
        caption("VIRUS CORES", 414f, at(716f), 32f, PAPER, bold = true)
        for (i in 0..2) {
            val count = d.cores(i)
            caption("${'A' + i} ${if (count < 0) "–" else count.toString()}", 414f + i * 126f,
                at(765f), 39f, HONEY, width = 113f, bold = true)
        }
    }

    private fun Pen.fallbackButton() {
        window(830f, at(686f), 418f, 104f * tall)
        box(841f, at(698f), 396f, 74f * tall, AQUA, 2f)
        box(844f, at(698f) + 3, 390f, 74f * tall - 6, SELECT, 0f)
        // A small faceted pointer on the one selectable command.
        val cy = at(735f)
        line(833f, cy - 12, 868f, cy + 11, 0xff9198d2.toInt(), 12f)
        line(833f, cy - 17, 857f, cy - 11, PAPER, 9f)
        line(857f, cy - 11, 873f, cy + 15, 0xffd9e3ff.toInt(), 6f)
        caption(actionTitle, 1046f, cy + 16, 46f,
            PAPER, Pen.CENTER, 320f, true)
        onTap(830f, at(686f), 418f, 104f * tall, false) { changePage() }
    }

    private fun chooseSkill(d: DotHackInfectionFrame, index: Int) {
        if (index == pick) clearChoice()
        else if (index in 0 until d.skillCount) {
            pick = index
            pickedId = d.skillId(index)
        }
    }

    private fun Pen.skillGuide(d: DotHackInfectionFrame, y: Float) {
        window(32f, y, 556f, 556f, 70f)
        val count = d.skillCount.coerceIn(0, 20)
        val start = if (offset < count) offset else 0
        if (native) tabWord("EQUIPPED", 48f, y - 14, 275f, 51f)
        else {
            tab(44f, y + 8, 256f)
            caption("EQUIPPED", 172f, y + 46, 34f, PAPER, Pen.CENTER, bold = true)
        }
        caption("SP", 558f, y + 50, 34f, PAPER, Pen.RIGHT, bold = true)
        if (count == 0) {
            caption("No skill data", 310f, y + 217f, 40f, MUTED, Pen.CENTER)
            return
        }
        // Keep three thumb-sized rows and a separate pager even at minimum height.
        for (index in start until minOf(count, start + 3)) {
            val cost = d.skillCost(index)
            val top = y + 50f + (index - start) * 101f
            val baseline = top + 65f
            val short = cost > d.sp(0)
            val selected = index == pick
            if (selected) {
                box(45f, top + 10, 529f, 81f, SELECT, 0f)
                if (native) picture("dh-pointer", 42f, baseline - 42, 47f, 47f) else jewel(66f, baseline - 14)
            } else if (index + 1 < minOf(count, start + 3))
                line(62f, top + 100, 558f, top + 100, GRID, 2f)
            val left = if (selected) 96f else 60f
            caption(d.skillName(index), left, baseline, 40f, if (selected) HONEY else PAPER, width = 423f - left)
            if (native) number(if (short) "! $cost" else cost.toString(), 500f, baseline - 14, 26f, 31f,
                if (short) CORAL else 0xffffff90.toInt())
            else caption(if (short) "!  $cost" else cost.toString(), 558f, baseline, 40f,
                if (short) CORAL else MUTED, Pen.RIGHT, 120f, true)
            onTap(38f, top, 540f, 100.5f, false) { chooseSkill(d, index) }
        }
        if (count > 3) {
            box(46f, y + 366, 528f, 74f, SELECT, 0f)
            caption("More skills    ${start / 3 + 1}/${(count + 2) / 3}   >", 73f, y + 417, 34f, PAPER)
            onTap(32f, y + 353, 556f, 100.5f, false) {
                clearChoice()
                offset = if (start + 3 < count) start + 3 else 0
            }
        } else caption("Current SP   ${d.sp(0)} / ${d.spMax(0)}", 310f, y + 416, 34f, MUTED, Pen.CENTER, 500f)
        line(54f, y + 452, 566f, y + 452, RIM, 2f)
        jewel(310f, y + 452)
        val remaining = if (pick in 0 until count) d.sp(0) - d.skillCost(pick) else null
        val message = when {
            remaining == null -> "Tap a skill for details"
            d.area == 0 -> "Unavailable in town"
            d.hp(0) == 0 -> "Player down"
            remaining < 0 -> "Need ${-remaining} more SP"
            else -> "SP after use   $remaining"
        }
        caption(message, 310f, y + 511f, 38f, if (remaining != null && remaining < 0) CORAL else HONEY,
            Pen.CENTER, 484f)
    }

    private companion object {
        val SLICES = intArrayOf(2, 6, 3, 8, 1, 9, 4, 7, 5)
        val JOBS = arrayOf("Twin Blade", "Blademaster", "Heavy Blade", "Heavy Axeman", "Long Arm", "Wavemaster")
        val GEAR = arrayOf("Weapon", "Head", "Body", "Hands", "Legs")
        val STATS = arrayOf("ATK", "DEF", "ACC", "EVA")
        val ATTRIBUTES = arrayOf("Earth", "Water", "Fire", "Wood", "Thunder", "Darkness")
        val ELEMENTS = arrayOf("Earth", "Water", "Fire", "Wood", "Thunder", "Dark", "Body", "Mind")
        const val NIGHT = 0xff07162a.toInt()
        const val SHADOW = 0xff010914.toInt()
        const val EDGE = 0xff154967.toInt()
        const val GLASS = 0xff0b2e43.toInt()
        const val STRIPE = 0xff163f57.toInt()
        const val RIM = 0xff6c9ab2.toInt()
        const val BEVEL = 0xff175480.toInt()
        const val TRACK = 0xff263e54.toInt()
        const val CHART = 0xff0b2338.toInt()
        const val GRID = 0x375799b9
        const val PAPER = 0xfff6f8ff.toInt()
        const val MUTED = 0xffbfd8ec.toInt()
        const val AQUA = 0xff15cfd4.toInt()
        const val SELECT = 0xff084c5f.toInt()
        const val HEALTH = 0xff59ef96.toInt()
        const val SPIRIT = 0xff5c9df9.toInt()
        const val HONEY = 0xffffdf75.toInt()
        const val CORAL = 0xffff8474.toInt()
        val HEIGHTS = intArrayOf(CHART, 0xff164555.toInt(), 0xff297171.toInt(), 0xff5eae90.toInt())
        val FLOOR = intArrayOf(0, 0xff4a3b15.toInt(), 0xfffa230e.toInt(), 0xff142aff.toInt())
        val ROOMS = intArrayOf(CHART, 0xff429897.toInt(), HONEY, CORAL)
        val EFFECTS = listOf(0 to "Down", 14 to "Paralysis", 13 to "Poison", 9 to "Sleep", 10 to "Confusion",
            11 to "Charm", 8 to "Curse", 16 to "Slow", 12 to "HP regen", 7 to "SP regen", 15 to "Speed")
    }
}
