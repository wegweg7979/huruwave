#pragma once

#include <QLocalServer>
#include <QObject>
#include <QLocalSocket>
#include <QString>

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
    bool listen();

    // Asks the running instance to raise its window. False when nothing answers,
    // which is how a stale socket file is told apart from a live instance.
    static bool requestRaise(const QString &socketPath = {});

    static QString defaultPath();

signals:
    // A second launch asked to be brought to the front.
    void raiseRequested();

private:
    void handleConnection();

    QString m_path;
    QLocalServer m_server;
};
