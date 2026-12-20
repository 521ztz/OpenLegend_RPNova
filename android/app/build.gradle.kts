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
