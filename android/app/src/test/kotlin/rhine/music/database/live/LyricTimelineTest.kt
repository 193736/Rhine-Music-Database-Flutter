package rhine.music.database.live

import org.junit.Assert.assertEquals
import org.junit.Test

/**
 * 歌词时间轴的纯函数单测：不需要设备、不需要 Android 运行时。
 *
 * 语义对照 Qt/src/LyricsController.cpp:117-131（upper_bound）与接入文档里
 * 「短关键文案只放一行」的约束。
 */
class LyricTimelineTest {

    private val lines = listOf(
        LyricLine(1_000L, "第一行"),
        LyricLine(5_000L, "第二行"),
        LyricLine(9_000L, "第三行"),
    )

    @Test
    fun `before the first line there is no active line`() {
        assertEquals(-1, LyricTimeline.indexAt(lines, 0L, 0L))
        assertEquals(-1, LyricTimeline.indexAt(lines, 999L, 0L))
    }

    @Test
    fun `a line becomes active on its own start millisecond`() {
        assertEquals(0, LyricTimeline.indexAt(lines, 1_000L, 0L))
        assertEquals(1, LyricTimeline.indexAt(lines, 5_000L, 0L))
        assertEquals(2, LyricTimeline.indexAt(lines, 60_000L, 0L))
    }

    @Test
    fun `between lines the previous line stays active`() {
        assertEquals(0, LyricTimeline.indexAt(lines, 4_999L, 0L))
        assertEquals(1, LyricTimeline.indexAt(lines, 8_999L, 0L))
    }

    @Test
    fun `positive offset makes lyrics appear earlier`() {
        // 偏移 +500ms：位置 900ms 时，时间轴等效位置 400ms —— 仍在第一行之前。
        assertEquals(-1, LyricTimeline.indexAt(lines, 900L, 500L))
        assertEquals(0, LyricTimeline.indexAt(lines, 1_500L, 500L))
    }

    @Test
    fun `negative offset delays lyrics`() {
        assertEquals(0, LyricTimeline.indexAt(lines, 1_000L, -500L))
        assertEquals(1, LyricTimeline.indexAt(lines, 5_500L, -500L))
    }

    @Test
    fun `empty timeline always reports no active line`() {
        assertEquals(-1, LyricTimeline.indexAt(emptyList(), 10_000L, 0L))
    }

    @Test
    fun `percent is clamped and zero for unknown duration`() {
        assertEquals(0, LyricTimeline.percentAt(0L, 0L))
        assertEquals(0, LyricTimeline.percentAt(10_000L, 0L))
        assertEquals(50, LyricTimeline.percentAt(120_000L, 240_000L))
        assertEquals(100, LyricTimeline.percentAt(240_000L, 240_000L))
        // 越界位置不能把进度条推过 100（跳转/时钟抖动都会给到这里）。
        assertEquals(100, LyricTimeline.percentAt(300_000L, 240_000L))
        assertEquals(0, LyricTimeline.percentAt(-5L, 240_000L))
    }

    @Test
    fun `truncate keeps short text untouched and cuts long text by code point`() {
        assertEquals("短句", LyricTimeline.truncate("短句", 8))
        assertEquals("12345678…", LyricTimeline.truncate("1234567890", 8))
        // 代理对（emoji）不能被劈成半个字符。
        val emoji = "🎵".repeat(10)
        val cut = LyricTimeline.truncate(emoji, 3)
        assertEquals("🎵🎵🎵…", cut)
        assertEquals(4, cut.codePointCount(0, cut.length))
    }
}
