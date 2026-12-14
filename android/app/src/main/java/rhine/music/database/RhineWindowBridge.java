package rhine.music.database;

import android.app.Activity;
import android.graphics.Color;
import android.os.Build;
import android.os.Handler;
import android.os.Looper;
import android.view.View;
import android.view.Window;
import android.view.WindowInsets;
import android.view.WindowInsetsController;
import android.view.WindowManager;

import java.lang.ref.WeakReference;

/** Activity lifecycle -> Qt window bridge for in-process Android resumes. */
public final class RhineWindowBridge {
    private static final long TRANSIENT_BARS_MS = 3500L;
    private static final Handler MAIN = new Handler(Looper.getMainLooper());
    /**
     * 只持有弱引用：延迟 3.5 秒收系统栏，不能让已销毁的 FullMode Activity 被
     * 静态 Runnable 续命（Qt 在 Activity 销毁后仍会留在进程里）。
     */
    private static WeakReference<Activity> pendingHost;
    private static Runnable pendingHide;

    private RhineWindowBridge() {}

    public static native void resume();

    /** 原生侧真正 present 过的帧数（QQuickWindow::frameSwapped 计数）。 */
    public static native int frameTicks();

    /** 整个进程只允许自救重建一次，避免"重建后依旧不画"变成无限循环。 */
    private static int rebuilds = 0;

    /**
     * onResume 之后一段时间内一帧都没画出来 → 重建 Activity。
     *
     * 现场是"有声音、全黑"：进程活着、播放继续，但 Qt 的窗口表面从后台回来之后
     * 再没接上，setVisible/update/二次 resume 都唤不醒它。唯一的自救是让系统
     * 重新走一遍 Activity 生命周期（Qt 会重新 init 窗口与渲染线程）。
     * 注意：只在"确实没帧"时动手，正常恢复不会触发。
     */
    public static void verifyFramesAfterResume(Activity activity, int before) {
        if (activity == null) {
            return;
        }
        final WeakReference<Activity> host = new WeakReference<>(activity);
        MAIN.postDelayed(() -> {
            final Activity current = host.get();
            if (current == null || current.isFinishing() || current.isDestroyed()) {
                return;
            }
            int now;
            try {
                now = frameTicks();
            } catch (Throwable error) {
                return; // 原生没链接上：不要因此重建
            }
            if (now != before || rebuilds >= 1) {
                return;
            }
            rebuilds += 1;
            android.util.Log.w("RhineWindow", "resume 后 1.8s 无新帧，重建 Activity 以恢复 Qt 表面");
            current.recreate();
        }, 1800L);
    }

    /**
     * Draw edge to edge in immersive mode. System bars stay hidden and are revealed
     * temporarily by an edge swipe. This is called by both the Activity lifecycle
     * and the native window owner because Qt can restore fullscreen flags while
     * recreating its surface.
     */
    public static void configureWindow(Activity activity) {
        if (activity == null) {
            return;
        }
        activity.runOnUiThread(() -> configureWindowOnUi(activity));
    }

    /** Activity 销毁时撤销尚未执行的收栏动作。 */
    public static void release(Activity activity) {
        if (activity == null || pendingHost == null || pendingHost.get() != activity) {
            return;
        }
        cancelPendingHide();
    }

    /**
     * Reveal both bars over the unchanged edge-to-edge surface, then restore
     * immersive mode after the transient interval. Some OEMs recognise the
     * system edge gesture but do not expose hidden bars to the app.
     */
    public static void revealSystemBars(Activity activity) {
        if (activity == null) {
            return;
        }
        activity.runOnUiThread(() -> revealSystemBarsOnUi(activity));
    }

    private static void configureWindowOnUi(Activity activity) {
        final Window window = activity.getWindow();
        window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        window.clearFlags(WindowManager.LayoutParams.FLAG_FULLSCREEN);

        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            configureEdgeToEdge(window);
        } else {
            configureLegacyEdgeToEdge(window);
        }

        final View decor = window.getDecorView();
        decor.requestApplyInsets();
    }

    private static void revealSystemBarsOnUi(Activity activity) {
        if (activity.isFinishing() || activity.isDestroyed()) {
            return;
        }
        final Window window = activity.getWindow();
        window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        window.clearFlags(WindowManager.LayoutParams.FLAG_FULLSCREEN);
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            final WindowInsetsController controller = window.getInsetsController();
            if (controller != null) {
                controller.setSystemBarsBehavior(
                        WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
                controller.show(WindowInsets.Type.statusBars() | WindowInsets.Type.navigationBars());
            }
        } else {
            window.getDecorView().setSystemUiVisibility(
                    View.SYSTEM_UI_FLAG_LAYOUT_STABLE
                            | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN
                            | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION);
        }
        cancelPendingHide();
        pendingHost = new WeakReference<>(activity);
        pendingHide = () -> {
            final Activity host = pendingHost == null ? null : pendingHost.get();
            cancelPendingHide();
            if (host != null && !host.isFinishing() && !host.isDestroyed()) {
                configureWindowOnUi(host);
            }
        };
        MAIN.postDelayed(pendingHide, TRANSIENT_BARS_MS);
    }

    private static void cancelPendingHide() {
        if (pendingHide != null) {
            MAIN.removeCallbacks(pendingHide);
        }
        pendingHide = null;
        pendingHost = null;
    }

    @SuppressWarnings("NewApi")
    private static void configureEdgeToEdge(Window window) {
        window.setDecorFitsSystemWindows(false);
        window.setStatusBarColor(Color.TRANSPARENT);
        window.setNavigationBarColor(Color.TRANSPARENT);
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
            window.setStatusBarContrastEnforced(false);
            window.setNavigationBarContrastEnforced(false);
        }

        final WindowInsetsController controller = window.getInsetsController();
        if (controller == null) {
            return;
        }
        controller.setSystemBarsAppearance(
                0,
                WindowInsetsController.APPEARANCE_LIGHT_STATUS_BARS
                        | WindowInsetsController.APPEARANCE_LIGHT_NAVIGATION_BARS);
        controller.setSystemBarsBehavior(
                WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
        controller.hide(WindowInsets.Type.statusBars() | WindowInsets.Type.navigationBars());
    }

    @SuppressWarnings("Deprecation")
    private static void configureLegacyEdgeToEdge(Window window) {
        window.setStatusBarColor(Color.TRANSPARENT);
        window.setNavigationBarColor(Color.TRANSPARENT);
        window.getDecorView().setSystemUiVisibility(
                View.SYSTEM_UI_FLAG_LAYOUT_STABLE
                        | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN
                        | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION
                        | View.SYSTEM_UI_FLAG_FULLSCREEN
                        | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION
                        | View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY);
    }
}
