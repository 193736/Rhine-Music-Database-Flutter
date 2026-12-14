package rhine.music.database.live

/**
 * 歌词时间轴的纯函数层（无 Android 依赖，可在 JVM 单测里直接跑）。
 *
 * 语义与 Qt 侧一致（Qt/src/LyricsController.cpp:117-131 activeLineIndex）：
 * 取时间轴上**最后一个 startMs <= 播放位置**的行，行之间不插值、不排序、不校验升序——
 * 升序是调用方的契约，这里只做二分。
 */
data class LyricLine(val startMs: Long, val text: String)

object LyricTimeline {

    /**
     * 当前行下标；返回 -1 表示还没到第一行（前奏）。
     *
     * @param positionMs 播放位置（毫秒，非负）
     * @param offsetMs   歌词偏移：正值让歌词更早出现（与 Qt 的
     *                   `position + document.offsetMs + globalOffsetMs` 同向）
     */
    fun indexAt(lines: List<LyricLine>, positionMs: Long, offsetMs: Long): Int {
        if (lines.isEmpty()) {
            return -1
        }
        val target = positionMs - offsetMs
        var low = 0
        var high = lines.size - 1
        var answer = -1
        while (low <= high) {
            val mid = (low + high) ushr 1
            if (lines[mid].startMs <= target) {
                answer = mid
                low = mid + 1
            } else {
                high = mid - 1
            }
        }
        return answer
    }

    /** 播放进度百分比（0..100）；时长未知时恒为 0。 */
    fun percentAt(positionMs: Long, durationMs: Long): Int {
        if (durationMs <= 0L) {
            return 0
        }
        val clamped = positionMs.coerceIn(0L, durationMs)
        return ((clamped * 100L) / durationMs).toInt().coerceIn(0, 100)
    }

    /** 按码点截断并加省略号；不拆代理对。 */
    fun truncate(text: String, maxChars: Int): String {
        if (maxChars <= 0) {
            return ""
        }
        if (text.length <= maxChars) {
            return text
        }
        val end = text.offsetByCodePoints(0, maxChars)
        return text.substring(0, end) + "…"
    }
}
