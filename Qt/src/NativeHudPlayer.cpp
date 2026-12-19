#include "NativeHud.h"
#include "DiscoverArtwork.h"
#include "GlassPlayerBar.h"
#include "MusicData.h"
#include "PlayerBar.h"
#include "PlaybackQueueCard.h"
#include <algorithm>
#include <cmath>

bool NativeHud::androidLandscapePlayer() const {
#ifdef Q_OS_ANDROID
    if (m_settingsStageWidth < 1440. || frame["mode"] != "detail" ||
        frame["viewer"].toBool() || !modal.isEmpty() || commentsMode ||
        m_music->player.current.isEmpty()) {
        return false;
    }
    return lyricsMode ||
           (m_music->current["kind"] == "song" &&
            PlaybackQueue::identity(m_music->current) == PlaybackQueue::identity(m_music->player.current));
#else
    return false;
#endif
}

#ifdef Q_OS_ANDROID
void NativeHud::drawAndroidLandscapePlayer(double w) {
    const auto &player = m_music->player;
    const QJsonArray paper{.95, .916, .859, 1.};
    const QJsonArray charcoal{.104, .100, .092, 1.};
    const QJsonArray inkColor{.145, .117, .088, 1.};
    const QJsonArray muted{.36, .313, .252, 1.};
    const QJsonArray light{.986, .941, .858, 1.};
    const QJsonArray amber{.926, .634, .264, 1.};
    const QJsonArray accentInk{.48, .24, .065, 1.};
    const QJsonArray divider{.72, .65, .56, 1.};
    const QJsonArray selection{.91, .80, .64, 1.};

    constexpr double header = 126.;
    constexpr double footerTop = 899.;
    constexpr double centerY = 982.;
    constexpr double edge = 74.;
    const double right = w - edge;
    const double panel = w * .555;
    const double panelWidth = right - panel;
    const double coverSide = std::min(682., w * .29);
    const double coverTop = header + (footerTop - header - coverSide) / 2.;
    const double discDiameter = coverSide * .985;
    const double discX = panel - 70. - discDiameter;
    const double discY = coverTop + (coverSide - discDiameter) / 2.;
    const auto label = [&](const QString &value, double x, double y, double size,
                           double maxWidth, const QJsonArray &color, const QString &weight = "regular") {
        if (maxWidth > 0.) {
            text(fit(value, size, maxWidth, weight), x, y, size, weight, 0., color);
        }
    };
    const auto ellipse = [&](double x, double y, double d, const QJsonArray &color) {
        op({"ellipse", color, x, y, d, d});
    };

    fill(0, 0, w, 1080, paper);
    fill(0, 0, w, header, charcoal);
    fill(0, footerTop, w, 1080 - footerTop, charcoal);
    label(QStringLiteral("RHINE MUSIC"), edge, 38, 36, w * .22 - edge, light, "bold");
    const double nav = w * .235;
    label(QStringLiteral("资料库"), nav, 39, 33, 160, light);
    label(QStringLiteral("正在播放"), nav + 176, 39, 33, 196, amber, "demibold");
    label(QStringLiteral("设置"), nav + 384, 39, 33, 140, light);
    fill(nav + 176, header - 10, 134, 4, amber);
    hit(nav - 16, 0, 176, header, "back", QStringLiteral("资料库"));
    hit(nav + 368, 0, 156, header, "settings", QStringLiteral("设置"));

    // Stationary record and background are reused by the existing HUD layer split.
    ellipse(discX, discY, discDiameter, charcoal);
    for (int i = 1; i <= 16; ++i) {
        const double inset = discDiameter * (.023 + .021 * i);
        op({"ellipse-stroke", i % 2 ? QJsonArray{.22, .21, .19, .8}
                                     : QJsonArray{.13, .125, .115, 1.},
            discX + inset, discY + inset, discDiameter - 2 * inset,
            discDiameter - 2 * inset, 1.8});
    }
    const double spindleX = discX + discDiameter * .5;
    const double spindleY = discY + discDiameter * .5;
    ellipse(spindleX - discDiameter * .145, spindleY - discDiameter * .145, discDiameter * .29, amber);
    ellipse(spindleX - 8., spindleY - 8., 16., charcoal);
    fill(edge - 3., coverTop - 3., coverSide + 6., coverSide + 6., divider);
    fill(edge, coverTop, coverSide, coverSide, QJsonArray{.26, .30, .32, 1.});
    m_staticCommands = int(commands.size());

    const auto cover = m_host->image(player.coverImage);
    if (!cover.isNull()) {
        // Include the arriving image revision in the dirty-rectangle comparison.
        op({"image", player.coverImage, edge, coverTop, coverSide, coverSide,
            QString::number(cover.cacheKey())});
    } else {
        label(player.current["album"].toString(QStringLiteral("RHINE MUSIC")), edge + 28,
              coverTop + 54, 42, coverSide - 56, light, "demibold");
    }

    label(player.current["title"].toString(), panel, 160, 65, panelWidth, inkColor, "bold");
    label(player.current["artist"].toString(), panel, 266, 37, panelWidth, muted);
    label(QStringLiteral("曲目"), panel + 12, 355, 35, 136, lyricsMode ? muted : accentInk, "demibold");
    label(QStringLiteral("歌词"), panel + 172, 355, 35, 136, lyricsMode ? accentInk : muted, "demibold");
    hit(panel, 309, 146, 121, "player:detail", QStringLiteral("曲目"));
    hit(panel + 148, 309, 146, 121, "player:lyrics", QStringLiteral("歌词"));
    fill(panel, 425, panelWidth, 2, divider);
    fill(panel + (lyricsMode ? 160 : 0), 424, 101, 4, accentInk);

    const auto timeLabel = [](double ms) {
        const qint64 seconds = std::isfinite(ms) ? qint64(std::clamp(ms, 0., 359999999.)) / 1000 : 0;
        return QStringLiteral("%1:%2").arg(seconds / 60, 2, 10, QLatin1Char('0'))
                                     .arg(seconds % 60, 2, 10, QLatin1Char('0'));
    };
    if (lyricsMode) {
        const auto &doc = player.lyrics.document();
        const auto lines = doc["lines"].toArray();
        if (lines.isEmpty()) {
            const auto plain = doc["plainText"].toString().split(QLatin1Char('\n'), Qt::SkipEmptyParts);
            if (plain.isEmpty()) {
                const auto message = player.lyrics.message.isEmpty() ? QStringLiteral("暂无歌词")
                                                                     : player.lyrics.message;
                label(message, panel + 12, 492, 32, panelWidth - 24, muted);
            } else {
                for (qsizetype i = 0; i < std::min<qsizetype>(5, plain.size()); ++i) {
                    label(plain.at(i), panel + 12, 450 + i * 75, 32, panelWidth - 24, muted);
                }
            }
        } else {
            const auto active = qsizetype(player.lyrics.index);
            const auto start = std::clamp<qsizetype>(active - 2, 0, std::max<qsizetype>(0, lines.size() - 5));
            for (qsizetype i = start; i < std::min(start + 5, lines.size()); ++i) {
                const auto y = 443. + (i - start) * 85.;
                const auto line = lines.at(i).toObject()["text"].toString();
                label(line, panel + 12, y + 20, 33, panelWidth - 24,
                      i == active ? accentInk : muted, i == active ? "bold" : "regular");
                if (player.state["seekable"].toBool()) {
                    hit(panel, y, panelWidth, 85, "player:lyric-line:" + QString::number(i), line);
                }
            }
        }
    } else {
        const auto &queue = player.queue;
        const int current = queue.index();
        const int first = std::clamp(current - 1, 0, std::max(0, queue.size() - 3));
        for (int i = first; i < std::min(first + 3, queue.size()); ++i) {
            const double y = 445. + (i - first) * 132.;
            const bool selected = i == current;
            const auto track = queue.at(i);
            if (selected) fill(panel, y + 4, panelWidth, 116, selection);
            const auto color = selected ? accentInk : inkColor;
            label(QStringLiteral("%1").arg(i + 1, 2, 10, QLatin1Char('0')), panel + 15, y + 35, 32, 90, color);
            const auto title = track["title"].toString();
            const double durationMs = track["duration"].toDouble(track["dt"].toDouble());
            label(title, panel + 112, y + 33, 36, panelWidth - 248, color,
                  selected ? "demibold" : "regular");
            if (durationMs > 0.) label(timeLabel(durationMs), right - 118, y + 38, 28, 110, muted);
            hit(panel, y, panelWidth, 127, "player:queue:" + QString::number(i), title);
        }
        if (queue.isEmpty()) {
            label(player.current["title"].toString(), panel + 12, 485, 35, panelWidth - 24, accentInk);
        }
    }

    const double position = player.state["position"].toDouble();
    const double duration = player.state["duration"].toDouble();
    const double fraction = duration > 0. && std::isfinite(position)
                                ? std::clamp(position / duration, 0., 1.) : 0.;
    const double seekLeft = edge + 138;
    const double seekRight = w * .52 - 144;
    const double seekWidth = seekRight - seekLeft;
    label(timeLabel(position), edge, centerY - 24, 32, 128, light);
    label(QStringLiteral("-") + timeLabel(duration - position), seekRight + 23, centerY - 24, 32, 126, light);
    fill(seekLeft, centerY - 4, seekWidth, 8, muted);
    if (fraction > 0.) fill(seekLeft, centerY - 4, seekWidth * fraction, 8, amber);
    ellipse(seekLeft + seekWidth * fraction - 13, centerY - 13, 26, light);
    playerBounds = QRectF(0, footerTop, w, 1080 - footerTop);
    if (duration > 0. && player.state["seekable"].toBool()) {
        playerSeekRect = QRectF(seekLeft, centerY - 67, seekWidth, 134);
    }

    const double queueX = right - 54.;
    const double buttonLeft = w * .53;
    const double spacing = (queueX - buttonLeft) / 3.5;
    const double center = buttonLeft + spacing * 1.5;
    GlassPlayerBar::appendSkipIcon(commands, {center - spacing, centerY}, 38, -1, light);
    GlassPlayerBar::appendSkipIcon(commands, {center + spacing, centerY}, 38, 1, light);
    ellipse(center - 57, centerY - 57, 114, amber);
    PlayerBar::State pose;
    pose.playing = player.state["playing"].toBool();
    pose.loading = player.loading;
    GlassPlayerBar::appendPlayIcon(commands, {center, centerY}, 45, pose, charcoal);
    const auto transportHit = [&](double x, const QString &action, const QString &accessibleName) {
        const double targetHalf = std::min(70., spacing * .48);
        hit(x - targetHalf, centerY - 70, 2 * targetHalf, 140, action, accessibleName);
    };
    transportHit(center - spacing, "player:prev", QStringLiteral("上一首"));
    transportHit(center, "player:toggle", pose.playing ? QStringLiteral("暂停") : QStringLiteral("播放"));
    transportHit(center + spacing, "player:next", QStringLiteral("下一首"));
    for (int i = 0; i < 3; ++i) {
        fill(queueX - 23, centerY - 20 + i * 17., i == 2 ? 33 : 46, 4, light);
    }
    hit(queueX - 62, centerY - 70, 124, 140, "player:open", QStringLiteral("播放队列"));
}
#endif

void NativeHud::setDesktopPlayerViewport(double windowHeight, double screenHeight) {
    if (windowHeight <= 0. || screenHeight <= 0.) {
        m_desktopPlayerHeight.reset();
        return;
    }
    const double height = std::clamp(windowHeight * .088, screenHeight * .07, screenHeight * .083);
    m_desktopPlayerHeight = height * 1080. / windowHeight;
}

double NativeHud::desktopPlayerTop() const {
    if (!m_desktopPlayerHeight || m_responsive.compact()) {
        return 1080. - PlayerBar::RowHeight;
    }
    const double inset = frame["glassCase"].toBool() ? GlassPlayerBar::EdgeInset : 0.;
    return 1080. - inset - *m_desktopPlayerHeight;
}

/** 适配播放业务快照；状态栏组件不感知账号、歌词页面或播放器生命周期。 */
void NativeHud::playerBar(double width) {
    const auto &player = m_music->player;
    PlayerBar::State state;
    state.title = player.current.value("title").toString();
    state.artist = player.current.value("artist").toString();
    state.album = player.current.value("album").toString();
    state.cover = player.coverImage;
    state.status = player.status;
    state.mode = player.mode;
    state.positionMs = player.state["position"].toDouble();
    state.durationMs = player.state["duration"].toDouble();
    state.volume = player.state["volume"].toDouble();
    state.playing = player.state["playing"].toBool();
    state.loading = player.loading;
    const bool glass = frame["glassCase"].toBool() && (!m_responsive.compact() || dark);
    if (glass) {
        state.glassPlayPose = m_glassPlayMotion.update(state.playing, lastTime, reduced || state.loading);
    } else {
        m_glassPlayMotion = {};
    }
    // 播放状态翻转时从当前形态（可能正处在上一次过渡中途）开始新的变形；减少动态效果时直接跳到终点。
    if (!m_playMorphReady || reduced || frame["glassCase"].toBool()) {
        m_playMorphReady = true;
        m_playMorphTarget = state.playing;
        m_playMorphFrom = state.playing ? 1 : 0;
        m_playMorphStart = -1;
    } else if (state.playing != m_playMorphTarget) {
        m_playMorphFrom = playMorph(lastTime);
        m_playMorphTarget = state.playing;
        m_playMorphStart = lastTime;
    }
    state.playMorph = playMorph(lastTime);
    state.boxedPlayButton = m_boxedPlayButton;
    state.failed = player.failed;
    state.hasTrack = !player.current.isEmpty();
    const auto liked = m_music->songLiked(player.current);
    state.liked = liked.value_or(false);
    state.likeKnown = liked.has_value();
    state.canLike = state.hasTrack && (m_music->isSiren() || !m_music->uid.isEmpty()) &&
                    !m_music->writeLoading && m_music->canMutate("/like") &&
                    player.current.value("provider").toString(m_music->provider) == m_music->provider;
    state.seekable = player.state["seekable"].toBool();
    state.applicationVolume = PlatformFeatures::ApplicationVolume;
    state.musicVideo = PlatformFeatures::MusicVideo;
    state.sleepTimerActive = m_sleepTimer.active();
    state.sleepTimerWaitingTrack = m_sleepTimer.waitingForTrackEnd();
    state.sleepTimerAnimTime = reduced ? -1. : lastTime;
    state.sleepTimerLabel = m_sleepTimer.badgeText();
    if (m_responsive.compact()) {
        m_responsive.setPlayer(state);
        return;
    }
    if (m_playerAlbumTitle != state.album) {
        m_playerAlbumTitle = state.album;
        m_playerAlbumChanged = lastTime;
    }
    if (!reduced && modal.isEmpty()) {
        state.albumScrollTime = std::max(0., lastTime - m_playerAlbumChanged);
    }
    m_glassPlayerActive = frame["glassCase"].toBool();
    const double inset = m_glassPlayerActive ? GlassPlayerBar::EdgeInset : 0.;
    const double height = m_desktopPlayerHeight.value_or(m_glassPlayerActive ? GlassPlayerBar::RowHeight
                                                                             : PlayerBar::RowHeight);
    const QRectF bounds(inset, 1080. - inset - height, width - 2. * inset, height);
    m_glassSeekMotion.sample(lastTime);
    const bool appleGlass = m_glassPlayerActive && m_glassBackend == GlassBackend::Apple;
    const bool frosted = m_glassPlayerActive && m_glassBackend == GlassBackend::Frosted;
    const auto drawing = m_glassPlayerActive
                             ? GlassPlayerBar::render(state, bounds, dark, *m_glyphs,
                                                      appleGlass ? &glassPlayerSurface : nullptr,
                                                      m_glassSeekMotion.opacity, frosted)
                             : PlayerBar::render(state, bounds, dark, *m_glyphs);
    m_playerAlbumMarqueeActive = drawing.albumScrolling;
    if (frosted) {
        paintFrostedPanel(bounds, GlassPlayerBar::CornerRadius, GlassPlayerBar::FrostedOpacity);
    }
    if (!appleGlass) {
        for (const auto &command : drawing.commands) {
            commands.append(command);
        }
    }
    for (const auto &target : drawing.hits) {
        hits.append(target);
    }
    playerBounds = drawing.inputBounds;
    playerSeekRect = drawing.seek;
    playerVolumeRect = drawing.volume;
}

bool NativeHud::setGlassSeekExpanded(bool expanded) {
    const bool hasSeek = playerSeekRect.has_value() ||
                         (m_responsive.compact() && !state().value("seek").isNull());
    expanded = expanded && m_glassPlayerActive && hasSeek;
    if (m_glassSeekExpanded == expanded) {
        return false;
    }
    m_glassSeekExpanded = expanded;
    m_glassSeekMotion.set(expanded, lastTime, reduced, .13, .16);
    return true;
}

/** 播放键形态 0..1，smoothstep 缓动；静止时直接返回目标端点。 */
double NativeHud::playMorph(double time) const {
    const double target = m_playMorphTarget ? 1 : 0;
    if (m_playMorphStart < 0) {
        return target;
    }
    const double progress = std::clamp((time - m_playMorphStart) / PlayMorphDuration, 0.0, 1.0);
    const double eased = progress * progress * (3 - 2 * progress);
    return m_playMorphFrom + (target - m_playMorphFrom) * eased;
}

/** 队列面板 */
void NativeHud::playerPanel(double x, double y, double width) {
    const auto &player = m_music->player;
    if (!m_queueArtwork) {
        m_queueArtwork = new DiscoverArtwork(m_host, this, CoverThumbnailDimension);
    }
    m_queueArtwork->show(m_music->provider + ":" + QString::number(m_music->accountGeneration()) + ":queue",
                         {});
    queueOffset = std::clamp(queueOffset, 0, PlaybackQueueCard::maximumOffset(player.queue.size()));
    PlaybackQueueCard::Model model;
    model.bounds = {x, y, width, 836};
    model.tracks = player.queue.items();
    model.current = player.current;
    model.cover = player.coverImage;
    model.mode = player.mode;
    model.status = player.status;
    model.currentIndex = player.queue.indexOf(player.current);
    model.offset = queueOffset;
    model.playing = player.state["playing"].toBool();
    model.dark = dark;
    model.glass = frame["glassCase"].toBool();
    model.image = [this](QString url) { return m_queueArtwork ? m_queueArtwork->image(url) : QString(); };
    PlaybackQueueCard::Canvas canvas;
    canvas.fill = [this](double left, double top, double w, double h, QJsonArray color) {
        fill(left, top, w, h, color);
    };
    canvas.text = [this](QString value, double left, double top, double size, QString weight,
                         QJsonArray color) { text(value, left, top, size, weight, 0, color); };
    canvas.fit = [this](QString value, double size, double w, QString weight) {
        return fit(value, size, w, weight);
    };
    canvas.hit = [this](double left, double top, double w, double h, QString action, QString label) {
        hit(left, top, w, h, action, label);
    };
    canvas.image = [this](QString key, double left, double top, double w, double h) {
        // 队列卡片已把歌曲 URL 解析为 Host 缓存键，这里直接提交给 Canvas 取样。
        image(key, left, top, w, h);
    };
    if (m_responsive.compact()) {
        m_responsive.setQueue(model);
        return;
    }
    PlaybackQueueCard::paint(model, canvas);
}
