#include "mpris.h"

#include "mprisadaptor.h"

#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QCryptographicHash>
#include <QDebug>
#include <QStringList>
#include <QVariant>

namespace {

const QString kObjectPath = QStringLiteral("/org/mpris/MediaPlayer2");
const QString kNoTrack = QStringLiteral("/org/mpris/MediaPlayer2/TrackList/NoTrack");

// MPRIS carries position and length in microseconds; everything else here is in
// seconds. Converting at this boundary keeps seconds the app's only unit.
qlonglong toMicroseconds(double seconds)
{
    if (!(seconds > 0.0))
        return 0;
    return static_cast<qlonglong>(seconds * 1000000.0);
}

}  // namespace

// ---- org.mpris.MediaPlayer2 -------------------------------------------------

MprisRootAdaptor::MprisRootAdaptor(Mpris *player)
    : QDBusAbstractAdaptor(player), m_player(player)
{
}

QString MprisRootAdaptor::identity() const
{
    return QStringLiteral("huruwave");
}

QString MprisRootAdaptor::desktopEntry() const
{
    // The desktop file's own name, so a client can match the window and its icon.
    return QStringLiteral("huruwave");
}

QStringList MprisRootAdaptor::supportedUriSchemes() const
{
    return {QStringLiteral("file"), QStringLiteral("http"), QStringLiteral("https")};
}

QStringList MprisRootAdaptor::supportedMimeTypes() const
{
    return {QStringLiteral("audio/mpeg"), QStringLiteral("audio/flac"),
            QStringLiteral("audio/ogg"), QStringLiteral("audio/mp4")};
}

void MprisRootAdaptor::Raise()
{
    emit m_player->raiseRequested();
}

void MprisRootAdaptor::Quit()
{
    emit m_player->quitRequested();
}

// ---- org.mpris.MediaPlayer2.Player ------------------------------------------

MprisPlayerAdaptor::MprisPlayerAdaptor(Mpris *player)
    : QDBusAbstractAdaptor(player), m_player(player)
{
}

QString MprisPlayerAdaptor::playbackStatus() const
{
    return m_player->playbackStatus();
}

QString MprisPlayerAdaptor::loopStatus() const
{
    return m_player->loopStatus();
}

bool MprisPlayerAdaptor::shuffle() const
{
    return m_player->shuffle();
}

QVariantMap MprisPlayerAdaptor::metadata() const
{
    return m_player->metadata();
}

double MprisPlayerAdaptor::volume() const
{
    return m_player->volume();
}

qlonglong MprisPlayerAdaptor::position() const
{
    return m_player->positionUs();
}

bool MprisPlayerAdaptor::canGoNext() const
{
    return m_player->canGoNext();
}

bool MprisPlayerAdaptor::canGoPrevious() const
{
    return m_player->canGoPrevious();
}

bool MprisPlayerAdaptor::canPlay() const
{
    return m_player->canPlay();
}

bool MprisPlayerAdaptor::canPause() const
{
    return m_player->canPause();
}

bool MprisPlayerAdaptor::canSeek() const
{
    return m_player->canSeek();
}

void MprisPlayerAdaptor::setLoopStatus(const QString &status)
{
    // MPRIS: None | Track | Playlist. The app: 0 off, 1 all, 2 one.
    int mode = 0;
    if (status == QStringLiteral("Track"))
        mode = 2;
    else if (status == QStringLiteral("Playlist"))
        mode = 1;
    emit m_player->repeatRequested(mode);
}

void MprisPlayerAdaptor::setShuffle(bool shuffle)
{
    emit m_player->shuffleRequested(shuffle);
}

void MprisPlayerAdaptor::setVolume(double volume)
{
    emit m_player->volumeRequested(qBound(0, qRound(volume * 100.0), 130));
}

void MprisPlayerAdaptor::Next()
{
    emit m_player->nextRequested();
}

void MprisPlayerAdaptor::Previous()
{
    emit m_player->previousRequested();
}

void MprisPlayerAdaptor::Pause()
{
    emit m_player->pauseRequested();
}

void MprisPlayerAdaptor::PlayPause()
{
    emit m_player->playPauseRequested();
}

void MprisPlayerAdaptor::Stop()
{
    emit m_player->stopRequested();
}

void MprisPlayerAdaptor::Play()
{
    emit m_player->playRequested();
}

void MprisPlayerAdaptor::Seek(qlonglong offset)
{
    emit m_player->seekRequested(static_cast<double>(offset) / 1000000.0);
}

void MprisPlayerAdaptor::SetPosition(const QDBusObjectPath &trackId, qlonglong position)
{
    // A stale trackid means the client is talking about a track that is no
    // longer loaded; the spec says to ignore that rather than seek blindly.
    if (trackId.path() != m_player->currentTrackId().path())
        return;
    emit m_player->seekAbsoluteRequested(static_cast<double>(position) / 1000000.0);
}

void MprisPlayerAdaptor::OpenUri(const QString &uri)
{
    emit m_player->openUriRequested(uri);
}

// ---- Mpris ------------------------------------------------------------------

Mpris::Mpris(const QString &serviceName, QObject *parent)
    : QObject(parent),
      m_serviceName(serviceName.isEmpty() ? defaultServiceName() : serviceName)
{
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected()) {
        m_lastError = tr("no session bus; MPRIS is unavailable");
        qWarning("huruwave: %s", qUtf8Printable(m_lastError));
        return;
    }

    // Both interfaces live on the one object the spec names, which is why the
    // adaptors are children of this object and registered as adaptors rather
    // than as separate paths.
    m_playerAdaptor = new MprisPlayerAdaptor(this);
    new MprisRootAdaptor(this);

    if (!bus.registerObject(kObjectPath, this, QDBusConnection::ExportAdaptors)) {
        m_lastError = tr("could not export %1 on the session bus").arg(kObjectPath);
        qWarning("huruwave: %s", qUtf8Printable(m_lastError));
        return;
    }
    if (!bus.registerService(m_serviceName)) {
        // Somebody else already owns the name -- normally a second instance of
        // this app. Unregister the object so the bus has nothing half-mounted.
        bus.unregisterObject(kObjectPath);
        m_lastError = tr("the name %1 is already owned on the session bus").arg(m_serviceName);
        qWarning("huruwave: %s", qUtf8Printable(m_lastError));
        return;
    }

    m_available = true;
    emit availableChanged();
}

Mpris::~Mpris()
{
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!m_available || !bus.isConnected())
        return;
    bus.unregisterService(m_serviceName);
    bus.unregisterObject(kObjectPath);
}

QString Mpris::defaultServiceName()
{
    return QStringLiteral("org.mpris.MediaPlayer2.huruwave");
}

QString Mpris::playbackStatus() const
{
    return m_playbackStatus;
}

QString Mpris::loopStatus() const
{
    return m_loopStatus;
}

double Mpris::volume() const
{
    return static_cast<double>(m_volumePercent) / 100.0;
}

bool Mpris::canPause() const
{
    // MPRIS: CanPause is true whenever playback is not stopped — i.e. for Paused
    // as well as Playing. Reporting it only while Playing made a paused player
    // look unpausable/unresumable to clients that gate their controls on it (bar
    // media modules, some media-key daemons), so Play could not bring it back.
    return m_playbackStatus != QStringLiteral("Stopped");
}

QDBusObjectPath Mpris::currentTrackId() const
{
    return trackIdFor(m_url);
}

QDBusObjectPath Mpris::trackIdFor(const QString &url)
{
    if (url.isEmpty())
        return QDBusObjectPath(kNoTrack);
    // A stable id per entry: the same URL gives the same path across runs,
    // which is what a client compares when it re-reads metadata. (qHash does
    // NOT give this — Qt seeds it per process — and its 32 bits collide far
    // sooner than the 64 bits of SHA-256 used here.)
    const QByteArray digest = QCryptographicHash::hash(url.toUtf8(), QCryptographicHash::Sha256);
    return QDBusObjectPath(QStringLiteral("/org/huruwave/track/%1")
                               .arg(QString::fromLatin1(digest.toHex().left(16))));
}

QVariantMap Mpris::buildMetadata(const QString &title, const QString &artist,
                                 const QString &album, const QString &artUrl, double seconds,
                                 const QString &url)
{
    QVariantMap metadata;
    metadata.insert(QStringLiteral("mpris:trackid"), QVariant::fromValue(trackIdFor(url)));
    if (seconds > 0.0)
        metadata.insert(QStringLiteral("mpris:length"), toMicroseconds(seconds));
    if (!artUrl.isEmpty())
        metadata.insert(QStringLiteral("mpris:artUrl"), artUrl);
    if (!title.isEmpty())
        metadata.insert(QStringLiteral("xesam:title"), title);
    if (!artist.isEmpty())
        metadata.insert(QStringLiteral("xesam:artist"), QStringList{artist});
    if (!album.isEmpty())
        metadata.insert(QStringLiteral("xesam:album"), album);
    if (!url.isEmpty())
        metadata.insert(QStringLiteral("xesam:url"), url);
    return metadata;
}

QVariantMap Mpris::metadata() const
{
    return buildMetadata(m_title, m_artist, m_album, m_artUrl,
                         static_cast<double>(m_lengthUs) / 1000000.0, m_url);
}

void Mpris::setNowPlaying(const QString &title, const QString &artist, const QString &album,
                          const QString &artUrl, double seconds, const QString &url)
{
    const qlonglong lengthUs = toMicroseconds(seconds);
    // Three different questions, three different signals: a new TRACK is not the
    // same event as a better length arriving for the same one, and a client that
    // resets its progress bar on every metadata change must not see one.
    const bool identityChanged = title != m_title || url != m_url;
    const bool lengthChanged = lengthUs != m_lengthUs;
    const bool metadataChanged =
        identityChanged || artist != m_artist || album != m_album || artUrl != m_artUrl
        || lengthChanged;

    m_title = title;
    m_artist = artist;
    m_album = album;
    m_artUrl = artUrl;
    m_lengthUs = lengthUs;
    m_url = url;

    if (metadataChanged && m_playerAdaptor)
        m_playerAdaptor->notifyMetadata();
    if (identityChanged) {
        m_positionUs = 0;
        if (m_playerAdaptor)
            m_playerAdaptor->notifyPositionJump();
    }
    // canSeek is length > 0, so the first real duration makes seeking possible.
    if (lengthChanged && m_playerAdaptor)
        m_playerAdaptor->notifyCapabilities();
}

void Mpris::setPlaybackState(bool playing, bool paused)
{
    const QString status = !playing ? QStringLiteral("Stopped")
                                    : (paused ? QStringLiteral("Paused") : QStringLiteral("Playing"));
    if (status == m_playbackStatus)
        return;
    m_playbackStatus = status;
    if (m_playerAdaptor) {
        m_playerAdaptor->notifyPlaybackState();
        m_playerAdaptor->notifyCapabilities();
    }
}

void Mpris::setPosition(double seconds)
{
    // No signal: the spec has clients poll Position, and the audio clock ticks
    // four times a second -- signalling it would flood the bus for nothing.
    m_positionUs = toMicroseconds(seconds);
}

void Mpris::setVolumePercent(int percent)
{
    percent = qBound(0, percent, 130);
    if (percent == m_volumePercent)
        return;
    m_volumePercent = percent;
    if (m_playerAdaptor)
        m_playerAdaptor->notifyVolume();
}

void Mpris::setShuffle(bool shuffle)
{
    if (shuffle == m_shuffle)
        return;
    m_shuffle = shuffle;
    if (m_playerAdaptor)
        m_playerAdaptor->notifyShuffle();
}

void Mpris::setRepeatMode(int mode)
{
    QString status = QStringLiteral("None");
    if (mode == 1)
        status = QStringLiteral("Playlist");
    else if (mode == 2)
        status = QStringLiteral("Track");
    if (status == m_loopStatus)
        return;
    m_loopStatus = status;
    if (m_playerAdaptor)
        m_playerAdaptor->notifyLoopStatus();
}

void Mpris::setQueueCapabilities(bool canGoNext, bool canGoPrevious)
{
    if (canGoNext == m_canGoNext && canGoPrevious == m_canGoPrevious)
        return;
    m_canGoNext = canGoNext;
    m_canGoPrevious = canGoPrevious;
    if (m_playerAdaptor)
        m_playerAdaptor->notifyCapabilities();
}
