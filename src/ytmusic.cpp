#include "ytmusic.h"

#include "config.h"
#include "duration.h"

#include <QDateTime>
#include <QDebug>
#include <QStandardPaths>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QUrl>
#include <QUrlQuery>

namespace {

const QString kCookiesFile = QStringLiteral("/.cache/huruwave/cookies.txt");
const QString kMusicHome = QStringLiteral("https://music.youtube.com/");
const QString kClientName = QStringLiteral("WEB_REMIX");

// music.youtube.com answers a client with no consent marker by redirecting to
// consent.youtube.com, whose page carries no API key -- measured: HTTP 200,
// 583 KB, final URL .../consent.youtube.com/m?continue=...&gl=GB. This is the
// marker a browser would have stored after accepting the interstitial; it is a
// consent flag, not a credential.
const QByteArray kConsentCookie = QByteArrayLiteral("SOCS=CAI");

// Everything that talks to YouTube needs the browser-shaped agent, or the reply
// is a bot wall rather than data.
const QString kBrowserAgent = QStringLiteral(
    "Mozilla/5.0 (X11; Linux x86_64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/124 Safari/537.36");

// The API answers with neutralino-style renderers; the id lives here.
QString videoIdOf(const QJsonObject &renderer)
{
    static const QStringList paths[] = {
        {QStringLiteral("playlistItemData"), QStringLiteral("videoId")},
        {QStringLiteral("navigationEndpoint"), QStringLiteral("watchEndpoint"), QStringLiteral("videoId")},
        {QStringLiteral("overlay"), QStringLiteral("musicItemThumbnailOverlayRenderer"),
         QStringLiteral("content"), QStringLiteral("musicPlayButtonRenderer"),
         QStringLiteral("playNavigationEndpoint"), QStringLiteral("watchEndpoint"), QStringLiteral("videoId")},
    };
    for (const QStringList &path : paths) {
        QJsonValue cursor = renderer;
        for (const QString &step : path) {
            if (!cursor.isObject())
                break;
            cursor = cursor.toObject().value(step);
        }
        if (cursor.isString() && !cursor.toString().isEmpty())
            return cursor.toString();
    }
    return {};
}

QString textOfColumn(const QJsonObject &renderer, int index)
{
    const QJsonArray columns = renderer.value(QStringLiteral("flexColumns")).toArray();
    if (index >= columns.size())
        return {};
    const QJsonObject column = columns.at(index).toObject()
                                   .value(QStringLiteral("musicResponsiveListItemFlexColumnRenderer")).toObject();
    QString text;
    for (const QJsonValue &run : column.value(QStringLiteral("text")).toObject().value(QStringLiteral("runs")).toArray())
        text += run.toObject().value(QStringLiteral("text")).toString();
    if (text.isEmpty())
        text = column.value(QStringLiteral("text")).toObject().value(QStringLiteral("simpleText")).toString();
    return text.trimmed();
}

// yt-dlp prints `NA` for a field it does not have -- an uploader it cannot name,
// a live stream with no duration. That is absence, not text: a row showing "NA"
// under a title reads as a bug in the app.
QString fieldOrEmpty(const QString &raw)
{
    const QString trimmed = raw.trimmed();
    return trimmed == QStringLiteral("NA") ? QString() : trimmed;
}

// The subtitle column is human text: "Song • Artist • 3:41 • 1.2M plays", in
// any order and sometimes missing pieces. Pull the artist and the duration out of
// it instead of trusting a fixed position.
void splitSubtitle(const QString &subtitle, QString *artist, QString *duration)
{
    static const QRegularExpression timeRe(QStringLiteral(R"(^\d{1,2}:\d{2}(:\d{2})?$)"));
    const QStringList parts = subtitle.split(QStringLiteral(" • "), Qt::SkipEmptyParts);
    for (const QString &rawPart : parts) {
        const QString part = rawPart.trimmed();
        if (timeRe.match(part).hasMatch()) {
            if (duration && duration->isEmpty())
                *duration = part;
            continue;
        }
        if (part.compare(QStringLiteral("Song"), Qt::CaseInsensitive) == 0 ||
            part.compare(QStringLiteral("Video"), Qt::CaseInsensitive) == 0 ||
            part.compare(QStringLiteral("Album"), Qt::CaseInsensitive) == 0 ||
            part.compare(QStringLiteral("Single"), Qt::CaseInsensitive) == 0 ||
            part.compare(QStringLiteral("EP"), Qt::CaseInsensitive) == 0 ||
            part.endsWith(QStringLiteral("plays"), Qt::CaseInsensitive) ||
            part.endsWith(QStringLiteral("views"), Qt::CaseInsensitive)) {
            continue;
        }
        if (artist && artist->isEmpty())
            *artist = part;
    }
}

void collectSongs(const QJsonValue &node, QVariantList *out)
{
    if (node.isObject()) {
        const QJsonObject object = node.toObject();
        const QJsonValue rendererValue = object.value(QStringLiteral("musicResponsiveListItemRenderer"));
        if (rendererValue.isObject()) {
            const QJsonObject renderer = rendererValue.toObject();
            const QString id = videoIdOf(renderer);
            if (!id.isEmpty()) {
                const QString title = textOfColumn(renderer, 0);
                QString artist;
                QString duration;
                splitSubtitle(textOfColumn(renderer, 1), &artist, &duration);

                QVariantMap track;
                track.insert(QStringLiteral("id"), id);
                track.insert(QStringLiteral("title"), title);
                track.insert(QStringLiteral("artist"), artist);
                track.insert(QStringLiteral("duration"), duration);
                track.insert(QStringLiteral("thumbnail"),
                             QStringLiteral("https://i.ytimg.com/vi/%1/mqdefault.jpg").arg(id));
                track.insert(QStringLiteral("url"), QStringLiteral("https://music.youtube.com/watch?v=") + id);
                out->append(track);
            } else {
            // An album row: no videoId, but a browse endpoint whose id is the
            // album's (MPREb…). Surfaced as an unplayable row carrying
            // playlistId, so activating it loads the album in-app (see
            // Main.qml) instead of being silently dropped like before — a
            // search for an album name used to show none of the albums.
            const QString browseId = renderer.value(QStringLiteral("navigationEndpoint"))
                                         .toObject()
                                         .value(QStringLiteral("browseEndpoint"))
                                         .toObject()
                                         .value(QStringLiteral("browseId"))
                                         .toString();
            if (browseId.startsWith(QStringLiteral("MPREb"))) {
                QString artist;
                splitSubtitle(textOfColumn(renderer, 1), &artist, nullptr);
                QString thumbnail;
                const QJsonArray thumbs = renderer.value(QStringLiteral("thumbnail"))
                                            .toObject()
                                            .value(QStringLiteral("musicThumbnailRenderer"))
                                            .toObject()
                                            .value(QStringLiteral("thumbnail"))
                                            .toObject()
                                            .value(QStringLiteral("thumbnails"))
                                            .toArray();
                if (!thumbs.isEmpty())
                    thumbnail = thumbs.last().toObject().value(QStringLiteral("url")).toString();

                QVariantMap track;
                track.insert(QStringLiteral("id"), browseId);
                track.insert(QStringLiteral("title"), textOfColumn(renderer, 0));
                track.insert(QStringLiteral("artist"), artist);
                track.insert(QStringLiteral("album"), QString());
                track.insert(QStringLiteral("duration"), QString());
                track.insert(QStringLiteral("thumbnail"), thumbnail);
                track.insert(QStringLiteral("url"), QString());
                track.insert(QStringLiteral("playable"), false);
                track.insert(QStringLiteral("playlistId"), browseId);
                track.insert(QStringLiteral("webUrl"),
                             QStringLiteral("https://music.youtube.com/playlist?list=") + browseId);
                track.insert(QStringLiteral("source"), QStringLiteral("ytmusic"));
                track.insert(QStringLiteral("kind"), QStringLiteral("album"));
                out->append(track);
            }
            }  // else (album row)
        }
        for (auto it = object.begin(); it != object.end(); ++it)
            collectSongs(it.value(), out);
    } else if (node.isArray()) {
        for (const QJsonValue &value : node.toArray())
            collectSongs(value, out);
    }
}

// Omarchy-style flat TOML: one shared parser lives in config.cpp, because the
// same file also holds the opacity settings.

}  // namespace

YtMusic::YtMusic(QObject *parent, const QString &binary, const QString &credentialsCachePath)
    : QObject(parent),
      m_binary(binary.isEmpty() ? QStringLiteral("yt-dlp") : binary),
      m_credentialsCachePath(
          credentialsCachePath.isEmpty()
              ? QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation)
                    + QStringLiteral("/huruwave/ytmusic-credentials.json")
              : credentialsCachePath)
{
    m_ytdlpTimeout.setSingleShot(true);
    connect(&m_ytdlpTimeout, &QTimer::timeout, this, [this] {
        if (m_ytdlp.state() == QProcess::NotRunning || m_ytdlpSuperseded)
            return;  // already being replaced by a newer request
        m_ytdlpTimedOut = true;
        fail(tr("%1 timed out").arg(m_currentRequest));
        m_ytdlp.kill();
    });
    connect(&m_ytdlp, &QProcess::readyReadStandardOutput, this, [this] {
        m_ytdlpOutput.append(m_ytdlp.readAllStandardOutput());
    });
    connect(&m_ytdlp, &QProcess::readyReadStandardError, this, [this] {
        // Kept apart from m_ytdlpOutput: a warning is not a track row.
        m_ytdlpErrors.append(m_ytdlp.readAllStandardError());
    });
    connect(&m_ytdlp, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this,
            [this](int code, QProcess::ExitStatus) {
                m_ytdlpTimeout.stop();
                if (m_ytdlpSuperseded) {
                    // We killed this run ourselves to start a newer one; its
                    // partial output is not a result. Start the parked request
                    // now that the process is really finished.
                    m_ytdlpSuperseded = false;
                    m_ytdlpTimedOut = false;
                    m_ytdlpOutput.clear();
                    m_ytdlpErrors.clear();
                    if (m_hasPendingYtDlp) {
                        m_hasPendingYtDlp = false;
                        const QStringList args = m_pendingYtDlpArgs;
                        const QString what = m_pendingYtDlpWhat;
                        m_pendingYtDlpArgs.clear();
                        m_pendingYtDlpWhat.clear();
                        runYtDlp(args, what);
                    }
                    return;
                }
                if (m_ytdlpTimedOut) {
                    m_ytdlpTimedOut = false;
                    m_currentRequest.clear();
                    emit busyChanged();
                    return;
                }
                // STDOUT carries the rows; STDERR only ever says why it failed.
                const QByteArray stdoutText = m_ytdlpOutput;
                const QString errors = QString::fromUtf8(m_ytdlpErrors).trimmed();
                m_ytdlpOutput.clear();
                m_ytdlpErrors.clear();
                emit busyChanged();
                if (code != 0) {
                    fail(tr("%1 failed: %2")
                             .arg(m_currentRequest,
                                  errors.isEmpty() ? tr("no message from yt-dlp")
                                                   : errors.right(400)));
                    m_currentRequest.clear();
                    return;
                }
                const QVariantList tracks = parseYtDlpOutput(stdoutText);
                if (tracks.isEmpty())
                    fail(tr("%1 returned nothing").arg(m_currentRequest));
                else
                    emit tracksReady(tracks);
                m_currentRequest.clear();
            });

    QString kind;
    m_cookieSource = resolveCookieSource(&kind);
    m_cookieKind = kind;
}

YtMusic::~YtMusic()
{
    if (m_ytdlp.state() != QProcess::NotRunning) {
        m_ytdlp.kill();
        m_ytdlp.waitForFinished(500);
    }
}

namespace {

// Counts the cookies in a Netscape file, and how many of them are session
// cookies. Names only -- values in that file are live credentials and are never
// read, stored or printed.
void countCookieFile(const QString &path, int *cookies, int *sessions)
{
    *cookies = 0;
    *sessions = 0;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
        return;

    // `#HttpOnly_` rows are real cookies, not comments -- which matters because
    // the __Secure-*PSID session cookies are exactly the HttpOnly ones.
    const QStringList sessionNames{
        QStringLiteral("SID"), QStringLiteral("SSID"), QStringLiteral("HSID"),
        QStringLiteral("SAPISID"), QStringLiteral("__Secure-1PSID"), QStringLiteral("__Secure-3PSID"),
    };
    while (!file.atEnd()) {
        const QString line = QString::fromUtf8(file.readLine());
        if (line.startsWith(QLatin1Char('#')) && !line.startsWith(QStringLiteral("#HttpOnly_")))
            continue;
        const QStringList fields = line.trimmed().split(QLatin1Char('\t'));
        if (fields.size() < 7)
            continue;
        ++*cookies;
        if (sessionNames.contains(fields.at(5)))
            ++*sessions;
    }
}

// Firefox keeps its profile in one of two layouts here: an rpm Firefox under
// ~/.mozilla/firefox, and the flatpak under
// ~/.var/app/org.mozilla.firefox/config/mozilla/firefox. yt-dlp handles both from
// the plain "firefox" spec, so this only has to answer "is there a profile", and
// the flatpak one is the case that actually exists on this machine -- checking
// only the rpm path silently fell through to a stale cookies file.
bool firefoxProfileExists()
{
    const QString home = QDir::homePath();
    const QStringList roots{
        home + QStringLiteral("/.mozilla/firefox"),
        home + QStringLiteral("/.var/app/org.mozilla.firefox/config/mozilla/firefox"),
        home + QStringLiteral("/.var/app/org.mozilla.firefox/.mozilla/firefox"),
    };
    for (const QString &root : roots) {
        QDir dir(root);
        if (!dir.exists())
            continue;
        if (QFileInfo::exists(root + QStringLiteral("/profiles.ini")))
            return true;
        // A profile directory is recognisable by its cookie database.
        const QStringList entries = dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
        for (const QString &entry : entries)
            if (QFileInfo::exists(root + QLatin1Char('/') + entry + QStringLiteral("/cookies.sqlite")))
                return true;
    }
    return false;
}

}  // namespace

QString YtMusic::resolveCookieSource(QString *kind)
{
    const QString cookiesFile = QDir::homePath() + kCookiesFile;

    // 1. This app's own config, because it is an explicit choice.
    const QString own = Config::read(QStringLiteral("cookies_from"));
    if (!own.isEmpty()) {
        if (kind)
            *kind = QStringLiteral("browser");
        return own;
    }

    // 2. A Netscape cookies file, but ONLY when it actually carries a session: a
    //    file of visitor cookies must not shadow a working browser. This machine's
    //    export held eleven visitor cookies with every SID dropped, and taking it
    //    on faith is what made account views fail while the app said "signed in".
    int cookies = 0;
    int sessions = 0;
    if (QFileInfo::exists(cookiesFile)) {
        countCookieFile(cookiesFile, &cookies, &sessions);
        if (sessions > 0) {
            if (kind)
                *kind = QStringLiteral("file");
            return cookiesFile;
        }
    }

    // 3. Firefox, which needs no keyring at all: its cookies are in a plain sqlite
    //    file, so none of the Secret Service failures that make the Chromium path
    //    fragile can apply.
    if (firefoxProfileExists()) {
        if (kind)
            *kind = QStringLiteral("browser");
        return QStringLiteral("firefox");
    }

    // 4. The session-less cookies file, if it is all there is: anonymous browsing
    //    is the same either way, and the status line says what it is.
    if (QFileInfo::exists(cookiesFile)) {
        if (kind)
            *kind = QStringLiteral("file");
        return cookiesFile;
    }
    // 5. Last: whatever cliamp is configured with, so an existing setup is
    //    inherited rather than re-configured.
    const QString inherited = Config::readFrom(
        QDir::homePath() + QStringLiteral("/.config/cliamp/config.toml"),
        QStringLiteral("cookies_from"));
    if (!inherited.isEmpty()) {
        if (kind)
            *kind = QStringLiteral("browser");
        return inherited;
    }
    if (kind)
        *kind = QString();
    return {};
}

QString YtMusic::describeCookieSource(const QString &source, const QString &kind)
{
    if (source.isEmpty())
        return tr("no cookies — anonymous search only");

    if (kind != QStringLiteral("file"))
        return tr("browser cookies: %1").arg(source);

    int cookies = 0;
    int sessions = 0;
    countCookieFile(source, &cookies, &sessions);
    if (cookies == 0)
        return tr("cookie file is empty: %1").arg(source);
    if (sessions == 0)
        return tr("cookie file: %1 cookies, no session — account views will fail").arg(cookies);
    return tr("signed in — cookie file, %1 cookies, %2 of them a session")
        .arg(cookies).arg(sessions);
}

bool YtMusic::cookieOk() const
{
    // The same answer --cookies-status exits 0 on: a browser store is taken at
    // its word (only yt-dlp can see inside it), a cookies file has to carry a
    // real session, and nothing else counts as signed in.
    if (m_cookieSource.isEmpty())
        return false;
    if (m_cookieKind == QStringLiteral("browser"))
        return true;
    int cookies = 0;
    int sessions = 0;
    countCookieFile(m_cookieSource, &cookies, &sessions);
    return sessions > 0;
}

void YtMusic::refreshCookieSource()
{
    // The source is resolved once at construction; cookies exported (or a
    // sign-in completed) while the app runs should not need a restart to be
    // seen. QML re-applies the result to the engine on cookieSourceChanged.
    QString kind;
    m_cookieSource = resolveCookieSource(&kind);
    m_cookieKind = kind;
    emit cookieSourceChanged();
}

bool YtMusic::loadCachedCredentials()
{
    if (!m_credentialsKey.isEmpty() && !m_clientVersion.isEmpty())
        return true;
    QFile file(m_credentialsCachePath);
    if (!file.open(QIODevice::ReadOnly))
        return false;
    const QJsonObject root = QJsonDocument::fromJson(file.readAll()).object();
    const qint64 savedAt = static_cast<qint64>(root.value(QStringLiteral("savedAt")).toDouble());
    // A week, like SoundCloud's client id: long enough that the scrape is
    // rare, short enough that a rotated key costs days, not forever. A
    // refused key (400/403) clears it immediately regardless (performSearch).
    if (savedAt <= 0
        || QDateTime::currentSecsSinceEpoch() - savedAt > 7 * 24 * 3600)
        return false;
    const QString key = root.value(QStringLiteral("key")).toString();
    const QString version = root.value(QStringLiteral("clientVersion")).toString();
    if (key.isEmpty() || version.isEmpty())
        return false;
    m_credentialsKey = key;
    m_clientVersion = version;
    return true;
}

void YtMusic::saveCachedCredentials() const
{
    if (m_credentialsKey.isEmpty() || m_clientVersion.isEmpty())
        return;
    QDir().mkpath(QFileInfo(m_credentialsCachePath).absolutePath());
    QJsonObject root;
    root.insert(QStringLiteral("key"), m_credentialsKey);
    root.insert(QStringLiteral("clientVersion"), m_clientVersion);
    root.insert(QStringLiteral("savedAt"),
                static_cast<double>(QDateTime::currentSecsSinceEpoch()));
    QFile file(m_credentialsCachePath);
    if (file.open(QIODevice::WriteOnly | QIODevice::Truncate))
        file.write(QJsonDocument(root).toJson(QJsonDocument::Compact));
}

void YtMusic::clearCachedCredentials()
{
    m_credentialsKey.clear();
    m_clientVersion.clear();
    QFile::remove(m_credentialsCachePath);
}

void YtMusic::fail(const QString &message)
{
    m_lastError = message;
    emit lastErrorChanged();
    emit failed(message);
}

void YtMusic::search(const QString &query)
{
    const QString trimmed = query.trimmed();
    if (trimmed.isEmpty())
        return;
    m_pendingQuery = trimmed;
    m_retriedCredentials = false;
    emit busyChanged();
    if (m_credentialsKey.isEmpty() || m_clientVersion.isEmpty()) {
        if (loadCachedCredentials())
            performSearch(trimmed);
        else
            fetchCredentials();
    } else {
        performSearch(trimmed);
    }
}

// The key and client version are constants of the current music.youtube.com
// bundle, so they are read from it rather than hardcoded -- hardcoding them is
// how a client silently starts failing months later.
void YtMusic::fetchCredentials()
{
    QNetworkRequest request{QUrl(kMusicHome)};
    // A browser-like agent AND explicit redirect following: music.youtube.com
    // answers a bare client with a consent redirect whose target has no API key
    // in it, which looks exactly like "the key changed" if you only report that.
    request.setHeader(QNetworkRequest::UserAgentHeader, kBrowserAgent);
    request.setRawHeader("Accept-Language", "en-US,en;q=0.9");
    request.setRawHeader("Cookie", kConsentCookie);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::NoLessSafeRedirectPolicy);
    // A stalled connection must not leave the search box saying "searching…"
    // forever: SoundCloud has had a transfer timeout all along, this did not.
    request.setTransferTimeout(15000);
    // Two searches in quick succession used to start two credential fetches,
    // whose replies both called performSearch() with whichever query came last.
    // Disconnect + deleteLater too: abort alone left the reply parented to the
    // manager, its handler returning early without ever deleting it.
    if (m_credentialsReply) {
        m_credentialsReply->disconnect(this);
        m_credentialsReply->abort();
        m_credentialsReply->deleteLater();
    }
    m_credentialsReply = m_network.get(request);
    QNetworkReply *const reply = m_credentialsReply;
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        if (reply != m_credentialsReply)
            return;
        m_credentialsReply = nullptr;
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) {
            emit busyChanged();
            fail(tr("could not reach music.youtube.com: %1").arg(reply->errorString()));
            return;
        }
        const QByteArray body = reply->readAll();
        const QString html = QString::fromUtf8(body);
        static const QRegularExpression keyRe(QStringLiteral(R"re("INNERTUBE_API_KEY":"([^"]+)")re"));
        static const QRegularExpression versionRe(QStringLiteral(R"re("INNERTUBE_CLIENT_VERSION":"([^"]+)")re"));
        const auto keyMatch = keyRe.match(html);
        const auto versionMatch = versionRe.match(html);
        if (!keyMatch.hasMatch() || !versionMatch.hasMatch()) {
            emit busyChanged();
            fail(tr("music.youtube.com served no API key (HTTP %1, %2 bytes, final URL %3)")
                     .arg(reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt())
                     .arg(body.size())
                     .arg(reply->url().toString()));
            return;
        }
        m_credentialsKey = keyMatch.captured(1);
        m_clientVersion = versionMatch.captured(1);
        saveCachedCredentials();
        performSearch(m_pendingQuery);
    });
}

void YtMusic::performSearch(const QString &query)
{
    QJsonObject client;
    client.insert(QStringLiteral("clientName"), kClientName);
    client.insert(QStringLiteral("clientVersion"), m_clientVersion);
    client.insert(QStringLiteral("hl"), QStringLiteral("en"));
    client.insert(QStringLiteral("gl"), QStringLiteral("US"));

    QJsonObject context;
    context.insert(QStringLiteral("client"), client);

    QJsonObject body;
    body.insert(QStringLiteral("context"), context);
    body.insert(QStringLiteral("query"), query);

    QUrl url(QStringLiteral("https://music.youtube.com/youtubei/v1/search"));
    QUrlQuery params;
    params.addQueryItem(QStringLiteral("key"), m_credentialsKey);
    params.addQueryItem(QStringLiteral("prettyPrint"), QStringLiteral("false"));
    url.setQuery(params);

    QNetworkRequest request{url};
    request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    request.setHeader(QNetworkRequest::UserAgentHeader, kBrowserAgent);
    request.setRawHeader("Accept-Language", "en-US,en;q=0.9");
    request.setRawHeader("Cookie", kConsentCookie);

    request.setTransferTimeout(15000);
    // Supersede, don't stack: a second Enter replaces the first reply, and the
    // superseded reply's handler must not clear the new pointer on its way out.
    if (m_searchReply) {
        m_searchReply->disconnect(this);
        m_searchReply->abort();
        m_searchReply->deleteLater();
    }
    m_searchReply = m_network.post(request, QJsonDocument(body).toJson(QJsonDocument::Compact));
    QNetworkReply *const reply = m_searchReply;
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        if (reply != m_searchReply)
            return;
        m_searchReply = nullptr;
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        reply->deleteLater();
        emit busyChanged();
        if (reply->error() != QNetworkReply::NoError) {
            // A refused key is the one failure worth re-scraping for: the
            // disk cache may hold a rotated-out key. Once per search.
            if ((status == 400 || status == 403) && !m_retriedCredentials) {
                m_retriedCredentials = true;
                clearCachedCredentials();
                fetchCredentials();
                return;
            }
            fail(tr("search failed: %1").arg(reply->errorString()));
            return;
        }
        const QVariantList tracks = parseSearchResponse(reply->readAll());
        if (tracks.isEmpty())
            fail(tr("search returned nothing for \"%1\"").arg(m_pendingQuery));
        else
            emit tracksReady(tracks);
    });
}

QVariantList YtMusic::parseSearchResponse(const QByteArray &json)
{
    const QJsonObject root = QJsonDocument::fromJson(json).object();
    QVariantList tracks;
    collectSongs(root, &tracks);
    return tracks;
}

QVariantList YtMusic::parseYtDlpOutput(const QByteArray &stdoutText)
{
    QVariantList tracks;
    const QString output = QString::fromUtf8(stdoutText);
    for (const QString &line : output.split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
        const QStringList fields = line.split(QLatin1Char('\t'));
        if (fields.size() < 2)
            continue;
        const QString id = fields.at(0).trimmed();
        if (id.isEmpty() || id == QStringLiteral("NA"))
            continue;  // browse entries have no id until resolved
        const QString title = fieldOrEmpty(fields.at(1));
        if (title.isEmpty())
            continue;
        QVariantMap track;
        track.insert(QStringLiteral("id"), id);
        track.insert(QStringLiteral("title"), title);
        track.insert(QStringLiteral("artist"),
                     fields.size() > 2 ? fieldOrEmpty(fields.at(2)) : QString());
        track.insert(QStringLiteral("duration"),
                     formatDuration(fields.size() > 3 ? fields.at(3) : QString()));
        track.insert(QStringLiteral("thumbnail"),
                     QStringLiteral("https://i.ytimg.com/vi/%1/mqdefault.jpg").arg(id));
        track.insert(QStringLiteral("url"), QStringLiteral("https://music.youtube.com/watch?v=") + id);
        tracks.append(track);
    }
    return tracks;
}

QString YtMusic::formatDuration(const QString &rawSeconds)
{
    // yt-dlp reports raw seconds; the YouTube Music API gives "3:41" and the UI
    // shows m:ss, so normalising here keeps every row in the same shape (the
    // playlist view once showed "1673" where search showed "27:53").
    bool ok = false;
    const qint64 seconds = rawSeconds.trimmed().toLongLong(&ok);
    // Not a number ("NA", empty, a live stream): no duration, rather than the
    // string "NA" reaching a text label. Formatting itself lives in the shared
    // Duration helper (duration.h) — four drifting copies was one too many.
    if (!ok || seconds <= 0)
        return {};
    return Duration::fromSeconds(seconds);
}

QStringList YtMusic::cookieArguments() const
{
    QStringList args;
    if (m_cookieSource.isEmpty())
        return args;
    if (m_cookieKind == QStringLiteral("file"))
        args << QStringLiteral("--cookies") << m_cookieSource;
    else
        args << QStringLiteral("--cookies-from-browser") << m_cookieSource;
    return args;
}

void YtMusic::runYtDlp(const QStringList &extraArguments, const QString &what)
{
    if (m_ytdlp.state() != QProcess::NotRunning) {
        // Supersede rather than refuse: clicking Your Likes while Watch Later
        // is still loading must load Your Likes. Park the new request and let
        // the finished handler start it (see the members above for why not
        // kill+wait+restart synchronously).
        m_pendingYtDlpArgs = extraArguments;
        m_pendingYtDlpWhat = what;
        m_hasPendingYtDlp = true;
        m_ytdlpSuperseded = true;
        m_ytdlpTimeout.stop();
        m_ytdlp.kill();
        return;
    }
    m_hasPendingYtDlp = false;
    m_ytdlpOutput.clear();
    m_ytdlpErrors.clear();
    m_lastError.clear();
    m_currentRequest = what;
    emit lastErrorChanged();

    QStringList args{QStringLiteral("--flat-playlist"), QStringLiteral("--no-warnings"),
                     QStringLiteral("--print"), QStringLiteral("%(id)s\t%(title)s\t%(uploader,channel)s\t%(duration)s")};
    args += cookieArguments();
    args += extraArguments;

    m_ytdlp.setProgram(m_binary);
    m_ytdlp.setArguments(args);
    m_ytdlp.start();
    // A huge playlist (or a stalled connection) must fail sometime: three
    // minutes is far beyond a healthy flat-playlist fetch and short enough
    // that the search box does not spin forever.
    m_ytdlpTimeout.start(180000);
    emit busyChanged();
}

void YtMusic::loadPlaylist(const QString &playlistId)
{
    QString id = playlistId.trimmed();
    if (id.isEmpty())
        return;
    // Accept both a bare id (LM, WL, a playlist id) and a full URL.
    const QString url = id.startsWith(QStringLiteral("http"))
                            ? id
                            : QStringLiteral("https://music.youtube.com/playlist?list=") + id;
    runYtDlp({url}, tr("load %1").arg(id));
}

void YtMusic::loadRadio(const QString &videoId)
{
    const QString id = videoId.trimmed();
    if (id.isEmpty())
        return;
    // YouTube Music's radio for a track is a playlist whose id derives from
    // the video id; --flat-playlist lists it without resolving every entry.
    const QString url = QStringLiteral("https://music.youtube.com/watch?v=%1&list=RDAMVM%1")
                            .arg(id);
    runYtDlp({url}, tr("load radio"));
}
