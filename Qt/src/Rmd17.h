#pragma once
#include "Rmd16.h"
namespace Rmd17 {
inline int mask() {
#ifdef Q_OS_ANDROID
    static const int value=[] {
        char prop[PROP_VALUE_MAX]={};
        __system_property_get("debug.rhine.hud17",prop);
        char *end=nullptr;
        const auto m=std::strtol(prop,&end,10);
        return prop[0] && end && !*end && m>=0 && m<=15 ? int(m) : 0;
    }();
    return value;
#else
    return 0;
#endif
}
}
