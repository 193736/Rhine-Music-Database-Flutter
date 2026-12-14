# patches/

## fullmode-lyrics-cpp.patch —— 给 Qt FullMode 补"歌词进云朵"的 C++ 入口（可选）

Java 侧接入**已经完成**（`RhineMediaService.java` ↔ `FullModeLiveUpdate`），所以 FullMode 播放
时已经能看到：**专辑封面 + 曲名/歌手 + 播放进度**。

唯一还没有的，是**逐行歌词**——因为歌词时间轴在 C++ 的 `LyricsController` 里，而
`Qt/android` 与 `Qt/src` 之间只通过 `AndroidMediaSession` 的 JNI 静态方法传元数据。
本补丁加的就是这条"C++ → Java"的单向通道：

```
LyricsController（歌词文档变化 / 切歌 / 校准偏移）
        │  AndroidMediaSession::setLyrics(json, offsetMs)
        ▼
RhineMediaService.setLyrics(String, long)          ← 已在 Java 侧实现
        ▼
FullModeLiveUpdate.setLyricsJson(...)              ← 已在 Kotlin 侧实现
        ▼
MusicLiveUpdate（与 Flutter 路径同一个通知、同一个 ticker）
```

### 应用

```sh
cd <repo>
git apply patches/fullmode-lyrics-cpp.patch
```

补丁只改 `Qt/src/AndroidMediaSession.h` 与 `.cpp`（新增一个方法 + 非 Android 空实现），
不动任何现有函数签名。

### 还差的一处调用（必须自己接）

补丁只提供"通道"，**没有**替你在 `Host` / `LyricsController` 里选调用点——因为那是业务语义
（"什么时候算这首歌的歌词变了"），而且本工作树无法编译验证。参考写法：

```cpp
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

// 在歌词文档被接受、切歌、或偏移改变之后调用一次即可（不需要按秒调用）。
void pushLyricsToAndroid(const QJsonObject &document, qint64 offsetMs) {
    QJsonArray rows;
    for (const QJsonValue &value : document.value("lines").toArray()) {
        const QJsonObject line = value.toObject();
        const double startMs = line.value("startMs").toDouble(-1);
        const QString text = line.value("text").toString();
        if (startMs < 0 || text.isEmpty()) continue;
        rows.append(QJsonArray{qint64(startMs), text});
    }
    const QByteArray json = QJsonDocument(rows).toJson(QJsonDocument::Compact);
    AndroidMediaSession::setLyrics(QString::fromUtf8(json), offsetMs);
}
```

字段名以 `Qt/src/LyricsController.cpp` 里实际写进 `document` 的键为准（本仓未包含该文件，
不要凭猜测改键名）。偏移取 `document.offsetMs + globalOffsetMs`，与 `activeLineIndex` 同向。

### 验证

```sh
adb shell dumpsys notification --noredact | findstr /i promoted
```

条目 flags 含 `0x40000000` 即已上云；此时卡片主行应随播放逐行变化。

> 状态：**未编译验证**。本工作树没有 Qt 6.12 Android kit、NDK 与 CMake，无法构建 C++ 侧。
