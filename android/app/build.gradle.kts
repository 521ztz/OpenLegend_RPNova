import java.io.File
import java.io.FileInputStream
import java.time.LocalDateTime
import java.time.format.DateTimeFormatter
import java.util.Properties

fun gitShortHash(repoDir: java.io.File): String {
    return try {
        val hashProc = ProcessBuilder("git", "rev-parse", "--short", "HEAD")
            .directory(repoDir)
            .redirectErrorStream(true)
            .start()
        val hash = hashProc.inputStream.bufferedReader().readText().trim()
        if (hashProc.waitFor() != 0 || hash.isEmpty()) {
            return "unknown"
        }
        val statusProc = ProcessBuilder("git", "status", "--porcelain")
            .directory(repoDir)
            .redirectErrorStream(true)
            .start()
        val status = statusProc.inputStream.bufferedReader().readText().trim()
        if (statusProc.waitFor() == 0 && status.isNotEmpty()) "$hash-dirty" else hash
    } catch (_: Exception) {
        "unknown"
    }
}

val buildGitCommit: String = gitShortHash(rootProject.projectDir.parentFile)
val buildTimestamp: String = LocalDateTime.now()
    .format(DateTimeFormatter.ofPattern("yyyy-MM-dd HH:mm"))

val releaseSigningDir = rootProject.projectDir.parentFile.parentFile.resolve("signing")
val releaseSigningPropsFile = releaseSigningDir.resolve("signing.properties")
val releaseSigningProps = Properties().apply {
    if (releaseSigningPropsFile.isFile) {
        FileInputStream(releaseSigningPropsFile).use { load(it) }
    }
}
val releaseStoreFileName = releaseSigningProps.getProperty("storeFile")?.trim().orEmpty()
val releaseStoreFile: File? = if (releaseStoreFileName.isNotEmpty()) {
    val candidate = File(releaseStoreFileName)
    if (candidate.isAbsolute) candidate else releaseSigningDir.resolve(candidate)
} else {
    null
}
val hasReleaseSigning = releaseSigningPropsFile.isFile &&
    releaseStoreFile != null &&
    releaseStoreFile.isFile &&
    !releaseSigningProps.getProperty("keyAlias").isNullOrBlank() &&
    !releaseSigningProps.getProperty("storePassword").isNullOrBlank() &&
    !releaseSigningProps.getProperty("keyPassword").isNullOrBlank()

plugins {
    id("com.android.application")
    id("org.jetbrains.kotlin.android")
}

android {
    namespace = "com.openlegend.rpnova"
    compileSdk = 35
    ndkVersion = "30.0.16248370"

    defaultConfig {
        applicationId = "com.openlegend.rpnova"
        minSdk = 26
        targetSdk = 35
        versionCode = 10000
        versionName = "1.0.0"
        buildConfigField("String", "GIT_COMMIT", "\"$buildGitCommit\"")
        buildConfigField("String", "BUILD_TIME", "\"$buildTimestamp\"")

        ndk {
            abiFilters += listOf("arm64-v8a")
        }

        externalNativeBuild {
            cmake {
                arguments += listOf(
                    "-DOPENLEGEND_BUILD_APP=ON",
                    "-DBUILD_TESTING=OFF",
                    "-DOPENLEGEND_FETCH_SDL3=ON",
                    "-DOPENLEGEND_FETCH_TOMLPLUSPLUS=ON",
                    "-DOPENLEGEND_FETCH_ZSTD=ON",
                    "-DOPENLEGEND_FETCH_ADLMIDI=ON",
                    "-DCMAKE_CXX_EXTENSIONS=OFF",
                    "-DANDROID_STL=c++_shared",
                )
                targets += listOf("openlegend")
            }
        }
    }

    buildFeatures {
        buildConfig = true
    }

    signingConfigs {
        if (hasReleaseSigning) {
            create("release") {
                storeFile = releaseStoreFile
                storePassword = releaseSigningProps.getProperty("storePassword")
                keyAlias = releaseSigningProps.getProperty("keyAlias")
                keyPassword = releaseSigningProps.getProperty("keyPassword")
            }
        }
    }

    buildTypes {
        debug {
            isDebuggable = true
        }
        release {
            isDebuggable = false
            isMinifyEnabled = false
            if (hasReleaseSigning) {
                signingConfig = signingConfigs.getByName("release")
            }
        }
    }

    externalNativeBuild {
        cmake {
            path = file("../../CMakeLists.txt")
            version = "3.31.6"
        }
    }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }

    kotlinOptions {
        jvmTarget = "17"
    }

    lint {
        abortOnError = false
    }
}

dependencies {
    implementation("androidx.core:core-ktx:1.15.0")
    implementation("androidx.documentfile:documentfile:1.0.1")
}
