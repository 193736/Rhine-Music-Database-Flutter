package rhine.music.database.live

import android.app.Notification
import android.app.PendingIntent
import android.content.Context
import android.content.Intent
import android.graphics.Bitmap
import android.graphics.drawable.Icon
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import android.os.SystemClock
import android.util.Log
import rhine.music.database.porting.MediaPlaybackService
import rhine.music.database.porting.MediaSessionHost

/**
 * 音乐播放的流体云 / 实时活动会话：封面 + 当前歌词行 + 播放进度。
 *
 * 为什么单独一条通知，而不是改造 MediaStyle：
 *  - `Notification.MediaStyle` 与 `Notification.ProgressStyle` 是互斥的 style，
 *    系统媒体卡（锁屏 / QS）必须继续用 MediaStyle，否则耳机键、锁屏播控会跟着失效；
 *  - 流体云只接受「进度型 + 被提升」的常驻通知，因此这里再发一条
 *    [LiveUpdateController.NOTIFICATION_ID] 的进度通知，与媒体卡互不影响。
 *
 * 为什么原生自己走 ticker，而不是等 Dart 推：
 *  - 应用退到后台后 Flutter 定时器会被系统降频甚至暂停，而歌词必须按真实播放位置
 *    逐行滚动；Dart 只负责把「时间轴 + 当前真实位置」交过来（每秒一次），
 *    行切换与进度推进由本模块用 [SystemClock.elapsedRealtime] 外推，最多慢一个 tick。
 *  - 外推只用于**显示**：暂停/切歌/跳转都会立刻用 Dart 的新位置重置基准，
 *    所以不会出现"歌词越走越远"的累积漂移。
 *
 * 线程：所有入口都必须在主线程（MethodChannel 回调、服务生命周期都在主线程）。
 */
object MusicLiveUpdate {
    // [actions] 通知上的控制按钮（上一曲 / 暂停·播放 / 下一曲）发给哪个 Service：
    //   Lite（Flutter）→ MediaPlaybackService
    //   Full（Qt）     → RhineMediaService
    // 两边动作字符串一致（rhine.media.PLAY/PAUSE/NEXT/PREV），只有 Host 类不同。
    // 之前写死 MediaPlaybackService：Full 模式下按钮指向 Lite 的服务（根本没在跑），
    // 所以点了毫无反应。
    @Volatile private var actionTarget: Class<*> = MediaPlaybackService::class.java
    @Volatile private var actionAvailable: () -> Boolean = { !MediaSessionHost.isIdle() }

    /** Full 模式（Qt）的媒体动作宿主。 */
    fun useFullModeActions() {
        actionTarget = Class.forName("rhine.music.database.RhineMediaService")
        actionAvailable = { true }
    }

    /** Lite 模式：动作发给 Flutter 侧的 MediaPlaybackService，空闲时不挂按钮。 */
    fun useLiteModeActions() {
        actionTarget = MediaPlaybackService::class.java
        actionAvailable = { !MediaSessionHost.isIdle() }
    }


    private const val TAG = "RhineLiveUpdate"

    /** 外推与刷新的步长：500ms 足够让歌词行切换看起来即时，又不会把通知刷爆。 */
    private const val TICK_MS = 500L

    /**
     * 短关键文案的字数上限。
     *
     * 系统对状态栏 chip 的官方建议是 ≤7 个字符，而 ColorOS 的流体云把这段文本当作
     * 卡片主行（接入文档 §2 第 5 条），所以按"一行歌词"的尺度放宽到 28：
     * 再长就会在云朵卡片里被折成两行、挤掉曲名。
     */
    private const val SHORT_TEXT_MAX_CHARS = 28

    /** 进度条的段落数：100 段 = 1% 一段，与 setProgress 的取值域一致。 */
    private const val PROGRESS_SEGMENTS = 100

    /** 一次状态上报：Dart 侧的 MediaSessionState + 歌词时间轴。 */
    class State(
        val playing: Boolean,
        val positionMs: Long,
        val durationMs: Long,
        val title: String,
        val artist: String,
        val album: String,
        val lyrics: List<LyricLine>,
        val lyricsOffsetMs: Long,
    )

    private var appContext: Context? = null
    private var handler: Handler? = null

    /** 封面位图来源：与媒体卡共用 MediaSessionHost 解码好的那一份，避免二次解码。 */
    private val coverProvider: () -> Bitmap? = { currentCover() }

    /** Qt FullMode 注入的封面（已由 FullModeLiveUpdate 拷贝，不共享 Qt 的生命周期）。 */
    private var externalCover: Bitmap? = null

    private var enabled: Boolean = true
    private var posted: Boolean = false
    private var playing: Boolean = false
    private var title: String = ""
    private var artist: String = ""
    private var album: String = ""
    private var durationMs: Long = 0L
    private var lyrics: List<LyricLine> = emptyList()
    private var lyricsOffsetMs: Long = 0L

    /** 外推基准：最后一次真实位置 + 它到达时的单调时钟。 */
    private var basePositionMs: Long = 0L
    private var baseRealtime: Long = 0L

    /** 上一次真正发出去的那一帧，用来判断"这次要不要重发"（通知每发一次都会跨进程）。 */
    private var lastRenderKey: String = ""
    private var lastPromoted: Boolean? = null

    private val segments: List<Notification.ProgressStyle.Segment> by lazy {
        List(PROGRESS_SEGMENTS) { Notification.ProgressStyle.Segment(1) }
    }

    /** ticker 是否已经排进主线程队列（避免重复排队导致同一拍跑两次）。 */
    private var tickerPending = false

    private val ticker = object : Runnable {
        override fun run() {
            tickerPending = false
            if (!posted) {
                return
            }
            // 外推推进：行下标或百分比没变时 render 自己会早退，这里只负责续订下一拍。
            render(force = false)
            startTicker()
        }
    }

    /**
     * 续订 ticker（幂等）。
     *
     * 只在"播放中且已经发过通知"时续订；暂停/停止后自然停摆，不会留一个空转的
     * Handler 每 500ms 唤醒一次进程。
     */
    private fun startTicker() {
        val current = handler ?: return
        if (!posted || !playing) {
            current.removeCallbacks(ticker)
            tickerPending = false
            return
        }
        if (tickerPending) {
            // 已经在队列里：不要每来一条 Dart 上报就把它推迟 500ms，否则 ticker 永远跑不到。
            return
        }
        current.postDelayed(ticker, TICK_MS)
        tickerPending = true
    }

    /** 绑定进程级上下文与会话结束时的兜底出口；重复调用只替换上下文，不重置状态。 */
    fun attach(context: Context) {
        appContext = context.applicationContext
        if (handler == null) {
            handler = Handler(Looper.getMainLooper())
        }
        LiveUpdateController.ensureChannel(appContext!!)
    }

    /** 用户设置开关：关掉立即撤下流体云通知，但保留状态，重新打开时按当前进度重建。 */
    fun setEnabled(value: Boolean) {
        if (enabled == value) {
            return
        }
        enabled = value
        if (!value) {
            cancel()
        } else if (playing || title.isNotEmpty()) {
            render(force = true)
        }
    }

    fun isEnabled(): Boolean = enabled

    /** 当前绑定的应用上下文；未 attach 时为 null（Qt 桥用它判断能否上报）。 */
    fun contextOrNull(): Context? = appContext

    /**
     * 注入外部封面（Qt FullMode）。
     *
     * 只保存引用、不 recycle：调用方已经做了拷贝，这张图的生命周期由本对象与
     * 通知（SystemUI 异步读取）共同决定。传 null 表示回到"跟随媒体会话封面"。
     */
    fun setExternalCover(bitmap: Bitmap?) {
        externalCover = bitmap
    }

    private fun currentCover(): Bitmap? {
        val external = externalCover
        if (external != null && !external.isRecycled) {
            return external
        }
        return MediaSessionHost.coverBitmap
    }

    /**
     * 上报一次真实状态。
     *
     * 只在「身份 / 歌词 / 播放态 / 时长」变化时立刻重绘；纯位置推进交给 ticker，
     * 避免 Dart 的 10Hz 节拍每次都跨进程发一条通知。
     */
    fun update(state: State) {
        // [用户选择] 去掉云朵卡（ProgressStyle 通知 id=2），只保留系统媒体卡。
        if (posted) {
            cancel()
        }
        return
        val context = appContext ?: return
        if (!enabled || !LiveUpdateController.isSupported()) {
            // 不支持的系统上不发第二条通知：那只会变成媒体卡下方的一条重复常驻通知。
            cancel()
            return
        }
        if (state.title.isEmpty()) {
            cancel()
            return
        }
        val trackKey = trackKeyOf(state)
        val identityChanged = trackKey != trackKeyOfCurrent()
        val playChanged = state.playing != playing
        title = state.title
        artist = state.artist
        album = state.album
        durationMs = state.durationMs
        lyrics = state.lyrics
        lyricsOffsetMs = state.lyricsOffsetMs
        playing = state.playing
        basePositionMs = state.positionMs.coerceAtLeast(0L)
        baseRealtime = SystemClock.elapsedRealtime()
        // 提升资格是官方口径的"能不能上云"：它已经把 POST_PROMOTED_NOTIFICATIONS、
        // 应用通知开关和用户在设置里的实时更新开关合在一起。不具备时宁可不发——
        // 否则通知栏里只会多出一条与媒体卡重复的常驻通知。
        if (!LiveUpdateController.canPostPromoted(context)) {
            cancel()
            return
        }
        // 身份/播放态变了就强制重绘；否则按 key 去重（位置推进大多落在这一支）。
        render(force = identityChanged || playChanged)
        startTicker()
    }

    /** 显式收尾（停止播放 / 宿主 shutdown / 用户关闭开关）。幂等。 */
    fun cancel() {
        val context = appContext
        posted = false
        lastRenderKey = ""
        lastPromoted = null
        handler?.removeCallbacks(ticker)
        tickerPending = false
        if (context == null) {
            return
        }
        try {
            val manager = context.getSystemService(Context.NOTIFICATION_SERVICE) as? android.app.NotificationManager
            manager?.cancel(LiveUpdateController.NOTIFICATION_ID)
        } catch (failure: Throwable) {
            Log.w(TAG, "cancel live update failed", failure)
        }
    }

    /** 进程级收尾：撤通知 + 复位全部状态（下次播放重新 attach）。 */
    fun release() {
        cancel()
        handler?.removeCallbacks(ticker)
        handler = null
        appContext = null
        title = ""
        artist = ""
        album = ""
        durationMs = 0L
        lyrics = emptyList()
        lyricsOffsetMs = 0L
        playing = false
        basePositionMs = 0L
        externalCover = null
    }

    // ── 渲染 ─────────────────────────────────────────────────────────────────

    /**
     * 算当前外推位置，再决定要不要重发。
     *
     * @param force 身份/播放态/开关变化时强制重发，跳过"内容没变"的判断。
     */
    private fun render(force: Boolean) {
        val context = appContext ?: return
        if (title.isEmpty()) {
            cancel()
            return
        }
        val position = currentPositionMs()
        val lineIndex = LyricTimeline.indexAt(lyrics, position, lyricsOffsetMs)
        val percent = LyricTimeline.percentAt(position, durationMs)
        val key = buildString(64) {
            append(if (playing) '1' else '0')
            append('|').append(title)
            append('|').append(artist)
            append('|').append(album)
            // 不把"秒"放进 key：位置每秒都变，但通知只在行切换或进度百分比变化时才有可见差异。
            append('|').append(lineIndex)
            append('|').append(percent)
            // [cover] 封面也必须进 key：换曲后位图经常晚一拍才到（title 早已变了，
            // 而这时 key 其余部分完全相同）——不含封面就会永远停在上一张专辑图。
            append('|').append(System.identityHashCode(currentCover()))
        }
        if (!force && key == lastRenderKey) {
            return
        }
        try {
            // 厂商裁剪/渠道被关时 build 会抛（NoSuchMethodError / SecurityException），
            // 必须和 notify 一起收进同一个 try：ticker 里抛出去就是一次未捕获崩溃。
            val notification = buildNotification(context, lineIndex, percent)
            val manager = context.getSystemService(Context.NOTIFICATION_SERVICE) as? android.app.NotificationManager
            manager?.notify(LiveUpdateController.NOTIFICATION_ID, notification)
            lastRenderKey = key
            val wasPosted = posted
            posted = true
            // 只在首次上云时采样提升结果：后续更新不会改变"有没有被提升"这件事。
            if (!wasPosted) {
                LiveUpdateController.watchPromotion(context) { promoted -> lastPromoted = promoted }
            }
            startTicker()
        } catch (failure: Throwable) {
            // SecurityException（渠道被删）/ DeadObjectException（系统重启通知服务）：
            // 播放不受影响，撤销本条并在下一次 update 时重建。
            Log.w(TAG, "post live update failed", failure)
            posted = false
        }
    }

    private fun buildNotification(
        context: Context,
        lineIndex: Int,
        percent: Int,
    ): Notification {
        val builder = Notification.Builder(context, LiveUpdateController.CHANNEL_ID)
            .setSmallIcon(context.applicationInfo.icon)
            .setContentTitle(title)
            // 卡片第 2 行放**当前歌词**：ColorOS 的流体云卡片只渲染
            // contentTitle / contentText / subText 三行，而 `shortCriticalText`
            // 只出现在状态栏胶囊里。歌词放在这里才会在展开的卡片上看得见。
            .setContentText(cardText(lineIndex))
            .setSubText(secondaryText())
            .setOngoing(true)
            .setOnlyAlertOnce(true)
            .setShowWhen(false)
            .setCategory(Notification.CATEGORY_PROGRESS)
            .setVisibility(Notification.VISIBILITY_PUBLIC)
            .setSortKey("rhine-live")

        // 封面：与媒体卡共用同一份解码结果（MediaSessionHost.coverBitmap，长边 512）。
        try {
            val cover = coverProvider()
            if (cover != null && !cover.isRecycled) {
                builder.setLargeIcon(cover)
            }
        } catch (failure: Throwable) {
            Log.w(TAG, "cover unavailable", failure)
        }

        // 进度型 style 与短关键文案只在 API 36+ 存在；厂商裁剪时整段兜底。
        if (LiveUpdateController.isSupported()) {
            try {
                val style = Notification.ProgressStyle()
                    .setProgressSegments(segments)
                    .setStyledByProgress(true)
                    .setProgress(percent)
                builder.setStyle(style)
            } catch (failure: Throwable) {
                Log.w(TAG, "ProgressStyle unavailable", failure)
            }
            try {
                builder.setShortCriticalText(shortCriticalText(lineIndex))
            } catch (failure: Throwable) {
                Log.w(TAG, "setShortCriticalText unavailable", failure)
            }
            try {
                builder.setRequestPromotedOngoing(true)
            } catch (failure: Throwable) {
                Log.w(TAG, "setRequestPromotedOngoing unavailable", failure)
            }
            // 部分 ROM 只读原始 extra，不看 Builder 方法（接入文档 §2 第 6 条）。
            builder.addExtras(Bundle().apply { putBoolean("android.requestPromotedOngoing", true) })
        }

        // 点击回到面板；没有 launchIntent（包被禁用）时不挂，避免 PendingIntent NPE。
        val launchIntent = context.packageManager.getLaunchIntentForPackage(context.packageName)
        if (launchIntent != null) {
            builder.setContentIntent(
                PendingIntent.getActivity(
                    context,
                    0,
                    launchIntent,
                    PendingIntent.FLAG_IMMUTABLE or PendingIntent.FLAG_UPDATE_CURRENT,
                )
            )
        }

        // 云朵卡片上通常只渲染图标+文案，这里的按钮是通知栏展开态的控制面。
        if (actionAvailable()) {
            builder.addAction(
                action(
                    context,
                    MediaSessionHost.ACTION_PREV,
                    "上一曲",
                    android.R.drawable.ic_media_previous,
                )
            )
            builder.addAction(
                action(
                    context,
                    if (playing) MediaSessionHost.ACTION_PAUSE else MediaSessionHost.ACTION_PLAY,
                    if (playing) "暂停" else "播放",
                    if (playing) android.R.drawable.ic_media_pause else android.R.drawable.ic_media_play,
                )
            )
            builder.addAction(
                action(
                    context,
                    MediaSessionHost.ACTION_NEXT,
                    "下一曲",
                    android.R.drawable.ic_media_next,
                )
            )
        }
        return builder.build()
    }

    private fun action(context: Context, action: String, label: String, icon: Int): Notification.Action {
        val intent = Intent(context, actionTarget).setAction(action)
        val pending = PendingIntent.getService(
            context,
            action.hashCode() xor 0x4c495645,
            intent,
            PendingIntent.FLAG_IMMUTABLE or PendingIntent.FLAG_UPDATE_CURRENT,
        )
        return Notification.Action.Builder(Icon.createWithResource(context, icon), label, pending).build()
    }

    /** 卡片第 2 行：当前歌词；没有歌词时退回歌手·专辑。 */
    private fun cardText(lineIndex: Int): String {
        val line = lyrics.getOrNull(lineIndex)?.text?.trim().orEmpty()
        return if (line.isNotEmpty()) line else secondaryText()
    }

    /** 卡片第 3 行（也是没有歌词时的兜底）：歌手 · 专辑。 */
    private fun secondaryText(): String {
        if (artist.isEmpty()) {
            return if (album.isEmpty()) "RHINE MUSIC DATABASE" else album
        }
        return if (album.isEmpty()) artist else artist + " · " + album
    }

    /**
     * 卡片最显眼那行：当前歌词。
     *
     * 没有歌词时间轴时退回歌手/曲名，而不是留一条空字符串——空的关键文案会让部分 ROM
     * 直接放弃提升（它需要有一段可变的状态文本才会渲染云朵）。
     */
    private fun shortCriticalText(lineIndex: Int): String {
        val line = lyrics.getOrNull(lineIndex)?.text?.trim().orEmpty()
        if (line.isNotEmpty()) {
            return LyricTimeline.truncate(line, SHORT_TEXT_MAX_CHARS)
        }
        return LyricTimeline.truncate(if (artist.isNotEmpty()) artist else title, SHORT_TEXT_MAX_CHARS)
    }

    // ── 时间轴 ───────────────────────────────────────────────────────────────

    /**
     * 外推当前位置：真实基准 + 单调时钟差；暂停时就是基准位置，不外推。
     *
     * 只用于**显示**，且每次 Dart 上报都会重置基准，所以不会累积漂移。
     */
    private fun currentPositionMs(): Long {
        if (!playing) {
            return basePositionMs
        }
        val elapsed = SystemClock.elapsedRealtime() - baseRealtime
        val position = basePositionMs + elapsed.coerceAtLeast(0L)
        return if (durationMs > 0L) position.coerceAtMost(durationMs) else position
    }
    private fun trackKeyOf(state: State): String = buildString(64) {
        append(state.title)
        append('|').append(state.artist)
        append('|').append(state.album)
        append('|').append(state.lyrics.size)
        append('|').append(state.durationMs)
    }

    private fun trackKeyOfCurrent(): String = buildString(64) {
        append(title)
        append('|').append(artist)
        append('|').append(album)
        append('|').append(lyrics.size)
        append('|').append(durationMs)
    }

    /** 诊断：最近一次采样到的提升结果（null = 还没采样 / 未上云）。 */
    fun promotionState(): Boolean? = lastPromoted

    fun isPosted(): Boolean = posted
}