#pragma once
#include "Rmd17.h"
#include <cstdio>
#include <atomic>
namespace Rmd18 {
inline int option(const char *name,int fallback,int high) {
#ifdef Q_OS_ANDROID
    char buf[PROP_VALUE_MAX]={};
    __system_property_get(name,buf);
    char *tail=nullptr;
    const auto v=std::strtol(buf,&tail,10);
    return buf[0] && tail && !*tail && v>=0 && v<=high ? int(v) : fallback;
#else
    Q_UNUSED(name); Q_UNUSED(high); return fallback;
#endif
}
inline int mode() {
    static const int m=option("debug.rhine.hud18",0,7);
    return m;
}
inline bool decouple(){return (mode()&2) && (Rmd17::mask()&1);}
inline void mark(const char *stage,qint64 a=0,qint64 b=0,qint64 c=0,qint64 d=0) {
    if (!(mode()&1)) return;
    char label[126];
    std::snprintf(label,sizeof label,"R18.%s:%lld:%lld:%lld:%lld",stage,
                  (long long)a,(long long)b,(long long)c,(long long)d);
    Rmd16::begin(label);
    Rmd16::end();
}
// GUI-only sequence state. Content revisions are sampled on the consuming item.
struct Gui {qint64 event=0,stamp=0,drag=0,tick=0,applied=0;};
inline Gui &gui(){static thread_local Gui g;return g;}
inline void drag(bool immediate) {
    auto &g=gui();++g.drag;
    mark("drag",g.drag,g.event,g.stamp,immediate);
    if(immediate)g.applied=g.drag;
}
}
