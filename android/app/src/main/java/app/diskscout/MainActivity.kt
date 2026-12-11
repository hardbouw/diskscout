package app.diskscout

import android.Manifest
import android.graphics.Color as AndroidColor
import android.os.Build
import android.os.Bundle
import androidx.annotation.DrawableRes
import androidx.activity.ComponentActivity
import androidx.activity.SystemBarStyle
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.compose.setContent
import androidx.activity.enableEdgeToEdge
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.statusBarsPadding
import androidx.compose.material3.Icon
import androidx.compose.material3.NavigationBar
import androidx.compose.material3.NavigationBarItem
import androidx.compose.material3.NavigationBarItemDefaults
import androidx.compose.material3.Scaffold
import androidx.compose.material3.SnackbarHost
import androidx.compose.material3.SnackbarHostState
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.painterResource
import androidx.lifecycle.compose.LifecycleResumeEffect
import androidx.lifecycle.viewmodel.compose.viewModel
import app.diskscout.data.Access
import app.diskscout.ui.AppsScreen
import app.diskscout.ui.CleanScreen
import app.diskscout.ui.CleanViewModel
import app.diskscout.ui.AppsViewModel
import app.diskscout.ui.BrandBar
import app.diskscout.ui.DualPaneScreen
import app.diskscout.ui.DiskScoutTheme
import app.diskscout.ui.FilesScreen
import app.diskscout.ui.FilesViewModel
import app.diskscout.ui.OverviewScreen
import app.diskscout.ui.OverviewViewModel
import app.diskscout.ui.Palette
import kotlinx.coroutines.launch
import za.co.hbit.about.AboutScreen
import za.co.hbit.about.AppPage

class MainActivity : ComponentActivity() {
    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        enableEdgeToEdge(
            statusBarStyle = SystemBarStyle.dark(AndroidColor.TRANSPARENT),
            navigationBarStyle = SystemBarStyle.dark(AndroidColor.TRANSPARENT),
        )
        setContent { DiskScoutTheme { DiskScoutRoot() } }
    }
}

private enum class Tab(val label: String, @DrawableRes val icon: Int) {
    OVERVIEW("Overview", R.drawable.ic_tab_overview),
    FILES("Files", R.drawable.ic_tab_files),
    CLEAN("Clean up", R.drawable.ic_tab_clean),
    APPS("Apps", R.drawable.ic_tab_apps),
    ABOUT("About", R.drawable.ic_tab_about),
}

@Composable
private fun DiskScoutRoot() {
    val context = LocalContext.current
    val app = context.diskScout
    val filesVm: FilesViewModel = viewModel(key = "left")
    val rightVm: FilesViewModel = viewModel(key = "right")
    remember { filesVm.attach("left"); rightVm.attach("right"); true }
    var dualPane by remember { mutableStateOf(app.settings.dualPane) }
    val setDualPane: (Boolean) -> Unit = { on -> dualPane = on; app.settings.dualPane = on }
    val appsVm: AppsViewModel = viewModel()
    val overviewVm: OverviewViewModel = viewModel()
    val cleanVm: CleanViewModel = viewModel()
    val snackbar = remember { SnackbarHostState() }
    val scope = rememberCoroutineScope()

    var hasAllFiles by remember { mutableStateOf(Access.hasAllFiles(context)) }
    var hasUsage by remember { mutableStateOf(Access.hasUsageAccess(context)) }
    // Re-check whenever the user comes back from a Settings page.
    LifecycleResumeEffect(Unit) {
        hasAllFiles = Access.hasAllFiles(context)
        hasUsage = Access.hasUsageAccess(context)
        onPauseOrDispose { }
    }

    var tab by rememberSaveable {
        mutableIntStateOf(if (hasAllFiles) Tab.FILES.ordinal else Tab.OVERVIEW.ordinal)
    }

    val legacyStoragePermission = rememberLauncherForActivityResult(ActivityResultContracts.RequestMultiplePermissions()) {
        hasAllFiles = Access.hasAllFiles(context)
    }
    val notificationPermission = rememberLauncherForActivityResult(ActivityResultContracts.RequestPermission()) { }
    // The first time something is queued, ask to show copy progress as a notification.
    val onQueued: () -> Unit = {
        if (Build.VERSION.SDK_INT >= 33 && !app.settings.askedNotifications) {
            app.settings.askedNotifications = true
            notificationPermission.launch(Manifest.permission.POST_NOTIFICATIONS)
        }
    }
    val message: (String) -> Unit = { text -> scope.launch { snackbar.showSnackbar(text) } }
    val grantAllFiles: () -> Unit = {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            if (!Access.openAllFilesSettings(context)) message("Couldn't open the All files access settings.")
        } else {
            // Android 8-10: reading and (for copies, moves and new folders) writing.
            legacyStoragePermission.launch(
                arrayOf(Manifest.permission.READ_EXTERNAL_STORAGE, Manifest.permission.WRITE_EXTERNAL_STORAGE),
            )
        }
    }
    val grantUsage: () -> Unit = {
        if (!Access.openUsageAccessSettings(context)) message("Couldn't open the Usage access settings.")
    }

    Scaffold(
        containerColor = Palette.background,
        topBar = { BrandBar(Modifier.statusBarsPadding()) },
        snackbarHost = { SnackbarHost(snackbar) },
        bottomBar = {
            NavigationBar(containerColor = Palette.panel) {
                for (item in Tab.entries) {
                    NavigationBarItem(
                        selected = tab == item.ordinal,
                        onClick = { tab = item.ordinal },
                        icon = { Icon(painterResource(item.icon), contentDescription = null) },
                        label = { Text(item.label, maxLines = 1, softWrap = false) },
                        colors = NavigationBarItemDefaults.colors(
                            selectedIconColor = Palette.green,
                            selectedTextColor = Palette.green,
                            indicatorColor = Palette.green.copy(alpha = 0.12f),
                            unselectedIconColor = Palette.muted,
                            unselectedTextColor = Palette.muted,
                        ),
                    )
                }
            }
        },
    ) { padding ->
        Box(Modifier.padding(padding)) {
            when (Tab.entries[tab]) {
                Tab.OVERVIEW -> OverviewScreen(
                    vm = overviewVm,
                    hasAllFiles = hasAllFiles,
                    hasUsageAccess = hasUsage,
                    onGrantAllFiles = grantAllFiles,
                    onGrantUsage = grantUsage,
                    onOpenFiles = { tab = Tab.FILES.ordinal },
                    onOpenApps = { tab = Tab.APPS.ordinal },
                )
                Tab.FILES -> if (dualPane && hasAllFiles) {
                    DualPaneScreen(filesVm, rightVm, onSinglePane = { setDualPane(false) }, onMessage = message, onQueued = onQueued)
                } else {
                    FilesScreen(filesVm, hasAllFiles, grantAllFiles, message, onDualPane = { setDualPane(true) })
                }
                Tab.CLEAN -> CleanScreen(cleanVm, filesVm.path, hasAllFiles, grantAllFiles, message)
                Tab.APPS -> AppsScreen(appsVm, hasUsage, grantUsage)
                // The shared About page (../AboutKit), filled from ../about-page.json at build time.
                Tab.ABOUT -> AboutScreen(AppPage.about, onMessage = message)
            }
        }
    }
}
