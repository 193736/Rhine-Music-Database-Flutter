# 出包（APK）说明与本次限制

## 结论：本次没有产出 RHINE 的 APK

这台电脑上**确实有** Android 工具链（我最初只查了 PATH，漏掉了 `D:\js\.toolchain`）：

| 已具备 | 证据 |
| --- | --- |
| JDK 17.0.13 | `D:\js\.toolchain\jdk\jdk-17.0.13+11` |
| Android SDK：platform 37 / build-tools 37.0.0 / platform-tools / emulator | `D:\js\.toolchain\android-sdk` |
| 可用模拟器 | AVD `moodiary36`（Android 16 / API 36）稳定启动 |

但**仍然缺**出这个包的关键三样：

| 缺失 | 影响 | 能否临时补 |
| --- | --- | --- |
| Flutter / Dart SDK | 整个 Flutter 层（入口、Lite、设置页）无法编译 | 需下载 Flutter SDK（本机网络对 Google 域不可达） |
| **Qt 6.12 Android kit** | Gradle `preBuild` 硬校验 Qt staging，缺 `libs.xml`/rcc/`.so` 直接失败 | README 明示没有预编译包，必须**从源码交叉编译**（小时级） |
| NDK、Rust 工具链、`npm ci` 依赖 | Flick（Rust）与 node_host.cpp 无法构建 | 需分别下载/安装 |

另外：`moodiary361`（**Android 16.1**）AVD 在本机无法启动——surfaceflinger 崩在
`GoldfishMapper::readFromHost`（`RegionSamplingThread` 致命断言），换 GPU 模式与带窗口都复现。
这是宿主 GPU/镜像兼容问题，与项目无关（详见 `D:\莱茵Music\verify\EVIDENCE.md`）。

## 本机已经完成的可执行验证

| 项 | 结果 |
| --- | --- |
| `live/` 五个 Kotlin 文件对 android-37/android.jar 编译 | **通过**（23 个 class，并修掉一个可空智能转换错误） |
| `RhineMediaService.java` 对 android.jar + Kotlin 产物编译 | **通过** |
| `LyricTimelineTest` 8 个 JUnit 用例 | **8/8 通过** |
| 真机（Android 16 模拟器）运行生产 `MusicLiveUpdate` | **通知已发出**：ProgressStyle / 标题 / 歌手 / 短关键文案=当前歌词行 / 进度 40% / 100 段 / 提升 extra |
| 36.0 上的生产门控 | `canPromoted=false` → 主动不发通知（符合设计） |
| 跨语言契约自检 `scripts/preflight-live-update.cjs` | **48/48 通过** |

未验证：`FLAG_PROMOTED_ONGOING`（需要真正支持提升的 Android 16.1+ 真机/镜像，本机 36.1 AVD 起不来）。

## 在一台具备环境的机器上出包

### 1. 前置

```sh
flutter --version        # 3.x，Dart >= 3.13.7
java -version            # 21（本机是 17，Gradle 9.3.1 + AGP 9.1 要求 21）
node --version && npm --version
python3 --version
cmake --version && ninja --version
adb version

export ANDROID_SDK_ROOT=$HOME/Android/Sdk   # Platform 37 + Build-Tools + NDK r27+
```

### 2. 依赖

```sh
git submodule update --init --depth 1 third_party/qt third_party/Flick third_party/media-kit
npm ci
```

### 3. Qt Android kit（首次很慢）

```sh
npm run build:qt:android -- --check   # 先体检
npm run build:qt:android              # 从固定提交的 Qt 源码交叉编译
```

### 4. 出包（唯一受支持的入口）

```sh
npm run build:flutter:android -- --debug   # 可侧载 debug 包
npm run build:flutter:android              # release（无签名材料时产出 unsigned）
```

**不要**直接跑 `flutter build apk`：它会跳过资源准备、native 编译、ABI 分片与版本码校正，
而且 Gradle 会硬校验 Qt staging 与 Dart 入口（`lib/android_entrypoints.dart`），不满足直接失败。

### 5. 产物

```text
build/app/outputs/flutter-apk/app-arm64-v8a-release.apk
build/app/outputs/flutter-apk/app-arm64-v8a-debug.apk
```

CI 产物名：`RMD-<versionCode>-android-arm64-v8a-unsigned`。

### 6. 签名

调试签名由 `output/android-work/debug.keystore` 自动生成，可直接侧载；发布签名需要仓库根同时存在：

```text
Rhine-Music-Database.key
Rhine-Music-Database.key.password.key
```

### 7. 装完必做的三条验证

```sh
adb shell dumpsys package rhine.music.database | findstr /i POST_PROMOTED   # ① 权限进包
adb shell dumpsys package rhine.music.database | findstr /i targetSdk       # ② 37
adb shell dumpsys notification --noredact | findstr /i promoted            # ③ 0x40000000 才算上云
```

## 出包前先跑一次跨语言契约自检

```sh
node scripts/preflight-live-update.cjs    # 48 项，0 失败
```