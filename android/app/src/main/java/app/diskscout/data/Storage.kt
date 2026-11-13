package app.diskscout.data

import android.Manifest
import android.app.AppOpsManager
import android.app.usage.StorageStatsManager
import android.content.ActivityNotFoundException
import android.content.Context
import android.content.Intent
import android.content.pm.ApplicationInfo
import android.content.pm.PackageManager
import android.net.Uri
import android.os.Build
import android.os.Environment
import android.os.Process
import android.os.StatFs
import android.os.storage.StorageManager
import android.provider.Settings
import androidx.compose.ui.graphics.ImageBitmap
import androidx.compose.ui.graphics.asImageBitmap
import androidx.core.content.ContextCompat
import androidx.core.graphics.drawable.toBitmap
import java.io.File

data class Volume(
    val name: String,
    val path: String,
    val total: Long,
    val free: Long,
    val primary: Boolean,
    /** Volume id used by the system Files app ("primary" or the SD card's UUID). */
    val documentId: String?,
) {
    val used: Long get() = maxOf(0L, total - free)
}

object Storage {
    /** Internal shared storage first, then any SD cards / USB drives that are mounted. */
    fun volumes(context: Context): List<Volume> {
        val storageManager = context.getSystemService(StorageManager::class.java)
        val stats = context.getSystemService(StorageStatsManager::class.java)
        val result = ArrayList<Volume>()
        for (dir in context.getExternalFilesDirs(null)) {
            if (dir == null) continue
            val root = dir.absolutePath.substringBefore("/Android/data/")
            val volume = storageManager.getStorageVolume(dir)
            val primary = volume?.isPrimary ?: result.isEmpty()
            var total: Long
            var free: Long
            try {
                val statFs = StatFs(root)
                total = statFs.totalBytes
                free = statFs.availableBytes
            } catch (_: IllegalArgumentException) {
                continue
            }
            if (primary) {
                // Whole-device numbers, matching Settings › Storage.
                try {
                    total = stats.getTotalBytes(StorageManager.UUID_DEFAULT)
                    free = stats.getFreeBytes(StorageManager.UUID_DEFAULT)
                } catch (_: Exception) {
                }
            }
            val name = volume?.getDescription(context)
                ?: if (primary) "Internal storage" else File(root).name
            result.add(Volume(name, root, total, free, primary, if (primary) "primary" else volume?.uuid))
        }
        return result
    }

    fun volumeFor(path: String, volumes: List<Volume>): Volume? =
        volumes.filter { path == it.path || path.startsWith(it.path + "/") }.maxByOrNull { it.path.length }
}

object Access {
    fun hasAllFiles(context: Context): Boolean =
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            Environment.isExternalStorageManager()
        } else {
            ContextCompat.checkSelfPermission(context, Manifest.permission.READ_EXTERNAL_STORAGE) ==
                PackageManager.PERMISSION_GRANTED
        }

    fun hasUsageAccess(context: Context): Boolean {
        val appOps = context.getSystemService(AppOpsManager::class.java)
        @Suppress("DEPRECATION")
        val mode = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
            appOps.unsafeCheckOpNoThrow(AppOpsManager.OPSTR_GET_USAGE_STATS, Process.myUid(), context.packageName)
        } else {
            appOps.checkOpNoThrow(AppOpsManager.OPSTR_GET_USAGE_STATS, Process.myUid(), context.packageName)
        }
        return if (mode == AppOpsManager.MODE_DEFAULT) {
            context.checkCallingOrSelfPermission(Manifest.permission.PACKAGE_USAGE_STATS) ==
                PackageManager.PERMISSION_GRANTED
        } else {
            mode == AppOpsManager.MODE_ALLOWED
        }
    }

    private fun packageUri(context: Context) = Uri.fromParts("package", context.packageName, null)

    /** Opens the first settings screen that exists, most specific first. */
    private fun launchFirst(context: Context, intents: List<Intent>): Boolean {
        for (intent in intents) {
            try {
                context.startActivity(intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK))
                return true
            } catch (_: ActivityNotFoundException) {
            } catch (_: SecurityException) {
            }
        }
        return false
    }

    fun openAllFilesSettings(context: Context): Boolean {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.R) return openAppInfo(context, context.packageName)
        return launchFirst(
            context,
            listOf(
                Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION, packageUri(context)),
                Intent(Settings.ACTION_MANAGE_ALL_FILES_ACCESS_PERMISSION),
            ),
        )
    }

    fun openUsageAccessSettings(context: Context): Boolean = launchFirst(
        context,
        listOf(
            Intent(Settings.ACTION_USAGE_ACCESS_SETTINGS, packageUri(context)),
            Intent(Settings.ACTION_USAGE_ACCESS_SETTINGS),
        ),
    )

    fun openAppInfo(context: Context, packageName: String): Boolean = launchFirst(
        context,
        listOf(Intent(Settings.ACTION_APPLICATION_DETAILS_SETTINGS, Uri.fromParts("package", packageName, null))),
    )
}

data class AppUsage(
    val packageName: String,
    val label: String,
    val icon: ImageBitmap?,
    val system: Boolean,
    val appBytes: Long,
    /** Includes the cache, like Settings › Apps. */
    val dataBytes: Long,
    val cacheBytes: Long,
) {
    val total: Long get() = appBytes + dataBytes
}

data class Breakdown(
    val apps: Long,
    val images: Long,
    val videos: Long,
    val audio: Long,
    val otherFiles: Long,
    val systemAndOther: Long,
)

object AppStats {
    @Suppress("DEPRECATION")
    private fun installed(pm: PackageManager): List<ApplicationInfo> =
        if (Build.VERSION.SDK_INT >= 33) {
            pm.getInstalledApplications(PackageManager.ApplicationInfoFlags.of(0))
        } else {
            pm.getInstalledApplications(0)
        }

    /** Per-app sizes. Needs Usage access; [onProgress] reports (done, total). */
    fun load(context: Context, onProgress: (Int, Int) -> Unit): List<AppUsage> {
        val pm = context.packageManager
        val stats = context.getSystemService(StorageStatsManager::class.java)
        val user = Process.myUserHandle()
        val apps = installed(pm)
        val iconSize = (40 * context.resources.displayMetrics.density).toInt().coerceAtLeast(48)
        val result = ArrayList<AppUsage>(apps.size)
        apps.forEachIndexed { index, info ->
            if (index % 8 == 0) onProgress(index, apps.size)
            val storage = try {
                stats.queryStatsForPackage(info.storageUuid, info.packageName, user)
            } catch (_: PackageManager.NameNotFoundException) {
                return@forEachIndexed
            } catch (_: Exception) {
                return@forEachIndexed
            }
            val label = try {
                pm.getApplicationLabel(info).toString()
            } catch (_: Exception) {
                info.packageName
            }
            val icon = try {
                pm.getApplicationIcon(info).toBitmap(iconSize, iconSize).asImageBitmap()
            } catch (_: Exception) {
                null
            }
            result.add(
                AppUsage(
                    packageName = info.packageName,
                    label = label,
                    icon = icon,
                    system = info.flags and ApplicationInfo.FLAG_SYSTEM != 0,
                    appBytes = storage.appBytes,
                    dataBytes = storage.dataBytes,
                    cacheBytes = storage.cacheBytes,
                ),
            )
        }
        onProgress(apps.size, apps.size)
        return result
    }

    /**
     * What's using the internal storage, roughly as Settings › Storage shows it.
     * Apps are summed per UID so shared-UID packages aren't counted twice.
     */
    fun breakdown(context: Context, used: Long): Breakdown {
        val pm = context.packageManager
        val stats = context.getSystemService(StorageStatsManager::class.java)
        val user = Process.myUserHandle()
        var apps = 0L
        val seenUids = HashSet<Int>()
        for (info in installed(pm)) {
            if (info.storageUuid != StorageManager.UUID_DEFAULT || !seenUids.add(info.uid)) continue
            try {
                val s = stats.queryStatsForUid(StorageManager.UUID_DEFAULT, info.uid)
                apps += s.appBytes + s.dataBytes
            } catch (_: Exception) {
            }
        }
        val external = stats.queryExternalStatsForUser(StorageManager.UUID_DEFAULT, user)
        val images = external.imageBytes
        val videos = external.videoBytes
        val audio = external.audioBytes
        // App folders on shared storage (Android/data, obb) are already in the apps' data.
        val otherFiles = maxOf(0L, external.totalBytes - images - videos - audio - external.appBytes)
        val accounted = apps + images + videos + audio + otherFiles
        return Breakdown(apps, images, videos, audio, otherFiles, maxOf(0L, used - accounted))
    }
}
