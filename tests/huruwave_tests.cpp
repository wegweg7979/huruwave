#include <QtTest>
#include <QSignalSpy>

#include <QDBusObjectPath>
#include <QDir>
#include <QFile>
#include <QStandardPaths>
#include <QTemporaryDir>

#include "applemusic.h"
#include "applesession.h"
#include "appletoken.h"
#include "config.h"
#include "milkdrop.h"
#include "mpris.h"
#include "player.h"
#include "singleinstance.h"
#include "soundcloud.h"
#include "startup.h"
#include "state.h"
#include "theme.h"
#include "visualizer.h"
#include "widevine.h"
#include "ytmusic.h"

// The things tested here are the ones that fail silently in production: the
// Omarchy theme parser (a wrong colour is invisible), the YouTube Music search
// parser (a wrong field just shows an empty row), the Apple Music mapping (an
// upscale that never happens, or a preview that is offered when there is none),
// and the cava frame parser (a format change would look like the visualiser
// dying).
class HuruwaveTests : public QObject {
    Q_OBJECT

private slots:
    void parsesOmarchyColors();
    void survivesAMissingTheme();
    void readsQuotedAndBareValues();
    void parsesYtMusicSearchPayload();
    void parsesAppleMusicSearchPayload();
    void parsesAmpApiSearchPayload();
    void selectsTheWebPlayerDeveloperToken();
    void expiresAStaleDeveloperToken();
    void parsesSoundCloudSearchPayload();
    void findsTheSoundCloudClientId();
    void describesCookieSessions();
    void readsConfigValues();
    void parsesCavaFrames();
    void buildsTheMilkdropCaptureArguments();
    void countsWholeStereoFrames();
    void trimsToWholeStereoFrames();
    void capturesAndReleasesTheAudioTap();
    void milkdropReportsDeadCapture();
    void playerTalksToFakeEngine();
    void playerReportsDeadEngine();
    void forwardsSecondLaunchPayloads();
    void parsesAmpApiAlbumPayload();
    void formatsLongDurations();
    void dropsGarbledCavaFrames();
    void findsTheWidevineCdm();
    void readsTheAppleSessionJar();
    void readsThemesWithReadableSecondaryText();
    void remembersStateAcrossRuns();
    void parsesYtDlpRowsAndNoise();
    void exposesThePlayerOverMpris();
    void normalisesTheStartupProvider();
};

void HuruwaveTests::parsesOmarchyColors()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QFile file(dir.filePath(QStringLiteral("colors.toml")));
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write("mode = \"dark\"\n\naccent = \"#7aa2f7\"\nbackground = \"#1a1b26\"\n");
    file.close();

    const auto colors = Theme::readColors(file.fileName());
    QCOMPARE(colors.value(QStringLiteral("accent")), QStringLiteral("#7aa2f7"));
    QCOMPARE(colors.value(QStringLiteral("background")), QStringLiteral("#1a1b26"));
    // `mode` is not a colour but is still a key; it must not break parsing.
    QCOMPARE(colors.value(QStringLiteral("mode")), QStringLiteral("dark"));
}

void HuruwaveTests::survivesAMissingTheme()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const auto colors = Theme::readColors(dir.filePath(QStringLiteral("nope.toml")));
    QVERIFY(colors.isEmpty());

    // A Theme built on an empty directory must still expose usable defaults,
    // because the app has to start on a machine where Omarchy is not installed.
    Theme theme(dir.path());
    QVERIFY(!theme.accent().isEmpty());
    QVERIFY(theme.accent().startsWith(QLatin1Char('#')));
}

void HuruwaveTests::readsQuotedAndBareValues()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QFile file(dir.filePath(QStringLiteral("colors.toml")));
    QVERIFY(file.open(QIODevice::WriteOnly));
    // Comments, blank lines and spacing must not trip the parser.
    file.write("# a comment\n\n  accent=\"#abcdef\"\n  muted = \"#414868\"  \n");
    file.close();

    const auto colors = Theme::readColors(file.fileName());
    QCOMPARE(colors.value(QStringLiteral("accent")), QStringLiteral("#abcdef"));
    QCOMPARE(colors.value(QStringLiteral("muted")), QStringLiteral("#414868"));
}

namespace {

// The payload is BUILT rather than written as a JSON string: a hand-written
// fixture is one brace away from testing nothing, and its syntax errors look like
// parser bugs (which is exactly what happened the first time).
//
// Note the separators: a live music.youtube.com response puts " • " in its own
// run between the fields, which is why the parser may join runs without adding
// one. A fixture without them produces "SongBoards of Canada6:06".
QJsonObject textBlock(const QStringList &texts)
{
    QJsonArray runs;
    for (int i = 0; i < texts.size(); ++i) {
        if (i > 0)
            runs.append(QJsonObject{{QStringLiteral("text"), QStringLiteral(" • ")}});
        runs.append(QJsonObject{{QStringLiteral("text"), texts.at(i)}});
    }
    return QJsonObject{{QStringLiteral("text"), QJsonObject{{QStringLiteral("runs"), runs}}}};
}

QJsonObject flexColumn(const QStringList &texts)
{
    return QJsonObject{{QStringLiteral("musicResponsiveListItemFlexColumnRenderer"), textBlock(texts)}};
}

}  // namespace

void HuruwaveTests::parsesYtMusicSearchPayload()
{
    // Shape 1: artist and duration in the subtitle column, id on playlistItemData.
    const QJsonObject songRow{
        {QStringLiteral("playlistItemData"),
         QJsonObject{{QStringLiteral("videoId"), QStringLiteral("4CE29HLQSnk")}}},
        {QStringLiteral("flexColumns"),
         QJsonArray{flexColumn({QStringLiteral("Twoism")}),
                    flexColumn({QStringLiteral("Song"), QStringLiteral("Boards of Canada"),
                                QStringLiteral("6:06")})}}};

    // Shape 2: no artist at all, and the id only reachable through the
    // play-button overlay.
    const QJsonObject watchEndpoint{{QStringLiteral("watchEndpoint"),
                                     QJsonObject{{QStringLiteral("videoId"), QStringLiteral("x0mhZHOfKj8")}}}};
    const QJsonObject playButton{{QStringLiteral("musicPlayButtonRenderer"),
                                  QJsonObject{{QStringLiteral("playNavigationEndpoint"), watchEndpoint}}}};
    const QJsonObject overlayContent{{QStringLiteral("content"), playButton}};
    const QJsonObject overlay{{QStringLiteral("musicItemThumbnailOverlayRenderer"), overlayContent}};

    const QJsonObject videoRow{
        {QStringLiteral("overlay"), overlay},
        {QStringLiteral("flexColumns"),
         QJsonArray{flexColumn({QStringLiteral("Beware The Friendly Stranger")}),
                    flexColumn({QStringLiteral("Song"), QStringLiteral("0:38"),
                                QStringLiteral("832K plays")})}}};

    // Shape 3: an album row — no video id anywhere, the identity is the
    // browse endpoint's MPREb… id. It must surface as an album row (with a
    // playlistId to open), not be dropped: searching an album name shows
    // albums, and dropping them showed none.
    const QJsonObject albumRow{
        {QStringLiteral("navigationEndpoint"),
         QJsonObject{{QStringLiteral("browseEndpoint"),
                      QJsonObject{{QStringLiteral("browseId"), QStringLiteral("MPREb123")}} }}},
        {QStringLiteral("thumbnail"),
         QJsonObject{{QStringLiteral("musicThumbnailRenderer"),
                      QJsonObject{{QStringLiteral("thumbnail"),
                                   QJsonObject{{QStringLiteral("thumbnails"),
                                                QJsonArray{QJsonObject{{QStringLiteral("url"),
                                                                          QStringLiteral("https://example.test/album.jpg")}}}}}}}}}},
        {QStringLiteral("flexColumns"),
         QJsonArray{flexColumn({QStringLiteral("Music Has the Right to Children")}),
                    flexColumn({QStringLiteral("Album"), QStringLiteral("Boards of Canada"),
                                QStringLiteral("1998")})}}};

    const QJsonArray rows{QJsonObject{{QStringLiteral("musicResponsiveListItemRenderer"), songRow}},
                          QJsonObject{{QStringLiteral("musicResponsiveListItemRenderer"), videoRow}},
                          QJsonObject{{QStringLiteral("musicResponsiveListItemRenderer"), albumRow}}};
    const QJsonObject shelf{{QStringLiteral("contents"), rows}};
    const QJsonObject sectionList{{QStringLiteral("contents"), QJsonArray{shelf}}};
    const QJsonObject tabContent{{QStringLiteral("content"),
                                  QJsonObject{{QStringLiteral("sectionListRenderer"), sectionList}}}};
    const QJsonObject tabRenderer{{QStringLiteral("tabRenderer"), tabContent}};
    const QJsonObject tabbed{{QStringLiteral("tabs"), QJsonArray{tabRenderer}}};
    const QJsonObject payload{
        {QStringLiteral("contents"),
         QJsonObject{{QStringLiteral("tabbedSearchResultsRenderer"), tabbed}}}};

    const QByteArray encoded = QJsonDocument(payload).toJson(QJsonDocument::Compact);
    QVERIFY(!encoded.isEmpty());

    const QVariantList tracks = YtMusic::parseSearchResponse(encoded);
    QCOMPARE(tracks.size(), 3);

    const QVariantMap result0 = tracks.at(0).toMap();
    QCOMPARE(result0.value(QStringLiteral("id")).toString(), QStringLiteral("4CE29HLQSnk"));
    QCOMPARE(result0.value(QStringLiteral("title")).toString(), QStringLiteral("Twoism"));
    QCOMPARE(result0.value(QStringLiteral("artist")).toString(), QStringLiteral("Boards of Canada"));
    QCOMPARE(result0.value(QStringLiteral("duration")).toString(), QStringLiteral("6:06"));
    QCOMPARE(result0.value(QStringLiteral("url")).toString(),
             QStringLiteral("https://music.youtube.com/watch?v=4CE29HLQSnk"));

    const QVariantMap result1 = tracks.at(1).toMap();
    QCOMPARE(result1.value(QStringLiteral("id")).toString(), QStringLiteral("x0mhZHOfKj8"));
    QCOMPARE(result1.value(QStringLiteral("title")).toString(), QStringLiteral("Beware The Friendly Stranger"));
    // "Song" and "832K plays" must not be mistaken for the artist.
    QCOMPARE(result1.value(QStringLiteral("artist")).toString(), QString());
    QCOMPARE(result1.value(QStringLiteral("duration")).toString(), QStringLiteral("0:38"));

    // The album row: unplayable as audio, but carrying playlistId + webUrl so
    // activating it loads the album in-app.
    const QVariantMap result2 = tracks.at(2).toMap();
    QCOMPARE(result2.value(QStringLiteral("playlistId")).toString(), QStringLiteral("MPREb123"));
    QCOMPARE(result2.value(QStringLiteral("playable")).toBool(), false);
    QVERIFY(result2.value(QStringLiteral("url")).toString().isEmpty());
    QCOMPARE(result2.value(QStringLiteral("artist")).toString(), QStringLiteral("Boards of Canada"));
    QCOMPARE(result2.value(QStringLiteral("thumbnail")).toString(),
             QStringLiteral("https://example.test/album.jpg"));
    QVERIFY(result2.value(QStringLiteral("webUrl")).toString()
                .endsWith(QStringLiteral("list=MPREb123")));

    // Garbage in must not produce phantom tracks.
    QVERIFY(YtMusic::parseSearchResponse(QByteArrayLiteral("not json")).isEmpty());
    QVERIFY(YtMusic::parseSearchResponse(QByteArrayLiteral("{}")).isEmpty());
}

void HuruwaveTests::parsesCavaFrames()
{
    // cava's raw ascii frame: values 0..100, ';' between them and a trailing
    // delimiter before the newline (that empty last field is normal).
    const QVector<double> frame = Visualizer::parseFrame(QByteArrayLiteral("0;50;100;25;"));
    QCOMPARE(frame.size(), 4);
    QCOMPARE(frame.at(0), 0.0);
    QCOMPARE(frame.at(1), 0.5);
    QCOMPARE(frame.at(2), 1.0);
    QCOMPARE(frame.at(3), 0.25);

    // Out-of-range values are clamped: a bar cannot overshoot the panel.
    const QVector<double> clamped = Visualizer::parseFrame(QByteArrayLiteral("120;-5;"));
    QCOMPARE(clamped.size(), 2);
    QCOMPARE(clamped.at(0), 1.0);
    QCOMPARE(clamped.at(1), 0.0);

    // A silent frame is still a frame: all zeros, not an empty list, or the
    // panel would flip to the fallback animation during every quiet passage.
    const QVector<double> silence = Visualizer::parseFrame(QByteArrayLiteral("0;0;0;"));
    QCOMPARE(silence.size(), 3);
    QCOMPARE(silence.at(1), 0.0);
}

void HuruwaveTests::dropsGarbledCavaFrames()
{
    // A half-written or non-numeric frame is dropped whole. Drawing part of one
    // would show a bar pattern that never existed.
    QVERIFY(Visualizer::parseFrame(QByteArray()).isEmpty());
    QVERIFY(Visualizer::parseFrame(QByteArrayLiteral(";;;")).isEmpty());
    QVERIFY(Visualizer::parseFrame(QByteArrayLiteral("12;oops;30;")).isEmpty());

    // A monitor source is the default sink's name plus ".monitor", and the
    // analyser refuses to run without one -- a microphone-reactive "visualiser"
    // is worse than none.
    const QString source = Visualizer::defaultMonitorSource();
    if (!source.isEmpty())
        QVERIFY(source.endsWith(QStringLiteral(".monitor")));
}

// Apple's catalog answer, mapped with no network. Two things matter beyond the
// field names: the artwork must come back upscaled (the API serves a 100 px
// thumbnail by default) and `playable` must reflect whether Apple actually
// published a preview, because that is what the UI offers to play.
void HuruwaveTests::parsesAppleMusicSearchPayload()
{
    const QJsonObject withPreview{
        {QStringLiteral("trackName"), QStringLiteral("Turquoise Hexagon Sun")},
        {QStringLiteral("artistName"), QStringLiteral("Boards of Canada")},
        {QStringLiteral("collectionName"), QStringLiteral("Music Has the Right to Children")},
        {QStringLiteral("trackId"), 281116078},
        {QStringLiteral("trackTimeMillis"), 307880},
        {QStringLiteral("artworkUrl100"),
         QStringLiteral("https://is1-ssl.mzstatic.com/image/thumb/Music/abc/100x100bb.jpg")},
        {QStringLiteral("previewUrl"), QStringLiteral("https://audio-ssl.itunes.apple.com/AudioPreview211/x.m4a")},
        {QStringLiteral("trackViewUrl"), QStringLiteral("https://music.apple.com/gb/album/x/281116024?i=281116078")}};

    // A collection shares this endpoint and has no trackName: it must be skipped
    // rather than rendered as an empty row.
    const QJsonObject collection{{QStringLiteral("collectionName"), QStringLiteral("Inferno")},
                                 {QStringLiteral("collectionId"), 1890015523}};

    // A track with no previewUrl is listed but not playable.
    const QJsonObject noPreview{
        {QStringLiteral("trackName"), QStringLiteral("Father And Son")},
        {QStringLiteral("artistName"), QStringLiteral("Boards of Canada")},
        {QStringLiteral("trackTimeMillis"), 204835},
        {QStringLiteral("artworkUrl100"), QStringLiteral("https://is1-ssl.mzstatic.com/thumb/100x100bb.jpg")}};

    const QJsonObject payload{{QStringLiteral("resultCount"), 3},
                              {QStringLiteral("results"), QJsonArray{withPreview, collection, noPreview}}};
    const QByteArray encoded = QJsonDocument(payload).toJson(QJsonDocument::Compact);

    const QVariantList tracks = AppleMusic::parseResults(encoded);
    QCOMPARE(tracks.size(), 2);  // the collection is dropped

    const QVariantMap first = tracks.at(0).toMap();
    QCOMPARE(first.value("title").toString(), QStringLiteral("Turquoise Hexagon Sun"));
    QCOMPARE(first.value("artist").toString(), QStringLiteral("Boards of Canada"));
    QCOMPARE(first.value("album").toString(), QStringLiteral("Music Has the Right to Children"));
    QCOMPARE(first.value("duration").toString(), QStringLiteral("5:07"));  // from 307880 ms
    QCOMPARE(first.value("playable").toBool(), true);
    QCOMPARE(first.value("source").toString(), QStringLiteral("apple"));
    QVERIFY(first.value("thumbnail").toString().endsWith(QStringLiteral("600x600bb.jpg")));
    QVERIFY(!first.value("thumbnail").toString().contains(QStringLiteral("100x100")));
    QCOMPARE(first.value("url").toString(), first.value("url").toString());  // the preview
    QVERIFY(first.value("url").toString().contains(QStringLiteral("AudioPreview")));
    QVERIFY(first.value("webUrl").toString().startsWith(QStringLiteral("https://music.apple.com/")));

    const QVariantMap third = tracks.at(1).toMap();
    QCOMPARE(third.value("title").toString(), QStringLiteral("Father And Son"));
    QCOMPARE(third.value("duration").toString(), QStringLiteral("3:24"));
    QCOMPARE(third.value("playable").toBool(), false);
    QVERIFY(third.value("url").toString().isEmpty());

    QVERIFY(AppleMusic::parseResults(QByteArrayLiteral("not json")).isEmpty());
    QVERIFY(AppleMusic::parseResults(QByteArrayLiteral("{}")).isEmpty());
}

// The catalog API's answer. Three things matter beyond the field names: the
// song's own album (a hit used to carry only the collection it matched), Apple's
// `topResults` ranking so a title search opens with the studio track, and the
// artwork template, whose size is substituted rather than guessed.
void HuruwaveTests::parsesAmpApiSearchPayload()
{
    const QJsonObject artwork{{QStringLiteral("url"),
                              QStringLiteral("https://is1-ssl.mzstatic.com/image/thumb/Music/abc/"
                                             "cover.jpg/{w}x{h}bb.jpg")},
                              {QStringLiteral("width"), 1440}};

    auto song = [&artwork](const QString &id, const QString &title, qint64 milliseconds,
                           const QString &previewUrl) {
        QJsonObject attributes{
            {QStringLiteral("name"), title},
            {QStringLiteral("artistName"), QStringLiteral("Boards of Canada")},
            {QStringLiteral("albumName"), QStringLiteral("Music Has the Right to Children")},
            {QStringLiteral("durationInMillis"), static_cast<double>(milliseconds)},
            {QStringLiteral("artwork"), artwork},
            {QStringLiteral("url"), QStringLiteral("https://music.apple.com/gb/song/x/") + id}};
        if (!previewUrl.isEmpty()) {
            attributes.insert(QStringLiteral("previews"),
                              QJsonArray{QJsonObject{{QStringLiteral("url"), previewUrl}}});
        }
        return QJsonObject{{QStringLiteral("id"), id},
                           {QStringLiteral("type"), QStringLiteral("songs")},
                           {QStringLiteral("attributes"), attributes}};
    };

    const QJsonObject roygbiv =
        song(QStringLiteral("281116081"), QStringLiteral("Roygbiv"), 152000,
             QStringLiteral("https://audio-ssl.itunes.apple.com/AudioPreview211/roygbiv.m4a"));
    const QJsonObject turquoise = song(QStringLiteral("281116078"),
                                       QStringLiteral("Turquoise Hexagon Sun"), 307880, QString());
    const QJsonObject olson =
        song(QStringLiteral("281116024"), QStringLiteral("Olson"), 250000,
             QStringLiteral("https://audio-ssl.itunes.apple.com/AudioPreview211/olson.m4a"));

    // Apple ranks the hits itself: Olson first, then a song this reply does not
    // carry and an artist entry, which are not rows.
    const QJsonArray topResults{
        QJsonObject{{QStringLiteral("id"), QStringLiteral("281116024")},
                    {QStringLiteral("type"), QStringLiteral("songs")}},
        QJsonObject{{QStringLiteral("id"), QStringLiteral("999")},
                    {QStringLiteral("type"), QStringLiteral("songs")}},
        QJsonObject{{QStringLiteral("id"), QStringLiteral("39883194")},
                    {QStringLiteral("type"), QStringLiteral("artists")}}};

    const QJsonObject payload{
        {QStringLiteral("results"),
         QJsonObject{
             {QStringLiteral("songs"),
              QJsonObject{{QStringLiteral("data"), QJsonArray{roygbiv, turquoise, olson}}}},
             {QStringLiteral("topResults"), QJsonObject{{QStringLiteral("data"), topResults}}}}}};

    const QVariantList tracks =
        AppleMusic::parseSearch(QJsonDocument(payload).toJson(QJsonDocument::Compact));
    QCOMPARE(tracks.size(), 3);

    // Ranked first by topResults, then the rest in the order Apple listed them.
    QCOMPARE(tracks.at(0).toMap().value(QStringLiteral("title")).toString(),
             QStringLiteral("Olson"));
    QCOMPARE(tracks.at(1).toMap().value(QStringLiteral("title")).toString(),
             QStringLiteral("Roygbiv"));
    QCOMPARE(tracks.at(2).toMap().value(QStringLiteral("title")).toString(),
             QStringLiteral("Turquoise Hexagon Sun"));

    const QVariantMap first = tracks.at(1).toMap();
    QCOMPARE(first.value(QStringLiteral("artist")).toString(), QStringLiteral("Boards of Canada"));
    QCOMPARE(first.value(QStringLiteral("album")).toString(),
             QStringLiteral("Music Has the Right to Children"));
    QCOMPARE(first.value(QStringLiteral("duration")).toString(), QStringLiteral("2:32"));
    QCOMPARE(first.value(QStringLiteral("playable")).toBool(), true);
    QCOMPARE(first.value(QStringLiteral("source")).toString(), QStringLiteral("apple"));
    QVERIFY(first.value(QStringLiteral("url")).toString().endsWith(QStringLiteral(".m4a")));
    QVERIFY(first.value(QStringLiteral("webUrl"))
                .toString()
                .startsWith(QStringLiteral("https://music.apple.com/")));
    // The template's size is filled in: the API serves 1440 px natively.
    QVERIFY(first.value(QStringLiteral("thumbnail")).toString().endsWith(
        QStringLiteral("900x900bb.jpg")));
    QVERIFY(!first.value(QStringLiteral("thumbnail")).toString().contains(QStringLiteral("{w}")));

    // No preview: listed, never offered as audio.
    const QVariantMap withoutPreview = tracks.at(2).toMap();
    QCOMPARE(withoutPreview.value(QStringLiteral("playable")).toBool(), false);
    QVERIFY(withoutPreview.value(QStringLiteral("url")).toString().isEmpty());
    QCOMPARE(withoutPreview.value(QStringLiteral("duration")).toString(), QStringLiteral("5:07"));

    QVERIFY(AppleMusic::parseSearch(QByteArrayLiteral("not json")).isEmpty());
    QVERIFY(AppleMusic::parseSearch(QByteArrayLiteral("{}")).isEmpty());
}

// The web player's bundle carries several JWTs and only the AMPWebPlay one is
// accepted; picking a metrics token makes every catalog call 401.
static QByteArray jwtWithPayload(const QJsonObject &payload)
{
    const QByteArray header = QByteArrayLiteral("eyJ0eXAiOiJKV1QiLCJhbGciOiJFUzI1NiJ9");
    // The real format is unpadded base64url, and the scraper's pattern expects it.
    QByteArray body =
        QJsonDocument(payload).toJson(QJsonDocument::Compact).toBase64(QByteArray::Base64UrlEncoding);
    body.replace('=', "");
    return header + '.' + body + QByteArrayLiteral(".c2lnbmF0dXJl");
}

void HuruwaveTests::selectsTheWebPlayerDeveloperToken()
{
    const qint64 exp = 1802456356;
    const QByteArray metrics = jwtWithPayload(
        QJsonObject{{QStringLiteral("iss"), QStringLiteral("5IKPP2IECQ")},
                    {QStringLiteral("exp"), static_cast<double>(exp)}});
    const QByteArray webPlay = jwtWithPayload(
        QJsonObject{{QStringLiteral("iss"), QStringLiteral("AMPWebPlay")},
                    {QStringLiteral("exp"), static_cast<double>(exp)}});

    const QByteArray bundle = QByteArrayLiteral("const a=\"") + metrics + QByteArrayLiteral("\";"
                               "const b=\"") + webPlay + QByteArrayLiteral("\";");
    QCOMPARE(AppleToken::selectDeveloperToken(bundle), webPlay);
    QCOMPARE(AppleToken::jwtExpiry(webPlay), exp);

    // Only decoys: the first with an `exp` is the fallback, and a JWT without one
    // is never picked, because nothing can tell whether it is already dead.
    QCOMPARE(AppleToken::selectDeveloperToken(metrics), metrics);
    const QByteArray noExpiry = jwtWithPayload(
        QJsonObject{{QStringLiteral("iss"), QStringLiteral("AMPWebPlay")}});
    QVERIFY(AppleToken::selectDeveloperToken(noExpiry).isEmpty());
    QVERIFY(AppleToken::selectDeveloperToken(QByteArrayLiteral("no tokens here")).isEmpty());

    // The bundle's own path decides which script is fetched.
    QCOMPARE(AppleToken::parseBundlePath(
                 QByteArrayLiteral("<script src=\"/assets/index~BNq2E3hH4J.js\"></script>")),
             QStringLiteral("/assets/index~BNq2E3hH4J.js"));
    QCOMPARE(AppleToken::parseBundlePath(QByteArrayLiteral("<link href=\"/assets/index-abc.js\">")),
             QStringLiteral("/assets/index-abc.js"));
    QVERIFY(AppleToken::parseBundlePath(QByteArrayLiteral("<html></html>")).isEmpty());
}

// A token inside its last hour is not reused: paired with a session header it
// makes every call 401 until the process restarts, which is a failure that looks
// like "Apple Music is broken" rather than "the cache is stale".
void HuruwaveTests::expiresAStaleDeveloperToken()
{
    const qint64 now = 1000000;
    QVERIFY(!AppleToken::fresh(now + AppleToken::kFreshSlackSeconds, now));
    QVERIFY(AppleToken::fresh(now + AppleToken::kFreshSlackSeconds + 1, now));
    QVERIFY(!AppleToken::fresh(now - 10, now));

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("apple-devtoken.json"));

    AppleToken::Token token;
    token.jwt = jwtWithPayload(QJsonObject{{QStringLiteral("iss"), QStringLiteral("AMPWebPlay")},
                                          {QStringLiteral("exp"), static_cast<double>(now + 7200)}});
    token.exp = AppleToken::jwtExpiry(token.jwt);
    QVERIFY(AppleToken::saveCached(path, token));

    AppleToken::Token loaded;
    QVERIFY(AppleToken::loadCached(path, now, loaded));
    QCOMPARE(loaded.jwt, token.jwt);
    QCOMPARE(loaded.exp, token.exp);

    // Owner-only: it is a bearer token for an Apple-hosted API.
    const QFile::Permissions permissions = QFile::permissions(path);
    QVERIFY(permissions.testFlag(QFile::ReadOwner));
    QVERIFY(!permissions.testFlag(QFile::ReadGroup));
    QVERIFY(!permissions.testFlag(QFile::ReadOther));

    // Two hours later it is inside the slack window and must not be used.
    AppleToken::Token stale;
    QVERIFY(!AppleToken::loadCached(path, now + 3600, stale));
    // A cache that is not a token is a miss, not an error.
    QFile corrupt(path);
    QVERIFY(corrupt.open(QIODevice::WriteOnly | QIODevice::Truncate));
    corrupt.write("{\"token\":\"garbage\",\"exp\":99999999999}");
    corrupt.close();
    QVERIFY(!AppleToken::loadCached(path, now, stale));
    AppleToken::forgetCached(path);
    QVERIFY(!QFile::exists(path));
}

// The shape the API uses for a track's streams: a list of {format:{protocol}}.
// Named so the test's fixtures stay readable, and so the encrypted case is
// obviously "no plain protocol among them" rather than a brace puzzle.
static QJsonObject mediaOf(const QStringList &protocols)
{
    QJsonArray transcodings;
    for (const QString &protocol : protocols) {
        QJsonObject format;
        format.insert(QStringLiteral("protocol"), protocol);
        QJsonObject entry;
        entry.insert(QStringLiteral("format"), format);
        transcodings.append(entry);
    }
    QJsonObject media;
    media.insert(QStringLiteral("transcodings"), transcodings);
    return media;
}

// SoundCloud's search endpoint mixes tracks, playlists and users, and it says of
// each track whether a plain (unencrypted) transcoding exists. That flag is the
// difference between a row that plays through mpv and one that must open its
// soundcloud.com page instead, so it is tested rather than trusted.
void HuruwaveTests::parsesSoundCloudSearchPayload()
{
    const QJsonObject plain{
        {QStringLiteral("kind"), QStringLiteral("track")},
        {QStringLiteral("id"), 293},
        {QStringLiteral("title"), QStringLiteral("Flickermood")},
        {QStringLiteral("duration"), 213886},
        {QStringLiteral("permalink_url"), QStringLiteral("https://soundcloud.com/forss/flickermood")},
        {QStringLiteral("artwork_url"),
         QStringLiteral("https://i1.sndcdn.com/artworks-000067273316-smsiqx-large.jpg")},
        {QStringLiteral("streamable"), true},
        {QStringLiteral("user"), QJsonObject{{QStringLiteral("username"), QStringLiteral("Forss")}}},
        {QStringLiteral("publisher_metadata"),
         QJsonObject{{QStringLiteral("album_title"), QStringLiteral("Soulhack")}}},
        {QStringLiteral("media"), mediaOf({QStringLiteral("hls"), QStringLiteral("progressive")})}};

    // A licensed label upload: every transcoding is encrypted, so yt-dlp refuses
    // it ("This video is DRM protected") and the row must not be queued.
    const QJsonObject encrypted{
        {QStringLiteral("kind"), QStringLiteral("track")},
        {QStringLiteral("id"), QJsonValue(static_cast<qint64>(2328663164))},
        {QStringLiteral("title"), QStringLiteral("Naraka")},
        {QStringLiteral("duration"), 301284},
        {QStringLiteral("permalink_url"), QStringLiteral("https://soundcloud.com/boardsofcanada/naraka")},
        {QStringLiteral("artwork_url"),
         QStringLiteral("https://i1.sndcdn.com/artworks-0CnRyK2qLjZw-0-large.png")},
        {QStringLiteral("streamable"), true},
        {QStringLiteral("user"),
         QJsonObject{{QStringLiteral("username"), QStringLiteral("Boards of Canada")}}},
        {QStringLiteral("media"),
         mediaOf({QStringLiteral("cbc-encrypted-hls"), QStringLiteral("ctr-encrypted-hls")})}};

    const QJsonObject playlist{{QStringLiteral("kind"), QStringLiteral("playlist")},
                               {QStringLiteral("id"), 1},
                               {QStringLiteral("title"), QStringLiteral("a playlist")}};

    const QJsonObject payload{
        {QStringLiteral("collection"), QJsonArray{plain, playlist, encrypted}},
        {QStringLiteral("total_results"), 25743}};
    const QByteArray encoded = QJsonDocument(payload).toJson(QJsonDocument::Compact);

    const QVariantList tracks = SoundCloud::parseSearch(encoded);
    QCOMPARE(tracks.size(), 2);  // the playlist is dropped

    const QVariantMap first = tracks.at(0).toMap();
    QCOMPARE(first.value(QStringLiteral("title")).toString(), QStringLiteral("Flickermood"));
    QCOMPARE(first.value(QStringLiteral("artist")).toString(), QStringLiteral("Forss"));
    QCOMPARE(first.value(QStringLiteral("album")).toString(), QStringLiteral("Soulhack"));
    QCOMPARE(first.value(QStringLiteral("duration")).toString(), QStringLiteral("3:33"));  // 213886 ms
    QCOMPARE(first.value(QStringLiteral("playable")).toBool(), true);
    QCOMPARE(first.value(QStringLiteral("url")).toString(),
             QStringLiteral("https://soundcloud.com/forss/flickermood"));
    QCOMPARE(first.value(QStringLiteral("source")).toString(), QStringLiteral("soundcloud"));
    // 100 px "-large" upscaled to the panel's 500 px name.
    QVERIFY(first.value(QStringLiteral("thumbnail")).toString().endsWith(QStringLiteral("-t500x500.jpg")));

    const QVariantMap second = tracks.at(1).toMap();
    QCOMPARE(second.value(QStringLiteral("title")).toString(), QStringLiteral("Naraka"));
    QCOMPARE(second.value(QStringLiteral("duration")).toString(), QStringLiteral("5:01"));  // 301284 ms
    QCOMPARE(second.value(QStringLiteral("playable")).toBool(), false);
    QVERIFY(second.value(QStringLiteral("url")).toString().isEmpty());
    QCOMPARE(second.value(QStringLiteral("webUrl")).toString(),
             QStringLiteral("https://soundcloud.com/boardsofcanada/naraka"));

    QVERIFY(SoundCloud::parseSearch(QByteArrayLiteral("not json")).isEmpty());
    QVERIFY(SoundCloud::parseSearch(QByteArrayLiteral("{}")).isEmpty());
}

// The client id is not issued to us: it is read out of soundcloud.com's own
// bundle, so both the pattern and the script list are worth a test -- a wrong
// regex means every search fails with a neatly phrased error nobody can act on.
void HuruwaveTests::findsTheSoundCloudClientId()
{
    QCOMPARE(SoundCloud::parseClientId(
                 QByteArrayLiteral("var a={client_id:\"ZQwbK1JR6Svs9xsJzQ0oDqiegz0A2U8d\",x:1}")),
             QStringLiteral("ZQwbK1JR6Svs9xsJzQ0oDqiegz0A2U8d"));
    QCOMPARE(SoundCloud::parseClientId(QByteArrayLiteral("client_id = \"0123456789abcdef0123456789abcdef\"")),
             QStringLiteral("0123456789abcdef0123456789abcdef"));
    QVERIFY(SoundCloud::parseClientId(QByteArrayLiteral("var b={other:1}")).isEmpty());

    const QStringList scripts = SoundCloud::parseScriptUrls(QByteArrayLiteral(
        "<script crossorigin src=\"https://a-v2.sndcdn.com/assets/55-d23c1b89.js\"></script>"
        "<script src=\"/assets/app.js\"></script>"
        "<script src=\"data:text/javascript,1\"></script>"));
    QCOMPARE(scripts.size(), 2);
    QCOMPARE(scripts.at(0), QStringLiteral("https://a-v2.sndcdn.com/assets/55-d23c1b89.js"));
    QCOMPARE(scripts.at(1), QStringLiteral("https://soundcloud.com/assets/app.js"));
}

// A cookie file that exists is not a session. The file this check exists for held
// eleven visitor cookies and none of the account ones, while the UI said "signed
// in · cookie file" -- so the distinction is tested rather than assumed. The
// HttpOnly rows are the trap: they start with '#' but are cookies, not comments,
// and they are exactly the __Secure-*PSID ones.
void HuruwaveTests::describesCookieSessions()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.path() + QStringLiteral("/cookies.txt");

    QVERIFY(YtMusic::describeCookieSource({}, {}).contains(QStringLiteral("no cookies")));

    {
        QFile empty(path);
        QVERIFY(empty.open(QIODevice::WriteOnly | QIODevice::Text));
        empty.write("# Netscape HTTP Cookie File\n");
        empty.close();
        QVERIFY(YtMusic::describeCookieSource(path, QStringLiteral("file")).contains(QStringLiteral("empty")));
    }

    // Visitor cookies only: present, non-empty, and still not a session.
    {
        QFile noSession(path);
        QVERIFY(noSession.open(QIODevice::WriteOnly | QIODevice::Text));
        noSession.write(".youtube.com\tTRUE\t/\tTRUE\t1795000000\tVISITOR_INFO1_LIVE\tvalue\n");
        noSession.write(".youtube.com\tTRUE\t/\tTRUE\t1795000000\tSOCS\tvalue\n");
        noSession.close();
        const QString described = YtMusic::describeCookieSource(path, QStringLiteral("file"));
        QVERIFY2(described.contains(QStringLiteral("no session")), qPrintable(described));
        QVERIFY(!described.startsWith(QStringLiteral("signed in")));
    }

    // Now the real thing, with the session cookie behind an HttpOnly marker.
    {
        QFile signedIn(path);
        QVERIFY(signedIn.open(QIODevice::WriteOnly | QIODevice::Text));
        signedIn.write(".youtube.com\tTRUE\t/\tTRUE\t1795000000\tVISITOR_INFO1_LIVE\tvalue\n");
        signedIn.write("#HttpOnly_.youtube.com\tTRUE\t/\tTRUE\t1795000000\t__Secure-1PSID\tvalue\n");
        signedIn.close();
        const QString described = YtMusic::describeCookieSource(path, QStringLiteral("file"));
        QVERIFY2(described.startsWith(QStringLiteral("signed in")), qPrintable(described));
        QVERIFY(described.contains(QStringLiteral("2 cookies")));
    }

    // A browser source cannot be read from here, and is not claimed to be either.
    const QString browser = YtMusic::describeCookieSource(QStringLiteral("firefox"), QStringLiteral("browser"));
    QVERIFY(browser.contains(QStringLiteral("firefox")));
    QVERIFY(!browser.startsWith(QStringLiteral("signed in")));
}

// The settings file also carries cookies_from, so the reader has to cope with the
// shapes a hand-edited line arrives in: bare values, quoted values, trailing
// comments, and keys that are not there at all.
void HuruwaveTests::readsConfigValues()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.path() + QStringLiteral("/config.toml");

    QVERIFY(Config::readFrom(path, QStringLiteral("cookies_from")).isEmpty());

    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Text));
    file.write("# a comment line\n"
               "cookies_from = \"brave+gnomekeyring:/home/you/.config/BraveSoftware/Brave-Origin/Default\"\n"
               "commented = 0.5 # a trailing comment is not part of the value\n"
               "  spaced   =   bare-value  \n");
    file.close();

    QCOMPARE(Config::readFrom(path, QStringLiteral("cookies_from")),
             QStringLiteral("brave+gnomekeyring:/home/you/.config/BraveSoftware/Brave-Origin/Default"));
    QCOMPARE(Config::readFrom(path, QStringLiteral("commented")), QStringLiteral("0.5"));
    QCOMPARE(Config::readFrom(path, QStringLiteral("spaced")), QStringLiteral("bare-value"));
    QVERIFY(Config::readFrom(path, QStringLiteral("missing")).isEmpty());

    // A `#` inside quotes is part of the value, not a comment start (the old
    // non-greedy parser truncated `"a#b"` to `"a`).
    const QString hashPath = dir.path() + QStringLiteral("/hash.toml");
    QFile hashFile(hashPath);
    QVERIFY(hashFile.open(QIODevice::WriteOnly | QIODevice::Text));
    hashFile.write("cookies_from = \"/home/you/#weird/cookies.txt\" # trailing comment\n");
    hashFile.close();
    QCOMPARE(Config::readFrom(hashPath, QStringLiteral("cookies_from")),
             QStringLiteral("/home/you/#weird/cookies.txt"));
    // A key that merely starts the same way must not match.
    QVERIFY(Config::readFrom(path, QStringLiteral("cook")).isEmpty());
}

namespace {

// The on-disk shape a Chromium profile has after its component updater downloads a
// CDM: <root>/<browser>/WidevineCdm/<version>/_platform_specific/linux_x64/
// libwidevinecdm.so. Returns the module path.
QString makeCdm(const QString &root, const QString &browser, const QString &version)
{
    const QString dir = root + QLatin1Char('/') + browser + QStringLiteral("/WidevineCdm/")
                        + version + QStringLiteral("/_platform_specific/linux_x64");
    if (!QDir().mkpath(dir))
        return {};
    const QString module = dir + QStringLiteral("/libwidevinecdm.so");
    QFile file(module);
    if (!file.open(QIODevice::WriteOnly))
        return {};
    file.write("not a real CDM; in this test only the path matters");
    file.close();
    return module;
}

}  // namespace

// The CDM finder decides whether a DRM-capable build can play Apple's full tracks
// at all, and it fails in a way nobody would notice — the panel silently goes back
// to pointing at the browser — so the rules are tested instead of eyeballed on the
// one machine the developer happens to use.
void HuruwaveTests::findsTheWidevineCdm()
{
    // An override left in the environment would make every case below pass for the
    // wrong reason.
    const QByteArray savedOverride = qgetenv("HURUWAVE_WIDEVINE");
    qunsetenv("HURUWAVE_WIDEVINE");

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString oldCdm = makeCdm(dir.path(), QStringLiteral("browser-one"),
                                   QStringLiteral("4.10.3050.0"));
    const QString newCdm = makeCdm(dir.path(), QStringLiteral("browser-two"),
                                   QStringLiteral("4.10.3112.0"));
    QVERIFY(!oldCdm.isEmpty());
    QVERIFY(!newCdm.isEmpty());

    // The HIGHEST version wins: an old CDM the browser has already superseded must
    // not shadow the current one. (A text sort would get 4.10.970.0 vs 4.10.3112.0
    // backwards, which is why the finder ranks by version number.)
    const Widevine::Cdm found = Widevine::find({dir.path()});
    QCOMPARE(found.path, newCdm);
    QCOMPARE(found.version, QStringLiteral("4.10.3112.0"));

    // No CDM anywhere is an empty answer, not an error: the app still has to start
    // and fall back to the browser.
    QTemporaryDir empty;
    QVERIFY(empty.isValid());
    QVERIFY(!Widevine::find({empty.path()}).isValid());
    QVERIFY(Widevine::describe({}).contains(QStringLiteral("no Widevine CDM")));

    // A version directory whose module is missing is not usable either — that is
    // exactly what a half-finished component update leaves behind.
    QTemporaryDir broken;
    QVERIFY(broken.isValid());
    QVERIFY(QDir().mkpath(broken.path()
                          + QStringLiteral("/B/WidevineCdm/4.10.9999.0/_platform_specific/linux_x64")));
    QVERIFY(!Widevine::find({broken.path()}).isValid());

    // An explicit path is preferred outright, even where a profile copy exists, and
    // its version is still read off the layout rather than reported as the platform
    // directory ("linux_x64") the module happens to sit in.
    qputenv("HURUWAVE_WIDEVINE", newCdm.toUtf8());
    QCOMPARE(Widevine::find({dir.path()}).path, newCdm);
    QCOMPARE(Widevine::find({dir.path()}).version, QStringLiteral("4.10.3112.0"));
    QCOMPARE(Widevine::find().path, newCdm);  // no roots: the override is the answer
    // A CDM kept without a version directory at all still works, it just has no
    // version to report.
    const QString flat = dir.path() + QStringLiteral("/flat/libwidevinecdm.so");
    QVERIFY(QDir().mkpath(dir.path() + QStringLiteral("/flat")));
    QFile flatFile(flat);
    QVERIFY(flatFile.open(QIODevice::WriteOnly));
    flatFile.write("flat");
    flatFile.close();
    qputenv("HURUWAVE_WIDEVINE", flat.toUtf8());
    QCOMPARE(Widevine::find({empty.path()}).path, flat);
    QVERIFY(!Widevine::find({empty.path()}).version.contains(QStringLiteral(".")));
    // A stale override that points nowhere is ignored, not reported.
    qputenv("HURUWAVE_WIDEVINE", "/nonexistent/libwidevinecdm.so");
    QVERIFY(!Widevine::find({empty.path()}).isValid());
    qunsetenv("HURUWAVE_WIDEVINE");

    if (!savedOverride.isEmpty())
        qputenv("HURUWAVE_WIDEVINE", savedOverride);
}

// Borrowing the session IS the sign-in story for the Apple surface, and it fails
// invisibly (the panel just opens unsigned), so the jar rules are tested: HttpOnly
// cookies, session cookies, values with tabs, an out-of-range expiry, and what makes
// a jar a session rather than Apple's tracking crumbs.
void HuruwaveTests::readsTheAppleSessionJar()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("apple-cookies.txt"));

    // The shape yt-dlp writes: comments, other sites, HttpOnly marked by a prefix on
    // the DOMAIN field, a session cookie (expiry 0), a real expiry, a value with a
    // tab in it, and — as the real jar does — an expiry in Chrome's microseconds
    // that no QDateTime can hold.
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Text));
    file.write("# Netscape HTTP Cookie File\n"
               "# generated by yt-dlp\n"
               "\n"
               "accounts.google.com\tFALSE\t/\tTRUE\t13440635416000000\tOTZ\tFAKEgooglevalue\n"
               ".apple.com\tTRUE\t/\tTRUE\t0\tmyacinfo\tFAKEmyacinfovalue\n"
               "#HttpOnly_.music.apple.com\tTRUE\t/\tTRUE\t1795000000\tmedia-user-token\t0.FAKEmediausertoken\twith-tab\n"
               ".idmsa.apple.com\tTRUE\t/\tTRUE\t0\taasp\tFAKEaaspvalue\n"
               ".apple.com\tTRUE\t/\tFALSE\t13440635416000000\ts_vi\tabc\n"
               "not a cookie line\n");
    file.close();

    const AppleSession::Jar jar = AppleSession::readNetscapeFile(path);
    QVERIFY(jar.source);
    QVERIFY(jar.isValid());
    QCOMPARE(jar.cookies.size(), 4);   // Google's cookie and the junk line are out
    QCOMPARE(jar.skipped, 2);
    QVERIFY(jar.domains.contains(QStringLiteral(".music.apple.com")));
    QVERIFY(!jar.domains.contains(QStringLiteral("accounts.google.com")));

    // Order is the file's, and the flags survive.
    QCOMPARE(QString::fromUtf8(jar.cookies.at(0).name()), QStringLiteral("myacinfo"));
    QVERIFY(jar.cookies.at(0).expirationDate().isNull());   // expiry 0 = session cookie
    QVERIFY(!jar.cookies.at(0).isHttpOnly());
    QVERIFY(jar.cookies.at(1).isHttpOnly());                // the #HttpOnly_ prefix
    QVERIFY(jar.cookies.at(1).isSecure());
    QVERIFY(!jar.cookies.at(1).expirationDate().isNull());   // a real expiry survives

    // A value containing a tab belongs to the value: truncating it would silently
    // corrupt a token.
    QCOMPARE(QString::fromUtf8(jar.cookies.at(1).value()),
             QStringLiteral("0.FAKEmediausertoken\twith-tab"));

    // An expiry no clock can represent degrades to a session cookie rather than
    // becoming an invalid date that never matches.
    QVERIFY(jar.cookies.at(3).expirationDate().isNull());

    // What makes it a session, and what the status line says about it.
    QVERIFY(jar.hasSession);
    QVERIFY(jar.sessionCookies.contains(QStringLiteral("media-user-token")));
    QVERIFY(jar.sessionCookies.contains(QStringLiteral("myacinfo")));
    const QString described = AppleSession::describe(jar);
    QVERIFY2(described.contains(QStringLiteral("session present")), qPrintable(described));
    // It names cookies and domains, never a value.
    QVERIFY(!described.contains(QStringLiteral("FAKEmyacinfo")));

    // Tracking crumbs without a session are reported as such rather than as usable.
    const QString crumbs = dir.filePath(QStringLiteral("crumbs.txt"));
    QFile crumbFile(crumbs);
    QVERIFY(crumbFile.open(QIODevice::WriteOnly | QIODevice::Text));
    crumbFile.write(".apple.com\tTRUE\t/\tFALSE\t0\tgeo\tGB\n");
    crumbFile.close();
    const AppleSession::Jar crumbJar = AppleSession::readNetscapeFile(crumbs);
    QVERIFY(crumbJar.isValid());
    QVERIFY(!crumbJar.hasSession);
    QVERIFY(AppleSession::describe(crumbJar).contains(QStringLiteral("NO session cookie")));

    // A missing file is not an error, just no session: the surface then behaves as
    // it did before the borrowing existed.
    const AppleSession::Jar missing = AppleSession::readNetscapeFile(dir.filePath(QStringLiteral("nope.txt")));
    QVERIFY(!missing.source);
    QVERIFY(!missing.isValid());
    QVERIFY(AppleSession::describe(missing).contains(QStringLiteral("no Apple cookie jar")));
}

void HuruwaveTests::readsThemesWithReadableSecondaryText()
{
    // The themes' own `muted` is a hairline colour and fails WCAG AA badly (21 of
    // the 24 shipped themes do). The derived secondary is held to the ratio
    // instead, and must still be dimmer than the foreground so it reads secondary.
    struct Palette {
        const char *name;
        const char *foreground;
        const char *background;
        const char *muted;
    };
    const Palette palettes[] = {
        {"tokyo-night", "#a9b1d6", "#13141c", "#414868"},
        {"rose-pine", "#575279", "#ede7e1", "#cecacd"},
        {"catppuccin-latte", "#4c4f69", "#e3e4e8", "#acb0be"},
        {"matte-black", "#bebebe", "#0d0d0d", "#333333"},
    };
    for (const Palette &palette : palettes) {
        const QString name = QString::fromLatin1(palette.name);
        const QString foreground = QString::fromLatin1(palette.foreground);
        const QString background = QString::fromLatin1(palette.background);
        const QString muted = QString::fromLatin1(palette.muted);
        const QString subtle = Theme::accessibleSecondary(foreground, background);

        const double subtleRatio = Theme::contrastRatio(subtle, background);
        QVERIFY2(subtleRatio >= 4.5,
                 qPrintable(QStringLiteral("%1: %2 on %3 is only %4:1")
                                .arg(name, subtle, background)
                                .arg(subtleRatio)));
        QVERIFY(Theme::contrastRatio(foreground, background) > subtleRatio);
        // The proof that any of this was needed.
        QVERIFY2(Theme::contrastRatio(muted, background) < 4.5, qPrintable(name));
    }

    // An unparseable colour never dims anything.
    QCOMPARE(Theme::accessibleSecondary(QStringLiteral("nonsense"), QStringLiteral("#13141c")),
             QStringLiteral("nonsense"));
    // And the ratio itself is the WCAG one: black on white is the maximum.
    QCOMPARE(qRound(Theme::contrastRatio(QStringLiteral("#000000"), QStringLiteral("#ffffff"))), 21);
}

void HuruwaveTests::remembersStateAcrossRuns()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("huruwave/state.json"));

    {
        State first(path);
        QCOMPARE(first.volume(), 100);  // the defaults, on a first run
        QCOMPARE(first.provider(), QStringLiteral("ytmusic"));
        first.setVolume(42);
        first.setProvider(QStringLiteral("soundcloud"));
        first.setShuffle(true);
        first.setRepeatMode(2);
        first.setWindowWidth(1500);
        first.setWindowHeight(900);
        first.setMilkdropFullscreen(true);
        first.flush();
    }
    {
        State second(path);
        QCOMPARE(second.volume(), 42);
        QCOMPARE(second.provider(), QStringLiteral("soundcloud"));
        QVERIFY(second.shuffle());
        QCOMPARE(second.repeatMode(), 2);
        QCOMPARE(second.windowWidth(), 1500);
        QCOMPARE(second.windowHeight(), 900);
        // The visualizer's window is a second surface: its full-screen state is
        // remembered on its own, not inferred from the main window.
        QVERIFY(second.milkdropFullscreen());

        // The resumable queue + window placement ride the same document.
        second.setQueue(QVariantList{
            QVariantMap{{QStringLiteral("title"), QStringLiteral("First")},
                        {QStringLiteral("artist"), QStringLiteral("A")},
                        {QStringLiteral("url"), QStringLiteral("file:///a.mp3")}},
            QVariantMap{{QStringLiteral("title"), QStringLiteral("Second")},
                        {QStringLiteral("artist"), QStringLiteral("B")},
                        {QStringLiteral("url"), QStringLiteral("file:///b.mp3")}}});
        second.setQueueIndex(1);
        second.setWindowX(640);
        second.setWindowY(480);
        second.setWindowMaximized(true);
        second.flush();
        {
            State restored(path);
            QCOMPARE(restored.queue().size(), 2);
            QCOMPARE(restored.queue().at(1).toMap().value(QStringLiteral("title")).toString(),
                     QStringLiteral("Second"));
            QCOMPARE(restored.queueIndex(), 1);
            QCOMPARE(restored.windowX(), 640);
            QCOMPARE(restored.windowY(), 480);
            QVERIFY(restored.windowMaximized());
        }

        // Out of range is clamped rather than adopted: a hand-edited file must not
        // set a volume mpv refuses or a window too small for the layout to draw.
        second.setVolume(1000);
        QCOMPARE(second.volume(), State::kMaxVolume);
        second.setWindowWidth(10);
        QCOMPARE(second.windowWidth(), State::kMinWidth);
        second.setWindowHeight(100000);
        QCOMPARE(second.windowHeight(), State::kMaxHeight);
        second.setRepeatMode(9);
        QCOMPARE(second.repeatMode(), 2);
        second.setProvider(QStringLiteral("tidal"));
        QCOMPARE(second.provider(), QStringLiteral("ytmusic"));
    }

    // A corrupt document is not an error either: the defaults survive it.
    QFile broken(path);
    QVERIFY(broken.open(QIODevice::WriteOnly | QIODevice::Truncate));
    broken.write("{ not json");
    broken.close();
    State third(path);
    QCOMPARE(third.volume(), 100);
    QCOMPARE(third.windowWidth(), 1180);
}

void HuruwaveTests::parsesYtDlpRowsAndNoise()
{
    // The shape of `yt-dlp --flat-playlist --print "%(id)s\t%(title)s\t%(uploader,channel)s\t%(duration)s"`:
    // two real entries, one with no uploader and no duration (yt-dlp prints `NA`
    // for both), an entry with no id, and a line that is not a row at all -- the
    // last one is the stderr text that used to be appended to this same buffer.
    const QByteArray output =
        "4CE29HLQSnk\tXtal\tAphex Twin\t293\n"
        "abc123def45\tUntitled Sketch\tNA\tNA\n"
        "NA\t\tNA\tNA\n"
        "WARNING: unable to extract something\n"
        "zzzzzzzzzzz\tLong Player\tSomeone\t3725\n";
    const QVariantList rows = YtMusic::parseYtDlpOutput(output);
    QCOMPARE(rows.size(), 3);
    QCOMPARE(rows.at(0).toMap().value(QStringLiteral("title")).toString(), QStringLiteral("Xtal"));
    QCOMPARE(rows.at(0).toMap().value(QStringLiteral("artist")).toString(), QStringLiteral("Aphex Twin"));
    QCOMPARE(rows.at(0).toMap().value(QStringLiteral("duration")).toString(), QStringLiteral("4:53"));
    QCOMPARE(rows.at(0).toMap().value(QStringLiteral("url")).toString(),
             QStringLiteral("https://music.youtube.com/watch?v=4CE29HLQSnk"));

    // `NA` is absence, not text: an empty artist, and no duration cell at all.
    QCOMPARE(rows.at(1).toMap().value(QStringLiteral("artist")).toString(), QString());
    QCOMPARE(rows.at(1).toMap().value(QStringLiteral("duration")).toString(), QString());

    // Over an hour keeps the hour.
    QCOMPARE(rows.at(2).toMap().value(QStringLiteral("duration")).toString(), QStringLiteral("1:02:05"));

    QCOMPARE(YtMusic::formatDuration(QStringLiteral("NA")), QString());
    QCOMPARE(YtMusic::formatDuration(QString()), QString());
    QCOMPARE(YtMusic::formatDuration(QStringLiteral("0")), QString());
    QCOMPARE(YtMusic::formatDuration(QStringLiteral(" 61 ")), QStringLiteral("1:01"));
}

void HuruwaveTests::exposesThePlayerOverMpris()
{
    // The key names ARE the interface: a typo shows up as a bar widget with a
    // blank title, which is the kind of failure nobody reports.
    const QVariantMap metadata = Mpris::buildMetadata(
        QStringLiteral("Xtal"), QStringLiteral("Aphex Twin"), QStringLiteral("SAW 85-92"),
        QStringLiteral("https://example.test/a.jpg"), 293.0,
        QStringLiteral("https://music.youtube.com/watch?v=4CE29HLQSnk"));
    QCOMPARE(metadata.value(QStringLiteral("xesam:title")).toString(), QStringLiteral("Xtal"));
    QCOMPARE(metadata.value(QStringLiteral("xesam:artist")).toStringList(),
             QStringList{QStringLiteral("Aphex Twin")});
    QCOMPARE(metadata.value(QStringLiteral("xesam:album")).toString(), QStringLiteral("SAW 85-92"));
    QCOMPARE(metadata.value(QStringLiteral("mpris:artUrl")).toString(),
             QStringLiteral("https://example.test/a.jpg"));
    QCOMPARE(metadata.value(QStringLiteral("mpris:length")).toLongLong(), 293000000LL);
    // mpris:trackid has to be a D-Bus object path, not a string: a client that
    // gets a string cannot match it and shows nothing.
    QVERIFY(metadata.value(QStringLiteral("mpris:trackid")).canConvert<QDBusObjectPath>());

    // Stable per URL, and a real path.
    const QString path = Mpris::trackIdFor(QStringLiteral("https://example.test/x")).path();
    QCOMPARE(path, Mpris::trackIdFor(QStringLiteral("https://example.test/x")).path());
    QVERIFY(path.startsWith(QLatin1Char('/')));
    // Nothing playing uses the spec's own "no track" id.
    QCOMPARE(Mpris::trackIdFor(QString()).path(),
             QStringLiteral("/org/mpris/MediaPlayer2/TrackList/NoTrack"));

    // Missing fields are omitted rather than announced as empty strings.
    const QVariantMap empty = Mpris::buildMetadata(QString(), QString(), QString(), QString(), 0, QString());
    QVERIFY(!empty.contains(QStringLiteral("xesam:title")));
    QVERIFY(!empty.contains(QStringLiteral("mpris:length")));

    // The service name is what playerctl and the bar look for.
    QCOMPARE(Mpris::defaultServiceName(), QStringLiteral("org.mpris.MediaPlayer2.huruwave"));
}

void HuruwaveTests::normalisesTheStartupProvider()
{
    // Only an explicit --provider overrides the provider remembered in state, so
    // "nothing was asked for" must stay empty instead of becoming ytmusic.
    Startup startup;
    QCOMPARE(startup.provider(), QString());
    startup.configure(QStringLiteral("q"), QString(), QString(), QString(), QString(), false, QString());
    QCOMPARE(startup.provider(), QString());
    startup.configure(QStringLiteral("q"), QStringLiteral("APPLE"), QString(), QString(), QString(), false, QString());
    QCOMPARE(startup.provider(), QStringLiteral("apple"));
    startup.configure(QStringLiteral("q"), QStringLiteral("tidal"), QString(), QString(), QString(), false, QString());
    QCOMPARE(startup.provider(), QStringLiteral("ytmusic"));
    QCOMPARE(startup.appleWebAvailable(), false);
}

// The capture command line is the interface to parec: a wrong flag reads as
// "the visualizer is silent", which is indistinguishable from a quiet track.
void HuruwaveTests::buildsTheMilkdropCaptureArguments()
{
    const QStringList args = Milkdrop::captureArguments(QStringLiteral("alsa_output.usb-X.monitor"));
    QCOMPARE(args.size(), 5);
    QCOMPARE(args.at(0), QStringLiteral("--device=alsa_output.usb-X.monitor"));
    QCOMPARE(args.at(1), QStringLiteral("--format=s16le"));
    QCOMPARE(args.at(2), QStringLiteral("--rate=44100"));
    QCOMPARE(args.at(3), QStringLiteral("--channels=2"));
    QCOMPARE(args.at(4), QStringLiteral("--raw"));

    // An unknown monitor must still produce a well-formed command line: parec is
    // what reports the failure, and a half-built argv would fail differently.
    QVERIFY(Milkdrop::captureArguments(QString()).first().startsWith(QStringLiteral("--device=")));
}

void HuruwaveTests::countsWholeStereoFrames()
{
    // One stereo frame is 2 channels x 2 bytes.
    QCOMPARE(Milkdrop::framesIn(QByteArray(8, '\0')), 2);
    QCOMPARE(Milkdrop::framesIn(QByteArray(4096, '\0')), 1024);
    QCOMPARE(Milkdrop::framesIn(QByteArray()), 0);
    // A trailing partial frame is not delivered to projectM.
    QCOMPARE(Milkdrop::framesIn(QByteArray(3, '\0')), 0);
    QCOMPARE(Milkdrop::framesIn(QByteArray(7, '\0')), 1);
}

void HuruwaveTests::trimsToWholeStereoFrames()
{
    // Nothing to drop while the buffer is within its cap.
    QCOMPARE(Milkdrop::bytesToTrim(4096, 4096), 0);
    QCOMPARE(Milkdrop::bytesToTrim(100, 4096), 0);
    // Past the cap the drop is rounded UP to a frame boundary: dropping exactly
    // 1 byte would leave the buffer starting mid-sample, and every frame after it
    // would be left/right swapped forever.
    QCOMPARE(Milkdrop::bytesToTrim(4097, 4096), 4);
    QCOMPARE(Milkdrop::bytesToTrim(4099, 4096), 4);
    QCOMPARE(Milkdrop::bytesToTrim(4100, 4096), 4);
    QCOMPARE(Milkdrop::bytesToTrim(4101, 4096), 8);
    QVERIFY(Milkdrop::bytesToTrim(5000, 4096) % 4 == 0);
    QVERIFY(Milkdrop::bytesToTrim(5000, 4096) >= 904);
}

// The tap is a child process, so this is the one test that runs a real one: a
// stub that emits a fixed PCM chunk proves the capture is started with the argv
// we build, that its bytes reach the renderer's reader, and -- the part that
// would otherwise leak an audio stream for the rest of the session -- that
// closing the window stops it.
void HuruwaveTests::capturesAndReleasesTheAudioTap()
{
#ifndef HURUWAVE_MILKDROP
    // The build has no projectM, so the visualizer reports itself unavailable and
    // there is no capture to exercise. Skipped rather than asserted: the point of
    // HURUWAVE_MILKDROP=OFF is that the app still builds and passes on a host
    // without the library.
    QSKIP("this build has no projectM (HURUWAVE_MILKDROP=OFF)");
#endif

    QTemporaryDir dir;
    QVERIFY(dir.isValid());

    // Four stereo frames with distinct bytes, so the byte order projectM's
    // addPCM16Data expects (little-endian channel pairs) is actually checked.
    QByteArray sample;
    sample.reserve(16);
    for (int i = 1; i <= 16; ++i)
        sample.append(char(i));
    const QString fixture = dir.filePath(QStringLiteral("pcm.raw"));
    QFile data(fixture);
    QVERIFY(data.open(QIODevice::WriteOnly));
    QCOMPARE(data.write(sample), qint64(16));
    data.close();

    // A stub "parec": emits those bytes and then waits, so the process is still
    // alive to be checked (and to be stopped) after the data arrives. `cat` is
    // deliberate -- a shell `printf` writes into a pipe buffer that is never
    // flushed while the stub sleeps, so nothing would arrive until it exited.
    const QString script = dir.filePath(QStringLiteral("stub-capture.sh"));
    QFile file(script);
    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Text));
    file.write("#!/bin/sh\n"
               "cat " + QFile::encodeName(fixture) + "\n"
               "sleep 30\n");
    file.close();
    QVERIFY(QFile::setPermissions(script, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));

    const QString presets = dir.filePath(QStringLiteral("presets"));
    QVERIFY(QDir().mkpath(presets));
    // A monitor source is stated rather than resolved: the test must not depend on
    // the machine having a sound server.
    Milkdrop milkdrop(nullptr, script, presets, QStringLiteral("stub.monitor"));
    QVERIFY(milkdrop.available());

    // Closed, it holds nothing.
    QVERIFY(!milkdrop.captureRunning());

    milkdrop.setOpen(true);
    QTRY_VERIFY_WITH_TIMEOUT(milkdrop.captureRunning(), 5000);

    // The wait must not consume anything: QTRY_VERIFY evaluates its expression
    // more than once per check, so a draining `takePcm()` inside it reads the
    // buffer on the first call and reports false on the second -- which looked
    // exactly like "the capture never delivered audio".
    QTRY_VERIFY_WITH_TIMEOUT(milkdrop.pendingFrames() > 0, 5000);

    short frames[64];
    const int got = milkdrop.takePcm(frames, 64);
    QCOMPARE(got, 4);
    QCOMPARE(milkdrop.pendingFrames(), 0);
    // Byte order is what projectM's addPCM16Data expects: interleaved
    // little-endian pairs, so bytes 1,2 are frame 0's left/right and the last
    // frame is bytes 15,16.
    QCOMPARE(frames[0], short(0x0201));
    QCOMPARE(frames[1], short(0x0403));
    QCOMPARE(frames[7], short(0x100f));

    milkdrop.setOpen(false);
    QVERIFY(!milkdrop.captureRunning());
    // The buffer is cleared on close, so reopening cannot replay stale audio.
    QCOMPARE(milkdrop.takePcm(frames, 64), 0);
}

// A capture that starts and immediately exits (monitor device gone) used to
// freeze the visuals silently: only errorOccurred was connected, and a clean
// exit never raises it. The finished handler must report it via audioStatus.
void HuruwaveTests::milkdropReportsDeadCapture()
{
#ifndef HURUWAVE_MILKDROP
    QSKIP("this build has no projectM (HURUWAVE_MILKDROP=OFF)");
#endif
    if (QStandardPaths::findExecutable(QStringLiteral("python3")).isEmpty())
        QSKIP("no python3 for the stub capture");

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString script = dir.filePath(QStringLiteral("dead-capture.sh"));
    QFile file(script);
    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Text));
    file.write("#!/bin/sh\nexit 0\n");
    file.close();
    QVERIFY(QFile::setPermissions(script, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));

    const QString presets = dir.filePath(QStringLiteral("presets"));
    QVERIFY(QDir().mkpath(presets));
    Milkdrop milkdrop(nullptr, script, presets, QStringLiteral("stub.monitor"));
    QVERIFY(milkdrop.available());

    milkdrop.setOpen(true);
    QTRY_VERIFY_WITH_TIMEOUT(!milkdrop.audioStatus().isEmpty(), 5000);
    QVERIFY(milkdrop.audioStatus().contains(QStringLiteral("stopped")));
    milkdrop.setOpen(false);
}

// The mpv IPC protocol, exercised against a fake mpv that speaks it:
// observe_property registrations get canned values back, loadfile flips
// idle-active and reports duration/position, then end-file/eof must surface
// as finished() (which is what advances the queue). Player's injectable
// binary/socket seam existed for exactly this and had no test.
void HuruwaveTests::playerTalksToFakeEngine()
{
    if (QStandardPaths::findExecutable(QStringLiteral("python3")).isEmpty())
        QSKIP("no python3 for the fake mpv");

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString script = dir.filePath(QStringLiteral("fake-mpv"));
    QFile file(script);
    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Text));
    file.write(R"PY(#!/usr/bin/env python3
import json, os, socket, sys, threading
path = None
for a in sys.argv[1:]:
    if a.startswith("--input-ipc-server="):
        path = a.split("=", 1)[1]
if path is None:
    sys.exit(2)
try:
    os.unlink(path)
except FileNotFoundError:
    pass
srv = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
srv.bind(path)
srv.listen(1)
conn, _ = srv.accept()
f = conn.makefile("rwb", buffering=0)
lock = threading.Lock()
def send(obj):
    with lock:
        f.write((json.dumps(obj) + "\n").encode())
def event(name, data):
    send({"event": "property-change", "name": name, "data": data})
def end_after():
    threading.Event().wait(0.3)
    send({"event": "end-file", "reason": "eof"})
canned = {"time-pos": 12.5, "duration": 100.0, "pause": False, "volume": 100, "media-title": "Fake Title", "idle-active": True}
while True:
    raw = f.readline()
    if not raw:
        break
    if not raw.strip():
        continue
    req = json.loads(raw)
    cmd = req.get("command", [])
    send({"error": "success", "request_id": req.get("request_id", 0)})
    if not cmd:
        continue
    if cmd[0] == "observe_property" and len(cmd) >= 3:
        prop = cmd[2]
        if prop in canned:
            event(prop, canned[prop])
    elif cmd[0] == "loadfile":
        event("idle-active", False)
        event("duration", 100.0)
        event("time-pos", 12.5)
        threading.Thread(target=end_after, daemon=True).start()
    elif cmd[0] == "quit":
        break
)PY");
    file.close();
    QVERIFY(QFile::setPermissions(script, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));

    Player player(nullptr, script, dir.filePath(QStringLiteral("mpv.sock")));
    QSignalSpy finishedSpy(&player, &Player::finished);

    player.begin();
    player.play(QStringLiteral("fake://one"));

    QTRY_COMPARE_WITH_TIMEOUT(player.duration(), 100.0, 5000);
    QTRY_COMPARE_WITH_TIMEOUT(player.position(), 12.5, 5000);
    QTRY_VERIFY_WITH_TIMEOUT(player.playing(), 5000);
    QTRY_COMPARE_WITH_TIMEOUT(finishedSpy.count(), 1, 5000);
}

// An engine that exits immediately used to leave Player mute: nothing
// observed QProcess::finished, the socket retries spun against a corpse,
// and the window showed no error. It must now report (and restart backed-off).
void HuruwaveTests::playerReportsDeadEngine()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString script = dir.filePath(QStringLiteral("dead-mpv.sh"));
    QFile file(script);
    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Text));
    file.write("#!/bin/sh\nexit 3\n");
    file.close();
    QVERIFY(QFile::setPermissions(script, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));

    Player player(nullptr, script, dir.filePath(QStringLiteral("mpv.sock")));
    player.play(QStringLiteral("fake://one"));
    QTRY_VERIFY_WITH_TIMEOUT(!player.lastError().isEmpty(), 8000);
}

// A second launch's payload (files/search/playlist/apple-web) must reach the
// running instance intact — the old protocol was a bare "raise\n" and the
// request was silently discarded.
void HuruwaveTests::forwardsSecondLaunchPayloads()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("instance.sock"));

    SingleInstance first(path);
    QVERIFY(first.listen());
    QSignalSpy urlsSpy(&first, &SingleInstance::urlsRequested);
    QSignalSpy searchSpy(&first, &SingleInstance::searchRequested);
    QSignalSpy playlistSpy(&first, &SingleInstance::playlistRequested);
    QSignalSpy appleWebSpy(&first, &SingleInstance::appleWebRequested);

    const QByteArray payload = "raise\n"
                               "urls\tfile:///a.mp3\thttps://x.test/watch?v=1\n"
                               "search\tboards of canada\tapple\n"
                               "playlist\tLM\n"
                               "appleweb\tmusic.apple.com/gb/album/x/1\n";
    QVERIFY(SingleInstance::requestRaise(path, payload));

    QTRY_COMPARE_WITH_TIMEOUT(urlsSpy.count(), 1, 5000);
    const QStringList expectedUrls{QStringLiteral("file:///a.mp3"),
                                   QStringLiteral("https://x.test/watch?v=1")};
    QCOMPARE(urlsSpy.first().at(0).toStringList(), expectedUrls);
    QTRY_COMPARE_WITH_TIMEOUT(searchSpy.count(), 1, 5000);
    QCOMPARE(searchSpy.first().at(0).toString(), QStringLiteral("boards of canada"));
    QCOMPARE(searchSpy.first().at(1).toString(), QStringLiteral("apple"));
    QTRY_COMPARE_WITH_TIMEOUT(playlistSpy.count(), 1, 5000);
    QCOMPARE(playlistSpy.first().at(0).toString(), QStringLiteral("LM"));
    QTRY_COMPARE_WITH_TIMEOUT(appleWebSpy.count(), 1, 5000);
    QCOMPARE(appleWebSpy.first().at(0).toString(), QStringLiteral("music.apple.com/gb/album/x/1"));
}

// The amp-api album resource: track list under relationships.tracks, with the
// album's own identity filling what individual songs omit.
void HuruwaveTests::parsesAmpApiAlbumPayload()
{
    auto song = [](const QString &id, const QString &title, qint64 milliseconds,
                   const QString &previewUrl) {
        QJsonObject attributes{
            {QStringLiteral("name"), title},
            {QStringLiteral("artistName"), QStringLiteral("Boards of Canada")},
            {QStringLiteral("albumName"), QStringLiteral("Music Has the Right to Children")},
            {QStringLiteral("durationInMillis"), static_cast<double>(milliseconds)},
            {QStringLiteral("artwork"),
             QJsonObject{{QStringLiteral("url"),
                          QStringLiteral("https://is1-ssl.mzstatic.com/image/thumb/Music/abc/"
                                         "cover.jpg/{w}x{h}bb.jpg")}}},
            {QStringLiteral("url"), QStringLiteral("https://music.apple.com/gb/song/x/") + id}};
        if (!previewUrl.isEmpty()) {
            attributes.insert(QStringLiteral("previews"),
                              QJsonArray{QJsonObject{{QStringLiteral("url"), previewUrl}}});
        }
        return QJsonObject{{QStringLiteral("id"), id},
                           {QStringLiteral("type"), QStringLiteral("songs")},
                           {QStringLiteral("attributes"), attributes}};
    };

    const QJsonObject album{
        {QStringLiteral("id"), QStringLiteral("281116024")},
        {QStringLiteral("type"), QStringLiteral("albums")},
        {QStringLiteral("attributes"),
         QJsonObject{{QStringLiteral("name"), QStringLiteral("Music Has the Right to Children")},
                     {QStringLiteral("artistName"), QStringLiteral("Boards of Canada")},
                     {QStringLiteral("artwork"),
                      QJsonObject{{QStringLiteral("url"),
                                   QStringLiteral("https://is1-ssl.mzstatic.com/image/thumb/Music/abc/"
                                                  "cover.jpg/{w}x{h}bb.jpg")}}}}},
        {QStringLiteral("relationships"),
         QJsonObject{{QStringLiteral("tracks"),
                      QJsonObject{{QStringLiteral("data"),
                                   QJsonArray{song(QStringLiteral("1"), QStringLiteral("Olson"),
                                                   3725000,
                                                   QStringLiteral("https://audio.test/olson.m4a")),
                                              song(QStringLiteral("2"), QStringLiteral("Roygbiv"),
                                                   152000, QString())}}}}}}};
    const QJsonObject payload{{QStringLiteral("data"), QJsonArray{album}}};

    const QVariantList tracks =
        AppleMusic::parseAlbum(QJsonDocument(payload).toJson(QJsonDocument::Compact));
    QCOMPARE(tracks.size(), 2);

    const QVariantMap first = tracks.at(0).toMap();
    QCOMPARE(first.value(QStringLiteral("title")).toString(), QStringLiteral("Olson"));
    QCOMPARE(first.value(QStringLiteral("album")).toString(),
             QStringLiteral("Music Has the Right to Children"));
    QCOMPARE(first.value(QStringLiteral("albumId")).toString(), QStringLiteral("281116024"));
    QCOMPARE(first.value(QStringLiteral("duration")).toString(), QStringLiteral("1:02:05"));
    QCOMPARE(first.value(QStringLiteral("playable")).toBool(), true);
    QVERIFY(first.value(QStringLiteral("thumbnail")).toString().endsWith(
        QStringLiteral("900x900bb.jpg")));

    QCOMPARE(tracks.at(1).toMap().value(QStringLiteral("playable")).toBool(), false);

    QVERIFY(AppleMusic::parseAlbum(QByteArrayLiteral("not json")).isEmpty());
    QVERIFY(AppleMusic::parseAlbum(QByteArrayLiteral("{}")).isEmpty());
    QVERIFY(AppleMusic::parseAlbum(QByteArrayLiteral("{\"data\":[]}")).isEmpty());
}

// One hour-plus duration through every provider's formatter. Apple's copy
// lacked the hours branch and rendered "62:05" for a 1h2m track.
void HuruwaveTests::formatsLongDurations()
{
    const QJsonObject scTrack{
        {QStringLiteral("kind"), QStringLiteral("track")},
        {QStringLiteral("id"), 7},
        {QStringLiteral("title"), QStringLiteral("Long")},
        {QStringLiteral("duration"), 3725000},
        {QStringLiteral("permalink_url"), QStringLiteral("https://soundcloud.com/x/long")},
        {QStringLiteral("streamable"), true},
        {QStringLiteral("user"), QJsonObject{{QStringLiteral("username"), QStringLiteral("X")}}}};
    const QJsonObject scPayload{{QStringLiteral("collection"), QJsonArray{scTrack}}};
    const QVariantList sc =
        SoundCloud::parseSearch(QJsonDocument(scPayload).toJson(QJsonDocument::Compact));
    QCOMPARE(sc.size(), 1);
    QCOMPARE(sc.at(0).toMap().value(QStringLiteral("duration")).toString(),
             QStringLiteral("1:02:05"));

    const QJsonObject itunesTrack{
        {QStringLiteral("trackName"), QStringLiteral("Long")},
        {QStringLiteral("trackId"), 9},
        {QStringLiteral("trackTimeMillis"), 3725000},
        {QStringLiteral("previewUrl"), QStringLiteral("https://audio.test/long.m4a")}};
    const QJsonObject itunesPayload{{QStringLiteral("results"), QJsonArray{itunesTrack}}};
    const QVariantList apple =
        AppleMusic::parseResults(QJsonDocument(itunesPayload).toJson(QJsonDocument::Compact));
    QCOMPARE(apple.size(), 1);
    QCOMPARE(apple.at(0).toMap().value(QStringLiteral("duration")).toString(),
             QStringLiteral("1:02:05"));

    QCOMPARE(YtMusic::formatDuration(QStringLiteral("3725")), QStringLiteral("1:02:05"));
}

QTEST_MAIN(HuruwaveTests)
#include "huruwave_tests.moc"
