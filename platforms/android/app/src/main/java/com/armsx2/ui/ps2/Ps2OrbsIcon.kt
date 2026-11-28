package com.armsx2.ui.ps2

import androidx.compose.animation.core.LinearEasing
import androidx.compose.animation.core.RepeatMode
import androidx.compose.animation.core.animateFloat
import androidx.compose.animation.core.infiniteRepeatable
import androidx.compose.animation.core.rememberInfiniteTransition
import androidx.compose.animation.core.tween
import androidx.compose.ui.draw.drawWithCache
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.CornerRadius
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.RoundRect
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.drawscope.clipPath
import kotlin.math.PI
import kotlin.math.cos
import kotlin.math.sin

/**
 * The PS2 Mode icon for the drawer: the main menu's ring of seven orbs on black, drawn here (no
 * picture from the BIOS ships), turning slowly on a tilted ring with each orb's trail fading
 * behind it, the far side smaller and dimmer.
 */
@Composable
fun Ps2OrbsIcon(modifier: Modifier = Modifier) {
    val turn by rememberInfiniteTransition(label = "ps2-orbs").animateFloat(
        initialValue = 0f, targetValue = 1f,
        animationSpec = infiniteRepeatable(tween(7000, easing = LinearEasing), RepeatMode.Restart),
        label = "ps2-orbs-turn",
    )
    // Its frame, ground and draw order made once for its size: it turns every frame while shown.
    androidx.compose.foundation.layout.Spacer(modifier.drawWithCache {
        val w = size.width
        val h = size.height
        val frame = Path().apply { addRoundRect(RoundRect(0f, 0f, w, h, CornerRadius(w * 0.24f))) }
        val ground = Brush.verticalGradient(0f to Color(0xFF02060C), 1f to Color(0xFF0A1A2C))
        val p = FloatArray(3)
        val order = IntArray(7)
        val near = FloatArray(7)
        onDrawBehind {
            clipPath(frame) {
                drawRect(ground)
                val cx = w * 0.5f; val cy = h * 0.52f
                val r = w * 0.33f
                // The ring leans back (its far side higher) and tilts a little, as the menu shows it.
                val lean = 0.42f
                val tilt = -0.32f
                val ct = cos(tilt); val st = sin(tilt)
                fun place(a: Float, out: FloatArray) {
                    val x = cos(a); val z = sin(a)
                    val px = x * r; val py = -z * r * lean
                    out[0] = cx + px * ct - py * st
                    out[1] = cy + px * st + py * ct
                    out[2] = z // 1 = near, -1 = far
                }
                val spin = turn * 2f * PI.toFloat()
                // Trails first, under the orbs: each orb's last stretch of the ring, fading back.
                for (k in 0 until 7) {
                    val a0 = spin + k * (2f * PI.toFloat() / 7f)
                    for (i in 1..9) {
                        place(a0 - i * 0.075f, p)
                        val fade = (1f - i / 10f)
                        val depth = 0.55f + 0.45f * (p[2] + 1f) / 2f
                        drawCircle(Color(0xFF3A7FB8).copy(alpha = 0.32f * fade * depth), w * 0.026f * depth, Offset(p[0], p[1]))
                    }
                }
                // Far orbs first: by how near each is (the sine of its place), in the clock's order when level.
                for (k in 0 until 7) {
                    near[k] = sin(spin + k * (2f * PI.toFloat() / 7f))
                    var j = k
                    while (j > 0 && near[order[j - 1]] > near[k]) { order[j] = order[j - 1]; j-- }
                    order[j] = k
                }
                for (k in order) {
                    place(spin + k * (2f * PI.toFloat() / 7f), p)
                    val depth = 0.6f + 0.4f * (p[2] + 1f) / 2f
                    val glow = w * 0.15f * depth
                    drawCircle(
                        Brush.radialGradient(
                            0f to Color(0xFF9FD8FF).copy(alpha = 0.85f * depth),
                            0.35f to Color(0xFF3C8FD0).copy(alpha = 0.45f * depth),
                            1f to Color.Transparent,
                            center = Offset(p[0], p[1]), radius = glow,
                        ),
                        glow, Offset(p[0], p[1]),
                    )
                    drawCircle(Color.White.copy(alpha = depth), w * 0.035f * depth, Offset(p[0], p[1]))
                }
            }
        }
    })
}
