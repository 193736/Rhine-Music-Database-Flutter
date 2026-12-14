package rhine.music.database.live

import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.content.Context
import android.content.pm.PackageManager
import android.os.Build
import android.util.Log

/**
 * 流体云 / 灵动岛 / 实时活动（ColorOS 与 HyperOS 的渲染叫法）的系统能力边界。
 *
 * 底层不是私有 SDK：Android 16（API 36）的 `Notification.ProgressStyle` +
 * 提升请求（`setRequestPromotedOngoing(true)` / extra `android.requestPromotedOngoing`），
 * ROM 再把被提升的常驻通知渲染成云朵/胶囊。注意两个 API 的版本并不相同：
 * `ProgressStyle` 与 `setShortCriticalText` 是 36.0，提升请求与
 * `POST_PROMOTED_NOTIFICATIONS` 权限是 36.1（Android 16 QPR），所以本模块一律
 * `SDK_INT >= 36` + `try/catch` + 原始 extra 三件套，而不是按精确版本号分叉。
 * Android 17（API 37）沿用同一套提升机制，只扩大了可提升场景与系统侧排序策略。
 *
 * 这里只回答四个问题，不持有任何界面状态：
 *  1. 这台设备的系统支不支持提升（[isSupported]）；
 *  2. 用户有没有把这条路关掉（[notificationsEnabled] / [channelBlocked] / [canPostPromoted]）；
 *  3. 一条已经发出的通知到底有没有真的被系统提升（[probePromoted] / [watchPromotion]）；
 *  4. 没上云时按什么顺序排查（[promotionGuidance]）。
 *
 * 线程：全部在构造它的线程（实际是主线程）调用；提升探针用同一线程的 Handler 轮询。
 */
object LiveUpdateController {

    private const val TAG = "RhineLiveUpdate"

    /** 第一条支持实时活动的平台版本：Android 16 / API 36。 */
    const val MIN_API_FOR_LIVE_UPDATE: Int = 36

    /**
     * `Notification.FLAG_PROMOTED_ONGOING` 的数值。
     *
     * 常量本身是 API 36 才有的公开字段；用数值而不是直接引用常量，保证在 28..35 上
     * 链接期不会碰到缺失字段，同时读到的仍是系统真实打上的那一位。
     */
    const val FLAG_PROMOTED_ONGOING: Int = 0x40000000

    /** 流体云通知的固定 id：与媒体控件的 [rhine.music.database.porting.MediaSessionHost.NOTIFICATION_ID] 分开。 */
    const val NOTIFICATION_ID: Int = 2

    /** 音乐实时活动渠道：IMPORTANCE_DEFAULT 才有小图标，声音由 setSound(null) 单独关掉。 */
    const val CHANNEL_ID: String = "music_live_v1"

    /** 提升是系统给的、不是请求就一定有：探针窗口按 500ms 一查、9 秒封顶（与行业实测一致）。 */
    private const val PROMOTION_POLL_INTERVAL_MS = 450L
    private const val PROMOTION_WINDOW_MS = 9_000L

    /** 系统 / 厂商是否可能把这条通知渲染进流体云。false 时调用方应静默降级为普通常驻通知。 */
    fun isSupported(): Boolean = Build.VERSION.SDK_INT >= MIN_API_FOR_LIVE_UPDATE

    /** API 级别，直接回报给 Dart 侧做诊断与文案分支。 */
    fun apiLevel(): Int = Build.VERSION.SDK_INT

    /**
     * 建渠道（幂等）。
     *
     * 渠道一旦创建，重要性就由用户掌管：这里只在**首次**创建时写 IMPORTANCE_DEFAULT 并静音，
     * 之后即使调用方改了常量也不会把用户的选择覆盖回去。
     */
    fun ensureChannel(context: Context) {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.O) {
            return
        }
        val manager = notificationManager(context) ?: return
        try {
            if (manager.getNotificationChannel(CHANNEL_ID) != null) {
                return
            }
            val channel = NotificationChannel(
                CHANNEL_ID,
                "音乐实时活动",
                NotificationManager.IMPORTANCE_DEFAULT,
            ).apply {
                description = "在流体云 / 实时活动里显示当前歌曲、封面与滚动歌词"
                setSound(null, null)
                enableVibration(false)
                setShowBadge(false)
                lockscreenVisibility = Notification.VISIBILITY_PUBLIC
            }
            manager.createNotificationChannel(channel)
        } catch (failure: Throwable) {
            // 渠道被系统/厂商拒绝时整条实时活动不可用，但播放与媒体卡不受影响。
            Log.w(TAG, "ensureChannel failed", failure)
        }
    }

    /** 通知总开关 + POST_NOTIFICATIONS 授权。两者任一不满足，发出去也不会显示。 */
    fun notificationsEnabled(context: Context): Boolean {
        val manager = notificationManager(context) ?: return false
        if (!manager.areNotificationsEnabled()) {
            return false
        }
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.TIRAMISU) {
            return true
        }
        return context.checkSelfPermission(android.Manifest.permission.POST_NOTIFICATIONS) ==
            PackageManager.PERMISSION_GRANTED
    }

    /** 用户在系统设置里单独关掉了这个渠道（ColorOS 的「置顶通知」/ 实时活动开关也会落到这里）。 */
    fun channelBlocked(context: Context): Boolean {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.O) {
            return false
        }
        val channel = notificationManager(context)?.getNotificationChannel(CHANNEL_ID) ?: return false
        return channel.importance == NotificationManager.IMPORTANCE_NONE
    }

    /**
     * 系统的提升资格开关（`NotificationManager.canPostPromotedNotifications()`，API 36）。
     *
     * 它把三件事合在一起回答：清单里有没有 POST_PROMOTED_NOTIFICATIONS、应用通知是否开启、
     * 用户有没有在系统设置里关掉"实时更新 / 提升通知"。拿不到（厂商裁剪）时退回本应用自己的
     * 通知开关判定，避免把一次本可以上云的播放直接判死。
     */
    fun canPostPromoted(context: Context): Boolean {
        if (!isSupported()) {
            return false
        }
        return try {
            val manager = notificationManager(context)
            if (manager == null) {
                false
            } else {
                manager.canPostPromotedNotifications()
            }
        } catch (failure: Throwable) {
            Log.w(TAG, "canPostPromotedNotifications unavailable", failure)
            notificationsEnabled(context)
        }
    }

    /** 这条通知当前是否已经被系统提升（读系统真实 flags，不看我们发出去时的意图）。 */
    fun probePromoted(context: Context, notificationId: Int = NOTIFICATION_ID): Boolean {
        if (!isSupported()) {
            return false
        }
        val manager = notificationManager(context) ?: return false
        return try {
            val active = manager.activeNotifications
            for (status in active) {
                if (status.id != notificationId) {
                    continue
                }
                return (status.notification.flags and FLAG_PROMOTED_ONGOING) != 0
            }
            false
        } catch (failure: Throwable) {
            // 个别 ROM 在 notification manager 被回收时抛 SecurityException / DeadObjectException。
            Log.w(TAG, "probePromoted failed", failure)
            false
        }
    }

    /**
     * 观察一次提升结果：窗口内被系统提升就回 true，超时回 false。
     *
     * 只用于诊断与 Dart 侧文案，不参与播放控制——即使没被提升，通知仍然是普通常驻通知。
     */
    fun watchPromotion(
        context: Context,
        notificationId: Int = NOTIFICATION_ID,
        onResult: (Boolean) -> Unit,
    ) {
        if (!isSupported()) {
            onResult(false)
            return
        }
        val application = context.applicationContext
        val handler = android.os.Handler(android.os.Looper.getMainLooper())
        val deadline = android.os.SystemClock.elapsedRealtime() + PROMOTION_WINDOW_MS
        val poll = object : Runnable {
            override fun run() {
                if (probePromoted(application, notificationId)) {
                    onResult(true)
                    return
                }
                if (android.os.SystemClock.elapsedRealtime() >= deadline) {
                    onResult(false)
                    return
                }
                handler.postDelayed(this, PROMOTION_POLL_INTERVAL_MS)
            }
        }
        handler.postDelayed(poll, PROMOTION_POLL_INTERVAL_MS)
    }

    /**
     * 没上云时的排查顺序（与接入文档 §7 一致）。
     *
     * 返回给 Dart 侧直接显示在设置页，避免用户去猜是 App 的问题还是 ROM 的开关没开。
     */
    fun promotionGuidance(context: Context): List<String> {
        val steps = ArrayList<String>(4)
        steps += "系统需为 Android 16（API 36）及以上；当前 API " + apiLevel()
        if (!notificationsEnabled(context)) {
            steps += "应用通知总开关或通知权限被关闭：设置 › 应用 › RHINE MUSIC DATABASE › 通知"
        }
        if (channelBlocked(context)) {
            steps += "「音乐实时活动」渠道被关闭：通知 › 音乐实时活动 › 打开"
        }
        steps += "设置 › 通知与状态栏 › 流体云 / 实时活动，确认本应用在列表内且已允许"
        steps += "应用 › RHINE MUSIC DATABASE › 通知 ›「置顶通知」关一次再打开，然后重启应用"
        return steps
    }

    private fun notificationManager(context: Context): NotificationManager? {
        return try {
            context.getSystemService(Context.NOTIFICATION_SERVICE) as? NotificationManager
        } catch (failure: Throwable) {
            Log.w(TAG, "notification manager unavailable", failure)
            null
        }
    }
}
