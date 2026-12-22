#pragma once

#include <QByteArray>
#include <QLocalServer>
#include <QObject>
#include <QLocalSocket>
#include <QString>
#include <QStringList>

// One window, one engine.
//
// Without this, a second launch is actively harmful rather than merely untidy:
// Player::startEngine() removes and recreates ${XDG_RUNTIME_DIR}/huruwave-mpv.sock
// on the way in, so a second instance unlinks the FIRST one's socket and the
// window the user is listening in can no longer control its own mpv. A headless
// `--search` did the same thing, which is why every test run used to need a
// private runtime dir.
//
// So: a QLocalServer at $XDG_RUNTIME_DIR/huruwave-<uid>.sock. A second instance
// connects, asks the first to raise its window, and exits 0 before it builds a
// Player or a window. A SIGKILLed instance leaves the socket file behind, so a
// refused listen is checked against a refused CONNECT: only a socket nobody
// answers on is removed.
class SingleInstance : public QObject {
    Q_OBJECT

public:
    explicit SingleInstance(const QString &socketPath = {}, QObject *parent = nullptr);
    ~SingleInstance() override;

    // True when this process now owns the name. False means another instance is
    // running (or the socket cannot be created), and the caller should exit.
    // `forwardPayload` is what a losing second launch sends instead of a bare
    // "raise" (see the wire format in singleinstance.cpp), so that
    // `huruwave <file>`, `--search …` or `--apple-web …` aimed at a running
    // instance does what the user asked instead of just raising the window.
    bool listen(const QByteArray &forwardPayload = {});

    // Asks the running instance to raise its window, carrying an optional
    // payload. False when nothing answers, which is how a stale socket file
    // is told apart from a live instance.
    static bool requestRaise(const QString &socketPath = {}, const QByteArray &payload = {});

    static QString defaultPath();

signals:
    // A second launch asked to be brought to the front.
    void raiseRequested();
    // The payload, line by line. URLs are file:// or http(s) strings.
    void urlsRequested(const QStringList &urls);
    void searchRequested(const QString &query, const QString &provider);
    void playlistRequested(const QString &playlistId);
    void appleWebRequested(const QString &url);

private:
    void handleConnection();
    void dispatchPayload(const QByteArray &payload);

    QString m_path;
    QByteArray m_forwardPayload;
    QLocalServer m_server;
};
