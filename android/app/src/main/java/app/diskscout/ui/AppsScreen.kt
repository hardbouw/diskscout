package app.diskscout.ui

import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.horizontalScroll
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
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Switch
import androidx.compose.material3.SwitchDefaults
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.remember
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import app.diskscout.data.Access
import app.diskscout.data.AppUsage
import app.diskscout.data.Format

@Composable
fun AppsScreen(vm: AppsViewModel, hasUsageAccess: Boolean, onGrant: () -> Unit) {
    val context = LocalContext.current
    if (!hasUsageAccess) {
        LazyColumn(contentPadding = PaddingValues(16.dp)) {
            item { UsageAccessPermissionCard(onGrant) }
        }
        return
    }

    val visible = remember(vm.apps, vm.sort, vm.showSystem) { vm.visible() }
    val maxValue = visible.maxOfOrNull { vm.sortValue(it) } ?: 0L

    LazyColumn(Modifier.fillMaxSize(), contentPadding = PaddingValues(start = 12.dp, end = 12.dp, bottom = 24.dp)) {
        item {
            Card {
                Column(Modifier.padding(14.dp)) {
                    val shown = visible.sumOf { it.total }
                    Row(verticalAlignment = Alignment.Bottom) {
                        Text("Apps", color = Palette.text, fontSize = 18.sp, fontWeight = FontWeight.SemiBold)
                        Spacer(Modifier.width(8.dp))
                        if (vm.apps.isNotEmpty()) Text(Format.bytes(shown), style = mono(14, Palette.green))
                        Spacer(Modifier.weight(1f))
                        if (vm.loadedAt != null) IconTileButton("↻", enabled = !vm.loading) { vm.load() }
                    }
                    Spacer(Modifier.height(6.dp))
                    val cache = visible.sumOf { it.cacheBytes }
                    Text(
                        when {
                            vm.loading -> "Reading app sizes… ${vm.progress.first}/${vm.progress.second}"
                            vm.error != null -> vm.error!!
                            vm.loadedAt == null -> "App sizes aren't calculated yet."
                            else -> "${visible.size} apps · ${Format.bytes(cache)} of it is cache" +
                                (vm.loadedAt?.let { " · read ${Format.age(it)}" } ?: "")
                        },
                        style = mono(10, if (vm.error != null) Palette.error else Color(0xFF859086)),
                    )
                    Spacer(Modifier.height(10.dp))
                    Row(verticalAlignment = Alignment.CenterVertically) {
                        Switch(
                            checked = vm.showSystem,
                            onCheckedChange = { vm.updateShowSystem(it) },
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
                        Text("Include system apps", color = Color(0xFFB7C0B7), fontSize = 13.sp)
                    }
                    Spacer(Modifier.height(10.dp))
                    Row(Modifier.horizontalScroll(rememberScrollState())) {
                        for (option in AppSort.entries) {
                            val active = option == vm.sort
                            val shape = RoundedCornerShape(16.dp)
                            Text(
                                option.label,
                                Modifier
                                    .padding(end = 8.dp)
                                    .clip(shape)
                                    .background(if (active) Palette.green.copy(alpha = 0.12f) else Palette.control)
                                    .border(1.dp, if (active) Palette.green.copy(alpha = 0.4f) else Palette.controlBorder, shape)
                                    .clickable { vm.updateSort(option) }
                                    .padding(horizontal = 12.dp, vertical = 6.dp),
                                color = if (active) Palette.green else Palette.textSoft,
                                fontSize = 12.sp,
                            )
                        }
                    }
                }
            }
        }
        item { Spacer(Modifier.height(12.dp)) }
        item {
            Box(
                Modifier
                    .fillMaxWidth()
                    .height(10.dp)
                    .clip(RoundedCornerShape(topStart = 13.dp, topEnd = 13.dp))
                    .background(Palette.panel),
            )
        }
        if (vm.apps.isEmpty()) {
            item {
                Box(
                    Modifier.fillMaxWidth().background(Palette.panel).heightIn(min = 125.dp).padding(16.dp),
                    contentAlignment = Alignment.Center,
                ) {
                    if (vm.loading) {
                        Text("Reading app sizes…", color = Color(0xFF89938A), fontSize = 13.sp)
                    } else {
                        ActionButton("Calculate app sizes", Modifier.fillMaxWidth()) { vm.load() }
                    }
                }
            }
        }
        items(visible, key = { it.packageName }) { app ->
            AppRow(app, vm.sortValue(app), if (maxValue > 0) vm.sortValue(app).toFloat() / maxValue else 0f) {
                Access.openAppInfo(context, app.packageName)
            }
        }
        item {
            Box(
                Modifier
                    .fillMaxWidth()
                    .height(12.dp)
                    .clip(RoundedCornerShape(bottomStart = 13.dp, bottomEnd = 13.dp))
                    .background(Palette.panel),
            )
        }
        item {
            Text(
                "App = the installed app itself. Data = everything it stores, including its cache and its " +
                    "folders in Android/data. Tap an app to open its App info page, where Android lets you clear " +
                    "its cache or storage yourself — Disk Scout never does.",
                Modifier.padding(horizontal = 4.dp, vertical = 14.dp),
                color = Color(0xFF737D74),
                fontSize = 11.sp,
                lineHeight = 15.sp,
            )
        }
    }
}

@Composable
private fun AppRow(app: AppUsage, value: Long, fraction: Float, onClick: () -> Unit) {
    Column(Modifier.background(Palette.panel)) {
        Row(
            Modifier
                .fillMaxWidth()
                .clickable(onClick = onClick)
                .padding(horizontal = 14.dp, vertical = 9.dp),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            if (app.icon != null) {
                Image(app.icon, contentDescription = null, modifier = Modifier.size(34.dp))
            } else {
                Box(
                    Modifier.size(34.dp).clip(RoundedCornerShape(8.dp)).background(Palette.iconTile),
                    contentAlignment = Alignment.Center,
                ) { Text("▦", color = Color(0xFFB9C7AF)) }
            }
            Spacer(Modifier.width(12.dp))
            Column(Modifier.weight(1f)) {
                Row(verticalAlignment = Alignment.CenterVertically) {
                    Text(
                        app.label,
                        color = Palette.textSoft,
                        fontSize = 14.sp,
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis,
                        modifier = Modifier.weight(1f, fill = false),
                    )
                    if (app.system) {
                        Spacer(Modifier.width(6.dp))
                        Text("SYSTEM", style = mono(8, Palette.dim))
                    }
                }
                Text(
                    "App ${Format.bytes(app.appBytes)} · Data ${Format.bytes(app.dataBytes)} · Cache ${Format.bytes(app.cacheBytes)}",
                    color = Palette.dim,
                    fontSize = 11.sp,
                    lineHeight = 14.sp,
                    maxLines = 2,
                    overflow = TextOverflow.Ellipsis,
                )
            }
            Spacer(Modifier.width(8.dp))
            Column(horizontalAlignment = Alignment.End, modifier = Modifier.width(80.dp)) {
                Text(Format.bytes(value), style = mono(12, Color(0xFFBBC5BB)), maxLines = 1)
                if (fraction > 0f) {
                    Spacer(Modifier.height(5.dp))
                    Bar(fraction, Modifier.width(56.dp))
                }
            }
        }
        HorizontalDivider(color = Color(0xA3303832), modifier = Modifier.padding(horizontal = 12.dp))
    }
}

@Composable
fun UsageAccessPermissionCard(onGrant: () -> Unit) {
    PermissionCard(
        title = "Allow usage access",
        why = "Android only reveals how much space each app (and its data and cache) uses to apps with " +
            "\"Usage access\". Disk Scout uses it just for storage numbers; it doesn't read your usage history.",
        steps = listOf(
            "Tap the button below. Android opens the Usage access list.",
            "Find Disk Scout in the list and tap it (if Android didn't open it directly).",
            "Turn on \"Permit usage access\" (Samsung: \"Allow usage tracking\").",
            "Press back to return here.",
        ),
        button = "Open Usage access settings",
        note = "If the switch is greyed out with \"Restricted setting\": open Settings › Apps › Disk Scout, " +
            "tap ⋮ (top right) › \"Allow restricted settings\", then try again. Installing with adb avoids this.",
        onGrant = onGrant,
    )
}
