#include "singleinstance.h"

#include <QCoreApplication>
#include <QDebug>
#include <QDir>
#include <QStandardPaths>

#include <unistd.h>

namespace {

// The lines a second instance writes, tab-separated, one request per line:
//
//   raise
//   urls\t<url>\t<url>…
//   search\t<query>\t<provider>        (provider may be empty)
//   playlist\t<id>
//   appleweb\t<url>
//
// "raise" alone is the historic message; an older instance receiving the new
// lines simply raises (its handler only ever looked for the word). URLs and
// queries cannot contain tabs/newlines in practice — they arrive as argv.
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

bool SingleInstance::listen(const QByteArray &forwardPayload)
{
    m_forwardPayload = forwardPayload;

    if (m_path.isEmpty())
        return true;  // nothing to coordinate; better than refusing to start

    if (m_server.listen(m_path))
        return true;

    // Either a live instance owns the name (nothing to do but hand over) or the
    // file is left over from a kill. Only the second case may be cleaned up.
    if (requestRaise(m_path, m_forwardPayload))
        return false;

    QLocalServer::removeServer(m_path);
    return m_server.listen(m_path);
}

bool SingleInstance::requestRaise(const QString &socketPath, const QByteArray &payload)
{
    const QString path = socketPath.isEmpty() ? defaultPath() : socketPath;
    QLocalSocket socket;
    socket.connectToServer(path);
    if (!socket.waitForConnected(300))
        return false;
    QByteArray message = payload.isEmpty() ? kRaiseMessage : payload;
    if (!message.endsWith('\n'))
        message.append('\n');
    socket.write(message);
    socket.flush();
    socket.waitForBytesWritten(300);
    socket.disconnectFromServer();
    return true;
}

void SingleInstance::handleConnection()
{
    while (QLocalSocket *socket = m_server.nextPendingConnection()) {
        connect(socket, &QLocalSocket::disconnected, socket, &QLocalSocket::deleteLater);
        // Read the whole payload before closing (keeps the writer's flush from
        // failing), then dispatch it line by line.
        connect(socket, &QLocalSocket::readyRead, socket, [this, socket] {
            dispatchPayload(socket->readAll());
            socket->disconnectFromServer();
        });
    }
}

void SingleInstance::dispatchPayload(const QByteArray &payload)
{
    emit raiseRequested();

    const QStringList lines = QString::fromUtf8(payload).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    for (const QString &line : lines) {
        const QStringList fields = line.split(QLatin1Char('\t'));
        const QString verb = fields.value(0);
        if (verb == QLatin1String("urls")) {
            QStringList urls;
            for (int i = 1; i < fields.size(); ++i) {
                if (!fields.at(i).isEmpty())
                    urls.append(fields.at(i));
            }
            if (!urls.isEmpty())
                emit urlsRequested(urls);
        } else if (verb == QLatin1String("search") && fields.size() >= 2) {
            // The sender omits the provider field entirely when none was given,
            // so: two fields = bare query; three or more = query… + provider
            // last (a query containing a tab still round-trips).
            const bool hasProvider = fields.size() >= 3;
            const QString provider = hasProvider ? fields.last() : QString();
            const int queryFields = hasProvider ? fields.size() - 2 : fields.size() - 1;
            const QString query = fields.mid(1, queryFields).join(QLatin1Char('\t'));
            emit searchRequested(query, provider);
        } else if (verb == QLatin1String("playlist") && fields.size() >= 2) {
            emit playlistRequested(fields.at(1));
        } else if (verb == QLatin1String("appleweb") && fields.size() >= 2) {
            emit appleWebRequested(fields.mid(1).join(QLatin1Char('\t')));
        }
        // "raise" and anything unknown: raising the window (above) is the
        // whole of the request, which is also what an old instance does with
        // payloads it does not understand.
    }
}
