// [file] lite_frosted.dart - 区块索引: [inset] [panel]
import 'dart:ui' as ui;

import 'package:flutter/material.dart';

import '../app/lite_theme.dart';

/// [inset] 播放条浮在页面之上时占的高度。
///
/// 磨砂要有东西可模糊，条子就必须盖在列表上；所以各页滚动内容底部都要留出
/// 这段空白，否则滚到最底下时最后一行会永久压在条子下面点不到。
const double litePlayerBarInset = 54;

/// [inset] 底部导航（4 组页面切换）浮在页面之上时占的高度。
///
/// 导航格本身 43px；与播放条连成一面时导航没有顶边框，播放条就贴在 43 这个
/// 高度上，交界处没有缝。单独出现（无播放条）时导航多 0.7px 顶边框。
const double liteBottomNavInset = 43;

/// [inset] 底部浮层总高度：导航 + 播放条。页面滚动内容的底部留白用它，
/// 无论队列里有没有歌都按有播放条留——空队列时多留 54px 空白，换来的
/// 是页面不用感知播放条是否可见。
const double liteBottomOverlayInset = liteBottomNavInset + litePlayerBarInset;

/// [inset] 全屏详情页的底部留白：详情打开时壳层不画底栏/播放条（lite_shell
/// 全屏化），SafeArea 已避开手势指示条，这里只留一点滚动收尾余量。
const double liteDetailBottomInset = 24;

/// [panel] 亚克力面板：背景模糊 + 很淡的着色 + 一道受光的顶边。
///
/// 只靠"半透明 + 模糊"两件事撑起来，不加噪点：
///  1. 模糊由 [BackdropFilter] 采样**下面已经画过的东西**，所以调用方必须把它
///     叠在内容之上。sigma 取大一些（内容被糊成色块，而不是"能看清单个字"）；
///  2. 着色是上淡下浓的 `paper` 渐变——只为了把文字从背后的色块里托出来，
///     所以透明度压得很低，滚动时能明显看到内容从下面经过；
///  3. 顶边两像素：一条 `line` 细线 + 一条更亮的受光边，这是"玻璃板有厚度"
///     的关键，纯半透明会显得像贴纸。
class LiteFrostedPanel extends StatelessWidget {
  const LiteFrostedPanel({
    required this.child,
    this.blur = 26,
    this.tintTop = .3,
    this.tintBottom = .52,
    this.topEdge = true,
    super.key,
  });

  final Widget child;
  final double blur;
  final double tintTop;
  final double tintBottom;

  /// 是否画顶边（细线 + 受光边）。当两块板要连成一面（播放条贴在导航上方）
  /// 时，下面那块关掉顶边，交界处只剩着色的延续，否则交界就是一条缝。
  final bool topEdge;

  /// 亚克力的"饱和度补偿"：模糊会把背后的颜色糊成灰，稍微提一点饱和再把
  /// 颜色交给面板，透出来的色块才不会是脏灰。
  static const double _saturation = 1.18;

  // [perf] 滤镜缓存：面板每次 build 都新建 ImageFilter.compose + 20 元素矩阵
  // 会把一份"每帧都在变的图层参数"交给引擎，BackdropFilter 的图层缓存因此
  // 每帧失效。面板只有 blur 一个可变参数（sigma），按 sigma 缓存即可，
  // 视觉与原来逐像素一致。
  static final Map<double, ui.ImageFilter> _filters = <double, ui.ImageFilter>{};

  static ui.ImageFilter _filter(double blur) =>
      _filters.putIfAbsent(blur, () => ui.ImageFilter.compose(
            outer: ui.ColorFilter.matrix(_saturationMatrix(_saturation)),
            inner: ui.ImageFilter.blur(sigmaX: blur, sigmaY: blur),
          ));

  static List<double> _saturationMatrix(double s) {
    const double lr = .213;
    const double lg = .715;
    const double lb = .072;
    final double inv = 1 - s;
    return <double>[
      lr * inv + s, lg * inv, lb * inv, 0, 0, //
      lr * inv, lg * inv + s, lb * inv, 0, 0, //
      lr * inv, lg * inv, lb * inv + s, 0, 0, //
      0, 0, 0, 1, 0, //
    ];
  }

  @override
  Widget build(BuildContext context) {
    final LitePalette palette = LitePalette.of(context);
    final bool dark = Theme.brightnessOf(context) == Brightness.dark;
    // 着色用的不是 `paper` 本身：同一块纸上再叠一层 paper，颜色不变、只剩模糊，
    // 面板看起来就和背景齐平了。掺一点白（暗色掺黑）才有一块"玻璃板"的亮度差。
    final Color tint = Color.alphaBlend(
      (dark ? Colors.black : Colors.white).withValues(alpha: dark ? .3 : .55),
      palette.paper,
    );
    return ClipRect(
      child: BackdropFilter(
        filter: _filter(blur),
        child: DecoratedBox(
          decoration: BoxDecoration(
            gradient: LinearGradient(
              begin: Alignment.topCenter,
              end: Alignment.bottomCenter,
              colors: <Color>[
                tint.withValues(alpha: tintTop),
                tint.withValues(alpha: tintBottom),
              ],
            ),
            border: topEdge
                ? Border(
                    top: BorderSide(
                      color: palette.line.withValues(alpha: .8),
                      width: .7,
                    ),
                  )
                : null,
          ),
          child: Stack(
            children: <Widget>[
              // 受光边：玻璃板的上沿吃光，一像素就够。它在淡着色之外单独把
              // "这是一块板"交代清楚，所以着色可以压得很透。
              if (topEdge)
                Positioned(
                  left: 0,
                  right: 0,
                  top: .7,
                  child: Container(
                    height: 1,
                    color: Colors.white.withValues(alpha: dark ? .12 : .55),
                  ),
                ),
              child,
            ],
          ),
        ),
      ),
    );
  }
}

/// [panel] 仅模糊的玻璃：无着色、无边框，模糊 + 饱和度参数与
/// [LiteFrostedPanel] 默认值同源。
///
/// 给需要自定义着色/渐隐边缘的调用方用（详情页歌词玻璃）。BackdropFilter
/// 不能包进 ShaderMask——saveLayer 里的 BackdropFilter 只能采到**层内**
/// 已画内容，封面画在层外，模糊会整个消失；所以模糊与着色必须拆开，
/// 着色单独走 [LiteFrostedTint] + ShaderMask 渐隐。
class LiteFrostedBlur extends StatelessWidget {
  const LiteFrostedBlur({required this.blur, super.key});

  final double blur;

  @override
  Widget build(BuildContext context) => ClipRect(
    child: BackdropFilter(
      filter: LiteFrostedPanel._filter(blur),
      child: const SizedBox.expand(),
    ),
  );
}

/// [panel] 仅着色的玻璃：与 [LiteFrostedPanel] 同一 tint 计算（上淡下浓、
/// 掺亮/掺黑），无 BackdropFilter——可以安全放进 ShaderMask 做边缘渐隐。
/// [backdropAlpha] 在渐变之下再垫一层模式背景色（深色模式掺黑、亮色模式
/// 掺白），让玻璃在纯色底上也有可感知的明暗对比。
class LiteFrostedTint extends StatelessWidget {
  const LiteFrostedTint({
    this.tintTop = .3,
    this.tintBottom = .52,
    this.backdropAlpha = 0,
    super.key,
  });

  final double tintTop;
  final double tintBottom;
  final double backdropAlpha;

  @override
  Widget build(BuildContext context) {
    final LitePalette palette = LitePalette.of(context);
    final bool dark = Theme.brightnessOf(context) == Brightness.dark;
    final Color tint = Color.alphaBlend(
      (dark ? Colors.black : Colors.white).withValues(alpha: dark ? .3 : .55),
      palette.paper,
    );
    return DecoratedBox(
      decoration: BoxDecoration(
        // 模式背景色垫底：深色模式掺黑、亮色模式掺白（随强度淡入淡出）。
        color: backdropAlpha > 0
            ? (dark ? Colors.black : Colors.white).withValues(
                alpha: backdropAlpha,
              )
            : null,
        gradient: LinearGradient(
          begin: Alignment.topCenter,
          end: Alignment.bottomCenter,
          colors: <Color>[
            tint.withValues(alpha: tintTop),
            tint.withValues(alpha: tintBottom),
          ],
        ),
      ),
      child: const SizedBox.expand(),
    );
  }
}
