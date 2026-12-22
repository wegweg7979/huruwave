#include "applemusic.h"

#include "duration.h"

#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkRequest>
#include <QStringList>
#include <QUrl>
#include <QUrlQuery>

namespace {

const char *kBrowseUrl = "https://music.apple.com/us/browse";
const char *kApiBase = "https://amp-api.music.apple.com";
const char *kItunesEndpoint = "https://itunes.apple.com/search";

// Test seam: HURUWAVE_APPLE_BROWSE points the scrape at another page, so the
// fallback path can be exercised without waiting for Apple to redeploy. The
// default is the page the web player is served from.
QUrl browseUrl()
{
    const QByteArray override = qgetenv("HURUWAVE_APPLE_BROWSE");
    return QUrl(override.isEmpty() ? QString::fromLatin1(kBrowseUrl)
                                   : QString::fromLocal8Bit(override));
}

// The web player's bundle and API answer a browser-shaped request; this app's own
// agent string is what would look like a bot to them.
const QByteArray &browserAgent()
{
    static const QByteArray agent =
        QByteArrayLiteral("Mozilla/5.0 (X11; Linux x86_64) AppleWebKit/537.36 (KHTML, like Gecko) "
                          "Chrome/124.0.0.0 Safari/537.36");
    return agent;
}

// Apple caps a catalog search at 25 per type.
constexpr int kResultLimit = 25;
// The browse page and its bundle are bigger than an API reply, but a stalled
// scrape must become the fallback path, not a spinner.
constexpr int kPageTimeoutMs = 20000;
constexpr int kBundleTimeoutMs = 30000;
constexpr int kSearchTimeoutMs = 15000;

QByteArray jsonOrEmpty(const QByteArray &body)
{
    return body.isEmpty() ? QByteArrayLiteral("{}") : body;
}

QString artworkAt900(const QString &url);

// One amp-api song resource -> the app's track map. Shared by search and
// album parsing so the two mappings can never drift (they did before: the
// search mapping carried albumName, a hand-rolled album one would not).
QVariantMap songTrack(const QJsonObject &song)
{
    const QString id = song.value(QStringLiteral("id")).toString();
    const QJsonObject attributes = song.value(QStringLiteral("attributes")).toObject();

    // The first preview Apple published is the one that plays; a track with
    // none is listed but not playable.
    QString preview;
    for (const QJsonValue &entry : attributes.value(QStringLiteral("previews")).toArray()) {
        preview = entry.toObject().value(QStringLiteral("url")).toString();
        if (!preview.isEmpty())
            break;
    }

    // The album this song belongs to (`relationships.albums.data[0]`), which
    // is what lets a row open its album. Absent on some resources.
    const QJsonArray albums = song.value(QStringLiteral("relationships"))
                                  .toObject()
                                  .value(QStringLiteral("albums"))
                                  .toObject()
                                  .value(QStringLiteral("data"))
                                  .toArray();
    const QString albumId =
        albums.isEmpty() ? QString() : albums.first().toObject().value(QStringLiteral("id")).toString();

    QVariantMap track;
    track.insert(QStringLiteral("id"), id);
    track.insert(QStringLiteral("title"), attributes.value(QStringLiteral("name")).toString());
    track.insert(QStringLiteral("artist"), attributes.value(QStringLiteral("artistName")).toString());
    track.insert(QStringLiteral("album"), attributes.value(QStringLiteral("albumName")).toString());
    track.insert(QStringLiteral("albumId"), albumId);
    track.insert(QStringLiteral("duration"),
                 Duration::fromMilliseconds(
                     attributes.value(QStringLiteral("durationInMillis")).toVariant().toLongLong()));
    track.insert(QStringLiteral("thumbnail"),
                 artworkAt900(attributes.value(QStringLiteral("artwork"))
                                  .toObject()
                                  .value(QStringLiteral("url"))
                                  .toString()));
    track.insert(QStringLiteral("url"), preview);
    track.insert(QStringLiteral("playable"), !preview.isEmpty());
    track.insert(QStringLiteral("webUrl"), attributes.value(QStringLiteral("url")).toString());
    track.insert(QStringLiteral("source"), QStringLiteral("apple"));
    return track;
}

// The iTunes API hands out a URL whose path says 100 px; writing 600 in it is what
// makes the artwork usable.
QString artworkAt600(const QString &artworkUrl100)
{
    return QString(artworkUrl100).replace(QStringLiteral("100x100bb"), QStringLiteral("600x600bb"));
}

// amp-api hands out a template (`.../cover.jpg/{w}x{h}bb.jpg`) whose native size is
// 1440 px, so the size is substituted rather than guessed at. A template-less URL
// is still handled, because this mapping serves both shapes.
QString artworkAt900(const QString &url)
{
    if (url.contains(QStringLiteral("{w}x{h}")))
        return QString(url).replace(QStringLiteral("{w}x{h}bb"), QStringLiteral("900x900bb"));
    return QString(url).replace(QStringLiteral("100x100bb"), QStringLiteral("900x900bb"));
}

// Apple's own reason, e.g. "No related resources found for syllable-lyrics".
QString apiErrorDetail(const QByteArray &body)
{
    const QJsonArray errors =
        QJsonDocument::fromJson(jsonOrEmpty(body)).object().value(QStringLiteral("errors")).toArray();
    if (errors.isEmpty())
        return {};
    const QJsonObject first = errors.first().toObject();
    const QString detail = first.value(QStringLiteral("detail")).toString();
    return detail.isEmpty() ? first.value(QStringLiteral("title")).toString() : detail;
}

}  // namespace

AppleMusic::AppleMusic(QObject *parent, const QString &tokenCachePath)
    : QObject(parent),
      m_tokenCachePath(tokenCachePath.isEmpty() ? AppleToken::defaultCachePath() : tokenCachePath)
{
}

AppleMusic::~AppleMusic()
{
    // The manager owns its replies, so aborting is enough to keep a late request
    // from landing in a handler whose members are being torn down.
    for (QNetworkReply **slot : {&m_searchReply, &m_pageReply, &m_bundleReply}) {
        if (!*slot)
            continue;
        (*slot)->disconnect(this);
        (*slot)->abort();
        *slot = nullptr;
    }
}

void AppleMusic::refreshSession()
{
    // Re-read the borrowed jar: the user may have signed in (or out) in their
    // browser since launch. Clearing first means a jar that no longer carries
    // a session stops sending the old token.
    m_mediaUserToken.clear();
    useSession(AppleSession::readNetscapeFile(AppleSession::defaultPath()));
}

void AppleMusic::abortPending()
{
    for (QNetworkReply **slot : {&m_searchReply, &m_pageReply, &m_bundleReply}) {
        if (!*slot)
            continue;
        (*slot)->disconnect(this);
        (*slot)->abort();
        (*slot)->deleteLater();
        *slot = nullptr;
    }
}

void AppleMusic::useSession(const AppleSession::Jar &jar)
{
    for (const QNetworkCookie &cookie : jar.cookies) {
        const QString name = QString::fromUtf8(cookie.name());
        const QString value = QString::fromUtf8(cookie.value()).trimmed();
        if (name == QLatin1String("media-user-token")) {
            m_mediaUserToken = value;
        } else if (name == QLatin1String("geo")) {
            // The jar's own storefront, so a UK browser does not search the US
            // catalog because a default said so.
            const QString country = value.toUpper();
            if (country.size() == 2 && country != m_region) {
                m_region = country;
                emit regionChanged();
            }
        }
    }
}

void AppleMusic::fail(const QString &message)
{
    m_lastError = message;
    m_pendingQuery.clear();
    m_pendingAlbumId.clear();
    emit busyChanged();
    emit lastErrorChanged();
    emit failed(message);
}

QVariantList AppleMusic::parseSearch(const QByteArray &json)
{
    const QJsonObject results = QJsonDocument::fromJson(jsonOrEmpty(json))
                                    .object()
                                    .value(QStringLiteral("results"))
                                    .toObject();
    const QJsonArray songs =
        results.value(QStringLiteral("songs")).toObject().value(QStringLiteral("data")).toArray();

    QHash<QString, QVariantMap> byId;
    QStringList dataOrder;
    for (const QJsonValue &value : songs) {
        const QVariantMap track = songTrack(value.toObject());
        const QString id = track.value(QStringLiteral("id")).toString();
        if (id.isEmpty() || track.value(QStringLiteral("title")).toString().isEmpty())
            continue;  // a resource without a name is not a row

        if (!byId.contains(id))
            dataOrder.append(id);
        byId.insert(id, track);
    }

    // Apple's own ordering, when it sent one: a search for a song's title should
    // open with the studio track, not with six remixes of it.
    const QJsonArray topResults =
        results.value(QStringLiteral("topResults")).toObject().value(QStringLiteral("data")).toArray();
    QVariantList tracks;
    if (topResults.isEmpty()) {
        for (const QString &id : dataOrder)
            tracks.append(byId.value(id));
        return tracks;
    }

    QStringList placed;
    for (const QJsonValue &value : topResults) {
        const QJsonObject entry = value.toObject();
        if (entry.value(QStringLiteral("type")).toString() != QLatin1String("songs"))
            continue;  // albums and artists share topResults; rows here are songs
        const QString id = entry.value(QStringLiteral("id")).toString();
        if (id.isEmpty() || placed.contains(id) || !byId.contains(id))
            continue;
        tracks.append(byId.value(id));
        placed.append(id);
    }
    for (const QString &id : dataOrder) {
        if (!placed.contains(id))
            tracks.append(byId.value(id));
    }
    return tracks;
}

QVariantList AppleMusic::parseAlbum(const QByteArray &json)
{
    const QJsonObject root = QJsonDocument::fromJson(jsonOrEmpty(json)).object();
    const QJsonArray data = root.value(QStringLiteral("data")).toArray();
    if (data.isEmpty())
        return {};

    const QJsonObject album = data.first().toObject();
    const QString albumId = album.value(QStringLiteral("id")).toString();
    const QJsonObject albumAttributes = album.value(QStringLiteral("attributes")).toObject();
    const QString albumName = albumAttributes.value(QStringLiteral("name")).toString();
    const QString albumArtwork = artworkAt900(albumAttributes.value(QStringLiteral("artwork"))
                                                  .toObject()
                                                  .value(QStringLiteral("url"))
                                                  .toString());

    const QJsonArray tracks = album.value(QStringLiteral("relationships"))
                                      .toObject()
                                      .value(QStringLiteral("tracks"))
                                      .toObject()
                                      .value(QStringLiteral("data"))
                                      .toArray();

    QVariantList out;
    for (const QJsonValue &value : tracks) {
        QVariantMap track = songTrack(value.toObject());
        if (track.value(QStringLiteral("title")).toString().isEmpty())
            continue;
        // The album resource is the authority for its own songs; a song that
        // arrives without album/artwork of its own inherits the album's.
        if (track.value(QStringLiteral("album")).toString().isEmpty())
            track.insert(QStringLiteral("album"), albumName);
        if (track.value(QStringLiteral("albumId")).toString().isEmpty())
            track.insert(QStringLiteral("albumId"), albumId);
        if (track.value(QStringLiteral("thumbnail")).toString().isEmpty())
            track.insert(QStringLiteral("thumbnail"), albumArtwork);
        out.append(track);
    }
    return out;
}

QVariantList AppleMusic::parseResults(const QByteArray &json)
{
    const QJsonObject root = QJsonDocument::fromJson(jsonOrEmpty(json)).object();
    const QJsonArray results = root.value(QStringLiteral("results")).toArray();

    QVariantList tracks;
    for (const QJsonValue &value : results) {
        const QJsonObject song = value.toObject();
        const QString title = song.value(QStringLiteral("trackName")).toString();
        if (title.isEmpty())
            continue;  // collections and artists share this endpoint; skip them

        const QString preview = song.value(QStringLiteral("previewUrl")).toString();
        const QString webUrl = song.value(QStringLiteral("trackViewUrl")).toString();
        const QString id = QString::number(song.value(QStringLiteral("trackId")).toVariant().toLongLong());

        QVariantMap track;
        track.insert(QStringLiteral("id"), id);
        track.insert(QStringLiteral("title"), title);
        track.insert(QStringLiteral("artist"), song.value(QStringLiteral("artistName")).toString());
        track.insert(QStringLiteral("album"), song.value(QStringLiteral("collectionName")).toString());
        track.insert(QStringLiteral("albumId"),
                     QString::number(song.value(QStringLiteral("collectionId")).toVariant().toLongLong()));
        track.insert(QStringLiteral("duration"),
                     Duration::fromMilliseconds(
                         song.value(QStringLiteral("trackTimeMillis")).toVariant().toLongLong()));
        track.insert(QStringLiteral("thumbnail"),
                     artworkAt600(song.value(QStringLiteral("artworkUrl100")).toString()));
        // A preview is what makes an Apple row playable at all, so `url` is the
        // preview and `playable` says whether there is one.
        track.insert(QStringLiteral("url"), preview);
        track.insert(QStringLiteral("playable"), !preview.isEmpty());
        track.insert(QStringLiteral("webUrl"), webUrl);
        track.insert(QStringLiteral("source"), QStringLiteral("apple"));
        tracks.append(track);
    }
    return tracks;
}

QNetworkReply *AppleMusic::get(const QUrl &url, int timeoutMs)
{
    QNetworkRequest request{url};
    request.setHeader(QNetworkRequest::UserAgentHeader, QString::fromLatin1(browserAgent()));
    request.setRawHeader("Accept", "text/html,application/xhtml+xml,application/javascript,*/*");
    request.setRawHeader("Accept-Language", "en-GB,en;q=0.9");
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setTransferTimeout(timeoutMs);
    return m_network.get(request);
}

void AppleMusic::search(const QString &query)
{
    const QString trimmed = query.trimmed();
    if (trimmed.isEmpty())
        return;
    // Supersede a running search, scrape included: typing another query must
    // search, not report that the previous one is still running.
    abortPending();
    m_mode = PendingMode::Search;
    m_pendingQuery = trimmed;
    m_pendingAlbumId.clear();
    m_searchOffset = 0;
    m_retriedToken = false;
    m_retriedSession = false;
    // A session refused by an earlier query must not stay refused for the
    // process lifetime (m_sendSession was never reset, so one 401 silently
    // disabled the session header until restart).
    m_sendSession = true;
    m_lastError.clear();
    emit lastErrorChanged();

    if (m_token.isValid() && AppleToken::fresh(m_token.exp, AppleToken::nowSeconds())) {
        requestSearch();
        return;
    }
    if (AppleToken::loadCached(m_tokenCachePath, AppleToken::nowSeconds(), m_token)) {
        requestSearch();
        return;
    }
    m_token = {};
    fetchDeveloperToken();
}

void AppleMusic::loadMore()
{
    if (busy() || m_pendingQuery.isEmpty() || m_mode != PendingMode::Search)
        return;
    m_searchOffset += kResultLimit;
    m_retriedToken = false;
    m_retriedSession = false;
    m_sendSession = true;

    if (m_token.isValid() && AppleToken::fresh(m_token.exp, AppleToken::nowSeconds())) {
        requestSearch();
        return;
    }
    if (AppleToken::loadCached(m_tokenCachePath, AppleToken::nowSeconds(), m_token)) {
        requestSearch();
        return;
    }
    m_token = {};
    fetchDeveloperToken();
}

void AppleMusic::loadAlbum(const QString &albumId)
{
    const QString trimmed = albumId.trimmed();
    if (trimmed.isEmpty())
        return;
    abortPending();
    m_mode = PendingMode::Album;
    m_pendingAlbumId = trimmed;
    m_pendingQuery.clear();
    m_searchOffset = 0;
    m_retriedToken = false;
    m_retriedSession = false;
    m_sendSession = true;
    m_lastError.clear();
    emit lastErrorChanged();

    if (m_token.isValid() && AppleToken::fresh(m_token.exp, AppleToken::nowSeconds())) {
        requestAlbum();
        return;
    }
    if (AppleToken::loadCached(m_tokenCachePath, AppleToken::nowSeconds(), m_token)) {
        requestAlbum();
        return;
    }
    m_token = {};
    fetchDeveloperToken();
}

void AppleMusic::fetchDeveloperToken()
{
    m_token = {};
    m_pageReply = get(browseUrl(), kPageTimeoutMs);
    emit busyChanged();
    QNetworkReply *const reply = m_pageReply;
    connect(m_pageReply, &QNetworkReply::finished, this, [this, reply] {
        if (reply != m_pageReply)
            return;
        m_pageReply = nullptr;
        const QByteArray html = reply->readAll();
        const bool failed = reply->error() != QNetworkReply::NoError;
        const QString errorString = reply->errorString();
        reply->deleteLater();
        if (failed) {
            fallBackToItunes(tr("the Apple Music web page did not load (%1)").arg(errorString));
            return;
        }
        const QString path = AppleToken::parseBundlePath(html);
        if (path.isEmpty()) {
            fallBackToItunes(tr("the Apple Music web page listed no player bundle"));
            return;
        }
        fetchBundle(path);
    });
}

void AppleMusic::fetchBundle(const QString &path)
{
    m_bundleReply = get(QUrl(QStringLiteral("https://music.apple.com") + path), kBundleTimeoutMs);
    QNetworkReply *const reply = m_bundleReply;
    connect(m_bundleReply, &QNetworkReply::finished, this, [this, reply] {
        if (reply != m_bundleReply)
            return;
        m_bundleReply = nullptr;
        const QByteArray javascript = reply->readAll();
        const bool failed = reply->error() != QNetworkReply::NoError;
        reply->deleteLater();
        if (failed) {
            fallBackToItunes(tr("the Apple Music player bundle did not load"));
            return;
        }
        const QByteArray jwt = AppleToken::selectDeveloperToken(javascript);
        const qint64 exp = AppleToken::jwtExpiry(jwt);
        if (jwt.isEmpty() || exp <= 0) {
            fallBackToItunes(tr("no developer token in the Apple Music player bundle"));
            return;
        }
        m_token.jwt = jwt;
        m_token.exp = exp;
        AppleToken::saveCached(m_tokenCachePath, m_token);
        if (m_mode == PendingMode::Album) {
            if (m_pendingAlbumId.isEmpty()) {
                emit busyChanged();
                return;
            }
            requestAlbum();
            return;
        }
        if (m_pendingQuery.isEmpty()) {
            emit busyChanged();
            return;
        }
        requestSearch();
    });
}

void AppleMusic::fallBackToItunes(const QString &why)
{
    // The catalog API is the better source but not the only one: an unreadable
    // bundle costs a notice, not a provider. `transport` says which served the row
    // set, so the window can say that too.
    if (m_transport != QLatin1String("itunes")) {
        m_transport = QStringLiteral("itunes");
        emit transportChanged();
    }
    m_lastError = why;
    emit lastErrorChanged();
    if (m_mode == PendingMode::Album)
        requestItunesAlbum();
    else
        requestItunesSearch();
}

void AppleMusic::applyCatalogHeaders(QNetworkRequest &request) const
{
    request.setHeader(QNetworkRequest::UserAgentHeader, QString::fromLatin1(browserAgent()));
    request.setRawHeader("Authorization", "Bearer " + m_token.jwt);
    request.setRawHeader("Origin", "https://music.apple.com");
    request.setRawHeader("Referer", "https://music.apple.com/");
    request.setRawHeader("Accept", "application/json");
    if (sendSession())
        request.setRawHeader("Media-User-Token", m_mediaUserToken.toUtf8());
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setTransferTimeout(kSearchTimeoutMs);
}

bool AppleMusic::handleAuthRetry(int status)
{
    const auto redispatch = [this] {
        if (m_mode == PendingMode::Album)
            requestAlbum();
        else
            requestSearch();
    };
    // A refused SESSION must never take catalog access with it: retry once
    // without the header, keeping a token that is probably fine.
    if (status == 401 && sendSession() && !m_retriedSession) {
        m_retriedSession = true;
        m_sendSession = false;
        redispatch();
        return true;
    }
    // A refused token is the one failure worth retrying by itself: the player
    // redeploys and its bundle then carries a new JWT.
    if (status == 401 && !m_retriedToken) {
        m_retriedToken = true;
        AppleToken::forgetCached(m_tokenCachePath);
        m_token = {};
        fetchDeveloperToken();
        return true;
    }
    return false;
}

void AppleMusic::requestSearch()
{
    if (m_transport != QLatin1String("web")) {
        m_transport = QStringLiteral("web");
        emit transportChanged();
    }

    QUrl url(QString::fromLatin1(kApiBase) + QStringLiteral("/v1/catalog/") + storefront()
             + QStringLiteral("/search"));
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("term"), m_pendingQuery);
    query.addQueryItem(QStringLiteral("types"), QStringLiteral("songs"));
    query.addQueryItem(QStringLiteral("limit"), QString::number(kResultLimit));
    // Apple's own ranking, plus the album and artist each song belongs to: without
    // the include a hit carries a title and nothing to tell two versions apart.
    query.addQueryItem(QStringLiteral("with"), QStringLiteral("topResults"));
    query.addQueryItem(QStringLiteral("include[songs]"), QStringLiteral("albums,artists"));
    if (m_searchOffset > 0)
        query.addQueryItem(QStringLiteral("offset"), QString::number(m_searchOffset));
    url.setQuery(query);

    QNetworkRequest request{url};
    applyCatalogHeaders(request);

    m_searchReply = m_network.get(request);
    emit busyChanged();
    QNetworkReply *const reply = m_searchReply;
    connect(m_searchReply, &QNetworkReply::finished, this, [this, reply] {
        if (reply != m_searchReply)
            return;
        m_searchReply = nullptr;
        finishSearch(reply);
    });
}

void AppleMusic::finishSearch(QNetworkReply *reply)
{
    const QByteArray body = reply->readAll();
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const bool networkError = reply->error() != QNetworkReply::NoError;
    const QString errorString = reply->errorString();
    const int retryAfter = reply->rawHeader("Retry-After").toInt();
    reply->deleteLater();

    if (handleAuthRetry(status))
        return;
    if (networkError || status >= 400) {
        QString reason = status > 0 ? QStringLiteral("HTTP %1").arg(status) : errorString;
        const QString detail = apiErrorDetail(body);
        if (!detail.isEmpty())
            reason += QStringLiteral(" — ") + detail;
        if (status == 429 && retryAfter > 0)
            reason += tr(" (retry after %1 s)").arg(retryAfter);
        fail(tr("Apple Music search failed: %1").arg(reason));
        return;
    }

    const QVariantList tracks = parseSearch(body);
    if (tracks.isEmpty()) {
        fail(tr("Apple Music returned nothing for \"%1\"").arg(m_pendingQuery));
        return;
    }
    // m_pendingQuery intentionally kept: loadMore() pages the same search.
    // (SoundCloud and YTM keep theirs the same way; fail() clears it.)
    m_lastError.clear();
    emit lastErrorChanged();
    emit busyChanged();
    emit tracksReady(tracks);
}

void AppleMusic::requestAlbum()
{
    if (m_transport != QLatin1String("web")) {
        m_transport = QStringLiteral("web");
        emit transportChanged();
    }

    QUrl url(QString::fromLatin1(kApiBase) + QStringLiteral("/v1/catalog/") + storefront()
             + QStringLiteral("/albums/") + m_pendingAlbumId);
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("include"), QStringLiteral("tracks"));
    url.setQuery(query);

    QNetworkRequest request{url};
    applyCatalogHeaders(request);

    m_searchReply = m_network.get(request);
    emit busyChanged();
    QNetworkReply *const reply = m_searchReply;
    connect(m_searchReply, &QNetworkReply::finished, this, [this, reply] {
        if (reply != m_searchReply)
            return;
        m_searchReply = nullptr;
        finishAlbum(reply);
    });
}

void AppleMusic::finishAlbum(QNetworkReply *reply)
{
    const QByteArray body = reply->readAll();
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const bool networkError = reply->error() != QNetworkReply::NoError;
    const QString errorString = reply->errorString();
    reply->deleteLater();

    if (handleAuthRetry(status))
        return;
    if (networkError || status >= 400) {
        QString reason = status > 0 ? QStringLiteral("HTTP %1").arg(status) : errorString;
        const QString detail = apiErrorDetail(body);
        if (!detail.isEmpty())
            reason += QStringLiteral(" — ") + detail;
        fail(tr("Apple Music album failed: %1").arg(reason));
        return;
    }

    const QVariantList tracks = parseAlbum(body);
    if (tracks.isEmpty()) {
        fail(tr("Apple Music returned no tracks for that album"));
        return;
    }
    m_pendingAlbumId.clear();
    m_lastError.clear();
    emit lastErrorChanged();
    emit busyChanged();
    emit tracksReady(tracks);
}

void AppleMusic::requestItunesSearch()
{
    QUrl url(QString::fromLatin1(kItunesEndpoint));
    QUrlQuery params;
    params.addQueryItem(QStringLiteral("term"), m_pendingQuery);
    params.addQueryItem(QStringLiteral("media"), QStringLiteral("music"));
    params.addQueryItem(QStringLiteral("entity"), QStringLiteral("song"));
    params.addQueryItem(QStringLiteral("limit"), QString::number(kResultLimit));
    params.addQueryItem(QStringLiteral("country"), m_region);
    if (m_searchOffset > 0)
        params.addQueryItem(QStringLiteral("offset"), QString::number(m_searchOffset));
    url.setQuery(params);

    QNetworkRequest request{url};
    request.setHeader(QNetworkRequest::UserAgentHeader,
                      QStringLiteral("huruwave/%1 (+Qt)").arg(QStringLiteral(HURUWAVE_VERSION)));
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::NoLessSafeRedirectPolicy);
    // Same ceiling the catalog call uses: a hung connection must show up as a
    // failure in the status line, not as a search that never returns.
    request.setTransferTimeout(kSearchTimeoutMs);

    m_searchReply = m_network.get(request);
    emit busyChanged();
    QNetworkReply *const reply = m_searchReply;
    connect(m_searchReply, &QNetworkReply::finished, this, [this, reply] {
        if (reply != m_searchReply)
            return;
        m_searchReply = nullptr;
        finishItunesSearch(reply);
    });
}

void AppleMusic::requestItunesAlbum()
{
    // iTunes lookup by album id: the collection row is skipped by
    // parseResults(), its songs are the album.
    QUrl url(QStringLiteral("https://itunes.apple.com/lookup"));
    QUrlQuery params;
    params.addQueryItem(QStringLiteral("id"), m_pendingAlbumId);
    params.addQueryItem(QStringLiteral("entity"), QStringLiteral("song"));
    params.addQueryItem(QStringLiteral("country"), m_region);
    url.setQuery(params);

    QNetworkRequest request{url};
    request.setHeader(QNetworkRequest::UserAgentHeader,
                      QStringLiteral("huruwave/%1 (+Qt)").arg(QStringLiteral(HURUWAVE_VERSION)));
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setTransferTimeout(kSearchTimeoutMs);

    m_searchReply = m_network.get(request);
    emit busyChanged();
    QNetworkReply *const reply = m_searchReply;
    connect(m_searchReply, &QNetworkReply::finished, this, [this, reply] {
        if (reply != m_searchReply)
            return;
        m_searchReply = nullptr;
        finishItunesSearch(reply);
    });
}

void AppleMusic::finishItunesSearch(QNetworkReply *reply)
{
    const QByteArray body = reply->readAll();
    const bool failed = reply->error() != QNetworkReply::NoError;
    const QString errorString = reply->errorString();
    reply->deleteLater();

    const bool album = m_mode == PendingMode::Album;
    if (failed) {
        fail(album ? tr("Apple Music album failed: %1").arg(errorString)
                   : tr("Apple Music search failed: %1").arg(errorString));
        return;
    }
    const QVariantList tracks = parseResults(body);
    if (tracks.isEmpty()) {
        fail(album ? tr("Apple Music returned no tracks for that album")
                   : tr("Apple Music returned nothing for \"%1\"").arg(m_pendingQuery));
        return;
    }
    // Pending query kept for loadMore(), as in finishSearch().
    if (album)
        m_pendingAlbumId.clear();
    emit busyChanged();
    emit tracksReady(tracks);
}
