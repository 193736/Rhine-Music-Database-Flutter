# 用仓库自带 CI 出 APK（推荐路径）

本机没有 Flutter / Qt Android kit / NDK / Rust，打不出包；仓库自带的
`.github/workflows/flutter.yaml` 已经把这套工具链准备好了（Ubuntu 24.04 + Flutter 3.47.8 +
JDK 27/21 + NDK 30/28 + 宿主 Qt 6.12，并会缓存 Qt Android kit）。

## 1. 应用补丁

```sh
git clone https://github.com/<你的账号>/Rhine-Music-Database-Flutter
cd Rhine-Music-Database-Flutter
git remote add upstream https://github.com/Rhine-Music-Database/Rhine-Music-Database-Flutter
git fetch upstream mainline
git checkout -b feat/android17-live-update upstream/mainline

git apply /path/to/rhine-android17-live-update.patch
git add -A
git commit -m "feat(android): Android 17 适配 + 流体云实时活动（封面/歌词/进度）"
git push origin feat/android17-live-update
```

补丁覆盖 28 个文件：13 个修改 + 16 个新增（含 CI 的 SDK 37 安装行）。

## 2. 触发构建

工作流的触发条件（`.github/workflows/flutter.yaml`）：

| 方式 | 触发 | 产物 |
| --- | --- | --- |
| 推 `mainline` | 直接跑 | 注入 Sentry（若配置了 secrets） |
| 开 PR | `pull_request` 自动跑 | **不注入 Sentry DSN**，适合验证包 |
| 手动 | Actions › Flutter Build › Run workflow（选分支） | 同 push |

冷启动要先把 Qt 6.12 的 Android kit 从源码交叉编译出来（job 超时上限 300 分钟），
kit 打上缓存后后续出包只要几分钟。

## 3. 下载产物

Actions 页面 → 对应 run → Artifacts：

```text
RMD-<versionCode>-android-arm64-v8a-unsigned.zip
```

解压得到 `RMD-<versionCode>-android-arm64-v8a-unsigned.apk`，**未签名**，需签名后才能安装。

## 4. 签名（CI 产物是 unsigned）

```sh
# A. 用自己的 release keystore（升级安装必须与已装版本同签名）
apksigner sign --ks rhine-release.jks --ks-key-alias <alias> \
  --out app-signed.apk RMD-<versionCode>-android-arm64-v8a-unsigned.apk

# B. 只为侧载验证：用调试签名
apksigner sign --ks ~/.android/debug.keystore --ks-key-alias androiddebugkey \
  --ks-pass pass:android --key-pass pass:android \
  --out app-debug-signed.apk RMD-<versionCode>-android-arm64-v8a-unsigned.apk

# 校验对齐
zipalign -c -v 4 app-signed.apk
```

`apksigner` / `zipalign` 在 `$ANDROID_SDK_ROOT/build-tools/37.0.0/` 下。

## 5. 安装与验证

```sh
adb install -r app-signed.apk

# ① 提升资格权限是不是真的进了包
adb shell dumpsys package rhine.music.database | findstr /i POST_PROMOTED
# ② 目标 SDK
adb shell dumpsys package rhine.music.database | findstr /i targetSdk
# ③ 播放时是否上云（唯一可信口径）
adb shell dumpsys notification --noredact | findstr /i promoted
```

第 ③ 条里 flags 出现 `0x40000000` 才算真的进了流体云。
装好后还需要在系统里给应用开启「实时活动 / 流体云」权限，否则
`canPostPromotedNotifications()` 返回 false，应用会**主动不发**那条通知（设计如此）。

## 6. 首次 CI 可能踩到的点

1. **平台版本**：本补丁已把 `platforms;android-37` 与 `build-tools;37.0.0` 加进
   `sdkmanager --install`；漏了会在 Gradle 配置阶段报 `compileSdk 37` 找不到。
2. **Qt kit 缓存签名**：改动 `third_party/qt/*` 子模块或 `scripts/build-qt-android.cjs`
   会让缓存失效，回到冷启动。
3. **NDK 两套**：`ndk;30.0.16248370` 编 Qt，`ndk;28.2.13676358` 是
   `flutter.ndkVersion`，缺一个都在 Gradle 阶段失败。
4. **JDK**：Gradle 必须跑在 21；`javapatch` 的 sha 门禁要求 `javac 27`，所以两套 JDK 都装。
5. 产物只有 `arm64-v8a` 一片（模拟器 x86_64 装不上真机包）。
