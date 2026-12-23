// huruwave — an Omarchy-native music player: YouTube Music, Apple Music catalog
// lookups, SoundCloud and the local library, in one window that follows the
// desktop theme.

#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QDebug>
#include <QFileInfo>
#include <QGuiApplication>
#include <QIcon>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickWindow>
#include <QtQml/qqml.h>
#include <QTimer>
#include <QWindow>

#include <functional>

#include "applemusic.h"
#include "applesession.h"
#include "milkdrop.h"
#include "milkdropitem.h"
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

#ifdef HURUWAVE_APPLE_WEB
#include <QWebEngineCookieStore>
#include <QWebEngineProfile>
#include <QtWebEngineQuick/QQuickWebEngineProfile>
#include <QtWebEngineQuick/QtWebEngineQuick>
#endif

namespace {

#ifdef HURUWAVE_APPLE_WEB

// The DRM surface's web profile, built here rather than in the QML file: the surface
// BORROWS the user's Apple session, and injecting cookies needs QtWebEngine's C++
// cookie store — which QML does not expose. The profile is handed to the QML view as
// a context property (AppleWeb.qml's `profile:`), created before any view exists.
//
// Apple answers QtWebEngine's own user agent with an "unsupported browser" page, so
// a Chrome string goes out — with the engine's own Chromium major, because a UA that
// disagrees with the client hints (UA says 124, hints say 140) is exactly the kind of
// inconsistency a web player mishandles.
QQuickWebEngineProfile *makeAppleSurfaceProfile(QObject *parent)
{
    auto *profile = new QQuickWebEngineProfile(QStringLiteral("huruwave-apple"), parent);
    profile->setPersistentCookiesPolicy(QQuickWebEngineProfile::ForcePersistentCookies);
    profile->setHttpUserAgent(
        QStringLiteral("Mozilla/5.0 (X11; Linux x86_64) AppleWebKit/537.36 (KHTML, like Gecko) "
                       "Chrome/140.0.0.0 Safari/537.36"));
    return profile;
}

#endif

// Headless run, so the whole path (credentials, request, parsing) can be driven
// from a shell and checked by an agent -- the pattern Omarchy's own apps use.
// Exits 0 or 1 with the error on stderr. The provider is a template because both
// catalogs expose the same two signals, and the action is passed in so one
// function serves a search and a playlist load.
template <typename Provider>
int runHeadless(Provider &provider, const std::function<void(Provider &)> &launch, bool asJson)
{
    int exitCode = 1;
    QObject::connect(&provider, &Provider::tracksReady, &provider,
                     [&](const QVariantList &tracks) {
                         if (asJson) {
                             QJsonArray array;
                             for (const QVariant &entry : tracks)
                                 array.append(QJsonObject::fromVariantMap(entry.toMap()));
                             QTextStream(stdout) << QJsonDocument(array).toJson(QJsonDocument::Compact) << Qt::endl;
                         } else {
                             for (const QVariant &entry : tracks) {
                                 const QVariantMap map = entry.toMap();
                                 QTextStream(stdout)
                                     << map.value(QStringLiteral("title")).toString() << " | "
                                     << map.value(QStringLiteral("artist")).toString() << " | "
                                     << map.value(QStringLiteral("duration")).toString() << " | "
                                     << map.value(QStringLiteral("url")).toString() << Qt::endl;
                             }
                         }
                         exitCode = 0;
                         QCoreApplication::quit();
                     });
    QObject::connect(&provider, &Provider::failed, &provider, [&](const QString &message) {
        QTextStream(stderr) << "error: " << message << Qt::endl;
        exitCode = 1;
        QCoreApplication::quit();
    });

    // Ask once the event loop is running, so the reply has somewhere to reply to.
    QTimer::singleShot(0, &provider, [&provider, &launch] { launch(provider); });
    // A headless run is driven from scripts/agents; a provider that never
    // answers (stalled crawl, hung connection past its transfer timeouts)
    // must fail in bounded time, not hang the caller forever.
    QTimer::singleShot(60000, &provider, [&exitCode] {
        QTextStream(stderr) << "error: search timed out after 60 s" << Qt::endl;
        exitCode = 1;
        QCoreApplication::quit();
    });
    QCoreApplication::exec();
    return exitCode;
}

// Flags that cannot put a window on anybody's screen: the ones answered before
// the QML engine exists (--version/--help/--cookies-status/--widevine-status),
// the explicitly offscreen renderer (--shot), and --no-window. Only these get
// the offscreen platform fallback below; a plain launch with no display is a
// real error and should keep failing loudly.
bool avoidsDisplay(int argc, char *argv[])
{
    bool headless = false;
    bool noWindow = false;
    for (int i = 1; i < argc; ++i) {
        const QLatin1String arg(argv[i]);
        if (arg == QLatin1String("--version") || arg == QLatin1String("-v")
            || arg == QLatin1String("--help") || arg == QLatin1String("-h")
            || arg == QLatin1String("--cookies-status")
            || arg == QLatin1String("--widevine-status") || arg == QLatin1String("--shot"))
            headless = true;
        else if (arg == QLatin1String("--no-window"))
            noWindow = true;
    }
    return headless || noWindow;
}

}  // namespace

int main(int argc, char *argv[])
{
    // Whether this build carries the DRM surface at all. A build without it is a
    // perfectly good player — it just points at the browser for full Apple tracks
    // instead of opening them in-window.
#ifdef HURUWAVE_APPLE_WEB
    constexpr bool builtWithAppleWeb = true;
#else
    constexpr bool builtWithAppleWeb = false;
#endif

    // The Widevine CDM is looked for HERE, before anything is constructed: Qt
    // WebEngine reads --widevine-path out of QTWEBENGINE_CHROMIUM_FLAGS when it
    // initialises, which is earlier than the command line is parsed (and earlier
    // than the window exists). The result is kept for --widevine-status and for
    // the "can this machine play full tracks" answer the QML asks for.
    const Widevine::Cdm widevine = Widevine::find();

    // The Apple session this machine's browser has (bin/apple-session writes it).
    // Read here, once: --widevine-status reports it, and the surface's profile is
    // given its cookies. A missing jar is not an error — the surface then shows
    // Apple's page unsigned, which is how this behaved before any of it existed.
    const AppleSession::Jar appleSession = AppleSession::readNetscapeFile(AppleSession::defaultPath());

#ifdef HURUWAVE_APPLE_WEB
    if (widevine.isValid()) {
        const QString flag = QStringLiteral("--widevine-path=%1").arg(widevine.path);
        QString flags = qEnvironmentVariable("QTWEBENGINE_CHROMIUM_FLAGS");
        // Append rather than overwrite: the variable is a documented user knob, and
        // a user who set it (or who already passed widevine-path) takes it.
        if (!flags.contains(QStringLiteral("widevine-path"))) {
            if (!flags.isEmpty())
                flags += QLatin1Char(' ');
            flags += flag;
            qputenv("QTWEBENGINE_CHROMIUM_FLAGS", flags.toUtf8());
        }
    }
    // Both must happen before the QGuiApplication exists, per Qt WebEngine's own
    // requirements: one shared OpenGL context, and the Quick initialisation.
    QCoreApplication::setAttribute(Qt::AA_ShareOpenGLContexts);
    QtWebEngineQuick::initialize();
#endif

    // Qt aborts on a platform plugin it cannot initialise — qFatal, so SIGABRT
    // with nothing on stdout or stderr and a coredump per run (the reason only
    // shows up in the journal). QGuiApplication is constructed before the command
    // line is parsed, so `huruwave --version` and every status/headless flag died
    // that way over ssh, from cron, or in an agent's shell, before it could print
    // a byte. Pick the offscreen platform for exactly those flags, and only when
    // the environment has no platform of its own to offer.
    if (avoidsDisplay(argc, argv) && qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM")
        && qEnvironmentVariableIsEmpty("WAYLAND_DISPLAY") && qEnvironmentVariableIsEmpty("DISPLAY"))
        qputenv("QT_QPA_PLATFORM", "offscreen");

    QGuiApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("huruwave"));
    app.setApplicationDisplayName(QStringLiteral("huruwave"));
    app.setApplicationVersion(QStringLiteral(HURUWAVE_VERSION));
    app.setOrganizationName(QStringLiteral("hurunagus"));

    // Ties the Wayland app_id to huruwave.desktop so the compositor and the
    // launcher find the right icon and window rules.
    app.setDesktopFileName(QStringLiteral("huruwave"));
    app.setWindowIcon(QIcon::fromTheme(QStringLiteral("huruwave")));

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("An Omarchy-native music player."));
    parser.addHelpOption();
    parser.addVersionOption();
    QCommandLineOption searchOption({QStringLiteral("s"), QStringLiteral("search")},
                                   QStringLiteral("search and print the results"), QStringLiteral("query"));
    QCommandLineOption providerOption(QStringLiteral("provider"),
                                      QStringLiteral("which catalog to search: ytmusic (default), "
                                                     "apple or soundcloud"),
                                      QStringLiteral("name"), QStringLiteral("ytmusic"));
    QCommandLineOption playlistOption(QStringLiteral("playlist"),
                                      QStringLiteral("load one of your playlists by id "
                                                     "(LM = Liked Music, WL = Watch Later)"),
                                      QStringLiteral("id"));
    parser.addOption(playlistOption);
    QCommandLineOption jsonOption(QStringLiteral("json"), QStringLiteral("with --search: print JSON"));
    QCommandLineOption cookiesStatusOption(
        QStringLiteral("cookies-status"),
        QStringLiteral("print which cookie source was found and what it can do, then exit "
                       "(0 when a usable cookie source was found)"));
    parser.addOption(cookiesStatusOption);
    QCommandLineOption widevineStatusOption(
        QStringLiteral("widevine-status"),
        QStringLiteral("print whether this build can play DRM (Apple Music) full tracks in-window "
                       "and which Widevine CDM it found, then exit (0 when it can)"));
    parser.addOption(widevineStatusOption);
    QCommandLineOption appleWebOption(
        QStringLiteral("apple-web"),
        QStringLiteral("open the Apple Music DRM surface on this URL at startup (a music.apple.com "
                       "track, album or playlist URL)"),
        QStringLiteral("url"));
    parser.addOption(appleWebOption);
    // --milkdrop: open the visualizer window at startup. It exists because the
    // visualizer is a SECOND window, and a second window cannot be exercised by
    // --shot (which renders the main one): this is the flag that lets it be
    // rendered and inspected without a key press.
    QCommandLineOption milkdropOption(QStringLiteral("milkdrop"),
                                      QStringLiteral("open the Milkdrop visualizer window at startup"));
    parser.addOption(milkdropOption);
    QCommandLineOption noWindowOption(QStringLiteral("no-window"),
                                      QStringLiteral("with --search: do not open the window"));
    // --shot: render the real window offscreen to a PNG and exit. It exists so a
    // layout can be checked without putting a window on somebody's screen -- the
    // header that lost its status line was only ever visible by looking at it.
    QCommandLineOption shotOption(QStringLiteral("shot"),
                                  QStringLiteral("render the window to a PNG and exit "
                                                 "(renders offscreen when there is no display)"),
                                  QStringLiteral("file"));
    QCommandLineOption shotSizeOption(QStringLiteral("shot-size"),
                                      QStringLiteral("with --shot: WIDTHxHEIGHT (default 1180x720)"),
                                      QStringLiteral("size"), QStringLiteral("1180x720"));
    QCommandLineOption shotDelayOption(QStringLiteral("shot-delay"),
                                       QStringLiteral("with --shot: wait this many ms before the grab "
                                                      "so a --search can answer (default 1500)"),
                                       QStringLiteral("ms"), QStringLiteral("1500"));
    parser.addOption(shotOption);
    parser.addOption(shotSizeOption);
    parser.addOption(shotDelayOption);
    parser.addOption(searchOption);
    parser.addOption(providerOption);
    parser.addOption(jsonOption);
    parser.addOption(noWindowOption);
    parser.addPositionalArgument(QStringLiteral("path"),
                                 QStringLiteral("a file or URL to play, or a URL to queue"));
    parser.process(app);

    YtMusic provider;
    AppleMusic apple;
    // The session this machine's browser already has picks the storefront and
    // travels with catalog calls; without one the provider is unchanged.
    apple.useSession(appleSession);
    SoundCloud soundcloud;

    // The cookie source is decided once — by the YtMusic provider at
    // construction, and reused here for mpv (which plays the YouTube Music URLs
    // itself through yt-dlp). The old code resolved it a second time here,
    // re-reading the config, the cookie file and the Firefox profiles for the
    // same answer the provider already had. --cookies-status resolves fresh
    // below, since it is a question about the machine, not about this process.
    QString kind = provider.cookieKind();
    QString source = provider.cookieSource();

    if (parser.isSet(cookiesStatusOption)) {
        kind.clear();
        source = YtMusic::resolveCookieSource(&kind);
        const QString status = YtMusic::describeCookieSource(source, kind);
        QTextStream(stdout) << "source: " << (source.isEmpty() ? QStringLiteral("(none)") : source)
                            << Qt::endl
                            << "kind:   " << (kind.isEmpty() ? QStringLiteral("(none)") : kind)
                            << Qt::endl
                            << "status: " << status << Qt::endl;
        // 0 when the app will actually send credentials: a cookies file holding a
        // real session, or a browser store yt-dlp can read. A session-less file is
        // a 1 even though it exists, because account views fail with it.
        const bool usable = status.startsWith(QStringLiteral("signed in"))
                            || kind == QStringLiteral("browser");
        if (kind == QStringLiteral("browser"))
            QTextStream(stdout) << "note:   a browser store is chosen; verify it live with "
                                   "`huruwave --playlist LM --no-window`" << Qt::endl;
        return usable ? 0 : 1;
    }

    // The DRM surface's own status, in the same shape as --cookies-status: what
    // this build can do, and what it would use to do it.
    if (parser.isSet(widevineStatusOption)) {
        const bool ready = builtWithAppleWeb && widevine.isValid();
        QTextStream(stdout)
            << "apple-web: " << (builtWithAppleWeb ? QStringLiteral("built in (QtWebEngine)")
                                                   : QStringLiteral("NOT built in (HURUWAVE_APPLE_WEB=OFF)"))
            << Qt::endl
            << "widevine:  " << Widevine::describe(widevine) << Qt::endl
            << "cdm-path:  "
            << (widevine.isValid() ? widevine.path : QStringLiteral("(none)")) << Qt::endl
            << "cdm-from:  "
            << (widevine.isValid() ? widevine.origin : QStringLiteral("(none)")) << Qt::endl
            << "apple-ssn: " << AppleSession::describe(appleSession) << Qt::endl
            << "status:    "
            << (ready ? QStringLiteral("full Apple Music tracks can play in-window (F)")
                      : (builtWithAppleWeb
                             ? QStringLiteral("no CDM on this machine — full tracks open in the browser")
                             : QStringLiteral("this build has no DRM surface — full tracks open in the browser")))
            << Qt::endl;
        return ready ? 0 : 1;
    }

    const QString query = parser.value(searchOption).trimmed();
    const QString playlist = parser.value(playlistOption).trimmed();
    const QString providerName = Startup::normaliseProvider(parser.value(providerOption));
    // Only an explicit --provider overrides the provider remembered in State; the
    // option's own default ("ytmusic") must not.
    const bool providerGiven = parser.isSet(providerOption);
    const bool asJson = parser.isSet(jsonOption);

    // ---- headless: no Player, no window, no socket ------------------------
    // These used to construct Player before returning, so a headless search started
    // mpv and removed ${XDG_RUNTIME_DIR}/huruwave-mpv.sock -- the socket of the
    // instance the user was actually listening in.
    if (!query.isEmpty() && parser.isSet(noWindowOption)) {
        const QString wanted = query;
        if (providerName == QStringLiteral("soundcloud"))
            return runHeadless<SoundCloud>(soundcloud, [wanted](SoundCloud &p) { p.search(wanted); }, asJson);
        return providerName == QStringLiteral("apple")
                   ? runHeadless<AppleMusic>(apple, [wanted](AppleMusic &p) { p.search(wanted); }, asJson)
                   : runHeadless<YtMusic>(provider, [wanted](YtMusic &p) { p.search(wanted); }, asJson);
    }
    if (!playlist.isEmpty() && parser.isSet(noWindowOption)) {
        // Loading a playlist is the one thing here that needs the session cookies,
        // so it doubles as the check that the account actually works.
        const QString wanted = playlist;
        return runHeadless<YtMusic>(provider, [wanted](YtMusic &p) { p.loadPlaylist(wanted); }, asJson);
    }

    // ---- one window, one engine -------------------------------------------
    // A second launch is not merely untidy: Player::startEngine() removes and
    // recreates the mpv socket on the way in, which pulls it out from under the
    // instance the user is listening in. So a second launch asks the first to come
    // forward and exits before anything is built.
    //
    // `huruwave <file>` (a file manager dropping several, the desktop entry's
    // %U) plays straight away, which makes testing and desktop-file launching
    // do the obvious thing. Every playable positional is collected, not just
    // the first (the old code silently dropped the rest), and a positional
    // that is neither a URL nor an existing file says so instead of opening
    // an idle window. Collected here, before the single-instance check, so a
    // second launch can forward them to the running window.
    const QStringList positional = parser.positionalArguments();
    QStringList playableUrls;
    for (const QString &arg : positional) {
        if (arg.startsWith(QStringLiteral("http"))) {
            playableUrls.append(arg);
        } else if (QFileInfo::exists(arg)) {
            playableUrls.append(QUrl::fromLocalFile(QFileInfo(arg).absoluteFilePath()).toString());
        } else {
            qWarning("huruwave: ignoring %s (not a URL, no such file)", qUtf8Printable(arg));
        }
    }
    const QString playable = playableUrls.value(0);
    const QString appleWebUrl = parser.value(appleWebOption).trimmed();

    // What a losing second launch hands the running window, so that launching
    // with a file/query/playlist while huruwave is already up does that thing
    // instead of merely raising the window and discarding the request (the
    // old behaviour). Wire format: singleinstance.cpp.
    QByteArray forwardPayload = QByteArrayLiteral("raise\n");
    if (!playableUrls.isEmpty()) {
        forwardPayload.append("urls\t");
        forwardPayload.append(playableUrls.join(QLatin1Char('\t')).toUtf8());
        forwardPayload.append("\n");
    }
    if (!query.isEmpty()) {
        forwardPayload.append("search\t");
        forwardPayload.append(query.toUtf8());
        if (providerGiven) {
            forwardPayload.append("\t");
            forwardPayload.append(providerName.toUtf8());
        }
        forwardPayload.append("\n");
    }
    if (!playlist.isEmpty()) {
        forwardPayload.append("playlist\t");
        forwardPayload.append(playlist.toUtf8());
        forwardPayload.append("\n");
    }
    if (!appleWebUrl.isEmpty()) {
        forwardPayload.append("appleweb\t");
        forwardPayload.append(appleWebUrl.toUtf8());
        forwardPayload.append("\n");
    }

    SingleInstance instance;
    if (!instance.listen(forwardPayload)) {
        qInfo("huruwave: already running — asked the window to come forward");
        return 0;
    }

    Theme theme;
    Player player;
    Visualizer visualizer;
    Milkdrop milkdrop;
    State state;
    Startup startup;
    Mpris mpris;

    if (kind == QStringLiteral("file"))
        player.setCookieSource(source, {});
    else
        player.setCookieSource({}, source);

    // The volume the user left is set before the engine starts, so mpv launches
    // at it (--volume) and the transport readout agrees from the first frame.
    // Cookie source + volume first, engine second: begin() is the one explicit
    // start, replacing the old launch-then-kill-then-relaunch startup.
    player.setVolume(state.volume());
    player.begin();

    // The command line's decisions, handed to the window as one typed singleton
    // instead of six context properties. The CDM line distinguishes "no CDM
    // on this machine" from "this build has no surface at all", which
    // Widevine::describe alone cannot say.
    const QString appleWebCdmText =
        builtWithAppleWeb ? Widevine::describe(widevine)
                          : QStringLiteral("this build has no Apple DRM surface "
                                           "(HURUWAVE_APPLE_WEB=OFF) — full tracks open in your browser");
    startup.configure(query, providerGiven ? providerName : QString(), playlist,
                      playable, appleWebUrl,
                      builtWithAppleWeb && widevine.isValid(),
                      appleWebCdmText, playableUrls);

    QQmlApplicationEngine engine;

    // QML failures are otherwise silent in some environments (no console, no
    // journal), and a window that does not load looks exactly like a crash.
    QObject::connect(&engine, &QQmlApplicationEngine::warnings, &app,
                     [](const QList<QQmlError> &warnings) {
                         for (const QQmlError &warning : warnings)
                             QTextStream(stderr) << "qml: " << warning.toString() << Qt::endl;
                     });

#ifdef HURUWAVE_APPLE_WEB
    // The surface's profile and its borrowed session, both before any view exists.
    // QtWebEngine's cookie store takes the cookies and encrypts them itself on the
    // way to disk, so nothing here handles the keyring.
    QQuickWebEngineProfile *appleProfile = makeAppleSurfaceProfile(&app);
    for (const QNetworkCookie &cookie : appleSession.cookies)
        appleProfile->cookieStore()->setCookie(cookie);
    engine.rootContext()->setContextProperty(QStringLiteral("appleProfile"), appleProfile);
#endif

    // Registered singletons, not context properties. A context property is
    // invisible to qmllint and to the QML compiler: a typo in `Theme.muted`
    // compiles, binds to undefined, and the pane that used it renders empty. qmllint
    // reported 217 "unqualified access" warnings before this.
    qmlRegisterSingletonInstance("huruwave", 1, 0, "Theme", &theme);
    qmlRegisterSingletonInstance("huruwave", 1, 0, "Player", &player);
    qmlRegisterSingletonInstance("huruwave", 1, 0, "YtMusic", &provider);
    qmlRegisterSingletonInstance("huruwave", 1, 0, "AppleMusic", &apple);
    qmlRegisterSingletonInstance("huruwave", 1, 0, "SoundCloud", &soundcloud);
    qmlRegisterSingletonInstance("huruwave", 1, 0, "Visualizer", &visualizer);
    qmlRegisterSingletonInstance("huruwave", 1, 0, "Milkdrop", &milkdrop);
    // The visualizer surface is a QML item, not a widget: the window decides
    // where it goes, and the same item can become a pane later.
    qmlRegisterType<MilkdropItem>("huruwave", 1, 0, "MilkdropItem");
    qmlRegisterSingletonInstance("huruwave", 1, 0, "State", &state);
    qmlRegisterSingletonInstance("huruwave", 1, 0, "Startup", &startup);
    qmlRegisterSingletonInstance("huruwave", 1, 0, "Mpris", &mpris);

    // The analyser listens to the OUTPUT device, so it runs only while something
    // is playing: pausing keeps it alive (real silence is a flat line, which is
    // honest and avoids respawning a process every pause), and it stops when the
    // engine goes idle and with the app. A music player that keeps an FFT running
    // behind an idle window is just burning battery.
    //
    // That decision lives in QML, because mpv is no longer the only engine that can
    // make sound — but the analyser only follows audio the user can SEE: the DRM
    // surface covers the whole window while it is open, so the bars (and cava with
    // them) have nothing to show then and Main.qml turns them off. See Main.qml's
    // `audioActive`.

    if (!playable.isEmpty())
        player.play(playable);

    // --milkdrop opens the visualizer before the event loop starts, so the window
    // exists on the first frame. Refused with the reason on stdout when the build
    // or the machine cannot draw it, rather than opening an empty black window.
    if (parser.isSet(milkdropOption)) {
        if (milkdrop.available()) {
            milkdrop.setOpen(true);
        } else {
            QTextStream(stdout) << "milkdrop: " << milkdrop.status() << Qt::endl;
        }
    }

    // A second launch's payload lands here, forwarded through Startup's typed
    // signals to QML Connections (no stringly-typed invokeMethod).
    QObject::connect(&instance, &SingleInstance::urlsRequested, &startup,
                     [&startup](const QStringList &urls) { startup.dispatchRemoteUrls(urls); });
    QObject::connect(&instance, &SingleInstance::searchRequested, &startup,
                     [&startup](const QString &query, const QString &provider) {
                         startup.dispatchRemoteSearch(query, provider);
                     });
    QObject::connect(&instance, &SingleInstance::playlistRequested, &startup,
                     [&startup](const QString &playlistId) {
                         startup.dispatchRemotePlaylist(playlistId);
                     });
    QObject::connect(&instance, &SingleInstance::appleWebRequested, &startup,
                     [&startup](const QString &url) { startup.dispatchRemoteAppleWeb(url); });

    // A second launch's request lands here, on whichever instance owns the name.
    QObject::connect(&instance, &SingleInstance::raiseRequested, &engine, [&engine] {
        for (QObject *root : engine.rootObjects()) {
            if (auto *window = qobject_cast<QWindow *>(root)) {
                window->show();
                window->raise();
                window->requestActivate();
            }
        }
    });

    // Whatever the window changed is on disk before the process goes away.
    QObject::connect(&app, &QCoreApplication::aboutToQuit, &state, &State::flush);

    // Loaded through the QML module, not by a qrc:/ URL: the module's files are
    // compiled at build time, which is what keeps a stale per-user QML cache from
    // serving the previous build's UI (see the comment in CMakeLists.txt).
    engine.loadFromModule("huruwave", "Main");
    if (engine.rootObjects().isEmpty()) {
        QTextStream(stderr) << "error: the window failed to load (see the QML errors above)\n";
        return 1;
    }

    // --shot: the real window, rendered offscreen. Offscreen windows are never
    // shown on a display, so this is safe to run while somebody is working.
    const QString shotPath = parser.value(shotOption).trimmed();
    if (!shotPath.isEmpty()) {
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        if (!window) {
            QTextStream(stderr) << "error: --shot needs a window\n";
            return 1;
        }
        const QStringList parts = parser.value(shotSizeOption).split(QLatin1Char('x'));
        bool okWidth = false;
        bool okHeight = false;
        const int width = parts.value(0).toInt(&okWidth);
        const int height = parts.value(1).toInt(&okHeight);
        if (okWidth && okHeight && parts.size() == 2)
            window->resize(width, height);
        const int delay = qMax(0, parser.value(shotDelayOption).toInt());
        QTimer::singleShot(delay, window, [window, shotPath, &app] {
            const bool saved = window->grabWindow().save(shotPath);
            QTextStream(saved ? stdout : stderr)
                << (saved ? "" : "error: ") << (saved ? "wrote " : "could not write ") << shotPath
                << " (" << window->width() << "x" << window->height() << ")\n";
            app.quit();
        });
    }

    return app.exec();
}
