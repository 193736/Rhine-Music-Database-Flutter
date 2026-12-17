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
};

inline HudPaintStats &hudPaintStats() {
    static HudPaintStats stats;
    return stats;
}

} // namespace RhineRender
