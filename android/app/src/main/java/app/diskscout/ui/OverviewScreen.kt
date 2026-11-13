package app.diskscout.ui

import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import app.diskscout.data.Breakdown
import app.diskscout.data.Format
import app.diskscout.data.Volume

private val categoryColors = listOf(
    Color(0xFFC5F36D), Color(0xFF8FD18B), Color(0xFF6FB3A3), Color(0xFF8F9FD8), Color(0xFFB7A7E0), Color(0xFF4A544B),
)

@Composable
fun OverviewScreen(
    vm: OverviewViewModel,
    hasAllFiles: Boolean,
    hasUsageAccess: Boolean,
    onGrantAllFiles: () -> Unit,
    onGrantUsage: () -> Unit,
    onOpenFiles: () -> Unit,
    onOpenApps: () -> Unit,
) {
    LaunchedEffect(Unit) { vm.refresh() }

    LazyColumn(Modifier.fillMaxSize(), contentPadding = PaddingValues(start = 12.dp, end = 12.dp, bottom = 24.dp)) {
        item {
            Column(Modifier.padding(start = 6.dp, end = 6.dp, top = 22.dp, bottom = 20.dp)) {
                Eyebrow("Your storage, decoded")
                Spacer(Modifier.height(12.dp))
                Text(
                    "Find what's taking up space.",
                    color = Palette.text,
                    fontSize = 34.sp,
                    lineHeight = 37.sp,
                    fontWeight = FontWeight.Medium,
                    letterSpacing = (-1.2).sp,
                )
                Spacer(Modifier.height(12.dp))
                Text(
                    "Explore your folders and apps, spot the space hogs, and decide what to do next.",
                    color = Color(0xFF9DA69F),
                    fontSize = 14.sp,
                    lineHeight = 20.sp,
                )
            }
        }
        for (volume in vm.volumes) {
            item(key = volume.path) {
                VolumeCard(
                    volume,
                    breakdown = if (volume.primary) vm.breakdown else null,
                    loading = volume.primary && vm.breakdownLoading,
                    onCalculate = if (volume.primary && hasUsageAccess) vm::calculateBreakdown else null,
                )
                Spacer(Modifier.height(12.dp))
            }
        }
        item {
            Card {
                Column(Modifier.padding(vertical = 6.dp)) {
                    Text("SETUP", style = mono(10, Color(0xFF788278)), modifier = Modifier.padding(start = 16.dp, top = 10.dp, bottom = 4.dp), letterSpacing = 0.8.sp)
                    SetupRow(
                        "All files access",
                        "Browse folders and calculate their sizes",
                        hasAllFiles,
                        onClick = if (hasAllFiles) onOpenFiles else onGrantAllFiles,
                    )
                    HorizontalDivider(color = Palette.line, modifier = Modifier.padding(horizontal = 12.dp))
                    SetupRow(
                        "Usage access",
                        "See each app's app, data and cache sizes",
                        hasUsageAccess,
                        onClick = if (hasUsageAccess) onOpenApps else onGrantUsage,
                    )
                }
            }
        }
        item {
            Text(
                "Disk Scout is read-only: it never deletes, moves or uploads anything, and has no internet " +
                    "permission. Calculated folder sizes are remembered on the phone for 30 days.",
                Modifier.padding(horizontal = 6.dp, vertical = 16.dp),
                color = Color(0xFF737D74),
                fontSize = 11.sp,
                lineHeight = 15.sp,
            )
        }
    }
}

@Composable
private fun VolumeCard(volume: Volume, breakdown: Breakdown?, loading: Boolean, onCalculate: (() -> Unit)?) {
    Card {
        Column(Modifier.padding(16.dp)) {
            Text(volume.name.uppercase(), style = mono(10, Color(0xFF788278)), letterSpacing = 0.8.sp)
            Spacer(Modifier.height(10.dp))
            Row(verticalAlignment = Alignment.Bottom) {
                Text(Format.bytes(volume.used), style = mono(26, Palette.text), fontWeight = FontWeight.Medium)
                Spacer(Modifier.width(8.dp))
                Text("used of ${Format.bytes(volume.total)}", color = Palette.muted, fontSize = 13.sp, modifier = Modifier.padding(bottom = 4.dp))
            }
            Spacer(Modifier.height(12.dp))
            if (breakdown != null) {
                val parts = listOf(
                    "Apps" to breakdown.apps,
                    "Images" to breakdown.images,
                    "Videos" to breakdown.videos,
                    "Audio" to breakdown.audio,
                    "Other files" to breakdown.otherFiles,
                    "System & other" to breakdown.systemAndOther,
                )
                StackedBar(parts.map { it.second }, volume.total)
                Spacer(Modifier.height(12.dp))
                parts.forEachIndexed { index, (label, bytes) ->
                    Row(Modifier.padding(vertical = 3.dp), verticalAlignment = Alignment.CenterVertically) {
                        Box(Modifier.size(8.dp).clip(CircleShape).background(categoryColors[index]))
                        Spacer(Modifier.width(10.dp))
                        Text(label, color = Palette.textSoft, fontSize = 13.sp, modifier = Modifier.weight(1f))
                        Text(Format.bytes(bytes), style = mono(12, Color(0xFFBBC5BB)))
                    }
                }
            } else {
                Bar(if (volume.total > 0) volume.used.toFloat() / volume.total else 0f, Modifier.fillMaxWidth(), height = 8.dp, color = Palette.greenSoft)
                if (loading) {
                    Spacer(Modifier.height(10.dp))
                    StatusLine("Working out what's using it…")
                } else if (onCalculate != null) {
                    Spacer(Modifier.height(14.dp))
                    ActionButton("Calculate what's using it", Modifier.fillMaxWidth(), onClick = onCalculate)
                }
            }
            Spacer(Modifier.height(12.dp))
            Row {
                Text("${Format.bytes(volume.free)} free", style = mono(11, Palette.green))
                Spacer(Modifier.weight(1f))
                Text(Format.percent(volume.used, volume.total) + " used", style = mono(11, Color(0xFF859086)))
            }
        }
    }
}

@Composable
private fun StackedBar(values: List<Long>, total: Long) {
    Row(
        Modifier
            .fillMaxWidth()
            .height(10.dp)
            .clip(RoundedCornerShape(3.dp))
            .background(Palette.barTrack),
    ) {
        values.forEachIndexed { index, value ->
            if (total > 0 && value > 0) {
                Box(
                    Modifier
                        .fillMaxHeight()
                        .weight(value.toFloat() / total)
                        .background(categoryColors[index]),
                )
            }
        }
        val rest = total - values.sum()
        if (total > 0 && rest > 0) Spacer(Modifier.weight(rest.toFloat() / total))
    }
}

@Composable
private fun SetupRow(title: String, detail: String, granted: Boolean, onClick: () -> Unit) {
    Row(
        Modifier
            .fillMaxWidth()
            .clickable(onClick = onClick)
            .padding(horizontal = 16.dp, vertical = 12.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Column(Modifier.weight(1f)) {
            Text(title, color = Palette.textSoft, fontSize = 14.sp)
            Text(detail, color = Palette.dim, fontSize = 12.sp)
        }
        Spacer(Modifier.width(10.dp))
        if (granted) {
            Text("✓ On", style = mono(11, Palette.green))
        } else {
            Text("Grant →", style = mono(11, Palette.stop))
        }
    }
}
