#!/usr/bin/env node
/**
 * 流体云（实时活动）接入的静态自检。
 *
 * 为什么需要它：本机没有 Android SDK/JDK/Flutter，无法编译；而这条链路的失败大多是
 * **跨语言契约漂移**（通道名、方法名、map 键、清单权限），这类错误编译器也未必能抓
 * （Dart 与 Kotlin 各自都能通过，运行时才 MissingPlugin/空数据）。所以用一次可执行的
 * 文本契约检查把风险提前暴露。
 *
 * 用法：node scripts/preflight-live-update.cjs
 * 退出码：0 全部通过；1 有失败项。
 */
'use strict';

const fs = require('fs');
const path = require('path');

const root = path.resolve(__dirname, '..');
const results = [];

function read(rel) {
  const full = path.join(root, rel);
  if (!fs.existsSync(full)) {
    results.push({ ok: false, name: rel + ' 存在', detail: '文件不存在' });
    return '';
  }
  return fs.readFileSync(full, 'utf8');
}

function check(name, ok, detail) {
  results.push({ ok: !!ok, name, detail: detail || '' });
}

function must(name, rel, matcher) {
  const text = read(rel);
  if (!text) return;
  const m = typeof matcher === 'string' ? text.includes(matcher) : matcher.test(text);
  check(name, m, m ? '' : '未匹配：' + String(matcher));
}

const GRADLE = 'android/app/build.gradle.kts';
const MANIFEST = 'android/app/src/main/AndroidManifest.xml';
const ACTIVITY = 'android/app/src/main/kotlin/rhine/music/database/ModeFlutterActivity.kt';
const CHANNEL_KT = 'android/app/src/main/kotlin/rhine/music/database/live/LiveUpdateChannel.kt';
const CONTROLLER_KT = 'android/app/src/main/kotlin/rhine/music/database/live/LiveUpdateController.kt';
const SESSION_KT = 'android/app/src/main/kotlin/rhine/music/database/live/MusicLiveUpdate.kt';
const FULLMODE_KT = 'android/app/src/main/kotlin/rhine/music/database/live/FullModeLiveUpdate.kt';
const HOST_KT = 'android/app/src/main/kotlin/rhine/music/database/porting/MediaSessionHost.kt';
const QT_SERVICE = 'Qt/android/src/rhine/music/database/RhineMediaService.java';
const DART_PORT = 'lib/platform/live_update.dart';
const DART_ADAPTER = 'lib/basic/basic_media_session.dart';
const DART_CTRL = 'lib/basic/siren_controller.dart';

// 1. Android 17 目标
must('compileSdk = 37', GRADLE, /compileSdk\s*=\s*37/);
must('targetSdk = 37', GRADLE, /targetSdk\s*=\s*37/);
must('minSdk 仍是 28', GRADLE, /minSdk\s*=\s*28/);

// 2. 提升的清单权限（缺了永远不会上云）
must('声明 POST_PROMOTED_NOTIFICATIONS', MANIFEST,
  'android.permission.POST_PROMOTED_NOTIFICATIONS');

// 3. 两个宿主都装通道
must('ModeFlutterActivity 安装通道', ACTIVITY, 'LiveUpdateChannel.install');
must('ModeFlutterActivity 反安装通道', ACTIVITY, 'LiveUpdateChannel.uninstall');

// 4. 通道名两端逐字一致
const dart = read(DART_PORT);
const kt = read(CHANNEL_KT);
const dartChannel = (dart.match(/liveUpdateMethodChannelName\s*=\s*\n?\s*'([^']+)'/) || [])[1];
const ktChannel = (kt.match(/METHOD_CHANNEL\s*=\s*"([^"]+)"/) || [])[1];
check('通道名一致', dartChannel && dartChannel === ktChannel,
  'dart=' + dartChannel + ' kotlin=' + ktChannel);

// 5. 方法名两端一致
for (const method of ['capabilities', 'sync', 'stop', 'setEnabled', 'guidance', 'demo']) {
  const inDart = dart.includes("'" + method + "'");
  const inKt = kt.includes('"' + method + '"');
  check('方法两端存在：' + method, inDart && inKt, 'dart=' + inDart + ' kotlin=' + inKt);
}

// 6. sync 的 map 键两端一致
const dartKeys = ['playing', 'positionMs', 'durationMs', 'title', 'artist', 'album',
  'lyricsOffsetMs', 'lyrics'];
for (const key of dartKeys) {
  check('sync 键两端存在：' + key,
    dart.includes("'" + key + "'") && kt.includes('"' + key + '"'),
    'dart=' + dart.includes("'" + key + "'") + ' kotlin=' + kt.includes('"' + key + '"'));
}

// 7. 提升相关的 API 被 try/catch 包住 + 写了原始 extra
must('请求提升 setRequestPromotedOngoing', SESSION_KT, 'setRequestPromotedOngoing(true)');
must('写原始 extra android.requestPromotedOngoing', SESSION_KT,
  '"android.requestPromotedOngoing"');
must('短关键文案 setShortCriticalText', SESSION_KT, 'setShortCriticalText');
must('进度样式 ProgressStyle', SESSION_KT, 'Notification.ProgressStyle');
must('提升资格门 canPostPromotedNotifications', CONTROLLER_KT,
  'canPostPromotedNotifications');
must('提升回读 FLAG_PROMOTED_ONGOING', CONTROLLER_KT, 'FLAG_PROMOTED_ONGOING');

// 8. 会话与宿主生命周期
must('媒体卡 stop 时撤云朵', HOST_KT, 'MusicLiveUpdate.cancel()');
must('媒体卡 shutdown 时释放', HOST_KT, 'MusicLiveUpdate.release()');

// 9. Qt FullMode 接入点
must('Qt 服务调用 attach', QT_SERVICE, 'FullModeLiveUpdate.attach(this)');
must('Qt 服务调用 update', QT_SERVICE, 'FullModeLiveUpdate.update(');
must('Qt 服务调用 stop', QT_SERVICE, 'FullModeLiveUpdate.stop()');
must('Qt 服务调用 release', QT_SERVICE, 'FullModeLiveUpdate.release()');
must('Qt 服务暴露 setLyrics', QT_SERVICE, 'public static void setLyrics(');
must('FullMode 桥解析 JSON 歌词', FULLMODE_KT, 'org.json.JSONArray');
must('FullMode 桥拷贝封面避免 use-after-free', FULLMODE_KT, 'bitmap.copy(');

// 10. Flutter 侧接线
must('适配器把状态推给实时活动', DART_ADAPTER, '_pushLiveUpdate');
must('适配器提供歌词入口', DART_ADAPTER, 'void setLyrics(');
must('适配器失败隔离', DART_ADAPTER, 'catchError');
must('控制器同步歌词时间轴', DART_CTRL, '_syncLiveUpdateLyrics(media)');
must('控制器可开关实时活动', DART_CTRL, 'setLiveUpdateEnabled');
must('入口启动模式前推送开关', 'lib/entry/entry_app.dart', '_applyLiveUpdatePreference');
must('设置页有开关行', 'lib/lite/pages/lite_settings_page.dart',
  "ValueKey<String>('lite-setting-live-update')");
must('设置页有演示入口', 'lib/lite/pages/lite_settings_page.dart', '_runLiveUpdateDemo');
must('开关持久化在独立命名空间', 'lib/data/settings/live_update_preference.dart',
  'liveUpdatePreferenceKey');

// 11. 开关偏好不进冻结的 panel/ 契约
const pref = read('lib/data/settings/live_update_preference.dart');
check('开关键不走 panel/ 前缀', pref.includes("'rhine.live_update.enabled'") &&
  !pref.includes("'panel/"), '偏好键必须自成一个命名空间');

// 12. 测试文件存在
for (const t of ['test/live_update_test.dart',
  'android/app/src/test/kotlin/rhine/music/database/live/LyricTimelineTest.kt']) {
  check('测试存在：' + t, fs.existsSync(path.join(root, t)), '');
}

// 输出
let failed = 0;
for (const r of results) {
  if (!r.ok) failed++;
  const mark = r.ok ? 'PASS' : 'FAIL';
  console.log(mark + '  ' + r.name + (r.ok || !r.detail ? '' : '  -> ' + r.detail));
}
console.log('');
console.log('共 ' + results.length + ' 项，失败 ' + failed + ' 项');
process.exit(failed === 0 ? 0 : 1);
