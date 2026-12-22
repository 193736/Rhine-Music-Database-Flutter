#pragma once
#include <QtGlobal>
#ifdef Q_OS_ANDROID
#include "Rmd15.h"
#include <QLibrary>
namespace Rmd16 {
inline bool swapped() {
    static const bool enabled=[] {
        char prop[PROP_VALUE_MAX]={};
        __system_property_get("debug.rhine.hud16",prop);
        return prop[0]=='1' && !prop[1] && !(Rmd15::mask() & 16);
    }();
    return enabled;
}
struct Api {
    QLibrary lib{QStringLiteral("libandroid.so")};
    using Begin=void (*)(const char *);
    using End=void (*)();
    Begin begin=reinterpret_cast<Begin>(lib.resolve("ATrace_beginSection"));
    End end=reinterpret_cast<End>(lib.resolve("ATrace_endSection"));
};
inline Api &api(){ static Api a; return a; }
inline void begin(const char *s){auto &a=api();if(a.begin && a.end)a.begin(s);}
inline void end(){auto &a=api();if(a.begin && a.end)a.end();}
struct Scope {
    explicit Scope(const char *s){begin(s);}
    ~Scope(){end();}
};
}
#else
namespace Rmd16 {
inline void begin(const char *){}
inline void end(){}
struct Scope { explicit Scope(const char *){} };
}
#endif
