#pragma once

#include <QNetworkAccessManager>
#include <QObject>
#include <QProcess>
#include <QString>
#include <QTimer>
#include <QVariantList>

// YouTube Music browsing.
//
// Two engines, chosen per job -- measured, not guessed:
//
//  * SEARCH goes to YouTube Music's own inner API (the WEB_REMIX client), the
//    same one ytmusicapi and cliamp use. One POST returns real songs with artist
//    and duration. The alternatives were both wrong for a search box: yt-dlp
//    with --flat-playlist returns album browse-ids with `NA` titles, and without
//    it resolves every result (measured: 1m46s for six entries).
//  * PLAYLISTS and arbitrary URLs stay with yt-dlp, which handles pagination,
//    cookies and the account's own playlists properly.
//
// The API credentials (key + client version) are read from music.youtube.com at
// runtime and cached, because they rotate.
class YtMusic : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    Q_PROPERTY(QString lastError READ lastError NOTIFY lastErrorChanged)
    Q_PROPERTY(QString cookieSource READ cookieSource NOTIFY cookieSourceChanged)
    // "file", "browser" or empty -- the UI says which kind it is rather than
    // showing a raw path, which reads like debug output.
    Q_PROPERTY(QString cookieKind READ cookieKind NOTIFY cookieSourceChanged)
    // What the cookie source can actually do, not merely which one was found.
    Q_PROPERTY(QString cookieStatus READ cookieStatus NOTIFY cookieSourceChanged)
    // True when the source will actually send credentials: a cookies file with a
    // real session, or a browser store yt-dlp can read. QML used to decide this
    // by searching its own translated status string for "signed in", which is the
    // kind of test that breaks the day somebody translates the app.
    Q_PROPERTY(bool cookieOk READ cookieOk NOTIFY cookieSourceChanged)

public:
    explicit YtMusic(QObject *parent = nullptr, const QString &binary = {},
                     const QString &credentialsCachePath = {});
    ~YtMusic() override;

    bool busy() const
    {
        return m_ytdlp.state() != QProcess::NotRunning || m_searchReply != nullptr
               || m_credentialsReply != nullptr;
    }
    QString lastError() const { return m_lastError; }

    // What the resolved cookie source can actually do. A cookies file that
    // contains no session cookie is not a signed-in session, and the UI must not
    // say it is: the exported file on this machine held only visitor and rollout
    // cookies while every `SID`/`__Secure-1PSID` had been dropped, and "signed in
    // - cookie file" was the resulting false claim. Names only -- values are
    // secrets and are never read here.
    static QString describeCookieSource(const QString &source, const QString &kind);
    QString cookieSource() const { return m_cookieSource; }
    QString cookieKind() const { return m_cookieKind; }
    QString cookieStatus() const { return describeCookieSource(m_cookieSource, m_cookieKind); }
    bool cookieOk() const;

    // Order of preference, and why:
    //   1. this app's own config, because it is an explicit choice;
    //   2. a Netscape cookies file, but only when it actually carries a session --
    //      a file of visitor cookies must not shadow a working browser;
    //   3. Firefox (rpm or flatpak), which needs no keyring at all;
    //   4. the session-less cookies file, if nothing better exists;
    //   5. cliamp's own setting, so an existing setup is inherited.
    static QString resolveCookieSource(QString *kind);

    // Parses a WEB_REMIX search response. Static and pure so it can be tested
    // against a saved payload with no network.
    static QVariantList parseSearchResponse(const QByteArray &json);

    // Parses what yt-dlp's --print template wrote. Static and pure, and it takes
    // STDOUT only: the two channels used to be appended to one buffer, so a
    // warning that happened to contain a tab became a track row.
    static QVariantList parseYtDlpOutput(const QByteArray &stdoutText);

    // Raw yt-dlp seconds (or "NA") -> "m:ss" / "h:mm:ss", and "" when yt-dlp had
    // no duration to give. QML never sees the string "NA".
    static QString formatDuration(const QString &rawSeconds);

    Q_INVOKABLE void search(const QString &query);
    Q_INVOKABLE void loadPlaylist(const QString &playlistId);
    // YouTube Music's own radio for a track (RDAMVM<videoId>), appended to the
    // queue by QML. This replaces the old loadUrl(), which nothing called.
    Q_INVOKABLE void loadRadio(const QString &videoId);
    // Re-resolves the cookie source (the user may have exported cookies or
    // signed in since launch) and notifies; QML re-applies it to the engine.
    Q_INVOKABLE void refreshCookieSource();

signals:
    void busyChanged();
    void lastErrorChanged();
    void cookieSourceChanged();
    // One entry per track: { id, title, artist, duration, thumbnail, url }.
    void tracksReady(const QVariantList &tracks);
    void failed(const QString &message);

private:
    void fail(const QString &message);
    void fetchCredentials();
    void performSearch(const QString &query);
    void runYtDlp(const QStringList &extraArguments, const QString &what);
    QStringList cookieArguments() const;
    // The WEB_REMIX key/version, disk-cached for a week like SoundCloud's
    // client_id (the home-page scrape is ~600 KB; doing it on every launch's
    // first search was pure waste). A refused key (400/403) clears the cache
    // and re-scrapes once.
    bool loadCachedCredentials();
    void saveCachedCredentials() const;
    void clearCachedCredentials();

    QString m_binary;
    QProcess m_ytdlp;
    QByteArray m_ytdlpOutput;
    // yt-dlp's stderr, kept apart from the parse buffer. It is only read for the
    // failure message.
    QByteArray m_ytdlpErrors;
    QNetworkAccessManager m_network;
    QNetworkReply *m_searchReply = nullptr;
    QNetworkReply *m_credentialsReply = nullptr;
    QString m_credentialsKey;
    QString m_clientVersion;
    QString m_pendingQuery;
    QString m_lastError;
    QString m_cookieSource;
    QString m_cookieKind;
    QString m_currentRequest;
    QString m_credentialsCachePath;
    QTimer m_ytdlpTimeout;
    bool m_retriedCredentials = false;
    // Set while a deliberate kill (supersede/timeout) is in flight so the
    // finished handler does not report the corpse as a result. A superseded
    // request is parked in m_pendingYtDlp* and started by that same handler:
    // starting a fresh QProcess synchronously after kill()+wait runs into
    // the old run's finished signal arriving after the new one has begun.
    bool m_ytdlpSuperseded = false;
    bool m_ytdlpTimedOut = false;
    bool m_hasPendingYtDlp = false;
    QStringList m_pendingYtDlpArgs;
    QString m_pendingYtDlpWhat;
};
