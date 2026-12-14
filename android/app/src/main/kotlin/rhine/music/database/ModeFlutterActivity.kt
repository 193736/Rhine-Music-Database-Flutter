package rhine.music.database

import android.content.Intent
import android.os.Bundle
import io.flutter.embedding.android.FlutterActivity
import io.flutter.embedding.engine.FlutterEngine
import io.flutter.plugin.common.BinaryMessenger
import io.flutter.plugin.common.MethodChannel
import rhine.music.database.basic.BasicAudioChannel
import rhine.music.database.porting.BasicSettingsChannel
import rhine.music.database.lite.LiteAudioChannel
import rhine.music.database.porting.GalleryChannel
import rhine.music.database.porting.MediaKitChannel
import rhine.music.database.porting.MediaSessionChannel
import rhine.music.database.live.LiveUpdateChannel
import rhine.music.database.porting.PluginBridgeChannel

/** 两套宿主只共用非场景通道，业务 Activity 与返回路由各自独立。 */
abstract class ModeFlutterActivity : FlutterActivity() {
    protected abstract val rhineMode: RhineMode
    protected open val installLiteAudio: Boolean get() = false
    private var messenger: BinaryMessenger? = null
    private var modeChannel: MethodChannel? = null

    override fun onCreate(savedInstanceState: Bundle?) {
        if (!ModeLaunchSession.isAllowed(rhineMode)) {
            // 系统还原任务栈（进程被回收后用户从最近任务/桌面回来）：持久化模式与本宿主
            // 一致就原地恢复。绕回入口会把这个 Activity 留在"没调 super.onCreate"的
            // 状态，而 LaunchTheme 的 windowBackground 是纯黑 —— 那就是黑屏。
            val restored =
                savedInstanceState != null && ModeLaunchSession.restore(this, rhineMode)
            if (!restored) {
                // 真正的冷启动/模式不符：回 Flutter 入口重新决定模式。
                ModeLaunchSession.startEntry(this)
                return
            }
        }
        ModeLaunchSession.attach(this, rhineMode)
        super.onCreate(savedInstanceState)
    }

    override fun configureFlutterEngine(flutterEngine: FlutterEngine) {
        super.configureFlutterEngine(flutterEngine)
        val binaryMessenger = flutterEngine.dartExecutor.binaryMessenger
        messenger = binaryMessenger
        val application = applicationContext
        // 通知与媒体会话先装，BasicAudioChannel 仍拥有同一真实播放器。
        MediaSessionChannel.install(binaryMessenger, { this }, application, this)
        // 流体云 / 实时活动：与媒体会话共用同一份播放状态，只做附加显示。
        LiveUpdateChannel.install(binaryMessenger, application)
        MediaKitChannel.install(binaryMessenger, application, this)
        BasicAudioChannel.install(binaryMessenger) { this }
        BasicSettingsChannel.install(binaryMessenger, application)
        PluginBridgeChannel.install(binaryMessenger, application)
        // 相册写入（详情页长按封面保存）：API 28 的运行时授权结果从这里转发。
        GalleryChannel.install(binaryMessenger, application, this)
        if (installLiteAudio) {
            LiteAudioChannel.install(binaryMessenger) { this }
        }
        modeChannel = ModeChannel.install(binaryMessenger, application)
    }

    override fun onDestroy() {
        MediaKitChannel.uninstall(this)
        LiveUpdateChannel.uninstall()
        MediaSessionChannel.uninstall(this)
        messenger?.let { owner ->
            BasicAudioChannel.uninstall(owner)
            BasicSettingsChannel.uninstall(owner)
            PluginBridgeChannel.uninstall(owner)
            GalleryChannel.uninstall(owner)
            if (installLiteAudio) {
                LiteAudioChannel.uninstall(owner)
            }
        }
        messenger = null
        modeChannel?.setMethodCallHandler(null)
        modeChannel = null
        ModeLaunchSession.detach(this)
        super.onDestroy()
    }

    override fun onRequestPermissionsResult(
        requestCode: Int,
        permissions: Array<out String>,
        grantResults: IntArray,
    ) {
        super.onRequestPermissionsResult(requestCode, permissions, grantResults)
        GalleryChannel.dispatchPermissionResult(requestCode, grantResults)
    }

    override fun onActivityResult(
        requestCode: Int,
        resultCode: Int,
        data: Intent?,
    ) {
        if (
            installLiteAudio &&
            LiteAudioChannel.handleActivityResult(this, requestCode, resultCode, data)
        ) {
            return
        }
        super.onActivityResult(requestCode, resultCode, data)
    }
}
