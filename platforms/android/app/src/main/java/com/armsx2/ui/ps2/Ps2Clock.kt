package com.armsx2.ui.ps2

import androidx.compose.runtime.mutableIntStateOf
import androidx.core.content.edit
import com.armsx2.runtime.MainActivityRuntime
import java.util.Calendar

/**
 * How PS2 Mode writes times and dates, as the console's System Configuration sets them: Time
 * Notation (a 12 or a 24 hour clock) and Date Notation (the order of the year, the month and the
 * day). Until they are set, as the device writes them.
 */
object Ps2Clock {
    private const val KEY_TIME = "ps2.timeNotation"
    private const val KEY_DATE = "ps2.dateNotation"
    const val H12 = 0
    const val H24 = 1
    const val YMD = 0
    const val MDY = 1
    const val DMY = 2

    val time = mutableIntStateOf(stored(KEY_TIME) ?: if (device24h()) H24 else H12)
    val date = mutableIntStateOf(stored(KEY_DATE) ?: deviceOrder())

    fun setTime(value: Int) {
        time.intValue = value.coerceIn(H12, H24)
        MainActivityRuntime.prefs.edit { putInt(KEY_TIME, time.intValue) }
    }

    fun setDate(value: Int) {
        date.intValue = value.coerceIn(YMD, DMY)
        MainActivityRuntime.prefs.edit { putInt(KEY_DATE, date.intValue) }
    }

    /** [millis] as a date in the order chosen, "2026/11/28" as the console writes it. */
    fun date(millis: Long): String {
        val c = Calendar.getInstance().apply { timeInMillis = millis }
        val y = c.get(Calendar.YEAR)
        val m = "%02d".format(c.get(Calendar.MONTH) + 1)
        val d = "%02d".format(c.get(Calendar.DAY_OF_MONTH))
        return when (date.intValue) {
            MDY -> "$m/$d/$y"
            DMY -> "$d/$m/$y"
            else -> "$y/$m/$d"
        }
    }

    /** [millis] as the time of day: "20:08:42" on the 24 hour clock, "8:08:42 PM" on the 12, as the console writes them. */
    fun time(millis: Long): String {
        val c = Calendar.getInstance().apply { timeInMillis = millis }
        val h = c.get(Calendar.HOUR_OF_DAY)
        val ms = "%02d:%02d".format(c.get(Calendar.MINUTE), c.get(Calendar.SECOND))
        if (time.intValue == H24) return "$h:$ms"
        val h12 = if (h % 12 == 0) 12 else h % 12
        return "$h12:$ms ${if (h < 12) "AM" else "PM"}"
    }

    /** A date and a time together, in the order and clock chosen. */
    fun dateTime(millis: Long): String = "${date(millis)}  ${time(millis)}"

    /**
     * When a save was last written, as the Browser's Information writes it whatever the notation:
     * the BIOS's own "%04d/%02d/%02d  %2d:%02d:%02d" (its hour padded with a space), here in local time.
     */
    fun infoStamp(millis: Long): String {
        val c = Calendar.getInstance().apply { timeInMillis = millis }
        return String.format(
            java.util.Locale.US, "%04d/%02d/%02d  %2d:%02d:%02d",
            c.get(Calendar.YEAR), c.get(Calendar.MONTH) + 1, c.get(Calendar.DAY_OF_MONTH),
            c.get(Calendar.HOUR_OF_DAY), c.get(Calendar.MINUTE), c.get(Calendar.SECOND),
        )
    }

    private fun stored(key: String): Int? =
        runCatching { MainActivityRuntime.prefs.takeIf { it.contains(key) }?.getInt(key, 0) }.getOrNull()

    private fun device24h(): Boolean =
        runCatching { MainActivityRuntime.instance?.let { android.text.format.DateFormat.is24HourFormat(it) } }.getOrNull() ?: true

    /** The order the device writes dates in. */
    private fun deviceOrder(): Int = runCatching {
        val ctx = MainActivityRuntime.instance ?: return@runCatching null
        when (android.text.format.DateFormat.getDateFormatOrder(ctx).firstOrNull()) {
            'M' -> MDY
            'd' -> DMY
            else -> YMD
        }
    }.getOrNull() ?: YMD
}
