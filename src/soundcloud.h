#pragma once

#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariantList>

// SoundCloud browsing, through its own public API (api-v2), the one the
// soundcloud.com web player itself calls.
//
// What it can and cannot do, measured rather than assumed (2026-12-08):
//
//  * The API needs a `client_id`. It is not issued and it is not a credential:
//    it is printed in one of soundcloud.com's own JavaScript bundles, so it is
//    read from there (home page -> its <script src> list -> the first bundle
//    carrying `client_id:"<32 hex>"`), then cached, because the crawl is 11
//    requests and ~6 MB. It rotates, so a refused request re-reads it once.
//  * SEARCH returns real tracks with uploader, duration and artwork, and it
//    carries the track's own `media.transcodings` -- which is how a row knows
//    whether it can play before anybody clicks it.
//  * PLAYBACK is mpv's job, like every other provider here: yt-dlp resolves the
//    permalink and mpv plays the HLS stream (verified: 44100 Hz stereo).
//  * NOT every track plays. SoundCloud serves licensed label uploads as
//    `cbc-encrypted-hls` / `ctr-encrypted-hls` (DRM), and yt-dlp refuses those
//    with "This video is DRM protected" -- measured on a label account and on
//    fan uploads of the same song, which did play. So a row with no plain
//    transcoding is marked unplayable and offers its soundcloud.com page, the
//    way an Apple row with no preview does. Pretending otherwise would put a
//    track in the queue that stops it.
class SoundCloud : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    Q_PROPERTY(QString lastError READ lastError NOTIFY lastErrorChanged)

public:
    explicit SoundCloud(QObject *parent = nullptr, const QString &cachePath = {});
    ~SoundCloud() override;

    bool busy() const
    {
        return m_searchReply != nullptr || m_homeReply != nullptr || m_assetReply != nullptr;
    }
    QString lastError() const { return m_lastError; }

    // Pure and static so the mapping is testable without the network.
    static QVariantList parseSearch(const QByteArray &json);
    // The `client_id:"<32>"` that soundcloud.com's bundle carries.
    static QString parseClientId(const QByteArray &javascript);
    // The asset URLs soundcloud.com's own HTML asks for, in page order.
    static QStringList parseScriptUrls(const QByteArray &html);

    Q_INVOKABLE void search(const QString &query);
    // Next page of the current search (QML appends).
    Q_INVOKABLE void loadMore();

signals:
    void busyChanged();
    void lastErrorChanged();
    // Same shape as the other providers, plus `playable`/`webUrl`: a row the
    // API says is DRM carries no `url` and offers its page instead.
    void tracksReady(const QVariantList &tracks);
    void failed(const QString &message);

private:
    void fail(const QString &message);
    void fetchClientId(bool afterRefusal);
    void fetchNextScript();
    void requestSearch();
    void abortReply(QNetworkReply *&slot);
    bool loadCachedClientId();
    void saveCachedClientId() const;
    void forgetClientId();
    QNetworkReply *get(const QUrl &url);

    QNetworkAccessManager m_network;
    QNetworkReply *m_homeReply = nullptr;
    QNetworkReply *m_assetReply = nullptr;
    QNetworkReply *m_searchReply = nullptr;
    QStringList m_scripts;
    QString m_clientId;
    QString m_cachePath;
    QString m_pendingQuery;
    QString m_lastError;
    int m_searchOffset = 0;
    bool m_retriedAuth = false;
};
