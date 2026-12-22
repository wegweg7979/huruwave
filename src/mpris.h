#pragma once

#include <QDBusObjectPath>
#include <QObject>
#include <QString>

class MprisPlayerAdaptor;

// MPRIS, so the desktop can see and drive this player.
//
// Without it huruwave is invisible to everything that speaks the one standard
// media interface on Linux: Omarchy's own bar media module (which enumerates
// org.mpris.MediaPlayer2 through playerctl), the media keys, and anything else
// that asks the bus "who is playing". mpv has its own MPRIS bridge, but it is
// mpv's, not ours -- it would report mpv's identity, mpv's single file, and none
// of the app's queue.
//
// This class owns no playback logic. QML pushes what is playing into it and
// listens to the signals a D-Bus client's calls produce, so the queue stays
// where it already lives (Main.qml) instead of being duplicated behind the bus.
class Mpris : public QObject {
    Q_OBJECT
    // No QML properties: nothing in QML reads availability or the last error
    // (the bus either works or the player works without it), so exposing them
    // only invites dead bindings. The C++ getters remain for main/tests.

public:
    explicit Mpris(const QString &serviceName = {}, QObject *parent = nullptr);
    ~Mpris() override;

    // False when there is no session bus, or the name is already taken by
    // another instance. The player still works; it is just not on the bus.
    bool available() const { return m_available; }
    QString lastError() const { return m_lastError; }

    static QString defaultServiceName();

    // --- read by the D-Bus adaptors ---------------------------------------
    QString playbackStatus() const;  // Playing | Paused | Stopped
    QString loopStatus() const;      // None | Playlist | Track
    bool shuffle() const { return m_shuffle; }
    double volume() const;           // 0.0 .. 1.0 (the app's own 0..130 becomes 0..1.3)
    qlonglong positionUs() const { return m_positionUs; }
    QVariantMap metadata() const;
    bool canGoNext() const { return m_canGoNext; }
    bool canGoPrevious() const { return m_canGoPrevious; }
    bool canPlay() const { return m_playbackStatus != QStringLiteral("Playing"); }
    bool canPause() const;
    bool canSeek() const { return m_lengthUs > 0; }
    QDBusObjectPath currentTrackId() const;

    // --- pushed in by QML -------------------------------------------------
    Q_INVOKABLE void setNowPlaying(const QString &title, const QString &artist,
                                   const QString &album, const QString &artUrl, double seconds,
                                   const QString &url);
    Q_INVOKABLE void setPlaybackState(bool playing, bool paused);
    Q_INVOKABLE void setPosition(double seconds);
    Q_INVOKABLE void setVolumePercent(int percent);
    Q_INVOKABLE void setShuffle(bool shuffle);
    Q_INVOKABLE void setRepeatMode(int mode);  // 0 = off, 1 = all, 2 = one
    Q_INVOKABLE void setQueueCapabilities(bool canGoNext, bool canGoPrevious);

    // The metadata map, pure and static so the key names can be tested without a
    // bus: these strings are the whole interface, and a typo shows up as a bar
    // widget with a blank title.
    static QVariantMap buildMetadata(const QString &title, const QString &artist,
                                     const QString &album, const QString &artUrl,
                                     double seconds, const QString &url);
    static QDBusObjectPath trackIdFor(const QString &url);

signals:
    void availableChanged();
    // What a bus client asked for. Main.qml connects these to the same
    // functions the window's own controls call.
    void nextRequested();
    void previousRequested();
    void playPauseRequested();
    void playRequested();
    void pauseRequested();
    void stopRequested();
    void seekRequested(double seconds);
    void seekAbsoluteRequested(double seconds);
    void volumeRequested(int percent);
    void shuffleRequested(bool shuffle);
    void repeatRequested(int mode);
    void openUriRequested(const QString &uri);
    void raiseRequested();
    void quitRequested();

private:
    QString m_serviceName;
    QString m_lastError;
    bool m_available = false;
    QString m_playbackStatus = QStringLiteral("Stopped");
    QString m_loopStatus = QStringLiteral("None");
    bool m_shuffle = false;
    int m_volumePercent = 100;
    qlonglong m_positionUs = 0;
    qlonglong m_lengthUs = 0;
    QString m_title;
    QString m_artist;
    QString m_album;
    QString m_artUrl;
    QString m_url;
    bool m_canGoNext = false;
    bool m_canGoPrevious = false;
    MprisPlayerAdaptor *m_playerAdaptor = nullptr;
};
