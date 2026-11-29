package com.armsx2.ui.ps2

import androidx.compose.runtime.mutableIntStateOf
import androidx.core.content.edit
import com.armsx2.runtime.MainActivityRuntime
import java.util.Calendar
import java.util.Locale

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

    private const val KEY_DEVICE = "ps2.deviceTime"
    private const val KEY_OFFSET = "ps2.clockOffset"

    /** PS2 Mode keeps the device's time (as it does until Clock Adjustment sets its own). */
    val deviceTime = androidx.compose.runtime.mutableStateOf(
        runCatching { MainActivityRuntime.prefs.getBoolean(KEY_DEVICE, true) }.getOrDefault(true)
    )

    /** The clock Clock Adjustment set, as its difference from the device's time: it runs on from there as the console's does. */
    private var offset = runCatching { MainActivityRuntime.prefs.getLong(KEY_OFFSET, 0L) }.getOrDefault(0L)

    /**
     * While Clock Adjustment is open, the date and time being set (0 when it is not): the top bar
     * and System Configuration's clock show it, standing still, as the console's do.
     */
    val editing = androidx.compose.runtime.mutableLongStateOf(0L)

    /** Now, on PS2 Mode's clock. */
    fun now(): Long {
        val e = editing.longValue
        if (e != 0L) return e
        return System.currentTimeMillis() + if (deviceTime.value) 0L else offset
    }

    /** Clock Adjustment: from now on the clock reads [millis] and runs on from it. */
    fun set(millis: Long) {
        offset = millis - System.currentTimeMillis()
        deviceTime.value = false
        MainActivityRuntime.prefs.edit { putLong(KEY_OFFSET, offset); putBoolean(KEY_DEVICE, false) }
    }

    /** Use Device Time: [on] follows the device's clock again; off goes back to the one last set. */
    fun useDeviceTime(on: Boolean) {
        deviceTime.value = on
        MainActivityRuntime.prefs.edit { putBoolean(KEY_DEVICE, on) }
    }

    /** Clock Adjustment's fields in the order Date Notation writes the date, then the hour and the minute. */
    enum class Field { YEAR, MONTH, DAY, HOUR, MINUTE }

    fun fields(): List<Field> = when (date.intValue) {
        MDY -> listOf(Field.MONTH, Field.DAY, Field.YEAR, Field.HOUR, Field.MINUTE)
        DMY -> listOf(Field.DAY, Field.MONTH, Field.YEAR, Field.HOUR, Field.MINUTE)
        else -> listOf(Field.YEAR, Field.MONTH, Field.DAY, Field.HOUR, Field.MINUTE)
    }

    /**
     * [millis] with [field] stepped by [delta], round within its range as the console's are (the
     * year from 2000 to 2099, as its clock counts); a day past the month's end comes back to it.
     */
    fun step(millis: Long, field: Field, delta: Int): Long {
        val c = Calendar.getInstance().apply { timeInMillis = millis }
        fun wrap(v: Int, lo: Int, hi: Int) = lo + Math.floorMod(v - lo, hi - lo + 1)
        when (field) {
            Field.YEAR -> c.set(Calendar.YEAR, wrap(c.get(Calendar.YEAR) + delta, 2000, 2099))
            Field.MONTH -> {
                val day = c.get(Calendar.DAY_OF_MONTH)
                c.set(Calendar.DAY_OF_MONTH, 1)
                c.set(Calendar.MONTH, wrap(c.get(Calendar.MONTH) + delta, 0, 11))
                c.set(Calendar.DAY_OF_MONTH, minOf(day, c.getActualMaximum(Calendar.DAY_OF_MONTH)))
            }
            Field.DAY -> c.set(Calendar.DAY_OF_MONTH, wrap(c.get(Calendar.DAY_OF_MONTH) + delta, 1, c.getActualMaximum(Calendar.DAY_OF_MONTH)))
            Field.HOUR -> c.set(Calendar.HOUR_OF_DAY, wrap(c.get(Calendar.HOUR_OF_DAY) + delta, 0, 23))
            Field.MINUTE -> c.set(Calendar.MINUTE, wrap(c.get(Calendar.MINUTE) + delta, 0, 59))
        }
        // A year step from 29 February lands on the 28th rather than rolling into March.
        if (field == Field.YEAR) c.set(Calendar.DAY_OF_MONTH, minOf(c.get(Calendar.DAY_OF_MONTH), c.getActualMaximum(Calendar.DAY_OF_MONTH)))
        return c.timeInMillis
    }

    /**
     * [millis] as Clock Adjustment shows it, each field on its own so the one being set can stand
     * out: the date's three in Date Notation's order with their slashes, then the time as Time
     * Notation writes it (its seconds at :00). [Part.field] is null for the separators.
     */
    class Part(val text: String, val field: Field?)

    fun parts(millis: Long): List<Part> {
        val c = Calendar.getInstance().apply { timeInMillis = millis }
        val y = c.get(Calendar.YEAR).toString()
        val m = String.format(Locale.US, "%02d", c.get(Calendar.MONTH) + 1)
        val d = String.format(Locale.US, "%02d", c.get(Calendar.DAY_OF_MONTH))
        val h = c.get(Calendar.HOUR_OF_DAY)
        val min = String.format(Locale.US, "%02d", c.get(Calendar.MINUTE))
        val out = ArrayList<Part>()
        for ((k, f) in fields().take(3).withIndex()) {
            if (k > 0) out += Part("/", null)
            out += Part(when (f) { Field.YEAR -> y; Field.MONTH -> m; else -> d }, f)
        }
        out += Part("  ", null)
        out += Part(if (time.intValue == H24) "$h" else "${if (h % 12 == 0) 12 else h % 12}", Field.HOUR)
        out += Part(":", null)
        out += Part(min, Field.MINUTE)
        out += Part(if (time.intValue == H24) ":00" else ":00 ${if (h < 12) "AM" else "PM"}", null)
        return out
    }

    fun setTime(value: Int) {
        time.intValue = value.coerceIn(H12, H24)
        MainActivityRuntime.prefs.edit { putInt(KEY_TIME, time.intValue) }
    }

    fun setDate(value: Int) {
        date.intValue = value.coerceIn(YMD, DMY)
        MainActivityRuntime.prefs.edit { putInt(KEY_DATE, date.intValue) }
    }

    /**
     * [millis] as a date in the order chosen, "2026/11/28" as the console writes it. In the ASCII
     * digits the BIOS's letters have, whatever the device's language writes numbers in; the top bar
     * asks every frame, so the last answer is kept for its second.
     */
    fun date(millis: Long): String {
        val second = Math.floorDiv(millis, 1000L)
        if (second == dateSecond && date.intValue == dateMode) return dateText
        val c = Calendar.getInstance().apply { timeInMillis = millis }
        val y = c.get(Calendar.YEAR)
        val m = String.format(Locale.US, "%02d", c.get(Calendar.MONTH) + 1)
        val d = String.format(Locale.US, "%02d", c.get(Calendar.DAY_OF_MONTH))
        val text = when (date.intValue) {
            MDY -> "$m/$d/$y"
            DMY -> "$d/$m/$y"
            else -> "$y/$m/$d"
        }
        dateSecond = second; dateMode = date.intValue; dateText = text
        return text
    }

    /** [millis] as the time of day: "20:08:42" on the 24 hour clock, "8:08:42 PM" on the 12, as the console writes them (kept for its second, as [date]). */
    fun time(millis: Long): String {
        val second = Math.floorDiv(millis, 1000L)
        if (second == timeSecond && time.intValue == timeMode) return timeText
        val c = Calendar.getInstance().apply { timeInMillis = millis }
        val h = c.get(Calendar.HOUR_OF_DAY)
        val ms = String.format(Locale.US, "%02d:%02d", c.get(Calendar.MINUTE), c.get(Calendar.SECOND))
        val h12 = if (h % 12 == 0) 12 else h % 12
        val text = if (time.intValue == H24) "$h:$ms" else "$h12:$ms ${if (h < 12) "AM" else "PM"}"
        timeSecond = second; timeMode = time.intValue; timeText = text
        return text
    }

    private var dateSecond = Long.MIN_VALUE
    private var dateMode = -1
    private var dateText = ""
    private var timeSecond = Long.MIN_VALUE
    private var timeMode = -1
    private var timeText = ""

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
