#pragma once
#include "Rmd14.h"
#include <QLibrary>
#include <QDebug>
#include <unistd.h>
#include <sys/syscall.h>
#include <cstdint>
struct APerformanceHintManager;
struct APerformanceHintSession;
#include <android/thermal.h>
namespace Rmd14 {
class Session {
    using Manager=APerformanceHintManager;
    using Hint=APerformanceHintSession;
    using Thermal=AThermalManager;
    QLibrary lib{QStringLiteral("libandroid.so")};
    Manager *mgr=nullptr;
    Hint *session=nullptr;
    Thermal *thermal=nullptr;
    Hint *(*create)(Manager*,const int32_t*,size_t,int64_t)=nullptr;
    int (*report)(Hint*,int64_t)=nullptr;
    void (*closeHint)(Hint*)=nullptr;
    AThermalStatus (*status)(Thermal*)=nullptr;
    void (*release)(Thermal*)=nullptr;
    bool tried=false,ready=false,hot=true;
    qint64 lastThermal=-2000000000LL,lastReport=0,minRate=0;
    int reports=0;
    void init() {
        tried=true;
        auto get=reinterpret_cast<Manager*(*)()>(lib.resolve("APerformanceHint_getManager"));
        auto rate=reinterpret_cast<int64_t(*)(Manager*)>(lib.resolve("APerformanceHint_getPreferredUpdateRateNanos"));
        create=reinterpret_cast<decltype(create)>(lib.resolve("APerformanceHint_createSession"));
        report=reinterpret_cast<decltype(report)>(lib.resolve("APerformanceHint_reportActualWorkDuration"));
        closeHint=reinterpret_cast<decltype(closeHint)>(lib.resolve("APerformanceHint_closeSession"));
        auto acquire=reinterpret_cast<Thermal*(*)()>(lib.resolve("AThermal_acquireManager"));
        status=reinterpret_cast<decltype(status)>(lib.resolve("AThermal_getCurrentThermalStatus"));
        release=reinterpret_cast<decltype(release)>(lib.resolve("AThermal_releaseManager"));
        if (get && rate && create && report && closeHint && acquire && status && release) {
            mgr=get();
            thermal=acquire();
            if (mgr) minRate=rate(mgr);
            ready=mgr && thermal && minRate>0;
        }
        qInfo()<<"RMD_V14 adpf available"<<ready<<"preferredNs"<<minRate;
    }
public:
    void stop() {
        if (session) {closeHint(session);session=nullptr;}
        lastReport=0;
    }
    ~Session() {stop();if (thermal) release(thermal);}
    void prepare() {
        if (!tried && mt() && (mode()&1)) init();
    }
    void before(qint64 now,bool active) {
        if (!active || !mt() || !(mode()&1)) {stop();return;}
        if (!tried) init();
        if (!ready) return;
        if (now-lastThermal>=1000000000LL || now<lastThermal) {
            const int level=static_cast<int>(status(thermal));
            hot=level<0 || level>=2;
            lastThermal=now;
        }
        if (hot) {stop();return;}
        if (!session) {
            const int32_t tid=static_cast<int32_t>(syscall(__NR_gettid));
            session=create(mgr,&tid,1,5500000LL);
            if (!session) ready=false;
            qInfo()<<"RMD_V14 adpf session"<<bool(session)<<"guiTid"<<tid<<"targetNs"<<5500000;
        }
    }
    void after(qint64 now,qint64 ns) {
        if (!session || ns<=0 || (lastReport && now-lastReport<minRate)) return;
        lastReport=now;
        if (report(session,ns)!=0) {stop();ready=false;qWarning("RMD_V14 adpf disabled after report error");}
        else if (++reports%120==1) qInfo()<<"RMD_V14 reports"<<reports<<"stepNs"<<ns;
    }
};
inline Session &gui() { static thread_local Session s; return s; }
}
