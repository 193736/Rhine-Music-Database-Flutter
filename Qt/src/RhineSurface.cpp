#include "RhineSurface.h"
#include "Rmd18.h"
#include "RmdV13.h"
#include <QQuickWindow>
#include <QElapsedTimer>
#include <QSGSimpleTextureNode>
#include <QSGTransformNode>
#include <QPainter>
#include <QtMath>
#include "render/HudUploadTexture.h"
#include "render/HudDirtyRect.h"
#include "RhineBands.h"
#include "Rmd14.h"
#include "Rmd15.h"
#include "Rmd14List.h"
#include <QSGRendererInterface>
#include <unistd.h>
#include <sys/syscall.h>

namespace {
struct Plane final : QSGSimpleTextureNode {
    QJsonArray previous;
    QList<qint64> images;
    QStringList imageKeys;
    int paints14=0, fast14=0;
    quint64 bytes14=0, uploads14=0;
    void sample14(const char *plane) {
#ifdef RHINE_ANDROID_DIAG
        auto *tx=static_cast<RhineRender::HudUploadTexture*>(texture());
        const auto bytes=tx->v14Bytes(), uploads=tx->v14Uploads();
        qInfo("RMD_V14 plane=%s draws=%d fast=%d queuedBytes=%llu queuedUploads=%llu",
              plane,paints14,fast14,static_cast<unsigned long long>(bytes-bytes14),
              static_cast<unsigned long long>(uploads-uploads14));
        bytes14=bytes; uploads14=uploads;
        paints14=fast14=0;
#else
        Q_UNUSED(plane);
#endif
    }
    QSizeF lastSize;
    explicit Plane(QRhi *rhi) {
        setTexture(new RhineRender::HudUploadTexture(rhi));
        setOwnsTexture(true);
        setFiltering(QSGTexture::Linear);
    }
    template<class Draw,class Lookup>
    qint64 commit(const QJsonArray &ops, QSize grid, QSizeF size, Draw draw, Lookup image, const QList<qint64> *known=nullptr) {
        const double stageScale=size.height()/1080.;
        const double sx=grid.width()/size.width(), sy=grid.height()/size.height();
        auto texture=static_cast<RhineRender::HudUploadTexture*>(this->texture());
        const bool fast=(Rmd14::mode()&8) && !known;
        if (fast && lastSize==size && texture->textureSize()==grid &&
            imageKeys.size()==images.size() && previous==ops) {
            bool same=true;
            for (qsizetype i=0;i<imageKeys.size();++i)
                if (image(imageKeys.at(i))!=images.at(i)) {same=false;break;}
            if (same) {
#ifdef RHINE_ANDROID_DIAG
                ++fast14;
#endif
                return 0;
            }
        }
        QStringList nextKeys;
        QList<qint64> keys;
        if (known) keys=*known;
        else for (const auto &v:ops) {
            auto c=v.toArray();
            const auto op=c.at(0).toString();
            if (op=="image" || op=="rounded-image") {
                const auto key=c.at(1).toString();
                if (fast) nextKeys.append(key);
                keys.append(image(key));
            }
        }
        // Diff against the last frame actually consumed, never an intermediate GUI tick.
        const QRect canvas(QPoint(),grid);
        QRect area=canvas;
        if (lastSize==size && texture->textureSize()==grid && keys==images) {
            const auto d=RhineRender::hudDirtyRect(previous,ops,QSizeF(size.width()/stageScale,1080.));
            if (d.equal) return 0;
            if (!(Rmd15::mask() & 32) && !d.full && !d.rect.isEmpty()) {
                QRectF r(d.rect.x()*stageScale,d.rect.y()*stageScale,
                         d.rect.width()*stageScale,d.rect.height()*stageScale);
                auto pad=r.adjusted(-2,-2,2,2);
                const QRect part=QRectF(pad.x()*sx,pad.y()*sy,pad.width()*sx,pad.height()*sy)
                                      .toAlignedRect().intersected(canvas);
                if (!part.isEmpty()) area=part;
            }
        }
        texture->paintRegion(grid,area,[&](QPainter &p){
            p.scale(sx*stageScale,sy*stageScale);
            draw(&p,ops);
        });
        setRect(QRectF(QPointF(),size));
        setSourceRect(QRectF(QPointF(),QSizeF(grid)));
        markDirty(QSGNode::DirtyMaterial);
        previous=ops; images=keys; lastSize=size;
        imageKeys=nextKeys;
#ifdef RHINE_ANDROID_DIAG
        ++paints14;
#endif
        return qint64(area.width())*area.height();
    }
};
struct SurfaceRoot final : QSGTransformNode {
    Plane *back=nullptr,*front=nullptr;
    V10Layer *rails=nullptr;
    bool layered;
    int lastKind=-1;
    double scale14=-1;
    int count=0;
    qint64 elapsed=0,peak=0,pixels=0;
    explicit SurfaceRoot(QRhi *rhi,bool split):layered(split) {
        if (split) {back=new Plane(rhi);appendChildNode(back);}
        front=new Plane(rhi);appendChildNode(front);
    }
    void dropRails() {
        if (rails) {removeChildNode(rails); delete rails; rails=nullptr;}
    }
};
}
RhineSurface::RhineSurface(QQuickItem *p):QQuickItem(p) {setFlag(ItemHasContents);}
void RhineSurface::setEngine(Engine *e) {
    if (m_engine==e) return;
    if (m_engine) disconnect(m_engine.data(),nullptr,this,nullptr);
    m_engine=e;
    if (e) connect(e,&Engine::hudUpdated,this,&RhineSurface::invalidate);
    m_reset=true;
    emit engineChanged();
    invalidate();
}
void RhineSurface::invalidate() {
#ifdef RHINE_ANDROID_DIAG
    ++m_v13Publish;
    if (auto e=engine()) Rmd18::mark("publish",m_v13Publish,e->hudRevision(),
                                       Rmd18::gui().tick,Rmd18::gui().applied);
#endif
    // Host owns a mutable image cache. Snapshot shared QImage handles on the GUI thread.
    QHash<QString,QImage> next;
    if (auto e=engine()) {
        for (const auto &value:e->commands()) {
            const auto op=value.toArray();
            const auto tag=op.at(0).toString();
            if (tag=="image" || tag=="rounded-image") {
                const auto key=op.at(1).toString();
                if (!next.contains(key)) next.insert(key,e->host.image(key));
            }
        }
    }
    m_images.swap(next);
    update();
    // update() already schedules a window update. Keep the original fallback
    // outside portrait Discover and for control runs.
    if (window() && (!(RmdV13::mask() & 4) || width()>=height() || !engine() ||
        engine()->state().value("modal").toString()!="discover")) window()->update();
}
void RhineSurface::geometryChange(const QRectF &a,const QRectF &b) {
    QQuickItem::geometryChange(a,b);
    if (a.size()!=b.size()) invalidate();
}
QSGNode *RhineSurface::updatePaintNode(QSGNode *old,UpdatePaintNodeData *) {
    auto e=engine();
    auto win=window();
    auto rhi=win?win->rhi():nullptr;
    const QSizeF logical(width(),height());
    if (!rhi || !e || logical.isEmpty()) {delete old;return nullptr;}
    QElapsedTimer timer;
    timer.start();
#ifdef RHINE_ANDROID_DIAG
    Rmd18::mark("consume",m_v13Publish,e->hudRevision(),e->sceneRevision());
#endif
    const bool split=e->hudLayered();
    auto root=static_cast<SurfaceRoot*>(old);
    if (!root || m_reset || root->layered!=split) {
        delete root;
        root=new SurfaceRoot(rhi,split);
#ifdef RHINE_ANDROID_DIAG
        qInfo("RMD_V14 mask=%d v13=%d mt=%d renderTid=%ld api=%d",Rmd14::mode(),
              RmdV13::mask(),int(Rmd14::mt()),long(syscall(__NR_gettid)),
              int(win->rendererInterface()->graphicsApi()));
#endif
        m_reset=false;
    }
    const int pct=qEnvironmentVariableIntValue("RHINE_HUD_TEXTURE_SCALE");
    auto grid=[&](double base){
        const double factor=win->effectiveDevicePixelRatio()*(pct>=50 && pct<=100?pct*.01:base);
        return QSize(qMax(1,qRound(width()*factor)),qMax(1,qRound(height()*factor)));
    };
    auto getImage=[&](const QString &key){return m_images.value(key).cacheKey();};
    auto draw=[&](QPainter *p,const QJsonArray &ops){
        e->glyphs()->commands(*p,ops,[this](QString key){return m_images.value(key);},true);
    };
    const QSize frontGrid=grid(split?.64:.80);
    if (split) root->pixels+=root->back->commit(e->hudStaticCommands(),grid(.80),logical,draw,getImage);
    const auto &commands=split?e->hudDynamicCommands():e->commands();
    V10Frame frame;
    bool retained=false;
    int page14=0;
    bool parsed=false;
    const double fontScale14=e->glyphs()->textScale();
    if (split && width()<height() && v10Enabled()) {
        if (e->state().value("modal").toString()=="discover")
            parsed=frame.split(commands,frontGrid,logical,getImage);
        else if ((Rmd14::mode()&18) && fontScale14==1.)
            parsed=splitV14(frame,commands,frontGrid,logical,getImage,page14);
    }
    if (root->lastKind!=page14 || root->scale14!=fontScale14) {
        root->dropRails();
        root->lastKind=page14;
        root->scale14=fontScale14;
    }
    if (parsed) {
        if (!root->rails) {
            root->rails=new V10Layer;
            root->insertChildNodeBefore(root->rails,root->front);
        }
        retained=root->rails->sync(frame,win,draw);
    }
    if (!retained) root->dropRails();
    // split() already collected the image revisions in fixed-command order.
    const auto known = retained && (RmdV13::mask() & 4) ? &frame.fixedImages : nullptr;
    root->pixels+=root->front->commit(retained?frame.fixed:commands,frontGrid,logical,draw,getImage,known);
#ifdef RHINE_ANDROID_DIAG
    // updatePaintNode runs during Qt sync, with the GUI thread blocked.
    if (m_v13Publish>m_v13Consumed)
        m_v13Merged+=m_v13Publish-m_v13Consumed-1;
    m_v13Consumed=m_v13Publish;
    const auto ns=timer.nsecsElapsed();
    root->elapsed+=ns; root->peak=qMax(root->peak,ns);
    if (++root->count==60) {
        qInfo("RMD_V13 sync mask=%d serial=%llu merged=%llu",RmdV13::mask(),
              static_cast<unsigned long long>(m_v13Consumed),static_cast<unsigned long long>(m_v13Merged));
        m_v13Merged=0;
        auto r=root->rails;
        if (root->back) root->back->sample14("static");
        root->front->sample14("front");
        qInfo("RMD_V14 list=%d retained=%d tileBytesEstimate=%llu reverse=%d deferred=%d",
              page14,int(retained),static_cast<unsigned long long>(r?r->texels*4:0),
              r?r->reverseHits:0,r?r->deferred:0);
        qInfo("RMD_V12 surface frames=60 layered=%d rails=%d cpuMs=%.3f peakMs=%.3f pixels=%.0f hits=%d builds=%d",
              int(split),int(retained),root->elapsed/60e6,root->peak/1e6,
              (root->pixels+(r?r->texels:0))/60.,r?r->hits:0,r?r->builds:0);
        if (r) {
            r->hits=r->builds=r->reverseHits=r->prebuilt=r->deferred=0;
            r->texels=0;
        }
        root->count=0; root->elapsed=root->peak=root->pixels=0;
    }
#endif
    return root;
}
