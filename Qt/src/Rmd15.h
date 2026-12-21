#pragma once
#include <QtGlobal>
#ifdef Q_OS_ANDROID
#include <sys/system_properties.h>
#include <cstdlib>

namespace Rmd15 {
inline int mask() {
    static const int result = [] {
        char value[PROP_VALUE_MAX] = {};
        __system_property_get("debug.rhine.hud15", value);
        char *end = nullptr;
        const auto parsed = std::strtol(value, &end, 10);
        return value[0] && end && !*end && parsed >= 0 && parsed <= 63 ? int(parsed) : 15;
    }();
    return result;
}
}
#endif
