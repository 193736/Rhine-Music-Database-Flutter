// Gradle Kotlin DSL 会在 Project 上生成 `val Project.`java`: JavaPluginExtension` 扩展属性，
// 因此表达式位置的 `java.util.Properties()` / `java.io.File(...)` 会被解析成对该 accessor 的
// 成员访问（Unresolved reference 'util' / 'io'）。改为导入具体类型并使用非限定名。
import java.io.File
import java.util.Properties

plugins {
    id("com.android.application")
    // The Flutter Gradle Plugin must be applied after the Android and Kotlin Gradle plugins.
    id("dev.flutter.flutter-gradle-plugin")
}

// ---------------------------------------------------------------------------
// 发布签名（DEDUP-09）：有签名材料就签，没有就产出未签名 release。
//
// 签名材料只从版本控制之外读取，路径按顺序取第一个非空者：
//   1. Gradle 属性  -PrhineSigningProperties=<路径>
//   2. 环境变量     RHINE_ANDROID_SIGNING_PROPERTIES=<路径>
//   （相对路径统一按 android/ 解析，与本文件默认的 keystore.properties 同级）
//   3. android/keystore.properties（不入库，见 android/.gitignore）
// 文件内必须提供 storeFile / storePassword / keyAlias / keyPassword 四个键；
// storeFile 可用绝对路径，也可用相对该 properties 文件所在目录的路径。
// 仓库内不保存任何口令、别名或密钥路径；此处不生成、不下载、不伪造密钥材料。
//
// 缺文件 / 缺键 / storeFile 指向的 keystore 不存在时：不注册 release signingConfig，
// AGP 直接产出 app-release-unsigned.apk（Flutter 工具会复制成 app-release.apk），
// 只在配置阶段打一条警告。任何路径都不会回退到 debug 签名。
// ---------------------------------------------------------------------------
val releaseSigningKeys = listOf("storeFile", "storePassword", "keyAlias", "keyPassword")

val releaseSigningPropertiesFile: File =
    project.findProperty("rhineSigningProperties")?.toString()?.takeIf { it.isNotBlank() }?.let { rootProject.file(it) }
        ?: System.getenv("RHINE_ANDROID_SIGNING_PROPERTIES")?.takeIf { it.isNotBlank() }?.let { rootProject.file(it) }
        ?: rootProject.file("keystore.properties")

val releaseSigningValues: Map<String, String>? =
    if (!releaseSigningPropertiesFile.isFile) {
        null
    } else {
        val loaded = Properties()
        releaseSigningPropertiesFile.reader().use { loaded.load(it) }
        releaseSigningKeys.associateWith { (loaded.getProperty(it) ?: "").trim() }
    }

val releaseSigningMissingKeys: List<String> =
    releaseSigningValues?.filterValues { it.isEmpty() }?.keys?.toList() ?: releaseSigningKeys

val releaseSigningKeystoreFile: File? =
    releaseSigningValues?.get("storeFile")?.takeIf { it.isNotEmpty() }?.let { declared ->
        val candidate = File(declared)
        if (candidate.isAbsolute) candidate else File(releaseSigningPropertiesFile.parentFile, declared)
    }

val releaseSigningKeystoreMissing: Boolean = releaseSigningKeystoreFile?.isFile != true

val releaseSigningProblem: String? = when {
    releaseSigningValues == null ->
        "签名配置文件不存在: ${releaseSigningPropertiesFile.absolutePath}"
    releaseSigningMissingKeys.isNotEmpty() ->
        "签名配置缺少键: ${releaseSigningMissingKeys.joinToString(", ")}（文件 ${releaseSigningPropertiesFile.absolutePath}）"
    releaseSigningKeystoreMissing ->
        "keystore 不存在: ${releaseSigningKeystoreFile?.absolutePath}"
    else -> null
}

val releaseSigningHint: String =
    "如需签名：在 ${releaseSigningPropertiesFile.absolutePath}、-PrhineSigningProperties=<path>" +
        " 或 RHINE_ANDROID_SIGNING_PROPERTIES=<path> 指向的文件中提供" +
        " ${releaseSigningKeys.joinToString("、")}。不会回退 debug 签名。"

val releaseSigningMessage: String? =
    releaseSigningProblem?.let { "release 未配置签名，将产出未签名 APK: $it。$releaseSigningHint" }

// 只告警、不阻断：未签名 release 是允许的产物（CI / 侧载验证包）。
if (releaseSigningMessage != null) {
    logger.warn(releaseSigningMessage)
}

// 说明：签名材料在配置阶段读取。若将来启用 configuration cache，Gradle 会把这里读到的文件与
// 环境变量作为配置输入；口令只来自仓库外的 properties 或环境变量，绝不写入仓库。

android {
    namespace = "rhine.music.database"
    // DEDUP-43：SDK 三轴显式 pin，不随 flutter.* 工具链漂移。
    // ANDROID-17：compileSdk/targetSdk 从 36 提到 37（Android 17）。
    //  - compileSdk 只影响本模块编译：升到 37 才能引用 API 37 的符号
    //    （Notification.MetricStyle 等）。Qt 预编译产物仍按 36 生成，两者共存无冲突。
    //  - targetSdk 37 会打开 Android 17 的行为变更（大屏方向/尺寸限制失效、MessageQueue
    //    新实现、内存限制），移植说明与逐条处置见 docs/ANDROID.md 的「Android 17」一节。
    //  - 需要 AGP 9.1+ 与 Android SDK Platform 37；本仓库 gradle/libs.versions.toml 已锁 AGP 9.1.0。
    compileSdk = 37
    ndkVersion = flutter.ndkVersion

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }

    defaultConfig {
        applicationId = "rhine.music.database"
        // You can update the following values to match your application needs.
        // For more information, see: https://flutter.dev/to/review-gradle-config.
        // DEDUP-43：minSdk 对齐 Qt qtMinSdkVersion=28（显式 pin，不随 flutter.* 漂移）。
        minSdk = 28
        // DEDUP-43：targetSdk 曾经对齐 Qt qtTargetSdkVersion=36（显式 pin）。
        // ANDROID-17：升到 37 是本仓自己的决定，不再跟随 Qt kit：Android 17 的
        // 实时活动（流体云）与 16KB 页支持都以新 target 为默认路径。
        targetSdk = 37
        // Uses the version code from pubspec.yaml. When using split APKs, 1000 * ABI_VERSION
        // is added automatically by Flutter. (https://developer.android.com/studio/build/configure-apk-splits#configure-APK-versions)
        // You can force using the value of versionCode by specifying the `-P force-version-code-ignoring-abi=true`
        // flag during build.
        versionCode = flutter.versionCode
        versionName = flutter.versionName
    }

    // release 签名配置只在材料完整时注册；材料缺失时守卫（配置阶段 + android{} 之后的任务
    // 图阶段）会抛异常，所以不注册也绝不会产出 debug 签名或未签名的 release 包。
    if (releaseSigningProblem == null) {
        signingConfigs {
            create("release") {
                storeFile = releaseSigningKeystoreFile
                storePassword = releaseSigningValues?.get("storePassword")
                keyAlias = releaseSigningValues?.get("keyAlias")
                keyPassword = releaseSigningValues?.get("keyPassword")
            }
        }
    }

    // 内嵌 Node 运行时宿主（cpp/node_host.cpp）：Flutter 侧要跑 MusicBridge 的
    // ios-runtime.cjs，就必须自己把 libnode.so 的 node::Start 拉起来。只编这一个
    // 很小的 JNI 库，不接管 Qt 的 CMake 工程。
    externalNativeBuild {
        cmake {
            path = file("src/main/cpp/CMakeLists.txt")
            version = "3.22.1"
        }
    }

    buildTypes {
        release {
            // DEDUP-09：仍不回退 debug 签名；材料完整就签，缺失则保持未签名。
            if (releaseSigningProblem == null) {
                signingConfig = signingConfigs.getByName("release")
            }
            // Flutter 的 Gradle 插件会为 release 打开 R8 与资源压缩（FlutterPlugin.kt:218-219）。
            // Qt 的 Java 桥与 QtLoader 按名字读取的资源都没有静态引用，必须显式保活，否则
            // release 包会在启动时停在 "Use local Qt libs is false" 并抛 UnsatisfiedLinkError。
            proguardFiles("proguard-rules.pro")
        }
    }
}

kotlin {
    compilerOptions {
        jvmTarget = org.jetbrains.kotlin.gradle.dsl.JvmTarget.JVM_17
    }
}

dependencies {
    implementation(project(":media-kit-core"))
    testImplementation("junit:junit:4.13.2")
}

// ---------------------------------------------------------------------------
// Qt FullMode 运行时：APK 里的 Qt 在**同一个进程**里跑，但由独立的
// QtActivityBase 承载窗口、HUD、3D、播放和插件，不挂进 Flutter PlatformView。
//
// 运行时来源必须是本仓库源码自己跑 androiddeployqt 的产物，而不是一个文件名带旧
// SHA 的 APK：目录里必须有 libs/arm64-v8a/（含 libRhineMusicDatabase_arm64-v8a.so）、
// assets/android_rcc_bundle.rcc 和 res/values/libs.xml（QtLoader 靠它反射读取
// qt_libs/bundled_libs/load_local_libs）。
//
// 解析顺序：
//   1. -PrhineQtAndroidDeployDir=<path>
//   2. RHINE_QT_ANDROID_DEPLOY_DIR 环境变量
//   3. 本卡默认构建目录（本工作树自己的 Qt Debug staging）
//
// 目录缺失或内容不全时**配置阶段就失败**（不只是判目录在不在，而是按 libs.xml 清单
// 逐项核对，见下方「staging 内容校验」）：没有 Qt 运行时的 APK 里，场景视图在运行时
// 找不到 QtNative 只能退化成空白——那正是本卡要取消的"假内嵌"，不允许静默产出。
// ---------------------------------------------------------------------------
// 默认目录 = 本仓库内的 Qt 侧 staging，不写死绝对路径：
//   rootProject.projectDir = <repo>/android → parentFile = <repo>
//   cmake -S . -B output/qt-android-flutter -DRHINE_FLUTTER_HOST_ONLY=ON
//   + 构建 RhineMusicDatabase_prepare_apk_dir（androiddeployqt --aux-mode 落 staging）
//   会在 output/qt-android-flutter/Qt/android-build 下落出 libs/ 与 res/values/libs.xml。
// 只指向**本树自己的** Qt staging：旧卡 builds/QT-OVERLAY-128 与
// builds/DEVICE-VISUAL-131 是冻结产物，默认回落到它们会让"改了 Qt 源码却装到旧 .so"
// 静默发生（那是假验证）。
val qtOverlayDefaultDeployDir: File =
    File(rootProject.projectDir.parentFile, "output/qt-android-flutter/Qt/android-build")

val qtAndroidDeployDir: File =
    (project.findProperty("rhineQtAndroidDeployDir") as String?)
        ?.takeIf { it.isNotBlank() }
        ?.let { rootProject.file(it) }
        ?: System.getenv("RHINE_QT_ANDROID_DEPLOY_DIR")
            ?.takeIf { it.isNotBlank() }
            ?.let { rootProject.file(it) }
        ?: qtOverlayDefaultDeployDir

// ---------------------------------------------------------------------------
// 局部 jar 补丁必须挂在构建里：androiddeployqt 每次 Qt 构建都会用 stock
// Qt6Android.jar 覆盖 deploy 里的那份，只靠人手跑一次就会静默回退。
// preBuild 依赖 javapatch/apply.sh：幂等，且编译出的 class sha256 必须等于
// EXPECTED.sha256，否则构建失败。
val javapatchDir = File(project.projectDir, "javapatch")
// javac 版本必须与录制 EXPECTED.sha256 的一致，但它不必是跑 Gradle 的那套 JDK。
// 通过 -PrhineJavacHome=<jdk> 显式传入；Gradle 的 Exec 会把它写进子进程环境，
// 不依赖 PATH（CI 里 PATH/Gradle daemon 环境都不可靠）。
val rhineJavacHome: String? =
    (project.findProperty("rhineJavacHome")?.toString()
        ?: System.getenv("RHINE_JAVAC_HOME"))?.trim()?.takeIf { it.isNotEmpty() }
val patchQtAndroidJar = tasks.register<Exec>("patchQtAndroidJar") {
    description = "把 android/app/javapatch 的局部补丁打进本卡 Qt deploy 的 Qt6Android.jar 并校验字节"
    group = "qt"
    workingDir = javapatchDir
    commandLine("bash", File(javapatchDir, "apply.sh").absolutePath, qtAndroidDeployDir.absolutePath)
    if (rhineJavacHome != null) {
        environment("RHINE_JAVAC", File(rhineJavacHome, "bin/javac").absolutePath)
    }
    // 幂等脚本，跳过时只有几百毫秒；不做 up-to-date 缓存，避免"jar 被 androiddeployqt 换掉
    // 但 gradle 认为没变化"这一类假通过。
    outputs.upToDateWhen { false }
}

val qtAndroidLibsDir = File(qtAndroidDeployDir, "libs")
val qtRuntimeLibsXml = File(qtAndroidDeployDir, "res/values/libs.xml")

// ---------------------------------------------------------------------------
// staging 内容校验：目录存在不等于运行时完整。
//
// 以下情形都会让 APK 照常产出、但一启动就是黑屏（不是崩溃对话框，只是永远不出帧）：
//   * androiddeployqt --aux-mode 中途失败，libs/arm64-v8a 里只剩应用自己的 .so；
//   * staging 被部分清理 / 从别处拷来时漏了 Qt 的 .so；
//   * -PrhineQtAndroidDeployDir 指到上一次构建的半成品目录。
// 黑屏的机制：QtLoader 启动时按 res/values/libs.xml 的 qt_libs / bundled_libs /
// load_local_libs 逐个 System.load，清单里少一个就起不来；缺
// assets/android_rcc_bundle.rcc 则平台插件注册不了资源；缺 libs/*.jar 则 Java 对端没有。
//
// 所以这里不抽查、不猜文件名：直接读 libs.xml，按它自己的清单把 staging 里的文件
// 逐个核对（存在 / 非空 / 是 ELF），缺任何一项都在**打包之前**失败。
// ---------------------------------------------------------------------------
/** 读 libs.xml 的 <array>：键为 name，值为 item 文本。 */
fun readQtLibsXmlArrays(file: File): Map<String, List<String>> {
    val document = javax.xml.parsers.DocumentBuilderFactory.newInstance()
        .newDocumentBuilder()
        .parse(file)
    val arrays = linkedMapOf<String, MutableList<String>>()
    val nodes = document.getElementsByTagName("array")
    for (index in 0 until nodes.length) {
        val element = nodes.item(index) as org.w3c.dom.Element
        val name = element.getAttribute("name").orEmpty()
        if (name.isEmpty()) continue
        val items = arrays.getOrPut(name) { mutableListOf() }
        val children = element.getElementsByTagName("item")
        for (child in 0 until children.length) {
            items.add(children.item(child).textContent?.trim().orEmpty())
        }
    }
    return arrays
}

/** .so 是不是完整的 ELF 头：短于 ELF64 头（64 字节）的一律算截断。 */
fun isElfBinary(file: File): Boolean {
    if (file.length() < 64) {
        return false
    }
    val header = ByteArray(4)
    val read = file.inputStream().use { it.read(header) }
    return read == 4 &&
        header[0] == 0x7f.toByte() &&
        header[1] == 'E'.code.toByte() &&
        header[2] == 'L'.code.toByte() &&
        header[3] == 'F'.code.toByte()
}

/** 按 libs.xml 的清单核对 staging，返回缺失/损坏项（每条形如 "libs/arm64-v8a/libQt6Core_arm64-v8a.so"）。 */
fun qtRuntimeDefects(deployDir: File): List<String> {
    val libsXml = File(deployDir, "res/values/libs.xml")
    if (!libsXml.isFile) {
        return listOf("res/values/libs.xml（QtLoader 的加载清单）")
    }
    val arrays = try {
        readQtLibsXmlArrays(libsXml)
    } catch (error: Exception) {
        return listOf("res/values/libs.xml（解析失败：${error.message}）")
    }
    val libsDir = File(deployDir, "libs")
    // abi -> 该 ABI 必须出现在 libs/<abi>/ 下的文件名。
    // qt_libs / bundled_libs 的 item 是裸库名（Qt6Core_arm64-v8a、node），
    // load_local_libs 的 item 已经是完整文件名（libplugins_*.so），两种格式分别拼。
    val required = linkedMapOf<String, MutableSet<String>>()
    fun expectLib(abi: String, name: String) {
        required.getOrPut(abi) { linkedSetOf() }.add(name)
    }
    for (array in listOf("qt_libs", "bundled_libs")) {
        for (entry in arrays[array].orEmpty()) {
            val parts = entry.split(';', limit = 2)
            if (parts.size == 2) expectLib(parts[0], "lib${parts[1]}.so")
        }
    }
    for (entry in arrays["load_local_libs"].orEmpty()) {
        val parts = entry.split(';', limit = 2)
        if (parts.size != 2) continue
        for (name in parts[1].split(':').filter { it.isNotBlank() }) {
            expectLib(parts[0], name)
        }
    }
    val defects = mutableListOf<String>()
    for ((abi, names) in required) {
        for (name in names) {
            val file = File(libsDir, "$abi/$name")
            when {
                !file.isFile -> defects.add("libs/$abi/$name")
                file.length() == 0L -> defects.add("libs/$abi/$name（0 字节）")
                name.endsWith(".so") && !isElfBinary(file) -> defects.add("libs/$abi/$name（不是 ELF）")
            }
        }
    }
    // 应用库不在 libs.xml 里（QtLoader 按 deployment-settings 的 applicationLibName 加载），单独核对。
    val abis = required.keys.ifEmpty { setOf("arm64-v8a") }
    for (abi in abis) {
        val appLibs = File(libsDir, abi).listFiles { file ->
            file.isFile && file.name.startsWith("libRhineMusicDatabase") && file.name.endsWith(".so")
        }.orEmpty()
        if (appLibs.isEmpty()) {
            defects.add("libs/$abi/libRhineMusicDatabase_$abi.so（Qt 应用库）")
        } else if (appLibs.none { isElfBinary(it) }) {
            defects.add("libs/$abi/${appLibs.first().name}（不是 ELF）")
        }
    }
    val rcc = File(deployDir, "assets/android_rcc_bundle.rcc")
    if (!rcc.isFile || rcc.length() == 0L) {
        defects.add("assets/android_rcc_bundle.rcc（Qt 平台插件的数据包）")
    }
    if (libsDir.listFiles { file -> file.isFile && file.extension == "jar" }.orEmpty().isEmpty()) {
        defects.add("libs/Qt6Android.jar（Qt 的 Java 对端）")
    }
    return defects
}

val qtRuntimeProblems: List<String> = qtRuntimeDefects(qtAndroidDeployDir)
if (qtRuntimeProblems.isNotEmpty()) {
    throw org.gradle.api.GradleException(
        "Qt 运行时 staging 不完整，这样打出来的包会一启动就黑屏：" +
            qtAndroidDeployDir.absolutePath +
            qtRuntimeProblems.joinToString(separator = "") { "\n  缺 " + it } +
            "\n判据是 staging 自己的 res/values/libs.xml：QtLoader 启动时按 qt_libs / bundled_libs /" +
            " load_local_libs 逐个 System.load，清单里少一个就失败（黑屏，不是崩溃弹窗）。" +
            "\n修法：npm run build:flutter:android 重新落一次 staging（完整命令见 docs/ANDROID.md §1.3.1）；" +
            "或用 -PrhineQtAndroidDeployDir=<path> / RHINE_QT_ANDROID_DEPLOY_DIR=<path>" +
            " 指向一次完整构建的产物。",
    )
}

// ---------------------------------------------------------------------------
// Dart 入口校验：Android 包必须由 lib/android_entrypoints.dart 编出来。
//
// 那一个文件同时导出 Flutter 入口 main（只做模式引导并移交 Qt）与 liteMain（行动模式）。只打 lib/main.dart 的包，
// kernel/AOT 里没有 liteMain：lite.MainActivity 用 getDartEntrypointFunctionName()
// 请求 "liteMain"（android/app/src/main/kotlin/rhine/music/database/lite/MainActivity.kt:10），
// 引擎找不到入口，Flutter 视图永远不出帧 —— 表现就是启动即黑屏。
// 模式选择存在本机（LiteModeStore），选过一次行动模式后，这类包之后每次启动都是黑的，
// 不看模式选择弹窗，很难往"入口打错了"上想。裸 `flutter build apk` / `flutter run`
// 恰好都以 lib/main.dart 为默认 target，所以这条必须在出包前挡住。
//
// 用 execution-time 校验而不是配置阶段抛异常：IDE 的 Gradle sync 不带 -Ptarget，
// 那时没有"本次构建的入口"可判定，配置阶段抛会连同步都做不了。
// ---------------------------------------------------------------------------
val repoRootDir: File = rootProject.projectDir.parentFile
val androidDartEntrypoint: File = File(repoRootDir, "lib/android_entrypoints.dart")

/** Flutter 工具用 -Ptarget=<入口> 传入（相对仓库根或绝对路径）；没传时插件默认 lib/main.dart。 */
fun requestedDartEntrypoint(): File {
    val declared = (project.findProperty("target") as String?)?.trim().orEmpty()
    if (declared.isEmpty()) {
        return File(repoRootDir, "lib/main.dart")
    }
    val file = File(declared)
    return if (file.isAbsolute) file else File(repoRootDir, declared)
}

val verifyAndroidDartEntrypoint = tasks.register("verifyAndroidDartEntrypoint") {
    description = "确认 Dart 入口是 lib/android_entrypoints.dart（同时含 main 与 liteMain）"
    group = "qt"
    val requestedEntrypoint: File = requestedDartEntrypoint()
    val expectedEntrypoint: File = androidDartEntrypoint
    doLast {
        val expectedPath = "lib/android_entrypoints.dart"
        val problem: String? = when {
            !expectedEntrypoint.isFile -> "找不到 $expectedPath"
            requestedEntrypoint.canonicalFile != expectedEntrypoint.canonicalFile ->
                "本次 target 是 ${requestedEntrypoint.path}，不是 $expectedPath"
            !expectedEntrypoint.readText().contains("liteMain") -> "$expectedPath 里已经没有 liteMain 入口"
            else -> null
        }
        if (problem != null) {
            throw org.gradle.api.GradleException(
                "$problem。\n" +
                    "Android 包必须从 $expectedPath 编出来：它同时导出入口 main 与 liteMain（行动模式）。" +
                    "只打 lib/main.dart 的包在行动模式下请求不到 liteMain，引擎不出帧 = 启动黑屏；" +
                    "模式选择存在本机，选过行动模式后这类包每次启动都是黑的。\n" +
                    "修法：npm run build:flutter:android" +
                    "（debug 加 -- --debug），或手动指定 --target lib/android_entrypoints.dart。",
            )
        }
    }
}

tasks.named("preBuild") {
    dependsOn(verifyAndroidDartEntrypoint)
}

// Qt 的 libs.xml 与 Flutter 自己那份 res/values/styles.xml 不同义，整目录并进 app 的
// res 会撞名（Qt 还有自己的 styles.xml）。这里只把 libs.xml 抄进独立的结果目录；文件
// 2.7KB，配置阶段完成即可，不需要额外任务依赖。
val qtRuntimeResDir = layout.buildDirectory.dir("qt-runtime-res").get().asFile
qtRuntimeResDir.resolve("values").mkdirs()
qtRuntimeLibsXml.copyTo(
    qtRuntimeResDir.resolve("values/libs.xml"),
    overwrite = true,
)

// ---------------------------------------------------------------------------
// MusicBridge 运行时随包资产（行动模式的插件桥兜底）：
//
// files/resources/ 这棵树从来只有 Qt 的 AndroidAssets 会解包（Qt/src/AndroidAssets.cpp，
// qrc 前缀 /rhine-assets）。行动模式（lite.MainActivity）不加载 Qt，于是没人解包，
// PluginBridge 的 Node 宿主找不到 ios-runtime.cjs / worker.cjs，插件桥直接报
// 「缺少 MusicBridge 运行时」——网易云扫码登录（以及一切插件操作）在行动模式必然失败。
//
// 修法：把与 qrc 同源的 MusicBridge 子树打进 APK assets（真值目录
// output/android-resources/MusicBridge，Qt 的 Android.cmake 编 .so 用的就是它），
// PluginBridge 启动 Node 前发现文件缺失时自行从 assets 解包。两边内容同源，
// FullMode 继续使用 Qt 自己的 AndroidAssets；LiteMode 拿到的是与 qrc 逐字节相同的运行时。
// ---------------------------------------------------------------------------
val musicBridgeSourceDir: File = File(repoRootDir, "output/android-resources/MusicBridge")
if (!File(musicBridgeSourceDir, "ios-runtime.cjs").isFile ||
    !File(musicBridgeSourceDir, "worker.cjs").isFile
) {
    throw org.gradle.api.GradleException(
        "MusicBridge 运行时源缺失: ${musicBridgeSourceDir.absolutePath}\n" +
            "PluginBridge 需要 ios-runtime.cjs 与 worker.cjs 打进 APK assets（行动模式的插件桥兜底）。\n" +
            "修法：npm run build:android（或 build:flutter:android）重新组装 output/android-resources。",
    )
}
val musicBridgeAssetsRoot: File =
    layout.buildDirectory.dir("generated/musicbridge-assets").get().asFile
val syncMusicBridgeAssets = tasks.register<org.gradle.api.tasks.Sync>("syncMusicBridgeAssets") {
    description = "把 output/android-resources/MusicBridge 镜像进 APK assets（行动模式插件桥兜底）"
    group = "qt"
    from(musicBridgeSourceDir) {
        // assets srcDir 的内容按子路径展开；带 MusicBridge/ 前缀，PluginBridge 才能按名找到。
        into("MusicBridge")
    }
    into(musicBridgeAssetsRoot)
}

// FullMode only consumes the Qt-owned MediaSession Java class. Copying the
// whole Qt/android/src tree would also pull consent/GeoIP classes and their SDK
// dependencies into a Flutter build that no longer uses them.
val qtFullJavaRoot: File =
    layout.buildDirectory.dir("generated/qt-full-java").get().asFile
val qtFullMediaServiceSource: File =
    File(repoRootDir, "Qt/android/src/rhine/music/database/RhineMediaService.java")
val syncQtFullJava = tasks.register<org.gradle.api.tasks.Sync>("syncQtFullJava") {
    description = "Copy the Qt FullMode media service into the Android Java source set"
    group = "qt"
    // Sync 对缺失的单个输入文件是静默空拷贝：manifest 声明的 service 类不会编译进包，
    // 安装后 FullMode 启动媒体会话才抛 ClassNotFoundException。这里显式挡住。
    doFirst {
        if (!qtFullMediaServiceSource.isFile) {
            throw org.gradle.api.GradleException(
                "缺 ${qtFullMediaServiceSource.absolutePath}：FullMode 的 RhineMediaService " +
                    "由清单声明并由 C++ JNI 按名调用，缺了会在运行时 ClassNotFoundException。",
            )
        }
    }
    from(qtFullMediaServiceSource)
    into(File(qtFullJavaRoot, "rhine/music/database"))
}

android {
    sourceSets.getByName("main") {
        java.srcDir(qtFullJavaRoot)
        // .so 走 jniLibs：AGP 按 ABI 目录收进 APK，并在安装时解包到 nativeLibraryDir。
        jniLibs.srcDir(qtAndroidLibsDir)
        // assets/android_rcc_bundle.rcc：Qt 的 Android 平台插件启动时从
        // assets:/android_rcc_bundle.rcc 注册资源（androidjnimain.cpp:475）。
        assets.srcDir(File(qtAndroidDeployDir, "assets"))
        // MusicBridge/ 运行时脚本：行动模式插件桥的兜底，见上方 syncMusicBridgeAssets。
        assets.srcDir(musicBridgeAssetsRoot)
        // 只有 values/libs.xml 这一份 Qt 资源，见上面的取名理由。
        res.srcDir(qtRuntimeResDir)
    }

    packaging {
        jniLibs {
            // Qt 的插件加载按文件路径 dlopen（libplugins_platforms_qtforandroid_*.so
            // 与 imageformats/multimedia/tls 插件），必须真实解包到 nativeLibraryDir，
            // 不能只映射 APK 内的未压缩项。等价于 android:extractNativeLibs="true"。
            useLegacyPackaging = true
            // qmltooling 的 qmldbg_*（12 个，约 2.4 MB 未压缩）是 QML 调试器插件，
            // 不在 QtLoader 的部署清单（qt_libs / bundled_libs / load_local_libs）
            // 里，运行时从不被加载，release 包不需要。与 Qt 打包链路的规则一致：
            // scripts/android-gradle-sync.cjs「体积裁剪一」注入的同款 excludes。
            // 判据提醒：只排清单外的库。qt_libs 里的库（含五套 QQC2 样式与
            // Qt6LabsFolderListModel）一个都不能排——QtLoader 按 qt_libs 逐个
            // System.load，缺一个就是启动即崩，教训见 docs/ANDROID.md §5.2
            // 「排除清单的教训」。
            excludes.add("**/libplugins_qmltooling_*.so")
        }
    }
}

// 打补丁 + 校验必须早于任何消费 jar 的编译/打包任务。
tasks.named("preBuild") {
    dependsOn(patchQtAndroidJar)
    dependsOn(syncQtFullJava)
    // mergeAssets 经由 preBuild 间接依赖本任务；assets srcDir 的内容先镜像后打包。
    dependsOn(syncMusicBridgeAssets)
}

dependencies {
    // Qt 的 Java 对端（QtActivityBase/QtNative/QtLoader/QtWindow…）必须与 app 在
    // 同一个 classloader 里。这里用 deploy 目录里的 jar，保证 Java 与 .so 来自同一次构建。
    implementation(fileTree(qtAndroidLibsDir) { include("*.jar") })
}

flutter {
    source = "../.."
}
