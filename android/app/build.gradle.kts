import java.util.Properties

plugins {
    id("com.android.application")
    id("org.jetbrains.kotlin.plugin.compose")
}

android {
    namespace = "app.diskscout"
    compileSdk = 37

    defaultConfig {
        applicationId = "app.diskscout"
        minSdk = 26
        targetSdk = 37
        versionCode = 4
        versionName = "1.2.1"
    }

    // The release key lives next to the project (android/release.jks + keystore.properties,
    // both gitignored). Back them up: updates must be signed with the same key.
    val keystoreFile = rootProject.file("keystore.properties")
    val releaseSigning = if (keystoreFile.exists()) {
        val props = Properties().apply { keystoreFile.inputStream().use { load(it) } }
        signingConfigs.create("release") {
            storeFile = rootProject.file(props.getProperty("storeFile"))
            storePassword = props.getProperty("storePassword")
            keyAlias = props.getProperty("keyAlias")
            keyPassword = props.getProperty("keyPassword")
        }
    } else null

    buildTypes {
        release {
            isMinifyEnabled = true
            isShrinkResources = true
            proguardFiles(getDefaultProguardFile("proguard-android-optimize.txt"))
            signingConfig = releaseSigning ?: signingConfigs.getByName("debug")
        }
    }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }

    buildFeatures {
        compose = true
    }
}

// After a build, copy the APK to a user-friendly name: "Disk Scout 1.2.apk" for release,
// "Disk Scout 1.2 debug.apk" for debug, next to Gradle's own app-<type>.apk (which the
// install tasks still use). Older friendly-named APKs in that folder are removed.
val friendlyApkName = "Disk Scout ${android.defaultConfig.versionName}"
listOf("debug", "release").forEach { type ->
    val folder = layout.buildDirectory.dir("outputs/apk/$type")
    val label = if (type == "release") friendlyApkName else "$friendlyApkName $type"
    tasks.matching { it.name == "assemble" + type.replaceFirstChar(Char::uppercase) }.configureEach {
        doLast {
            val dir = folder.get().asFile
            val built = File(dir, "app-$type.apk")
            if (built.exists()) {
                dir.listFiles { f -> f.name.startsWith("Disk Scout") && f.name.endsWith(".apk") }?.forEach { it.delete() }
                built.copyTo(File(dir, "$label.apk"), overwrite = true)
            }
        }
    }
}

dependencies {
    val composeBom = platform("androidx.compose:compose-bom:2026.09.00")
    implementation(composeBom)
    implementation(project(":about"))
    implementation("androidx.compose.ui:ui")
    implementation("androidx.compose.foundation:foundation")
    implementation("androidx.compose.material3:material3")
    implementation("androidx.core:core-ktx:1.19.1")
    implementation("androidx.activity:activity-compose:1.13.0")
    implementation("androidx.lifecycle:lifecycle-viewmodel-compose:2.11.0")
    implementation("androidx.lifecycle:lifecycle-runtime-compose:2.11.0")
}
