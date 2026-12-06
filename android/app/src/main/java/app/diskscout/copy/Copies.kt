package app.diskscout.copy

import android.system.Os
import android.system.OsConstants
import app.diskscout.DiskScoutApp
import app.diskscout.data.Format
import app.diskscout.data.diskBytes
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.MainScope
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import java.io.File

/** The "If an item exists" setting: a fixed answer, or ask each time. */
enum class ConflictChoice(val key: String, val label: String, val description: String) {
    ASK("ask", "Ask each time", "Choose when it happens"),
    SKIP("skip", "Skip existing", "Leave the existing file alone"),
    REPLACE("replace", "Replace existing", "Overwrite the existing file"),
    KEEP_BOTH("keepBoth", "Keep both", "Save the new one as “name 2”");

    companion object {
        fun of(key: String?) = entries.firstOrNull { it.key == key } ?: ASK
    }
}

/** Items already in the destination folder, waiting for the user's choice. */
data class ConflictPrompt(
    val sources: List<String>,
    val conflicting: List<String>,
    val folder: String,
    val move: Boolean,
) {
    val title: String
        get() = if (conflicting.size == 1) "“${conflicting[0]}” is already in “${File(folder).name}”"
        else "${conflicting.size} items are already in “${File(folder).name}”"
}

data class TransferResult(val queued: Int = 0, val prompt: ConflictPrompt? = null, val problem: String? = null)

data class QueueState(val jobs: List<Engine.JobInfo> = emptyList(), val paused: Boolean = false) {
    val running: Engine.JobInfo? get() = jobs.firstOrNull { it.phase == "running" }
    val activeCount: Int get() = jobs.count { it.isActive }
}

/** What Disk Scout needs to remember about a job to keep folder sizes right afterwards. */
private class JobContext(
    val sources: List<String>,
    val folder: String,
    val existed: Set<String>,
    val known: Map<String, Long?>,
)

/**
 * Connects FileCopier's copy engine to Disk Scout: decides what to queue, asks about
 * names that are taken, publishes the queue for the UI, and updates remembered folder
 * sizes when a job ends.
 */
class Copies(private val app: DiskScoutApp) {
    private val engine = Engine.shared.also { it.init(app) }
    private val cache = app.cache
    private val scope = MainScope()
    private val contexts = HashMap<Int, JobContext>()
    private var poller: Job? = null
    private var watchers = 0

    private val _state = MutableStateFlow(QueueState())
    val state: StateFlow<QueueState> = _state.asStateFlow()

    /** Goes up by one each time a job ends, so the panes relist their folders. */
    private val _changes = MutableStateFlow(0)
    val changes: StateFlow<Int> = _changes.asStateFlow()

    fun transfer(sources: List<String>, folder: String, move: Boolean, choice: ConflictChoice): TransferResult {
        val normal = ArrayList<String>()
        val duplicates = ArrayList<String>()
        val problems = ArrayList<String>()
        for (source in sources.distinct()) {
            if (source == "/") continue
            val name = File(source).name
            when {
                folder == source || folder.startsWith("$source/") ->
                    problems.add("“$name” can't be ${if (move) "moved" else "copied"} into itself.")
                File(source).parent == folder -> if (!move) duplicates.add(source)
                else -> normal.add(source)
            }
        }
        var queued = 0
        if (duplicates.isNotEmpty()) {
            enqueue(duplicates, folder, ConflictChoice.KEEP_BOTH.key, move = false)
            queued += duplicates.size
        }
        var prompt: ConflictPrompt? = null
        if (normal.isNotEmpty()) {
            val conflicting = normal.map { File(it).name }.filter { exists("$folder/$it") }
            when {
                choice != ConflictChoice.ASK -> { enqueue(normal, folder, choice.key, move); queued += normal.size }
                conflicting.isEmpty() -> { enqueue(normal, folder, ConflictChoice.SKIP.key, move); queued += normal.size }
                else -> prompt = ConflictPrompt(normal, conflicting, folder, move)
            }
        }
        return TransferResult(queued, prompt, problems.takeIf { it.isNotEmpty() }?.joinToString("\n"))
    }

    /** Continues after the user chose what to do with names that are taken (null = cancel). */
    fun resolve(prompt: ConflictPrompt, choice: ConflictChoice?) {
        if (choice == null || choice == ConflictChoice.ASK) return
        enqueue(prompt.sources, prompt.folder, choice.key, prompt.move)
    }

    private fun enqueue(sources: List<String>, folder: String, policy: String, move: Boolean) {
        val existed = sources.map { "$folder/${File(it).name}" }.filter(::exists).toSet()
        val known = sources.associateWith(::itemBytes)
        val id = engine.enqueue(ArrayList(sources), folder, policy, if (move) "move" else "copy")
        contexts[id] = JobContext(sources, folder, existed, known)
        poll()
    }

    fun cancel(id: Int) { engine.cancel(id); poll() }
    fun remove(id: Int) { engine.remove(id); contexts.remove(id); poll() }
    fun clearFinished() { engine.clearFinished(); poll() }
    fun setPaused(paused: Boolean) { engine.setPaused(paused); poll() }

    fun retry(id: Int) {
        val context = contexts.remove(id)
        val newId = engine.retry(id)
        if (newId >= 0 && context != null) contexts[newId] = context
        poll()
    }

    fun tasks(id: Int, filter: String): List<Engine.TaskInfo> = engine.tasks(id, filter, 3000)

    /** The queue screen calls this while it's open, so finished jobs stay up to date. */
    fun watch(on: Boolean) {
        watchers = maxOf(0, watchers + if (on) 1 else -1)
        poll()
    }

    /** Publishes the queue now and keeps doing so while there's work or someone watching. */
    private fun poll() {
        publish()
        if (poller?.isActive == true) return
        poller = scope.launch {
            while (isActive) {
                delay(300)
                publish()
                if (!engine.hasActiveWork() && contexts.isEmpty() && watchers == 0) break
            }
        }
    }

    private fun publish() {
        val jobs = engine.jobs()
        _state.value = QueueState(jobs, engine.isPaused)
        for (job in jobs) {
            if (job.isActive) continue
            val context = contexts.remove(job.id) ?: continue
            jobFinished(job, context)
        }
    }

    /** Keeps remembered folder sizes roughly right after a job, then tells the panes. */
    private fun jobFinished(job: Engine.JobInfo, context: JobContext) {
        scope.launch {
            withContext(Dispatchers.IO) {
                val bytesBySource = HashMap<String, Long>()
                val problems = HashSet<String>()
                for (task in engine.allTasks(job.id)) {
                    val top = context.sources.firstOrNull { task.src == it || task.src.startsWith("$it/") } ?: continue
                    when (task.state) {
                        "done" -> bytesBySource[top] = (bytesBySource[top] ?: 0L) +
                            if (task.kind == Engine.WHOLE) context.known[top] ?: 0L else task.size
                        "failed", "cancelled", "skipped" -> problems.add(top)
                    }
                }
                for (source in context.sources) {
                    val destination = "${context.folder}/${File(source).name}"
                    val fresh = destination !in context.existed
                    if (fresh && source !in problems && job.phase == "finished") {
                        cache.transfer(source, destination, keepSource = !job.move)
                    }
                    val bytes = bytesBySource[source] ?: continue
                    if (bytes <= 0) continue
                    if (job.move) cache.adjustAncestors(source, -bytes)
                    // Merged into an existing folder: that folder grew too.
                    val inside = !fresh && job.policy != ConflictChoice.KEEP_BOTH.key && File(destination).isDirectory
                    cache.adjustAncestors(if (inside) "$destination/-" else destination, bytes)
                }
                cache.save()
            }
            _changes.value += 1
        }
    }

    companion object {
        fun exists(path: String): Boolean = try {
            Os.lstat(path); true
        } catch (_: Exception) {
            false
        }

        /** "Copying 3 items · 2 of 9 · 4.1 MB/s · 12 s left" and similar, as in the Mac app. */
        fun statusLine(job: Engine.JobInfo, paused: Boolean): String = when (job.phase) {
            "scanning" -> "Scanning…"
            "waiting" -> "Waiting · ${Format.plural(job.count.toLong(), "item")}, ${Format.bytes(job.totalBytes)}"
            "running" -> {
                val parts = mutableListOf(
                    "${job.finished} of ${job.count} items",
                    "${Format.bytes(job.bytes)} of ${Format.bytes(job.totalBytes)}",
                )
                if (paused) "Paused · " + parts.joinToString(" · ")
                else {
                    if (job.speed > 1) parts.add("${Format.bytes(job.speed.toLong())}/s")
                    val remaining = job.totalBytes - job.bytes
                    if (job.speed > 1 && remaining > 0) parts.add("${duration(remaining / job.speed)} left")
                    parts.joinToString(" · ")
                }
            }
            "finished", "cancelled" -> {
                val parts = mutableListOf("${job.done} ${if (job.move) "moved" else "copied"}")
                if (job.skipped > 0) parts.add("${job.skipped} skipped")
                if (job.failed > 0) parts.add("${job.failed} failed")
                if (job.cancelled > 0) parts.add("${job.cancelled} cancelled")
                (if (job.phase == "cancelled") "Cancelled · " else "Done · ") + parts.joinToString(" · ")
            }
            else -> job.error.ifEmpty { "Couldn't start" }
        }

        fun fraction(job: Engine.JobInfo): Float = when {
            job.totalBytes > 0 -> (job.bytes.toFloat() / job.totalBytes).coerceIn(0f, 1f)
            job.count > 0 -> job.finished.toFloat() / job.count
            else -> 0f
        }

        fun title(job: Engine.JobInfo): String =
            if (job.sources.size == 1) File(job.sources[0]).name else "${job.sources.size} items"

        private fun duration(seconds: Double): String {
            val total = seconds.toLong().coerceAtLeast(0)
            return when {
                total < 60 -> "$total s"
                total < 3600 -> "${total / 60} min ${total % 60} s"
                else -> "${total / 3600} h ${(total % 3600) / 60} min"
            }
        }

        private fun fileBytes(path: String): Long? = try {
            val stat = Os.lstat(path)
            if (OsConstants.S_ISDIR(stat.st_mode)) null else diskBytes(stat)
        } catch (_: Exception) {
            null
        }
    }

    private fun itemBytes(path: String): Long? =
        if (File(path).isDirectory) cache.get(path)?.bytes else fileBytes(path)
}
