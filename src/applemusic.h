#pragma once

#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariantList>

#include "applesession.h"
#include "appletoken.h"

// Apple Music, through the catalog API the music.apple.com web player itself calls
// (amp-api.music.apple.com), with that player's own developer token.
//
// What this can and cannot do, measured rather than assumed (2026-12):
//
//  * The API needs a developer JWT, which music.apple.com publishes inside its own
//    JavaScript bundle -- see appletoken.h. It is scraped once, cached until
//    shortly before its `exp`, and re-scraped when the API refuses it. No Apple
//    account and no MusicKit key are involved.
//  * SEARCH, charts, genres, albums, artists and Apple's own playlists answer with
//    that token alone. Search returns typed data carrying the song's real album,
//    so a row can name its album instead of the collection it happened to match.
//  * PLAYBACK is still the 30-second PREVIEW Apple publishes per track
//    (`previews[0].url`, a plain .m4a that mpv decodes). The full track's HLS is
//    FairPlay, so it is not offered here: a row with no preview carries no `url`
//    and offers its music.apple.com page instead.
//  * A session (the `media-user-token` cookie AppleSession already finds) is sent
//    when it exists. It buys nothing this class returns yet -- lyrics, library and
//    Made-for-You need UI this provider does not have -- but it must never break
//    plain search, so one refusal retries without it.
//  * If the bundle stops yielding a token, the provider falls back to the older
//    iTunes Search API for that call and says so through `transport`, rather than
//    going dark. `parseResults()` is that path; `parseSearch()` is amp-api.
class AppleMusic : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    Q_PROPERTY(QString lastError READ lastError NOTIFY lastErrorChanged)
    Q_PROPERTY(QString region READ region NOTIFY regionChanged)
    Q_PROPERTY(QString transport READ transport NOTIFY transportChanged)

public:
    explicit AppleMusic(QObject *parent = nullptr, const QString &tokenCachePath = {});
    ~AppleMusic() override;

    bool busy() const
    {
        return m_searchReply != nullptr || m_pageReply != nullptr || m_bundleReply != nullptr;
    }
    QString lastError() const { return m_lastError; }
    // The storefront country, which decides what the catalog returns.
    QString region() const { return m_region; }
    // "web" (amp-api) or "itunes" (the fallback). What served the last search.
    QString transport() const { return m_transport; }

    // The Apple session already on this machine: its `geo` cookie picks the
    // storefront and its `media-user-token` travels with catalog calls. A jar with
    // neither leaves this provider exactly as it was.
    void useSession(const AppleSession::Jar &jar);

    // Both pure and static so the mapping is testable without the network.
    // amp-api `results.songs.data`, ordered by `results.topResults.data`.
    static QVariantList parseSearch(const QByteArray &json);
    // The older iTunes Search API, kept for the fallback path.
    static QVariantList parseResults(const QByteArray &json);
    // amp-api album resource: `data[0].relationships.tracks.data`.
    static QVariantList parseAlbum(const QByteArray &json);

    Q_INVOKABLE void search(const QString &query);
    // Next page of the current search (QML appends). No-op while busy or when
    // nothing is pending.
    Q_INVOKABLE void loadMore();
    // The album with this catalog id, as its track list.
    Q_INVOKABLE void loadAlbum(const QString &albumId);
    // Re-reads the borrowed browser session (sign-in may have happened since
    // launch). QML calls this whenever the DRM surface opens.
    Q_INVOKABLE void refreshSession();

signals:
    void busyChanged();
    void lastErrorChanged();
    void regionChanged();
    void transportChanged();
    // Same shape as the YouTube Music provider, plus `album`, `webUrl` and
    // `playable` -- the UI does not need to know which provider a row came from.
    void tracksReady(const QVariantList &tracks);
    void failed(const QString &message);

private:
    enum class PendingMode { Search, Album };

    void fail(const QString &message);
    void fetchDeveloperToken();
    void fetchBundle(const QString &path);
    void abortPending();
    void applyCatalogHeaders(QNetworkRequest &request) const;
    // True when the 401 was handled by retrying (without session, or with a
    // freshly scraped token); the retry re-dispatches by pending mode.
    bool handleAuthRetry(int status);
    void requestSearch();
    void requestAlbum();
    void requestItunesSearch();
    void requestItunesAlbum();
    void finishSearch(QNetworkReply *reply);
    void finishAlbum(QNetworkReply *reply);
    void finishItunesSearch(QNetworkReply *reply);
    void fallBackToItunes(const QString &why);
    QNetworkReply *get(const QUrl &url, int timeoutMs);
    bool sendSession() const { return m_sendSession && !m_mediaUserToken.isEmpty(); }
    QString storefront() const { return m_region.toLower(); }

    QNetworkAccessManager m_network;
    QNetworkReply *m_searchReply = nullptr;
    QNetworkReply *m_pageReply = nullptr;
    QNetworkReply *m_bundleReply = nullptr;
    AppleToken::Token m_token;
    QString m_tokenCachePath;
    QString m_mediaUserToken;
    QString m_lastError;
    QString m_region = QStringLiteral("GB");
    QString m_transport = QStringLiteral("web");
    QString m_pendingQuery;
    QString m_pendingAlbumId;
    PendingMode m_mode = PendingMode::Search;
    int m_searchOffset = 0;
    bool m_sendSession = true;
    bool m_retriedToken = false;
    bool m_retriedSession = false;
};
