import java.time.LocalDateTime
import java.time.format.DateTimeFormatter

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
        versionCode = 1
        versionName = "0.1.0-p1"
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

    buildTypes {
        debug {
            isDebuggable = true
        }
        release {
            isMinifyEnabled = false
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
