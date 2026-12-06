package app.diskscout.ui

import androidx.activity.compose.BackHandler
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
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
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import app.diskscout.copy.Copies
import app.diskscout.copy.Engine
import app.diskscout.data.Format

/** The copy queue: every copy or move with its progress, and the status of each file. */
@Composable
fun QueueScreen(copies: Copies, onClose: () -> Unit) {
    val queue by copies.state.collectAsState()
    var detail by rememberSaveable { mutableStateOf<Int?>(null) }
    DisposableEffect(Unit) {
        copies.watch(true)
        onDispose { copies.watch(false) }
    }
    BackHandler { if (detail != null) detail = null else onClose() }

    val shown = detail?.let { id -> queue.jobs.firstOrNull { it.id == id } }
    if (detail != null && shown != null) {
        JobDetail(copies, shown, queue.paused, onBack = { detail = null })
        return
    }

    Column(Modifier.fillMaxSize().padding(horizontal = 12.dp)) {
        Row(Modifier.fillMaxWidth().padding(vertical = 8.dp), verticalAlignment = Alignment.CenterVertically) {
            Chip("‹ Back", onClick = onClose)
            Spacer(Modifier.width(10.dp))
            Text("Copy queue", color = Palette.text, fontSize = 17.sp, fontWeight = FontWeight.SemiBold)
            Spacer(Modifier.weight(1f))
            Chip(if (queue.paused) "Resume" else "Pause", highlight = queue.paused) { copies.setPaused(!queue.paused) }
            Spacer(Modifier.width(6.dp))
            Chip("Clear finished") { copies.clearFinished() }
        }
        if (queue.jobs.isEmpty()) {
            Text(
                "Nothing in the queue. Select items in one pane and tap Copy or Move to send them to the other pane.",
                Modifier.padding(16.dp),
                color = Palette.muted,
                fontSize = 13.sp,
            )
            return
        }
        LazyColumn(contentPadding = PaddingValues(bottom = 24.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
            items(queue.jobs.reversed(), key = { it.id }) { job ->
                JobCard(copies, job, queue.paused, onOpen = { detail = job.id })
            }
        }
    }
}

@Composable
private fun JobCard(copies: Copies, job: Engine.JobInfo, paused: Boolean, onOpen: () -> Unit) {
    Card {
        Column(Modifier.clickable(onClick = onOpen).padding(12.dp)) {
            Row(verticalAlignment = Alignment.CenterVertically) {
                Text(phaseGlyph(job), color = phaseColor(job), fontSize = 15.sp)
                Spacer(Modifier.width(8.dp))
                Text(
                    Copies.title(job),
                    Modifier.weight(1f),
                    color = Palette.text,
                    fontSize = 14.sp,
                    fontWeight = FontWeight.Medium,
                    maxLines = 1,
                    overflow = TextOverflow.MiddleEllipsis,
                )
            }
            Text(
                "${if (job.move) "Move" else "Copy"} to ${job.dest}",
                style = mono(10, Palette.dim),
                maxLines = 1,
                overflow = TextOverflow.StartEllipsis,
            )
            Spacer(Modifier.height(8.dp))
            if (job.phase != "error") Bar(Copies.fraction(job), Modifier.fillMaxWidth(), height = 4.dp)
            Spacer(Modifier.height(6.dp))
            Text(
                Copies.statusLine(job, paused),
                color = if (job.phase == "error" || job.failed > 0) Palette.error else Palette.muted,
                fontSize = 12.sp,
            )
            if (job.phase == "running" && job.currentName.isNotEmpty()) {
                Text(job.currentName, style = mono(10, Palette.dim), maxLines = 1, overflow = TextOverflow.MiddleEllipsis)
            }
            Spacer(Modifier.height(8.dp))
            Row(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                if (job.isActive) Chip("Cancel") { copies.cancel(job.id) }
                if (!job.isActive && (job.phase == "error" || job.failed + job.cancelled > 0)) {
                    Chip("Retry", highlight = true) { copies.retry(job.id) }
                }
                if (!job.isActive) Chip("Remove") { copies.remove(job.id) }
                Chip("Files ›", onClick = onOpen)
            }
        }
    }
}

private val filters = listOf("all" to "All", "remaining" to "Remaining", "done" to "Done", "issues" to "Issues")

@Composable
private fun JobDetail(copies: Copies, job: Engine.JobInfo, paused: Boolean, onBack: () -> Unit) {
    var filter by rememberSaveable { mutableStateOf("all") }
    // Re-read whenever the queue publishes (job is a fresh snapshot each time).
    val tasks = remember(job, filter) { copies.tasks(job.id, filter) }
    Column(Modifier.fillMaxSize().padding(horizontal = 12.dp)) {
        Row(Modifier.fillMaxWidth().padding(vertical = 8.dp), verticalAlignment = Alignment.CenterVertically) {
            Chip("‹ Queue", onClick = onBack)
            Spacer(Modifier.width(10.dp))
            Text(
                Copies.title(job),
                Modifier.weight(1f),
                color = Palette.text,
                fontSize = 16.sp,
                fontWeight = FontWeight.SemiBold,
                maxLines = 1,
                overflow = TextOverflow.MiddleEllipsis,
            )
        }
        Text(Copies.statusLine(job, paused), color = Palette.muted, fontSize = 12.sp)
        Spacer(Modifier.height(8.dp))
        Row(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
            for ((key, label) in filters) Chip(label, highlight = filter == key) { filter = key }
        }
        Spacer(Modifier.height(8.dp))
        if (job.phase == "scanning") {
            Text("Scanning…", color = Palette.muted, fontSize = 13.sp)
            return
        }
        if (job.phase == "error") {
            Text(job.error, color = Palette.error, fontSize = 13.sp)
            return
        }
        LazyColumn(
            Modifier
                .fillMaxWidth()
                .clip(RoundedCornerShape(12.dp))
                .background(Palette.panel),
            contentPadding = PaddingValues(vertical = 4.dp),
        ) {
            items(tasks, key = { it.index }) { task -> TaskRow(task, job.move) }
            if (tasks.size >= 3000) {
                item { Text("Showing the first 3,000.", Modifier.padding(12.dp), style = mono(10, Palette.dim)) }
            }
        }
    }
}

@Composable
private fun TaskRow(task: Engine.TaskInfo, move: Boolean) {
    val (label, color) = when (task.state) {
        "pending" -> "Queued" to Palette.dim
        "copying" -> (if (task.size > 0) "${(task.copied * 100 / task.size)}%" else "…") to Palette.green
        "done" -> (if (task.kind == Engine.DIR) "Created" else if (move) "Moved" else "Copied") to Palette.green
        "skipped" -> "Skipped" to Color(0xFFFFC46B)
        "failed" -> "Failed" to Palette.error
        else -> "Cancelled" to Palette.muted
    }
    Column(Modifier.fillMaxWidth().padding(horizontal = 12.dp, vertical = 6.dp)) {
        Row(verticalAlignment = Alignment.CenterVertically) {
            Text(label, Modifier.width(72.dp), style = mono(10, color))
            Text(
                (if (task.kind == Engine.DIR || task.kind == Engine.WHOLE) "▰ " else "") + task.display,
                Modifier.weight(1f),
                color = Palette.textSoft,
                fontSize = 12.sp,
                maxLines = 1,
                overflow = TextOverflow.MiddleEllipsis,
            )
            if (task.kind == Engine.FILE) Text(Format.bytes(task.size), style = mono(10, Palette.dim))
        }
        if (task.detail.isNotEmpty() && task.state != "done") {
            Text(task.detail, Modifier.padding(start = 72.dp), style = mono(10, Palette.dim))
        }
    }
    HorizontalDivider(color = Palette.line.copy(alpha = 0.6f))
}

private fun phaseGlyph(job: Engine.JobInfo) = when (job.phase) {
    "scanning" -> "⌕"
    "waiting" -> "◷"
    "running" -> "➜"
    "finished" -> if (job.failed > 0) "⚠" else "✓"
    "cancelled" -> "◼"
    else -> "✕"
}

private fun phaseColor(job: Engine.JobInfo) = when (job.phase) {
    "finished" -> if (job.failed > 0) Color(0xFFFFC46B) else Palette.green
    "error" -> Palette.error
    "running" -> Palette.green
    else -> Palette.muted
}
