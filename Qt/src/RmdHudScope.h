#pragma once
#include <QtGlobal>
#if defined(Q_OS_ANDROID) && defined(RHINE_ANDROID_DIAG)
#include <QElapsedTimer>
#include <QDebug>
namespace RhineRender {
class HudSlowScope final {
    QElapsedTimer timer;
    const char *name;
public:
    explicit HudSlowScope(const char *label) : name(label) { timer.start(); }
    void finish() {
        if (!timer.isValid()) return;
        const auto ns = timer.nsecsElapsed();
        timer.invalidate();
        if (ns >= 16000000)
            qInfo("RMD_SLOW stage=%s ms=%.3f", name, double(ns)/1e6);
    }
    ~HudSlowScope() { finish(); }
};
}
#define RMD_HUD_SCOPE(var, label) RhineRender::HudSlowScope var(label)
#define RMD_HUD_FINISH(var) var.finish()
#else
#define RMD_HUD_SCOPE(var, label) ((void)0)
#define RMD_HUD_FINISH(var) ((void)0)
#endif
