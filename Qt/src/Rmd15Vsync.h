#pragma once
#include "Rmd15.h"
#ifdef Q_OS_ANDROID
#include <QCoreApplication>
#include <QLibrary>
#include <QFuture>
#include <QDeadlineTimer>
#include <QVariant>
#include <atomic>
#include <ctime>
#include <cstdint>

namespace Rmd15 {
struct AndroidChoreographer;
inline qint64 monotonicNs() {
    timespec ts{};
    if (clock_gettime(CLOCK_MONOTONIC,&ts)!=0) return 0;
    return qint64(ts.tv_sec)*1000000000+ts.tv_nsec;
}

class VsyncPhase {
    using Callback = void (*)(int64_t,void *);
    using Post = void (*)(AndroidChoreographer *, Callback, void *);
    std::atomic<qint64> latest{0}, demandUntil{0};
    std::atomic<bool> pending{false}, unavailable{false};
    QLibrary android{QStringLiteral("libandroid.so")};
    Post post=nullptr;
    AndroidChoreographer *choreographer=nullptr;

    static void callback(int64_t time,void *data) {
        auto &s=*static_cast<VsyncPhase *>(data);
        s.latest.store(time,std::memory_order_relaxed);
        if (monotonicNs()<s.demandUntil.load(std::memory_order_relaxed)) {
            s.post(s.choreographer,callback,&s);
        } else {
            s.pending.store(false,std::memory_order_release);
        }
    }
public:
    void stop() { demandUntil.store(0,std::memory_order_relaxed); }
    int delay(qint64 period,qint64 workNs,int fallback) {
        const auto now=monotonicNs();
        if (!now || unavailable.load(std::memory_order_relaxed)) return fallback;
        demandUntil.store(now+200000000,std::memory_order_relaxed);
        if (!pending.exchange(true,std::memory_order_acq_rel)) {
            QNativeInterface::QAndroidApplication::runOnAndroidMainThread([this]() -> QVariant {
                using Get=AndroidChoreographer *(*)();
                const auto get=reinterpret_cast<Get>(android.resolve("AChoreographer_getInstance"));
                post=reinterpret_cast<Post>(android.resolve("AChoreographer_postFrameCallback64"));
                choreographer=get && post?get():nullptr;
                if (!choreographer) unavailable.store(true,std::memory_order_relaxed);
                if (choreographer && monotonicNs()<demandUntil.load(std::memory_order_relaxed))
                    post(choreographer,callback,this);
                else
                    pending.store(false,std::memory_order_release);
                return {};
            });
        }
        const auto stamp=latest.load(std::memory_order_relaxed);
        if (!stamp || now<stamp || now-stamp>=3*period) return fallback;
        // Estimate the next deadline from the Android callback timestamps.
        // Engine retains its timer, input and sleep policy.
        const auto lead=qBound<qint64>(2500000,workNs+1500000,period-1000000);
        qint64 launch=stamp+((now-stamp)/period+1)*period-lead;
        if (launch<=now) launch+=period;
        return qBound(1,int((launch-now+500000)/1000000),int((period+999999)/1000000));
    }
};
inline VsyncPhase &phase() {
    // Android callbacks may outlive individual windows.
    static auto *const instance=new VsyncPhase;
    return *instance;
}
}
#endif
