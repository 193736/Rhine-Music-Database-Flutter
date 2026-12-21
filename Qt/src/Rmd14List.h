#pragma once
// Included after RhineBands.h. No QSG or texture mutation until validation succeeds.
namespace {
template<class Lookup>
bool splitV14(V10Frame &f,const QJsonArray &a,QSize grid,QSizeF logical,Lookup image,int &page) {
    if (a.size()<7 || a.size()>3000 || logical.isEmpty()) return false;
    auto tag=[&](int i){return a.at(i).toArray().at(0).toString();};
    const auto clip=a.at(3).toArray(), scale=a.at(1).toArray();
    if (clip.size()!=8 || clip.at(5).toString()!="rmd14") return false;
    page=clip.at(7).toInt();
    if (tag(0)!="save" || tag(1)!="scale" || tag(2)!="save" || tag(3)!="clip" ||
        clip.at(1).toDouble()!=0 || clip.at(3).toDouble()!=393 || page<1 || page>4) return false;
    const double unit=scale.at(1).toDouble(), offset=clip.at(6).toDouble();
    if (!(unit>0 && unit==scale.at(2).toDouble()) || !std::isfinite(offset)) return false;
    const double k=logical.height()/1080.*unit;
    f.sx=k*grid.width()/logical.width(); f.sy=k*grid.height()/logical.height();
    if (!(f.sx>0 && f.sy>0 && f.sx<16 && f.sy<16)) return false;
    f.viewport=QRectF(0,clip.at(2).toDouble()*k,393*k,clip.at(4).toDouble()*k);
    if (f.viewport.isEmpty()) return false;
    V10Band b;
    double group=0,origin=0;
    auto flush=[&]() -> bool {
        if (b.ops.isEmpty()) return true;
        using namespace RhineRender::hud_dirty;
        QVector<Scope> stack{Scope{QRectF(0,-8192,393,16384),QTransform(),1.}};
        QRectF box;
        if (!collectRange(b.ops,0,b.ops.size(),&stack,&box) || stack.size()!=1 ||
            box.isEmpty() || box.top()<-4096 || box.bottom()>4096) return false;
        const double top=std::floor(box.top())-6, bottom=std::ceil(box.bottom())+6;
        b.size=QSize(qCeil(393*f.sx),qCeil((bottom-top)*f.sy));
        if (b.size.isEmpty() || b.size.width()>4096 || b.size.height()>4096) return false;
        b.rect=QRectF(0,(origin+top)*k,b.size.width()*logical.width()/grid.width(),
                      b.size.height()*logical.height()/grid.height());
        if (b.rect.intersects(f.viewport)) {
            f.pixels+=qint64(b.size.width())*b.size.height();
            if (f.pixels>4800000 || f.bands.size()>=24) return false;
            b.ops.prepend(QJsonArray{"translate",0,-top});
            f.bands.append(b);
        }
        b=V10Band{};
        return true;
    };
    int i=4;
    while (i<a.size() && tag(i)!="restore") {
        const int begin=i;
        int depth=0;
        do {
            if (i>=a.size()) return false;
            const auto op=tag(i++);
            if (op=="save") ++depth;
            else if (op=="restore") --depth;
            if (depth<0 || depth>1) return false;
        } while (depth);
        const int first=begin+(tag(begin)=="save"?1:0);
        if (first>=i) return false;
        const auto head=a.at(first).toArray();
        const int field=tag(first)=="translate" || tag(first)=="clip"?2:3;
        if (!head.at(field).isDouble()) return false;
        const double y=head.at(field).toDouble();
        const double bucket=std::floor((y+offset+0.001)/160.);
        const bool highlight=page==4 && begin<6 && tag(begin)=="fill";
        if (!b.ops.isEmpty() && (bucket!=group || page==4)) {
            if (!flush()) return false;
        }
        if (b.ops.isEmpty()) {group=bucket;origin=y;}
        bool local=false;
        for (int j=begin;j<i;++j) {
            auto c=a.at(j).toArray();
            const auto op=c.at(0).toString();
            if (c.last().isObject()) {
                if (!c.last().toObject().contains("rmdCommentCount")) return false;
                c.removeLast();
            }
            if (op=="save" || op=="restore") {}
            else if (op=="scale" || op=="path" || op=="fill-path") {
                if (!local) return false;
            } else {
                const bool transform=op=="translate";
                if ((transform || op=="clip") && tag(begin)!="save") return false;
                if (!(transform || op=="clip" || op=="text" || op=="image" ||
                      op=="rounded-image" || op=="fill" || op=="ellipse" ||
                      op=="ellipse-stroke")) return false;
                if (!local) {
                    const int idx=transform || op=="clip"?2:3;
                    if (!c.at(idx).isDouble()) return false;
                    c.replace(idx,std::round((c.at(idx).toDouble()-origin)*4096.)/4096.);
                }
                if (transform) local=true;
                if (op=="image" || op=="rounded-image") b.images.append(image(c.at(1).toString()));
            }
            b.ops.append(c);
        }
        if (highlight && !flush()) return false;
    }
    if (!flush() || f.bands.isEmpty() || i>=a.size()-1 || tag(i)!="restore") return false;
    f.fixed.append(a.at(0)); f.fixed.append(a.at(1));
    int depth=1;
    for (++i;i<a.size();++i) {
        const auto op=tag(i);
        if (op=="save") ++depth;
        if (op=="restore" && --depth<0) return false;
        f.fixed.append(a.at(i));
        if (op=="image" || op=="rounded-image")
            f.fixedImages.append(image(a.at(i).toArray().at(1).toString()));
    }
    return depth==0;
}
}
