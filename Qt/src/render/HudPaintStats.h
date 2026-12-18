#pragma once

#include <QtGlobal>
#include <atomic>

namespace RhineRender {

/**
 * HUD 局部重绘的运行时账本（iOS）。
 * 只放原子计数，不依赖 QSG/RHI，`FrameProfiler` 才能安全 include。
 */
struct HudPaintStats {
    std::atomic<quint64> paints{0};      ///< 实际画了几次（局部 + 整块）
    std::atomic<quint64> dirtyPixels{0}; ///< 累计重画像素
    std::atomic<quint64> canvasPixels{0}; ///< 累计画布像素（与 dirtyPixels 同口径相除）
    /// 相交预筛账本：脏区重画时有多少条命令整体落在裁剪区外、被直接跳过。
    /// 滑列表时这个比例应该很高（静态画面一条都没动）；接近 0 说明脏区几乎盖满全屏。
    std::atomic<quint64> cullConsidered{0};
    std::atomic<quint64> cullSkipped{0};
    /// Android HUD 分层账本：静态层 / 动态层各自重画的像素（证明分层真的生效）。
    std::atomic<quint64> staticPaints{0};
    std::atomic<quint64> staticDirtyPixels{0};
    std::atomic<quint64> dynamicPaints{0};
    std::atomic<quint64> dynamicDirtyPixels{0};
    /// Android 页面生命周期诊断（FrameProfiler 每个采样窗口读取并清零）。
    /// Hud 是全应用唯一的 QQuickPaintedItem；逻辑页由 pageKey 标识，没有每页独立对象。
    std::atomic<quint64> pageShows{0};       ///< pageKey 改变后进入新逻辑页的次数
    std::atomic<quint64> pageHides{0};       ///< pageKey 改变前离开旧逻辑页的次数
    std::atomic<quint64> pageCreates{0};     ///< 首次出现的 pageKey 数（不是 QML 对象构造）
    std::atomic<quint64> updateRequests{0};  ///< Hud::scheduleUpdate 实际提交 QQuickItem::update 的次数
    std::atomic<quint64> paintNodeCalls{0};  ///< Hud::updatePaintNode 被场景图同步调用的次数
    std::atomic<quint64> fullCanvasPaints{0};///< region 等于整张 HUD 纹理的 paint 次数
    std::atomic<quint64> partialPaints{0};   ///< region 小于整张 HUD 纹理的 paint 次数
    std::atomic<quint64> animatingTicks{0};  ///< step 后 hud.animating() 为真的 tick 数
    std::atomic<quint64> hiddenTicks{0};     ///< m_visible=false 时仍进入 Engine::tick（期望 0）
    std::atomic<quint64> hiddenWakes{0};     ///< m_visible=false 时的 Engine::wake（期望查明来源）
};

inline HudPaintStats &hudPaintStats() {
    static HudPaintStats stats;
    return stats;
}

} // namespace RhineRender
