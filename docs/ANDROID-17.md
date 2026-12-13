# Android 17（API 37）适配说明

> 状态：**代码已改，未在本机编译/上机验证**（该工作树没有 Android SDK / JDK / Flutter）。
> 本文只写"改了什么、为什么、怎么验"，不声称任何设备结果。

## 1. 版本轴

| 项 | 改前 | 改后 | 位置 |
| --- | --- | --- | --- |
| `compileSdk` | 36 | **37** | `android/app/build.gradle.kts` |
| `targetSdk` | 36 | **37** | `android/app/build.gradle.kts` |
| `minSdk` | 28 | 28（不变） | 同上 |
| 构建工具 | AGP 9.1.0 / Gradle 9.3.1 / JDK 17 目标 | 不变 | `android/gradle/libs.versions.toml`、`gradle/wrapper` |

需要 `Android SDK Platform 37`。Qt 的预编译产物仍按 36 生成，与本模块的 37 编译面共存
（`compileSdk` 只影响本模块的符号解析，不改 Qt 的 `.so`）。

`targetSdk = 37` 不再跟随 Qt kit 的 `qtTargetSdkVersion=36`：实时活动（流体云）与 16KB
页设备都以新 target 为默认路径。如果将来回退到 Qt 的 36，`Notification.MetricStyle`
（API 37）与本文件的提升资格判定会失效。

## 2. 与本次音乐实时活动直接相关的两处

1. **清单权限**：新增 `android.permission.POST_PROMOTED_NOTIFICATIONS`
   （`android/app/src/main/AndroidManifest.xml`）。这是 `normal|appops` 级的**非运行时**权限，
   不声明则系统**永不提升**通知，流体云不会出现；声明在低版本上无副作用。
   它属于 Android 16 **QPR（36.1）** 引入的能力，所以 `compileSdk` 必须 ≥ 36.1。
2. **API 36.1 的方法**：`Notification.Builder#setRequestPromotedOngoing(boolean)` 同样是
   36.1 才有的符号。代码里用 `SDK_INT >= 36` 分支 + `try/catch` 双保险，并额外写入原始
   extra `android.requestPromotedOngoing`，因此在 36.0 / 36.1 / 37 上都能工作。

## 3. 以 Android 17 为目标平台的系统行为变更

下列变更**只在 targetSdk = 37 时生效**（否则按旧 target 的兼容行为运行），逐条给出本项目的
判断与处置：

| 变更 | 本应用影响 | 处置 |
| --- | --- | --- |
| **大屏忽略方向/尺寸/宽高比限制**：sw ≥ 600dp 上 `screenOrientation`、`resizeableActivity=false`、`min/maxAspectRatio`、`setRequestedOrientation()` 全部被忽略；Android 17 移除了 16 的 opt-out（游戏 `appCategory` 除外） | **高**：平板/折叠屏上不能再锁竖屏 | 本项目已有竖/横布局分离（`lib/app/orientation_state.dart`、`rotation_continuity.dart`、`lib/ui/layout/portrait_*`），FullMode 的 Qt 界面由 Qt 自己处理旋转；`MainActivity` 的 `screenOrientation="fullUser"` 在手机上仍然有效，在 sw ≥ 600dp 上会被忽略——这是预期行为，不要试图用旧属性对抗 |
| **通知自定义视图内存限制**（`customContentView`） | 无（本应用全部用系统模板） | 不涉及；**不要**为了"更好看的云朵"改成自绘 `RemoteViews` |
| **AppWidget/RemoteViews 内存上限**（1.5 × 屏宽 × 屏高 × 4，超限抛致命 `IllegalArgumentException`） | 无部件 | 若将来做桌面小组件，封面必须先降到目标尺寸再放进 RemoteViews |
| **MessageQueue 无锁实现（DeliQueue）** | 无 | 本项目不反射 `MessageQueue` 私有字段 |
| **默认开启 Certificate Transparency** | 无（只影响标准 TLS 校验） | 不使用自定义 `TrustManager` |
| **后台音频强化**（对所有应用生效）：后台调用"播放/焦点/音量"API 需要**可见 Activity** 或**非 `SHORT_SERVICE` 的前台服务**；targetSdk 37 时该前台服务通常还需要 WIU（while-in-use）限制下的前台启动 | **最高**：后台起播会静默失败 | 本项目已经是 `foregroundServiceType="mediaPlayback"` 的常住前台服务，且 `ensureStarted()` 只从**前台 Activity** 发起（`MediaSessionHost.startForegroundServiceCompat` 的既有约束）。新增代码不改变这一点：`MusicLiveUpdate` 只在已有播放状态时发通知，不自行拉起服务 |
| **Memory Limiter（所有应用，17+）**：cgroup v2 `memory.high/max`，超限被内核 OOM | **中**：长时间播放 + 大封面/歌词缓存 | 通知封面复用 512px 采样位图（`MediaSessionHost.COVER_MAX_PIXELS`）；歌词时间轴只保留 `startMs + text` |
| 旋转后不恢复 IME 可见性、跨资料回环禁止、应用广播优先级不再被尊重 | 无 | 不依赖这些行为 |

> 结论：真正需要代码动作的是**通知权限/提升资格**与**后台起播仍走前台服务**两条；
> 其余是"不要做错事"的护栏，已在设计上规避。

## 4. 上机验证清单（本机无法执行）

1. `cd android && ./gradlew :app:assembleDebug`（或仓库正式入口 `npm run build:flutter:android -- --debug`）
   —— 需要 SDK Platform 37；若 AGP 9.1 拒绝 37，会在这里先失败，而不是运行时。
2. 安装后确认 `adb shell dumpsys package rhine.music.database | grep POST_PROMOTED`。
3. 播放一首有同步歌词的曲子，检查：
   `adb shell dumpsys notification --noredact | findstr /i "promoted"`
   条目里出现 `0x40000000`（`FLAG_PROMOTED_ONGOING`）才算真的上云。
4. 平板/折叠屏（sw ≥ 600dp）：确认旋转不再被 `screenOrientation` 锁死，界面没有横向裁切。
5. 后台播放 10 分钟：确认没被 Memory Limiter 杀（`adb shell dumpsys activity processes`）。
6. 最小化后从通知栏暂停/继续：实时活动卡片应跟随播放态，暂停时不继续滚动歌词。

## 5. 回退

把 `compileSdk`/`targetSdk` 改回 36 即可回到 Android 16 行为；实时活动实现本身在 36+ 仍可用
（`POST_PROMOTED_NOTIFICATIONS` 声明保留，36.0 上只是拿不到 36.1 的 Builder 方法，
代码已有 extra 兜底）。
