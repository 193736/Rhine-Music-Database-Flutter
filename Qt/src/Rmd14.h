#pragma once
#ifdef Q_OS_ANDROID
#include <sys/system_properties.h>
#include <cstring>
#include <cstdlib>
#include <QJsonArray>
namespace Rmd14 {
inline bool mt() {
    static const bool result=[]{
        char a[PROP_VALUE_MAX]={}, b[PROP_VALUE_MAX]={};
        __system_property_get("ro.soc.model",a);
        __system_property_get("ro.board.platform",b);
        return !std::strcmp(a,"MT6993") || !std::strcmp(b,"mt6993");
    }();
    return result;
}
inline int mode() {
    static const int value=[]{
        char s[PROP_VALUE_MAX]={};
        __system_property_get("debug.rhine.hud14",s);
        char *end=nullptr;
        const auto val=std::strtol(s,&end,10);
        if (s[0] && end && !*end && val>=0 && val<=31) return int(val);
        return mt()?15:0;
    }();
    return value;
}
// Attach only to the outer content clip. Glyphs reads the first five fields.
inline void mark(QJsonArray &cmd,double offset,int page) {
    if (!(mode() & (page==4?16:2)) || cmd.isEmpty()) return;
    auto c=cmd.last().toArray();
    if (c.size()!=5 || c.at(0).toString()!="clip") return;
    c.append("rmd14");
    c.append(offset);
    c.append(page);
    cmd.replace(cmd.size()-1,c);
}
}
#endif
