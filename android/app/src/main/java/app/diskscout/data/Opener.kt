package app.diskscout.data

import android.content.ActivityNotFoundException
import android.content.ClipData
import android.content.ClipboardManager
import android.content.Context
import android.content.Intent
import android.provider.DocumentsContract
import android.webkit.MimeTypeMap
import androidx.core.content.FileProvider
import java.io.File

/** Hands files and folders to other apps. Never modifies anything. */
object Opener {
    fun mimeType(name: String): String {
        val extension = name.substringAfterLast('.', "").lowercase()
        return MimeTypeMap.getSingleton().getMimeTypeFromExtension(extension) ?: "*/*"
    }

    /** "Open with…" chooser for a file, read-only. Returns an error message or null. */
    fun openFile(context: Context, path: String): String? {
        return try {
            val uri = FileProvider.getUriForFile(context, "${context.packageName}.files", File(path))
            val view = Intent(Intent.ACTION_VIEW)
                .setDataAndType(uri, mimeType(path))
                .addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION)
            context.startActivity(
                Intent.createChooser(view, "Open with").addFlags(Intent.FLAG_ACTIVITY_NEW_TASK),
            )
            null
        } catch (_: ActivityNotFoundException) {
            "No app on this phone can open this kind of file."
        } catch (error: Exception) {
            error.message ?: "Couldn't open this file."
        }
    }

    /**
     * Shows a folder in the system Files app (the closest thing to "Show in Finder").
     * Works with Google's Files/DocumentsUI; some vendor file managers ignore it.
     */
    fun openFolder(context: Context, path: String, volume: Volume?): String? {
        val documentId = volume?.documentId ?: return "Can't open folders on this storage in the Files app."
        val relative = path.removePrefix(volume.path).trimStart('/')
        val uri = DocumentsContract.buildDocumentUri(EXTERNAL_STORAGE_AUTHORITY, "$documentId:$relative")
        val attempts = listOf(
            Intent(Intent.ACTION_VIEW).setDataAndType(uri, DocumentsContract.Document.MIME_TYPE_DIR),
            Intent(Intent.ACTION_VIEW).setDataAndType(uri, "resource/folder"),
            Intent(Intent.ACTION_VIEW, uri),
        )
        for (intent in attempts) {
            try {
                context.startActivity(
                    intent.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION or Intent.FLAG_ACTIVITY_NEW_TASK),
                )
                return null
            } catch (_: ActivityNotFoundException) {
            } catch (_: SecurityException) {
            }
        }
        copyPath(context, path)
        return "No Files app accepted the folder, so its path was copied instead."
    }

    fun copyPath(context: Context, path: String) {
        val clipboard = context.getSystemService(ClipboardManager::class.java)
        clipboard.setPrimaryClip(ClipData.newPlainText("Path", path))
    }

    private const val EXTERNAL_STORAGE_AUTHORITY = "com.android.externalstorage.documents"
}
