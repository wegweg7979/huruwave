#pragma once

#include <QObject>
#include <QString>
#include <QStringList>

// What the command line decided, handed to the window.
//
// This used to be a pile of root context properties, and a context property is
// invisible to qmllint and to the QML compiler: a typo in its name compiles,
// binds to undefined, and the pane that depended on it just renders empty. A
// registered singleton is type-checked, so every value here is a real property
// with a real type.
//
// Everything is CONSTANT and filled in by main() before the engine loads: the
// window reads them once, in Component.onCompleted, exactly as before.
class Startup : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString query READ query CONSTANT)
    Q_PROPERTY(QString provider READ provider CONSTANT)
    Q_PROPERTY(QString playlist READ playlist CONSTANT)
    Q_PROPERTY(QString url READ url CONSTANT)
    // Every playable positional (files dropped via the desktop entry, several
    // files on the command line), in order. `url` stays as the first of them.
    Q_PROPERTY(QStringList urls READ urls CONSTANT)
    Q_PROPERTY(QString appleWeb READ appleWeb CONSTANT)
    // True only when this build has QtWebEngine AND a Widevine CDM was found on
    // the machine, so the window never offers a surface that cannot play.
    Q_PROPERTY(bool appleWebAvailable READ appleWebAvailable CONSTANT)
    Q_PROPERTY(QString appleWebCdm READ appleWebCdm CONSTANT)

public:
    explicit Startup(QObject *parent = nullptr);

    QString query() const { return m_query; }
    QString provider() const { return m_provider; }
    QString playlist() const { return m_playlist; }
    QString url() const { return m_url; }
    QStringList urls() const { return m_urls; }
    QString appleWeb() const { return m_appleWeb; }
    bool appleWebAvailable() const { return m_appleWebAvailable; }
    QString appleWebCdm() const { return m_appleWebCdm; }

    void configure(const QString &query, const QString &provider, const QString &playlist,
                   const QString &url, const QString &appleWeb, bool appleWebAvailable,
                   const QString &appleWebCdm, const QStringList &urls = {});

    // A second launch's payload, re-emitted for the window (main.cpp wires
    // SingleInstance to these). Typed signals on a registered singleton are
    // what QML Connections can see; invoking QML functions by name from C++
    // would be stringly-typed and silent on failure.
    void dispatchRemoteUrls(const QStringList &urls) { emit remoteUrlsRequested(urls); }
    void dispatchRemoteSearch(const QString &query, const QString &provider)
    {
        emit remoteSearchRequested(query, provider);
    }
    void dispatchRemotePlaylist(const QString &playlistId) { emit remotePlaylistRequested(playlistId); }
    void dispatchRemoteAppleWeb(const QString &url) { emit remoteAppleWebRequested(url); }

    // Anything but the three known provider names becomes "ytmusic", which is
    // what the window's provider row assumes.
    static QString normaliseProvider(const QString &name);

signals:
    void remoteUrlsRequested(const QStringList &urls);
    void remoteSearchRequested(const QString &query, const QString &provider);
    void remotePlaylistRequested(const QString &playlistId);
    void remoteAppleWebRequested(const QString &url);

private:
    QString m_query;
    // Empty until the command line says otherwise: the window reads it as "no
    // provider was asked for" and falls back to the one State remembered.
    QString m_provider;
    QString m_playlist;
    QString m_url;
    QString m_appleWeb;
    bool m_appleWebAvailable = false;
    QString m_appleWebCdm;
    QStringList m_urls;
};
