package app.diskscout.data

import android.system.ErrnoException
import android.system.Os
import android.system.OsConstants
import android.system.StructStat
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.ExperimentalCoroutinesApi
import kotlinx.coroutines.Job
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.launch
import java.io.File
import java.util.concurrent.atomic.AtomicLong

enum class ScanStatus { QUEUED, SCANNING, DONE, CANCELLED, ERROR }

data class ScanJobState(
    val id: Long,
    val path: String,
    val depth: Int,
    val force: Boolean,
    val status: ScanStatus = ScanStatus.QUEUED,
    val scanned: Long = 0,
    val errors: Long = 0,
    val current: String? = null,
    val error: String? = null,
    val started: Long = System.currentTimeMillis(),
    val finished: Long? = null,
) {
    val active: Boolean get() = status == ScanStatus.QUEUED || status == ScanStatus.SCANNING

    /** True when this scan will produce sizes for the subfolders of [folder]. */
    fun covers(folder: String): Boolean {
        val depthBelow = relativeDepth(folder, path) ?: return false
        return depthBelow + 1 <= depth
    }
}

/** How many levels [path] sits below [base], or null when it is outside it. */
fun relativeDepth(path: String, base: String): Int? {
    if (path == base) return 0
    val prefix = if (base.endsWith("/")) base else "$base/"
    if (!path.startsWith(prefix)) return null
    return path.substring(prefix.length).split('/').size
}

fun childPath(parent: String, name: String) = if (parent == "/") "/$name" else "$parent/$name"

/** Allocated bytes where the filesystem reports them, else the logical size. */
fun diskBytes(stat: StructStat): Long {
    val allocated = stat.st_blocks * 512
    return if (allocated == 0L && stat.st_size > 0) stat.st_size else maxOf(0L, allocated)
}

/**
 * Runs one folder-size calculation at a time in the background, walking the tree
 * depth-first and remembering each folder's total down to the chosen depth.
 * Read-only: it only lists folders and reads file metadata.
 */
class ScanManager(private val cache: SizeCache) {
    @OptIn(ExperimentalCoroutinesApi::class)
    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.IO.limitedParallelism(1))
    private val ids = AtomicLong()
    private val _state = MutableStateFlow<ScanJobState?>(null)
    val state: StateFlow<ScanJobState?> = _state.asStateFlow()
    private var job: Job? = null

    @Synchronized
    fun start(path: String, depth: Int, force: Boolean): ScanJobState {
        val existing = _state.value
        if (existing != null && existing.active && !force && existing.covers(path)) return existing
        job?.cancel()
        val scan = ScanJobState(id = ids.incrementAndGet(), path = path, depth = depth, force = force)
        _state.value = scan
        job = scope.launch { run(scan) }
        return scan
    }

    @Synchronized
    fun cancel() {
        job?.cancel()
        _state.update { current ->
            if (current != null && current.active) {
                current.copy(status = ScanStatus.CANCELLED, current = null, finished = System.currentTimeMillis())
            } else current
        }
    }

    private class Progress(val id: Long) {
        var scanned = 0L
        var errors = 0L
        var current: String? = null
        var lastPublish = 0L
    }

    private class Frame(val path: String, val depth: Int, var total: Long, val children: MutableList<Pair<String, StructStat>>)

    private fun publish(progress: Progress, transform: (ScanJobState) -> ScanJobState) {
        _state.update { current ->
            if (current == null || current.id != progress.id) current
            else transform(current).copy(scanned = progress.scanned, errors = progress.errors)
        }
    }

    private fun readDirectory(
        progress: Progress,
        path: String,
        device: Long,
        seen: HashSet<Pair<Long, Long>>,
    ): Pair<Long, MutableList<Pair<String, StructStat>>> {
        var total = 0L
        val subfolders = ArrayList<Pair<String, StructStat>>()
        val names = File(path).list()
        if (names == null) {
            progress.errors++
            return total to subfolders
        }
        for (name in names) {
            progress.scanned++
            val child = childPath(path, name)
            val stat = try {
                Os.lstat(child)
            } catch (_: ErrnoException) {
                progress.errors++
                continue
            }
            val mode = stat.st_mode
            when {
                OsConstants.S_ISLNK(mode) -> continue // never follow symlinks
                OsConstants.S_ISDIR(mode) -> {
                    // Don't wander onto other volumes mounted inside this one.
                    if (stat.st_dev == device) subfolders.add(child to stat)
                }
                else -> {
                    if (stat.st_nlink > 1 && !seen.add(stat.st_dev to stat.st_ino)) continue // count hard links once
                    total += diskBytes(stat)
                }
            }
        }
        return total to subfolders
    }

    private suspend fun run(scan: ScanJobState) {
        val me = kotlin.coroutines.coroutineContext[Job]
        val progress = Progress(scan.id)
        publish(progress) { it.copy(status = ScanStatus.SCANNING) }
        val rootStat = try {
            Os.lstat(scan.path)
        } catch (error: ErrnoException) {
            publish(progress) {
                it.copy(status = ScanStatus.ERROR, error = error.message, finished = System.currentTimeMillis())
            }
            return
        }
        val seen = HashSet<Pair<Long, Long>>()
        val previousRoot = cache.get(scan.path)
        var status = ScanStatus.DONE
        var failure: String? = null
        try {
            val (rootTotal, rootChildren) = readDirectory(progress, scan.path, rootStat.st_dev, seen)
            val stack = ArrayList<Frame>()
            stack.add(Frame(scan.path, 0, diskBytes(rootStat) + rootTotal, rootChildren))
            while (stack.isNotEmpty()) {
                if (me?.isActive == false) {
                    status = ScanStatus.CANCELLED
                    break
                }
                val frame = stack[stack.lastIndex]
                if (frame.children.isNotEmpty()) {
                    val (child, childStat) = frame.children.removeAt(frame.children.lastIndex)
                    val childDepth = frame.depth + 1
                    if (childDepth == 1) progress.current = child
                    if (!scan.force) {
                        val remembered = cache.get(child)
                        if (remembered != null && System.currentTimeMillis() - remembered.at < REUSE_MS) {
                            frame.total += remembered.bytes
                            continue
                        }
                    }
                    val (total, children) = readDirectory(progress, child, childStat.st_dev, seen)
                    stack.add(Frame(child, childDepth, diskBytes(childStat) + total, children))
                    val now = System.currentTimeMillis()
                    if (now - progress.lastPublish > PUBLISH_MS) {
                        progress.lastPublish = now
                        publish(progress) { it.copy(current = progress.current) }
                    }
                    continue
                }
                stack.removeAt(stack.lastIndex)
                val now = System.currentTimeMillis()
                if (frame.depth <= scan.depth) cache.put(frame.path, frame.total, now)
                if (stack.isNotEmpty()) {
                    stack[stack.lastIndex].total += frame.total
                } else if (previousRoot != null) {
                    cache.adjustAncestors(scan.path, frame.total - previousRoot.bytes)
                }
            }
        } catch (error: Exception) {
            status = ScanStatus.ERROR
            failure = error.message ?: error.toString()
        } finally {
            cache.save()
            publish(progress) {
                // A Stop pressed in the UI has already marked the job cancelled.
                val finalStatus = if (it.status == ScanStatus.CANCELLED) ScanStatus.CANCELLED else status
                it.copy(status = finalStatus, error = failure, current = null, finished = System.currentTimeMillis())
            }
        }
    }

    companion object {
        const val DEFAULT_DEPTH = 3
        const val MAX_DEPTH = 6
        const val REUSE_MS = 15L * 60 * 1000 // automatic scans reuse subfolder totals newer than this
        private const val PUBLISH_MS = 250L
    }
}
