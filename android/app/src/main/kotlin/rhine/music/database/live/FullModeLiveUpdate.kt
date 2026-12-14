package rhine.music.database.live

import android.content.Context
import android.graphics.Bitmap

/**
 * Qt FullMode（独立的 QtActivity + `RhineMediaService`）到实时活动的 Java 友好入口。
 *
 * 为什么需要这一层：Qt 侧的媒体服务是 **Java**（`Qt/android/src/rhine/music/database/
 * RhineMediaService.java`），而 [MusicLiveUpdate] 是 Kotlin（object + 带默认值的构造参数）。
 * 从 Java 直接调 Kotlin object 要写 `MusicLiveUpdate.INSTANCE` 与 `new State(...)` 八个参数，
 * 且 `Bitmap?`/`LongArray?` 的可空性在 Java 侧没有任何编译期保护。这里把边界收成
 * 六个原始/JDK 类型的方法，Java 侧一行调用即可。
 *
 * 与 Flutter 路径的关系：
 *  - 两条路径不会同时活跃（FullMode 与 Lite 是互斥的窗口所有权）；
 *  - 两条路径最终都落到同一个 [MusicLiveUpdate]，因此通知 id、渠道、提升判定、
 *    500ms 外推的行为完全一致；
 *  - 歌词时间轴各自持有：Flutter 由 Dart 推，FullMode 由 C++ 经 [setLyrics] 推。
 *
 * 线程：Java 侧调用发生在主线程（RhineMediaService 的 update/publish 都在主线程）。
 */
object FullModeLiveUpdate {

    /** C++ 侧推来的歌词时间轴；与 `MusicLiveUpdate` 的对外类型保持同一份定义。 */
    private var lyrics: List<LyricLine> = emptyList()
    private var lyricsOffsetMs: Long = 0L

    /** 上一次交给 [MusicLiveUpdate] 的封面对象，用来识别"同一张图"从而不重复拷贝。 */
    private var externalCoverSource: Bitmap? = null

    /**
     * 绑定上下文（幂等）。Qt 的媒体服务在 onCreate 里调一次即可；
     * 也可以在 [update] 里懒调，避免宿主忘记。
     */
    @JvmStatic
    fun attach(context: Context) {
        MusicLiveUpdate.attach(context)
        // 通知上的控制按钮要发给 Full 的媒体服务（RhineMediaService），
        // 不能再走 Lite 的 MediaPlaybackService。
        MusicLiveUpdate.useFullModeActions()
    }

    /**
     * 一次播放状态上报。
     *
     * @param cover Qt 侧解码好的封面位图，可以为 null（无封面）。
     *        **会被拷贝一份**：Qt 的 `RhineMediaService.update()` 在换封面时会
     *        `recycle()` 旧图，而系统通知的 largeIcon 在 `notify()` 之后仍由 SystemUI
     *        异步读取——直接共享同一个 Bitmap 就是一次 use-after-free。
     */
    @JvmStatic
    fun update(
        playing: Boolean,
        positionMs: Long,
        durationMs: Long,
        title: String?,
        artist: String?,
        album: String?,
        cover: Bitmap?,
    ) {
        val context = context ?: return
        MusicLiveUpdate.attach(context)
        adoptCover(cover)
        MusicLiveUpdate.update(
            MusicLiveUpdate.State(
                playing = playing,
                positionMs = positionMs.coerceAtLeast(0L),
                durationMs = durationMs.coerceAtLeast(0L),
                title = title ?: "",
                artist = artist ?: "",
                album = album ?: "",
                lyrics = lyrics,
                lyricsOffsetMs = lyricsOffsetMs,
            )
        )
    }

    /**
     * 歌词时间轴（C++ 侧调用）。
     *
     * 为什么用 JSON 字符串而不是两个 JNI 数组：C++ 侧用 QJniObject 传 `jlongArray` /
     * `jobjectArray` 要自己 New/Set/Release，任何一处漏写就是 abort；而一行
     * `QJniObject::fromString(json)` 就够。时间轴本来也是 C++/QML 侧现成的 JSON 形状。
     *
     * 格式：`[[起始毫秒, "文本"], ...]`；空数组 / 空串 / 解析失败都表示"没有同步歌词"。
     * 解析失败静默降级为无歌词——云朵卡片仍显示封面与进度。
     *
     * 只更新时间轴，不立刻推送：下一次 [update]（Qt 每秒一次 mediaInfo）会带上新时间轴，
     * 因此 C++ 侧可以在歌词加载、切歌、校准偏移时随意调用，不必关心通知节流。
     */
    @JvmStatic
    fun setLyricsJson(json: String?, offsetMs: Long) {
        lyricsOffsetMs = offsetMs
        if (json.isNullOrBlank()) {
            lyrics = emptyList()
            return
        }
        lyrics = try {
            val array = org.json.JSONArray(json)
            val built = ArrayList<LyricLine>(array.length())
            for (i in 0 until array.length()) {
                val entry = array.optJSONArray(i) ?: continue
                val start = entry.optLong(0, -1L)
                val text = entry.optString(1, "")
                if (start < 0L || text.isBlank()) {
                    continue
                }
                built += LyricLine(start, text)
            }
            built.sortBy { it.startMs }
            built
        } catch (failure: Throwable) {
            // org.json 不是线程安全的运行时状态，这里只解析一次性快照：失败即无歌词。
            emptyList()
        }
    }

    /** 播放清空 / 转待机：撤下云朵卡片（媒体卡由 Qt 自己收尾）。 */
    @JvmStatic
    fun stop() {
        MusicLiveUpdate.cancel()
    }

    /** 进程级收尾（服务 onDestroy）：撤通知并释放全部状态。 */
    @JvmStatic
    fun release() {
        lyrics = emptyList()
        lyricsOffsetMs = 0L
        externalCoverSource = null
        MusicLiveUpdate.setExternalCover(null)
        MusicLiveUpdate.release()
    }

    /** 把 Qt 的位图换成本模块自己持有一份的拷贝（只在换图时拷一次）。 */
    private fun adoptCover(bitmap: Bitmap?) {
        if (bitmap === externalCoverSource) {
            return
        }
        externalCoverSource = bitmap
        // 局部变量承接一次：Kotlin 只对"已判空的局部 val"做智能转换，直接写
        // bitmap.copy(...) 在 nullable 参数上无法通过编译。
        val source = bitmap
        val copy = if (source != null && !source.isRecycled) {
            source.copy(Bitmap.Config.ARGB_8888, false)
        } else {
            null
        }
        MusicLiveUpdate.setExternalCover(copy)
    }

    /** 当前挂载的 Context（由 [MusicLiveUpdate.attach] 记录，这里只做可空判断）。 */
    private val context: Context? get() = MusicLiveUpdate.contextOrNull()
}
