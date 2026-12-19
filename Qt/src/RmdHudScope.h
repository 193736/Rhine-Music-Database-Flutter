#pragma once
#include <QtGlobal>
#if defined(Q_OS_ANDROID) && defined(RHINE_ANDROID_DIAG)
#include <QElapsedTimer>
#include <QDebug>
#include <QMutex>
#include <array>
namespace RhineRender {
// HUDv4 diagnostic timers. Sample copies and clears aggregate counters together.
struct HudV4Bin {
    qint64 count = 0, total = 0, peak = 0, over4 = 0, over8 = 0, over16 = 0;

    void add(qint64 ns) {
        ++count;
        total += ns;
        if (ns > peak) peak = ns;
        over4 += ns > 4000000;
        over8 += ns > 8333333;
        over16 += ns > 16666666;
    }
};

enum class HudV4Stage {
    Step, AppStep, Scene, Commands, Layout, Publish, Paint, UploadEnqueue,
    StepSetup, SceneCompare, SceneState, HudDiff, StateExport, HitExport,
    RowBuild, RowHit, RowBlit, RowLookup,
    HitRaw, HitConvert, HitCompare, HitModel, HitNotify,
    DiscoverModel, DiscoverArtwork, DiscoverLayout, DiscoverPaint,
    DiscoverTileLookup, DiscoverTileBuild, DiscoverTileBlit, Count
};
enum class HudV4Op { Text, Image, Clip, Fill, Other, Avatar, Rounded, ImageLookup, ImageScale, ImageDraw, Count };

struct HudV4Window {
    QMutex mutex;
    std::array<HudV4Bin, int(HudV4Stage::Count)> stages{};
    std::array<HudV4Bin, int(HudV4Op::Count)> ops{};
};

inline HudV4Window &hudV4Window() {
    static HudV4Window window;
    return window;
}

class HudV4Scope {
    HudV4Stage stage;
    QElapsedTimer timer;
public:
    explicit HudV4Scope(HudV4Stage stage) : stage(stage) { timer.start(); }
    void finish() {
        if (!timer.isValid()) return;
        const auto ns = timer.nsecsElapsed();
        timer.invalidate();
        auto &window = hudV4Window();
        QMutexLocker lock(&window.mutex);
        window.stages[int(stage)].add(ns);
    }
    ~HudV4Scope() { finish(); }
};

inline void emitHudV4Sample() {
    auto &window = hudV4Window();
    decltype(window.stages) stages;
    decltype(window.ops) ops;
    {
        QMutexLocker lock(&window.mutex);
        stages = window.stages;
        ops = window.ops;
        window.stages = {};
        window.ops = {};
    }
    const auto emitBin = [](const char *name, const HudV4Bin &bin) {
        if (bin.count == 0) return;
        qInfo("RMD_STAGE stage=%s n=%lld totalMs=%.3f peakMs=%.3f over4=%lld over8333us=%lld over16667us=%lld",
              name, qlonglong(bin.count), double(bin.total) / 1e6, double(bin.peak) / 1e6,
              qlonglong(bin.over4), qlonglong(bin.over8), qlonglong(bin.over16));
    };
    const char *const stageNames[] = {"step", "appStep", "sceneSample", "hudCommands",
                                    "hudLayout", "hudPublish", "paintRegion", "uploadEnqueue",
                                    "stepSetup", "sceneCompare", "sceneState", "hudDiff",
                                    "stateExport", "hitExport", "rowBuild", "rowHit",
                                    "rowFirstBlit", "rowLookup",
                                    "hitRaw", "hitConvert", "hitCompare", "hitModel", "hitNotify",
                                    "discoverModel", "discoverArtwork", "discoverLayout", "discoverPaint",
                                    "discoverTileLookup", "discoverTileBuild", "discoverTileBlit"};
    const char *const opNames[] = {"opText", "opImage", "opClip", "opFill", "opOther", "opAvatar30", "opRounded", "imageLookup", "imageScale", "imageDraw"};
    for (std::size_t i = 0; i < stages.size(); ++i) emitBin(stageNames[i], stages[i]);
    for (std::size_t i = 0; i < ops.size(); ++i) emitBin(opNames[i], ops[i]);
}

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
#define RMD_V4_SCOPE(var, stage) RhineRender::HudV4Scope var(RhineRender::HudV4Stage::stage)
#define RMD_V4_FINISH(var) var.finish()
#else
#define RMD_HUD_SCOPE(var, label) ((void)0)
#define RMD_HUD_FINISH(var) ((void)0)
#define RMD_V4_SCOPE(var, stage) ((void)0)
#define RMD_V4_FINISH(var) ((void)0)
#endif
