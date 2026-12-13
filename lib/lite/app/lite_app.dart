// [file] lite_app.dart - 区块索引: [app] [boot] [refresh] [pages] [details]
import 'dart:async';
import 'dart:convert';

import 'package:flutter/foundation.dart' show ValueListenable, kDebugMode;
import 'package:flutter/material.dart';

import '../../basic/basic_art_cache.dart';
import '../../basic/basic_index_worker.dart';
import '../../basic/basic_models.dart';
import '../../basic/basic_player_preferences.dart';
import '../../basic/siren_controller.dart';
import '../../data/settings/basic_settings_port.dart';
import '../../data/storage/preference_store.dart';
import '../../domain/account/login_controller.dart';
import '../../domain/collection/local_collection_store.dart';
import '../../domain/mv/mv_controller.dart';
import '../../domain/search/catalog_search.dart';
import '../../platform/live_update.dart';
import '../../platform/media_session.dart';
import '../../plugin/plugin_manager.dart';
import '../../domain/comments/comment_controller.dart';
import '../../plugin/plugin_models.dart';
import '../../platform/capability_matrix.dart';
import '../../provider/platform_switcher.dart';
import '../../provider/plugin_bridge.dart';
import '../../provider/plugin_gateway.dart';
import '../../provider/provider_assets.dart';
import '../../provider/provider_descriptor.dart';
import '../../provider/provider_gateway.dart';
import '../../provider/provider_registry.dart';
import '../../provider/provider_service.dart';
import '../navigation/lite_navigation.dart';
import '../audio/lite_audio_link.dart';
import '../audio/lite_audio_ports.dart';
import '../audio/pages/lite_audio_settings_page.dart';
import '../audio/flick/lite_flick_audio_port.dart';
import '../audio/flick/lite_flick_dsp_port.dart';
import '../debug/lite_perf.dart';
import '../pages/lite_account_page.dart';
import '../pages/lite_comments_page.dart';
import '../pages/lite_discover_page.dart';
import '../pages/lite_library_page.dart';
import '../pages/lite_player_page.dart';
import '../pages/lite_plugins_page.dart';
import '../pages/lite_search_page.dart';
import '../pages/lite_settings_page.dart';
import '../widgets/lite_controls.dart';
import '../widgets/lite_detail_dismiss.dart';
import '../widgets/lite_detail_flight.dart';
import '../widgets/lite_display_scale.dart';
import '../widgets/lite_frosted.dart';
import '../widgets/lite_media_row.dart';
import '../widgets/lite_player_bar.dart';
import 'lite_shell.dart';
import 'lite_theme.dart';

// [app] Lite 独立装配；仅共享业务类型与持久化端口。
class LiteApp extends StatefulWidget {
  const LiteApp({super.key, this.pluginManager});

  final PluginManager? pluginManager;

  @override
  State<LiteApp> createState() => _LiteAppState();
}

class _LiteAppState extends State<LiteApp> {
  final LiteNavigation _navigation = LiteNavigation('archive');

  /// [flight] 播放条注册的实时捕获函数：详情退场时按当前播放曲目重新捕获
  /// 条子现状，切歌后退场副本改飞当前这首（见 LiteDetailFlight.liveSource）。
  LiteFlightSource? Function(SirenSong)? _captureFlightFromBar;

  final BasicSettingsPort _port = SharedPreferencesBasicSettingsPort();
  late final PluginManager _plugins =
      widget.pluginManager ?? PluginManager(reloadRuntime: _bridge.restart);
  final PluginBridgeClient _bridge = PluginBridgeClient();
  late final LiteFlickDspPort _flickDsp = LiteFlickDspPort();
  late final LiteFlickAudioPort _audio = LiteFlickAudioPort(
    beforePlay: _flickDsp.applyStaged,
  );
  late final LiteAudioLink _audioLink = LiteAudioLink(
    audio: _audio,
    storage: _port,
    dsp: _flickDsp,
    uac2: MethodChannelLiteUac2(),
  );
  late final BasicPlayerPreferences _preferences = BasicPlayerPreferences(
    _port,
  );
  late final CatalogSearchHistory _history = CatalogSearchHistory(
    PreferenceStore(port: BasicPanelPreferencePort(_port)),
  );
  late final LocalCollectionStore _collections = LocalCollectionStore(
    port: BasicPanelPreferencePort(_port, qualified: false),
  );
  late final BasicController _controller = BasicController(
    audio: _audio,
    collectionStore: _collections,
    collections: _collections,
    preferences: _preferences,
    mediaSessionPort: MethodChannelMediaSession(),
    // 流体云 / 实时活动：同一份在播状态另发一条进度型常驻通知（Android 16+ 才真正显示）。
    liveUpdatePort: MethodChannelLiveUpdate(),
    indexPool: BasicLibraryIndexPool(),
    // [perf] 播放 tick 的 10Hz 进度只走窄通道（playbackPosition/lyricLineIndex），
    // 不再 notifyListeners 全树重建；列表滚动不再被播放进度拍打断。
    narrowProgressNotify: true,
  );
  late final LiteSettingsController _settings = LiteSettingsController(
    port: _port,
    controller: _controller,
    playerPreferences: _preferences,
  );

  ProviderService? _service;
  LoginController? _login;
  MvController? _mv;
  CommentController? _comments;

  /// [comments] 评论页重建信号：CommentController 不是 Listenable，其
  /// onChanged 递增本计数，页面用 ListenableBuilder 监听。
  final ValueNotifier<int> _commentsRevision = ValueNotifier<int>(0);
  final ValueNotifier<MvState> _mvState = ValueNotifier<MvState>(
    const MvState(),
  );
  String _accountId = '';
  bool get _restoring => _login?.restoring ?? false;
  bool _dark = false;
  bool _ready = false;
  bool _closing = false;
  Object? _error;
  String? _installedSignature;
  int _registryGeneration = 0;
  int _detailGeneration = 0;
  int _discoverResetGeneration = 0;
  int? _libraryEntryLane;

  ProviderDescriptor? get _descriptor => _service?.current;

  @override
  void initState() {
    super.initState();
    // [perf] 多页封面需要稳定的内存预算，避免默认缓存频繁逐出后重新解码。
    PaintingBinding.instance.imageCache
      ..maximumSize = 300
      ..maximumSizeBytes = 64 << 20;
    if (kDebugMode) LitePerfMonitor.install();
    _controller.addListener(_themeChanged);
    _controller.addListener(_barVisibleChanged);
    _settings.addListener(_settingsChanged);
    _plugins.addListener(_pluginsChanged);
    unawaited(_start());
  }

  /// 播放条是否真的占着高度（队列非空）；底部导航跟它连成一面时用。
  final ValueNotifier<bool> _playerBarVisible = ValueNotifier<bool>(false);

  void _barVisibleChanged() {
    final bool visible = _controller.state.queue.isNotEmpty;
    if (_playerBarVisible.value != visible) _playerBarVisible.value = visible;
  }

  void _themeChanged() {
    if (_dark != _controller.dark) setState(() => _dark = _controller.dark);
  }

  void _settingsChanged() {
    if (mounted) setState(() {});
  }

  Future<void> _start() async {
    if (kDebugMode) LitePerfMonitor.count('lite_app_start');
    try {
      await _settings.load();
      if (kDebugMode) LitePerfMonitor.event('settings_loaded');
      if (!mounted) return;
      await _plugins.initialize();
      if (kDebugMode) LitePerfMonitor.event('plugins_initialized');
      if (!mounted) return;
      final List<InstalledPlugin> installed = _plugins.installed;
      _installedSignature = _signature(installed);
      await _refreshRegistry(installed);
      if (kDebugMode) LitePerfMonitor.event('registry_ready');
      if (!mounted) return;
      setState(() => _ready = true);
      await _controller.boot();
      if (kDebugMode) LitePerfMonitor.event('controller_booted');
      if (!mounted || _closing) return;
      // Rust/Oboe startup can take several hundred milliseconds. Run it only
      // after the initial settings, plugin registry, and controller boot have
      // completed, so first-use navigation and artwork stay off that critical
      // path.
      unawaited(_audioLink.load());
    } on Object catch (error) {
      if (kDebugMode) {
        LitePerfMonitor.event('start_error', <String, Object?>{'error': error});
      }
      if (mounted && !_closing) setState(() => _error = error);
    }
  }

  void _pluginsChanged() {
    if (!_ready || !_plugins.initialized || _closing) return;
    final List<InstalledPlugin> installed = _plugins.installed;
    final String signature = _signature(installed);
    if (signature == _installedSignature) return;
    _installedSignature = signature;
    unawaited(_refreshRegistry(installed));
  }

  String _signature(List<InstalledPlugin> installed) => jsonEncode([
    for (final InstalledPlugin item in installed)
      [item.id, item.enabled, item.manifest.raw],
  ]);

  Future<void> _refreshRegistry(List<InstalledPlugin> installed) async {
    if (kDebugMode) LitePerfMonitor.count('registry_refresh');
    final int generation = ++_registryGeneration;
    final ProviderRegistry registry = await ProviderAssetLoader().load(
      // [capability] Android 不提供本地音乐入口。
      excludedBuiltins: CapabilityMatrix.defaultAndroid.localMusic
          ? const <String>{}
          : const <String>{'local'},
      userManifests: [
        for (final item in installed)
          if (item.enabled) item.manifest.raw,
      ],
      disabled: {
        for (final item in installed)
          if (!item.enabled) item.id,
      },
    );
    if (!mounted || _closing || generation != _registryGeneration) return;
    final String saved = _preferences.read(
      PlatformSwitcher.providerPreferenceKey,
    );
    final String target = registry.contains(saved)
        ? saved
        : registry.defaultId ?? '';
    final String? previous = _descriptor?.id;
    // [plugins] 首轮扫描完成后再判定持久化插件配置。
    if (_plugins.initialized &&
        saved.isNotEmpty &&
        target.isNotEmpty &&
        target != saved) {
      _preferences.write(PlatformSwitcher.providerPreferenceKey, target);
    }
    final ProviderService next = ProviderService(
      registry: registry,
      initialProvider: target,
      gatewayFactory: _createGateway,
    );
    if (previous != null && previous != next.current?.id) {
      await _controller.pause();
      if (!mounted || _closing || generation != _registryGeneration) return;
      _controller.clearUpcoming();
    }
    _installProvider(
      next,
      reset: previous != null && previous != next.current?.id,
    );
  }

  ProviderGateway _createGateway(ProviderDescriptor descriptor, {String? variant}) {
    if (!descriptor.userInstalled) {
      return UnavailableProviderGateway(descriptor, reason: '当前来源不支持该功能');
    }
    return PluginGateway.withPreferences(
      descriptor: descriptor,
      bridge: _bridge,
      read: _preferences.read,
      write: _preferences.write,
      variant: variant,
    );
  }

  void _installProvider(ProviderService service, {required bool reset}) {
    if (kDebugMode) {
      LitePerfMonitor.event('provider_install', <String, Object?>{
        'provider': service.current?.id ?? '',
        'reset': reset,
      });
    }
    _closeLogin();
    if (_service case final ProviderService previous) {
      if (previous.gateway case final PluginGateway gateway) gateway.deactivate();
    }
    _mv?.close();
    _comments?.close();
    _service = service;
    final ProviderDescriptor? descriptor = service.current;
    if (reset) {
      ++_detailGeneration;
      _libraryEntryLane = null;
      _controller.resetForProviderSwitch(
        descriptor?.columns ?? basicSirenColumns,
      );
      unawaited(_controller.setQuery(''));
      _navigation.selectTab(LiteTab.settings);
    }
    final String storedQuality = _settings.quality;
    _controller.attachRemoteSearch(
      descriptor?.userInstalled == true ? service.gateway : null,
      providerId: descriptor?.id ?? '',
      providerName: descriptor?.nameForVariant(_variantFor(service)) ?? '',
      columns: descriptor?.columns ?? basicSirenColumns,
      quality:
          descriptor?.qualityOptions.any(
                (option) => option['id'] == storedQuality,
              ) ==
              true
          ? storedQuality
          : descriptor?.qualityDefault ?? '',
    );
    final MvController mv = MvController(
      preferences: _preferences,
      onChanged: (MvState state) => _mvState.value = state,
    );
    _mv = mv;
    // [comments] 评论走同一 gateway；capability 不支持时由 load() 落 failed
    // 状态串（「当前来源不支持评论」），不在装配层拦截。
    _comments = CommentController(
      gateway: service.gateway,
      onChanged: () => _commentsRevision.value++,
    );
    unawaited(
      mv.attach(
        service.gateway,
        providerSupportsMv:
            _service?.currentSupported == true &&
            descriptor?.capability('mv', fallback: false) == true &&
            descriptor?.operation('mv', fallback: false) == true,
        providerSupportsMvVersions:
            descriptor?.operation('mvVersions', fallback: false) == true,
      ),
    );
    if (descriptor?.capability('login', fallback: false) == true ||
        descriptor?.capability('account', fallback: false) == true) {
      final LoginController login = LoginController(preferences: _preferences);
      _login = login;
      login.addListener(_loginChanged);
      unawaited(login.open(descriptor!, service.gateway, variant: _variantFor(service)));
    }
    if (mounted) setState(() {});
  }

  void _loginChanged() {
    final LoginController? login = _login;
    if (!mounted || _closing || login == null) return;
    final String id = login.state.accountId;
    if (id != _accountId) {
      _accountId = id;
      if (id.isNotEmpty) unawaited(_refreshPersonal(login, id));
    }
    setState(() {});
  }

  Future<void> _refreshPersonal(LoginController login, String id) async {
    bool active() =>
        mounted && identical(login, _login) && login.state.accountId == id;
    if (!active()) return;
    await _controller.refreshServerLiked(uid: id);
    if (!active()) return;
    await _controller.refreshServerPlaylists(uid: id);
    if (!active()) return;
    await _controller.refreshServerAlbums(uid: id);
  }

  Future<void> _refreshLibrary() async {
    if (kDebugMode) {
      LitePerfMonitor.event('refresh_library', <String, Object?>{
        'lane': _controller.state.selectedLane,
        'remote': _controller.remoteSearchActive,
      });
    }
    if (!_controller.remoteSearchActive) {
      await _controller.retry();
      return;
    }
    final int lane = _controller.state.selectedLane;
    switch (lane) {
      case 0:
        await _controller.setQuery(_controller.state.query);
      case 1:
        await _controller.refreshServerLiked(uid: _accountId);
      case 2 || 3:
        await _controller.refreshServerPlaylists(uid: _accountId);
      case 4:
        await _controller.refreshServerAlbums(uid: _accountId);
      default:
        await _controller.retry();
    }
  }

  Future<void> _refreshSearch() => kDebugMode
      ? LitePerfMonitor.measure(
          'search_refresh',
          () => _controller.setQuery(_controller.state.query),
        )
      : _controller.setQuery(_controller.state.query);

  Future<void> _refreshSettings() => kDebugMode
      ? LitePerfMonitor.measure('settings_refresh', _settings.load)
      : _settings.load();

  Future<void> _refreshAccount() async {
    if (kDebugMode) LitePerfMonitor.count('account_refresh');
    final LoginController? login = _login;
    final String id = _accountId;
    if (login != null && id.isNotEmpty) {
      await _refreshPersonal(login, id);
    }
  }

  Future<void> _logout() async {
    final LoginController? login = _login;
    if (login == null) return;
    await login.logout();
    if (!mounted || !identical(login, _login)) return;
    await _controller.pause();
    if (mounted && identical(login, _login)) _controller.logoutAccount();
  }

  void _closeLogin() {
    _login?.removeListener(_loginChanged);
    _login?.close();
    _login = null;
    _accountId = '';
  }

  String _variantFor(ProviderService? service) =>
      switch (service?.gateway) {
        PluginGateway(:final variant) => variant,
        _ => '',
      };

  Future<void> _chooseProvider(BuildContext context) async {
    final ProviderService? service = _service;
    if (service == null) return;
    final String? target = await showLiteDialog<String>(
      context: context,
      title: '切换平台',
      child: Column(
        mainAxisSize: MainAxisSize.min,
        crossAxisAlignment: CrossAxisAlignment.stretch,
        children: <Widget>[
          for (final String id in service.ids)
            if (service.registry.descriptor(id)
                case final ProviderDescriptor provider)
              Padding(
                padding: const EdgeInsets.only(bottom: 8),
                child: LiteChoiceBox(
                  label: provider.name,
                  selected: id == service.currentId,
                  onTap: () => Navigator.pop(context, id),
                ),
              ),
        ],
      ),
      actions: const <LiteDialogAction<String>>[
        LiteDialogAction<String>('取消', ''),
      ],
    );
    if (!context.mounted || !identical(service, _service) || target == null) return;
    final ProviderDescriptor? provider = service.registry.descriptor(target);
    if (provider == null) return;
    String variant = '';
    if (provider.variants.isNotEmpty) {
      final String preferred = target == service.currentId
          ? _variantFor(service)
          : provider.resolveVariant(_preferences.read(provider.variantPreferenceKey));
      final String? selected = await showLiteDialog<String>(
        context: context,
        title: provider.name,
        child: Column(
          mainAxisSize: MainAxisSize.min,
          crossAxisAlignment: CrossAxisAlignment.stretch,
          children: [
            for (final option in provider.variants)
              Padding(
                padding: const EdgeInsets.only(bottom: 8),
                child: LiteChoiceBox(
                  label: '${option['label'] ?? option['id']}',
                  selected: option['id'] == preferred,
                  onTap: () => Navigator.pop(context, option['id']),
                ),
              ),
          ],
        ),
        actions: const [LiteDialogAction<String>('取消', '')],
      );
      if (!mounted || !identical(service, _service) || selected == null || selected.isEmpty) return;
      variant = selected;
    }
    if (target == service.currentId && variant == _variantFor(service)) return;
    await _controller.pause();
    if (!mounted || !identical(service, _service)) return;
    if (provider.variantPreferenceKey.isNotEmpty && variant.isNotEmpty) {
      _preferences.write(provider.variantPreferenceKey, variant);
    }
    final ProviderService next = ProviderService(
      registry: service.registry,
      initialProvider: target,
      gatewayFactory: (descriptor) => _createGateway(
        descriptor,
        variant: descriptor.id == target ? variant : null,
      ),
    );
    _controller.clearUpcoming();
    _preferences.write(PlatformSwitcher.providerPreferenceKey, target);
    _installProvider(next, reset: true);
  }

  // [row] 点歌曲行直接起播；点到的就是当前这首时改为进详情页，不打断播放。
  void _playSong(SirenSong song) {
    // 判定必须用 playingTrack（真正的播放身份）：打开歌单/专辑/歌手目录会
    // 把 state.song 预选为第一首（只选中不播），拿它比较会让列表刷新/加载
    // 后的第一条单击被误判成「点的是当前这首」而直接进详情页、不起播。
    final SirenSong? current = _controller.state.playingTrack;
    if (kDebugMode) {
      LitePerfMonitor.event('play_song', <String, Object?>{
        'id': song.id,
        'current': current?.id ?? '-',
      });
    }
    if (song.id.isNotEmpty && current != null && current.id == song.id) {
      _openSong(song);
      return;
    }
    unawaited(_controller.openSong(song));
  }

  void _togglePlayWithFade() {
    if (_controller.state.playing) {
      unawaited(_audioLink.manualPause());
      return;
    }
    unawaited(_audioLink.manualResume());
  }

  void _openSong(SirenSong song) {
    if (kDebugMode) {
      LitePerfMonitor.event('open_song', <String, Object?>{'id': song.id});
    }
    // [slide] 行入口不是从播放条展开进来的：详情从屏幕底部推入，返回时沿
    // 原路径推回。下拉退出仍复用同一套跟手位移（[LiteDetailSlide]）。
    _navigation.openDetail(
      LiteDetailSlide(
        key: ValueKey<String>('detail:song:${song.id}'),
        closeEpoch: _navigation.slideCloseEpoch,
        onClosed: _navigation.finishSlideClose,
        child: LiteSongPage(
          controller: _controller,
          song: song,
          audioLink: _audioLink,
          onOpenQueue: _openQueue,
          onOpenComments: _openComments,
          onOpenAudioSettings: _openAudioSettings,
          onTogglePlay: _togglePlayWithFade,
        ),
      ),
    );
    unawaited(_controller.autoplayDetailIfEnabled(song));
  }

  /// 播放条点进来的曲目详情：**跟随当前播放曲目**——切歌/上下曲时页面整体
  /// 换曲（封面/标题/歌词/进度全跟）。点条目进来的（[_openSong]）保持固定曲。
  ///
  /// [flight] 非空 = 点击瞬间捕获到了入场起点（播放条/封面/标题/艺术家矩形），
  /// 用 [LiteDetailFlight] 做「条子展开铺满 + 共享元素飞行」的入场动画；
  /// null（捕获失败）回退普通打开，页面无差别。
  ///
  /// 下拉：flight 入口由 flight 自己接管（跟手倒放退场）；捕获失败的回退
  /// 入口保持普通详情（跟手下移退出）。两条路径都不再触发刷新。
  void _openFollowingSong(SirenSong initial, LiteFlightSource? flight) {
    if (kDebugMode) {
      LitePerfMonitor.event('open_song_follow', <String, Object?>{
        'id': initial.id,
        'flight': flight != null,
      });
    }
    final LiteSongFlightKeys? keys = flight == null
        ? null
        : LiteSongFlightKeys();
    final Widget page = LiteSongPage(
      controller: _controller,
      song: initial,
      followPlaying: true,
      audioLink: _audioLink,
      flightKeys: keys,
      onOpenQueue: _openQueue,
      onOpenComments: _openComments,
      onOpenAudioSettings: _openAudioSettings,
      onTogglePlay: _togglePlayWithFade,
    );
    _navigation.openDetail(
      flight == null
          ? LiteDetailDismiss(
              key: const ValueKey<String>('detail:song:follow'),
              onDismiss: _navigation.back,
              child: page,
            )
          : LiteDetailFlight(
              key: const ValueKey<String>('detail:song:follow:flight'),
              source: flight,
              flightKeys: keys!,
              // [flight] 退场适配：back() 命中 flight 详情时导航递增关闭
              // 纪元，flight 从当前进度倒放（入场被打断=从中途反向）；倒放
              // 结束回调 finishFlightClose 真正摘层（t=0 时与底层完全重合，
              // 摘层无跳变）。
              closeEpoch: _navigation.flightCloseEpoch,
              onClosed: _navigation.finishFlightClose,
              // [dismiss] 下拉退场过阈值：交给 back()（置 flightClosing 并
              // 递增关闭纪元），flight 从拖到的进度接着倒放。
              onDismiss: _navigation.back,
              // [stale] 退场时按当前播放曲目重新捕获条子现状：切歌后退场
              // 副本改飞当前这首，旧封面不会在返回瞬间闪现，动画照常保留
              // （见 LiteDetailFlight.liveSource）。
              liveSource: () {
                final SirenSong? track = _controller.state.playingTrack;
                return track == null
                    ? null
                    : _captureFlightFromBar?.call(track);
              },
              child: page,
            ),
    );
  }

  void _openQueue() {
    _navigation.openDetail(
      LitePullToRefresh(
        name: 'queue',
        onRefresh: () async => _controller.resyncPreferences(),
        child: LiteQueuePage(controller: _controller),
      ),
    );
  }

  /// 高级音频设置页：设置页入口与播放详情工具栏共用一条路径。
  void _openAudioSettings() {
    _navigation.openDetail(LiteAudioSettingsPage(link: _audioLink));
  }

  /// 评论页：先复位（load 不清 replyState，避免上一首的回复串味）再读
  /// 首屏；无 provider 网关（_comments 未装配）时按钮无手势。
  void _openComments(SirenSong song) {
    final CommentController? comments = _comments;
    if (comments == null) {
      return;
    }
    comments.close();
    _navigation.openDetail(
      LitePullToRefresh(
        name: 'comments',
        onRefresh: () => comments.refresh(),
        child: LiteCommentsPage(
          comments: comments,
          rebuild: _commentsRevision,
          song: song,
        ),
      ),
    );
    unawaited(comments.load(trackId: song.id, trackLabel: song.title));
  }

  void _openResult(Map<String, Object?> row) {
    if (kDebugMode) {
      LitePerfMonitor.count('open_result:${row['kind'] ?? 'unknown'}');
    }
    final String kind = '${row['kind'] ?? 'song'}';
    if (kind == 'song' || kind == 'track') {
      if (_controller.resolveResultSong(row) case final SirenSong song) {
        _playSong(song);
      }
      return;
    }
    final String id = '${row['id'] ?? ''}'.trim();
    final String title = '${row['title'] ?? row['name'] ?? ''}'.trim();
    if (title.isEmpty || (id.isEmpty && kind != 'artist')) return;
    if (kind != 'album' && kind != 'playlist' && kind != 'artist') return;
    final int generation = ++_detailGeneration;
    final ValueNotifier<({List<SirenSong> songs, String message, bool loading})>
    data = ValueNotifier((songs: const [], message: '', loading: true));
    Future<void> refresh() {
      final int nextGeneration = ++_detailGeneration;
      data.value = (
        songs: data.value.songs,
        message: data.value.message,
        loading: true,
      );
      return _loadDirectory(row, kind, id, title, nextGeneration, data);
    }

    _navigation.openDetail(
      LitePullToRefresh(
        name: 'directory:$kind:$id',
        onRefresh: refresh,
        child: _LiteDirectoryPage(
          title: title,
          data: data,
          onSong: _playSong,
          artCache: _controller.artCache,
        ),
      ),
    );
    unawaited(_loadDirectory(row, kind, id, title, generation, data));
  }

  void _openLibraryItem(BasicListItem item) {
    _openResult(item.toResult());
  }

  Future<void> _loadDirectory(
    Map<String, Object?> row,
    String kind,
    String id,
    String title,
    int generation,
    ValueNotifier<({List<SirenSong> songs, String message, bool loading})> data,
  ) async {
    final Stopwatch? perf = kDebugMode ? (Stopwatch()..start()) : null;
    String message = '';
    try {
      final BasicLocalPlaylist playlist = BasicLocalPlaylist(
        id: id,
        title: title,
      );
      if (kind == 'artist') {
        await _controller.openArtistDirectory(
          title,
          artistId: id,
          preserveQuery: true,
        );
      } else if (_controller.remoteSearchActive) {
        message = await _controller.enterRemotePlaylist(
          playlist,
          kind: kind,
          cover: '${row['cover'] ?? ''}',
          preserveQuery: true,
        );
      } else if (kind == 'playlist') {
        message = await _controller.enterLocalPlaylist(
          playlist,
          preserveQuery: true,
        );
      } else {
        await _controller.enterAlbumColumn(
          SirenAlbum(
            id: id,
            name: title,
            artist: '${row['artist'] ?? ''}',
            cover: '${row['cover'] ?? ''}',
            songCount: 0,
            songs: const [],
          ),
          preserveQuery: true,
        );
      }
    } on Object {
      message = '无法读取曲目，请稍后重试';
    }
    if (!mounted || generation != _detailGeneration) return;
    final BasicDirectory? directory = _controller.state.directory;
    final bool matching =
        directory?.kind == kind &&
        (directory?.id == id ||
            (kind == 'artist' && directory?.title == title));
    data.value = (
      songs: matching ? directory!.songs : const [],
      message: message.isNotEmpty ? message : _controller.state.status,
      loading: false,
    );
    if (kDebugMode) {
      LitePerfMonitor.duration('directory_load', perf!.elapsed);
      LitePerfMonitor.event('directory_load', <String, Object?>{
        'kind': kind,
        'songs': data.value.songs.length,
        'empty': data.value.songs.isEmpty,
      });
    }
  }

  @override
  void dispose() {
    _closing = true;
    _plugins.removeListener(_pluginsChanged);
    // [plugins] 市场/安装事务可在离开页面后继续，生命周期由进程持有。
    _closeLogin();
    _mv?.close();
    _mvState.dispose();
    _comments?.close();
    _commentsRevision.dispose();
    _controller.removeListener(_themeChanged);
    _controller.removeListener(_barVisibleChanged);
    _controller.dispose();
    _settings.removeListener(_settingsChanged);
    _settings.dispose();
    _navigation.dispose();
    unawaited(_audioLink.disposeAudio());
    super.dispose();
  }

  @override
  Widget build(BuildContext context) => MaterialApp(
    title: 'RHINE MUSIC DATABASE',
    theme: LitePalette.light.theme(Brightness.light),
    darkTheme: LitePalette.dark.theme(Brightness.dark),
    themeMode: _dark ? ThemeMode.dark : ThemeMode.light,
    scrollBehavior: const LiteScrollBehavior(),
    builder: (BuildContext context, Widget? child) => LiteDisplayScaleViewport(
      scale: _settings.uiScale,
      child: child ?? const SizedBox.shrink(),
    ),
    home: Builder(builder: _buildShell),
  );

  Widget _buildShell(BuildContext context) {
    final ProviderDescriptor? descriptor = _descriptor;
    final ProviderService? service = _service;
    final List<String> columns = descriptor?.columns.isNotEmpty == true
        ? descriptor!.columns
        : _controller.state.laneColumns;
    final List<int> laneOrder = <int>[
      for (final int lane in descriptor?.sourceOrder ?? const <int>[])
        if (lane >= 0 && lane < columns.length) lane,
    ];
    if (laneOrder.length != columns.length) {
      laneOrder
        ..clear()
        ..addAll(List<int>.generate(columns.length, (int index) => index));
    }
    final List<LiteLibraryTab> libraryTabs = <LiteLibraryTab>[
      for (final int lane in laneOrder) LiteLibraryTab(lane, columns[lane]),
    ];
    final String tabSignature = [
      for (final LiteLibraryTab tab in libraryTabs)
        '${tab.lane}\u0000${tab.label}',
    ].join('\u0000');
    final int requestedLibraryLane =
        _libraryEntryLane != null &&
            libraryTabs.any(
              (LiteLibraryTab tab) => tab.lane == _libraryEntryLane,
            )
        ? _libraryEntryLane!
        : libraryTabs.isEmpty
        ? basicDefaultLane
        : libraryTabs.first.lane;
    return LiteShell(
      navigation: _navigation,
      pages: <LitePage>[
        LitePage(
          'archive',
          LiteTab.archive,
          (context) => LiteLibraryPage(
            controller: _controller,
            tabs: libraryTabs,
            onOpenItem: _openLibraryItem,
            onOpenDetails: _openSong,
            onNextGroup: () => _navigation.selectTab(LiteTab.search),
            descriptor: descriptor,
            artCache: _controller.artCache,
            searchResults: LiteSearchResults(
              controller: _controller,
              onOpenResult: _openResult,
              storageId: 'archive',
              onPrevious: () {
                final int searchIndex = libraryTabs.indexWhere(
                  (LiteLibraryTab tab) => tab.lane == basicSearchLane,
                );
                if (searchIndex > 0) {
                  unawaited(
                    _controller.selectLane(libraryTabs[searchIndex - 1].lane),
                  );
                }
              },
              onNext: () => _navigation.selectTab(LiteTab.search),
            ),
            requestedLane: requestedLibraryLane,
          ),
          onRefresh: _refreshLibrary,
          revision: (descriptor, requestedLibraryLane, tabSignature),
        ),
        LitePage(
          'search',
          LiteTab.search,
          (context) => LiteSearchPage(
            controller: _controller,
            history: _history,
            onOpenResult: _openResult,
            descriptor: descriptor,
            onPreviousGroup: () {
              if (libraryTabs.isNotEmpty) {
                setState(() => _libraryEntryLane = libraryTabs.last.lane);
                unawaited(_controller.selectLane(libraryTabs.last.lane));
              }
              _navigation.selectTab(LiteTab.archive);
            },
            onNextGroup: () => _navigation.selectTab(LiteTab.discover),
          ),
          onRefresh: _refreshSearch,
          revision: (descriptor, tabSignature),
        ),
        ...liteDiscoveryPages(
          descriptor: descriptor,
          gateway: descriptor == null ? null : service?.gateway,
          loggedIn: _accountId.isNotEmpty,
          history: _controller.playHistory,
          onOpenHistory: _playSong,
          onOpenResult: _openResult,
          resetGeneration: _discoverResetGeneration,
          onPreviousGroup: () => _navigation.selectTab(LiteTab.search),
          onNextGroup: () => _navigation.selectTab(LiteTab.settings),
          artCache: _controller.artCache,
        ),
        LitePage(
          'settings',
          LiteTab.settings,
          (context) => LiteSettingsPage(
            controller: _controller,
            settings: _settings,
            descriptor: descriptor,
            login: _login,
            accountRestoring: _restoring,
            variant: _variantFor(service),
            onChooseProvider: () => _chooseProvider(context),
            onAccount: () => _navigation.openDetail(
              LitePullToRefresh(
                name: 'account',
                onRefresh: _refreshAccount,
                child: LiteAccountPage(
                  descriptor: descriptor,
                  login: _login,
                  variant: _variantFor(service),
                  onLogout: _logout,
                ),
              ),
            ),
            onPlugins: () => _navigation.openDetail(
              LitePluginsPage(
                manager: _plugins,
                onPlugin: (id) => _navigation.openDetail(
                  LitePluginDetailPage(
                    manager: _plugins,
                    pluginId: id,
                    onBack: _navigation.back,
                  ),
                ),
              ),
            ),
            onAudioSettings: _openAudioSettings,
          ),
          onRefresh: _refreshSettings,
          revision: (descriptor, _login, _login?.state, _restoring),
        ),
      ],
      playerBarVisible: _playerBarVisible,
      playerBar: LitePlayerBar(
        controller: _controller,
        onTogglePlay: _togglePlayWithFade,
        // [flight] 注册条子的实时捕获函数，退场时按当前播放曲目重新捕获。
        onCaptureReady: (capture) => _captureFlightFromBar = capture,
        // [follow] 播放条进来的详情跟随当前播放曲目；点条目进来的保持固定曲。
        // [flight] onTrack 携带点击瞬间捕获的入场起点（条子/封面/标题/艺术家
        // 的全局矩形），播放条入口用它做展开式入场；null 回退普通打开。
        onTrack: (SirenSong song, LiteFlightSource? flight) =>
            _openFollowingSong(song, flight),
        onQueue: _openQueue,
      ),
      onBottomTabSelected: (LiteTab tab) {
        switch (tab) {
          case LiteTab.archive when libraryTabs.isNotEmpty:
            setState(() => _libraryEntryLane = libraryTabs.first.lane);
            unawaited(_controller.selectLane(libraryTabs.first.lane));
          case LiteTab.search:
            _controller
              ..setSearchKind(catalogSearchKinds.first)
              ..setSearchGroup('none');
          case LiteTab.discover:
            setState(() => ++_discoverResetGeneration);
          case LiteTab.settings:
          case LiteTab.archive:
        }
      },
      onSwipePageSelected: (LiteTab tab) {
        if (tab == LiteTab.archive && libraryTabs.isNotEmpty) {
          setState(() => _libraryEntryLane = libraryTabs.last.lane);
          unawaited(_controller.selectLane(libraryTabs.last.lane));
        }
      },
      announcement: _error != null
          ? '读取应用数据失败：$_error'
          : !_ready
          ? '正在读取应用数据…'
          : null,
      retry: _error != null
          ? () {
              setState(() => _error = null);
              unawaited(_start());
            }
          : null,
    );
  }
}

class _LiteDirectoryPage extends StatelessWidget {
  const _LiteDirectoryPage({
    required this.title,
    required this.data,
    required this.onSong,
    required this.artCache,
  });

  final String title;
  final ValueListenable<({List<SirenSong> songs, String message, bool loading})>
  data;
  final ValueChanged<SirenSong> onSong;
  final BasicArtCache? artCache;

  @override
  Widget build(BuildContext context) => ValueListenableBuilder(
    valueListenable: data,
    builder: (context, state, child) => ListView(
      physics: const AlwaysScrollableScrollPhysics(parent: LiteScrollPhysics()),
      // [detail] 全屏详情无底部浮层，只留滚动收尾余量。
      padding: const EdgeInsets.only(bottom: liteDetailBottomInset),
      children: <Widget>[
        LitePageHeading(
          title: title,
          index: 'DR',
          caption: 'DIRECTORY / ${state.songs.length}',
        ),
        if (state.loading)
          const Padding(
            padding: EdgeInsets.all(24),
            child: Center(child: CircularProgressIndicator()),
          )
        else if (state.songs.isEmpty)
          Padding(
            padding: const EdgeInsets.all(24),
            child: Text(
              state.message.isEmpty ? '暂无曲目' : state.message,
              textAlign: TextAlign.center,
              style: TextStyle(
                color: LitePalette.of(context).muted,
                fontSize: 12,
              ),
            ),
          )
        else
          for (final SirenSong song in state.songs)
            LiteMediaRow(
              title: song.title,
              subtitle: liteSongSubtitle(song.artist, song.album),
              cover: song.cover,
              artCache: artCache,
              onOpen: () => onSong(song),
            ),
      ],
    ),
  );
}
