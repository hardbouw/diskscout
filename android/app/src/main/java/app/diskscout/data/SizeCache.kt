package app.diskscout.data

import android.util.Log
import org.json.JSONArray
import org.json.JSONObject
import java.io.File

data class Sized(val bytes: Long, val at: Long)

/**
 * Remembers calculated folder totals, keyed by parent folder then name, like the
 * Mac app's sizes.json. Stored in the app's private files folder.
 */
class SizeCache(private val file: File) {
    private val lock = Any()
    /** One save at a time: saves come from the scanner, the copy queue, renames and deletes. */
    private val writeLock = Any()
    private var data = HashMap<String, HashMap<String, LongArray>>()
    private var loaded = false

    private fun split(path: String): Pair<String, String> {
        if (path == "/") return "" to "/"
        val slash = path.lastIndexOf('/')
        val parent = if (slash <= 0) "/" else path.substring(0, slash)
        return parent to path.substring(slash + 1)
    }

    fun get(path: String): Sized? {
        val (parent, name) = split(path)
        synchronized(lock) {
            ensureLoaded()
            val value = data[parent]?.get(name) ?: return null
            return Sized(value[0], value[1])
        }
    }

    fun children(parent: String): Map<String, Sized> = synchronized(lock) {
        ensureLoaded()
        data[parent]?.mapValues { Sized(it.value[0], it.value[1]) } ?: emptyMap()
    }

    fun put(path: String, size: Long, at: Long) {
        val (parent, name) = split(path)
        synchronized(lock) {
            ensureLoaded()
            data.getOrPut(parent) { HashMap() }[name] = longArrayOf(size, at)
        }
    }

    /** Keep remembered parent totals roughly right after a subfolder is rescanned. */
    fun adjustAncestors(path: String, delta: Long) {
        if (delta == 0L) return
        synchronized(lock) {
            ensureLoaded()
            var current = path
            while (current != "/" && current.isNotEmpty()) {
                current = split(current).first
                val (parent, name) = split(current)
                val value = data[parent]?.get(name)
                if (value != null) value[0] = maxOf(0L, value[0] + delta)
            }
        }
    }

    /** Forgets a folder's size and everything remembered inside it. */
    fun remove(path: String) {
        val (parent, name) = split(path)
        synchronized(lock) {
            ensureLoaded()
            data[parent]?.remove(name)
            data.keys.removeAll { it == path || it.startsWith("$path/") }
        }
    }

    /**
     * Remembers what is known about [source] (and inside it) under [destination] too,
     * after a copy, or instead of it, after a move or rename.
     */
    fun transfer(source: String, destination: String, keepSource: Boolean) {
        if (source == "/" || source == destination) return
        val (sourceParent, sourceName) = split(source)
        val (destinationParent, destinationName) = split(destination)
        synchronized(lock) {
            ensureLoaded()
            data[sourceParent]?.get(sourceName)?.let { value ->
                data.getOrPut(destinationParent) { HashMap() }[destinationName] = value.copyOf()
                if (!keepSource) data[sourceParent]?.remove(sourceName)
            }
            val inside = data.keys.filter { it == source || it.startsWith("$source/") }
            for (key in inside) {
                val children = data[key] ?: continue
                data[destination + key.removePrefix(source)] =
                    HashMap(children.mapValues { it.value.copyOf() })
                if (!keepSource) data.remove(key)
            }
        }
    }

    fun clear() {
        synchronized(lock) {
            data = HashMap()
            loaded = true
        }
        save()
    }

    private fun ensureLoaded() {
        if (loaded) return
        loaded = true
        val cutoff = System.currentTimeMillis() - MAX_AGE_MS
        try {
            if (!file.exists()) return
            val root = JSONObject(file.readText())
            if (root.optInt("version") != VERSION) return
            val entries = root.optJSONObject("entries") ?: return
            for (parent in entries.keys()) {
                val children = entries.optJSONObject(parent) ?: continue
                val kept = HashMap<String, LongArray>()
                for (name in children.keys()) {
                    val pair = children.optJSONArray(name) ?: continue
                    if (pair.length() != 2) continue
                    val at = pair.optLong(1)
                    if (at >= cutoff) kept[name] = longArrayOf(pair.optLong(0), at)
                }
                if (kept.isNotEmpty()) data[parent] = kept
            }
        } catch (error: Exception) {
            Log.w(TAG, "Could not read size cache", error)
        }
    }

    fun save() = synchronized(writeLock) {
        // The snapshot is taken inside the write lock, so an older one is never written last.
        val payload = synchronized(lock) {
            // Never write before reading: that would replace the file with an empty cache.
            ensureLoaded()
            val entries = JSONObject()
            for ((parent, children) in data) {
                val obj = JSONObject()
                for ((name, value) in children) obj.put(name, JSONArray().put(value[0]).put(value[1]))
                entries.put(parent, obj)
            }
            JSONObject().put("version", VERSION).put("entries", entries).toString()
        }
        write(payload)
    }

    private fun write(payload: String) {
        try {
            file.parentFile?.mkdirs()
            val temporary = File(file.path + ".tmp")
            temporary.writeText(payload)
            if (!temporary.renameTo(file)) {
                file.writeText(payload)
                temporary.delete()
            }
        } catch (error: Exception) {
            Log.w(TAG, "Could not save size cache", error)
        }
    }

    companion object {
        private const val TAG = "DiskScout"
        private const val VERSION = 1
        const val MAX_AGE_MS = 30L * 24 * 3600 * 1000 // forget sizes older than 30 days
    }
}
