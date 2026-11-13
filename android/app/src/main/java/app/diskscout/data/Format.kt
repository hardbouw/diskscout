package app.diskscout.data

import java.util.Locale
import kotlin.math.floor
import kotlin.math.ln
import kotlin.math.min

/** Same formatting as the Mac app's web UI. */
object Format {
    private val units = listOf("B", "KB", "MB", "GB", "TB", "PB")

    fun bytes(bytes: Long?): String {
        if (bytes == null) return "—"
        if (bytes <= 0L) return "0 B"
        val index = min(floor(ln(bytes.toDouble()) / ln(1024.0)).toInt(), units.size - 1)
        val value = bytes / Math.pow(1024.0, index.toDouble())
        val decimals = if (index == 0 || value >= 100) 0 else 1
        return String.format(Locale.US, "%.${decimals}f %s", value, units[index])
    }

    fun age(epochMillis: Long, now: Long = System.currentTimeMillis()): String {
        val elapsed = maxOf(0L, now - epochMillis) / 1000
        if (elapsed < 60) return "just now"
        val minutes = Math.round(elapsed / 60.0)
        if (minutes < 60) return "$minutes min ago"
        val hours = Math.round(minutes / 60.0)
        if (hours < 24) return "$hours h ago"
        val days = Math.round(hours / 24.0)
        return "$days day${if (days == 1L) "" else "s"} ago"
    }

    fun plural(count: Long, word: String): String =
        "${String.format(Locale.US, "%,d", count)} $word${if (count == 1L) "" else "s"}"

    fun percent(part: Long, whole: Long): String =
        if (whole <= 0) "" else String.format(Locale.US, "%.1f%%", part * 100.0 / whole)
}
