#include "AndroidWindow.h"
#include "AndroidMediaSession.h"
#include "Engine.h"
#include <QAccessible>
#include <QCoreApplication>
#include <QDebug>
#include <QGuiApplication>
#include <QJniObject>
#include <QMetaObject>
#include <QPointer>
#include <QQuickWindow>
#include <QTimer>
#include <QWindow>
#include <atomic>
#include <QtGlobal>
#include <functional>

namespace {
std::function<void()> resumeWindow;

// 帧心跳：只有真正 present 过一帧才会 +1。Java 侧的 MainActivity 在 onResume
// 后等一小段时间比对它——没变说明 Surface 没接上（有声音、全黑的现场），
// 这时候只有重建 Activity 能把 Qt 的窗口/渲染线程从死状态里救回来。
std::atomic<int> frameTicks{0};

void updateAndroidRenderOrientation(QWindow *window) {
    const int width = window->width();
    const int height = window->height();
    const bool portrait = height > 0 && double(width) / height < 1.05;
    qputenv("RHINE_RENDER_PORTRAIT", portrait ? "1" : "0");
}

/** 恢复可见的系统栏；窗口形态的 SDK 分支由 Java 桥统一处理。 */
void applyWindowShape() {
    const QJniObject activity(QNativeInterface::QAndroidApplication::context());
    if (!activity.isValid()) {
        qWarning("Android: 取不到 Activity，系统栏设置未下发");
        return;
    }
    QJniObject::callStaticMethod<void>("rhine/music/database/RhineWindowBridge",
                                       "configureWindow", "(Landroid/app/Activity;)V", activity);
}

/**
 * QAccessible::updateAccessibility() 会优先调用这个 handler 并直接 return，
 * 不再把事件交给 QAndroidPlatformAccessibility::notifyAccessibilityUpdate()。
 * 这是最终闸门：Java 侧 QtNativeAccessibility.setActive(true) 随时可能把
 * QPlatformAccessibility 的 m_active 改回 true，但它碰不到这个全局函数指针。
 */
void swallowAccessibilityUpdate(QAccessibleEvent *) {}
}

void revealAndroidSystemBars() {
    const QJniObject activity(QNativeInterface::QAndroidApplication::context());
    if (!activity.isValid()) {
        return;
    }
    QJniObject::callStaticMethod<void>("rhine/music/database/RhineWindowBridge",
                                       "revealSystemBars", "(Landroid/app/Activity;)V", activity);
}

/**
 * Qt can miss ApplicationActive when an Android permission dialog closes over
 * the same Activity. MainActivity::onResume calls this JNI entrypoint so the
 * native window is restored directly after the modal returns.
 */
extern "C" JNIEXPORT jint JNICALL Java_rhine_music_database_RhineWindowBridge_frameTicks(JNIEnv *, jclass) {
    return frameTicks.load(std::memory_order_relaxed);
}

extern "C" JNIEXPORT void JNICALL Java_rhine_music_database_RhineWindowBridge_resume(JNIEnv *, jclass) {
    QMetaObject::invokeMethod(
        qApp,
        [] {
            if (resumeWindow) {
                resumeWindow();
            }
        },
        Qt::QueuedConnection);
}

bool saveAndroidAppMode(const QString &mode) {
    if (mode != QLatin1String("full") && mode != QLatin1String("lite")) {
        return false;
    }
    const QJniObject context(QNativeInterface::QAndroidApplication::context());
    if (!context.isValid()) {
        return false;
    }
    const QJniObject value = QJniObject::fromString(mode);
    return QJniObject::callStaticMethod<jboolean>(
        "rhine/music/database/ModeSwitchBridge",
        "save",
        "(Landroid/content/Context;Ljava/lang/String;)Z",
        context,
        value);
}

/** 见 AndroidWindow.h：关掉无障碍桥，避免前台滑动被可访问树遍历拖成 ANR。 */
void configureAndroidAccessibility() {
    if (qEnvironmentVariableIntValue("RHINE_ANDROID_ACCESSIBILITY") == 1) {
        qInfo("Android: Qt accessibility bridge kept (RHINE_ANDROID_ACCESSIBILITY=1)");
        return;
    }
    QAccessible::installUpdateHandler(&swallowAccessibilityUpdate);
    QAccessible::setActive(false);
    qInfo("Android: Qt accessibility bridge disabled (foreground ANR safeguard)");
}

void configureAndroidWindow(QWindow *window, Engine *backend) {
    if (!window) {
        return;
    }
    resumeWindow = [guard = QPointer<QWindow>(window), engine = QPointer<Engine>(backend)] {
        if (!guard || !engine) {
            return;
        }
        guard->show();
        applyWindowShape();
        if (auto *quick = qobject_cast<QQuickWindow *>(guard.data())) {
            quick->setVisible(true);
            // 从后台回来时 Activity 的 Surface 是异步重建的：只 setVisible(true)
            // 有时会落在"平台窗口已可见但表面还没接上"的时间窗里，结果就是
            // 有声音、没画面的黑屏。这里显式请求一帧，并在 400ms 后再补一次，
            // 让"表面就绪"之后的第一次绘制一定被排上。
            quick->update();
            quick->requestUpdate();
            QTimer::singleShot(400, quick, [pointer = QPointer<QQuickWindow>(quick)] {
                auto *window = pointer.data();
                if (!window) {
                    return;
                }
                window->setVisible(true);
                window->update();
                window->requestUpdate();
            });
        }
        engine->setVisible(true);
    };
    if (auto *quick = qobject_cast<QQuickWindow *>(window)) {
        QObject::connect(quick, &QQuickWindow::frameSwapped, quick,
                         [] { frameTicks.fetch_add(1, std::memory_order_relaxed); });
    }
    updateAndroidRenderOrientation(window);
    QObject::connect(window, &QWindow::widthChanged, window,
                     [window] { updateAndroidRenderOrientation(window); });
    QObject::connect(window, &QWindow::heightChanged, window,
                     [window] { updateAndroidRenderOrientation(window); });
    // 应用一启动就拉起前台服务（待机通知）：保活窗口覆盖整个生命周期，
    // 而不是等第一次播放才受保护——厂商管控在启动后几秒内就可能冻结后台进程。
    AndroidMediaSession::ensureStarted();
    window->show();
    // 首帧之前恢复系统栏，Qt 重建表面后也可能再次请求全屏。
    applyWindowShape();
    // 从后台回到前台时系统可能改变窗口形态，这里重新下发一次。
    QObject::connect(qGuiApp, &QGuiApplication::applicationStateChanged, window,
                     [window](Qt::ApplicationState state) {
                         if (state == Qt::ApplicationActive) {
                             window->show();
                             applyWindowShape();
                         }
                     });
    QObject::connect(qGuiApp, &QGuiApplication::applicationStateChanged, backend,
                     [backend, window](Qt::ApplicationState state) {
                         const bool active = state == Qt::ApplicationActive;
                         // 面包屑：后台死亡固定发生在切后台 ~200ms 内。这几行把
                         // "死在哪一步之后"钉死，与 main.cpp 的 RHINE-SIGNAL 互补——
                         // 若死亡发生在信号处理器都来不及跑的路径上，最后一个
                         // 消失的面包屑就是现场。
                         qInfo().noquote() << "AW: state=" << int(state) << "active=" << active;
                         backend->setVisible(active);
                         qInfo().noquote() << "AW: backend.setVisible done";
                         if (auto *quick = qobject_cast<QQuickWindow *>(window)) {
                             // 退后台时系统销毁 Surface 的时机在 onStop，若 QML 场景图的
                             // 渲染线程那时还在 present 自己的交换链，就是对已释放
                             // ANativeWindow 的 use-after-free（tombstone：queueBuffer 命中
                             // 已销毁互斥量 → SIGABRT，进程死亡连带前台服务消失）。
                             // 在 onPause 时机主动停摆 QQuickWindow：Qt 按自己的受控路径
                             // 停渲染线程并释放表面，赶在系统销毁之前，竞态关闭。
                             quick->setVisible(active);
                             qInfo().noquote() << "AW: quick.setVisible done";
                         }
                         if (!active) {
                             // 切后台继续持有 GPU 设备会被系统直接杀掉；先还资源再等系统决定。
                             // 不能在这里 releaseResources()：主线程调用会与渲染线程的在途帧竞争。
                             backend->trimMemory();
                             qInfo().noquote() << "AW: trimMemory done";
                         }
                     });
}
