package app.diskscout.ui

import android.app.Application
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.lifecycle.AndroidViewModel
import androidx.lifecycle.viewModelScope
import app.diskscout.data.AppStats
import app.diskscout.data.AppUsage
import app.diskscout.data.Breakdown
import app.diskscout.data.Storage
import app.diskscout.data.Volume
import app.diskscout.diskScout
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

enum class AppSort(val key: String, val label: String) {
    TOTAL("total", "Total"),
    DATA("data", "Data"),
    CACHE("cache", "Cache"),
    APP("app", "App"),
    NAME("name", "Name"),
}

/** The Apps tab: per-app sizes from StorageStatsManager. */
class AppsViewModel(application: Application) : AndroidViewModel(application) {
    private val settings = application.diskScout.settings

    var apps by mutableStateOf<List<AppUsage>>(emptyList()); private set
    var loading by mutableStateOf(false); private set
    var progress by mutableStateOf(0 to 0); private set
    var error by mutableStateOf<String?>(null); private set
    var loadedAt by mutableStateOf<Long?>(null); private set
    var sort by mutableStateOf(AppSort.entries.firstOrNull { it.key == settings.appSort } ?: AppSort.TOTAL); private set
    var showSystem by mutableStateOf(settings.showSystemApps); private set

    private var job: Job? = null

    fun load() {
        job?.cancel()
        loading = true
        error = null
        job = viewModelScope.launch {
            try {
                val result = withContext(Dispatchers.IO) {
                    AppStats.load(getApplication()) { done, total ->
                        viewModelScope.launch { progress = done to total }
                    }
                }
                apps = result
                loadedAt = System.currentTimeMillis()
            } catch (failure: SecurityException) {
                error = "Android refused: Usage access isn't on for Disk Scout."
            } catch (failure: Exception) {
                error = failure.message ?: "Couldn't read app sizes."
            } finally {
                loading = false
            }
        }
    }

    fun updateSort(value: AppSort) {
        sort = value
        settings.appSort = value.key
    }

    fun updateShowSystem(value: Boolean) {
        showSystem = value
        settings.showSystemApps = value
    }

    fun visible(): List<AppUsage> {
        val list = if (showSystem) apps else apps.filter { !it.system }
        return when (sort) {
            AppSort.TOTAL -> list.sortedByDescending { it.total }
            AppSort.DATA -> list.sortedByDescending { it.dataBytes }
            AppSort.CACHE -> list.sortedByDescending { it.cacheBytes }
            AppSort.APP -> list.sortedByDescending { it.appBytes }
            AppSort.NAME -> list.sortedWith { a, b -> FilesViewModel.naturalCompare(a.label, b.label) }
        }
    }

    fun sortValue(app: AppUsage): Long = when (sort) {
        AppSort.DATA -> app.dataBytes
        AppSort.CACHE -> app.cacheBytes
        AppSort.APP -> app.appBytes
        else -> app.total
    }
}

/** The Overview tab: device storage and, with Usage access, what's using it. */
class OverviewViewModel(application: Application) : AndroidViewModel(application) {
    var volumes by mutableStateOf<List<Volume>>(emptyList()); private set
    var breakdown by mutableStateOf<Breakdown?>(null); private set
    var breakdownLoading by mutableStateOf(false); private set

    /** Used / free / total only; cheap, so it runs whenever the tab opens. */
    fun refresh() {
        viewModelScope.launch {
            volumes = withContext(Dispatchers.IO) { Storage.volumes(getApplication()) }
        }
    }

    /** The per-category breakdown; only when the user taps Calculate. */
    fun calculateBreakdown() {
        if (breakdownLoading) return
        viewModelScope.launch {
            volumes = withContext(Dispatchers.IO) { Storage.volumes(getApplication()) }
            val primary = volumes.firstOrNull { it.primary } ?: return@launch
            breakdownLoading = true
            breakdown = try {
                withContext(Dispatchers.IO) { AppStats.breakdown(getApplication(), primary.used) }
            } catch (_: Exception) {
                null
            }
            breakdownLoading = false
        }
    }
}
