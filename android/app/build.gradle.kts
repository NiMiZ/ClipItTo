plugins {
    id("com.android.application")
    id("org.jetbrains.kotlin.android")
}

// One library, ZXing, reads the QR code. The rest is in Android, and the crypto is the PC's (src/phonelink).
android {
    namespace = "io.github.nimiz.clipitto"
    compileSdk = 36
    ndkVersion = "27.2.12479018"

    defaultConfig {
        applicationId = "io.github.nimiz.clipitto"
        minSdk = 30 // a key that fingerprint, face or the screen lock's PIN opens (KeyProperties.AUTH_DEVICE_CREDENTIAL)
        targetSdk = 36
        versionCode = 1
        versionName = "0.1.0"
        ndk { abiFilters += listOf("arm64-v8a", "armeabi-v7a", "x86_64") }
        externalNativeBuild {
            cmake {
                // An unpacked Monocypher (-PmonocypherDir=...), for a build without the network.
                (findProperty("monocypherDir") as String?)?.let { arguments += "-DFETCHCONTENT_SOURCE_DIR_MONOCYPHER=$it" }
            }
        }
    }
    externalNativeBuild {
        cmake {
            path = file("src/main/cpp/CMakeLists.txt")
            version = "3.22.1"
        }
    }
    buildTypes {
        release {
            isMinifyEnabled = true
            proguardFiles(getDefaultProguardFile("proguard-android-optimize.txt"))
        }
    }
    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }
    kotlinOptions { jvmTarget = "17" }
    lint {
        warningsAsErrors = true
        // Newer versions of tools and SDK come out all the time; updating them is a change of its own.
        disable += setOf("GradleDependency", "AndroidGradlePluginVersion", "OldTargetApi", "NewerVersionAvailable")
    }
}

dependencies {
    implementation("com.google.zxing:core:3.5.3")
}
