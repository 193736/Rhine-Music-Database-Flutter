// [file] live_update_preference.dart - 区块索引: [live-update-preference]
/// 流体云 / 实时活动的用户开关（本机偏好，不进 `panel/` 契约）。
///
/// 为什么不放 `panel/`：那 53 个键是与 Qt `Host::preference` 双向对齐的**冻结契约**
/// （`npm run check:contract-freeze` 会逐字比对），Qt 侧不认识这个键，写进去就是
/// "写了但读不回来"的半吊子状态。这里改用 shared_preferences 自己的命名空间，
/// Flutter 侧独享；Qt FullMode 在启动时由入口 Flutter 页面把值推给原生一次，
/// 因此两种模式的行为仍然一致。
library;

import 'package:shared_preferences/shared_preferences.dart';

/// 默认开启：流体云是"有就更好、没有也不影响播放"的附加能力。
const bool liveUpdateDefaultEnabled = true;

/// 偏好键。shared_preferences 的 legacy API 会把它写成 `flutter.<key>`。
const String liveUpdatePreferenceKey = 'rhine.live_update.enabled';

class LiveUpdatePreference {
  LiveUpdatePreference({
    Future<SharedPreferences> Function()? preferences,
  }) : _preferences = preferences ?? SharedPreferences.getInstance;

  final Future<SharedPreferences> Function() _preferences;

  /// 读取开关；任何异常都回默认值（开启），绝不让一次读盘失败拖住设置页。
  Future<bool> read() async {
    try {
      final SharedPreferences prefs = await _preferences();
      return prefs.getBool(liveUpdatePreferenceKey) ?? liveUpdateDefaultEnabled;
    } catch (_) {
      return liveUpdateDefaultEnabled;
    }
  }

  /// 写入开关；返回是否真的落盘。
  Future<bool> write(bool enabled) async {
    try {
      final SharedPreferences prefs = await _preferences();
      return await prefs.setBool(liveUpdatePreferenceKey, enabled);
    } catch (_) {
      return false;
    }
  }
}
