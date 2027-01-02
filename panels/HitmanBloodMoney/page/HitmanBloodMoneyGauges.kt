// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Bitmap
import android.graphics.Color
import android.graphics.LinearGradient
import android.graphics.Paint
import android.graphics.Shader
import kotlin.math.abs
import kotlin.math.min
import kotlin.math.roundToInt
import kotlin.math.sin
import kotlin.math.sqrt

/**
 * Hitman: Blood Money (USA, SLUS-21108). Full 1:1 in-game slate-olive floorplan map rasterized from
 * CIngameMap's SMapGroup meshes with extracted PS2 mapicons atlas, live room labels, flashing targets
 * and POI markers, tap-to-cycle zoom, in-game Health & dynamic Suspicion HUD, equipped weapon/item,
 * live Projected Rank, and mission elapsed timer.
 */
internal class HitmanBloodMoneyGauges : GameGauges() {
    /** Reload floorplan map (bit 4) and refresh mission OSD weapon sprites (bit 1) on floor/level change; weapon sprites stay cached by ID with no flicker or desync. */
    override val ofScene: Int get() = (GamePanelNative.DISC_PART shl 4) or (GamePanelNative.DISC_PART shl 1)
    override fun stays(name: String): Boolean = name != "map" && name != "mapbounds" && name != "maplabels"

    /** Key out opaque black background pixels on the PS2 mapicons atlas so icons blend cleanly onto the map. */
    override fun recolour(name: String, pixels: IntArray) {
        if (name != "mapicons") return
        for (i in pixels.indices) {
            val c = pixels[i]
            val r = (c ushr 16) and 0xff
            val g = (c ushr 8) and 0xff
            val b = c and 0xff
            if (r < 18 && g < 18 && b < 18) pixels[i] = 0
        }
    }

    /** Auto-crop transparent padding on healthbar and weapon sprites so they fill/center cleanly. */
    override fun pictures(textures: Map<String, Bitmap>): Map<String, Bitmap> {
        var out: MutableMap<String, Bitmap>? = null
        for ((key, src) in textures) {
            if (key != "healthbar" && !key.startsWith("weapon")) continue
            val cropped = cropTransparent(src) ?: continue
            if (out == null) out = textures.toMutableMap()
            out[key] = cropped
        }
        return out ?: textures
    }

    private fun cropTransparent(src: Bitmap): Bitmap? {
        val w = src.width
        val h = src.height
        val px = IntArray(w * h)
        src.getPixels(px, 0, w, 0, 0, w, h)
        var minX = w
        var minY = h
        var maxX = -1
        var maxY = -1
        for (y in 0 until h) {
            val row = y * w
            for (x in 0 until w) {
                if ((px[row + x] ushr 24) >= 24) {
                    if (x < minX) minX = x
                    if (x > maxX) maxX = x
                    if (y < minY) minY = y
                    if (y > maxY) maxY = y
                }
            }
        }
        if (maxX < minX || maxY < minY) return null
        val cw = maxX - minX + 1
        val ch = maxY - minY + 1
        if (cw == w && ch == h) return null
        return Bitmap.createBitmap(src, minX, minY, cw, ch)
    }

    override fun needed(v: GamePanelFrame): List<String> {
        val sid = v[Field.Selected]
        return if (v.value(FLAGS) and HAS_WEAPON != 0 && sid in 0 until SPRITE_COUNT) {
            NEEDED_UNARMED + "weapon$sid"
        } else {
            NEEDED_UNARMED
        }
    }

    /** Keep crosshairs, action/pickup/container menus, subtitles, and hints on the main screen. */
    override fun draws(pictures: Pictures): Set<Item> = setOf(Item.Health, Item.Weapon, Item.Compass)

    override val bar = BarColours(0xff09090a.toInt(), 0xfff2f2f2.toInt(), 0xffe5484d.toInt())

    private val backdrop = Paint().apply {
        shader = LinearGradient(0f, 0f, 0f, GamePanelFit.HEIGHT, 0xff0e0e10.toInt(), 0xff060607.toInt(), Shader.TileMode.CLAMP)
    }

    private data class MapLabel(val eastDm: Float, val northDm: Float, val text: String)

    private var cachedLabelSource: FloatArray? = null
    private var cachedLabels: List<MapLabel> = emptyList()
    private var cachedRatingSource: FloatArray? = null
    private var cachedRatings: Array<String>? = null
    private var zoomIndex = 1 // 0=35m, 1=75m, 2=130m

    override fun reset() {
        cachedLabelSource = null
        cachedLabels = emptyList()
        cachedRatingSource = null
        cachedRatings = null
    }

    private fun decodeRatings(nums: FloatArray?): Array<String>? {
        if (nums === cachedRatingSource) return cachedRatings
        cachedRatingSource = nums
        if (nums == null || nums.size < 49 * 12) {
            cachedRatings = null
            return null
        }
        val sb = StringBuilder(24)
        cachedRatings = Array(49) { i ->
            val base = i * 12
            sb.setLength(0)
            for (k in 0 until 12) {
                val pair = nums[base + k].roundToInt()
                val c0 = pair and 0xff
                val c1 = (pair ushr 8) and 0xff
                if (c0 == 0) break
                sb.append(c0.toChar())
                if (c1 == 0) break
                sb.append(c1.toChar())
            }
            sb.toString()
        }
        return cachedRatings
    }

    private fun decodeMapLabels(nums: FloatArray?): List<MapLabel> {
        if (nums === cachedLabelSource) return cachedLabels
        cachedLabelSource = nums
        if (nums == null || nums.isEmpty()) {
            cachedLabels = emptyList()
            return cachedLabels
        }
        val count = nums[0].roundToInt().coerceIn(0, 32)
        val out = ArrayList<MapLabel>(count)
        val sb = StringBuilder(24)
        for (i in 0 until count) {
            val base = 1 + i * 14
            if (base + 14 > nums.size) break
            sb.setLength(0)
            for (k in 0 until 12) {
                val pair = nums[base + 2 + k].roundToInt()
                val c0 = pair and 0xff
                val c1 = (pair ushr 8) and 0xff
                if (c0 == 0) break
                sb.append(c0.toChar())
                if (c1 == 0) break
                sb.append(c1.toChar())
            }
            if (sb.isNotEmpty()) out.add(MapLabel(nums[base], nums[base + 1], sb.toString()))
        }
        cachedLabels = out
        return out
    }

    override fun Pen.ground() = canvas.drawPaint(backdrop)

    override fun Pen.draw(v: GamePanelFrame) {
        val top = at(14f)
        val bottom = at(786f)
        val totalH = bottom - top

        inGameMapPanel(v, 20f, top, 640f, totalH)

        val rightX = 680f
        val rightW = 580f
        val gap = 16f
        val statusH = totalH * 0.37f
        val weaponH = totalH * 0.40f
        val intelH = totalH - statusH - weaponH - gap * 2

        statusPanel(v, rightX, top, rightW, statusH)
        weaponPanel(v, rightX, top + statusH + gap, rightW, weaponH)
        intelPanel(v, rightX, top + statusH + weaponH + gap * 2, rightW, intelH)
    }

    private fun GamePanelFrame.value(at: Int) = values[Field.Points.ordinal + at]

    /** Authentic Blood Money menu panel: sharp 0px corners, steel hairline border, optional crimson or dark header. */
    private fun Pen.bmPanel(x: Float, y: Float, w: Float, h: Float, headerH: Float = 0f, redHeader: Boolean = true) {
        box(x, y, w, h, PANEL_BORDER, 0f)
        box(x + 2f, y + 2f, w - 4f, h - 4f, PANEL_BG, 0f)
        if (headerH > 0f) {
            box(x + 2f, y + 2f, w - 4f, headerH, if (redHeader) HEADER_RED else HEADER_DARK, 0f)
            box(x + 2f, y + 2f, w - 4f, 3f, if (redHeader) HEADER_RED_HI else PANEL_BORDER, 0f)
            box(x + 2f, y + 2f + headerH, w - 4f, 2f, PANEL_BORDER, 0f)
        }
    }

    // ---- 1. Left column: Full 1:1 Dark Slate-Olive In-Game Map ----

    private fun Pen.inGameMapPanel(v: GamePanelFrame, mapX: Float, mapY: Float, mapW: Float, mapH: Float) {
        val heading = ((v[Field.Facing] % 360) + 360) % 360
        val rangeMetres = ZOOM_RANGES[zoomIndex]

        val cx = mapX + mapW / 2
        val cy = mapY + mapH / 2
        val halfSpan = min(mapW, mapH) / 2

        // Beveled slate monitor frame matching Blood Money's SELECT map screen.
        box(mapX, mapY, mapW, mapH, MAP_OUTER_FRAME, 0f)
        box(mapX + 6f, mapY + 6f, mapW - 12f, mapH - 12f, MAP_INNER_BEVEL, 0f)
        box(mapX + 10f, mapY + 10f, mapW - 20f, mapH - 20f, MAP_BG, 0f)

        // Square architectural grid matching the in-game map.
        val gridStep = 44f
        var gx = cx - gridStep * 8
        while (gx <= mapX + mapW - 12f) {
            if (gx >= mapX + 12f) line(gx, mapY + 10f, gx, mapY + mapH - 10f, MAP_GRID, 1.5f)
            gx += gridStep
        }
        var gy = cy - gridStep * 12
        while (gy <= mapY + mapH - 12f) {
            if (gy >= mapY + 12f) line(mapX + 10f, gy, mapX + mapW - 10f, gy, MAP_GRID, 1.5f)
            gy += gridStep
        }
        line(mapX + 10f, cy, mapX + mapW - 10f, cy, MAP_AXIS, 2f)
        line(cx, mapY + 10f, cx, mapY + mapH - 10f, MAP_AXIS, 2f)

        val maxDm = rangeMetres * 10f
        val scale = (halfSpan - 18f) / maxDm
        // Scale map icons & labels smoothly with zoom (35 m -> 1.46x, 75 m -> 1.0x, 130 m -> 0.76x).
        val iconZoom = sqrt(75f / rangeMetres.toFloat())

        canvas.save()
        canvas.clipRect(mapX + 10f, mapY + 10f, mapX + mapW - 10f, mapY + mapH - 10f)

        // 1:1 software-rasterized floorplan bitmap aligned to Hitman's map-space (East, North) in decimetres.
        val bounds = pictures.numbers("mapbounds")
        if (bounds != null && bounds.size >= 3 && bounds[2] > 10f && "map" in pictures) {
            val mapEastDm = bounds[0] / 10f
            val mapNorthDm = bounds[1] / 10f
            val mapSpanDm = bounds[2] / 10f
            val drawSize = mapSpanDm * scale
            val dx = (mapEastDm - v[Field.East]) * scale
            val dy = -(mapNorthDm - v[Field.North]) * scale
            picture("map", cx + dx - drawSize / 2, cy + dy - drawSize / 2, drawSize, drawSize)
        }

        // In-game room labels from CIngameMap::m_rtTexts (cached per floor to avoid per-frame allocations).
        val labels = decodeMapLabels(pictures.numbers("maplabels"))
        if (labels.isNotEmpty()) {
            val lblSize = (22f * iconZoom).coerceIn(17f, 28f)
            for (lbl in labels) {
                val lx = cx + (lbl.eastDm - v[Field.East]) * scale
                val ly = cy - (lbl.northDm - v[Field.North]) * scale
                if (lx < mapX - 80f || lx > mapX + mapW + 80f || ly < mapY - 30f || ly > mapY + mapH + 30f) continue
                label(lbl.text, lx + 1.5f, ly + 1.5f, lblSize, 0xc0101412.toInt(), Pen.CENTER, bold = true)
                label(lbl.text, lx, ly, lblSize, IVORY, Pen.CENTER, bold = true)
            }
        }

        // Live CIngameMap icons (North-Up, locked 1:1 to the floorplan bitmap).
        val count = v[Field.Nearby].coerceIn(0, GamePanelFrame.CROWD_COUNT / MARK_SIZE)
        val maxDistSq = (maxDm * 1.45f).let { it * it }
        for (i in 0 until count) {
            val mark = RadarIcon(v, i)
            val rx = mark.rightDm.toFloat()
            val az = mark.aheadDm.toFloat()
            if (rx * rx + az * az > maxDistSq) continue
            val mx = cx + rx * scale
            val my = cy - az * scale
            if (mx < mapX - 24f || mx > mapX + mapW + 24f || my < mapY - 24f || my > mapY + mapH + 24f) continue
            drawMapIcon(mx, my, mark, iconZoom)
        }

        // Agent 47 center icon rotated to live facing on the North-Up map.
        val hitmanDeg = heading.toFloat()
        if (!drawAtlasIcon(cx, cy, ICON_HITMAN, 34f * iconZoom, hitmanDeg, ICON_HITMAN_GREEN, 0xff)) {
            drawHollowMarker(cx, cy, 13f * iconZoom, ICON_HITMAN_GREEN, hitmanDeg)
        }

        canvas.restore()

        // In-game map overlays: floor title (top-left), always-on N/E/S/W compass rose (top-right), zoom footer (bottom).
        val rawFloor = unpackAscii(v, FLOOR_NAME, FLOOR_NAME_WORDS)
        val floorTitle = rawFloor.substringAfterLast('/').ifEmpty { "MAP" }
        val floorSize = if (floorTitle.any { it.isDigit() }) 32f else 28f
        label(floorTitle, mapX + 26f, mapY + 50f, floorSize, IVORY, bold = true, width = mapW - 180f)

        drawCompassRose(mapX + mapW - 72f, mapY + 78f)

        label("TAP TO ZOOM", mapX + 26f, mapY + mapH - 24f, 26f, MAP_FOOTER_DIM, bold = true)
        label("${rangeMetres} m", mapX + mapW - 26f, mapY + mapH - 24f, 32f, IVORY, Pen.RIGHT, bold = true)

        // Tap anywhere on the map to cycle zoom range (35m / 75m / 130m).
        onTap(mapX, mapY, mapW, mapH, holds = false) {
            zoomIndex = (zoomIndex + 1) % ZOOM_RANGES.size
        }
    }

    private fun Pen.drawCompassRose(cx: Float, cy: Float) {
        val r = 18f
        stroke(MAP_ROSE, 2.2f)
        canvas.drawCircle(cx, cy, r, paint)
        line(cx, cy - r - 6f, cx, cy + r + 6f, MAP_ROSE, 2.2f)
        line(cx - r - 6f, cy, cx + r + 6f, cy, MAP_ROSE, 2.2f)
        disc(cx, cy, 3f, IVORY)
        label("N", cx, cy - r - 10f, 26f, IVORY, Pen.CENTER, bold = true)
        label("S", cx, cy + r + 32f, 26f, SILVER, Pen.CENTER, bold = true)
        label("W", cx - r - 24f, cy + 9f, 26f, SILVER, Pen.CENTER, bold = true)
        label("E", cx + r + 24f, cy + 9f, 26f, SILVER, Pen.CENTER, bold = true)
    }

    private fun Pen.drawMapIcon(x: Float, y: Float, mark: RadarIcon, zoom: Float) {
        val baseAlpha = if (mark.floorRel == 0) 0xff else 0x70
        val flashes = mark.icon == ICON_TARGET || mark.icon == ICON_OPT_TARGET || mark.icon == ICON_INTEREST
        val pulse = if (flashes) {
            0.5f + 0.5f * sin((System.currentTimeMillis() % 60_000L) * 0.010f).toFloat()
        } else {
            1f
        }
        val alphaByte = if (flashes) (baseAlpha * (0.28f + 0.72f * pulse)).roundToInt().coerceIn(0x28, 0xff) else baseAlpha
        val pulseScale = if (flashes) 0.94f + 0.18f * pulse else 1f
        val tint = iconTint(mark.icon)
        val size = iconDisplaySize(mark.icon) * zoom * pulseScale
        val rot = if (iconRotates(mark.icon)) mark.facingDeg.toFloat() else 0f

        if (drawAtlasIcon(x, y, mark.icon, size, rot, tint, alphaByte)) return

        val alpha = alphaByte shl 24
        when (mark.icon) {
            ICON_TARGET, ICON_OPT_TARGET ->
                drawHollowMarker(x, y, 13f * zoom * pulseScale, alpha or (CRIMSON_BRIGHT and 0xffffff), mark.facingDeg.toFloat())
            ICON_INTEREST -> {
                val r = 13f * zoom * pulseScale
                val c = alpha or (ICON_GUARD_AMBER and 0xffffff)
                stroke(c, 3f)
                canvas.drawCircle(x, y, r, paint)
                label("!", x, y + r * 0.45f, 22f * zoom * pulseScale, c, Pen.CENTER, bold = true)
            }
            ICON_TARGET_DEAD, ICON_OPT_TARGET_DEAD -> {
                val c = alpha or (DIM_ICON and 0xffffff)
                val r = 7f * zoom
                line(x - r, y - r, x + r, y + r, c, 3f)
                line(x + r, y - r, x - r, y + r, c, 3f)
            }
            ICON_ENEMY -> drawHollowMarker(x, y, 11f * zoom, alpha or (ICON_GUARD_AMBER and 0xffffff), mark.facingDeg.toFloat())
            ICON_POLICE -> drawHollowMarker(x, y, 11f * zoom, alpha or (ICON_POLICE_BLUE and 0xffffff), mark.facingDeg.toFloat())
            ICON_VIP -> drawHollowMarker(x, y, 10f * zoom, alpha or (IVORY and 0xffffff), mark.facingDeg.toFloat())
            ICON_NEUTRAL -> drawHollowMarker(x, y, 9f * zoom, alpha or (ICON_CIVILIAN and 0xffffff), mark.facingDeg.toFloat())
            ICON_EXIT -> box(x - 9f * zoom, y - 6f * zoom, 18f * zoom, 12f * zoom, alpha or (ICON_POLICE_BLUE and 0xffffff), 0f)
            ICON_PICKUP, ICON_ICA, ICON_GUARDQUARTERS -> disc(x, y, 8f * zoom, alpha or (ICON_GOLD and 0xffffff))
            ICON_STAIRS_UP, ICON_STAIRS_DOWN, ICON_STAIRS, ICON_ELEVATOR, ICON_LADDER, ICON_SEWER ->
                box(x - 6f * zoom, y - 6f * zoom, 12f * zoom, 12f * zoom, alpha or (IVORY and 0xffffff), 0f)
            ICON_ENEMY_DEAD, ICON_NEUTRAL_DEAD, ICON_POLICE_DEAD, ICON_VIP_DEAD ->
                disc(x, y, 4.5f * zoom, alpha or (DIM_ICON and 0xffffff))
            else -> disc(x, y, 6f * zoom, alpha or (MUTED and 0xffffff))
        }
    }

    /** Hollow circular marker with directional pointer tick matching Blood Money's in-game map icons. */
    private fun Pen.drawHollowMarker(x: Float, y: Float, radius: Float, color: Int, deg: Float) {
        canvas.save()
        canvas.translate(x, y)
        if (deg != 0f) canvas.rotate(deg)
        stroke(color, 3f)
        canvas.drawCircle(0f, 0f, radius, paint)
        line(0f, 0f, 0f, -radius - 6f, color, 3f)
        canvas.restore()
    }

    /** Draws one icon from the extracted PS2 mapicons atlas using exact s_aIconDefs UVs scaled to texture size. */
    private fun Pen.drawAtlasIcon(
        x: Float, y: Float, iconType: Int, size: Float, degrees: Float, tintRgb: Int, alphaByte: Int,
    ): Boolean {
        val tw = pictures.widthOf("mapicons") ?: return false
        val th = pictures.heightOf("mapicons") ?: return false
        val def = ICON_DEFS[iconType] ?: return false
        val sx = tw / 256f
        val sy = th / 256f
        val flipY = def.h < 0
        val srcLeft = (def.u * sx).roundToInt().coerceIn(0, tw - 1)
        val srcTop = ((if (flipY) def.v + def.h else def.v) * sy).roundToInt().coerceIn(0, th - 1)
        val srcRight = ((def.u + def.w) * sx).roundToInt().coerceIn(srcLeft + 1, tw)
        val srcBottom = ((if (flipY) def.v else def.v + def.h) * sy).roundToInt().coerceIn(srcTop + 1, th)
        val aspect = def.w.toFloat() / abs(def.h).toFloat()
        val dw = if (aspect >= 1f) size else size * aspect
        val dh = if (aspect >= 1f) size / aspect else size
        val color = if (tintRgb == 0) 0 else (alphaByte shl 24) or (tintRgb and 0xffffff)

        canvas.save()
        canvas.translate(x, y)
        if (degrees != 0f) canvas.rotate(degrees)
        if (flipY) canvas.scale(1f, -1f)
        val ok = pictures.part(canvas, "mapicons", srcLeft, srcTop, srcRight, srcBottom, -dw / 2, -dh / 2, dw, dh, color)
        canvas.restore()
        return ok
    }

    // ---- 2. Right top: In-Game Health & Dynamic Unsegmented Suspicion HUD with Symbols ----

    private fun Pen.statusPanel(v: GamePanelFrame, x: Float, y: Float, w: Float, h: Float) {
        bmPanel(x, y, w, h, headerH = 0f)
        box(x + 2f, y + 2f, w - 4f, 4f, HEADER_RED_HI, 0f)

        val pad = 22f
        val iconBox = 54f
        val barX = x + pad + iconBox + 14f
        val barW = w - pad * 2 - iconBox - 14f
        val meterH = pick(26f, 34f)

        val hp = v[Field.Health].coerceIn(0, 1000)
        val hpPct = if (hp > 0) ((hp + 5) / 10).coerceAtLeast(1) else 0
        // Blood Money's actual in-game suspicion meter (ZOSD::DrawDisguiseBar 0x3a3904) reads OSD_DISGUISE (+0x188) only.
        val suspicion = v.value(DISGUISE).coerceIn(0, 1000)

        // Health row with in-game medical cross symbol
        val hpRowY = y + h * 0.30f
        drawHealthSymbol(x + pad + iconBox / 2, hpRowY + meterH * 0.3f, iconBox, hpPct)
        label("HEALTH", barX, hpRowY - 10f, 26f, SILVER, bold = true)
        label("$hpPct%", x + w - pad, hpRowY - 10f, 32f, if (hpPct <= 25) CRIMSON_BRIGHT else IVORY, Pen.RIGHT, bold = true)
        drawHudBar(barX, hpRowY, barW, meterH, hp / 1000f, "healthbar", CRIMSON)

        // Suspicion row: completely empty when 0, smooth green -> yellow -> orange -> red when active.
        val suRowY = y + h * 0.72f
        val dynamicColor = suspicionColor(suspicion)
        val statusText = threatLabel(suspicion)
        drawSuspicionSymbol(x + pad + iconBox / 2, suRowY + meterH * 0.3f, iconBox, if (suspicion > 0) dynamicColor else MUTED)
        label("SUSPICION", barX, suRowY - 10f, 26f, SILVER, bold = true)
        label(statusText, x + w - pad, suRowY - 10f, 26f, if (suspicion > 0) dynamicColor else SUSP_GREEN, Pen.RIGHT, bold = true)
        drawHudBar(barX, suRowY, barW, meterH, suspicion / 1000f, null, dynamicColor)
    }

    private fun Pen.drawHealthSymbol(cx: Float, cy: Float, size: Float, hpPct: Int) {
        val half = size * 0.45f
        box(cx - half, cy - half, half * 2, half * 2, CRIMSON, 0f)
        box(cx - half + 2f, cy - half + 2f, half * 2 - 4f, half * 2 - 4f, 0xff1f1012.toInt(), 0f)
        val arm = size * 0.27f
        val thick = size * 0.15f
        val col = if (hpPct <= 25) CRIMSON_BRIGHT else IVORY
        box(cx - thick / 2, cy - arm, thick, arm * 2, col, 0f)
        box(cx - arm, cy - thick / 2, arm * 2, thick, col, 0f)
    }

    private fun Pen.drawSuspicionSymbol(cx: Float, cy: Float, size: Float, color: Int) {
        val half = size * 0.45f
        box(cx - half, cy - half, half * 2, half * 2, color, 0f)
        box(cx - half + 2f, cy - half + 2f, half * 2 - 4f, half * 2 - 4f, 0xff161618.toInt(), 0f)
        stroke(color, 2.5f)
        canvas.drawCircle(cx, cy, size * 0.29f, paint)
        box(cx - 2.5f, cy - size * 0.17f, 5f, size * 0.19f, color, 0f)
        box(cx - 2.5f, cy + size * 0.08f, 5f, 5f, color, 0f)
    }

    private fun Pen.drawHudBar(
        x: Float, y: Float, w: Float, h: Float, ratio: Float, textureName: String?, fallbackColor: Int,
    ) {
        box(x, y, w, h, PANEL_BORDER, 0f)
        box(x + 2f, y + 2f, w - 4f, h - 4f, TRACK, 0f)
        val clamped = ratio.coerceIn(0f, 1f)
        if (clamped <= 0f) return
        val fillW = ((w - 4f) * clamped).coerceAtLeast(6f)

        val tw = textureName?.let { pictures.widthOf(it) }
        val th = textureName?.let { pictures.heightOf(it) }
        if (textureName != null && tw != null && th != null && tw > 0 && th > 0) {
            canvas.save()
            canvas.clipRect(x + 2f, y + 2f, x + 2f + fillW, y + h - 2f)
            picture(textureName, x + 2f, y + 2f, w - 4f, h - 4f)
            canvas.restore()
        } else {
            box(x + 2f, y + 2f, fillW, h - 4f, fallbackColor, 0f)
        }
    }

    // ---- 3. Right middle: Equipped Item/Weapon Box with Cleanly Sized, Centered Sprite & Ammo ----

    private fun Pen.weaponPanel(v: GamePanelFrame, x: Float, y: Float, w: Float, h: Float) {
        val hdrH = 46f
        bmPanel(x, y, w, h, hdrH, redHeader = true)
        val pad = 22f
        val flags = v.value(FLAGS)
        val hasWeapon = flags and HAS_WEAPON != 0
        val hasBullets = flags and HAS_BULLETS != 0

        val rawWeapon = if (hasWeapon) unpackAscii(v, WEAPON_NAME, WEAPON_NAME_WORDS) else ""
        val weaponName = when {
            !hasWeapon -> "UNARMED"
            rawWeapon.isNotEmpty() -> rawWeapon
            else -> fallbackWeaponName(v[Field.Selected])
        }

        label("EQUIPPED", x + pad, y + 34f, 26f, SILVER, bold = true)
        val weaponSize = if (weaponName.any { it.isDigit() }) 32f else 28f
        label(weaponName, x + w - pad, y + 34f, weaponSize, IVORY, Pen.RIGHT, bold = true, width = w - pad * 2 - 170f)

        val artX = x + pad
        val artY = y + hdrH + 14f
        val artW = w - pad * 2
        val artH = (y + h - 14f - artY).coerceAtLeast(60f)

        box(artX, artY, artW, artH, PANEL_BORDER, 0f)
        box(artX + 2f, artY + 2f, artW - 4f, artH - 4f, WEAPON_TRAY, 0f)

        if (hasWeapon) {
            val weaponKey = "weapon${v[Field.Selected]}"
            val tw = pictures.widthOf(weaponKey)
            val th = pictures.heightOf(weaponKey)
            if (tw != null && th != null && tw > 0 && th > 0) {
                // Keep the PS2 sprite neatly sized and centered (never over-stretched/pixelated).
                val maxW = min(artW * 0.56f, 220f)
                val maxH = min(artH * 0.68f, 120f)
                val scale = min(maxW / tw, maxH / th)
                val dw = tw * scale
                val dh = th * scale
                picture(weaponKey, artX + (artW - dw) / 2, artY + (artH - dh) / 2, dw, dh)
            }
            if (hasBullets) {
                val clip = v[Field.Clip].coerceAtLeast(0)
                val reserve = v[Field.Reserve].coerceAtLeast(0)
                label("$clip / $reserve", artX + artW - 16f, artY + artH - 16f, 40f, IVORY, Pen.RIGHT, bold = true, width = artW - 32f)
            }
        }
    }

    // ---- 4. Right bottom: TARGETS | RANK | TIME ----

    private fun Pen.intelPanel(v: GamePanelFrame, x: Float, y: Float, w: Float, h: Float) {
        val gap = 12f
        val targetsW = w * 0.25f
        val timeW = w * 0.27f
        val rankW = w - targetsW - timeW - gap * 2

        val alive = v.value(TARGETS_ALIVE)
        val total = v.value(TARGETS_TOTAL)
        val ratingCode = v.value(RATING)
        val elapsedSec = v[Field.LapTime].coerceAtLeast(0)

        val targetVal = when {
            total <= 0 -> "NONE"
            alive <= 0 -> "CLEAR"
            else -> "$alive / $total"
        }
        val targetColor = if (total > 0 && alive == 0) IVORY else CRIMSON_BRIGHT
        intelCell(x, y, targetsW, h, "TARGETS", targetVal, targetColor, redHeader = false)

        val rankName = ratingNameOf(ratingCode, decodeRatings(pictures.numbers("ratings")))
        val rankColor = when {
            ratingCode == 0 -> IVORY
            (ratingCode ushr 4) <= 1 && (ratingCode and 0xf) <= 2 -> SUSP_YELLOW
            else -> CRIMSON_BRIGHT
        }
        intelCell(x + targetsW + gap, y, rankW, h, "RANK", rankName, rankColor, redHeader = true)

        val mins = elapsedSec / 60
        val secs = elapsedSec % 60
        val secStr = secs.toString().padStart(2, '0')
        val timeVal = if (mins >= 60) {
            "${mins / 60}:${(mins % 60).toString().padStart(2, '0')}:$secStr"
        } else {
            "${mins.toString().padStart(2, '0')}:$secStr"
        }
        intelCell(x + targetsW + rankW + gap * 2, y, timeW, h, "TIME", timeVal, IVORY, redHeader = false)
    }

    private fun Pen.intelCell(
        x: Float, y: Float, w: Float, h: Float, title: String, value: String, color: Int, redHeader: Boolean,
    ) {
        val hdrH = 40f
        bmPanel(x, y, w, h, hdrH, redHeader)
        val cx = x + w / 2
        label(title, cx, y + 30f, 26f, IVORY, Pen.CENTER, bold = true, width = w - 12f)
        val hasDigit = value.any { it.isDigit() }
        val valSize = if (hasDigit) 34f else 28f
        label(value, cx, y + hdrH + (h - hdrH) * 0.65f, valSize, color, Pen.CENTER, bold = true, width = w - 14f)
    }

    internal class RadarIcon(v: GamePanelFrame, at: Int) {
        private val pos = v.values[CROWD + at * MARK_SIZE]
        private val meta = v.values[CROWD + at * MARK_SIZE + 1]
        val rightDm = pos shr 16
        val aheadDm = pos.toShort().toInt()
        val icon = meta and 0x3f
        val floorRel = (meta ushr 6) and 0x3
        val facingDeg = (meta ushr 10) and 0x1ff
    }

    internal data class AtlasIconDef(val u: Int, val v: Int, val w: Int, val h: Int, val rotates: Boolean)

    internal companion object {
        private const val SPRITE_COUNT = 17
        private val NEEDED_UNARMED = listOf("healthbar", "mapicons", "map", "ratings")

        // Indices into Field.Points matching GamePanels.h (HITMAN_*).
        const val FLAGS = 0
        const val TENSION = 1
        const val DISGUISE = 2
        const val VISIBILITY = 3
        const val LEVEL = 4
        const val WITNESSES = 5
        const val TARGETS_ALIVE = 6
        const val TARGETS_TOTAL = 7
        const val OBJ_DONE = 8
        const val OBJ_TOTAL = 9
        const val WEAPON_NAME = 10
        const val WEAPON_NAME_WORDS = 6
        const val RATING = 16
        const val FLOOR = 17
        const val FLOOR_NAME = 18
        const val FLOOR_NAME_WORDS = 6

        const val HAS_COMPASS = 1 shl 0
        const val HAS_WEAPON = 1 shl 1
        const val HAS_BULLETS = 1 shl 2
        const val M13_ONLY_HEALTH = 1 shl 3

        const val MARK_SIZE = 2
        val CROWD = Field.Points.ordinal + GamePanelFrame.POINT_COUNT

        // CMapObject::EIconType values from SLUS-21108 s_aIconDefs (0x005aa778)
        const val ICON_SEWER = 0
        const val ICON_LADDER = 1
        const val ICON_INTEREST = 2
        const val ICON_POWER = 3
        const val ICON_ELEVATOR = 4
        const val ICON_VEHICLE = 5
        const val ICON_STAIRS_DOWN = 6
        const val ICON_STAIRS_UP = 7
        const val ICON_EXIT = 8
        const val ICON_PICKUP = 9
        const val ICON_HITMAN = 10
        const val ICON_ENEMY = 11
        const val ICON_NEUTRAL = 12
        const val ICON_TARGET = 13
        const val ICON_ENEMY_DEAD = 16
        const val ICON_NEUTRAL_DEAD = 17
        const val ICON_TARGET_DEAD = 18
        const val ICON_POLICE = 20
        const val ICON_POLICE_DEAD = 21
        const val ICON_VIP = 23
        const val ICON_VIP_DEAD = 24
        const val ICON_STAIRS = 25
        const val ICON_ICA = 26
        const val ICON_GUARDQUARTERS = 27
        const val ICON_OPT_TARGET = 28
        const val ICON_OPT_TARGET_DEAD = 29

        val ZOOM_RANGES = intArrayOf(35, 75, 130)

        /** Exact UV rectangles in the 256x256 PS2 mapicons atlas from s_aIconDefs (0x005aa778). */
        val ICON_DEFS: Map<Int, AtlasIconDef> = mapOf(
            ICON_SEWER to AtlasIconDef(1, 0, 31, 31, false),
            ICON_LADDER to AtlasIconDef(32, 0, 31, 31, false),
            ICON_INTEREST to AtlasIconDef(32, 128, 47, 47, false),
            ICON_POWER to AtlasIconDef(96, 0, 31, 31, false),
            ICON_ELEVATOR to AtlasIconDef(128, 0, 31, 31, false),
            ICON_VEHICLE to AtlasIconDef(80, 72, 47, 47, true),
            ICON_STAIRS_DOWN to AtlasIconDef(64, 32, 63, 31, false),
            ICON_STAIRS_UP to AtlasIconDef(64, 64, 63, -31, false),
            ICON_EXIT to AtlasIconDef(160, 0, 63, 31, false),
            ICON_PICKUP to AtlasIconDef(63, 175, 63, 31, false),
            ICON_HITMAN to AtlasIconDef(144, 48, 63, 63, true),
            ICON_ENEMY to AtlasIconDef(144, 48, 63, 63, true),
            ICON_NEUTRAL to AtlasIconDef(144, 48, 63, 63, true),
            ICON_TARGET to AtlasIconDef(144, 48, 63, 63, true),
            ICON_ENEMY_DEAD to AtlasIconDef(144, 128, 63, 63, false),
            ICON_NEUTRAL_DEAD to AtlasIconDef(144, 128, 63, 63, false),
            ICON_TARGET_DEAD to AtlasIconDef(144, 128, 63, 63, false),
            ICON_POLICE to AtlasIconDef(144, 48, 63, 63, true),
            ICON_POLICE_DEAD to AtlasIconDef(144, 128, 63, 63, false),
            ICON_VIP to AtlasIconDef(144, 48, 63, 63, true),
            ICON_VIP_DEAD to AtlasIconDef(224, 48, 31, 31, false),
            ICON_STAIRS to AtlasIconDef(96, 32, 32, 31, false),
            ICON_ICA to AtlasIconDef(63, 175, 63, 31, false),
            ICON_GUARDQUARTERS to AtlasIconDef(223, 63, 31, 31, false),
            ICON_OPT_TARGET to AtlasIconDef(144, 48, 63, 63, true),
            ICON_OPT_TARGET_DEAD to AtlasIconDef(144, 128, 63, 63, false),
        )

        // Pure Blood Money Menu Palette (Obsidian/Charcoal + Blood Red + Crisp White)
        private const val PANEL_BG = 0xff121214.toInt()
        private const val PANEL_BORDER = 0xff3a3a3e.toInt()
        private const val HEADER_RED = 0xff8f1116.toInt()
        private const val HEADER_RED_HI = 0xffc41920.toInt()
        private const val HEADER_DARK = 0xff1c1c20.toInt()
        private const val TRACK = 0xff18181b.toInt()
        private const val WEAPON_TRAY = 0xff0c0c0e.toInt()

        // 1:1 Dark Slate-Olive In-Game Map colors
        private const val MAP_OUTER_FRAME = 0xff555d59.toInt()
        private const val MAP_INNER_BEVEL = 0xff232826.toInt()
        private const val MAP_BG = 0xff363e3b.toInt()
        private const val MAP_GRID = 0x44687470
        private const val MAP_AXIS = 0x661c221f
        private const val MAP_ROSE = 0xd9dce2df.toInt()
        private const val MAP_FOOTER_DIM = 0xbff4f4f2.toInt()

        // Icon tints matching Blood Money's in-game map
        private const val ICON_HITMAN_GREEN = 0xff52c464.toInt()
        private const val ICON_GUARD_AMBER = 0xffd99648.toInt()
        private const val ICON_POLICE_BLUE = 0xff627cf5.toInt()
        private const val ICON_CIVILIAN = 0xffc4ccc8.toInt()
        private const val ICON_GOLD = 0xffe5d162.toInt()
        private const val DIM_ICON = 0xff6e7471.toInt()

        // Dynamic Suspicion color stops (Green -> Yellow -> Orange -> Red)
        private const val SUSP_GREEN = 0xff38b84e.toInt()
        private const val SUSP_YELLOW = 0xffe6c229.toInt()
        private const val SUSP_ORANGE = 0xffe67e22.toInt()
        private const val SUSP_RED = 0xffd92128.toInt()

        private const val CRIMSON = 0xffb5141b.toInt()
        private const val CRIMSON_BRIGHT = 0xffe0242c.toInt()
        private const val IVORY = 0xfff4f4f2.toInt()
        private const val SILVER = 0xffb0b0b4.toInt()
        private const val MUTED = 0xff828288.toInt()

        private fun lerpColor(a: Int, b: Int, t: Float): Int {
            val f = t.coerceIn(0f, 1f)
            val r = (Color.red(a) + (Color.red(b) - Color.red(a)) * f).toInt()
            val g = (Color.green(a) + (Color.green(b) - Color.green(a)) * f).toInt()
            val bl = (Color.blue(a) + (Color.blue(b) - Color.blue(a)) * f).toInt()
            return Color.rgb(r, g, bl)
        }

        /** Smooth dynamic color across 0..1000 matching Blood Money's green -> yellow -> orange -> red meter. */
        fun suspicionColor(threat: Int): Int {
            val t = threat.coerceIn(0, 1000) / 1000f
            return when {
                t <= 0.35f -> lerpColor(SUSP_GREEN, SUSP_YELLOW, t / 0.35f)
                t <= 0.68f -> lerpColor(SUSP_YELLOW, SUSP_ORANGE, (t - 0.35f) / 0.33f)
                else -> lerpColor(SUSP_ORANGE, SUSP_RED, (t - 0.68f) / 0.32f)
            }
        }

        fun threatLabel(suspicion: Int): String = when {
            suspicion >= 750 -> "COVER BLOWN"
            suspicion >= 350 -> "ALERT"
            suspicion > 0 -> "SUSPICIOUS"
            else -> "SAFE"
        }

        fun ratingNameOf(code: Int, ratings: Array<String>?): String {
            val v = (code ushr 4).coerceIn(0, 6)
            val n = (code and 0xf).coerceIn(0, 6)
            return ratings?.getOrNull(v * 7 + n)?.takeIf { it.isNotEmpty() } ?: "\u2014"
        }

        fun iconRotates(icon: Int): Boolean = ICON_DEFS[icon]?.rotates == true

        fun iconDisplaySize(icon: Int): Float = when (icon) {
            ICON_INTEREST -> 40f
            ICON_TARGET, ICON_OPT_TARGET, ICON_HITMAN -> 36f
            ICON_ENEMY, ICON_POLICE, ICON_VIP, ICON_NEUTRAL -> 30f
            ICON_EXIT, ICON_PICKUP, ICON_ICA, ICON_STAIRS_UP, ICON_STAIRS_DOWN -> 34f
            else -> 26f
        }

        fun iconTint(icon: Int): Int = when (icon) {
            ICON_HITMAN -> ICON_HITMAN_GREEN
            ICON_TARGET, ICON_OPT_TARGET -> CRIMSON_BRIGHT
            ICON_ENEMY -> ICON_GUARD_AMBER
            ICON_POLICE -> ICON_POLICE_BLUE
            ICON_NEUTRAL -> ICON_CIVILIAN
            ICON_VIP -> IVORY
            ICON_ENEMY_DEAD, ICON_NEUTRAL_DEAD, ICON_TARGET_DEAD, ICON_POLICE_DEAD, ICON_VIP_DEAD, ICON_OPT_TARGET_DEAD -> DIM_ICON
            ICON_EXIT -> ICON_POLICE_BLUE
            ICON_PICKUP, ICON_ICA, ICON_GUARDQUARTERS -> ICON_GOLD
            ICON_INTEREST -> ICON_GUARD_AMBER
            else -> 0
        }

        fun unpackAscii(v: GamePanelFrame, startSlot: Int, words: Int): String {
            val sb = StringBuilder()
            for (w in 0 until words) {
                val word = v.values[Field.Points.ordinal + startSlot + w]
                for (b in 0 until 4) {
                    val ch = (word ushr (b * 8)) and 0xff
                    if (ch == 0) return sb.toString().trim()
                    sb.append(ch.toChar())
                }
            }
            return sb.toString().trim()
        }

        fun fallbackWeaponName(sid: Int): String = when (sid) {
            0 -> "RIFLE"
            1 -> "SMG"
            2 -> "PISTOL"
            3 -> "SNIPER"
            4 -> "SHOTGUN"
            9 -> "MELEE"
            10 -> "ITEM"
            else -> "WEAPON"
        }
    }
}
