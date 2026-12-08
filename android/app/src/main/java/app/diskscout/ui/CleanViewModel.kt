package app.diskscout.ui

import android.app.Application
import android.media.MediaScannerConnection
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.lifecycle.AndroidViewModel
import androidx.lifecycle.viewModelScope
import app.diskscout.data.DuplicateGroup
import app.diskscout.data.FindProgress
import app.diskscout.data.Finder
import app.diskscout.data.Format
import app.diskscout.data.FoundFile
import app.diskscout.data.Scope
import app.diskscout.data.Storage
import app.diskscout.data.Volume
import app.diskscout.diskScout
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import java.io.File

enum class CleanMode(val label: String) { LARGE("Large files"), DUPLICATES("Duplicates") }

/** Large-file finder and duplicate finder, with delete. */
class CleanViewModel(application: Application) : AndroidViewModel(application) {
    private val app = application.diskScout

    var mode by mutableStateOf(CleanMode.LARGE); private set
    var scope by mutableStateOf(Scope.SUBFOLDERS); private set
    var folder by mutableStateOf<String?>(null); private set
    var minimumLarge by mutableStateOf(LARGE_SIZES[2]); private set
    var minimumDuplicate by mutableStateOf(DUPLICATE_SIZES[1]); private set
    var volumes by mutableStateOf<List<Volume>>(emptyList()); private set

    var running by mutableStateOf(false); private set
    var status by mutableStateOf(""); private set
    var statusError by mutableStateOf(false); private set
    var large by mutableStateOf<List<FoundFile>?>(null); private set
    var groups by mutableStateOf<List<DuplicateGroup>?>(null); private set
    var selection by mutableStateOf<Set<String>>(emptySet()); private set
    var deleting by mutableStateOf(false); private set

    private val _progress = MutableStateFlow(FindProgress())
    val progress: StateFlow<FindProgress> = _progress.asStateFlow()
    private var job: Job? = null

    /** Opens on the Files tab's folder the first time, so "this folder" means what you were looking at. */
    fun start(filesPath: String?) {
        if (volumes.isEmpty()) viewModelScope.launch {
            volumes = withContext(Dispatchers.IO) { Storage.volumes(getApplication()) }
            if (folder == null) folder = filesPath ?: volumes.firstOrNull()?.path
        }
        if (folder == null && filesPath != null) folder = filesPath
    }

    fun updateMode(value: CleanMode) {
        if (running || value == mode) return
        mode = value
        selection = emptySet()
        status = ""
    }

    fun updateScope(value: Scope) { if (!running) scope = value }
    fun updateFolder(value: String) { if (!running) folder = value }
    fun updateMinimumLarge(value: Long) { if (!running) minimumLarge = value }
    fun updateMinimumDuplicate(value: Long) { if (!running) minimumDuplicate = value }

    fun roots(): List<String> = when (scope) {
        Scope.PHONE -> volumes.map { it.path }
        else -> listOfNotNull(folder)
    }

    fun displayPath(path: String): String {
        val volume = Storage.volumeFor(path, volumes) ?: return path
        val rest = path.removePrefix(volume.path)
        return volume.name + rest
    }

    fun find() {
        if (running) return
        val roots = roots()
        if (roots.isEmpty()) { status = "Choose a folder first."; statusError = true; return }
        val recursive = scope != Scope.FOLDER
        val searching = mode
        running = true
        statusError = false
        status = ""
        selection = emptySet()
        _progress.value = FindProgress(phase = "Starting")
        if (searching == CleanMode.LARGE) large = null else groups = null
        val started = System.currentTimeMillis()
        job = viewModelScope.launch {
            try {
                when (searching) {
                    CleanMode.LARGE -> {
                        val found = withContext(Dispatchers.IO) {
                            Finder.largeFiles(roots, recursive, minimumLarge, LIMIT) { _progress.value = it }
                        }
                        large = found
                        val p = _progress.value
                        status = if (found.isEmpty()) {
                            "No files of ${Format.bytes(minimumLarge)} or more in ${Format.plural(p.files, "file")}."
                        } else {
                            "${Format.plural(found.size.toLong(), "file")} of ${Format.bytes(minimumLarge)} or more, " +
                                "${Format.bytes(found.sumOf { it.diskBytes })} in all" +
                                (if (found.size >= LIMIT) " (the biggest $LIMIT shown)" else "") +
                                ". Looked at ${Format.plural(p.files, "file")} in ${seconds(started)}."
                        }
                    }
                    CleanMode.DUPLICATES -> {
                        val found = withContext(Dispatchers.IO) {
                            Finder.duplicates(roots, recursive, minimumDuplicate) { _progress.value = it }
                        }
                        groups = found
                        val p = _progress.value
                        status = if (found.isEmpty()) {
                            "No duplicates among ${Format.plural(p.files, "file")}."
                        } else {
                            "${Format.plural(found.size.toLong(), "set")} of duplicates; " +
                                "${Format.bytes(found.sumOf { it.wasted })} can be freed by keeping one copy of each. " +
                                "Looked at ${Format.plural(p.files, "file")} in ${seconds(started)}."
                        }
                    }
                }
                if (_progress.value.errors > 0) status += " ${Format.plural(_progress.value.errors, "item")} couldn't be read."
            } catch (_: CancellationException) {
                status = "Stopped."
            } catch (error: Exception) {
                status = error.message ?: "Something went wrong."
                statusError = true
            } finally {
                running = false
            }
        }
    }

    fun stop() { job?.cancel() }

    private fun seconds(started: Long): String {
        val s = (System.currentTimeMillis() - started) / 1000
        return if (s < 60) "${s}s" else "${s / 60} min ${s % 60}s"
    }

    // Selection

    fun toggle(path: String) {
        selection = if (path in selection) selection - path else selection + path
    }

    fun clearSelection() { selection = emptySet() }

    /** In each set of duplicates, every copy except the oldest. */
    private fun allButOldest(): Set<String> =
        groups.orEmpty().flatMap { group -> group.files.drop(1).map { it.path } }.toSet()

    private fun allLarge(): Set<String> = large.orEmpty().map { it.path }.toSet()

    /** True when the list's "select all" set is already selected, so the chip should offer "Select none". */
    fun allButOldestSelected(): Boolean = allButOldest().let { it.isNotEmpty() && selection.containsAll(it) }
    fun allLargeSelected(): Boolean = allLarge().let { it.isNotEmpty() && selection.containsAll(it) }

    /** Select every copy but the oldest, or clear the selection if that's already selected. */
    fun toggleAllButOldest() { selection = if (allButOldestSelected()) emptySet() else allButOldest() }

    /** Select every large file, or clear the selection if they're all selected. */
    fun toggleAllLarge() { selection = if (allLargeSelected()) emptySet() else allLarge() }

    private fun currentFiles(): List<FoundFile> = when (mode) {
        CleanMode.LARGE -> large.orEmpty()
        CleanMode.DUPLICATES -> groups.orEmpty().flatMap { it.files }
    }

    fun selectedFiles(): List<FoundFile> = currentFiles().filter { it.path in selection }

    /** Sets of duplicates where every copy is selected; deleting would lose the file entirely. */
    fun groupsFullySelected(): Int =
        if (mode != CleanMode.DUPLICATES) 0
        else groups.orEmpty().count { group -> group.files.all { it.path in selection } }

    fun delete(onDone: (String) -> Unit) {
        val targets = selectedFiles()
        if (targets.isEmpty() || deleting) return
        if (groupsFullySelected() > 0) {
            onDone("Keep at least one copy in each set of duplicates.")
            return
        }
        deleting = true
        viewModelScope.launch {
            val result = withContext(Dispatchers.IO) { Finder.delete(targets, app.cache) }
            // Let the gallery and other apps forget the deleted files.
            val gone = result.deleted.map { it.path }
            if (gone.isNotEmpty()) MediaScannerConnection.scanFile(getApplication(), gone.toTypedArray(), null, null)
            val goneSet = gone.toSet()
            large = large?.filterNot { it.path in goneSet }
            groups = groups?.mapNotNull { group ->
                val left = group.files.filterNot { it.path in goneSet }
                if (left.size > 1) group.copy(files = left) else null
            }
            selection = selection - goneSet
            deleting = false
            val message = buildString {
                append("Deleted ${Format.plural(result.deleted.size.toLong(), "file")}, freed ${Format.bytes(result.freed)}.")
                if (result.failed.isNotEmpty()) {
                    append(" ${Format.plural(result.failed.size.toLong(), "file")} not deleted: ${result.failed.first().second}.")
                }
            }
            status = message
            statusError = result.failed.isNotEmpty()
            onDone(message)
        }
    }

    /** Folders offered in the folder picker. */
    fun shortcuts(filesPath: String?): List<Pair<String, String>> {
        val list = ArrayList<Pair<String, String>>()
        filesPath?.let { list.add("Folder open in Files" to it) }
        for (volume in volumes) {
            list.add(volume.name to volume.path)
            if (volume.primary) {
                for ((label, relative) in COMMON) {
                    val path = "${volume.path}/$relative"
                    if (File(path).isDirectory) list.add(label to path)
                }
            }
        }
        return list.distinctBy { it.second }
    }

    companion object {
        const val LIMIT = 500
        private const val MB = 1024L * 1024
        val LARGE_SIZES = listOf(10 * MB, 50 * MB, 100 * MB, 500 * MB, 1024 * MB)
        val DUPLICATE_SIZES = listOf(1L, 100 * 1024L, MB, 10 * MB)
        private val COMMON = listOf(
            "Download" to "Download",
            "Camera (DCIM)" to "DCIM",
            "Pictures" to "Pictures",
            "Movies" to "Movies",
            "Music" to "Music",
            "Documents" to "Documents",
            "WhatsApp media" to "Android/media/com.whatsapp/WhatsApp/Media",
        )
    }
}
