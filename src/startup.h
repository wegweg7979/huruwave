#pragma once

#include <QObject>
#include <QString>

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
    QString appleWeb() const { return m_appleWeb; }
    bool appleWebAvailable() const { return m_appleWebAvailable; }
    QString appleWebCdm() const { return m_appleWebCdm; }

    void configure(const QString &query, const QString &provider, const QString &playlist,
                   const QString &url, const QString &appleWeb, bool appleWebAvailable,
                   const QString &appleWebCdm);

    // Anything but the three known provider names becomes "ytmusic", which is
    // what the window's provider row assumes.
    static QString normaliseProvider(const QString &name);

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
};
