package app.diskscout.ui

import android.app.Application
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.lifecycle.AndroidViewModel
import androidx.lifecycle.viewModelScope
import app.diskscout.data.Entry
import app.diskscout.data.FileBrowser
import app.diskscout.data.Format
import app.diskscout.data.Kind
import app.diskscout.data.ScanJobState
import app.diskscout.data.ScanStatus
import app.diskscout.data.Sized
import app.diskscout.data.Storage
import app.diskscout.data.Volume
import app.diskscout.copy.Copies
import app.diskscout.diskScout
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import java.io.File

/** The Files tab: mirrors the Mac app's browse / scan / poll logic in app.js. */
class FilesViewModel(application: Application) : AndroidViewModel(application) {
    private val app = application.diskScout
    private val cache = app.cache
    private val scanner = app.scanner
    private val settings = app.settings

    var path by mutableStateOf<String?>(null); private set
    var entries by mutableStateOf<List<Entry>>(emptyList()); private set
    var total by mutableStateOf<Sized?>(null); private set
    var volumes by mutableStateOf<List<Volume>>(emptyList()); private set
    var loading by mutableStateOf(false); private set
    var error by mutableStateOf<String?>(null); private set
    var job by mutableStateOf<ScanJobState?>(null); private set

    var auto by mutableStateOf(settings.auto); private set
    var depth by mutableStateOf(settings.depth); private set
    var sortByName by mutableStateOf(settings.sortByName); private set
    var selection by mutableStateOf<Set<String>>(emptySet()); private set
    var showHidden by mutableStateOf(true); private set

    /** "left" or "right": which pane this is, for its remembered folder and settings. */
    var side = "left"; private set
    private var attached = false

    private val history = ArrayList<String>()
    private var autoTriedFor: String? = null
    private var browseToken = 0

    val volume: Volume? get() = path?.let { Storage.volumeFor(it, volumes) }
    val parent: String? get() {
        val current = path ?: return null
        val vol = volume ?: return null
        return if (current == vol.path) null else File(current).parent
    }
    val canGoBack: Boolean get() = history.isNotEmpty()

    init {
        // Relist when a copy or move ends, in case it touched this folder.
        viewModelScope.launch {
            var first = true
            app.copies.changes.collect {
                if (!first && path != null && !loading) refresh()
                first = false
            }
        }
        viewModelScope.launch {
            var wasCovering = false
            scanner.state.collect { latest ->
                job = latest
                if (!loading && path != null) applySizes()
                val coversNow = jobCoversHere()
                if (latest?.active != true && !wasCovering) {
                    // A scan of another folder just finished; now it's this folder's turn.
                    maybeAutoScan()
                }
                wasCovering = coversNow
            }
        }
    }

    fun attach(side: String) {
        if (attached) return
        attached = true
        this.side = side
        showHidden = settings.showHidden(side)
    }

    /** Called once the app can read shared storage. */
    fun start() {
        if (path != null) {
            if (error != null) refresh()
            return
        }
        viewModelScope.launch {
            volumes = withContext(Dispatchers.IO) { Storage.volumes(getApplication()) }
            val saved = settings.path(side)
                ?.let { runCatching { File(it).canonicalPath }.getOrNull() }
                ?.takeIf { File(it).isDirectory && Storage.volumeFor(it, volumes) != null }
            (saved ?: volumes.firstOrNull()?.path)?.let { browse(it, push = false) }
        }
    }

    fun browse(target: String, push: Boolean = true) {
        val token = ++browseToken
        val previous = path
        loading = true
        error = null
        autoTriedFor = null
        if (push && previous != null && previous != target) history.add(previous)
        if (previous != target) {
            // Never show (or let anyone copy) the previous folder's items under the new name.
            entries = emptyList()
            selection = emptySet()
            total = null
        }
        path = target
        settings.setPath(side, target)
        val includeHidden = showHidden
        viewModelScope.launch {
            try {
                val (list, newVolumes) = withContext(Dispatchers.IO) {
                    FileBrowser.list(target, cache).filter { includeHidden || !it.name.startsWith(".") } to
                        Storage.volumes(getApplication())
                }
                if (token != browseToken) return@launch
                volumes = newVolumes
                entries = list
                val present = list.mapTo(HashSet()) { it.path }
                if (!present.containsAll(selection)) selection = selection.filterTo(HashSet()) { it in present }
                total = withContext(Dispatchers.IO) { cache.get(target) }
                loading = false
                if (!jobIsActive()) maybeAutoScan()
            } catch (failure: Exception) {
                if (token != browseToken) return@launch
                loading = false
                entries = emptyList()
                total = null
                error = failure.message ?: "Couldn't open this folder."
            }
        }
    }

    fun goUp() {
        parent?.let { browse(it) }
    }

    /** System back: previous folder first, like the browser's back button. */
    fun back(): Boolean {
        if (history.isEmpty()) return false
        browse(history.removeAt(history.lastIndex), push = false)
        return true
    }

    fun refresh() {
        path?.let { browse(it, push = false) }
    }

    // Selection and simple file operations

    fun toggle(target: String) {
        selection = if (target in selection) selection - target else selection + target
    }

    fun selectAll() { selection = entries.mapTo(HashSet()) { it.path } }
    fun clearSelection() { selection = emptySet() }
    fun allSelected(): Boolean = entries.isNotEmpty() && entries.all { it.path in selection }
    fun select(paths: Set<String>) { selection = paths }

    /** Selected paths, in the order they're shown. */
    fun selectedPaths(): List<String> = sorted().map { it.path }.filter { it in selection }

    fun selectedBytes(): Long = entries.filter { it.path in selection && it.kind != Kind.FOLDER }.sumOf { it.bytes ?: 0L }

    fun updateShowHidden(value: Boolean) {
        showHidden = value
        settings.setShowHidden(side, value)
        refresh()
    }

    /** Renames an item. Returns an error message, or null when it worked. */
    suspend fun rename(target: String, newName: String): String? {
        val name = newName.trim()
        nameProblem(name)?.let { return it }
        val parent = File(target).parent ?: return "This item can't be renamed."
        if (name == File(target).name) return null
        val destination = "$parent/$name"
        val error = withContext(Dispatchers.IO) {
            if (Copies.exists(destination) && !name.equals(File(target).name, ignoreCase = true)) {
                "\u201C$name\u201D is already taken."
            } else {
                try {
                    android.system.Os.rename(target, destination)
                    cache.transfer(target, destination, keepSource = false)
                    cache.save()
                    null
                } catch (failure: Exception) {
                    "Couldn't rename: ${failure.message}"
                }
            }
        }
        if (error == null) {
            refresh()
            selection = setOf(destination)
        }
        return error
    }

    /** Makes a folder in the current folder. Returns an error message, or null when it worked. */
    suspend fun newFolder(newName: String): String? {
        val folder = path ?: return "No folder is open."
        val name = newName.trim()
        nameProblem(name)?.let { return it }
        val destination = "$folder/$name"
        val error = withContext(Dispatchers.IO) {
            if (Copies.exists(destination)) "\u201C$name\u201D is already taken."
            else try {
                android.system.Os.mkdir(destination, "775".toInt(8))
                cache.put(destination, 0L, System.currentTimeMillis())
                null
            } catch (failure: Exception) {
                "Couldn't make the folder: ${failure.message}"
            }
        }
        if (error == null) {
            refresh()
            selection = setOf(destination)
        }
        return error
    }

    private fun nameProblem(name: String): String? = when {
        name.isEmpty() -> "Type a name."
        name == "." || name == ".." || name.contains('/') -> "Names can't be \u201C.\u201D or \u201C..\u201D, or contain \u201C/\u201D."
        else -> null
    }

    private fun applySizes() {
        val current = path ?: return
        val known = cache.children(current)
        var changed = false
        val updated = entries.map { entry ->
            if (entry.kind != Kind.FOLDER) return@map entry
            val size = known[entry.name] ?: return@map entry
            if (size.bytes == entry.bytes && size.at == entry.sizedAt) entry
            else {
                changed = true
                entry.copy(bytes = size.bytes, sizedAt = size.at)
            }
        }
        if (changed) entries = updated
        total = cache.get(current)
    }

    val folders: List<Entry> get() = entries.filter { it.kind == Kind.FOLDER }
    fun missingFolderSizes() = folders.any { it.bytes == null }
    fun jobIsActive() = job?.active == true
    fun jobCoversHere(): Boolean {
        val current = path ?: return false
        return job?.let { it.active && it.covers(current) } == true
    }

    private fun maybeAutoScan() {
        val current = path ?: return
        if (!auto || loading || jobIsActive() || error != null) return
        if (autoTriedFor == current || !missingFolderSizes()) return
        autoTriedFor = current
        startScan(force = false)
    }

    fun startScan(force: Boolean) {
        val current = path ?: return
        job = scanner.start(current, depth, force)
    }

    fun onScanButton() {
        if (jobCoversHere()) scanner.cancel() else startScan(force = !missingFolderSizes())
    }

    fun updateAuto(value: Boolean) {
        auto = value
        settings.auto = value
        if (value) {
            autoTriedFor = null
            maybeAutoScan()
        }
    }

    fun updateDepth(value: Int) {
        depth = value
        settings.depth = value
    }

    fun updateSort(byName: Boolean) {
        sortByName = byName
        settings.sortByName = byName
    }

    fun clearRemembered() {
        scanner.cancel()
        viewModelScope.launch {
            withContext(Dispatchers.IO) { cache.clear() }
            refresh()
        }
    }

    fun sorted(): List<Entry> {
        val byName = Comparator<Entry> { a, b -> naturalCompare(a.name, b.name) }
        if (sortByName) return entries.sortedWith(byName)
        return entries.sortedWith { a, b ->
            val aKnown = a.bytes != null
            val bKnown = b.bytes != null
            when {
                aKnown != bKnown -> if (aKnown) -1 else 1
                aKnown && a.bytes != b.bytes -> b.bytes!!.compareTo(a.bytes)
                a.kind != b.kind -> a.kind.ordinal.compareTo(b.kind.ordinal)
                else -> byName.compare(a, b)
            }
        }
    }

    fun sizeLabel(entry: Entry): String {
        if (entry.kind == Kind.FOLDER && entry.bytes == null) {
            if (jobCoversHere()) return if (job?.current == entry.path) "Scanning…" else "Waiting…"
            return "Not calculated"
        }
        if (entry.error != null && entry.bytes == null) return "Unavailable"
        return Format.bytes(entry.bytes)
    }

    fun scanButtonLabel(): String = when {
        jobCoversHere() -> "Stop"
        folders.isNotEmpty() && !missingFolderSizes() -> "Recalculate"
        else -> "Calculate folder sizes"
    }

    /** Status line under the scan button. Returns (text, isError). */
    fun scanStatus(): Pair<String, Boolean> {
        val current = path ?: return "" to false
        val scan = job
        if (scan != null && scan.active) {
            val checked = Format.plural(scan.scanned, "item")
            return if (scan.covers(current)) {
                if (scan.status == ScanStatus.QUEUED) "Starting folder size calculation…" to false
                else {
                    val here = scan.current?.let { " · ${File(it).name}" } ?: ""
                    "Calculating folder sizes$here · $checked checked…" to false
                }
            } else {
                "Calculating sizes in ${displayPath(scan.path)} in the background · $checked checked…" to false
            }
        }
        if (scan != null && scan.status == ScanStatus.ERROR && scan.path == current) {
            return (scan.error ?: "Folder scan failed.") to true
        }
        val times = folders.mapNotNull { it.sizedAt }
        if (times.isEmpty()) {
            return if (folders.isNotEmpty() && !auto) {
                "Folder sizes aren't calculated yet. Turn on Auto-calculate or tap Calculate folder sizes." to false
            } else "" to false
        }
        val oldest = Format.age(times.min())
        var text = if (missingFolderSizes()) "Some folder sizes are missing. Others calculated $oldest."
        else "Folder sizes calculated $oldest."
        if (scan != null && scan.path == current && scan.status == ScanStatus.DONE && scan.errors > 0) {
            text += " ${Format.plural(scan.errors, "item")} Android didn't let Disk Scout read."
        }
        return text to false
    }

    /** "/storage/emulated/0/DCIM" → "Internal storage/DCIM". */
    fun displayPath(target: String): String {
        val vol = Storage.volumeFor(target, volumes) ?: return target
        return vol.name + target.removePrefix(vol.path)
    }

    fun displayName(target: String): String {
        val vol = Storage.volumeFor(target, volumes)
        return if (vol != null && vol.path == target) vol.name else File(target).name
    }

    companion object {
        private val digits = Regex("\\d+|\\D+")

        /** Case-insensitive, numbers compared by value ("file2" before "file10"). */
        fun naturalCompare(a: String, b: String): Int {
            val partsA = digits.findAll(a.lowercase()).map { it.value }.toList()
            val partsB = digits.findAll(b.lowercase()).map { it.value }.toList()
            for (i in 0 until minOf(partsA.size, partsB.size)) {
                val x = partsA[i]
                val y = partsB[i]
                val result = if (x[0].isDigit() && y[0].isDigit()) {
                    val trimmedX = x.trimStart('0')
                    val trimmedY = y.trimStart('0')
                    if (trimmedX.length != trimmedY.length) trimmedX.length - trimmedY.length
                    else trimmedX.compareTo(trimmedY)
                } else x.compareTo(y)
                if (result != 0) return result
            }
            return partsA.size - partsB.size
        }
    }
}
