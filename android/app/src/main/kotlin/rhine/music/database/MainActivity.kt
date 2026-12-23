package rhine.music.database

import android.annotation.SuppressLint
import android.content.pm.ActivityInfo
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import java.lang.ref.WeakReference
import org.qtproject.qt.android.QtActivityBase

/**
 * FullMode host: Qt owns the window, HUD, 3D scene, playback and plugin runtime.
 *
 * This Activity never creates a Flutter engine or platform view. Flutter has
 * already completed its entry/selection job before this component starts.
 */
class MainActivity : QtActivityBase() {
    private val mainHandler = Handler(Looper.getMainLooper())
    private var input18 = 0L

    override fun dispatchTouchEvent(ev: android.view.MotionEvent): Boolean {
        if (android.os.Build.VERSION.SDK_INT < 29 || !android.os.Trace.isEnabled())
            return super.dispatchTouchEvent(ev)
        val id = ++input18
        android.os.Trace.beginSection("R18.android:$id:${ev.eventTime}:${ev.actionMasked}:${ev.historySize}")
        try {
            return super.dispatchTouchEvent(ev)
        } finally {
            android.os.Trace.endSection()
        }
    }

    private fun inspect18(v: android.view.View) {
        if (!v.isShown) return
        val kind = when (v) {
            is android.view.TextureView -> "texture"
            is android.view.SurfaceView -> "surface"
            else -> ""
        }
        if (kind.isNotEmpty() && v.width > 0 && v.height > 0)
            android.util.Log.i("RMD18", "actual=$kind class=${v.javaClass.name} size=${v.width}x${v.height}")
        if (v is android.view.ViewGroup)
            for (i in 0 until v.childCount) inspect18(v.getChildAt(i))
    }

    private var fullHost181 = false

    override fun onCreate(savedInstanceState: Bundle?) {
        // Android can restore the host without a Bundle. restore() checks the
        // persisted selection before attaching and never changes that selection.
        val allowed = ModeLaunchSession.isAllowed(RhineMode.FULL)
        fullHost181 = allowed || ModeLaunchSession.restore(this, RhineMode.FULL)
        if (fullHost181) {
            requestedOrientation = ActivityInfo.SCREEN_ORIENTATION_FULL_USER
        }
        // A previous embedded run could have exported this process-wide flag.
        // FullMode must take the normal Qt application path.
        clearEmbeddedFlag()
        // [bg] 不要因为 Activity onStop/锁屏就停掉 Qt 事件循环：退后台后媒体键的
        // 排队信号、异步取址回复和 QTimer 都还要靠它继续跑。显式写 0（Qt 在进程启动
        // 时读这个环境变量；不写虽然多数版本默认也是 0，但别把行为押在默认值上）。
        try {
            android.system.Os.setenv("QT_BLOCK_EVENT_LOOPS_WHEN_SUSPENDED", "0", false)
        } catch (_: Throwable) {
        }
        // restore() has already attached a restored host.
        if (allowed) ModeLaunchSession.attach(this, RhineMode.FULL)
        // Android requires exactly one superclass call, including the redirect.
        super.onCreate(savedInstanceState)
        if (isFinishing || isDestroyed) return
        if (!fullHost181) {
            android.util.Log.i("Rhine181", "RMD_181_ENTRY")
            ModeLaunchSession.startEntry(this)
            return
        }
        android.util.Log.i("Rhine181", if (allowed) "RMD_181_FULL" else "RMD_181_RESTORED")
        RhineWindowBridge.configureWindow(this)
    }

    override fun onResume() {
        super.onResume()
        if (!fullHost181 || isFinishing || isDestroyed) return
        for (delay in longArrayOf(1800L, 4800L, 8800L))
            mainHandler.postDelayed({
                if (!isFinishing && !isDestroyed) inspect18(window.decorView)
            }, delay)
        RhineWindowBridge.configureWindow(this)
        // Ask for a seamless high refresh rate on the current resolution.
        // Android retains control of power and thermal limits.
        if (android.os.Build.VERSION.SDK_INT >= 23) {
            @Suppress("DEPRECATION")
            val screen = windowManager.defaultDisplay
            val current = screen.mode
            val hz = screen.supportedModes
                .filter { it.physicalWidth == current.physicalWidth &&
                    it.physicalHeight == current.physicalHeight &&
                    it.refreshRate <= 120.5f }
                .maxOfOrNull { it.refreshRate } ?: 0f
            val params = window.attributes
            val requested = if (hz > 60.5f) hz else 0f
            if (params.preferredDisplayModeId == 0 &&
                params.preferredRefreshRate != requested) {
                params.preferredRefreshRate = requested
                window.attributes = params
            }
        }
        try {
            RhineWindowBridge.resume()
            // Surface 重建是异步的：onResume 这一次可能仍落在"窗口可见但表面未就绪"
            // 的时间窗里（现象是有声音、没画面）。500ms 后再补一次 resume，
            // 让就绪后的第一次绘制一定被排上；Activity 已销毁则自动失效。
            // 回来之后如果 1.8s 内一帧都没有画出来，说明 Qt 表面从后台回来就没接上
            // （有声音、全黑的现场），此时只能重建 Activity 自救。
            val frames = try {
                RhineWindowBridge.frameTicks()
            } catch (_: Throwable) {
                -1
            }
            if (frames >= 0) {
                RhineWindowBridge.verifyFramesAfterResume(this, frames)
            }
            val host = WeakReference(this)
            mainHandler.postDelayed({
                val activity = host.get() ?: return@postDelayed
                if (activity.isFinishing || activity.isDestroyed) return@postDelayed
                try {
                    activity.window?.decorView?.requestApplyInsets()
                    RhineWindowBridge.resume()
                } catch (_: Throwable) {
                }
            }, 500L)
        } catch (_: Throwable) {
            // The native window is not registered yet during the first resume.
        }
    }

    override fun onPause() {
        // Only this Activity's private Handler is affected.
        mainHandler.removeCallbacksAndMessages(null)
        super.onPause()
    }

    override fun onDestroy() {
        mainHandler.removeCallbacksAndMessages(null)
        if (fullHost181) {
            RhineWindowBridge.release(this)
            ModeLaunchSession.detach(this)
        }
        super.onDestroy()
    }

    @SuppressLint("NewApi")
    private fun clearEmbeddedFlag() {
        try {
            android.system.Os.unsetenv("RHINE_QT_EMBEDDED")
        } catch (_: Throwable) {
            // The environment is only a guard; missing it must not block Qt.
        }
    }
}
