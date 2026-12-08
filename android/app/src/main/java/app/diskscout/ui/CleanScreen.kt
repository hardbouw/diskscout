package app.diskscout.ui

import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Checkbox
import androidx.compose.material3.CheckboxDefaults
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.window.Dialog
import androidx.compose.ui.window.DialogProperties
import androidx.compose.foundation.layout.fillMaxHeight
import app.diskscout.data.Storage
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import app.diskscout.data.DuplicateGroup
import app.diskscout.data.Format
import app.diskscout.data.FoundFile
import app.diskscout.data.Opener
import app.diskscout.data.Scope
import java.io.File
import java.text.DateFormat
import java.util.Date

@Composable
fun CleanScreen(
    vm: CleanViewModel,
    filesPath: String?,
    hasAccess: Boolean,
    onGrant: () -> Unit,
    onMessage: (String) -> Unit,
) {
    val context = LocalContext.current
    LaunchedEffect(hasAccess) { if (hasAccess) vm.start(filesPath) }
    if (!hasAccess) {
        LazyColumn(contentPadding = PaddingValues(16.dp)) { item { AllFilesPermissionCard(onGrant) } }
        return
    }
    var confirm by remember { mutableStateOf(false) }
    var browsing by remember { mutableStateOf(false) }
    if (confirm) DeleteDialog(vm, onDismiss = { confirm = false }) {
        confirm = false
        vm.delete(onMessage)
    }
    if (browsing) FolderBrowserDialog(vm, filesPath, onDismiss = { browsing = false }) { chosen ->
        vm.updateFolder(chosen)
        browsing = false
    }
    val open: (FoundFile) -> Unit = { Opener.openFile(context, it.path)?.let(onMessage) }

    Column(Modifier.fillMaxSize()) {
        LazyColumn(
            Modifier.weight(1f).fillMaxWidth(),
            contentPadding = PaddingValues(start = 12.dp, end = 12.dp, bottom = 24.dp),
        ) {
            item { CleanControls(vm, onBrowse = { browsing = true }) }
            item { Spacer(Modifier.height(12.dp)) }
            when (vm.mode) {
                CleanMode.LARGE -> {
                    val files = vm.large
                    if (files != null && files.isNotEmpty()) {
                        item {
                            ListHeader("${files.size} largest") {
                                Chip(if (vm.allLargeSelected()) "Select none" else "Select all") { vm.toggleAllLarge() }
                            }
                        }
                        val biggest = files.first().bytes
                        items(files, key = { it.path }) { file ->
                            FoundRow(vm, file, fraction = file.bytes.toFloat() / biggest, tag = null, onOpen = { open(file) })
                        }
                    }
                }
                CleanMode.DUPLICATES -> {
                    val groups = vm.groups
                    if (groups != null && groups.isNotEmpty()) {
                        item {
                            ListHeader("${groups.size} sets of duplicates") {
                                Chip(if (vm.allButOldestSelected()) "Select none" else "Select all copies but the oldest") { vm.toggleAllButOldest() }
                            }
                        }
                        for (group in groups) {
                            item(key = "g:" + group.id) { GroupHeader(group) }
                            items(group.files, key = { group.id + it.path }) { file ->
                                FoundRow(
                                    vm, file, fraction = null,
                                    tag = if (file == group.files.first()) "oldest" else null,
                                    onOpen = { open(file) },
                                )
                            }
                        }
                    }
                }
            }
            item {
                Text(
                    "Deleting is permanent: Android has no recycle bin for files that apps delete. " +
                        "Duplicates are found by comparing file contents (SHA-256), not names. " +
                        "Symbolic links aren't followed and Android/data and Android/obb can't be read.",
                    Modifier.padding(horizontal = 4.dp, vertical = 14.dp),
                    color = Palette.dim,
                    fontSize = 11.sp,
                    lineHeight = 15.sp,
                )
            }
        }
        if (vm.selection.isNotEmpty()) SelectionBar(vm, onDelete = { confirm = true })
    }
}

@Composable
private fun CleanControls(vm: CleanViewModel, onBrowse: () -> Unit) {
    val progress by vm.progress.collectAsState()
    Card {
        Column(Modifier.padding(12.dp)) {
            Row(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                for (mode in CleanMode.entries) Chip(mode.label, highlight = vm.mode == mode) { vm.updateMode(mode) }
            }
            Spacer(Modifier.height(12.dp))
            Eyebrow("Where to look")
            Spacer(Modifier.height(6.dp))
            Row(Modifier.horizontalScroll(rememberScrollState()), horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                for (scope in Scope.entries) Chip(scope.label, highlight = vm.scope == scope) { vm.updateScope(scope) }
            }
            if (vm.scope != Scope.PHONE) {
                Spacer(Modifier.height(8.dp))
                FolderPicker(vm, onBrowse)
            } else {
                Spacer(Modifier.height(8.dp))
                Text(
                    vm.volumes.joinToString(" + ") { it.name }.ifEmpty { "All storage" },
                    color = Palette.muted, fontSize = 12.sp,
                )
            }
            Spacer(Modifier.height(12.dp))
            Eyebrow(if (vm.mode == CleanMode.LARGE) "Files of at least" else "Skip files smaller than")
            Spacer(Modifier.height(6.dp))
            Row(Modifier.horizontalScroll(rememberScrollState()), horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                if (vm.mode == CleanMode.LARGE) {
                    for (size in CleanViewModel.LARGE_SIZES) {
                        Chip(shortSize(size), highlight = vm.minimumLarge == size) { vm.updateMinimumLarge(size) }
                    }
                } else {
                    for (size in CleanViewModel.DUPLICATE_SIZES) {
                        Chip(if (size <= 1) "Any size" else shortSize(size), highlight = vm.minimumDuplicate == size) {
                            vm.updateMinimumDuplicate(size)
                        }
                    }
                }
            }
            Spacer(Modifier.height(12.dp))
            ActionButton(
                when {
                    vm.running -> "Stop"
                    vm.mode == CleanMode.LARGE -> "Find large files"
                    else -> "Find duplicates"
                },
                Modifier.fillMaxWidth(),
                stop = vm.running,
                glyph = if (vm.running) "■" else "◉",
            ) { if (vm.running) vm.stop() else vm.find() }
            if (vm.running) {
                Spacer(Modifier.height(10.dp))
                val fraction = if (progress.total > 0) progress.done.toFloat() / progress.total else 0f
                if (progress.total > 0) Bar(fraction, Modifier.fillMaxWidth())
                Spacer(Modifier.height(6.dp))
                StatusLine(
                    buildString {
                        append(progress.phase.ifEmpty { "Starting" })
                        append(" · ${Format.plural(progress.files, "file")}, ${Format.plural(progress.folders, "folder")}")
                        if (progress.total > 0) append(" · ${(fraction * 100).toInt()}%")
                    },
                )
                progress.current?.let {
                    Text(vm.displayPath(it), style = mono(10, Palette.dim), maxLines = 1, overflow = TextOverflow.MiddleEllipsis)
                }
            } else if (vm.status.isNotEmpty()) {
                Spacer(Modifier.height(10.dp))
                StatusLine(vm.status, vm.statusError)
            }
        }
    }
}

@Composable
private fun FolderPicker(vm: CleanViewModel, onBrowse: () -> Unit) {
    val shape = RoundedCornerShape(8.dp)
    Row(
        Modifier
            .fillMaxWidth()
            .clip(shape)
            .background(Palette.control)
            .clickable(onClick = onBrowse)
            .padding(horizontal = 12.dp, vertical = 10.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Text("▤", color = Palette.green, fontSize = 14.sp)
        Spacer(Modifier.width(8.dp))
        Text(
            vm.folder?.let { vm.displayPath(it) } ?: "Choose a folder",
            Modifier.weight(1f),
            color = Palette.textSoft,
            fontSize = 13.sp,
            maxLines = 1,
            overflow = TextOverflow.MiddleEllipsis,
        )
        Text("Browse…", color = Palette.green, fontSize = 12.sp)
    }
}

/** Subfolders of [path], sorted by name, hidden ones last. Links are left out. */
private fun subfolders(path: String): List<File>? =
    File(path).listFiles()
        ?.filter { it.isDirectory && !java.nio.file.Files.isSymbolicLink(it.toPath()) }
        ?.sortedWith(compareBy<File> { it.name.startsWith(".") }.thenBy(String.CASE_INSENSITIVE_ORDER) { it.name })

/** A small folder browser: shortcuts, up, tap a folder to open it, then "Look here". */
@Composable
private fun FolderBrowserDialog(vm: CleanViewModel, filesPath: String?, onDismiss: () -> Unit, onChoose: (String) -> Unit) {
    var current by remember { mutableStateOf(vm.folder ?: filesPath ?: vm.volumes.firstOrNull()?.path ?: "/storage/emulated/0") }
    var folders by remember { mutableStateOf<List<File>?>(emptyList()) }
    LaunchedEffect(current) { folders = withContext(Dispatchers.IO) { subfolders(current) } }
    val volume = Storage.volumeFor(current, vm.volumes)
    val parent = if (volume == null || current == volume.path) null else File(current).parent
    Dialog(onDismissRequest = onDismiss, properties = DialogProperties(usePlatformDefaultWidth = false)) {
        Column(
            Modifier
                .fillMaxWidth(0.94f)
                .fillMaxHeight(0.85f)
                .clip(RoundedCornerShape(16.dp))
                .background(Palette.panel)
                .border(1.dp, Palette.panelBorder, RoundedCornerShape(16.dp))
                .padding(14.dp),
        ) {
            Text("Look in folder", color = Palette.text, fontSize = 18.sp, fontWeight = FontWeight.SemiBold)
            Spacer(Modifier.height(10.dp))
            Row(Modifier.horizontalScroll(rememberScrollState()), horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                for ((label, path) in vm.shortcuts(filesPath)) Chip(label, highlight = path == current) { current = path }
            }
            Spacer(Modifier.height(10.dp))
            Row(verticalAlignment = Alignment.CenterVertically) {
                IconTileButton("↑", enabled = parent != null) { parent?.let { current = it } }
                Spacer(Modifier.width(10.dp))
                Text(
                    vm.displayPath(current),
                    Modifier.weight(1f),
                    style = mono(11, Palette.textSoft),
                    maxLines = 2,
                    overflow = TextOverflow.MiddleEllipsis,
                )
            }
            Spacer(Modifier.height(8.dp))
            LazyColumn(Modifier.weight(1f).fillMaxWidth()) {
                val list = folders
                when {
                    list == null -> item { BrowserNote("Android didn't allow reading this folder.") }
                    list.isEmpty() -> item { BrowserNote("No subfolders here.") }
                    else -> items(list, key = { it.path }) { folder ->
                        Row(
                            Modifier
                                .fillMaxWidth()
                                .clip(RoundedCornerShape(8.dp))
                                .clickable { current = folder.path }
                                .padding(horizontal = 6.dp, vertical = 11.dp),
                            verticalAlignment = Alignment.CenterVertically,
                        ) {
                            Text("▰", color = Palette.green.copy(alpha = if (folder.name.startsWith(".")) 0.4f else 1f), fontSize = 14.sp)
                            Spacer(Modifier.width(12.dp))
                            Text(
                                folder.name,
                                Modifier.weight(1f),
                                color = if (folder.name.startsWith(".")) Palette.muted else Palette.text,
                                fontSize = 14.sp,
                                maxLines = 1,
                                overflow = TextOverflow.Ellipsis,
                            )
                            Text("›", color = Palette.dim, fontSize = 18.sp)
                        }
                    }
                }
            }
            Spacer(Modifier.height(10.dp))
            Row(verticalAlignment = Alignment.CenterVertically) {
                TextButton(onClick = onDismiss) { Text("Cancel", color = Palette.muted) }
                Spacer(Modifier.weight(1f))
                ActionButton("Look here", glyph = "✓") { onChoose(current) }
            }
        }
    }
}

@Composable
private fun BrowserNote(text: String) {
    Text(text, Modifier.padding(vertical = 16.dp, horizontal = 6.dp), color = Palette.muted, fontSize = 13.sp)
}

@Composable
private fun ListHeader(title: String, action: @Composable () -> Unit) {
    Row(Modifier.fillMaxWidth().padding(vertical = 6.dp), verticalAlignment = Alignment.CenterVertically) {
        Eyebrow(title, Modifier.weight(1f))
        action()
    }
}

@Composable
private fun GroupHeader(group: DuplicateGroup) {
    Text(
        "${group.files.size} copies · ${Format.bytes(group.bytes)} each · ${Format.bytes(group.wasted)} can be freed",
        Modifier.fillMaxWidth().padding(start = 4.dp, top = 14.dp, bottom = 4.dp),
        color = Palette.greenSoft,
        fontSize = 12.sp,
        fontWeight = FontWeight.SemiBold,
    )
}

@Composable
private fun FoundRow(vm: CleanViewModel, file: FoundFile, fraction: Float?, tag: String?, onOpen: () -> Unit) {
    val selected = file.path in vm.selection
    Row(
        Modifier
            .fillMaxWidth()
            .clip(RoundedCornerShape(8.dp))
            .background(if (selected) Palette.stop.copy(alpha = 0.07f) else Palette.panel)
            .clickable(onClick = onOpen)
            .padding(vertical = 4.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Checkbox(
            checked = selected,
            onCheckedChange = { vm.toggle(file.path) },
            colors = CheckboxDefaults.colors(checkedColor = Palette.stop, checkmarkColor = Palette.background, uncheckedColor = Palette.muted),
        )
        Column(Modifier.weight(1f)) {
            Row(verticalAlignment = Alignment.CenterVertically) {
                Text(
                    file.name,
                    Modifier.weight(1f, fill = false),
                    color = Palette.text, fontSize = 14.sp, maxLines = 1, overflow = TextOverflow.MiddleEllipsis,
                )
                if (tag != null) {
                    Spacer(Modifier.width(6.dp))
                    Text(
                        tag,
                        Modifier
                            .border(1.dp, Palette.green.copy(alpha = 0.4f), RoundedCornerShape(4.dp))
                            .padding(horizontal = 5.dp, vertical = 1.dp),
                        style = mono(9, Palette.green),
                    )
                }
            }
            Text(vm.displayPath(file.folder), style = mono(10, Palette.dim), maxLines = 1, overflow = TextOverflow.MiddleEllipsis)
            Text(DateFormat.getDateInstance(DateFormat.MEDIUM).format(Date(file.modified)), color = Palette.dim, fontSize = 10.sp)
            if (fraction != null) {
                Spacer(Modifier.height(4.dp))
                Bar(fraction, Modifier.fillMaxWidth())
            }
        }
        Spacer(Modifier.width(10.dp))
        Text(Format.bytes(file.bytes), Modifier.padding(end = 10.dp), style = mono(12, Palette.textSoft))
    }
}

@Composable
private fun SelectionBar(vm: CleanViewModel, onDelete: () -> Unit) {
    val files = vm.selectedFiles()
    Row(
        Modifier
            .fillMaxWidth()
            .background(Palette.panel)
            .border(1.dp, Palette.panelBorder)
            .padding(horizontal = 12.dp, vertical = 10.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Column(Modifier.weight(1f)) {
            Text("${Format.plural(files.size.toLong(), "file")} selected", color = Palette.text, fontSize = 13.sp)
            Text("${Format.bytes(files.sumOf { it.diskBytes })} to free", style = mono(10, Palette.muted))
        }
        TextButton(onClick = { vm.clearSelection() }) { Text("Clear", color = Palette.muted) }
        ActionButton(if (vm.deleting) "Deleting…" else "Delete", enabled = !vm.deleting, stop = true, glyph = "✕", onClick = onDelete)
    }
}

@Composable
private fun DeleteDialog(vm: CleanViewModel, onDismiss: () -> Unit, onConfirm: () -> Unit) {
    val files = vm.selectedFiles()
    val unsafe = vm.groupsFullySelected()
    AlertDialog(
        onDismissRequest = onDismiss,
        title = { Text("Delete ${Format.plural(files.size.toLong(), "file")}?") },
        text = {
            Column {
                if (unsafe > 0) {
                    Text(
                        "Every copy is selected in ${Format.plural(unsafe.toLong(), "set")} of duplicates. " +
                            "Untick at least one copy in each set so the file isn't lost.",
                        color = Palette.error,
                    )
                } else {
                    Text(
                        "This frees ${Format.bytes(files.sumOf { it.diskBytes })}. " +
                            "Deleted files can't be recovered: there is no recycle bin.",
                    )
                    Spacer(Modifier.height(8.dp))
                    for (file in files.take(5)) {
                        Text("• ${file.name}", fontSize = 12.sp, maxLines = 1, overflow = TextOverflow.MiddleEllipsis, color = Palette.muted)
                    }
                    if (files.size > 5) Text("and ${files.size - 5} more", fontSize = 12.sp, color = Palette.muted)
                }
            }
        },
        confirmButton = {
            if (unsafe == 0) TextButton(onClick = onConfirm) { Text("Delete", color = Palette.stop) }
        },
        dismissButton = { TextButton(onClick = onDismiss) { Text("Cancel") } },
    )
}

/** "10 MB", "1 GB": whole numbers for the size chips. */
private fun shortSize(bytes: Long): String = Format.bytes(bytes).replace(".0 ", " ")
