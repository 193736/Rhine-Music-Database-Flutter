#pragma once
#include <QtGlobal>
#ifdef Q_OS_ANDROID
#include <sys/system_properties.h>
#include "Rmd14.h"
namespace RmdV13 {
inline int mask() {
    static const int value=[] {
        char prop[PROP_VALUE_MAX]={};
        __system_property_get("debug.rhine.hud13",prop);
        return prop[0]>='0' && prop[0]<='7' && !prop[1] ? int(prop[0]-'0') : (Rmd14::mt()?2:7);
    }();
    return value;
}
}
#endif
