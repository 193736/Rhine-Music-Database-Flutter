package rhine.music.database.live

import android.app.Notification
import android.content.Context
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import android.util.Log
import io.flutter.plugin.common.BinaryMessenger
import io.flutter.plugin.common.MethodCall
import io.flutter.plugin.common.MethodChannel

/**
 * Dart 与流体云 / 实时活动之间的桥。
 *
 * 通道：MethodChannel "rhine.music.database/live_update"（Dart 侧常量逐字对应）
 *  - capabilities()            -> Map（apiLevel / supported / enabled / notificationsEnabled /
 *                                  channelBlocked / posted / promoted）
 *  - sync(map)                 -> null，一次播放状态 + 歌词时间轴
 *  - stop()                    -> null，撤下流体云通知（媒体卡不受影响）
 *  - setEnabled(Boolean)       -> null，用户开关
 *  - guidance()                -> List<String>，没上云时的排查顺序
 *  - demo()                    -> null，设置页的 4 步演示（约 6 秒）
 *
 * 与媒体会话通道的分工：媒体会话通道（[rhine.music.database.porting.MediaSessionChannel]）
 * 是系统媒体控件的唯一真值源，本通道只消费同一份状态做**附加**显示，不改变播放语义，
 * 也不回应任何播放动作——所有动作仍由媒体会话通道回流给 Dart。
 *
 * 线程：方法回调在主线程；[MusicLiveUpdate] 的 ticker 也挂在主线程 Handler 上。
 */
object LiveUpdateChannel {

    /** Dart 侧 liveUpdateMethodChannelName 必须与此逐字相同。 */
    const val METHOD_CHANNEL = "rhine.music.database/live_update"

    private const val TAG = "RhineLiveUpdate"

    private const val METHOD_CAPABILITIES = "capabilities"
    private const val METHOD_SYNC = "sync"
    private const val METHOD_STOP = "stop"
    private const val METHOD_SET_ENABLED = "setEnabled"
    private const val METHOD_GUIDANCE = "guidance"
    private const val METHOD_DEMO = "demo"

    /** 演示用的独立 id：不要覆盖正在播放的那条实时活动。 */
    private const val DEMO_NOTIFICATION_ID = 3

    private var installed: MethodChannel? = null
    private var appContext: Context? = null

    fun install(messenger: BinaryMessenger, context: Context) {
        uninstall()
        val application = context.applicationContext
        appContext = application
        val channel = MethodChannel(messenger, METHOD_CHANNEL)
        installed = channel
        MusicLiveUpdate.attach(application)
        channel.setMethodCallHandler { call, result ->
            handle(call, result, application)
        }
    }

    fun uninstall() {
        installed?.setMethodCallHandler(null)
        installed = null
        // 不撤通知：播放可能仍在后台继续（服务还活着），通知的存亡只由播放状态决定。
    }

    private fun handle(call: MethodCall, result: MethodChannel.Result, context: Context) {
        when (call.method) {
            METHOD_CAPABILITIES -> result.success(capabilities(context))
            METHOD_SYNC -> {
                val failure = sync(context, call)
                if (failure == null) result.success(null) else result.error("invalid_arguments", failure, null)
            }
            METHOD_STOP -> {
                MusicLiveUpdate.cancel()
                result.success(null)
            }
            METHOD_SET_ENABLED -> {
                val enabled = call.arguments as? Boolean
                if (enabled == null) {
                    result.error("invalid_arguments", "setEnabled expects a Boolean", null)
                } else {
                    MusicLiveUpdate.setEnabled(enabled)
                    result.success(null)
                }
            }
            METHOD_GUIDANCE -> result.success(LiveUpdateController.promotionGuidance(context))
            METHOD_DEMO -> {
                runDemo(context)
                result.success(null)
            }
            else -> result.notImplemented()
        }
    }

    private fun capabilities(context: Context): Map<String, Any?> = mapOf(
        "apiLevel" to LiveUpdateController.apiLevel(),
        "supported" to LiveUpdateController.isSupported(),
        "enabled" to MusicLiveUpdate.isEnabled(),
        "notificationsEnabled" to LiveUpdateController.notificationsEnabled(context),
        "canPromoted" to LiveUpdateController.canPostPromoted(context),
        "channelBlocked" to LiveUpdateController.channelBlocked(context),
        "posted" to MusicLiveUpdate.isPosted(),
        "promoted" to MusicLiveUpdate.promotionState(),
    )

    /**
     * 解析一次状态上报。
     *
     * 键名与 Dart 侧 LiveUpdateState.toMap 逐字一致；缺省字段一律按"没有"处理，
     * 参数错误只回一次错误、不触碰已发出的通知（宁可保持上一帧，也不清空）。
     */
    private fun sync(context: Context, call: MethodCall): String? {
        @Suppress("UNCHECKED_CAST")
        val arguments = call.arguments as? Map<String, Any?> ?: return "sync expects a map"
        val playing = arguments["playing"] as? Boolean ?: return "sync requires playing(Boolean)"
        val position = (arguments["positionMs"] as? Number)?.toLong() ?: return "sync requires positionMs(Number)"
        val duration = (arguments["durationMs"] as? Number)?.toLong() ?: return "sync requires durationMs(Number)"
        val title = arguments["title"] as? String ?: ""
        val artist = arguments["artist"] as? String ?: ""
        val album = arguments["album"] as? String ?: ""
        val offset = (arguments["lyricsOffsetMs"] as? Number)?.toLong() ?: 0L
        val rawLyrics = arguments["lyrics"] as? List<*> ?: emptyList<Any?>()
        val lyrics = parseLyrics(rawLyrics)
        MusicLiveUpdate.attach(context)
        MusicLiveUpdate.update(
            MusicLiveUpdate.State(
                playing = playing,
                positionMs = position.coerceAtLeast(0L),
                durationMs = duration.coerceAtLeast(0L),
                title = title,
                artist = artist,
                album = album,
                lyrics = lyrics,
                lyricsOffsetMs = offset,
            )
        )
        return null
    }

    private fun parseLyrics(raw: List<*>): List<LyricLine> {
        val lines = ArrayList<LyricLine>(raw.size)
        for (entry in raw) {
            val map = entry as? Map<*, *> ?: continue
            val start = (map["startMs"] as? Number)?.toLong() ?: continue
            val text = (map["text"] as? String) ?: continue
            if (text.isBlank()) {
                continue
            }
            lines += LyricLine(start.coerceAtLeast(0L), text)
        }
        // 时间轴必须升序：原生二分查找不做排序与校验（与 Qt LyricsController 同约定），
        // 上游给什么顺序就按什么顺序，异常数据在这里挡掉比在二分里出错好。
        lines.sortBy { it.startMs }
        return lines
    }

    /**
     * 设置页的「实时活动（测试）」：4 段进度、约 6 秒走完。
     *
     * 走的是与真实播放**完全相同**的渠道与 style，因此它能验证的正是"这台机器到底提不提升"。
     */
    private fun runDemo(context: Context) {
        val application = context.applicationContext
        LiveUpdateController.ensureChannel(application)
        val handler = Handler(Looper.getMainLooper())
        val steps = listOf("准备封面", "读取歌词", "同步进度", "完成")
        var step = 0
        val runnable = object : Runnable {
            override fun run() {
                if (step > steps.size) {
                    try {
                        val manager = application.getSystemService(Context.NOTIFICATION_SERVICE) as? android.app.NotificationManager
                        manager?.cancel(DEMO_NOTIFICATION_ID)
                    } catch (failure: Throwable) {
                        Log.w(TAG, "demo cancel failed", failure)
                    }
                    return
                }
                try {
                    val percent = (step * 100) / steps.size
                    val builder = Notification.Builder(application, LiveUpdateController.CHANNEL_ID)
                        .setSmallIcon(application.applicationInfo.icon)
                        .setContentTitle("实时活动测试")
                        .setContentText("第 " + step + " / " + steps.size + " 步")
                        .setOngoing(true)
                        .setOnlyAlertOnce(true)
                        .setCategory(Notification.CATEGORY_PROGRESS)
                        .setVisibility(Notification.VISIBILITY_PUBLIC)
                    if (LiveUpdateController.isSupported()) {
                        try {
                            builder.setStyle(
                                Notification.ProgressStyle()
                                    .setProgressSegments(List(100) { Notification.ProgressStyle.Segment(1) })
                                    .setStyledByProgress(true)
                                    .setProgress(percent)
                            )
                        } catch (failure: Throwable) {
                            Log.w(TAG, "demo ProgressStyle failed", failure)
                        }
                        try {
                            builder.setShortCriticalText(if (step < steps.size) steps[step] else "完成")
                        } catch (failure: Throwable) { /* 厂商裁剪 */ }
                        try {
                            builder.setRequestPromotedOngoing(true)
                        } catch (failure: Throwable) { /* 厂商裁剪 */ }
                        builder.addExtras(Bundle().apply { putBoolean("android.requestPromotedOngoing", true) })
                    }
                    val manager = application.getSystemService(Context.NOTIFICATION_SERVICE) as? android.app.NotificationManager
                    manager?.notify(DEMO_NOTIFICATION_ID, builder.build())
                } catch (failure: Throwable) {
                    Log.w(TAG, "demo step failed", failure)
                }
                step += 1
                handler.postDelayed(this, 1200L)
            }
        }
        handler.post(runnable)
    }
}
