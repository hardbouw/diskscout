package app.diskscout

import android.app.Application
import android.content.Context
import app.diskscout.copy.ConflictChoice
import app.diskscout.copy.Copies
import app.diskscout.data.ScanManager
import app.diskscout.data.SizeCache
import java.io.File

class DiskScoutApp : Application() {
    val cache by lazy { SizeCache(File(filesDir, "sizes.json")) }
    val scanner by lazy { ScanManager(cache) }
    val settings by lazy { AppSettings(this) }
    val copies by lazy { Copies(this) }
}

/** Small persisted preferences, like the Mac app's localStorage settings. */
class AppSettings(context: Context) {
    private val prefs = context.getSharedPreferences("settings", Context.MODE_PRIVATE)

    var auto: Boolean
        // Off by default: sizes are only calculated when you tap Calculate.
        get() = prefs.getBoolean("autoCalculate", false)
        set(value) = prefs.edit().putBoolean("autoCalculate", value).apply()

    var depth: Int
        get() = prefs.getInt("depth", ScanManager.DEFAULT_DEPTH).coerceIn(1, ScanManager.MAX_DEPTH)
        set(value) = prefs.edit().putInt("depth", value).apply()

    var sortByName: Boolean
        get() = prefs.getString("sort", "size") == "name"
        set(value) = prefs.edit().putString("sort", if (value) "name" else "size").apply()

    var appSort: String
        get() = prefs.getString("appSort", "total") ?: "total"
        set(value) = prefs.edit().putString("appSort", value).apply()

    var dualPane: Boolean
        get() = prefs.getBoolean("dualPane", false)
        set(value) = prefs.edit().putBoolean("dualPane", value).apply()

    var conflictChoice: ConflictChoice
        get() = ConflictChoice.of(prefs.getString("conflictChoice", null))
        set(value) = prefs.edit().putString("conflictChoice", value.key).apply()

    var askedNotifications: Boolean
        get() = prefs.getBoolean("askedNotifications", false)
        set(value) = prefs.edit().putBoolean("askedNotifications", value).apply()

    fun path(side: String): String? = prefs.getString("path.$side", null)
    fun setPath(side: String, path: String) = prefs.edit().putString("path.$side", path).apply()

    // Hidden files are shown by default: hidden folders often hold a lot of data.
    fun showHidden(side: String): Boolean = prefs.getBoolean("showHidden.$side", true)
    fun setShowHidden(side: String, value: Boolean) = prefs.edit().putBoolean("showHidden.$side", value).apply()

    /** "I love this app" was tapped on the About tab. */
    var loved: Boolean
        get() = prefs.getBoolean("loved", false)
        set(value) = prefs.edit().putBoolean("loved", value).apply()

    var showSystemApps: Boolean
        get() = prefs.getBoolean("showSystemApps", true)
        set(value) = prefs.edit().putBoolean("showSystemApps", value).apply()
}

val Context.diskScout: DiskScoutApp get() = applicationContext as DiskScoutApp
