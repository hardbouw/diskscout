package app.diskscout.data

import android.system.ErrnoException
import android.system.Os
import android.system.OsConstants
import java.io.IOException

enum class Kind { FOLDER, FILE, LINK, OTHER, UNKNOWN }

data class Entry(
    val name: String,
    val path: String,
    val kind: Kind,
    val bytes: Long?,
    val sizedAt: Long? = null,
    val modified: Long? = null,
    val error: String? = null,
)

object FileBrowser {
    /** Lists a folder. Folder sizes come from the cache (null when not calculated yet). */
    fun list(path: String, cache: SizeCache): List<Entry> {
        val stat = try {
            Os.lstat(path)
        } catch (error: ErrnoException) {
            throw IOException(describe(error))
        }
        if (OsConstants.S_ISLNK(stat.st_mode)) throw IOException("Symbolic links are not followed.")
        if (!OsConstants.S_ISDIR(stat.st_mode)) throw IOException("This isn't a folder.")
        val names = java.io.File(path).list()
            ?: throw IOException("Android didn't allow reading this folder.")
        val remembered = cache.children(path)
        return names.map { name ->
            val child = childPath(path, name)
            try {
                val info = Os.lstat(child)
                val mode = info.st_mode
                val modified = info.st_mtime * 1000
                when {
                    OsConstants.S_ISLNK(mode) -> Entry(name, child, Kind.LINK, diskBytes(info), modified = modified)
                    OsConstants.S_ISDIR(mode) -> {
                        val known = remembered[name]
                        Entry(name, child, Kind.FOLDER, known?.bytes, known?.at, modified)
                    }
                    OsConstants.S_ISREG(mode) -> Entry(name, child, Kind.FILE, diskBytes(info), modified = modified)
                    else -> Entry(name, child, Kind.OTHER, diskBytes(info), modified = modified)
                }
            } catch (error: ErrnoException) {
                Entry(name, child, Kind.UNKNOWN, null, error = describe(error))
            }
        }
    }

    private fun describe(error: ErrnoException): String = when (error.errno) {
        OsConstants.EACCES, OsConstants.EPERM -> "Permission denied"
        OsConstants.ENOENT -> "No longer exists"
        else -> error.message ?: "Unreadable"
    }
}
