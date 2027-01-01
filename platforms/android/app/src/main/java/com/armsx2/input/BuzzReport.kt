package com.armsx2.input

/**
 * The input report of a PS2 Buzz controller: four buzzers behind one USB device.
 *
 * Two constant axis bytes, then 20 button bits, five for each buzzer, low bit first. The order
 * within a buzzer is red, yellow, green, orange, blue (see BuzzState in pcsx2/USB/usb-pad/usb-buzz.h).
 */
internal object BuzzReport {
    const val BUTTONS = 20
    /** Bytes needed to hold every button bit. */
    const val MIN_SIZE = 5

    /** Report order within one buzzer -> BuzzControlID order: red, blue, orange, green, yellow. */
    private val BIND = intArrayOf(0, 4, 3, 2, 1)

    /** The 20 button bits, or null for a report too short to hold them. */
    fun buttons(report: ByteArray, size: Int = report.size): Int? {
        if (size < MIN_SIZE) return null
        return (report[2].toInt() and 0xFF) or
            ((report[3].toInt() and 0xFF) shl 8) or
            ((report[4].toInt() and 0x0F) shl 16)
    }

    /** BuzzControlID of the button at [bit], 0 until [BUTTONS]. */
    fun bind(bit: Int): Int = bit / 5 * 5 + BIND[bit % 5]

    /** Calls [send] with the BuzzControlID and new state of every button that differs. */
    inline fun changes(before: Int, after: Int, send: (bind: Int, pressed: Boolean) -> Unit) {
        val changed = before xor after
        for (bit in 0 until BUTTONS) {
            if (changed and (1 shl bit) != 0) send(bind(bit), after and (1 shl bit) != 0)
        }
    }
}
