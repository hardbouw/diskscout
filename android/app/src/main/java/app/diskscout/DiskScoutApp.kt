package app.diskscout

import android.app.Application
import android.content.Context
import app.diskscout.data.ScanManager
import app.diskscout.data.SizeCache
import java.io.File

class DiskScoutApp : Application() {
    val cache by lazy { SizeCache(File(filesDir, "sizes.json")) }
    val scanner by lazy { ScanManager(cache) }
    val settings by lazy { AppSettings(this) }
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

    var showSystemApps: Boolean
        get() = prefs.getBoolean("showSystemApps", true)
        set(value) = prefs.edit().putBoolean("showSystemApps", value).apply()
}

val Context.diskScout: DiskScoutApp get() = applicationContext as DiskScoutApp
