package app.diskscout.ui

import androidx.activity.compose.BackHandler
import androidx.compose.foundation.ExperimentalFoundationApi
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
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Switch
import androidx.compose.material3.SwitchDefaults
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import app.diskscout.data.Entry
import app.diskscout.data.Format
import app.diskscout.data.Kind
import app.diskscout.data.Opener
import app.diskscout.data.ScanManager
import app.diskscout.data.Storage
import java.io.File


@OptIn(ExperimentalFoundationApi::class)
@Composable
fun FilesScreen(
    vm: FilesViewModel,
    hasAccess: Boolean,
    onGrant: () -> Unit,
    onMessage: (String) -> Unit,
    onDualPane: () -> Unit,
) {
    val context = LocalContext.current
    var nameAsk by remember { mutableStateOf<NameAsk?>(null) }
    nameAsk?.let { ask -> NameDialog(ask, onDone = { nameAsk = null }, onMessage = onMessage) }
    LaunchedEffect(hasAccess) { if (hasAccess) vm.start() }
    BackHandler(enabled = vm.canGoBack) { vm.back() }

    if (!hasAccess) {
        LazyColumn(contentPadding = PaddingValues(16.dp)) {
            item { AllFilesPermissionCard(onGrant) }
        }
        return
    }

    val sorted = remember(vm.entries, vm.sortByName) { vm.sorted() }
    val known = vm.entries.mapNotNull { it.bytes }
    val maxBytes = known.maxOrNull() ?: 0L
    val shareBase = vm.total?.bytes ?: known.sum()
    val coversHere = vm.jobCoversHere()

    LazyColumn(Modifier.fillMaxSize(), contentPadding = PaddingValues(start = 12.dp, end = 12.dp, bottom = 24.dp)) {
        item { Controls(vm, onNewFolder = { nameAsk = NameAsk.NewFolder(vm) }, onDualPane = onDualPane) }
        item { Spacer(Modifier.height(12.dp)) }
        item { Breadcrumbs(vm) }
        item { Heading(vm) }
        stickyHeader { TableHead(vm) }
        when {
            vm.error != null -> item { EmptyState(vm.error!!, error = true) }
            vm.loading && vm.entries.isEmpty() -> item { EmptyState("Reading folder…") }
            vm.entries.isEmpty() -> item { EmptyState("This folder is empty.") }
            else -> items(sorted, key = { it.path }) { entry ->
                EntryRow(
                    entry = entry,
                    sizeText = vm.sizeLabel(entry),
                    scanning = coversHere && vm.job?.current == entry.path,
                    fraction = if (entry.bytes != null && maxBytes > 0) entry.bytes.toFloat() / maxBytes else 0f,
                    share = if (entry.bytes != null && shareBase > 0) Format.percent(entry.bytes, shareBase) else "",
                    onOpenFolder = { vm.browse(entry.path) },
                    onOpenFile = { Opener.openFile(context, entry.path)?.let(onMessage) },
                    onShowInFiles = {
                        val target = if (entry.kind == Kind.FOLDER) entry.path else File(entry.path).parent ?: entry.path
                        Opener.openFolder(context, target, Storage.volumeFor(target, vm.volumes))?.let(onMessage)
                    },
                    onCopyPath = {
                        Opener.copyPath(context, entry.path)
                        onMessage("Path copied")
                    },
                    onRename = { nameAsk = NameAsk.Rename(vm, entry.path) },
                )
            }
        }
        item { BottomCap() }
        item {
            Text(
                "Sizes are the space files take on the phone's storage. Android hides Android/data and Android/obb " +
                    "from all apps since Android 11; those bytes show up as each app's data on the Apps tab.",
                Modifier.padding(horizontal = 4.dp, vertical = 14.dp),
                color = Color(0xFF737D74),
                fontSize = 11.sp,
                lineHeight = 15.sp,
            )
        }
    }
}

@Composable
fun AllFilesPermissionCard(onGrant: () -> Unit) {
    val modern = android.os.Build.VERSION.SDK_INT >= android.os.Build.VERSION_CODES.R
    PermissionCard(
        title = "Allow access to all files",
        why = "To add up folder sizes, Disk Scout needs to read the names and sizes of everything in your " +
            "phone's shared storage (and SD card). It only changes files when you ask it to: copy, move, " +
            "rename, make a new folder or delete what you pick in Clean up. It never uploads anything — " +
            "the app has no internet permission at all.",
        steps = if (modern) listOf(
            "Tap the button below. Android opens the \"All files access\" page for Disk Scout.",
            "Turn on \"Allow access to manage all files\".",
            "Press back to return here; the files appear straight away.",
        ) else listOf(
            "Tap the button below.",
            "Choose \"Allow\" when Android asks about photos, media and files.",
        ),
        button = if (modern) "Open All files access" else "Allow storage access",
        note = "Dual pane and Clean up need this access to copy, move and delete files.",
        onGrant = onGrant,
    )
}

@Composable
private fun Controls(vm: FilesViewModel, onNewFolder: () -> Unit, onDualPane: () -> Unit) {
    Card {
        Column(Modifier.padding(12.dp)) {
            Row(verticalAlignment = Alignment.CenterVertically) {
                IconTileButton("↑", enabled = vm.parent != null) { vm.goUp() }
                Spacer(Modifier.width(9.dp))
                LocationPicker(vm, Modifier.weight(1f))
                Spacer(Modifier.width(9.dp))
                IconTileButton("↻") { vm.refresh() }
            }
            Spacer(Modifier.height(10.dp))
            Row(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                Chip("+ New folder", onClick = onNewFolder)
                Chip("◫ Dual pane · copy & move", onClick = onDualPane)
            }
            Spacer(Modifier.height(10.dp))
            Row(verticalAlignment = Alignment.CenterVertically) {
                Switch(
                    checked = vm.auto,
                    onCheckedChange = { vm.updateAuto(it) },
                    colors = SwitchDefaults.colors(
                        checkedThumbColor = Palette.green,
                        checkedTrackColor = Palette.green.copy(alpha = 0.18f),
                        checkedBorderColor = Palette.green.copy(alpha = 0.5f),
                        uncheckedThumbColor = Palette.muted,
                        uncheckedTrackColor = Palette.control,
                        uncheckedBorderColor = Color(0xFF3B443D),
                    ),
                )
                Spacer(Modifier.width(8.dp))
                Text("Auto-calculate", color = Color(0xFFB7C0B7), fontSize = 13.sp)
                Spacer(Modifier.weight(1f))
                DepthPicker(vm)
            }
            Spacer(Modifier.height(10.dp))
            val stop = vm.jobCoversHere()
            ActionButton(
                vm.scanButtonLabel(),
                Modifier.fillMaxWidth(),
                enabled = !vm.loading && vm.error == null && (stop || vm.folders.isNotEmpty()),
                stop = stop,
            ) { vm.onScanButton() }
            val (status, isError) = vm.scanStatus()
            if (status.isNotEmpty()) {
                Spacer(Modifier.height(10.dp))
                StatusLine(status, isError)
            }
        }
    }
}

@Composable
private fun LocationPicker(vm: FilesViewModel, modifier: Modifier) {
    var open by remember { mutableStateOf(false) }
    val shape = RoundedCornerShape(8.dp)
    Box(modifier) {
        Row(
            Modifier
                .fillMaxWidth()
                .height(38.dp)
                .clip(shape)
                .background(Palette.control)
                .border(1.dp, Palette.controlBorder, shape)
                .clickable { open = true }
                .padding(horizontal = 10.dp),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            Text("⌂", color = Palette.green, fontSize = 17.sp)
            Spacer(Modifier.width(8.dp))
            Text("Go to…", color = Color(0xFFE5E9E2), fontSize = 13.sp, modifier = Modifier.weight(1f))
            Text("▾", color = Palette.muted, fontSize = 12.sp)
        }
        DropdownMenu(expanded = open, onDismissRequest = { open = false }) {
            for (volume in vm.volumes) {
                DropdownMenuItem(
                    text = { Text("${volume.name}  ·  ${Format.bytes(volume.free)} free") },
                    onClick = { open = false; vm.browse(volume.path) },
                )
                if (volume.primary) {
                    for (folder in listOf("Download", "DCIM", "Pictures", "Movies", "Documents", "Android/media")) {
                        val target = "${volume.path}/$folder"
                        if (!File(target).isDirectory) continue
                        DropdownMenuItem(
                            text = { Text("    $folder", color = Palette.muted) },
                            onClick = { open = false; vm.browse(target) },
                        )
                    }
                }
            }
            HorizontalDivider(color = Palette.line)
            DropdownMenuItem(
                text = { Text("Forget remembered sizes", color = Palette.stop) },
                onClick = { open = false; vm.clearRemembered() },
            )
        }
    }
}

@Composable
private fun DepthPicker(vm: FilesViewModel) {
    var open by remember { mutableStateOf(false) }
    val shape = RoundedCornerShape(8.dp)
    Box {
        Row(
            Modifier
                .height(38.dp)
                .clip(shape)
                .background(Palette.control)
                .border(1.dp, Palette.controlBorder, shape)
                .clickable { open = true }
                .padding(horizontal = 10.dp),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            Text("Depth ", color = Color(0xFF859086), fontSize = 12.sp)
            Text(levels(vm.depth), color = Color(0xFFE5E9E2), fontSize = 12.sp)
            Text("  ▾", color = Palette.muted, fontSize = 12.sp)
        }
        DropdownMenu(expanded = open, onDismissRequest = { open = false }) {
            for (depth in 1..ScanManager.MAX_DEPTH) {
                DropdownMenuItem(
                    text = { Text(levels(depth), color = if (depth == vm.depth) Palette.green else Palette.text) },
                    onClick = { open = false; vm.updateDepth(depth) },
                )
            }
        }
    }
}

private fun levels(depth: Int) = "$depth level${if (depth == 1) "" else "s"}"

@Composable
private fun Breadcrumbs(vm: FilesViewModel) {
    val path = vm.path ?: return
    val volume = vm.volume
    val crumbs = ArrayList<Pair<String, String>>()
    if (volume != null) {
        crumbs.add(volume.name to volume.path)
        var accumulated = volume.path
        for (segment in path.removePrefix(volume.path).split('/').filter { it.isNotEmpty() }) {
            accumulated += "/$segment"
            crumbs.add(segment to accumulated)
        }
    } else {
        crumbs.add(path to path)
    }
    val scroll = rememberScrollState()
    LaunchedEffect(path) { scroll.scrollTo(scroll.maxValue) }
    Row(
        Modifier
            .fillMaxWidth()
            .clip(RoundedCornerShape(topStart = 13.dp, topEnd = 13.dp))
            .background(Palette.panel)
            .horizontalScroll(scroll)
            .heightIn(min = 42.dp)
            .padding(horizontal = 16.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        crumbs.forEachIndexed { index, (label, target) ->
            if (index > 0) Text("  /  ", style = mono(11, Color(0xFF5D675E)))
            val current = index == crumbs.lastIndex
            Text(
                label,
                style = mono(11, if (current) Palette.textSoft else Color(0xFF9DA69F)),
                modifier = if (current) Modifier else Modifier.clickable { vm.browse(target) }.padding(vertical = 8.dp),
            )
        }
    }
    HorizontalDivider(color = Palette.line, modifier = Modifier.background(Palette.panel))
}

@Composable
private fun Heading(vm: FilesViewModel) {
    val path = vm.path ?: return
    Column(
        Modifier
            .fillMaxWidth()
            .background(Palette.panel)
            .padding(start = 16.dp, end = 16.dp, top = 18.dp, bottom = 14.dp),
    ) {
        Row(verticalAlignment = Alignment.Bottom) {
            Text(
                if (vm.loading) "Loading…" else vm.displayName(path),
                color = Palette.text,
                fontSize = 18.sp,
                fontWeight = FontWeight.SemiBold,
                modifier = Modifier.weight(1f, fill = false),
                maxLines = 2,
                overflow = TextOverflow.Ellipsis,
            )
            vm.total?.let {
                Spacer(Modifier.width(8.dp))
                Text(Format.bytes(it.bytes), style = mono(14, Palette.green), fontWeight = FontWeight.Medium)
            }
        }
        Spacer(Modifier.height(5.dp))
        Text(path, style = mono(10, Color(0xFF778177)))
        vm.total?.let {
            Spacer(Modifier.height(3.dp))
            Text("Total calculated ${Format.age(it.at)}", style = mono(10, Color(0xFF778177)))
        }
        Spacer(Modifier.height(10.dp))
        Row(verticalAlignment = Alignment.CenterVertically) {
            vm.volume?.let { volume ->
                Text("${Format.bytes(volume.free)} free of ${Format.bytes(volume.total)}", style = mono(10, Color(0xFF859086)))
                Spacer(Modifier.width(8.dp))
                Bar(
                    if (volume.total > 0) volume.used.toFloat() / volume.total else 0f,
                    Modifier.width(64.dp),
                    height = 4.dp,
                    color = Palette.greenSoft,
                )
            }
            Spacer(Modifier.weight(1f))
            val count = vm.entries.size
            Text("$count ${if (count == 1) "ITEM" else "ITEMS"}", style = mono(10, Color(0xFF859086)))
        }
    }
}

@Composable
private fun TableHead(vm: FilesViewModel) {
    Column(Modifier.background(Palette.panel)) {
        Row(Modifier.fillMaxWidth().padding(horizontal = 16.dp)) {
            SortLabel("Name" + if (vm.sortByName) " ↑" else "", vm.sortByName, Modifier.weight(1f)) { vm.updateSort(true) }
            SortLabel("Size" + if (!vm.sortByName) " ↓" else "", !vm.sortByName) { vm.updateSort(false) }
        }
        HorizontalDivider(color = Color(0xFF2B332D))
    }
}

@Composable
private fun SortLabel(text: String, active: Boolean, modifier: Modifier = Modifier, onClick: () -> Unit) {
    Text(
        text.uppercase(),
        modifier.clickable(onClick = onClick).padding(vertical = 10.dp),
        style = mono(10, if (active) Palette.green else Color(0xFF788278)),
        letterSpacing = 0.8.sp,
    )
}

@Composable
private fun EmptyState(text: String, error: Boolean = false) {
    Box(
        Modifier
            .fillMaxWidth()
            .background(Palette.panel)
            .heightIn(min = 125.dp)
            .padding(24.dp),
        contentAlignment = Alignment.Center,
    ) {
        Text(text, color = if (error) Palette.error else Color(0xFF89938A), fontSize = 13.sp)
    }
}

@Composable
private fun BottomCap() {
    Box(
        Modifier
            .fillMaxWidth()
            .height(12.dp)
            .clip(RoundedCornerShape(bottomStart = 13.dp, bottomEnd = 13.dp))
            .background(Palette.panel),
    )
}

@Composable
private fun EntryRow(
    entry: Entry,
    sizeText: String,
    scanning: Boolean,
    fraction: Float,
    share: String,
    onOpenFolder: () -> Unit,
    onOpenFile: () -> Unit,
    onShowInFiles: () -> Unit,
    onCopyPath: () -> Unit,
    onRename: () -> Unit,
) {
    var menu by remember { mutableStateOf(false) }
    val folder = entry.kind == Kind.FOLDER
    Column(Modifier.background(Palette.panel)) {
        Row(
            Modifier
                .fillMaxWidth()
                .clickable {
                    when (entry.kind) {
                        Kind.FOLDER -> onOpenFolder()
                        Kind.FILE -> onOpenFile()
                        else -> menu = true
                    }
                }
                .heightIn(min = 54.dp)
                .padding(start = 14.dp, end = 4.dp, top = 7.dp, bottom = 7.dp),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            Box(
                Modifier
                    .size(31.dp)
                    .clip(RoundedCornerShape(7.dp))
                    .background(if (folder) Palette.green.copy(alpha = 0.1f) else Palette.iconTile),
                contentAlignment = Alignment.Center,
            ) {
                val glyph = when (entry.kind) {
                    Kind.FOLDER -> "▰"
                    Kind.LINK -> "↗"
                    Kind.FILE -> "▤"
                    else -> "·"
                }
                Text(glyph, color = if (folder) Palette.green else Color(0xFFB9C7AF), fontSize = 14.sp)
            }
            Spacer(Modifier.width(11.dp))
            Column(Modifier.weight(1f)) {
                Text(
                    entry.name,
                    color = Palette.textSoft,
                    fontSize = 14.sp,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis,
                )
                val details = buildList {
                    if (share.isNotEmpty()) add(share)
                    entry.sizedAt?.let { add(Format.age(it)) }
                    if (entry.kind == Kind.LINK) add("link")
                    entry.error?.let { add(it) }
                }.joinToString(" · ")
                if (details.isNotEmpty()) {
                    Text(details, style = mono(10, Palette.dim), maxLines = 1, overflow = TextOverflow.Ellipsis)
                }
            }
            Spacer(Modifier.width(8.dp))
            Column(horizontalAlignment = Alignment.End, modifier = Modifier.width(92.dp)) {
                val pending = folder && entry.bytes == null
                Text(
                    sizeText,
                    style = mono(
                        12,
                        when {
                            scanning -> Palette.green
                            pending -> Palette.dim
                            else -> Color(0xFFBBC5BB)
                        },
                    ),
                    maxLines = 1,
                )
                if (entry.bytes != null && fraction > 0f) {
                    Spacer(Modifier.height(5.dp))
                    Bar(fraction, Modifier.width(56.dp))
                }
            }
            Box {
                Text(
                    "⋮",
                    color = Palette.muted,
                    fontSize = 18.sp,
                    modifier = Modifier
                        .clip(RoundedCornerShape(6.dp))
                        .clickable { menu = true }
                        .padding(horizontal = 10.dp, vertical = 8.dp),
                )
                DropdownMenu(expanded = menu, onDismissRequest = { menu = false }) {
                    if (folder) {
                        DropdownMenuItem(text = { Text("Open") }, onClick = { menu = false; onOpenFolder() })
                    } else if (entry.kind == Kind.FILE) {
                        DropdownMenuItem(text = { Text("Open with…") }, onClick = { menu = false; onOpenFile() })
                    }
                    DropdownMenuItem(
                        text = { Text(if (folder) "Show in Files app" else "Show folder in Files app") },
                        onClick = { menu = false; onShowInFiles() },
                    )
                    DropdownMenuItem(text = { Text("Copy path") }, onClick = { menu = false; onCopyPath() })
                    DropdownMenuItem(text = { Text("Rename…") }, onClick = { menu = false; onRename() })
                }
            }
        }
        HorizontalDivider(color = Color(0xA3303832), modifier = Modifier.padding(horizontal = 12.dp))
    }
}
