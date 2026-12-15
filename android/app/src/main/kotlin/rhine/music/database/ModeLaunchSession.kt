package rhine.music.database

import android.app.Activity
import android.content.Context
import android.content.Intent
import java.lang.ref.WeakReference

/** 主线程内的会话选择。设置写盘不会改变当前宿主。 */
internal object ModeLaunchSession {
    private const val FULL_COMPONENT = "rhine.music.database.MainActivity"
    private const val LITE_COMPONENT = "rhine.music.database.lite.MainActivity"
    private var allowed: RhineMode? = null
    private var host: WeakReference<Activity>? = null

    fun intent(context: Context, mode: RhineMode): Intent = Intent().setClassName(
        context,
        when (mode) {
            RhineMode.FULL -> FULL_COMPONENT
            RhineMode.LITE -> LITE_COMPONENT
        },
    )

    /**
     * 没有当次模式会话时（进程重建、最近任务里残留的业务宿主），
     * 业务宿主在 super.onCreate 之前回到 Flutter 入口，由入口重新决定模式。
     *
     * 不用 [android.app.AppComponentFactory] 顶替宿主类：工厂返回的实例会被系统
     * 按原 ComponentName 记账，入口随后用 CLEAR_TOP|SINGLE_TOP 启动同名组件时会
     * 命中这个被顶替的实例自己，真正的 Qt/Lite 宿主永远起不来。
     */
    fun startEntry(activity: Activity) {
        val intent = Intent(activity, EntryActivity::class.java)
        intent.addFlags(Intent.FLAG_ACTIVITY_CLEAR_TOP or Intent.FLAG_ACTIVITY_SINGLE_TOP)
        activity.startActivity(intent)
        activity.finish()
    }

    fun allow(mode: RhineMode) { allowed = mode }

    fun isAllowed(mode: RhineMode): Boolean = allowed == mode

    /**
     * 系统在进程重建后还原任务栈时（`savedInstanceState != null`），业务宿主是用户
     * 真正打开过的那个，应当**直接恢复**，而不是先弹回 Flutter 入口。
     *
     * 原路径（startEntry + 不调用 super.onCreate）会让这个 Activity 只剩
     * LaunchTheme 的纯黑 windowBackground —— 返回桌面再进来就是一片黑屏。
     * 只在"持久化模式 == 当前宿主模式"时放行：用户在设置里换过模式后，旧宿主
     * 不该被还原回来。
     */
    fun restore(activity: Activity, mode: RhineMode): Boolean {
        if (LiteModeStore(activity).read() != ModeSelection.Selected(mode)) return false
        attach(activity, mode)
        return true
    }

    fun attach(activity: Activity, mode: RhineMode) {
        allow(mode)
        host = WeakReference(activity)
    }

    fun runningMode(): RhineMode? = allowed.takeIf {
        val activity = host?.get()
        activity != null && !activity.isFinishing && !activity.isDestroyed
    }

    fun detach(activity: Activity) {
        if (host?.get() !== activity) return
        host = null
        if (!activity.isChangingConfigurations) allowed = null
    }
}
