#include "Rmd18.h"
#pragma once
#ifdef Q_OS_ANDROID
#include "HudScroll.h"
#include "render/HudDirtyRect.h"
#include <QSGClipNode>
#include <QSGGeometry>
#include <QSGTexture>
#include <QJsonObject>
#include <sys/system_properties.h>
#include <cmath>
#include <utility>
namespace {
bool v10Enabled() {
#ifdef RHINE_ANDROID_DIAG
    char mode[PROP_VALUE_MAX] = {};
    __system_property_get("debug.rhine.hud10", mode);
    if (mode[0] == '0') return false;
#endif
    return true;
}
struct V10Band {
    bool warm = false;
    QJsonArray ops;
    QList<qint64> images;
    QRectF rect;
    QSize size;
};
struct V10Frame {
    QList<V10Band> bands, nearby;
    bool cacheRails = (HudScroll::discoverV11Mask() & 2) != 0;
    QJsonArray fixed;
    QList<qint64> fixedImages;
    QRectF viewport;
    double sx = 0, sy = 0;
    qint64 pixels = 0;

    // Only accept the balanced compact discover stream produced by ResponsiveHudLayout.
    template<class Lookup>
    bool split(const QJsonArray &a, QSize grid, QSizeF logical, Lookup image) {
        if (a.size() < 7 || a.size() > 3000) return false;
        auto op = [&](int i) { return a.at(i).toArray().at(0).toString(); };
        if (op(0)!="save" || op(1)!="scale" || op(2)!="save" || op(3)!="clip") return false;
        const auto scale = a.at(1).toArray(), clip = a.at(3).toArray();
        const double unit = scale.at(1).toDouble();
        if (!(unit>0 && unit==scale.at(2).toDouble()) || clip.size()!=5 ||
            clip.at(1).toDouble()!=0 || clip.at(3).toDouble()!=393) return false;
        const double k=logical.height()/1080.*unit;
        sx=k*grid.width()/logical.width();
        sy=k*grid.height()/logical.height();
        if (!(sx>0 && sy>0 && sx<16 && sy<16)) return false;
        viewport=QRectF(0,clip.at(2).toDouble()*k,393*k,clip.at(4).toDouble()*k);
        if (viewport.isEmpty()) return false;
        int i=4;
        while (i<a.size() && op(i)!="restore") {
            if (bands.size()>=20) return false;
            const bool rail=op(i)=="save";
            if (rail) {
                if (i+1>=a.size() || op(i+1)!="clip") return false;
                const auto rc=a.at(i+1).toArray();
                if (rc.at(1).toDouble()!=20 || rc.at(3).toDouble()!=353 ||
                    rc.at(2).toDouble()>clip.at(2).toDouble() ||
                    rc.at(2).toDouble()+rc.at(4).toDouble()+.001 <
                       clip.at(2).toDouble()+clip.at(4).toDouble()) return false;
                i+=2;
            }
            V10Band b;
            double origin=0, low=0, high=0;
            bool anchored=false;
            int depth=0;
            for (;i<a.size();++i) {
                auto c=a.at(i).toArray();
                const auto name=c.at(0).toString();
                if (!depth && (name=="restore" || (!rail && name=="save"))) break;
                if (name=="save") ++depth;
                else if (name=="restore") --depth;
                else if (name=="fill" || name=="image" || name=="text" ||
                         name=="clip" || name=="translate") {
                    const int yi=(name=="clip" || name=="translate") ? 2 : 3;
                    if (c.size()<=yi || !c.at(yi).isDouble()) return false;
                    if (name=="fill" && c.last().isObject()) {
                        if (!c.last().toObject().contains("rmdDiscoverCard")) return false;
                        c.removeLast(); // V8 tile metadata contains absolute coordinates.
                    }
                    const double y=c.at(yi).toDouble();
                    if (!anchored) { origin=y; anchored=true; }
                    const double rel=std::round((y-origin)*4096.)/4096.;
                    c.replace(yi,rel);
                    if (name=="image") b.images.append(image(c.at(1).toString()));
                    else {
                        const double h=name=="translate"?32.:
                            name=="text"?c.at(4).toDouble()*2.:c.at(yi+2).toDouble();
                        low=qMin(low,rel);
                        high=qMax(high,rel+h);
                    }
                } else if (name!="scale" && name!="path" && name!="fill-path") return false;
                b.ops.append(c);
            }
            if (depth || i>=a.size()) return false;
            if (rail) ++i;
            if (!anchored) continue;
            low=std::floor(low)-5;
            high=std::ceil(high)+5;
            if (!(high>low && high-low<=1200)) return false;
            b.size=QSize(qCeil(393*sx),qCeil((high-low)*sy));
            pixels+=qint64(b.size.width())*b.size.height();
            if (pixels>6000000 || b.size.width()>4096 || b.size.height()>4096) return false;
            b.rect=QRectF(0,(origin+low)*k,b.size.width()*logical.width()/grid.width(),
                          b.size.height()*logical.height()/grid.height());
            b.warm = !b.rect.intersects(viewport);
            if (b.warm && !(rail && cacheRails)) continue;
            if (rail) b.ops.prepend(QJsonArray{"clip",20,low,353,high-low});
            b.ops.prepend(QJsonArray{"translate",0,-low});
            if (b.warm) nearby.append(b);
            else bands.append(b);
        }
        if (bands.isEmpty() || i>=a.size()-1 || op(i)!="restore") return false;
        // Visible content always wins. At most one speculative raster per sync.
        if (cacheRails) bands.append(nearby);
        fixed.append(a.at(0)); fixed.append(a.at(1));
        int balance=1;
        for (++i;i<a.size();++i) {
            const auto name=op(i);
            if (name=="save") ++balance;
            if (name=="restore" && --balance<0) return false;
            fixed.append(a.at(i));
            if (name=="image" || name=="rounded-image")
                fixedImages.append(image(a.at(i).toArray().at(1).toString()));
        }
        return balance==0;
    }
};
struct V10Tile final : QSGSimpleTextureNode {
    V10Band key;
};
struct V10Layer final : QSGClipNode {
    QJsonArray fixed;
    QList<qint64> fixedImages;
    double sx=0,sy=0;
    // Detached nodes are exclusively owned here, never by the GUI thread.
    QList<V10Tile*> reserveTiles;
    int reverseHits=0, prebuilt=0, deferred=0;
    void clearReserve() {
        while (!reserveTiles.isEmpty()) delete reserveTiles.takeLast();
    }
    ~V10Layer() override { clearReserve(); }
    void park(V10Tile *node) {
        reserveTiles.prepend(node);
        qint64 px=0;
        for (int i=0;i<reserveTiles.size();++i) {
            const auto size=reserveTiles.at(i)->key.size;
            px+=qint64(size.width())*size.height();
            if (i>=6 || px>1800000) {
                while (reserveTiles.size()>i) delete reserveTiles.takeLast();
                break;
            }
        }
    }
    int hits=0,builds=0;
    qint64 texels=0;
    template<class Paint>
    bool sync(const V10Frame &f,QQuickWindow *win,Paint paint) {
        if (!geometry()) {
            setGeometry(new QSGGeometry(QSGGeometry::defaultAttributes_Point2D(),4));
            setFlag(QSGNode::OwnsGeometry);
            setIsRectangular(true);
        }
        if (clipRect()!=f.viewport) {
            setClipRect(f.viewport);
            QSGGeometry::updateRectGeometry(geometry(),f.viewport);
            markDirty(QSGNode::DirtyGeometry);
        }
        const bool sameScale=sx==f.sx && sy==f.sy;
        if (!f.cacheRails || !sameScale) clearReserve();
        bool rasterized=false;
        QElapsedTimer budget;
        if (f.cacheRails) budget.start();
        QList<V10Tile*> old, next;
        for (auto n=firstChild();n;n=n->nextSibling()) old.append(static_cast<V10Tile*>(n));
        for (const auto &b:f.bands) {
            V10Tile *tile=nullptr;
            if (sx==f.sx && sy==f.sy) {
                for (int j=0;j<old.size();++j) {
                    const auto &key=old.at(j)->key;
                    if (key.size==b.size && key.images==b.images && key.ops==b.ops) {
                        tile=old.takeAt(j); ++hits; break;
                    }
                }
            }
            if (!tile && f.cacheRails) {
                for (int j=0;j<reserveTiles.size();++j) {
                    const auto &key=reserveTiles.at(j)->key;
                    if (key.size==b.size && key.images==b.images && key.ops==b.ops) {
                        tile=reserveTiles.takeAt(j);
                        appendChildNode(tile);
                        ++hits; ++reverseHits;
                        break;
                    }
                }
            }
            if (!tile && b.warm && (rasterized || budget.nsecsElapsed()>1200000 ||
                    qint64(b.size.width())*b.size.height()>560000)) {
                ++deferred;
                continue;
            }
            if (!tile) {
                QImage img(b.size,QImage::Format_ARGB32_Premultiplied);
                if (img.isNull()) return false;
                img.fill(Qt::transparent);
                QPainter p(&img);
                if (!p.isActive()) return false;
                p.setRenderHints(QPainter::Antialiasing|QPainter::TextAntialiasing|QPainter::SmoothPixmapTransform);
                p.scale(f.sx,f.sy);
                paint(&p,b.ops);
                p.end();
                auto tex=win->createTextureFromImage(img);
                if (!tex) return false;
                tile=new V10Tile;
                tile->key=b;
                tile->setTexture(tex);
                tile->setOwnsTexture(true);
                tile->setFiltering(QSGTexture::Linear);
                appendChildNode(tile);
                rasterized=true;
                if (b.warm) ++prebuilt;
                Rmd18::mark("tile",img.sizeInBytes(),b.warm);
                ++builds; texels+=qint64(img.width())*img.height();
            }
            if (tile->rect()!=b.rect) tile->setRect(b.rect);
            next.append(tile);
        }
        for (auto n:old) {
            removeChildNode(n);
            if (f.cacheRails && sameScale) park(n);
            else delete n;
        }
        auto cursor=firstChild();
        for (auto n:next) {
            if (n!=cursor) { removeChildNode(n); insertChildNodeBefore(n,cursor); }
            cursor=n->nextSibling();
        }
        sx=f.sx; sy=f.sy;
        return true;
    }
};
}
#endif
