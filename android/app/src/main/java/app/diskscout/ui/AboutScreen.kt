package app.diskscout.ui

import android.content.ActivityNotFoundException
import android.content.Context
import android.content.Intent
import android.net.Uri
import androidx.annotation.DrawableRes
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import app.diskscout.R
import app.diskscout.diskScout

// ─── Edit these to fill in the About tab ─────────────────────────────────────────────
// Anything left empty falls back to WEBSITE. Links open in the phone's browser or
// messaging app: Disk Scout itself still has no internet permission.
object AboutConfig {
    const val WEBSITE = "https://hbit.co.za"
    /** e.g. "you@example.com". Empty hides the e-mail button. */
    const val EMAIL = ""
    /** International number, digits only, e.g. "27821234567". Empty hides the WhatsApp button. */
    const val WHATSAPP = ""
    /** One simple payment link (PayFast, SnapScan, Zapper, Patreon, Buy Me a Coffee…). Empty hides "Support". */
    const val DONATE_URL = ""
    const val DONATE_LABEL = "Give R100"
    const val SPONSOR_URL = ""   // where "Become a sponsor" goes
    const val CUSTOM_APP_URL = "" // where "Need a custom app?" goes

    val sponsors: List<Sponsor> = listOf(
        // Sponsor(Tier.GOLD, "Joe's Plumbing", "General plumbing", "https://example.com", R.drawable.sponsor_joe),
    )

    /** Small icons, four to a row. Apps without an icon file show [OtherApp.glyph] on a coloured tile. */
    val apps: List<OtherApp> = listOf(
        OtherApp("Disk Scout", "This app", R.drawable.app_diskscout),
        OtherApp("DroidDeck", "Phone ↔ computer link", R.drawable.app_droiddeck),
        OtherApp("Measurements", "Name to come", glyph = "📏", color = Color(0xFF6FA8FF)),
        OtherApp("PhotoMark", "Edit and annotate photos", R.drawable.app_photomark),
        OtherApp("ReaderDeck", "Reader", R.drawable.app_readerdeck),
        OtherApp("Sonoff Dashboard", "Smart switch control", glyph = "⚡", color = Color(0xFFFFA94D)),
        OtherApp("Image Preparer", "Product photo cut-outs", R.drawable.app_imagepreparer),
    )

    /** Paid apps for businesses, shown in their own section under the free ones. */
    val paidApps: List<OtherApp> = listOf(
        OtherApp("ServiceDeck", "Field service and billing", R.drawable.app_servicedeck),
        OtherApp("Toolify", "Construction tool management", R.drawable.app_toolify),
        OtherApp("MailDeck", "Mail server and apps", R.drawable.app_maildeck),
    )
}

enum class Tier(val label: String, val color: Color) {
    DIAMOND("Diamond", Color(0xFFB9F2FF)),
    PLATINUM("Platinum", Color(0xFFE5E4E2)),
    GOLD("Gold", Color(0xFFFFD36B)),
    SILVER("Silver", Color(0xFFC9CED6)),
    BRONZE("Bronze", Color(0xFFD9A066)),
}

data class Sponsor(val tier: Tier, val name: String, val line: String, val url: String, @DrawableRes val icon: Int)
data class OtherApp(
    val name: String,
    val line: String,
    @DrawableRes val icon: Int? = null,
    val glyph: String = "",
    val color: Color = Palette.green,
    val url: String = "",
)
// ──────────────────────────────────────────────────────────────────────────────────────

private fun openLink(context: Context, url: String, onMessage: (String) -> Unit) {
    val target = url.ifEmpty { AboutConfig.WEBSITE }
    try {
        context.startActivity(Intent(Intent.ACTION_VIEW, Uri.parse(target)).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK))
    } catch (_: ActivityNotFoundException) {
        onMessage("No app on this phone can open $target")
    }
}

private fun contactUri(subject: String): String = when {
    AboutConfig.WHATSAPP.isNotEmpty() -> "https://wa.me/${AboutConfig.WHATSAPP}?text=" + Uri.encode(subject)
    AboutConfig.EMAIL.isNotEmpty() -> "mailto:${AboutConfig.EMAIL}?subject=" + Uri.encode(subject)
    else -> AboutConfig.WEBSITE
}

private fun appVersion(context: Context): String =
    runCatching { context.packageManager.getPackageInfo(context.packageName, 0).versionName }.getOrNull() ?: ""

/**
 * About / support / contact. Top: the message and "Love this app". Middle: support,
 * sponsors, other apps, contact. Bottom, always visible: "Need a custom app?".
 */
@Composable
fun AboutScreen(onMessage: (String) -> Unit) {
    val context = LocalContext.current
    val link: (String) -> Unit = { openLink(context, it, onMessage) }
    Column(Modifier.fillMaxSize()) {
        LazyColumn(
            Modifier.weight(1f).fillMaxWidth(),
            contentPadding = PaddingValues(start = 12.dp, end = 12.dp, top = 4.dp, bottom = 20.dp),
            verticalArrangement = Arrangement.spacedBy(12.dp),
        ) {
            item { Welcome(context, onMessage) }
            if (AboutConfig.DONATE_URL.isNotEmpty()) item { Support(link) }
            item { Sponsors(link) }
            item { OtherApps(link) }
            item { PaidApps(link) }
            item { Contact(link) }
        }
        CustomAppBar { link(AboutConfig.CUSTOM_APP_URL.ifEmpty { contactUri("I need a custom app") }) }
    }
}

@Composable
private fun Welcome(context: Context, onMessage: (String) -> Unit) {
    val settings = context.diskScout.settings
    var loved by remember { mutableStateOf(settings.loved) }
    Card {
        Column(Modifier.padding(18.dp)) {
            Row(verticalAlignment = Alignment.CenterVertically) {
                Text("◒", color = Palette.green, fontSize = 28.sp)
                Spacer(Modifier.width(10.dp))
                Column {
                    Text("Disk Scout", color = Palette.text, fontSize = 18.sp, fontWeight = FontWeight.SemiBold)
                    Text("Version ${appVersion(context)} · free", style = mono(10, Palette.muted))
                }
            }
            Spacer(Modifier.height(12.dp))
            Text(
                "I make these useful apps for free and hope they help you. I'd love to hear your thoughts, " +
                    "and where else I can help.",
                color = Palette.textSoft, fontSize = 14.sp, lineHeight = 20.sp,
            )
            Spacer(Modifier.height(14.dp))
            val shape = RoundedCornerShape(10.dp)
            Row(
                Modifier
                    .fillMaxWidth()
                    .clip(shape)
                    .background(Color(0xFFFF6B81).copy(alpha = if (loved) 0.18f else 0.08f))
                    .border(1.dp, Color(0xFFFF6B81).copy(alpha = 0.45f), shape)
                    .clickable {
                        loved = true
                        settings.loved = true
                        onMessage("Thanks, good to know! ❤️")
                    }
                    .padding(vertical = 12.dp),
                horizontalArrangement = Arrangement.Center,
                verticalAlignment = Alignment.CenterVertically,
            ) {
                Text(if (loved) "❤️" else "🤍", fontSize = 18.sp)
                Spacer(Modifier.width(8.dp))
                Text(
                    if (loved) "Thanks, good to know!" else "I love this app",
                    color = Color(0xFFFFB3C0), fontSize = 14.sp, fontWeight = FontWeight.SemiBold,
                )
            }
        }
    }
}

@Composable
private fun Support(link: (String) -> Unit) {
    Card {
        Column(Modifier.padding(18.dp)) {
            Eyebrow("Support my work")
            Spacer(Modifier.height(8.dp))
            Text(
                "If Disk Scout saved you some space, a small gift keeps these apps free. No account needed.",
                color = Palette.muted, fontSize = 13.sp, lineHeight = 19.sp,
            )
            Spacer(Modifier.height(12.dp))
            ActionButton(AboutConfig.DONATE_LABEL, Modifier.fillMaxWidth(), glyph = "♥") { link(AboutConfig.DONATE_URL) }
        }
    }
}

@Composable
private fun Sponsors(link: (String) -> Unit) {
    Card {
        Column(Modifier.padding(18.dp)) {
            Eyebrow("Sponsors")
            Spacer(Modifier.height(10.dp))
            val sponsors = AboutConfig.sponsors.sortedBy { it.tier.ordinal }
            if (sponsors.isEmpty()) {
                Text(
                    "Your business could be here: your logo and one line, seen by everyone who uses these apps.",
                    color = Palette.muted, fontSize = 13.sp, lineHeight = 19.sp,
                )
            }
            for (sponsor in sponsors) {
                Row(
                    Modifier
                        .fillMaxWidth()
                        .clip(RoundedCornerShape(8.dp))
                        .clickable { link(sponsor.url) }
                        .padding(vertical = 6.dp),
                    verticalAlignment = Alignment.CenterVertically,
                ) {
                    Image(
                        painterResource(sponsor.icon), contentDescription = sponsor.name,
                        Modifier.size(36.dp).clip(RoundedCornerShape(8.dp)).border(2.dp, sponsor.tier.color, RoundedCornerShape(8.dp)),
                    )
                    Spacer(Modifier.width(10.dp))
                    Column(Modifier.weight(1f)) {
                        Text(sponsor.name, color = Palette.text, fontSize = 14.sp, maxLines = 1, overflow = TextOverflow.Ellipsis)
                        Text(sponsor.line, color = Palette.muted, fontSize = 12.sp, maxLines = 1, overflow = TextOverflow.Ellipsis)
                    }
                    Text(sponsor.tier.label, style = mono(10, sponsor.tier.color))
                }
            }
            Spacer(Modifier.height(10.dp))
            Chip("Become a sponsor →") { link(AboutConfig.SPONSOR_URL.ifEmpty { contactUri("I'd like to sponsor your apps") }) }
        }
    }
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
private fun OtherApps(link: (String) -> Unit) {
    Card {
        Column(Modifier.padding(18.dp)) {
            Eyebrow("My free apps")
            Spacer(Modifier.height(12.dp))
            AppGrid(AboutConfig.apps, link, askTile = true)
        }
    }
}

@Composable
private fun PaidApps(link: (String) -> Unit) {
    if (AboutConfig.paidApps.isEmpty()) return
    Card {
        Column(Modifier.padding(18.dp)) {
            Eyebrow("Apps for your business")
            Spacer(Modifier.height(6.dp))
            Text(
                "Paid apps, set up and supported for your company. Tap one to ask about it.",
                color = Palette.muted, fontSize = 12.sp, lineHeight = 17.sp,
            )
            Spacer(Modifier.height(12.dp))
            AppGrid(AboutConfig.paidApps, link, askTile = false)
        }
    }
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
private fun AppGrid(apps: List<OtherApp>, link: (String) -> Unit, askTile: Boolean) {
    FlowRow(
        Modifier.fillMaxWidth(),
        horizontalArrangement = Arrangement.spacedBy(6.dp),
        verticalArrangement = Arrangement.spacedBy(12.dp),
        maxItemsInEachRow = 4,
    ) {
        for (app in apps) {
            AppTile(app.name, Modifier.weight(1f), { link(app.url.ifEmpty { if (askTile) AboutConfig.WEBSITE else contactUri("I'd like to know more about ${app.name}") }) }) {
                if (app.icon != null) {
                    Image(painterResource(app.icon), contentDescription = null, Modifier.size(40.dp).clip(RoundedCornerShape(10.dp)))
                } else {
                    Box(
                        Modifier.size(40.dp).clip(RoundedCornerShape(10.dp)).background(app.color.copy(alpha = 0.18f))
                            .border(1.dp, app.color.copy(alpha = 0.5f), RoundedCornerShape(10.dp)),
                        contentAlignment = Alignment.Center,
                    ) { Text(app.glyph, color = app.color, fontSize = if (app.glyph.length == 1) 22.sp else 16.sp, fontWeight = FontWeight.Bold) }
                }
            }
        }
        if (askTile) AppTile("I need an app for…", Modifier.weight(1f), { link(contactUri("I need an app for…")) }) {
            Box(
                Modifier
                    .size(40.dp)
                    .clip(RoundedCornerShape(10.dp))
                    .border(1.dp, Palette.green.copy(alpha = 0.5f), RoundedCornerShape(10.dp))
                    .background(Palette.green.copy(alpha = 0.08f)),
                contentAlignment = Alignment.Center,
            ) { Text("+", color = Palette.green, fontSize = 22.sp) }
        }
        // Keep the last row's tiles the same width as the others.
        val tiles = apps.size + if (askTile) 1 else 0
        repeat((4 - tiles % 4) % 4) { Spacer(Modifier.weight(1f)) }
    }
}

@Composable
private fun AppTile(name: String, modifier: Modifier, onClick: () -> Unit, icon: @Composable () -> Unit) {
    Column(
        modifier.clip(RoundedCornerShape(8.dp)).clickable(onClick = onClick).padding(vertical = 4.dp),
        horizontalAlignment = Alignment.CenterHorizontally,
    ) {
        icon()
        Spacer(Modifier.height(5.dp))
        Text(name, color = Palette.textSoft, fontSize = 10.sp, lineHeight = 12.sp, textAlign = TextAlign.Center, maxLines = 2, overflow = TextOverflow.Ellipsis)
    }
}

@Composable
private fun Contact(link: (String) -> Unit) {
    Card {
        Column(Modifier.padding(18.dp)) {
            Eyebrow("Get in touch")
            Spacer(Modifier.height(8.dp))
            Text(
                "Questions, ideas or a bug? Send a message: no sign-up, it goes straight to me.",
                color = Palette.muted, fontSize = 13.sp, lineHeight = 19.sp,
            )
            Spacer(Modifier.height(12.dp))
            Row(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                if (AboutConfig.WHATSAPP.isNotEmpty()) {
                    Chip("WhatsApp") { link("https://wa.me/${AboutConfig.WHATSAPP}?text=" + Uri.encode("Hi! About Disk Scout: ")) }
                }
                if (AboutConfig.EMAIL.isNotEmpty()) {
                    Chip("E-mail") { link("mailto:${AboutConfig.EMAIL}?subject=" + Uri.encode("Disk Scout")) }
                }
                Chip("Website") { link(AboutConfig.WEBSITE) }
            }
        }
    }
}

/** The last line of the page, pinned to the bottom so it's always in view. */
@Composable
private fun CustomAppBar(onClick: () -> Unit) {
    Row(
        Modifier
            .fillMaxWidth()
            .background(Palette.panel)
            .border(1.dp, Palette.panelBorder)
            .clickable(onClick = onClick)
            .padding(horizontal = 16.dp, vertical = 12.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Text("Need help with a custom app?", Modifier.weight(1f), color = Palette.textSoft, fontSize = 13.sp)
        Text("Tap here →", color = Palette.green, fontSize = 13.sp, fontWeight = FontWeight.SemiBold)
    }
}
