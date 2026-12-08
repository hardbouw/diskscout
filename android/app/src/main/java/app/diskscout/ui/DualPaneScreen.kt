package app.diskscout.ui

import androidx.activity.compose.BackHandler
import androidx.compose.foundation.ExperimentalFoundationApi
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.combinedClickable
import androidx.compose.foundation.gestures.awaitEachGesture
import androidx.compose.foundation.gestures.awaitFirstDown
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.input.pointer.PointerEventPass
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.text.TextRange
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.input.TextFieldValue
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import app.diskscout.copy.ConflictChoice
import app.diskscout.copy.ConflictPrompt
import app.diskscout.copy.Copies
import app.diskscout.data.Entry
import app.diskscout.data.Format
import app.diskscout.data.Kind
import app.diskscout.data.Opener
import app.diskscout.diskScout
import kotlinx.coroutines.launch
import java.io.File

/** A name the user is asked for: a rename, a new folder, or a path to go to. */
sealed class NameAsk(val title: String, val action: String, val initial: String) {
    class Rename(val vm: FilesViewModel, val path: String) : NameAsk("Rename", "Rename", File(path).name)
    class NewFolder(val vm: FilesViewModel) : NameAsk("New folder", "Create", "New folder")
    class GoTo(val vm: FilesViewModel) : NameAsk("Go to folder", "Go", vm.path ?: "")
}

/**
 * Two folders at once, as in the retired FileCopier app: copy or move the selection in the
 * active pane to the other one, through the copy queue.
 */
@Composable
fun DualPaneScreen(
    left: FilesViewModel,
    right: FilesViewModel,
    onSinglePane: () -> Unit,
    onMessage: (String) -> Unit,
    onQueued: () -> Unit,
) {
    val context = LocalContext.current
    val app = context.diskScout
    val copies = app.copies
    val queue by copies.state.collectAsState()
    var activeSide by rememberSaveable { mutableStateOf("left") }
    var showQueue by rememberSaveable { mutableStateOf(false) }
    var choice by remember { mutableStateOf(app.settings.conflictChoice) }
    var prompt by remember { mutableStateOf<ConflictPrompt?>(null) }
    var nameAsk by remember { mutableStateOf<NameAsk?>(null) }

    LaunchedEffect(Unit) {
        left.start()
        right.start()
    }
    val active = if (activeSide == "left") left else right
    val other = if (activeSide == "left") right else left

    BackHandler(enabled = showQueue) { showQueue = false }
    BackHandler(enabled = !showQueue && active.canGoBack) { active.back() }

    if (showQueue) {
        QueueScreen(copies, onClose = { showQueue = false })
        return
    }

    fun send(move: Boolean) {
        val paths = active.selectedPaths()
        val target = other.path
        if (paths.isEmpty() || target == null) {
            onMessage("Select items in the ${if (activeSide == "left") "first" else "second"} pane first.")
            return
        }
        val result = copies.transfer(paths, target, move, choice)
        result.problem?.let(onMessage)
        prompt = result.prompt
        if (result.queued > 0) {
            active.clearSelection()
            onMessage("${if (move) "Moving" else "Copying"} ${Format.plural(result.queued.toLong(), "item")}…")
            onQueued()
        }
    }

    BoxWithConstraints(Modifier.fillMaxSize()) {
        val wide = maxWidth >= 600.dp
        val arrow = when {
            wide -> if (activeSide == "left") "→" else "←"
            else -> if (activeSide == "left") "↓" else "↑"
        }
        Column(Modifier.fillMaxSize().padding(horizontal = 8.dp)) {
            TopRow(
                choice = choice,
                onChoice = { choice = it; app.settings.conflictChoice = it },
                activeJobs = queue.activeCount,
                onQueue = { showQueue = true },
                onSinglePane = onSinglePane,
            )
            val paneModifier = Modifier.weight(1f)
            if (wide) {
                Row(paneModifier.fillMaxWidth()) {
                    for ((side, vm) in listOf("left" to left, "right" to right)) {
                        Pane(vm, if (vm === left) right else left, activeSide == side, onActivate = { activeSide = side },
                            onAsk = { nameAsk = it }, onMessage = onMessage, modifier = Modifier.weight(1f).fillMaxSize())
                        if (side == "left") Spacer(Modifier.width(6.dp))
                    }
                }
            } else {
                Column(paneModifier.fillMaxWidth()) {
                    for ((side, vm) in listOf("left" to left, "right" to right)) {
                        Pane(vm, if (vm === left) right else left, activeSide == side, onActivate = { activeSide = side },
                            onAsk = { nameAsk = it }, onMessage = onMessage, modifier = Modifier.weight(1f).fillMaxWidth())
                        if (side == "left") Spacer(Modifier.height(6.dp))
                    }
                }
            }
            queue.running?.let { job -> QueueStrip(job, queue.paused) { showQueue = true } }
            Row(
                Modifier.fillMaxWidth().padding(vertical = 6.dp),
                horizontalArrangement = Arrangement.spacedBy(6.dp),
            ) {
                val has = active.selection.isNotEmpty()
                ActionButton("Copy $arrow", Modifier.weight(1f), enabled = has, glyph = "⧉") { send(move = false) }
                ActionButton("Move $arrow", Modifier.weight(1f), enabled = has, glyph = "➜") { send(move = true) }
                ActionButton("Swap", Modifier.weight(0.8f), glyph = "⇄") {
                    val (leftPath, rightPath) = left.path to right.path
                    if (leftPath != null && rightPath != null && leftPath != rightPath) {
                        left.browse(rightPath)
                        right.browse(leftPath)
                    }
                }
            }
        }
    }

    prompt?.let { current ->
        ConflictDialog(current, onChoose = { picked ->
            prompt = null
            copies.resolve(current, picked)
            if (picked != null) {
                left.clearSelection(); right.clearSelection()
                onQueued()
            }
        })
    }
    nameAsk?.let { ask -> NameDialog(ask, onDone = { nameAsk = null }, onMessage = onMessage) }
}

@Composable
private fun TopRow(
    choice: ConflictChoice,
    onChoice: (ConflictChoice) -> Unit,
    activeJobs: Int,
    onQueue: () -> Unit,
    onSinglePane: () -> Unit,
) {
    var menu by remember { mutableStateOf(false) }
    Row(Modifier.fillMaxWidth().padding(vertical = 6.dp), verticalAlignment = Alignment.CenterVertically) {
        Chip("◧ Single pane", onClick = onSinglePane)
        Spacer(Modifier.width(6.dp))
        Box {
            Chip("If it exists: ${choice.label.substringBefore(" ")}", onClick = { menu = true })
            DropdownMenu(expanded = menu, onDismissRequest = { menu = false }) {
                Text("When an item is already there", Modifier.padding(horizontal = 16.dp, vertical = 8.dp), style = mono(11))
                for (option in ConflictChoice.entries) {
                    DropdownMenuItem(
                        text = {
                            Column {
                                Text(option.label, color = if (option == choice) Palette.green else Palette.text)
                                Text(option.description, style = mono(10, Palette.dim))
                            }
                        },
                        onClick = { menu = false; onChoice(option) },
                    )
                }
                Text("Folders with the same name are merged.", Modifier.padding(16.dp, 8.dp), style = mono(10, Palette.dim))
            }
        }
        Spacer(Modifier.weight(1f))
        Chip(if (activeJobs > 0) "Queue · $activeJobs" else "Queue", highlight = activeJobs > 0, onClick = onQueue)
    }
}

@Composable
fun Chip(text: String, highlight: Boolean = false, onClick: () -> Unit) {
    val shape = RoundedCornerShape(16.dp)
    Text(
        text,
        Modifier
            .clip(shape)
            .background(if (highlight) Palette.green.copy(alpha = 0.14f) else Palette.control)
            .border(1.dp, if (highlight) Palette.green.copy(alpha = 0.5f) else Palette.controlBorder, shape)
            .clickable(onClick = onClick)
            .padding(horizontal = 12.dp, vertical = 7.dp),
        color = if (highlight) Palette.green else Palette.textSoft,
        fontSize = 12.sp,
        maxLines = 1,
    )
}

@Composable
private fun Pane(
    vm: FilesViewModel,
    other: FilesViewModel,
    active: Boolean,
    onActivate: () -> Unit,
    onAsk: (NameAsk) -> Unit,
    onMessage: (String) -> Unit,
    modifier: Modifier,
) {
    val context = LocalContext.current
    val shape = RoundedCornerShape(12.dp)
    val sorted = remember(vm.entries, vm.sortByName) { vm.sorted() }
    Column(
        modifier
            .clip(shape)
            .background(Palette.panel)
            .border(if (active) 1.5.dp else 1.dp, if (active) Palette.green else Palette.panelBorder, shape)
            // Any touch in a pane makes it the active one (the source for Copy and Move).
            .pointerInput(Unit) {
                awaitEachGesture {
                    awaitFirstDown(requireUnconsumed = false, pass = PointerEventPass.Initial)
                    onActivate()
                }
            },
    ) {
        PaneHeader(vm, other, onAsk)
        HorizontalDivider(color = Palette.line)
        Box(Modifier.weight(1f).fillMaxWidth()) {
            when {
                vm.error != null -> PaneNote(vm.error!!, error = true)
                vm.loading && vm.entries.isEmpty() -> PaneNote("Reading folder…")
                vm.entries.isEmpty() -> PaneNote("This folder is empty.")
                else -> LazyColumn(Modifier.fillMaxSize()) {
                    items(sorted, key = { it.path }) { entry ->
                        PaneRow(
                            entry,
                            selected = entry.path in vm.selection,
                            sizeText = vm.sizeLabel(entry),
                            onToggle = { vm.toggle(entry.path) },
                            onOpen = {
                                if (entry.kind == Kind.FOLDER) vm.browse(entry.path)
                                else Opener.openFile(context, entry.path)?.let(onMessage)
                            },
                        )
                    }
                }
            }
        }
        HorizontalDivider(color = Palette.line)
        val parts = buildList {
            add(Format.plural(vm.entries.size.toLong(), "item"))
            if (vm.selection.isNotEmpty()) {
                val bytes = vm.selectedBytes()
                add("${vm.selection.size} selected" + if (bytes > 0) " (${Format.bytes(bytes)})" else "")
            }
            vm.volume?.let { add("${Format.bytes(it.free)} free") }
            if (vm.jobCoversHere()) add("calculating sizes…")
        }
        Text(
            parts.joinToString(" · "),
            Modifier.padding(horizontal = 10.dp, vertical = 5.dp),
            style = mono(10, Palette.dim),
            maxLines = 1,
            overflow = TextOverflow.Ellipsis,
        )
    }
}

@Composable
private fun PaneHeader(vm: FilesViewModel, other: FilesViewModel, onAsk: (NameAsk) -> Unit) {
    var places by remember { mutableStateOf(false) }
    var menu by remember { mutableStateOf(false) }
    Row(Modifier.fillMaxWidth().padding(6.dp), verticalAlignment = Alignment.CenterVertically) {
        SmallTile("↑", enabled = vm.parent != null) { vm.goUp() }
        Spacer(Modifier.width(6.dp))
        Box(Modifier.weight(1f)) {
            Column(
                Modifier
                    .fillMaxWidth()
                    .clip(RoundedCornerShape(8.dp))
                    .clickable { places = true }
                    .padding(horizontal = 6.dp, vertical = 2.dp),
            ) {
                val path = vm.path
                Text(
                    path?.let { vm.displayName(it) } ?: "…",
                    color = Palette.text,
                    fontSize = 14.sp,
                    fontWeight = FontWeight.SemiBold,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis,
                )
                Text(
                    path?.let { vm.displayPath(it) } ?: "",
                    style = mono(9, Palette.dim),
                    maxLines = 1,
                    overflow = TextOverflow.StartEllipsis,
                )
            }
            DropdownMenu(expanded = places, onDismissRequest = { places = false }) {
                for (volume in vm.volumes) {
                    DropdownMenuItem(
                        text = { Text("${volume.name}  ·  ${Format.bytes(volume.free)} free") },
                        onClick = { places = false; vm.browse(volume.path) },
                    )
                    if (volume.primary) {
                        for (folder in listOf("Download", "DCIM", "Pictures", "Movies", "Music", "Documents")) {
                            val target = "${volume.path}/$folder"
                            if (!File(target).isDirectory) continue
                            DropdownMenuItem(
                                text = { Text("    $folder", color = Palette.muted) },
                                onClick = { places = false; vm.browse(target) },
                            )
                        }
                    }
                }
                HorizontalDivider(color = Palette.line)
                other.path?.let { otherPath ->
                    DropdownMenuItem(
                        text = { Text("Same folder as the other pane") },
                        onClick = { places = false; vm.browse(otherPath) },
                    )
                }
                DropdownMenuItem(text = { Text("Type a path…") }, onClick = { places = false; onAsk(NameAsk.GoTo(vm)) })
            }
        }
        Spacer(Modifier.width(4.dp))
        SmallTile("+", enabled = vm.path != null && vm.error == null) { onAsk(NameAsk.NewFolder(vm)) }
        Spacer(Modifier.width(4.dp))
        Box {
            SmallTile("⋮") { menu = true }
            DropdownMenu(expanded = menu, onDismissRequest = { menu = false }) {
                DropdownMenuItem(text = { Text("New folder…") }, onClick = { menu = false; onAsk(NameAsk.NewFolder(vm)) })
                val single = vm.selectedPaths().singleOrNull()
                DropdownMenuItem(
                    text = { Text("Rename…", color = if (single != null) Palette.text else Palette.dim) },
                    enabled = single != null,
                    onClick = { menu = false; single?.let { onAsk(NameAsk.Rename(vm, it)) } },
                )
                val allSelected = vm.allSelected()
                DropdownMenuItem(
                    text = { Text(if (allSelected) "Select none" else "Select all") },
                    onClick = { menu = false; if (allSelected) vm.clearSelection() else vm.selectAll() },
                )
                HorizontalDivider(color = Palette.line)
                DropdownMenuItem(text = { Text(vm.scanButtonLabel()) }, onClick = { menu = false; vm.onScanButton() })
                DropdownMenuItem(text = { Text("Refresh") }, onClick = { menu = false; vm.refresh() })
                DropdownMenuItem(
                    text = { Text((if (vm.showHidden) "✓ " else "") + "Show hidden files") },
                    onClick = { menu = false; vm.updateShowHidden(!vm.showHidden) },
                )
                DropdownMenuItem(
                    text = { Text(if (vm.sortByName) "Sort by size" else "Sort by name") },
                    onClick = { menu = false; vm.updateSort(!vm.sortByName) },
                )
            }
        }
    }
}

@Composable
private fun SmallTile(glyph: String, enabled: Boolean = true, onClick: () -> Unit) {
    val shape = RoundedCornerShape(8.dp)
    Box(
        Modifier
            .size(34.dp)
            .clip(shape)
            .background(Palette.control)
            .border(1.dp, Palette.controlBorder, shape)
            .clickable(enabled = enabled, onClick = onClick),
        contentAlignment = Alignment.Center,
    ) {
        Text(glyph, color = Palette.textSoft.copy(alpha = if (enabled) 1f else 0.35f), fontSize = 17.sp)
    }
}

@Composable
private fun PaneNote(text: String, error: Boolean = false) {
    Box(Modifier.fillMaxSize().padding(16.dp), contentAlignment = Alignment.Center) {
        Text(text, color = if (error) Palette.error else Palette.muted, fontSize = 13.sp)
    }
}

/** Tap the circle (or a file) to select; tap a folder to open it; long-press to select. */
@OptIn(ExperimentalFoundationApi::class)
@Composable
private fun PaneRow(entry: Entry, selected: Boolean, sizeText: String, onToggle: () -> Unit, onOpen: () -> Unit) {
    val folder = entry.kind == Kind.FOLDER
    Row(
        Modifier
            .fillMaxWidth()
            .background(if (selected) Palette.green.copy(alpha = 0.12f) else Color.Transparent)
            .combinedClickable(onClick = { if (folder) onOpen() else onToggle() }, onLongClick = onToggle)
            .heightIn(min = 44.dp)
            .padding(start = 6.dp, end = 10.dp, top = 4.dp, bottom = 4.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Box(
            Modifier
                .size(36.dp)
                .clip(CircleShape)
                .clickable(onClick = onToggle),
            contentAlignment = Alignment.Center,
        ) {
            Box(
                Modifier
                    .size(18.dp)
                    .clip(CircleShape)
                    .background(if (selected) Palette.green else Color.Transparent)
                    .border(1.5.dp, if (selected) Palette.green else Palette.muted, CircleShape),
                contentAlignment = Alignment.Center,
            ) {
                if (selected) Text("✓", color = Palette.background, fontSize = 11.sp, fontWeight = FontWeight.Bold)
            }
        }
        Text(
            when (entry.kind) { Kind.FOLDER -> "▰"; Kind.LINK -> "↗"; Kind.FILE -> "▤"; else -> "·" },
            color = if (folder) Palette.green else Color(0xFFB9C7AF),
            fontSize = 13.sp,
        )
        Spacer(Modifier.width(8.dp))
        Text(
            entry.name,
            Modifier.weight(1f),
            color = Palette.textSoft,
            fontSize = 13.sp,
            maxLines = 1,
            overflow = TextOverflow.MiddleEllipsis,
        )
        Spacer(Modifier.width(6.dp))
        Text(sizeText, style = mono(11, if (entry.bytes == null) Palette.dim else Color(0xFFBBC5BB)), maxLines = 1)
        if (folder) Text("  ›", color = Palette.dim, fontSize = 14.sp)
    }
}

@Composable
private fun QueueStrip(job: app.diskscout.copy.Engine.JobInfo, paused: Boolean, onOpen: () -> Unit) {
    Column(
        Modifier
            .fillMaxWidth()
            .padding(top = 6.dp)
            .clip(RoundedCornerShape(10.dp))
            .background(Palette.panel)
            .clickable(onClick = onOpen)
            .padding(horizontal = 10.dp, vertical = 7.dp),
    ) {
        Text(
            "${if (job.move) "Moving" else "Copying"} ${Copies.title(job)}",
            color = Palette.textSoft,
            fontSize = 12.sp,
            maxLines = 1,
            overflow = TextOverflow.Ellipsis,
        )
        Spacer(Modifier.height(4.dp))
        Bar(Copies.fraction(job), Modifier.fillMaxWidth(), height = 4.dp)
        Spacer(Modifier.height(4.dp))
        Text(Copies.statusLine(job, paused), style = mono(10, Palette.muted), maxLines = 1, overflow = TextOverflow.Ellipsis)
    }
}

@Composable
private fun ConflictDialog(prompt: ConflictPrompt, onChoose: (ConflictChoice?) -> Unit) {
    AlertDialog(
        onDismissRequest = { onChoose(null) },
        title = { Text(prompt.title) },
        text = {
            Column {
                Text(
                    "Folders with the same name are merged; this choice applies to the files inside. " +
                        "You can set a fixed answer with “If it exists”.",
                    fontSize = 13.sp,
                    color = Palette.muted,
                )
                Spacer(Modifier.height(10.dp))
                for (option in listOf(ConflictChoice.KEEP_BOTH, ConflictChoice.REPLACE, ConflictChoice.SKIP)) {
                    Column(
                        Modifier
                            .fillMaxWidth()
                            .clip(RoundedCornerShape(8.dp))
                            .clickable { onChoose(option) }
                            .padding(vertical = 8.dp, horizontal = 4.dp),
                    ) {
                        Text(option.label, color = Palette.green, fontSize = 15.sp)
                        Text(option.description, style = mono(10, Palette.dim))
                    }
                }
            }
        },
        confirmButton = {},
        dismissButton = { TextButton(onClick = { onChoose(null) }) { Text("Cancel") } },
    )
}

@Composable
fun NameDialog(ask: NameAsk, onDone: () -> Unit, onMessage: (String) -> Unit) {
    // Start with the text selected (for a rename, the name without its extension), so typing replaces it.
    var field by remember(ask) {
        val end = if (ask is NameAsk.Rename) ask.initial.lastIndexOf('.').takeIf { it > 0 } ?: ask.initial.length
        else ask.initial.length
        mutableStateOf(TextFieldValue(ask.initial, TextRange(0, end)))
    }
    val text = field.text
    val focus = remember { FocusRequester() }
    LaunchedEffect(ask) { focus.requestFocus() }
    val scope = rememberCoroutineScope()
    AlertDialog(
        onDismissRequest = onDone,
        title = { Text(ask.title) },
        text = {
            OutlinedTextField(value = field, onValueChange = { field = it }, singleLine = true, modifier = Modifier.focusRequester(focus))
        },
        confirmButton = {
            TextButton(onClick = {
                when (ask) {
                    is NameAsk.GoTo -> {
                        val typed = text.trim().trimEnd('/').ifEmpty { "/" }
                        // Resolve links such as /sdcard, so the pane knows which volume it is on.
                        val target = runCatching { File(typed).canonicalPath }.getOrDefault(typed)
                        if (File(target).isDirectory) { ask.vm.browse(target); onDone() }
                        else onMessage("No folder at $target")
                    }
                    is NameAsk.Rename -> scope.launch {
                        val error = ask.vm.rename(ask.path, text)
                        if (error == null) onDone() else onMessage(error)
                    }
                    is NameAsk.NewFolder -> scope.launch {
                        val error = ask.vm.newFolder(text)
                        if (error == null) onDone() else onMessage(error)
                    }
                }
            }) { Text(ask.action) }
        },
        dismissButton = { TextButton(onClick = onDone) { Text("Cancel") } },
    )
}
