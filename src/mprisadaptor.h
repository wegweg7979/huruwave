#pragma once

#include <QDBusAbstractAdaptor>
#include <QDBusObjectPath>
#include <QStringList>
#include <QVariantMap>

class Mpris;

// The two interfaces MPRIS defines, both exported at /org/mpris/MediaPlayer2:
//
//  * org.mpris.MediaPlayer2        -- who we are, Quit and Raise
//  * org.mpris.MediaPlayer2.Player -- transport, metadata, volume
//
// The adaptors only read the owning Mpris object and forward calls back to it as
// signals, so nothing here knows about QML or about mpv. Qt's adaptor machinery
// relays each Q_PROPERTY's NOTIFY signal as org.freedesktop.DBus.Properties.
// PropertiesChanged, which is what makes Omarchy's bar and playerctl react
// without polling.
class MprisRootAdaptor : public QDBusAbstractAdaptor {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.mpris.MediaPlayer2")
    Q_PROPERTY(bool CanQuit READ canQuit CONSTANT)
    Q_PROPERTY(bool CanRaise READ canRaise CONSTANT)
    Q_PROPERTY(bool HasTrackList READ hasTrackList CONSTANT)
    Q_PROPERTY(QString Identity READ identity CONSTANT)
    Q_PROPERTY(QString DesktopEntry READ desktopEntry CONSTANT)
    Q_PROPERTY(QStringList SupportedUriSchemes READ supportedUriSchemes CONSTANT)
    Q_PROPERTY(QStringList SupportedMimeTypes READ supportedMimeTypes CONSTANT)

public:
    explicit MprisRootAdaptor(Mpris *player);

    bool canQuit() const { return true; }
    bool canRaise() const { return true; }
    bool hasTrackList() const { return false; }
    QString identity() const;
    QString desktopEntry() const;
    QStringList supportedUriSchemes() const;
    QStringList supportedMimeTypes() const;

public slots:
    void Raise();
    void Quit();

private:
    Mpris *m_player = nullptr;
};

class MprisPlayerAdaptor : public QDBusAbstractAdaptor {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.mpris.MediaPlayer2.Player")
    Q_PROPERTY(QString PlaybackStatus READ playbackStatus NOTIFY playbackStateChanged)
    Q_PROPERTY(QString LoopStatus READ loopStatus WRITE setLoopStatus NOTIFY loopStatusChanged)
    Q_PROPERTY(double Rate READ rate CONSTANT)
    Q_PROPERTY(bool Shuffle READ shuffle WRITE setShuffle NOTIFY shuffleChanged)
    Q_PROPERTY(QVariantMap Metadata READ metadata NOTIFY metadataChanged)
    Q_PROPERTY(double Volume READ volume WRITE setVolume NOTIFY volumeChanged)
    Q_PROPERTY(qlonglong Position READ position NOTIFY positionJumped)
    Q_PROPERTY(double MinimumRate READ minimumRate CONSTANT)
    Q_PROPERTY(double MaximumRate READ maximumRate CONSTANT)
    Q_PROPERTY(bool CanGoNext READ canGoNext NOTIFY capabilitiesChanged)
    Q_PROPERTY(bool CanGoPrevious READ canGoPrevious NOTIFY capabilitiesChanged)
    Q_PROPERTY(bool CanPlay READ canPlay NOTIFY capabilitiesChanged)
    Q_PROPERTY(bool CanPause READ canPause NOTIFY capabilitiesChanged)
    Q_PROPERTY(bool CanSeek READ canSeek NOTIFY capabilitiesChanged)
    Q_PROPERTY(bool CanControl READ canControl NOTIFY capabilitiesChanged)

public:
    explicit MprisPlayerAdaptor(Mpris *player);

    QString playbackStatus() const;
    QString loopStatus() const;
    double rate() const { return 1.0; }
    double minimumRate() const { return 1.0; }
    double maximumRate() const { return 1.0; }
    bool shuffle() const;
    QVariantMap metadata() const;
    double volume() const;
    qlonglong position() const;
    bool canGoNext() const;
    bool canGoPrevious() const;
    bool canPlay() const;
    bool canPause() const;
    bool canSeek() const;
    bool canControl() const { return true; }

    // Mpris tells the adaptor when a value changed; the NOTIFY signals then
    // become PropertiesChanged on the bus.
    void notifyPlaybackState() { emit playbackStateChanged(); }
    void notifyMetadata() { emit metadataChanged(); }
    void notifyVolume() { emit volumeChanged(); }
    void notifyShuffle() { emit shuffleChanged(); }
    void notifyLoopStatus() { emit loopStatusChanged(); }
    void notifyCapabilities() { emit capabilitiesChanged(); }
    // Position is deliberately not a NOTIFY property in the usual sense: the
    // spec expects clients to poll it, and signalling every tick would put the
    // bus on the audio clock.
    void notifyPositionJump() { emit positionJumped(); }

    void setLoopStatus(const QString &status);
    void setShuffle(bool shuffle);
    void setVolume(double volume);

public slots:
    void Next();
    void Previous();
    void Pause();
    void PlayPause();
    void Stop();
    void Play();
    void Seek(qlonglong offset);
    void SetPosition(const QDBusObjectPath &trackId, qlonglong position);
    void OpenUri(const QString &uri);

signals:
    void playbackStateChanged();
    void metadataChanged();
    void volumeChanged();
    void shuffleChanged();
    void loopStatusChanged();
    void capabilitiesChanged();
    void positionJumped();

private:
    Mpris *m_player = nullptr;
};
