plugins {
    alias(libs.plugins.android.application)
    alias(libs.plugins.kotlin.android)
    alias(libs.plugins.kotlin.compose)
}

android {
    namespace = "com.displaymaster.client"
    compileSdk = 36
    ndkVersion = "27.0.12077973"

    defaultConfig {
        applicationId = "com.displaymaster.client"
        minSdk = 24
        targetSdk = 36
        // Version from tools\package.ps1 (-PdmVersion=x.y.z or x.y.z-testN), shared with the PC app:
        // the engine reinstalls the app over USB when the device has a different version.
        val dmVersion = (project.findProperty("dmVersion") as String?) ?: "0.1.0"
        val (major, minor, patch, test) = Regex("""(\d+)\.(\d+)\.(\d+)(?:-test(\d+))?""").matchEntire(dmVersion)
            ?.destructured ?: error("dmVersion must look like 0.7.2 or 0.7.2-test1, not $dmVersion")
        // Android only installs over an app with a lower or equal number: 0.7.1 is 70100, 0.7.2-test1 is
        // 70101, 0.7.2 is 70200. Up to 0.7.0 it was 100 times smaller. Same formula: app_build() in version.h.
        versionCode = major.toInt() * 1_000_000 + minor.toInt() * 10_000 + patch.toInt() * 100 +
            if (test.isEmpty()) 0 else test.toInt() - 100
        versionName = dmVersion
        ndk { abiFilters += listOf("arm64-v8a", "armeabi-v7a", "x86_64") }
        externalNativeBuild {
            cmake {
                arguments += listOf(
                    "-DANDROID_STL=c++_shared",
                    // 16 KB page-size devices (Android 15+): align native libs accordingly.
                    "-DANDROID_SUPPORT_FLEXIBLE_PAGE_SIZES=ON",
                )
            }
        }
    }

    buildTypes {
        release {
            isMinifyEnabled = true
            proguardFiles(getDefaultProguardFile("proguard-android-optimize.txt"), "proguard-rules.pro")
            // Builds from here are signed with your debug key, so you can install them. Releases
            // are re-signed by tools\package.ps1 with the project's keys (docs/android-signing.md).
            signingConfig = signingConfigs.getByName("debug")
        }
    }
    externalNativeBuild {
        cmake {
            path = file("src/main/cpp/CMakeLists.txt")
            version = "3.22.1"
        }
    }
    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }
    buildFeatures { compose = true }
}

kotlin {
    compilerOptions { jvmTarget.set(org.jetbrains.kotlin.gradle.dsl.JvmTarget.JVM_17) }
}

dependencies {
    implementation(libs.androidx.core.ktx)
    implementation(libs.androidx.activity.compose)
    implementation(libs.androidx.lifecycle.runtime.compose)
    implementation(libs.androidx.lifecycle.viewmodel.compose)
    implementation(libs.androidx.window)
    implementation(platform(libs.compose.bom))
    implementation(libs.compose.ui)
    implementation(libs.compose.material3)
    implementation(libs.compose.material.icons)
    testImplementation("junit:junit:4.13.2")
    implementation(libs.compose.animation)
    implementation(libs.compose.ui.tooling.preview)
    debugImplementation(libs.compose.ui.tooling)
    testImplementation(libs.junit)
}
