// [file] lite_navigation.dart - 区块索引: [page] [nav] [detail]
import 'package:flutter/foundation.dart' show ValueListenable;
import 'package:flutter/widgets.dart';

import '../widgets/lite_detail_dismiss.dart' show LiteDetailSlide;
import '../widgets/lite_detail_flight.dart' show LiteDetailFlight;

enum LiteTab { archive, search, discover, settings }

class LitePage {
  const LitePage(
    this.id,
    this.group,
    this.builder, {
    this.onRefresh,
    this.revision,
  });

  final String id;
  final LiteTab group;
  final WidgetBuilder builder;
  final Future<void> Function()? onRefresh;
  final Object? revision;
}

// [nav] 主页面序列 + 独立详情栈。
class LiteNavigation extends ChangeNotifier {
  LiteNavigation(this._currentId);

  String _currentId;
  List<LitePage> _pages = const [];
  final List<Widget> _details = [];

  /// [flight] 展开式详情的退场信号（递增纪元）：back() 命中 flight 详情时
  /// 不立刻摘层，先递增纪元，flight 收到后从**当前进度**倒放退场（入场中
  /// 被打断 = 从中途反向，打断动画适配的核心）；倒放结束 flight 回调
  /// [finishFlightClose] 才真正摘层。非 flight 详情照旧立即摘层。
  final ValueNotifier<int> _flightCloseEpoch = ValueNotifier<int>(0);
  ValueListenable<int> get flightCloseEpoch => _flightCloseEpoch;

  /// [flight] 当前是否有 flight 正在倒放退场（壳层用它放行播放条/底栏的
  /// ticker，让被表面逐渐露出的条子在退场期间保持活动状态）。
  bool _flightClosing = false;
  bool get flightClosing => _flightClosing;

  /// [slide] 非播放条入口详情（[LiteDetailSlide]）的退场信号。back() 命中
  /// 这类详情时先递增纪元，让整页沿推入路径推回，完成后才摘层。
  final ValueNotifier<int> _slideCloseEpoch = ValueNotifier<int>(0);
  ValueListenable<int> get slideCloseEpoch => _slideCloseEpoch;

  bool _slideClosing = false;
  bool get slideClosing => _slideClosing;

  String get currentId => _currentId;
  Widget? get detail => _details.lastOrNull;

  /// [stack] 详情栈全量（自底向上）。壳层按此整栈渲染：被顶部详情盖住的
  /// 底层详情保持挂载——从队列等二级详情返回时，flight 详情不重挂，入场
  /// 动画不重放、封面不重解析（返回闪旧封面的根源）。
  List<Widget> get details => List.unmodifiable(_details);

  // Shell 在 provider 页面集变更后同步导航边界。
  void updatePages(List<LitePage> pages) {
    assert(
      pages.isNotEmpty &&
          pages.map((page) => page.id).toSet().length == pages.length,
    );
    _pages = pages;
    if (!pages.any((page) => page.id == _currentId)) {
      _currentId = pages
          .firstWhere(
            (page) => page.group == LiteTab.discover,
            orElse: () => pages.first,
          )
          .id;
      _details.clear();
      _flightClosing = false;
      _slideClosing = false;
      // [desync] 这里换了当前页却**不通知**时，壳层的 PageView 还停在旧页，
      // 而 selectTab/go 又会因为"id 已经是当前页"提前返回 —— 底栏点上去没反应
      // 就是这么来的。改了当前页就必须通知，让壳层把 PageView 对齐过来。
      notifyListeners();
    }
  }

  int get index => _pages.indexWhere((page) => page.id == _currentId);
  LiteTab get group => _pages[index].group;

  void selectTab(LiteTab tab) {
    final Iterable<LitePage> candidates = _pages.where(
      (page) => page.group == tab,
    );
    if (candidates.isEmpty) return;
    go(candidates.first.id);
  }

  /// 切到某页。
  ///
  /// 即使目标就是当前页也照样通知：壳层收到后会把 PageView 重新对齐到
  /// [index]——只有通知才能自愈"当前页记录与可见页不一致"的状态
  /// （否则底栏点在当前组上会永远是空操作）。
  void go(String id) {
    final int target = _pages.indexWhere((page) => page.id == id);
    if (target < 0) return;
    if (id == _currentId && _details.isEmpty) {
      notifyListeners();
      return;
    }
    _currentId = id;
    _details.clear();
    _flightClosing = false;
    _slideClosing = false;
    notifyListeners();
  }

  void openDetail(Widget detail) {
    // [dedupe] 连点同一入口（同一 key）不重复压栈：叠两层同款详情时，
    // 返回一次只是揭掉一层——看起来像「返回没反应、顶栏一直不回来」。
    // 只有带 key 的详情参与去重（无 key 的入口按调用方语义各自压栈）。
    if (detail.key != null &&
        _details.isNotEmpty &&
        _details.last.key == detail.key) {
      return;
    }
    // [flight] 关闭中被新详情顶替：倒放中的旧 flight 直接摘层（它在树上
    // 已不可见，留着永远等不到 finishFlightClose）。新详情接管入场。
    if (_flightClosing &&
        _details.isNotEmpty &&
        _details.last is LiteDetailFlight) {
      _details.removeLast();
      _flightClosing = false;
    }
    if (_slideClosing &&
        _details.isNotEmpty &&
        _details.last is LiteDetailSlide) {
      _details.removeLast();
      _slideClosing = false;
    }
    _details.add(detail);
    notifyListeners();
  }

  bool back() {
    if (_details.isEmpty) return false;
    if (_flightClosing || _slideClosing) {
      _details.removeLast();
      _flightClosing = false;
      _slideClosing = false;
      notifyListeners();
      return true;
    }
    if (!_flightClosing && _details.last is LiteDetailFlight) {
      // [flight] 命中展开式详情：转交倒放退场（从当前进度反向），摘层由
      // finishFlightClose 完成。再次 back = 跳过退场动画立即收尾。
      _flightClosing = true;
      _flightCloseEpoch.value++;
      notifyListeners();
      return true;
    }
    if (_details.last is LiteDetailSlide) {
      // [slide] 行入口详情：先从当前位移推回屏幕底部，完成后再摘层。
      _slideClosing = true;
      _slideCloseEpoch.value++;
      notifyListeners();
      return true;
    }
    _details.removeLast();
    _flightClosing = false;
    _slideClosing = false;
    notifyListeners();
    return true;
  }

  /// [flight] 倒放退场完成：真正摘层。flight 在 t=0 时表面/副本与底层
  /// tab 页 + 播放条完全重合，此刻摘层无跳变。
  void finishFlightClose() {
    if (_details.isEmpty) return;
    if (_details.last is LiteDetailFlight) {
      _details.removeLast();
    }
    _flightClosing = false;
    notifyListeners();
  }

  /// [slide] 推回动画结束：真正摘掉行入口详情。
  void finishSlideClose() {
    if (_details.isEmpty) return;
    if (_details.last is LiteDetailSlide) {
      _details.removeLast();
    }
    _slideClosing = false;
    notifyListeners();
  }

  void step(int direction) {
    if (direction < 0 && back()) return;
    final int next = index + direction;
    if (next >= 0 && next < _pages.length) go(_pages[next].id);
  }
}
