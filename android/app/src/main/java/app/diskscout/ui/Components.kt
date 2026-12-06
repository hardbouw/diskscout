package app.diskscout.ui

import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp

@Composable
fun Card(modifier: Modifier = Modifier, content: @Composable () -> Unit) {
    Box(
        modifier
            .fillMaxWidth()
            .clip(RoundedCornerShape(13.dp))
            .background(Palette.panel)
            .border(1.dp, Palette.panelBorder, RoundedCornerShape(13.dp)),
    ) { content() }
}

@Composable
fun Eyebrow(text: String, modifier: Modifier = Modifier) {
    Text(text.uppercase(), modifier, style = mono(10, Palette.green), letterSpacing = 1.4.sp)
}

/** Thin progress bar like the Mac app's size and volume bars. */
@Composable
fun Bar(fraction: Float, modifier: Modifier = Modifier, height: Dp = 3.dp, color: Color = Palette.green) {
    Box(
        modifier
            .height(height)
            .clip(RoundedCornerShape(2.dp))
            .background(Palette.barTrack),
    ) {
        if (fraction > 0f) {
            Box(
                Modifier
                    .fillMaxHeight()
                    .fillMaxWidth(fraction.coerceIn(0.01f, 1f))
                    .background(color),
            )
        }
    }
}

/** Outlined control button, green (primary) or salmon (stop), as in the Mac toolbar. */
@Composable
fun ActionButton(
    text: String,
    modifier: Modifier = Modifier,
    enabled: Boolean = true,
    stop: Boolean = false,
    glyph: String = "◉",
    onClick: () -> Unit,
) {
    val color = if (stop) Palette.stop else Palette.green
    val shape = RoundedCornerShape(8.dp)
    Row(
        modifier
            .height(40.dp)
            .clip(shape)
            .background(color.copy(alpha = if (stop) 0.08f else 0.1f))
            .border(1.dp, color.copy(alpha = 0.38f), shape)
            .clickable(enabled = enabled, onClick = onClick)
            .padding(horizontal = 14.dp),
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.Center,
    ) {
        val alpha = if (enabled) 1f else 0.45f
        Text(glyph, color = color.copy(alpha = alpha), fontSize = 12.sp)
        Spacer(Modifier.width(8.dp))
        Text(text, color = color.copy(alpha = alpha), fontSize = 13.sp, fontWeight = FontWeight.SemiBold)
    }
}

@Composable
fun IconTileButton(glyph: String, enabled: Boolean = true, onClick: () -> Unit) {
    val shape = RoundedCornerShape(8.dp)
    Box(
        Modifier
            .size(38.dp)
            .clip(shape)
            .background(Palette.control)
            .border(1.dp, Palette.controlBorder, shape)
            .clickable(enabled = enabled, onClick = onClick),
        contentAlignment = Alignment.Center,
    ) {
        Text(glyph, color = Palette.textSoft.copy(alpha = if (enabled) 1f else 0.35f), fontSize = 19.sp)
    }
}

@Composable
fun BrandBar(modifier: Modifier = Modifier) {
    Row(
        modifier
            .fillMaxWidth()
            .padding(horizontal = 16.dp, vertical = 12.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Text("◒", color = Palette.green, fontSize = 23.sp)
        Spacer(Modifier.width(10.dp))
        Text("disk", color = Palette.text, fontSize = 17.sp, fontWeight = FontWeight.Bold)
        Text("scout", color = Color(0xFFA4ACA5), fontSize = 17.sp)
        Spacer(Modifier.weight(1f))
        Box(
            Modifier
                .size(7.dp)
                .clip(CircleShape)
                .background(Palette.green),
        )
        Spacer(Modifier.width(8.dp))
        Text("LOCAL · NO INTERNET", style = mono(10, Color(0xFFB7C0B7)), letterSpacing = 0.8.sp)
    }
}

/** A step-by-step card asking for a special-access permission. */
@Composable
fun PermissionCard(
    title: String,
    why: String,
    steps: List<String>,
    button: String,
    note: String? = null,
    onGrant: () -> Unit,
) {
    Card {
        Column(Modifier.padding(18.dp)) {
            Eyebrow("Permission needed")
            Spacer(Modifier.height(10.dp))
            Text(title, color = Palette.text, fontSize = 18.sp, fontWeight = FontWeight.SemiBold)
            Spacer(Modifier.height(8.dp))
            Text(why, color = Color(0xFF9DA69F), fontSize = 13.sp, lineHeight = 19.sp)
            Spacer(Modifier.height(14.dp))
            steps.forEachIndexed { index, step ->
                Row(Modifier.padding(vertical = 4.dp)) {
                    Box(
                        Modifier
                            .size(20.dp)
                            .clip(CircleShape)
                            .background(Palette.green.copy(alpha = 0.12f)),
                        contentAlignment = Alignment.Center,
                    ) {
                        Text("${index + 1}", style = mono(10, Palette.green), textAlign = TextAlign.Center)
                    }
                    Spacer(Modifier.width(10.dp))
                    Text(step, color = Palette.textSoft, fontSize = 13.sp, lineHeight = 19.sp)
                }
            }
            if (note != null) {
                Spacer(Modifier.height(8.dp))
                Text(note, color = Palette.dim, fontSize = 11.sp, lineHeight = 16.sp)
            }
            Spacer(Modifier.height(16.dp))
            ActionButton(button, Modifier.fillMaxWidth(), glyph = "→", onClick = onGrant)
        }
    }
}

@Composable
fun StatusLine(text: String, error: Boolean = false, modifier: Modifier = Modifier) {
    if (text.isEmpty()) return
    Text(
        text,
        modifier,
        color = if (error) Palette.error else Color(0xFF919B91),
        fontSize = 11.sp,
        lineHeight = 15.sp,
    )
}
