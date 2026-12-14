// [file] live_update.dart - 区块索引: [live-update-dto] [live-update-port]
/// 流体云 / 实时活动（Live Update）的 Dart 侧门面。
///
/// 与 lib/platform/media_session.dart 的分工：
///  - media_session 是**系统媒体控件**的唯一真值源（MediaSession + MediaStyle 通知 +
///    音频焦点），动作会回流成播放命令；
///  - 本文件只把同一份播放状态**附加**播报给 Android 16+ 的进度型常驻通知
///    （ColorOS 叫流体云、HyperOS 叫焦点通知、原生叫 Live Update），
///    它不接收也不产生任何播放动作。
///
/// 因此这里没有任何"谁先谁后"的语义：即使整条链路被判为不支持、被用户关闭、
/// 或被 ROM 裁剪，播放与媒体卡都不受影响，最多是没有云朵卡片。
library;

import 'package:flutter/services.dart';

/// Kotlin 侧 LiveUpdateChannel.METHOD_CHANNEL 的逐字对应。
const String liveUpdateMethodChannelName =
    'rhine.music.database/live_update';

// [live-update-dto] LiveUpdateLyric / LiveUpdateState
/// 一行歌词：起始毫秒 + 文本。
///
/// 只带原生渲染真正需要的两个字段：翻译/罗马音在云朵卡片上放不下，
/// 硬塞进去只会挤掉正文。
class LiveUpdateLyric {
  const LiveUpdateLyric({required this.startMs, required this.text});

  final int startMs;
  final String text;

  Map<String, Object?> toMap() => <String, Object?>{
        'startMs': startMs,
        'text': text,
      };

  @override
  bool operator ==(Object other) {
    return other is LiveUpdateLyric &&
        other.startMs == startMs &&
        other.text == text;
  }

  @override
  int get hashCode => Object.hash(startMs, text);
}

/// 一次实时活动上报的不可变 DTO。
///
/// 位置与时长必须非负；[lyrics] 必须按 startMs 升序（原生侧直接二分行，不排序），
/// 调用方排序在 [LiveUpdateLyric] 的生产端完成。
class LiveUpdateState {
  const LiveUpdateState({
    required this.playing,
    required this.positionMs,
    required this.durationMs,
    this.title = '',
    this.artist = '',
    this.album = '',
    this.lyrics = const <LiveUpdateLyric>[],
    this.lyricsOffsetMs = 0,
  })  : assert(positionMs >= 0, 'positionMs must not be negative'),
        assert(durationMs >= 0, 'durationMs must not be negative');

  final bool playing;
  final int positionMs;
  final int durationMs;
  final String title;
  final String artist;
  final String album;
  final List<LiveUpdateLyric> lyrics;
  final int lyricsOffsetMs;

  Map<String, Object?> toMap() => <String, Object?>{
        'playing': playing,
        'positionMs': positionMs,
        'durationMs': durationMs,
        'title': title,
        'artist': artist,
        'album': album,
        'lyricsOffsetMs': lyricsOffsetMs,
        'lyrics': <Map<String, Object?>>[
          for (final LiveUpdateLyric line in lyrics) line.toMap(),
        ],
      };
}

// [live-update-port] LiveUpdatePort
/// 实时活动端口：业务层只依赖这个接口，测试可以注入 fake。
abstract interface class LiveUpdatePort {
  /// 平台能力快照：apiLevel / supported / enabled / notificationsEnabled /
  /// channelBlocked / posted / promoted。任何平台异常都返回空 map，不抛。
  Future<Map<String, Object?>> capabilities();

  /// 上报一次状态；纯位置推进由原生外推，这里最多每秒一次。
  Future<void> sync(LiveUpdateState state);

  /// 撤下云朵通知（媒体卡不受影响）。
  Future<void> stop();

  /// 没上云时的排查顺序，直接显示给用户。
  Future<List<String>> guidance();

  /// 设置页的 4 步演示：验证这台机器到底提不提升。
  Future<void> demo();

  /// 用户开关；关闭立即撤下通知。
  Future<void> setEnabled(bool enabled);

  /// 释放通道；可重复调用。
  Future<void> dispose();
}

/// 基于 MethodChannel 的默认实现。
///
/// 所有调用失败都收敛成"没有实时活动"：通道缺失（老宿主）、被 ROM 裁剪、
/// 系统拒绝，都不允许把异常抛进播放链路。
class MethodChannelLiveUpdate implements LiveUpdatePort {
  MethodChannelLiveUpdate({MethodChannel? methodChannel})
      : _channel =
            methodChannel ?? const MethodChannel(liveUpdateMethodChannelName);

  final MethodChannel _channel;

  bool _disposed = false;

  @override
  Future<Map<String, Object?>> capabilities() async {
    if (_disposed) {
      return const <String, Object?>{};
    }
    try {
      final Map<Object?, Object?>? raw =
          await _channel.invokeMapMethod<Object?, Object?>('capabilities');
      if (raw == null) {
        return const <String, Object?>{};
      }
      return <String, Object?>{
        for (final MapEntry<Object?, Object?> entry in raw.entries)
          entry.key.toString(): entry.value,
      };
    } on PlatformException {
      return const <String, Object?>{};
    } on MissingPluginException {
      return const <String, Object?>{};
    }
  }

  @override
  Future<void> sync(LiveUpdateState state) async {
    if (_disposed) {
      return;
    }
    try {
      await _channel.invokeMethod<void>('sync', state.toMap());
    } on PlatformException {
      // 参数被拒 / 渠道被删：本条不显示，下一次状态变化再试。
    } on MissingPluginException {
      // 老宿主没有这个通道。
    }
  }

  @override
  Future<void> stop() async {
    if (_disposed) {
      return;
    }
    try {
      await _channel.invokeMethod<void>('stop');
    } on PlatformException {
      // 忽略：没有可撤的通知。
    } on MissingPluginException {
      // 忽略。
    }
  }

  @override
  Future<List<String>> guidance() async {
    if (_disposed) {
      return const <String>[];
    }
    try {
      final List<Object?>? raw =
          await _channel.invokeListMethod<Object?>('guidance');
      if (raw == null) {
        return const <String>[];
      }
      return <String>[
        for (final Object? item in raw)
          if (item is String) item,
      ];
    } on PlatformException {
      return const <String>[];
    } on MissingPluginException {
      return const <String>[];
    }
  }

  @override
  Future<void> demo() async {
    if (_disposed) {
      return;
    }
    try {
      await _channel.invokeMethod<void>('demo');
    } on PlatformException {
      // 演示失败不影响任何真实状态。
    } on MissingPluginException {
      // 忽略。
    }
  }

  @override
  Future<void> setEnabled(bool enabled) async {
    if (_disposed) {
      return;
    }
    try {
      await _channel.invokeMethod<void>('setEnabled', enabled);
    } on PlatformException {
      // 忽略。
    } on MissingPluginException {
      // 忽略。
    }
  }

  @override
  Future<void> dispose() async {
    _disposed = true;
  }
}
