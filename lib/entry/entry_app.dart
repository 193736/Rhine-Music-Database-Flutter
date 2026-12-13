// [file] entry_app.dart - 区块索引: [mode-launcher]
import 'dart:async';

import 'package:flutter/material.dart';
import 'package:flutter/services.dart';

import '../core/mode/mode_store.dart';
import '../core/mode/mode_settings_controller.dart';
import '../data/settings/live_update_preference.dart';
import '../platform/live_update.dart';

// [mode-launcher] ModeLauncher
abstract interface class ModeLauncher {
  Future<void> start(RhineMode mode);

  Future<void> exit();
}

class MethodChannelModeLauncher implements ModeLauncher {
  const MethodChannelModeLauncher([
    this.channel = const MethodChannel('rhine.music/launch'),
  ]);

  final MethodChannel channel;

  @override
  Future<void> start(RhineMode mode) async {
    await channel.invokeMethod<void>('start', mode.name);
  }

  @override
  Future<void> exit() async {
    await channel.invokeMethod<void>('exit');
  }
}

/// Flutter is the only launch surface. Once a mode is chosen, Lite stays in
/// Flutter while Full hands the process to the native Qt Activity.
class EntryApp extends StatefulWidget {
  const EntryApp({
    super.key,
    this.store = const AndroidModeStore(),
    this.launcher = const MethodChannelModeLauncher(),
  });

  final ModeStore store;
  final ModeLauncher launcher;

  @override
  State<EntryApp> createState() => _EntryAppState();
}

enum _EntryStage { loading, choose, invalid, launching, error }

class _EntryAppState extends State<EntryApp> {
  _EntryStage _stage = _EntryStage.loading;
  RhineMode? _launchingMode;
  String _error = '';
  bool _busy = false;

  @override
  void initState() {
    super.initState();
    unawaited(_restore());
  }

  Future<void> _restore() async {
    if (_busy) return;
    _busy = true;
    _stage = _EntryStage.loading;
    if (mounted) setState(() {});
    try {
      final ModeSelection selection = await widget.store.read();
      if (!mounted) return;
      switch (selection) {
        case ModeSelection.missing:
          _stage = _EntryStage.choose;
        case ModeSelection.invalid:
          _stage = _EntryStage.invalid;
        case ModeSelection.full:
          await _start(RhineMode.full);
        case ModeSelection.lite:
          await _start(RhineMode.lite);
      }
    } on Object catch (error) {
      if (!mounted) return;
      _error = '无法读取使用模式：$error';
      _stage = _EntryStage.error;
    } finally {
      _busy = false;
      if (mounted) setState(() {});
    }
  }

  Future<void> _start(RhineMode mode) async {
    if (_busy && _launchingMode != null) return;
    _busy = true;
    _launchingMode = mode;
    if (mounted) {
      setState(() {
        _stage = _EntryStage.launching;
        _error = '';
      });
    }
    try {
      // 流体云开关是 Flutter 侧独享的偏好（不在 panel/ 冻结契约里），而 FullMode 的
      // 播放发生在 Qt Activity 里、没有 Flutter 界面可读它。所以每次启动任一模式前
      // 先把值推给原生一次：推不进去也不影响进入模式（原生默认开启）。
      await _applyLiveUpdatePreference();
      await widget.launcher.start(mode);
    } on Object catch (error) {
      if (!mounted) return;
      _error = '无法启动${modeLabel(mode)}：$error';
      _stage = _EntryStage.error;
      _launchingMode = null;
      _busy = false;
      setState(() {});
    }
  }

  Future<void> _applyLiveUpdatePreference() async {
    try {
      final bool enabled = await LiveUpdatePreference().read();
      await MethodChannelLiveUpdate().setEnabled(enabled);
    } on Object {
      // 读盘/通道失败都按"保持原生默认"处理，绝不阻断进入应用。
    }
  }

  Future<void> _exit() async {
    try {
      await widget.launcher.exit();
    } on Object {
      // The native side is the authority for process exit. A failed request
      // leaves the gate visible instead of pretending the app closed.
    }
  }

  @override
  Widget build(BuildContext context) {
    return MaterialApp(
      debugShowCheckedModeBanner: false,
      theme: ThemeData(
        brightness: Brightness.dark,
        scaffoldBackgroundColor: const Color(0xFF101914),
        colorScheme: const ColorScheme.dark(
          primary: Color(0xFFC79B39),
          surface: Color(0xFF202A23),
        ),
        textTheme: const TextTheme(
          headlineSmall: TextStyle(
            color: Color(0xFFECEEE2),
            fontWeight: FontWeight.w700,
          ),
          bodyMedium: TextStyle(color: Color(0xFFA1AD99), height: 1.5),
        ),
      ),
      home: Scaffold(
        body: SafeArea(
          child: Center(
            child: ConstrainedBox(
              constraints: const BoxConstraints(maxWidth: 560),
              child: Padding(
                padding: const EdgeInsets.all(28),
                child: _content(),
              ),
            ),
          ),
        ),
      ),
    );
  }

  Widget _content() {
    return switch (_stage) {
      _EntryStage.loading => _loading('正在读取使用模式…'),
      _EntryStage.choose => _modeChoices(),
      _EntryStage.invalid => _failure('已保存的使用模式无效。', retry: true),
      _EntryStage.launching => _loading('正在启动${modeLabel(_launchingMode ?? RhineMode.lite)}…'),
      _EntryStage.error => _failure(_error, retry: true),
    };
  }

  Widget _loading(String label) {
    return Semantics(
      liveRegion: true,
      child: Column(
        mainAxisSize: MainAxisSize.min,
        children: <Widget>[
          const LinearProgressIndicator(minHeight: 3),
          const SizedBox(height: 20),
          Text(label, key: const Key('entry-status')),
        ],
      ),
    );
  }

  Widget _modeChoices() {
    return Column(
      mainAxisSize: MainAxisSize.min,
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: <Widget>[
        Text('选择使用模式', style: Theme.of(context).textTheme.headlineSmall),
        const SizedBox(height: 12),
        const Text(
          '驻派模式与其他平台相似，处理器建议：骁龙 8 Elite 及以上\n'
          '行动模式针对音频链路增强，不提供 3D 界面',
        ),
        const SizedBox(height: 24),
        FilledButton(
          key: const Key('entry-full'),
          onPressed: () => unawaited(_start(RhineMode.full)),
          child: const Text('驻派模式'),
        ),
        const SizedBox(height: 12),
        OutlinedButton(
          key: const Key('entry-lite'),
          onPressed: () => unawaited(_start(RhineMode.lite)),
          child: const Text('行动模式'),
        ),
        const SizedBox(height: 8),
        TextButton(
          key: const Key('entry-exit'),
          onPressed: () => unawaited(_exit()),
          child: const Text('退出'),
        ),
      ],
    );
  }

  Widget _failure(String message, {required bool retry}) {
    return Column(
      mainAxisSize: MainAxisSize.min,
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: <Widget>[
        Text('无法进入应用', style: Theme.of(context).textTheme.headlineSmall),
        const SizedBox(height: 12),
        Text(message, key: const Key('entry-error')),
        const SizedBox(height: 24),
        if (retry)
          FilledButton(
            key: const Key('entry-retry'),
            onPressed: () => unawaited(_restore()),
            child: const Text('重试'),
          ),
        const SizedBox(height: 8),
        TextButton(
          key: const Key('entry-exit'),
          onPressed: () => unawaited(_exit()),
          child: const Text('退出'),
        ),
      ],
    );
  }
}
