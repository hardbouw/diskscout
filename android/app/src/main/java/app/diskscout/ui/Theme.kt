package app.diskscout.ui

import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.darkColorScheme
import androidx.compose.runtime.Composable
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.unit.sp

/** Colours from the Mac app's style.css. */
object Palette {
    val background = Color(0xFF101311)
    val panel = Color(0xFF171B18)
    val panelBorder = Color(0xFF303832)
    val line = Color(0xFF2A312C)
    val control = Color(0xFF202621)
    val controlBorder = Color(0xFF353D37)
    val iconTile = Color(0xFF252C26)
    val text = Color(0xFFF1F3ED)
    val textSoft = Color(0xFFE0E5DE)
    val muted = Color(0xFF8D958D)
    val dim = Color(0xFF6F7A70)
    val green = Color(0xFFC5F36D)
    val greenSoft = Color(0xFF8FA86A)
    val barTrack = Color(0xFF2C352D)
    val error = Color(0xFFFF9A86)
    val stop = Color(0xFFFFB3A4)
}

val Mono = FontFamily.Monospace

fun mono(size: Int, color: Color = Palette.muted) = TextStyle(fontFamily = Mono, fontSize = size.sp, color = color)

@Composable
fun DiskScoutTheme(content: @Composable () -> Unit) {
    MaterialTheme(
        colorScheme = darkColorScheme(
            primary = Palette.green,
            onPrimary = Palette.background,
            secondary = Palette.greenSoft,
            background = Palette.background,
            onBackground = Palette.text,
            surface = Palette.panel,
            onSurface = Palette.text,
            surfaceVariant = Palette.control,
            onSurfaceVariant = Palette.muted,
            surfaceContainer = Palette.panel,
            surfaceContainerHigh = Palette.control,
            surfaceContainerHighest = Palette.control,
            outline = Palette.controlBorder,
            outlineVariant = Palette.line,
            secondaryContainer = Color(0x26C5F36D),
            onSecondaryContainer = Palette.green,
            error = Palette.error,
        ),
        content = content,
    )
}
