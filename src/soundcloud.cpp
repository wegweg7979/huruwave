#include "soundcloud.h"

#include "duration.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QUrlQuery>

namespace {

const QString kHome = QStringLiteral("https://soundcloud.com/");
const QString kSearchEndpoint = QStringLiteral("https://api-v2.soundcloud.com/search/tracks");

// SoundCloud answers a browser-shaped request and treats anything else as a bot,
// which is the same rule the YouTube Music side follows.
const QString kBrowserAgent = QStringLiteral(
    "Mozilla/5.0 (X11; Linux x86_64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/124 Safari/537.36");

// A client id lives in the bundle until SoundCloud redeploys, which is not on a
// schedule. A week is short enough that a dead one costs one stale search and
// long enough that the 11-request, 6 MB crawl is rare.
constexpr int kClientIdMaxAgeDays = 7;

constexpr int kResultLimit = 20;

// Durations go through Duration::fromMilliseconds (duration.h) — the shared
// formatter all three providers now use.

// The API hands out artwork at 100 px ("-large"); its own thumbnails go up to
// 500 px by name, which is what the now-playing panel draws at.
QString artworkAt500(const QString &url)
{
    return QString(url).replace(QStringLiteral("-large."), QStringLiteral("-t500x500."));
}

// A playable track carries at least one transcoding SoundCloud does not encrypt.
// Licensed label uploads come back as cbc-/ctr-encrypted-hls only, and yt-dlp
// refuses those ("This video is DRM protected") -- so the row must not promise
// audio it cannot deliver.
bool hasPlainStream(const QJsonObject &track)
{
    const QJsonArray transcodings =
        track.value(QStringLiteral("media")).toObject().value(QStringLiteral("transcodings")).toArray();
    if (transcodings.isEmpty())
        return true;  // nothing to judge by; let the engine try
    for (const QJsonValue &value : transcodings) {
        const QString protocol =
            value.toObject().value(QStringLiteral("format")).toObject().value(QStringLiteral("protocol")).toString();
        if (protocol == QStringLiteral("hls") || protocol == QStringLiteral("progressive"))
            return true;
    }
    return false;
}

}  // namespace

SoundCloud::SoundCloud(QObject *parent, const QString &cachePath)
    : QObject(parent),
      m_cachePath(cachePath.isEmpty()
                      ? QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation)
                            + QStringLiteral("/huruwave/soundcloud-client-id")
                      : cachePath)
{
}

SoundCloud::~SoundCloud()
{
    abortReply(m_homeReply);
    abortReply(m_assetReply);
    abortReply(m_searchReply);
}

void SoundCloud::abortReply(QNetworkReply *&slot)
{
    // disconnect + abort + deleteLater, always together. The old search()
    // simply overwrote the pointer: the orphaned reply kept running, its
    // handler returned early on the pointer guard without deleteLater(), and
    // replies accumulated under the manager for the life of the process.
    if (!slot)
        return;
    slot->disconnect(this);
    slot->abort();
    slot->deleteLater();
    slot = nullptr;
}

QString SoundCloud::parseClientId(const QByteArray &javascript)
{
    static const QRegularExpression clientIdRe(
        QStringLiteral(R"(client_id\s*[:=]\s*["']([A-Za-z0-9]{32})["'])"));
    const QRegularExpressionMatch match = clientIdRe.match(QString::fromLatin1(javascript));
    return match.hasMatch() ? match.captured(1) : QString();
}

QStringList SoundCloud::parseScriptUrls(const QByteArray &html)
{
    static const QRegularExpression scriptRe(QStringLiteral(R"(<script[^>]+src=["']([^"']+)["'])"));
    QStringList urls;
    auto it = scriptRe.globalMatch(QString::fromUtf8(html));
    while (it.hasNext()) {
        const QString src = it.next().captured(1);
        if (src.startsWith(QStringLiteral("data:")))
            continue;
        const QUrl url = QUrl(kHome).resolved(QUrl(src));
        if (url.isValid() && !urls.contains(url.toString()))
            urls.append(url.toString());
    }
    return urls;
}

QVariantList SoundCloud::parseSearch(const QByteArray &json)
{
    const QJsonObject root = QJsonDocument::fromJson(json).object();
    QVariantList tracks;
    for (const QJsonValue &value : root.value(QStringLiteral("collection")).toArray()) {
        const QJsonObject song = value.toObject();
        // Search mixes playlists and users in; only tracks are rows here.
        if (song.value(QStringLiteral("kind")).toString() != QStringLiteral("track"))
            continue;
        const QString title = song.value(QStringLiteral("title")).toString();
        const QString permalink = song.value(QStringLiteral("permalink_url")).toString();
        if (title.isEmpty() || permalink.isEmpty())
            continue;

        const bool playable =
            song.value(QStringLiteral("streamable")).toBool() && hasPlainStream(song);

        QVariantMap track;
        track.insert(QStringLiteral("id"),
                     QString::number(song.value(QStringLiteral("id")).toVariant().toLongLong()));
        track.insert(QStringLiteral("title"), title);
        track.insert(QStringLiteral("artist"),
                     song.value(QStringLiteral("user")).toObject().value(QStringLiteral("username")).toString());
        track.insert(QStringLiteral("album"),
                     song.value(QStringLiteral("publisher_metadata"))
                         .toObject()
                         .value(QStringLiteral("album_title"))
                         .toString());
        track.insert(QStringLiteral("duration"),
                     Duration::fromMilliseconds(
                         song.value(QStringLiteral("duration")).toVariant().toLongLong()));
        track.insert(QStringLiteral("thumbnail"),
                     artworkAt500(song.value(QStringLiteral("artwork_url")).toString()));
        // The row plays its permalink through mpv (yt-dlp resolves it), and a
        // track the API says is DRM keeps its page instead of a URL -- so the
        // queue can never take a track that would stall it.
        track.insert(QStringLiteral("url"), playable ? permalink : QString());
        track.insert(QStringLiteral("webUrl"), permalink);
        track.insert(QStringLiteral("playable"), playable);
        track.insert(QStringLiteral("source"), QStringLiteral("soundcloud"));
        tracks.append(track);
    }
    return tracks;
}

bool SoundCloud::loadCachedClientId()
{
    QFile file(m_cachePath);
    if (!file.open(QIODevice::ReadOnly))
        return false;
    const QDateTime modified = QFileInfo(m_cachePath).lastModified();
    if (!modified.isValid()
        || modified.daysTo(QDateTime::currentDateTimeUtc()) > kClientIdMaxAgeDays) {
        return false;
    }
    const QString id = QString::fromLatin1(file.readAll()).trimmed();
    if (id.size() != 32)
        return false;
    m_clientId = id;
    return true;
}

void SoundCloud::saveCachedClientId() const
{
    if (m_clientId.isEmpty())
        return;
    QDir().mkpath(QFileInfo(m_cachePath).absolutePath());
    QFile file(m_cachePath);
    if (file.open(QIODevice::WriteOnly | QIODevice::Truncate))
        file.write(m_clientId.toLatin1());
}

void SoundCloud::forgetClientId()
{
    m_clientId.clear();
    QFile::remove(m_cachePath);
}

void SoundCloud::fail(const QString &message)
{
    m_lastError = message;
    m_pendingQuery.clear();
    emit busyChanged();
    emit lastErrorChanged();
    emit failed(message);
}

QNetworkReply *SoundCloud::get(const QUrl &url)
{
    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::UserAgentHeader, kBrowserAgent);
    request.setRawHeader("Accept-Language", "en-GB,en;q=0.9");
    // SoundCloud's own pages redirect (consent, region); follow them rather than
    // parsing a 302 body that has no scripts in it.
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setTransferTimeout(15000);
    return m_network.get(request);
}

void SoundCloud::search(const QString &query)
{
    const QString trimmed = query.trimmed();
    if (trimmed.isEmpty())
        return;
    // Supersede everything in flight, crawl included (AppleMusic does the
    // same): a second Enter must search, not race the first crawl.
    abortReply(m_homeReply);
    abortReply(m_assetReply);
    abortReply(m_searchReply);
    m_pendingQuery = trimmed;
    m_searchOffset = 0;
    m_retriedAuth = false;
    emit busyChanged();
    if (!m_clientId.isEmpty() || loadCachedClientId())
        requestSearch();
    else
        fetchClientId(false);
}

void SoundCloud::loadMore()
{
    if (busy() || m_pendingQuery.isEmpty())
        return;
    m_searchOffset += kResultLimit;
    m_retriedAuth = false;
    emit busyChanged();
    requestSearch();
}

void SoundCloud::fetchClientId(bool afterRefusal)
{
    abortReply(m_homeReply);
    abortReply(m_assetReply);
    m_retriedAuth = afterRefusal;
    m_scripts.clear();
    m_homeReply = get(QUrl(kHome));
    QNetworkReply *const reply = m_homeReply;
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        if (reply != m_homeReply)
            return;
        m_homeReply = nullptr;
        const QByteArray html = reply->readAll();
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) {
            fail(tr("SoundCloud search failed: %1").arg(reply->errorString()));
            return;
        }
        m_scripts = parseScriptUrls(html);
        if (m_scripts.isEmpty()) {
            fail(tr("SoundCloud search failed: its home page listed no scripts"));
            return;
        }
        fetchNextScript();
    });
}

void SoundCloud::fetchNextScript()
{
    if (m_scripts.isEmpty()) {
        fail(tr("SoundCloud did not hand out a client id"));
        return;
    }
    m_assetReply = get(QUrl(m_scripts.takeFirst()));
    QNetworkReply *const reply = m_assetReply;
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        if (reply != m_assetReply)
            return;
        m_assetReply = nullptr;
        const QByteArray javascript = reply->readAll();
        reply->deleteLater();
        // A bundle that fails to load is not fatal: the id lives in exactly one
        // of them, and the list says which to try next.
        if (reply->error() == QNetworkReply::NoError) {
            const QString id = parseClientId(javascript);
            if (!id.isEmpty()) {
                m_clientId = id;
                saveCachedClientId();
                if (m_pendingQuery.isEmpty()) {
                    emit busyChanged();
                    return;
                }
                requestSearch();
                return;
            }
        }
        fetchNextScript();
    });
}

void SoundCloud::requestSearch()
{
    QUrl url(kSearchEndpoint);
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("q"), m_pendingQuery);
    query.addQueryItem(QStringLiteral("client_id"), m_clientId);
    query.addQueryItem(QStringLiteral("limit"), QString::number(kResultLimit));
    query.addQueryItem(QStringLiteral("app_locale"), QStringLiteral("en"));
    if (m_searchOffset > 0)
        query.addQueryItem(QStringLiteral("offset"), QString::number(m_searchOffset));
    url.setQuery(query);

    abortReply(m_searchReply);
    m_searchReply = get(url);
    QNetworkReply *const reply = m_searchReply;
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        if (reply != m_searchReply)
            return;
        m_searchReply = nullptr;
        const QByteArray body = reply->readAll();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const bool failedRequest = reply->error() != QNetworkReply::NoError || status >= 400;
        const QString errorString = reply->errorString();
        reply->deleteLater();

        if (failedRequest) {
            // A refused client id is the one failure worth retrying by itself:
            // SoundCloud rotates it without notice.
            if (!m_retriedAuth && (status == 401 || status == 403 || status == 0 || status >= 500)) {
                forgetClientId();
                fetchClientId(true);
                return;
            }
            fail(tr("SoundCloud search failed: %1")
                     .arg(status > 0 ? QStringLiteral("HTTP %1").arg(status) : errorString));
            return;
        }

        const QJsonObject root = QJsonDocument::fromJson(body).object();
        if (!root.contains(QStringLiteral("collection"))) {
            if (!m_retriedAuth) {
                forgetClientId();
                fetchClientId(true);
                return;
            }
            fail(tr("SoundCloud search failed: unexpected reply"));
            return;
        }

        m_lastError.clear();
        emit lastErrorChanged();
        emit busyChanged();
        emit tracksReady(parseSearch(body));
    });
}
