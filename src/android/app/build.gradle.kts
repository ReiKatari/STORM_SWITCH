import java.util.Properties
// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright yuzu/Citra Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

// import android.annotation.SuppressLint
import com.android.build.gradle.api.ApplicationVariant
import kotlin.collections.setOf
import org.jlleitschuh.gradle.ktlint.reporter.ReporterType
import com.github.triplet.gradle.androidpublisher.ReleaseStatus
import org.gradle.api.tasks.Copy
import javax.xml.parsers.DocumentBuilderFactory
import org.w3c.dom.Element

plugins {
    id("com.android.application")
    id("org.jetbrains.kotlin.android")
    id("kotlin-parcelize")
    kotlin("plugin.serialization") version "1.9.20"
    id("androidx.navigation.safeargs.kotlin")
    id("org.jlleitschuh.gradle.ktlint") version "11.4.0"
    id("com.github.triplet.play") version "3.8.6"
    id("idea")
}

/**
 * B-01 / K-06: Deterministic semantic versionCode derived from versionName so rebuilding the same
 * version never drifts versionCode or invalidates caches. Base 35_000_000 stays strictly above
 * prior timestamp-based builds (> 34_800_100) for in-place APK upgrades while encoding MM_mm_pp
 * monotonically (e.g. 19.0.1 -> 35190001, 20.0.0 -> 35200000); supports optional -PversionCode=...
 * override for CI/nightly builds.
 */
fun readCanonicalGitTag(repoRoot: File): String {
    val gitTagFile = File(repoRoot, "GIT-TAG")
    if (!gitTagFile.isFile) {
        throw GradleException("K-07: Single version source '${gitTagFile.absolutePath}' is missing.")
    }
    val ver = gitTagFile.readText(Charsets.UTF_8).removePrefix("\uFEFF").trim()
    if (!Regex("^\\d+\\.\\d+\\.\\d+$").matches(ver)) {
        throw GradleException("K-07: Invalid version '$ver' in GIT-TAG (expected MAJOR.MINOR.PATCH without 'v').")
    }
    return ver
}

fun computeSemanticVersionCode(version: String): Int {
    val match = Regex("^(\\d+)\\.(\\d+)\\.(\\d+)(?:[-+].*)?$").matchEntire(version.trim())
        ?: throw GradleException("K-06: Invalid semantic versionName '$version' (expected MAJOR.MINOR.PATCH)")
    val major = match.groupValues[1].toInt()
    val minor = match.groupValues[2].toInt()
    val patch = match.groupValues[3].toInt()
    if (minor !in 0..99 || patch !in 0..99) {
        throw GradleException("K-06: Semantic versionName '$version' has minor/patch outside 0..99")
    }
    return 35_000_000 + major * 10_000 + minor * 100 + patch
}

val edenDir = project(":Eden").projectDir
val appVersionName = readCanonicalGitTag(edenDir)
val semanticVersionCode = computeSemanticVersionCode(appVersionName)
val autoVersion = providers.gradleProperty("versionCode").orNull?.toIntOrNull() ?: semanticVersionCode

@Suppress("UnstableApiUsage")
android {
    namespace = "org.yuzu.yuzu_emu"

    compileSdkVersion = "android-36"
    ndkVersion = "28.0.13004108"

    val isNightly =
        providers.gradleProperty("nightly").orNull?.toBooleanStrictOrNull() ?: false

    buildFeatures {
        viewBinding = true
    }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }

    kotlinOptions {
        jvmTarget = "17"
    }

    packaging {
        // This is necessary for libadrenotools custom driver loading
        jniLibs.useLegacyPackaging = true
    }

    androidResources {
        generateLocaleConfig = true
        // J-05: Ship and expose only locales >= 95% (currently 100%) translated;
        // secondary half-translated locales remain in res/ for future translation work
        // but are excluded from APK resources and Android's per-app language picker.
        localeFilters.addAll(
            listOf(
                "en",
                "ru",
                "de",
                "fr",
                "es",
                "it",
                "pt",
                "pt-rBR",
                "ja",
                "ko",
                "zh",
                "zh-rCN",
                "zh-rTW",
                "hi",
                "ar",
                "uk",
                "vi",
                "be",
                "ur",
                "bn"
            )
        )
    }

    lint {
        abortOnError = true
        checkReleaseBuilds = false
        error.add("NewApi")
        error.add("ExtraTranslation")
        error.add("StringFormatMatches")
        error.add("StringFormatCount")
        error.add("StringFormatInvalid")
        error.add("HardcodedText")
        error.add("SetTextI18n")
    }

    defaultConfig {
        applicationId = "dev.storm_switch"
        minSdk = 24
        targetSdk = 35
        versionName = appVersionName
        versionCode = autoVersion

        externalNativeBuild {
            cmake {
                val extraCMakeArgs =
                    (project.findProperty("YUZU_ANDROID_ARGS") as String?)?.split("\\s+".toRegex())
                        ?: emptyList()

                arguments.addAll(
                    listOf(
                        "-DENABLE_QT=0", // Don't use QT
                        "-DENABLE_WEB_SERVICE=1", // Enable web service
                        "-DANDROID_ARM_NEON=true", // cryptopp requires Neon to work
                        "-DCMAKE_SHARED_LINKER_FLAGS=-Wl,-z,max-page-size=16384",
                        "-DYUZU_USE_CPM=ON",
                        "-DCPMUTIL_FORCE_BUNDLED=ON",
                        "-DYUZU_USE_BUNDLED_FFMPEG=ON",
                        "-DCMAKE_EXPORT_COMPILE_COMMANDS=ON",
                        "-DENABLE_UPDATE_CHECKER=ON",
                        "-DBUILD_TESTING=OFF",
                        "-DYUZU_TESTS=OFF",
                        "-DDYNARMIC_TESTS=OFF",
                        "-DYUZU_DOWNLOAD_ANDROID_VVL=OFF",
                        "-DUSE_CCACHE=ON",
                        *extraCMakeArgs.toTypedArray()
                    )
                )

                val pgoMode = (project.findProperty("YUZU_PGO") as String?)?.lowercase()
                val explicitPgoPath = project.findProperty("YUZU_PGO_PATH") as String?
                if (pgoMode == "generate") {
                    arguments.add("-DYUZU_ENABLE_PGO_GENERATE=ON")
                } else if (pgoMode == "use") {
                    arguments.add("-DYUZU_ENABLE_PGO_USE=ON")
                    val resolvedPgo = if (!explicitPgoPath.isNullOrEmpty()) {
                        explicitPgoPath
                    } else {
                        "${edenDir}/pgo/android/storm_switch.profdata"
                    }
                    arguments.add("-DYUZU_PGO_PROFILE_PATH=$resolvedPgo")
                }

                if (isNightly) {
                    arguments.addAll(listOf(
                        "-DNIGHTLY_BUILD=ON",
                    ))
                }

                abiFilters("arm64-v8a")
            }
        }
    }

    val stormSecretsDir = System.getenv("STORM_SECRETS_DIR")?.takeIf { it.isNotBlank() }
        ?: "${rootDir.parentFile.parentFile.parentFile.parentFile}/STORM ALL PROJECTS/.storm-secrets"
    val signingPropertiesFile = file("$stormSecretsDir/storm_signing.properties")
    val stormProps = Properties()
    if (signingPropertiesFile.exists()) {
        signingPropertiesFile.inputStream().use { stormProps.load(it) }
    }

    val keystorePath = System.getenv("ANDROID_KEYSTORE_FILE")
        ?: stormProps.getProperty("STORM_CERT_FILE")
        ?: stormProps.getProperty("storeFile")
    val keystorePass = System.getenv("ANDROID_KEYSTORE_PASS")
        ?: stormProps.getProperty("STORM_CERT_PASSWORD")
        ?: stormProps.getProperty("storePassword")
    val keyAliasName = System.getenv("ANDROID_KEY_ALIAS")
        ?: stormProps.getProperty("STORM_KEY_ALIAS")
        ?: stormProps.getProperty("keyAlias")
    val keyPass = System.getenv("ANDROID_KEY_PASSWORD")
        ?: System.getenv("ANDROID_KEYSTORE_PASS")
        ?: stormProps.getProperty("STORM_KEY_PASSWORD")
        ?: stormProps.getProperty("keyPassword")
        ?: keystorePass

    val resolvedKeystoreFile = if (keystorePath != null) {
        val f = file(keystorePath)
        if (f.isAbsolute && f.exists()) f else file("$stormSecretsDir/$keystorePath")
    } else null

    signingConfigs {
        if (resolvedKeystoreFile != null && resolvedKeystoreFile.exists()) {
            create("release") {
                storeFile = resolvedKeystoreFile
                storePassword = keystorePass
                keyAlias = keyAliasName
                keyPassword = keyPass
            }
            create("default") {
                storeFile = resolvedKeystoreFile
                storePassword = keystorePass
                keyAlias = keyAliasName
                keyPassword = keyPass
            }
        } else {
            create("default") {
                val debugKeystore = file("${System.getProperty("user.home")}/.android/debug.keystore")
                if (debugKeystore.exists()) {
                    storeFile = debugKeystore
                    storePassword = "android"
                    keyAlias = "androiddebugkey"
                    keyPassword = "android"
                }
            }
        }
    }

    // The app name is constructed with the appNameSuffix and appNameBase manifest placeholders
    // suffix is used for build type--remember to include a space beforehand

    // Define build types, which are orthogonal to product flavors.
    buildTypes {
        // Signed by release key, allowing for upload to Play Store.
        release {
            signingConfig = signingConfigs.findByName("release") ?: signingConfigs.findByName("default")

            if (isNightly) {
                applicationIdSuffix = ".nightly"
                manifestPlaceholders += mapOf("appNameSuffix" to " Nightly")
            } else {
                manifestPlaceholders += mapOf("appNameSuffix" to "")
            }

            isMinifyEnabled = true
            isDebuggable = false
            proguardFiles(
                getDefaultProguardFile("proguard-android-optimize.txt"),
                "proguard-rules.pro"
            )

            // K-01: Enable Clang ThinLTO (-flto=thin) for Android Release builds (5-15% CPU gain in core/video_core/dynarmic)
            val releaseLtoProp = (project.findProperty("YUZU_LTO") as String?)?.lowercase()
            if (releaseLtoProp != "off" && releaseLtoProp != "false") {
                externalNativeBuild {
                    cmake {
                        arguments.addAll(
                            listOf(
                                "-DENABLE_LTO=ON",
                                "-DYUZU_USE_THIN_LTO=ON"
                            )
                        )
                    }
                }
            }

            // K-02: Auto-consume merged Android PGO profile in Release builds when present (unless YUZU_PGO=off/generate)
            val releasePgoMode = (project.findProperty("YUZU_PGO") as String?)?.lowercase()
            val defaultAndroidProfdata = file("${edenDir}/pgo/android/storm_switch.profdata")
            if (releasePgoMode.isNullOrEmpty() && defaultAndroidProfdata.isFile) {
                externalNativeBuild {
                    cmake {
                        arguments.addAll(
                            listOf(
                                "-DYUZU_ENABLE_PGO_USE=ON",
                                "-DYUZU_PGO_PROFILE_PATH=${defaultAndroidProfdata.absolutePath.replace('\\', '/')}"
                            )
                        )
                    }
                }
            }
        }

        // builds a release build that doesn't need signing
        // Attaches 'debug' suffix to version and package name, allowing installation alongside the release build.
        register("relWithDebInfo") {
            isDefault = true
            signingConfig = signingConfigs.getByName("default")
            isDebuggable = true
            proguardFiles(
                getDefaultProguardFile("proguard-android-optimize.txt"),
                "proguard-rules.pro"
            )

            manifestPlaceholders += mapOf("appNameSuffix" to " Debug Release")

            versionNameSuffix = "-relWithDebInfo"
            applicationIdSuffix = ".relWithDebInfo"
            isJniDebuggable = true
        }

        // Retail-speed ARM64 build for Simpleperf/Perfetto profiling without disabling ART/R8.
        register("profile") {
            initWith(getByName("release"))
            isDebuggable = false
            isProfileable = true
            applicationIdSuffix = ".profile"
            versionNameSuffix = "-profile"
            manifestPlaceholders["appNameSuffix"] = " Profile"
            matchingFallbacks += listOf("release")
        }

        // Signed by debug key disallowing distribution on Play Store.
        // Attaches 'debug' suffix to version and package name, allowing installation alongside the release build.
        debug {
            signingConfig = signingConfigs.getByName("default")
            isDebuggable = true
            isJniDebuggable = true
            versionNameSuffix = "-debug"
            applicationIdSuffix = ".debug"

            manifestPlaceholders += mapOf("appNameSuffix" to " Debug")
        }
    }

    // appNameBase is used for the primary identifier
    // this should be "STORM SWITCH <flavorName>"
    flavorDimensions.add("version")
    productFlavors {
        create("mainline") {
            dimension = "version"
            isDefault = true
            minSdk = 33

            manifestPlaceholders += mapOf("appNameBase" to "STORM SWITCH")
            resValue("string", "app_name_suffixed", "STORM SWITCH")

            externalNativeBuild {
                cmake {
                    arguments.add("-DYUZU_BUILD_PRESET=optimized")
                }
            }

            ndk {
                abiFilters += listOf("arm64-v8a")
            }
        }

        create("genshinSpoof") {
            dimension = "version"
            minSdk = 35
            manifestPlaceholders += mapOf("appNameBase" to "STORM SWITCH Optimized")
            resValue("string", "app_name_suffixed", "STORM SWITCH Optimized")
            applicationId = "com.miHoYo.Yuanshen"

            externalNativeBuild {
                cmake {
                    arguments.add("-DGENSHIN_SPOOF=ON")
                }
            }

            ndk {
                abiFilters += listOf("arm64-v8a")
            }
        }

        create("legacy") {
            dimension = "version"
            minSdk = 26
            manifestPlaceholders += mapOf("appNameBase" to "STORM SWITCH Legacy")
            resValue("string", "app_name_suffixed", "STORM SWITCH Legacy")
            applicationId = "dev.storm_switch.legacy"

            externalNativeBuild {
                cmake {
                    arguments.add("-DYUZU_LEGACY=ON")
                }
            }

            sourceSets {
                getByName("legacy") {
                    res.srcDirs("src/main/legacy")
                }
            }

            ndk {
                abiFilters += listOf("arm64-v8a")
            }
        }

        create("sdk27") {
            dimension = "version"
            minSdk = 27
            manifestPlaceholders += mapOf("appNameBase" to "STORM SWITCH SDK27")
            resValue("string", "app_name_suffixed", "STORM SWITCH SDK27")
            applicationId = "dev.storm_switch.sdk27"

            externalNativeBuild {
                cmake {
                    arguments.addAll(listOf("-DANDROID_PLATFORM=android-27", "-DYUZU_LEGACY=ON"))
                }
            }

            sourceSets {
                getByName("sdk27") {
                    res.srcDirs("src/main/legacy")
                }
            }

            ndk {
                abiFilters += listOf("arm64-v8a")
            }
        }

        create("chromeOS") {
            dimension = "version"
            manifestPlaceholders += mapOf("appNameBase" to "STORM SWITCH ChromeOS")
            resValue("string", "app_name_suffixed", "STORM SWITCH ChromeOS")

            ndk {
                abiFilters += listOf("x86_64")
            }

            externalNativeBuild {
                cmake {
                    abiFilters("x86_64")
                }
            }
        }
    }

    externalNativeBuild {
        cmake {
            path = file("${edenDir}/CMakeLists.txt")
        }
    }

    productFlavors.all {
        val currentName = manifestPlaceholders["appNameBase"] as? String ?: "STORM SWITCH"
        val suffix = if (isNightly) " Nightly" else ""

        // apply nightly suffix I/A
        resValue("string", "app_name_suffixed", "$currentName$suffix")
        resValue("string", "app_name", "STORM SWITCH$suffix")
    }

    sourceSets {
        named("main") {
            java.srcDir("${edenDir}/externals/generated/sdl/java")
            kotlin.srcDir("${edenDir}/externals/generated/sdl/java")
        }
    }
}

idea {
    module {
        // Inclusion to exclude build/ dir from non-Android
        excludeDirs.add(file("${edenDir}/build"))

        // also exclude CPM cache from automatic indexing
        excludeDirs.add(file("${edenDir}/.cache"))
    }
}

tasks.register<Delete>("ktlintReset", fun Delete.() {
    delete(File(layout.buildDirectory.toString() + File.separator + "intermediates/ktLint"))
})

val showFormatHelp = {
    logger.lifecycle(
        "If this check fails, please try running \"gradlew ktlintFormat\" for automatic " +
                "codestyle fixes"
    )
}
tasks.getByPath("ktlintKotlinScriptCheck").doFirst { showFormatHelp.invoke() }
tasks.getByPath("ktlintMainSourceSetCheck").doFirst { showFormatHelp.invoke() }
tasks.getByPath("loadKtlintReporters").dependsOn("ktlintReset")

ktlint {
    version.set("0.47.1")
    android.set(true)
    ignoreFailures.set(false)
    disabledRules.set(
        setOf(
            "no-wildcard-imports",
            "package-name",
            "import-ordering"
        )
    )
    reporters {
        reporter(ReporterType.CHECKSTYLE)
    }
}

play {
    val keyPath = System.getenv("SERVICE_ACCOUNT_KEY_PATH")
    if (keyPath != null) {
        serviceAccountCredentials.set(File(keyPath))
    }
    track.set(System.getenv("STORE_TRACK") ?: "internal")
    releaseStatus.set(ReleaseStatus.COMPLETED)
}

dependencies {
    implementation("androidx.core:core-ktx:1.15.0")
    implementation("androidx.appcompat:appcompat:1.7.0")
    implementation("androidx.recyclerview:recyclerview:1.4.0")
    implementation("androidx.constraintlayout:constraintlayout:2.2.1")
    implementation("androidx.fragment:fragment-ktx:1.8.6")
    implementation("androidx.documentfile:documentfile:1.0.1")
    implementation("com.google.android.material:material:1.12.0")
    implementation("androidx.preference:preference-ktx:1.2.1")
    implementation("androidx.lifecycle:lifecycle-viewmodel-ktx:2.8.7")
    implementation("com.squareup.okhttp3:okhttp:4.12.0")
    implementation("io.coil-kt:coil:2.2.2")
    implementation("androidx.core:core-splashscreen:1.0.1")
    implementation("androidx.startup:startup-runtime:1.2.0")
    implementation("com.fasterxml.jackson.module:jackson-module-kotlin:2.17.2")
    implementation("androidx.window:window:1.3.0")
    implementation("androidx.swiperefreshlayout:swiperefreshlayout:1.1.0")
    implementation("org.commonmark:commonmark:0.22.0")
    implementation("androidx.navigation:navigation-fragment-ktx:2.8.9")
    implementation("androidx.navigation:navigation-ui-ktx:2.8.9")
    implementation("info.debatty:java-string-similarity:2.0.0")
    implementation("org.jetbrains.kotlinx:kotlinx-serialization-json:1.6.3")
    implementation("androidx.compose.ui:ui-graphics-android:1.7.8")
    implementation("androidx.compose.ui:ui-text-android:1.7.8")
    implementation("net.swiftzer.semver:semver:2.0.0")

    // Multi-format archive extraction (7z, rar4/rar5, zip, tar via 7-Zip-JBinding + Commons Compress)
    implementation(files("libs/sevenzipjbinding-4android.aar"))
    implementation("org.apache.commons:commons-compress:1.26.1")
    implementation("org.tukaani:xz:1.9")

    // Google ML Kit Text Recognition (OCR) for Auto-Translator
    implementation("com.google.mlkit:text-recognition:16.0.1")
    implementation("com.google.mlkit:text-recognition-japanese:16.0.1")
    implementation("com.google.mlkit:text-recognition-chinese:16.0.1")
    implementation("com.google.mlkit:text-recognition-korean:16.0.1")
}

fun runGitCommand(command: List<String>): String {
    return try {
        ProcessBuilder(command)
            .directory(project.rootDir)
            .redirectOutput(ProcessBuilder.Redirect.PIPE)
            .redirectError(ProcessBuilder.Redirect.PIPE)
            .start()
            .inputStream.bufferedReader()
            .use { it.readText() }
            .trim()
    } catch (e: Exception) {
        logger.error("Cannot find git")
        ""
    }
}

fun getGitVersion(): String {
    return readCanonicalGitTag(edenDir)
}

afterEvaluate {
    val artifactsDir = layout.projectDirectory.dir("${edenDir}/artifacts")
    val outputsDir = layout.buildDirectory.dir("outputs").get()

    android.applicationVariants.forEach { variant ->
        val variantName = variant.name
        val variantTask = variantName.replaceFirstChar { it.uppercaseChar() }

        val flavor = variant.flavorName
        val type = variant.buildType.name

        val baseName = "app-$flavor-$type"

        val apkFile = outputsDir.file("apk/$flavor/$type/$baseName.apk")
        val aabFile = outputsDir.file("bundle/$variantName/$baseName.aab")

        val taskName = "copy${variantTask}Outputs"

        tasks.register<Copy>(taskName) {
            group = "publishing"
            description = "Copy APK and AAB for $variantName to $artifactsDir"

            from(apkFile)
            from(aabFile)
            into(artifactsDir)

            dependsOn("assemble${variantTask}")
            dependsOn("bundle${variantTask}")
        }
    }
}

val verifyAndroidLocalizationCompleteness = tasks.register("verifyAndroidLocalizationCompleteness") {
    group = "verification"
    description = "Fails the build if any mandatory locale is missing translatable keys from values/strings*.xml (J-01)."

    val resDir = layout.projectDirectory.dir("src/main/res").asFile
    val mandatoryLocales = listOf(
        "values-ru",
        "values-de",
        "values-fr",
        "values-ja",
        "values-zh-rCN",
        "values-zh",
        "values-zh-rTW",
        "values-es",
        "values-it",
        "values-ko",
        "values-pt",
        "values-pt-rBR",
        "values-hi",
        "values-ar",
        "values-uk",
        "values-vi",
        "values-be",
        "values-ur",
        "values-bn"
    )

    doLast {
        val factory = DocumentBuilderFactory.newInstance()
        val brandAllowlist = setOf(
            "STORM", "STORM SWITCH", "STORM GAMES WORLD", "STORM TRANSLATOR", "STORM DRIVER",
            "STORM COMPILER (NCE)", "STORM COMPILER (JIT)", "STORM SmartDNS (87.255.6.63)",
            "Switch 2", "Switch (%1\$d)", "Switch 2 (%1\$d)", "Switch 2 Online / NPLN",
            "Nintendo Switch", "Nintendo Switch 2", "Nintendo Switch (%1\$d)",
            "Nintendo Switch 2 (%1\$d)", "Nintendo Switch 2 (Ounce)",
            "Nintendo Switch 2 Online / NPLN",
            "%1\$s (Nintendo Switch: %2\$d | Nintendo Switch 2: %3\$d)",
            "AMD FSR 3", "Intel XeSS", "60 Hz", "120 Hz",
            "Amiibo: %1\$s", "Material You", "Turnip (Adreno)", "Mali (malisx2 / PanVK)",
            "Banana Native (nxnative)", "GitHub Releases", "Cloudflare (1.1.1.1)",
            "Google Public DNS (8.8.8.8)", "AdGuard DNS (94.140.14.14)", "Quad9 (9.9.9.9)",
            "2K / FSR", "60 FPS", "90 FPS", "120 FPS", "144 FPS", "165 FPS",
            "FPS: %s", "%s °C", "%1\$s / %2\$s GB", "%1\$d KB", "%.1f MB", "%1\$.1f / %2\$.1f MB", "%.1f MB/s", "+%1\$d MOD",
            "%1\$s %2\$s", ": %1\$d/%2\$d",
            "STORM Aurora Glass 3D", "Switch 2 Pro Magnetic", "Cyberpunk Edge Neon",
            "OLED Ghost Wireframe", "Titanium Mecha Tactical", "Hyrule Relic Gold",
            "Sanctuary Blood Rune", "Arcade Candy Tactile 3D", "Liquid Quartz Frost",
            "Retro Pixel Matrix"
        )
        val hasLetterRe = Regex("[A-Za-z]")
        val urlRe = Regex("^https?://\\S+$")

        fun collectStrings(dir: File): Map<String, String> {
            val strings = LinkedHashMap<String, String>()
            val xmlFiles = dir.listFiles { file ->
                file.isFile && file.name.startsWith("strings") && file.name.endsWith(".xml")
            }?.sortedBy { it.name } ?: emptyList()
            for (xmlFile in xmlFiles) {
                val doc = factory.newDocumentBuilder().parse(xmlFile)
                val nodes = doc.getElementsByTagName("string")
                for (i in 0 until nodes.length) {
                    val elem = nodes.item(i) as? Element ?: continue
                    if (elem.getAttribute("translatable") == "false") {
                        continue
                    }
                    val name = elem.getAttribute("name")
                    if (name.isNotEmpty()) {
                        strings[name] = elem.textContent?.trim() ?: ""
                    }
                }
            }
            return strings
        }

        val baseDir = File(resDir, "values")
        val baseStrings = collectStrings(baseDir)
        val failures = mutableListOf<String>()
        for (locale in mandatoryLocales) {
            val localeDir = File(resDir, locale)
            if (!localeDir.isDirectory) {
                failures.add("$locale: directory missing (${baseStrings.size} keys)")
                continue
            }
            val locStrings = collectStrings(localeDir)
            val missing = baseStrings.keys.filter { it !in locStrings }
            if (missing.isNotEmpty()) {
                val preview = missing.take(8).joinToString(", ")
                failures.add("$locale [J-01]: ${missing.size} missing ($preview)")
            }
            val untranslatedMulti = baseStrings.entries.filter { (k, enVal) ->
                val locVal = locStrings[k]
                locVal != null &&
                    locVal == enVal &&
                    enVal.contains(" ") &&
                    hasLetterRe.containsMatchIn(enVal) &&
                    !urlRe.matches(enVal) &&
                    enVal !in brandAllowlist
            }.map { it.key }
            if (untranslatedMulti.isNotEmpty()) {
                val preview = untranslatedMulti.take(8).joinToString(", ")
                failures.add("$locale [J-02]: ${untranslatedMulti.size} untranslated ($preview)")
            }
        }

        // J-03: Format placeholder parity across ALL values-* locales (both <string> and <plurals>)
        val fmtRe = Regex("%(?:(\\d+)\\$)?[-#+0,(]*\\d*(?:\\.\\d+)?([bBhHsScCdoxXeEfgGaAtTn%])")
        fun extractFmtMap(raw: String): Pair<Map<Int, Set<String>>, Int> {
            val map = LinkedHashMap<Int, MutableSet<String>>()
            var pos = 0
            var unindexedCount = 0
            for (m in fmtRe.findAll(raw)) {
                val full = m.value
                val conv = m.groupValues[2]
                if (conv == "%" || conv == "n") continue
                if (full.startsWith("%,") && m.groupValues[1].isEmpty() && !full.any { it.isDigit() }) continue
                val idxStr = m.groupValues[1]
                val idx = if (idxStr.isNotEmpty()) {
                    idxStr.toInt()
                } else {
                    unindexedCount++
                    pos++
                    pos
                }
                val grp = when (conv.lowercase()) {
                    "d", "o", "x" -> "int"
                    "f", "e", "g", "a" -> "float"
                    "s" -> "str"
                    else -> conv.lowercase()
                }
                map.getOrPut(idx) { LinkedHashSet() }.add(grp)
            }
            return Pair(map, unindexedCount)
        }

        fun collectPlurals(dir: File): Map<String, List<Pair<String, String>>> {
            val out = LinkedHashMap<String, List<Pair<String, String>>>()
            val xmlFile = File(dir, "strings.xml")
            if (!xmlFile.isFile) return out
            val doc = factory.newDocumentBuilder().parse(xmlFile)
            val nodes = doc.getElementsByTagName("plurals")
            for (i in 0 until nodes.length) {
                val pl = nodes.item(i) as? Element ?: continue
                val name = pl.getAttribute("name")
                val items = mutableListOf<Pair<String, String>>()
                val itemNodes = pl.getElementsByTagName("item")
                for (j in 0 until itemNodes.length) {
                    val itEl = itemNodes.item(j) as? Element ?: continue
                    items.add(Pair(itEl.getAttribute("quantity"), itEl.textContent?.trim() ?: ""))
                }
                if (name.isNotEmpty()) out[name] = items
            }
            return out
        }

        val basePlurals = collectPlurals(baseDir)
        val allLocaleDirs = resDir.listFiles { f ->
            f.isDirectory && (f.name == "values" || f.name.startsWith("values-"))
        }?.sortedBy { it.name } ?: emptyList()

        for (dir in allLocaleDirs) {
            val locStrings = collectStrings(dir)
            for ((k, enVal) in baseStrings) {
                val locVal = locStrings[k] ?: continue
                val (bMap, _) = extractFmtMap(enVal)
                val (lMap, lUnidx) = extractFmtMap(locVal)
                if (bMap != lMap) {
                    failures.add("${dir.name} [J-03]: format mismatch in string '$k' (base=$bMap vs loc=$lMap)")
                } else if (lUnidx >= 2) {
                    failures.add("${dir.name} [J-03]: multiple non-positional placeholders in string '$k'")
                }
            }
            val locPlurals = collectPlurals(dir)
            for ((pname, baseItems) in basePlurals) {
                val locItems = locPlurals[pname] ?: continue
                val baseSig = extractFmtMap(baseItems.last().second).first
                for ((qty, txt) in locItems) {
                    val (lMap, lUnidx) = extractFmtMap(txt)
                    if (lMap != baseSig) {
                        failures.add("${dir.name} [J-03]: format mismatch in plurals '$pname[$qty]' (base=$baseSig vs loc=$lMap)")
                    } else if (lUnidx >= 2) {
                        failures.add("${dir.name} [J-03]: multiple non-positional placeholders in plurals '$pname[$qty]'")
                    }
                }
            }

            // J-15: Forbid obsolete keys, translatable="false" overrides, extra plurals, and duplicate keys
            if (dir.name != "values") {
                val seenNames = HashSet<String>()
                val extraKeys = mutableListOf<String>()
                val dupKeys = mutableListOf<String>()
                val xmlFiles = dir.listFiles { file ->
                    file.isFile && file.name.startsWith("strings") && file.name.endsWith(".xml")
                }?.sortedBy { it.name } ?: emptyList()
                for (xmlFile in xmlFiles) {
                    val doc = factory.newDocumentBuilder().parse(xmlFile)
                    val nodes = doc.getElementsByTagName("string")
                    for (i in 0 until nodes.length) {
                        val elem = nodes.item(i) as? Element ?: continue
                        val name = elem.getAttribute("name")
                        if (name.isEmpty()) continue
                        if (!seenNames.add(name)) {
                            dupKeys.add(name)
                        }
                        if (name !in baseStrings.keys) {
                            extraKeys.add(name)
                        }
                    }
                }
                if (extraKeys.isNotEmpty()) {
                    val preview = extraKeys.take(8).joinToString(", ")
                    failures.add("${dir.name} [J-15]: ${extraKeys.size} extra/obsolete/non-translatable key(s) ($preview)")
                }
                if (dupKeys.isNotEmpty()) {
                    val preview = dupKeys.take(8).joinToString(", ")
                    failures.add("${dir.name} [J-15]: ${dupKeys.size} duplicate key(s) ($preview)")
                }
                val extraPlurals = locPlurals.keys.filter { it !in basePlurals.keys }
                if (extraPlurals.isNotEmpty()) {
                    failures.add("${dir.name} [J-15]: ${extraPlurals.size} extra plural(s) (${extraPlurals.joinToString(", ")})")
                }
            }
        }
        if (failures.isNotEmpty()) {
            throw GradleException(
                "Android localization gate failed (base=${baseStrings.size} keys):\n" +
                    failures.joinToString("\n")
            )
        }
        logger.lifecycle(
            "Android localization completeness, untranslated-string, format-placeholder, and extra-key gate OK (${mandatoryLocales.size} mandatory locales, ${allLocaleDirs.size} checked dirs, ${baseStrings.size} keys)."
        )
    }
}

tasks.matching { it.name == "preBuild" }.configureEach {
    dependsOn(verifyAndroidLocalizationCompleteness)
}
