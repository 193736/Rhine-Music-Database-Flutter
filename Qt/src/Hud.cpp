#include <QtGlobal>
#include "RmdHudScope.h"
#include <optional>
#include "Hud.h"
#include "Engine.h"
#include "render/HotPathProbe.h"
#include <QDebug>
#include <QElapsedTimer>
#include <QPainter>
#include <QQuickWindow>
#if defined(Q_OS_IOS) || defined(Q_OS_MACOS) || defined(Q_OS_WIN) || defined(Q_OS_ANDROID)
#include "render/HudPaintStats.h"
#include "render/HudUploadTexture.h"
#include <QSGSimpleTextureNode>
#include <QSGTransformNode>
#include <QtMath>
#endif
#include "RhineBands.h"
Hud::Hud(QQuickItem *parent) : QQuickPaintedItem(parent) {
    setOpaquePainting(false);
    setAntialiasing(true);
}
void Hud::setEngine(Engine *engine) {
    if (engine == m_engine) {
        return;
    }
    if (m_engine) {
        disconnect(m_engine, nullptr, this, nullptr);
    }
    m_engine = engine;
    if (engine) {
        connect(engine, &Engine::hudUpdated, this, [this] { scheduleUpdate(); });
    }
#if defined(Q_OS_IOS) || defined(Q_OS_MACOS) || defined(Q_OS_WIN) || defined(Q_OS_ANDROID)
    m_dynamicDirty = m_staticDirty = true;
    m_fullRepaint = m_staticFullRepaint = true;
#endif
    emit engineChanged();
    update();
}
void Hud::requestWindowFrame() {
    // QQuickItem::update() 只把 item 标脏；本项目有 QQuickRenderControl 驱动的
    // 呈现路径，窗口未必会因 item 标脏自动出帧。没有帧就不会走到
    // HudUploadTexture::commitTextureOperations，纹理仍是空的——表现为
    // 「命中区是新的、按钮能点，但整层 HUD 不显示」。显式请求一次呈现帧。
    if (auto *w = window()) {
        w->update();
    }
}
#if defined(Q_OS_IOS) || defined(Q_OS_MACOS) || defined(Q_OS_WIN) || defined(Q_OS_ANDROID)
namespace {
bool hudPartialUpdatesEnabled() {
    static const bool enabled = qEnvironmentVariable("RHINE_HUD_DIRTY_RECT") != QLatin1String("0");
    return enabled;
}
/// 舞台坐标脏区 → item 逻辑坐标。归因失效（空矩形、不足 1 像素、超过 92% 画布）
/// 时返回 full=true，调用方整块重画——绝不能静默跳过，那会让纹理停在上一份内容。
struct HudItemRegion {
    bool full = false;
    QRectF rect;
};
HudItemRegion hudItemRegion(QRectF stage, double scale, double itemWidth, double itemHeight) {
    HudItemRegion result;
    if (stage.isNull()) {
        // 淡入时只有 alpha 在变，它没有包围盒；别让 adjusted(-2,-2,2,2) 把空矩形
        // 撑成 4x4 伪区域绕过 <1 兜底，否则 HUD 整层停在上一页。
        result.full = true;
        return result;
    }
    QRectF rect(stage.x() * scale, stage.y() * scale, stage.width() * scale, stage.height() * scale);
    // 抗锯齿会让路径与字形溢出边界约 1 像素，向外放 2 像素再取整。
    rect = rect.adjusted(-2, -2, 2, 2).intersected(QRectF(0, 0, itemWidth, itemHeight));
    if (rect.width() < 1 || rect.height() < 1) {
        result.full = true;
        return result;
    }
    if (rect.width() * rect.height() > itemWidth * itemHeight * 0.92) {
        result.full = true;
        return result;
    }
    result.rect = rect;
    return result;
}
} // namespace
#endif

void Hud::scheduleUpdate() {
#if defined(Q_OS_IOS) || defined(Q_OS_MACOS) || defined(Q_OS_WIN) || defined(Q_OS_ANDROID)
    if (hudPartialUpdatesEnabled() && m_engine && width() > 0 && height() > 0) {
        const double scale = height() / 1080;
        const bool layered = m_engine->hudLayered();
        QRectF pending;
        bool anyFull = false;
        // 只调度「本帧真的变了」的那一层：拿旧脏区重画未变的层等于白付一次绘制+
        // 一次纹理上传，分层的收益会被这点浪费吃回去。
        auto accumulate = [&](const QRectF &stage, bool engineFull, bool changed, bool &dirtyFlag,
                              bool &fullFlag, QRectF &target) {
            if (!changed) {
                return;
            }
            dirtyFlag = true;
            auto region = hudItemRegion(stage, scale, width(), height());
            if (engineFull) {
                region.full = true;
            }
            if (region.full) {
                fullFlag = true;
                anyFull = true;
                return;
            }
            target = target.isNull() ? region.rect : target.united(region.rect);
            pending = pending.isNull() ? region.rect : pending.united(region.rect);
        };
#ifdef Q_OS_IOS
        const bool dynamicChanged = !layered || m_engine->hudDynamicChanged();
#else
        const bool dynamicChanged = m_engine->hudDynamicChanged();
#endif
        accumulate(m_engine->hudDirtyStage(), m_engine->hudDirtyFull(), dynamicChanged,
                   m_dynamicDirty, m_fullRepaint, m_pendingDirty);
        if (layered) {
            accumulate(m_engine->hudStaticDirtyStage(), m_engine->hudStaticDirtyFull(),
                       m_engine->hudStaticChanged(), m_staticDirty, m_staticFullRepaint,
                       m_pendingStatic);
        }
        if (!m_dynamicDirty && !m_staticDirty) {
            return;
        }
        if (m_fullRepaint || m_staticFullRepaint) {
            anyFull = true;
        }
        if (anyFull) {
            QQuickPaintedItem::update();
        } else {
            QQuickPaintedItem::update(pending.toAlignedRect());
        }
        RhineRender::hudPaintStats().updateRequests.fetch_add(1, std::memory_order_relaxed);
        requestWindowFrame();
        return;
    }
    m_fullRepaint = true;
    m_staticFullRepaint = true;
    m_dynamicDirty = true;
    m_staticDirty = true;
#endif
    update();
    RhineRender::hudPaintStats().updateRequests.fetch_add(1, std::memory_order_relaxed);
    requestWindowFrame();
}

void Hud::paint(QPainter *painter) {
    if (!m_engine) {
        return;
    }
    // F01：HUD 绘制成本与命令条数，和卡片展开、实例打包一起看才分得清谁是真瓶颈。
    RhineRender::HotPathTimer hudTimer(RhineRender::hotPathWindow().hudNs);
    RhineRender::hotPathWindow().hudPaints.fetch_add(1);
    RhineRender::hotPathWindow().hudCommands.fetch_add(quint64(m_engine->commands().size()));
    // 探针（RHINE_HUD_PROBE=1）：这条覆盖层的真实尺寸与 DPR 决定 HUD 的绘制缩放，
    // 与 NativeHud 记录的舞台宽度必须自洽（舞台宽 = item 宽 / (item 高/1080)）。
    if (qEnvironmentVariableIntValue("RHINE_HUD_PROBE") == 1) {
        static QSizeF lastProbeSize;
        const QSizeF size(width(), height());
        if (size != lastProbeSize) {
            lastProbeSize = size;
            qWarning().noquote() << "HUD 探针: item 尺寸" << size << "DPR"
                                 << (window() ? window()->devicePixelRatio() : 0.0);
        }
    }
    // 绘制成本探针（RHINE_HUD_PROBE=1）：HUD 是 QPainter 程序化绘制，
    // 这个数字决定「按中间相位再画一遍」这种插值方案的实际价码。
    static const bool hudTiming = qEnvironmentVariableIntValue("RHINE_HUD_PROBE") == 1;
    static double paintMs = 0.0;
    static int paintFrames = 0;
    QElapsedTimer paintClock;
    if (hudTiming) {
        paintClock.start();
    }
#ifdef Q_OS_LINUX
    // 上限实验（RHINE_HUD_SKIP_PAINT=1）：完全跳过 HUD 绘制，量"文字栅格化免费"时的
    // 帧率天花板。画面会缺 HUD，只用于测定收益上限，不作正常配置。
    static const bool skipPaint = qEnvironmentVariableIntValue("RHINE_HUD_SKIP_PAINT") == 1;
#endif
    painter->save();
    painter->scale(height() / 1080, height() / 1080);
#ifdef Q_OS_LINUX
    if (!skipPaint) {
        paintCommands(painter, m_engine->commands());
    }
#else
    paintCommands(painter, m_engine->commands());
#endif
    painter->restore();
    if (hudTiming) {
        paintMs = paintMs * 0.8 + double(paintClock.nsecsElapsed()) / 1e6 * 0.2;
        if (++paintFrames % 30 == 0) {
            qWarning("HUD 绘制: %d 条命令 绘制 %.2f ms (item %.0fx%.0f)", int(m_engine->commands().size()),
                     paintMs, width(), height());
        }
    }
}

/**
 * 一段命令流的绘制。分层后静态前缀与动态条带各调一次（各自一张纹理），
 * 单层路径仍是一整条流调一次——两条路径的绘制代码是同一份，不是两套实现。
 */
void Hud::paintCommands(QPainter *painter, const QJsonArray &commands) {
#ifdef Q_OS_LINUX
    static const bool skipPaint = qEnvironmentVariableIntValue("RHINE_HUD_SKIP_PAINT") == 1;
    if (skipPaint) {
        return;
    }
#endif
#if defined(Q_OS_DARWIN) || defined(Q_OS_ANDROID)
#if defined(Q_OS_ANDROID)
    static const bool cacheText = qEnvironmentVariable("RHINE_HUD_TEXT_CACHE") != QLatin1String("0");
#else
    static const bool cacheText = qEnvironmentVariableIntValue("RHINE_HUD_TEXT_CACHE") == 1;
#endif
    m_engine->glyphs()->commands(*painter, commands,
                                 [this](QString key) { return m_engine->host.image(key); }, cacheText);
#else
    m_engine->glyphs()->commands(*painter, commands,
                                 [this](QString key) { return m_engine->host.image(key); });
#endif
}

#if defined(Q_OS_IOS) || defined(Q_OS_MACOS) || defined(Q_OS_WIN) || defined(Q_OS_ANDROID)
/** 独立保存静态与动态 HUD 像素，重画并上传发生变化的区域。 */
QSGNode *Hud::updatePaintNode(QSGNode *oldNode, UpdatePaintNodeData *updateData) {
    RMD_HUD_SCOPE(rmdTimer, "hudNode");
    RhineRender::hudPaintStats().paintNodeCalls.fetch_add(1, std::memory_order_relaxed);
#if defined(Q_OS_WIN) || defined(Q_OS_ANDROID)
    // Diagnostic A/B keeps input and HUD command generation active while removing rasterization and upload.
    static const bool skipPaint = qEnvironmentVariableIntValue("RHINE_HUD_SKIP_PAINT") == 1;
    if (skipPaint) {
        delete oldNode;
        return nullptr;
    }
#endif
    auto *rhi = window() ? window()->rhi() : nullptr;
    const bool useCustomTexture = hudPartialUpdatesEnabled() && rhi;
    if (useCustomTexture != m_customTextureNode) {
        // Qt 的默认节点与自有纹理节点使用不同类型，切换渲染设备时从空节点开始。
        delete oldNode;
        oldNode = nullptr;
        m_layeredNode = false;
        m_customTextureNode = useCustomTexture;
    }
    if (!useCustomTexture) {
        return QQuickPaintedItem::updatePaintNode(oldNode, updateData);
    }
    const QSizeF logical(width(), height());
    if (logical.isEmpty()) {
        delete oldNode;
        m_layeredNode = false;
        return nullptr;
    }
    // 纹理分辨率档（RHINE_HUD_TEXTURE_SCALE=50..100，默认 100）：脏区再小，
    // 遇到整块重画（换页 / 启动动画）时这也是唯一能直接砍像素数的旋钮。
    static const double texScale = [] {
        const int percent = qEnvironmentVariableIntValue("RHINE_HUD_TEXTURE_SCALE");
        if (percent >= 50 && percent <= 100) {
            return percent / 100.0;
        }
#ifdef Q_OS_ANDROID
        // Android 驻派（Qt FullMode）默认 80% 纹理分辨率：2.36 DPR 下整窗约 2880×1800，
        // 光上传就是 20 MB。texScale<1.0 时 configure() 会自动切到线性过滤。
        // RHINE_HUD_TEXTURE_SCALE=100 可回到原生分辨率。
        return 0.80;
#else
        return 1.0;
#endif
    }();
    const double dpr = window()->effectiveDevicePixelRatio();
    const QSize pixels(qMax(1, qRound(logical.width() * dpr * texScale)),
                       qMax(1, qRound(logical.height() * dpr * texScale)));
    const bool layered = m_engine && m_engine->hudLayered();
    QSize foregroundPixels = pixels;
#ifdef Q_OS_ANDROID
    if (layered && !qEnvironmentVariableIsSet("RHINE_HUD_TEXTURE_SCALE")) {
        const double scale = qMin(texScale, 64 / 100.0);
        foregroundPixels = QSize(qMax(1, qRound(logical.width()*dpr*scale)),
                                 qMax(1, qRound(logical.height()*dpr*scale)));
    }
#endif
    const bool geometryChanged = m_renderedSize != logical;
    m_renderedSize = logical;
    // item 逻辑坐标 → 纹理像素：脏区按比例换算并向外取整 1 像素，避免取整切掉边缘。
    auto pixelRegion = [&](const QRectF &dirty, bool full, const QSize &grid) {
        if (full || dirty.isNull()) {
            return QRect(QPoint(0, 0), grid);
        }
        const double sx = double(grid.width()) / logical.width();
        const double sy = double(grid.height()) / logical.height();
        const QRect cover(qFloor(dirty.x() * sx), qFloor(dirty.y() * sy),
                          qCeil(dirty.width() * sx) + 1, qCeil(dirty.height() * sy) + 1);
        return cover.intersected(QRect(QPoint(0, 0), grid));
    };
#if defined(Q_OS_ANDROID) && defined(RHINE_ANDROID_DIAG)
    const auto hudState = m_engine ? m_engine->state() : QVariantMap{};
    const bool discoverPaint = hudState.value("compactLayout").toBool() &&
                               hudState.value("modal").toString() == QStringLiteral("discover");
#endif
    auto paintLayer = [&](QSGSimpleTextureNode *target, const QRect &region,
                          const QJsonArray &commands, bool isStatic, const QSize &grid) {
        if (region.isEmpty()) {
            return;
        }
        auto &stats = RhineRender::hudPaintStats();
        stats.paints.fetch_add(1, std::memory_order_relaxed);
        stats.dirtyPixels.fetch_add(quint64(region.width()) * quint64(region.height()),
                                    std::memory_order_relaxed);
        stats.canvasPixels.fetch_add(quint64(grid.width()) * quint64(grid.height()),
                                     std::memory_order_relaxed);
        // [hud-layers] 分层账本：静态层 / 动态层各自画了多少像素，诊断能直接看出分层是否生效。
        if (isStatic) {
            stats.staticPaints.fetch_add(1, std::memory_order_relaxed);
            stats.staticDirtyPixels.fetch_add(quint64(region.width()) * quint64(region.height()),
                                              std::memory_order_relaxed);
        } else {
            stats.dynamicPaints.fetch_add(1, std::memory_order_relaxed);
            stats.dynamicDirtyPixels.fetch_add(quint64(region.width()) * quint64(region.height()),
                                               std::memory_order_relaxed);
        }
        if (region == QRect(QPoint(0, 0), grid)) {
            stats.fullCanvasPaints.fetch_add(1, std::memory_order_relaxed);
        } else {
            stats.partialPaints.fetch_add(1, std::memory_order_relaxed);
        }
        auto texture = static_cast<RhineRender::HudUploadTexture *>(target->texture());
#if defined(Q_OS_ANDROID) && defined(RHINE_ANDROID_DIAG)
        std::optional<RhineRender::HudV4Scope> discoverTimer;
        if (discoverPaint) discoverTimer.emplace(RhineRender::HudV4Stage::DiscoverPaint);
#endif
        texture->paintRegion(grid, region, [&](QPainter &painter) {
            painter.scale(double(grid.width()) / logical.width(),
                          double(grid.height()) / logical.height());
            painter.scale(height() / 1080, height() / 1080);
            paintCommands(&painter, commands);
        });
    };
    auto configure = [&](QSGSimpleTextureNode *target, const QSize &grid) {
        target->setRect(0, 0, logical.width(), logical.height());
        target->setSourceRect(QRectF(QPointF(), grid));
        // 纹理被缩过就必须线性过滤，否则文字边缘会出锯齿块。
        target->setFiltering((smooth() || texScale < 1.0 || grid != pixels) ? QSGTexture::Linear : QSGTexture::Nearest);
        target->markDirty(QSGNode::DirtyMaterial);
    };
    if (layered) {
        QSGTransformNode *root = nullptr;
        QSGSimpleTextureNode *background = nullptr;
        QSGSimpleTextureNode *foreground = nullptr;
        if (m_layeredNode && oldNode && oldNode->childCount() == 2) {
            root = static_cast<QSGTransformNode *>(oldNode);
            background = static_cast<QSGSimpleTextureNode *>(root->firstChild());
            foreground = static_cast<QSGSimpleTextureNode *>(background->nextSibling());
        } else {
            delete oldNode;
            // QSGNode 的构造函数是 protected，借恒等变换节点当容器最便宜的载体。
            root = new QSGTransformNode;
            background = new QSGSimpleTextureNode;
            foreground = new QSGSimpleTextureNode;
            background->setTexture(new RhineRender::HudUploadTexture(rhi));
            background->setOwnsTexture(true);
            foreground->setTexture(new RhineRender::HudUploadTexture(rhi));
            foreground->setOwnsTexture(true);
            root->appendChildNode(background);
            root->appendChildNode(foreground);
            m_layeredNode = true;
            m_staticFullRepaint = true;
            m_fullRepaint = true;
            m_dynamicDirty = true;
            m_staticDirty = true;
        }
        auto bgTex = static_cast<RhineRender::HudUploadTexture *>(background->texture());
        auto fgTex = static_cast<RhineRender::HudUploadTexture *>(foreground->texture());
        const bool bgResized = geometryChanged || bgTex->textureSize() != pixels;
        const bool fgResized = geometryChanged || fgTex->textureSize() != foregroundPixels;
        const QRect staticRegion =
            (m_staticDirty || bgResized) ? pixelRegion(m_pendingStatic, m_staticFullRepaint || bgResized, pixels)
                                         : QRect();
        const QRect dynamicRegion =
            (m_dynamicDirty || fgResized) ? pixelRegion(m_pendingDirty, m_fullRepaint || fgResized, foregroundPixels)
                                          : QRect();
        if (!staticRegion.isEmpty() || !dynamicRegion.isEmpty()) {
            // 与单层路径同一口径：一帧记一次 paints，命令条数记两段之和，
            // hudNs 覆盖两层的栅格化时间（这才是这一帧真实的 HUD 成本）。
            RhineRender::HotPathTimer hudTimer(RhineRender::hotPathWindow().hudNs);
            RhineRender::hotPathWindow().hudPaints.fetch_add(1);
            RhineRender::hotPathWindow().hudCommands.fetch_add(
                quint64(m_engine->hudStaticCommands().size() +
                        m_engine->hudDynamicCommands().size()));
#ifdef RHINE_ANDROID_DIAG
            QElapsedTimer layerClock;
            layerClock.start();
#endif
            paintLayer(background, staticRegion, m_engine->hudStaticCommands(), true, pixels);
#ifdef Q_OS_ANDROID
            auto layer=static_cast<V10Layer*>(background->firstChild());
            bool retained=false;
            QRect region=dynamicRegion;
            const bool discoverV10=width()<height() &&
                m_engine->state().value("modal").toString()==QStringLiteral("discover");
            const bool enabled=discoverV10 && v10Enabled();
            V10Frame frame;
            QElapsedTimer v10Clock;
            if (discoverV10) v10Clock.start();
            if (enabled && frame.split(m_engine->hudDynamicCommands(),foregroundPixels,logical,
                    [&](const QString &key){ return m_engine->host.image(key).cacheKey(); })) {
                const bool entering=!layer;
                if (entering) {
                    layer=new V10Layer;
                    background->appendChildNode(layer);
                }
                retained=layer->sync(frame,window(),[&](QPainter *p,const QJsonArray &ops){
                    paintCommands(p,ops);
                });
                if (retained) {
                    const QRect full(QPoint(),foregroundPixels);
                    if (entering || fgResized || layer->fixedImages!=frame.fixedImages) {
                        region=full;
                    } else {
                        const double scale=height()/1080.;
                        const auto diff=RhineRender::hudDirtyRect(layer->fixed,frame.fixed,
                                                                  QSizeF(width()/scale,1080));
                        if (diff.equal) region=QRect();
                        else {
                            const auto local=hudItemRegion(diff.rect,scale,width(),height());
                            region=pixelRegion(local.rect,diff.full || local.full,foregroundPixels);
                        }
                    }
                    layer->fixed=frame.fixed;
                    layer->fixedImages=frame.fixedImages;
                    paintLayer(foreground,region,frame.fixed,false,foregroundPixels);
                }
            }
            if (!retained) {
                if (layer) {
                    background->removeChildNode(layer);
                    delete layer;
                    layer=nullptr;
                    region=QRect(QPoint(),foregroundPixels);
                }
                paintLayer(foreground,region,m_engine->hudDynamicCommands(),false,foregroundPixels);
            }
#ifdef RHINE_ANDROID_DIAG
            if (discoverV10) {
                const qint64 ns=v10Clock.nsecsElapsed();
                static thread_local int last=-1, count=0;
                static thread_local qint64 total=0, maximum=0, fg=0;
                const int mode=retained?1:(enabled?2:0);
                const int sampleKey=mode+10*HudScroll::discoverV11Mask();
                if (last!=sampleKey) {
                    qInfo("RMD_V10 mode=%d (0=V8 1=retained 2=fallback)",mode);
                    last=sampleKey; count=0; total=maximum=fg=0;
                    if (layer) {
                        layer->hits=layer->builds=0; layer->texels=0;
                        layer->reverseHits=layer->prebuilt=layer->deferred=0;
                    }
                }
                total+=ns; maximum=qMax(maximum,ns); fg+=qint64(region.width())*region.height();
                if (++count==60) {
                    const double canvas=60.*foregroundPixels.width()*foregroundPixels.height();
                    qInfo("RMD_V10 mode=%d frames=60 cpuMs=%.3f peakMs=%.3f hits=%d builds=%d tilePixelsPct=%.2f fgPixelsPct=%.2f",
                          mode,total/60e6,maximum/1e6,layer?layer->hits:0,layer?layer->builds:0,
                          layer?100.*layer->texels/canvas:0.,100.*fg/canvas);
                    if (layer) {
                        qInfo("RMD_V11 mask=%d reserve=%d reused=%d prebuilt=%d deferred=%d",
                              HudScroll::discoverV11Mask(),int(layer->reserveTiles.size()),
                              layer->reverseHits,layer->prebuilt,layer->deferred);
                        layer->reverseHits=layer->prebuilt=layer->deferred=0;
                    }
                    count=0;total=maximum=fg=0;
                    if (layer) {layer->hits=layer->builds=0;layer->texels=0;}
                }
            }
#endif
#else
            paintLayer(foreground, dynamicRegion, m_engine->hudDynamicCommands(), false, foregroundPixels);
#endif
#ifdef RHINE_ANDROID_DIAG
            static thread_local int samples = 0;
            static thread_local qint64 totalNs = 0, totalCommands = 0;
            totalNs += layerClock.nsecsElapsed();
            totalCommands += (staticRegion.isEmpty() ? 0 : m_engine->hudStaticCommands().size()) +
                             (dynamicRegion.isEmpty() ? 0 : m_engine->hudDynamicCommands().size());
            if (++samples == 30) {
                qInfo("RMD_LAYERS meanMs=%.3f meanCommands=%.1f", totalNs / 30e6, totalCommands / 30.);
                totalNs = totalCommands = samples = 0;
            }
#endif
        }
        configure(background, pixels);
        configure(foreground, foregroundPixels);
        m_staticDirty = false;
        m_dynamicDirty = false;
        m_staticFullRepaint = false;
        m_fullRepaint = false;
        m_pendingStatic = QRectF();
        m_pendingDirty = QRectF();
        return root;
    }
    if (m_layeredNode) {
        // 分层 → 单层：节点形态变了，整棵重建（下一帧再画）。
        delete oldNode;
        oldNode = nullptr;
        m_layeredNode = false;
        m_fullRepaint = true;
        m_staticFullRepaint = true;
        m_dynamicDirty = true;
        m_staticDirty = true;
    }
    auto node = static_cast<QSGSimpleTextureNode *>(oldNode);
    auto texture = node ? static_cast<RhineRender::HudUploadTexture *>(node->texture())
                        : new RhineRender::HudUploadTexture(rhi);
    const bool resized = geometryChanged || texture->textureSize() != pixels;
    const QRect region =
        (m_dynamicDirty || resized) ? pixelRegion(m_pendingDirty, m_fullRepaint || resized, pixels) : QRect();
    if (!node) {
        node = new QSGSimpleTextureNode();
        node->setTexture(texture);
        node->setOwnsTexture(true);
    }
    if (!region.isEmpty()) {
        auto &stats = RhineRender::hudPaintStats();
        stats.paints.fetch_add(1, std::memory_order_relaxed);
        stats.dirtyPixels.fetch_add(quint64(region.width()) * quint64(region.height()),
                                    std::memory_order_relaxed);
        stats.canvasPixels.fetch_add(quint64(pixels.width()) * quint64(pixels.height()),
                                     std::memory_order_relaxed);
        // 单层路径整块都是动态层：把账记到动态侧，分层账本的空白才不会误导。
        stats.dynamicPaints.fetch_add(1, std::memory_order_relaxed);
        stats.dynamicDirtyPixels.fetch_add(quint64(region.width()) * quint64(region.height()),
                                           std::memory_order_relaxed);
        if (region == QRect(QPoint(0, 0), pixels)) {
            stats.fullCanvasPaints.fetch_add(1, std::memory_order_relaxed);
        } else {
            stats.partialPaints.fetch_add(1, std::memory_order_relaxed);
        }
        texture->paintRegion(pixels, region, [&](QPainter &painter) {
            painter.scale(double(pixels.width()) / logical.width(),
                          double(pixels.height()) / logical.height());
            paint(&painter);
        });
    }
    configure(node, pixels);
    // 单层路径没有静态层：把静态层的待绘状态一并清掉，否则 scheduleUpdate 会
    // 因为一个永远消费不掉的 m_staticDirty 而每帧都整窗重画。
    m_dynamicDirty = false;
    m_staticDirty = false;
    m_fullRepaint = false;
    m_staticFullRepaint = false;
    m_pendingDirty = QRectF();
    m_pendingStatic = QRectF();
    return node;
}
#endif
