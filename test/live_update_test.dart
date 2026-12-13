// EXECUTION STATUS: NOT EXECUTED.
//
// 本工作树没有 Flutter SDK（flutter/dart 均不可用），因此以下用例只做静态编写，
// 未运行、未取得 RED/GREEN。可在具备 SDK 的机器上执行：
//
//   flutter test test/live_update_test.dart
//
// 覆盖的是"流体云只是附加显示"这条契约：实时活动端口的任何失败都不得影响
// 媒体会话的 update/stop，也不得把异常抛进播放链路。

import 'package:flutter/services.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:rhine_music_database/basic/basic_media_session.dart';
import 'package:rhine_music_database/basic/platform_playback.dart';
import 'package:rhine_music_database/platform/live_update.dart';
import 'package:rhine_music_database/platform/media_session.dart';

class _FakeMediaPort implements MediaSessionPort {
  final List<MediaSessionState> updates = <MediaSessionState>[];
  int stops = 0;
  bool disposed = false;

  @override
  Future<bool> ensureStarted() async => true;

  @override
  Future<void> update(MediaSessionState state) async {
    updates.add(state);
  }

  @override
  Future<void> stop() async {
    stops += 1;
  }

  @override
  Stream<String> get actions => const Stream<String>.empty();

  @override
  Future<String?> cacheDirectory() async => '/cache';

  @override
  Future<void> dispose() async {
    disposed = true;
  }
}

class _FakeLiveUpdate implements LiveUpdatePort {
  final List<LiveUpdateState> syncs = <LiveUpdateState>[];
  int stops = 0;
  int disposals = 0;
  bool failSync = false;

  @override
  Future<Map<String, Object?>> capabilities() async =>
      const <String, Object?>{'supported': true};

  @override
  Future<void> sync(LiveUpdateState state) async {
    if (failSync) {
      throw PlatformException(code: 'boom');
    }
    syncs.add(state);
  }

  @override
  Future<void> stop() async {
    stops += 1;
  }

  @override
  Future<List<String>> guidance() async => const <String>[];

  @override
  Future<void> demo() async {}

  @override
  Future<void> setEnabled(bool enabled) async {}

  @override
  Future<void> dispose() async {
    disposals += 1;
  }
}

class _NoCommands implements BasicMediaSessionCommands {
  @override
  Future<void> play() async {}

  @override
  Future<void> pause() async {}

  @override
  Future<void> next() async {}

  @override
  Future<void> previous() async {}

  @override
  Future<void> seekToFraction(double fraction) async {}
}

const BasicMediaIdentity _identity = BasicMediaIdentity(
  id: 'song-1',
  title: '莱茵',
  artist: '塞壬唱片',
  album: 'OST',
  coverFilePath: '/cache/cover.jpg',
);

BasicAudioState _audio({bool playing = true, double positionMs = 1000}) {
  return BasicAudioState(
    playing: playing,
    positionMs: positionMs,
    durationMs: 200000,
    generation: 1,
  );
}

void main() {
  TestWidgetsFlutterBinding.ensureInitialized();

  group('LiveUpdateState', () {
    test('serializes the same keys the Kotlin channel reads', () {
      const LiveUpdateState state = LiveUpdateState(
        playing: true,
        positionMs: 1000,
        durationMs: 200000,
        title: 'T',
        artist: 'A',
        album: 'B',
        lyricsOffsetMs: -250,
        lyrics: <LiveUpdateLyric>[
          LiveUpdateLyric(startMs: 0, text: '零'),
          LiveUpdateLyric(startMs: 1500, text: '一'),
        ],
      );

      expect(state.toMap(), <String, Object?>{
        'playing': true,
        'positionMs': 1000,
        'durationMs': 200000,
        'title': 'T',
        'artist': 'A',
        'album': 'B',
        'lyricsOffsetMs': -250,
        'lyrics': <Map<String, Object?>>[
          <String, Object?>{'startMs': 0, 'text': '零'},
          <String, Object?>{'startMs': 1500, 'text': '一'},
        ],
      });
    });

    test('rejects negative position and duration in debug mode', () {
      expect(
        () => LiveUpdateState(playing: false, positionMs: -1, durationMs: 0),
        throwsAssertionError,
      );
    });
  });

  group('MethodChannelLiveUpdate', () {
    const MethodChannel channel = MethodChannel(liveUpdateMethodChannelName);
    late List<MethodCall> calls;

    setUp(() {
      calls = <MethodCall>[];
      TestDefaultBinaryMessengerBinding.instance.defaultBinaryMessenger
          .setMockMethodCallHandler(channel, (MethodCall call) async {
        calls.add(call);
        if (call.method == 'capabilities') {
          return <String, Object?>{'supported': true, 'apiLevel': 37};
        }
        if (call.method == 'guidance') {
          return <String>['第一步'];
        }
        return null;
      });
    });

    tearDown(() {
      TestDefaultBinaryMessengerBinding.instance.defaultBinaryMessenger
          .setMockMethodCallHandler(channel, null);
    });

    test('forwards sync with the serialized state', () async {
      final MethodChannelLiveUpdate port = MethodChannelLiveUpdate();
      await port.sync(
        const LiveUpdateState(
          playing: true,
          positionMs: 5,
          durationMs: 10,
          title: 'T',
        ),
      );
      expect(calls.single.method, 'sync');
      expect((calls.single.arguments as Map<Object?, Object?>)['title'], 'T');
    });

    test('capabilities and guidance decode typed maps and lists', () async {
      final MethodChannelLiveUpdate port = MethodChannelLiveUpdate();
      expect((await port.capabilities())['apiLevel'], 37);
      expect(await port.guidance(), <String>['第一步']);
    });

    test('swallows platform errors so playback never sees them', () async {
      TestDefaultBinaryMessengerBinding.instance.defaultBinaryMessenger
          .setMockMethodCallHandler(channel, (MethodCall call) async {
        throw PlatformException(code: 'unavailable');
      });
      final MethodChannelLiveUpdate port = MethodChannelLiveUpdate();
      await expectLater(
        port.sync(const LiveUpdateState(
          playing: false,
          positionMs: 0,
          durationMs: 0,
        )),
        completes,
      );
      expect(await port.capabilities(), isEmpty);
    });
  });

  group('BasicMediaSessionAdapter live update', () {
    test('mirrors every published media state to the live update port', () async {
      final _FakeMediaPort media = _FakeMediaPort();
      final _FakeLiveUpdate live = _FakeLiveUpdate();
      final BasicMediaSessionAdapter adapter = BasicMediaSessionAdapter(
        port: media,
        commands: _NoCommands(),
        liveUpdate: live,
      );

      await adapter.sync(identity: _identity, audio: _audio());

      expect(media.updates, hasLength(1));
      expect(live.syncs, hasLength(1));
      expect(live.syncs.single.title, '莱茵');
      expect(live.syncs.single.playing, isTrue);
    });

    test('attaches the lyric timeline once and dedupes identical timelines', () async {
      final _FakeMediaPort media = _FakeMediaPort();
      final _FakeLiveUpdate live = _FakeLiveUpdate();
      final BasicMediaSessionAdapter adapter = BasicMediaSessionAdapter(
        port: media,
        commands: _NoCommands(),
        liveUpdate: live,
      );
      await adapter.sync(identity: _identity, audio: _audio());

      const List<LiveUpdateLyric> lines = <LiveUpdateLyric>[
        LiveUpdateLyric(startMs: 0, text: '第一行'),
        LiveUpdateLyric(startMs: 4000, text: '第二行'),
      ];
      adapter.setLyrics(lines, offsetMs: 120);
      final int afterFirst = live.syncs.length;
      expect(afterFirst, 2);
      expect(live.syncs.last.lyrics, lines);
      expect(live.syncs.last.lyricsOffsetMs, 120);

      // 同一个时间轴 + 同一个偏移：不产生第二次跨进程调用。
      adapter.setLyrics(lines, offsetMs: 120);
      expect(live.syncs.length, afterFirst);
    });

    test('stop clears the live update notification too', () async {
      final _FakeMediaPort media = _FakeMediaPort();
      final _FakeLiveUpdate live = _FakeLiveUpdate();
      final BasicMediaSessionAdapter adapter = BasicMediaSessionAdapter(
        port: media,
        commands: _NoCommands(),
        liveUpdate: live,
      );
      await adapter.sync(identity: _identity, audio: _audio());
      await adapter.stop();
      expect(media.stops, 1);
      expect(live.stops, 1);
    });

    test('a live update failure never blocks the media session', () async {
      final _FakeMediaPort media = _FakeMediaPort();
      final _FakeLiveUpdate live = _FakeLiveUpdate()..failSync = true;
      final BasicMediaSessionAdapter adapter = BasicMediaSessionAdapter(
        port: media,
        commands: _NoCommands(),
        liveUpdate: live,
      );
      await adapter.sync(identity: _identity, audio: _audio());
      expect(media.updates, hasLength(1));
      expect(live.syncs, isEmpty);
    });
  });
}
