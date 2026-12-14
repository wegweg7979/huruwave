#include "singleinstance.h"

#include <QCoreApplication>
#include <QDebug>
#include <QDir>
#include <QStandardPaths>

#include <unistd.h>

namespace {

// The line a second instance writes. Kept as a fixed word so a future request
// ("open this URL") can be added without confusing an older instance.
const QByteArray kRaiseMessage = QByteArrayLiteral("raise\n");

}  // namespace

SingleInstance::SingleInstance(const QString &socketPath, QObject *parent)
    : QObject(parent), m_path(socketPath.isEmpty() ? defaultPath() : socketPath)
{
    connect(&m_server, &QLocalServer::newConnection, this, &SingleInstance::handleConnection);
}

SingleInstance::~SingleInstance()
{
    if (m_server.isListening()) {
        m_server.close();
        // The server's own file is ours to remove: we created it and we still
        // own the name, so this cannot be somebody else's live socket.
        QLocalServer::removeServer(m_path);
    }
}

QString SingleInstance::defaultPath()
{
    const QString runtime = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    // A box with no runtime dir would otherwise put the socket somewhere shared,
    // where a second user could claim the name.
    const QString directory = runtime.isEmpty()
                                  ? QDir::tempPath() + QStringLiteral("/huruwave-%1")
                                        .arg(QCoreApplication::applicationPid())
                                  : runtime;
    return directory + QStringLiteral("/huruwave-%1.sock")
                           .arg(QString::number(::getuid()));
}

bool SingleInstance::listen()
{
    if (m_path.isEmpty())
        return true;  // nothing to coordinate; better than refusing to start

    if (m_server.listen(m_path))
        return true;

    // Either a live instance owns the name (nothing to do but hand over) or the
    // file is left over from a kill. Only the second case may be cleaned up.
    if (requestRaise(m_path))
        return false;

    QLocalServer::removeServer(m_path);
    return m_server.listen(m_path);
}

bool SingleInstance::requestRaise(const QString &socketPath)
{
    const QString path = socketPath.isEmpty() ? defaultPath() : socketPath;
    QLocalSocket socket;
    socket.connectToServer(path);
    if (!socket.waitForConnected(300))
        return false;
    socket.write(kRaiseMessage);
    socket.flush();
    socket.waitForBytesWritten(300);
    socket.disconnectFromServer();
    return true;
}

void SingleInstance::handleConnection()
{
    while (QLocalSocket *socket = m_server.nextPendingConnection()) {
        connect(socket, &QLocalSocket::disconnected, socket, &QLocalSocket::deleteLater);
        // The payload is read (and deliberately not acted on beyond "raise"):
        // reading it before closing keeps the writer's flush from failing.
        connect(socket, &QLocalSocket::readyRead, socket, [this, socket] {
            const QByteArray line = socket->readAll();
            if (line.startsWith(kRaiseMessage.trimmed()))
                emit raiseRequested();
            socket->disconnectFromServer();
        });
    }
}
