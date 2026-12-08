package app.diskscout.data

import android.system.ErrnoException
import android.system.Os
import android.system.OsConstants
import kotlinx.coroutines.currentCoroutineContext
import kotlinx.coroutines.ensureActive
import java.io.File
import java.io.FileInputStream
import java.io.RandomAccessFile
import java.security.MessageDigest

/** Where a large-file or duplicate search looks. */
enum class Scope(val label: String) {
    FOLDER("This folder only"),
    SUBFOLDERS("Folder + subfolders"),
    PHONE("Whole phone"),
}

data class FoundFile(
    val path: String,
    val name: String,
    /** File length in bytes (what is compared and shown). */
    val bytes: Long,
    /** Space it takes on storage: what deleting it frees. */
    val diskBytes: Long,
    val modified: Long,
) {
    val folder: String get() = path.substringBeforeLast('/', "/")
}

/** Files with identical content. The oldest copy comes first. */
data class DuplicateGroup(val id: String, val bytes: Long, val files: List<FoundFile>) {
    /** What deleting every copy but one would free. */
    val wasted: Long get() = files.drop(1).sumOf { it.diskBytes }
}

/** Progress of a running search, published a few times a second. */
data class FindProgress(
    val phase: String = "",
    val files: Long = 0,
    val folders: Long = 0,
    val errors: Long = 0,
    val done: Long = 0,
    val total: Long = 0,
    val current: String? = null,
)

/**
 * Walks folders and compares files for the Clean up tab. Read-only, except [delete],
 * which only runs when the user confirms. Never follows symbolic links, never leaves
 * the volume it started on, and counts hard-linked files once.
 */
object Finder {
    /** Lists every regular file under [roots] (only the top level when [recursive] is false). */
    suspend fun walk(
        roots: List<String>,
        recursive: Boolean,
        report: (FindProgress) -> Unit,
        onFile: (FoundFile) -> Unit,
    ) {
        val seen = HashSet<Pair<Long, Long>>()
        var progress = FindProgress(phase = "Looking through folders")
        var lastReport = 0L
        val context = currentCoroutineContext()
        for (root in roots) {
            val rootStat = try { Os.lstat(root) } catch (_: ErrnoException) { progress = progress.copy(errors = progress.errors + 1); continue }
            if (!OsConstants.S_ISDIR(rootStat.st_mode)) continue
            val device = rootStat.st_dev
            val stack = ArrayDeque<String>().apply { add(root) }
            while (stack.isNotEmpty()) {
                context.ensureActive()
                val folder = stack.removeLast()
                progress = progress.copy(folders = progress.folders + 1, current = folder)
                val names = File(folder).list()
                if (names == null) {
                    progress = progress.copy(errors = progress.errors + 1)
                    continue
                }
                for (name in names) {
                    val child = childPath(folder, name)
                    val stat = try { Os.lstat(child) } catch (_: ErrnoException) {
                        progress = progress.copy(errors = progress.errors + 1); continue
                    }
                    val mode = stat.st_mode
                    when {
                        OsConstants.S_ISLNK(mode) -> Unit
                        OsConstants.S_ISDIR(mode) -> if (recursive && stat.st_dev == device) stack.add(child)
                        OsConstants.S_ISREG(mode) -> {
                            if (stat.st_nlink > 1 && !seen.add(stat.st_dev to stat.st_ino)) continue
                            progress = progress.copy(files = progress.files + 1)
                            onFile(FoundFile(child, name, stat.st_size, diskBytes(stat), stat.st_mtime * 1000))
                        }
                    }
                }
                val now = System.currentTimeMillis()
                if (now - lastReport > 120) { lastReport = now; report(progress) }
            }
        }
        report(progress.copy(current = null))
    }

    /** Files of at least [minimum] bytes, biggest first, at most [limit] of them. */
    suspend fun largeFiles(
        roots: List<String>,
        recursive: Boolean,
        minimum: Long,
        limit: Int,
        report: (FindProgress) -> Unit,
    ): List<FoundFile> {
        val found = ArrayList<FoundFile>()
        walk(roots, recursive, report) { if (it.bytes >= minimum) found.add(it) }
        found.sortByDescending { it.bytes }
        return if (found.size > limit) found.subList(0, limit).toList() else found
    }

    /**
     * Finds files with identical content: groups by size, then by a quick hash of the
     * first and last 64 KB, then by a SHA-256 of the whole file. Names don't matter.
     */
    suspend fun duplicates(
        roots: List<String>,
        recursive: Boolean,
        minimum: Long,
        report: (FindProgress) -> Unit,
    ): List<DuplicateGroup> {
        val bySize = HashMap<Long, MutableList<FoundFile>>()
        var listed = FindProgress()
        walk(roots, recursive, { listed = it; report(it) }) { file ->
            if (file.bytes >= maxOf(1L, minimum)) bySize.getOrPut(file.bytes) { ArrayList() }.add(file)
        }
        val candidates = bySize.values.filter { it.size > 1 }
        val context = currentCoroutineContext()

        // Step 2: quick hash of the ends of each same-size file.
        val toCheck = candidates.sumOf { it.size }.toLong()
        var checked = 0L
        var errors = listed.errors
        var lastReport = 0L
        val quickGroups = ArrayList<List<FoundFile>>()
        for (group in candidates) {
            val byQuick = HashMap<String, MutableList<FoundFile>>()
            for (file in group) {
                context.ensureActive()
                checked++
                val key = runCatching { quickHash(file.path, file.bytes) }.getOrNull()
                if (key == null) { errors++; continue }
                byQuick.getOrPut(key) { ArrayList() }.add(file)
                val now = System.currentTimeMillis()
                if (now - lastReport > 120) {
                    lastReport = now
                    report(listed.copy(phase = "Comparing same-size files", done = checked, total = toCheck, errors = errors, current = file.path))
                }
            }
            byQuick.values.filterTo(quickGroups) { it.size > 1 }
        }

        // Step 3: full hash of what still matches.
        val fullTotal = quickGroups.sumOf { group -> group.sumOf { it.bytes } }
        var hashed = 0L
        val result = ArrayList<DuplicateGroup>()
        for (group in quickGroups) {
            val byFull = HashMap<String, MutableList<FoundFile>>()
            for (file in group) {
                context.ensureActive()
                val key = try {
                    fullHash(file.path) { read ->
                        hashed += read
                        val now = System.currentTimeMillis()
                        if (now - lastReport > 120) {
                            lastReport = now
                            report(listed.copy(phase = "Checking contents", done = hashed, total = fullTotal, errors = errors, current = file.path))
                        }
                    }
                } catch (e: kotlinx.coroutines.CancellationException) {
                    throw e
                } catch (_: Exception) {
                    errors++; null
                }
                if (key != null) byFull.getOrPut(key) { ArrayList() }.add(file)
            }
            for ((hash, same) in byFull) {
                if (same.size > 1) {
                    val ordered = same.sortedWith(compareBy<FoundFile> { it.modified }.thenBy { it.path })
                    result.add(DuplicateGroup(hash, ordered.first().bytes, ordered))
                }
            }
        }
        report(listed.copy(phase = "Done", done = fullTotal, total = fullTotal, errors = errors, current = null))
        return result.sortedByDescending { it.wasted }
    }

    private const val QUICK = 64 * 1024

    private fun quickHash(path: String, length: Long): String {
        val digest = MessageDigest.getInstance("SHA-256")
        RandomAccessFile(path, "r").use { file ->
            val buffer = ByteArray(QUICK)
            val head = file.read(buffer, 0, minOf(QUICK.toLong(), length).toInt())
            if (head > 0) digest.update(buffer, 0, head)
            if (length > QUICK * 2) {
                file.seek(length - QUICK)
                val tail = file.read(buffer, 0, QUICK)
                if (tail > 0) digest.update(buffer, 0, tail)
            }
        }
        return digest.digest().toHex()
    }

    private suspend fun fullHash(path: String, onRead: (Long) -> Unit): String {
        val context = currentCoroutineContext()
        val digest = MessageDigest.getInstance("SHA-256")
        FileInputStream(path).use { input ->
            val buffer = ByteArray(256 * 1024)
            while (true) {
                context.ensureActive()
                val read = input.read(buffer)
                if (read < 0) break
                digest.update(buffer, 0, read)
                onRead(read.toLong())
            }
        }
        return digest.digest().toHex()
    }

    private fun ByteArray.toHex(): String = joinToString("") { "%02x".format(it) }

    data class DeleteResult(
        val deleted: List<FoundFile>,
        val failed: List<Pair<FoundFile, String>>,
        /** Space actually freed: files that were already gone don't count. */
        val freed: Long,
    )

    /** Permanently deletes [files] (regular files only), keeping remembered folder sizes right. */
    fun delete(files: List<FoundFile>, cache: SizeCache): DeleteResult {
        val deleted = ArrayList<FoundFile>()
        val failed = ArrayList<Pair<FoundFile, String>>()
        var freed = 0L
        for (file in files) {
            val reason = try {
                val stat = Os.lstat(file.path)
                when {
                    !OsConstants.S_ISREG(stat.st_mode) -> "Not a regular file any more"
                    stat.st_size != file.bytes -> "Changed since the search; search again"
                    File(file.path).delete() -> null
                    else -> "Android didn't allow deleting it"
                }
            } catch (e: ErrnoException) {
                // Already gone: treat it as deleted, but its bytes were never counted here.
                if (e.errno == OsConstants.ENOENT) { deleted.add(file); continue }
                e.message ?: "Couldn't delete"
            }
            if (reason == null) {
                deleted.add(file)
                freed += file.diskBytes
                cache.adjustAncestors(file.path, -file.diskBytes)
            } else failed.add(file to reason)
        }
        if (deleted.isNotEmpty()) cache.save()
        return DeleteResult(deleted, failed, freed)
    }
}
