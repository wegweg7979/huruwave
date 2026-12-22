#include "appletoken.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QStandardPaths>

#include <fcntl.h>
#include <unistd.h>

namespace {

const char *kWebPlayIssuer = "AMPWebPlay";

// A JWT: three base64url segments, and the player's bundles always start one
// with `eyJ` because the header is `{"typ":...}` or `{"alg":...}`.
const QRegularExpression &jwtPattern()
{
    static const QRegularExpression re(
        QStringLiteral(R"(eyJ[A-Za-z0-9_-]+\.[A-Za-z0-9_-]+\.[A-Za-z0-9_-]+)"));
    return re;
}

bool looksLikeJwt(const QByteArray &token)
{
    return token.startsWith("eyJ") && token.count('.') == 2;
}

QJsonObject jwtPayload(const QByteArray &token)
{
    const int firstDot = token.indexOf('.');
    const int secondDot = token.indexOf('.', firstDot + 1);
    if (firstDot <= 0 || secondDot <= firstDot)
        return {};
    QByteArray payload = token.mid(firstDot + 1, secondDot - firstDot - 1);
    // The payload segment drops its base64 padding; put it back for the decoder.
    while (payload.size() % 4 != 0)
        payload.append('=');
    return QJsonDocument::fromJson(QByteArray::fromBase64(payload, QByteArray::Base64UrlEncoding))
        .object();
}

}  // namespace

QString AppleToken::parseBundlePath(const QByteArray &html)
{
    static const QRegularExpression bundleRe(
        QStringLiteral(R"((?i)/assets/index[~-][A-Za-z0-9_-]+\.js)"));
    QString fallback;
    const QString text = QString::fromUtf8(html);
    auto it = bundleRe.globalMatch(text);
    while (it.hasNext()) {
        const QString path = it.next().captured(0);
        if (path.contains(QStringLiteral("index~")))
            return path;
        if (fallback.isEmpty())
            fallback = path;
    }
    return fallback;
}

QByteArray AppleToken::selectDeveloperToken(const QByteArray &javascript)
{
    QByteArray fallback;
    const QString text = QString::fromLatin1(javascript);
    auto it = jwtPattern().globalMatch(text);
    while (it.hasNext()) {
        const QByteArray token = it.next().captured(0).toLatin1();
        const QJsonObject payload = jwtPayload(token);
        // A JWT without `exp` is one this cache cannot reason about; skip it
        // rather than pin a token that might already be dead.
        if (payload.value(QStringLiteral("exp")).toVariant().toLongLong() <= 0)
            continue;
        if (fallback.isEmpty())
            fallback = token;
        if (payload.value(QStringLiteral("iss")).toString() == QLatin1String(kWebPlayIssuer))
            return token;
    }
    return fallback;
}

qint64 AppleToken::jwtExpiry(const QByteArray &jwt)
{
    const QJsonObject payload = jwtPayload(jwt);
    return payload.value(QStringLiteral("exp")).toVariant().toLongLong();
}

bool AppleToken::fresh(qint64 exp, qint64 now)
{
    return exp > now + kFreshSlackSeconds;
}

qint64 AppleToken::nowSeconds()
{
    return QDateTime::currentSecsSinceEpoch();
}

QString AppleToken::defaultCachePath()
{
    QString dir = QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation);
    if (dir.isEmpty())
        dir = QDir::homePath() + QStringLiteral("/.cache");
    return dir + QStringLiteral("/huruwave/apple-devtoken.json");
}

bool AppleToken::loadCached(const QString &path, qint64 now, Token &out)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return false;
    const QJsonObject root = QJsonDocument::fromJson(file.readAll()).object();
    const QByteArray jwt = root.value(QStringLiteral("token")).toString().toLatin1();
    const qint64 exp = static_cast<qint64>(root.value(QStringLiteral("exp")).toDouble());
    if (!looksLikeJwt(jwt) || !fresh(exp, now))
        return false;
    out.jwt = jwt;
    out.exp = exp;
    return true;
}

bool AppleToken::saveCached(const QString &path, const Token &token)
{
    if (!token.isValid())
        return false;
    QDir().mkpath(QFileInfo(path).absolutePath());

    QJsonObject root;
    root.insert(QStringLiteral("token"), QString::fromLatin1(token.jwt));
    root.insert(QStringLiteral("exp"), static_cast<double>(token.exp));

    // Owner-only from the moment it exists, and atomic: this is a bearer token
    // for an Apple-hosted API, not a preference. QFile::open() creates with
    // umask perms and a chmod afterwards leaves a briefly world-readable
    // window, so create the temp file with POSIX open(O_CREAT, 0600) and
    // rename it over the target (rename is atomic on the same filesystem).
    const QString tempPath = path + QStringLiteral(".tmp") + QString::number(::getpid());
    const int fd = ::open(tempPath.toUtf8().constData(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (fd < 0)
        return false;

    QFile file;
    if (!file.open(fd, QIODevice::WriteOnly)) {
        // On failure QFile may or may not have taken the fd; leaking it on
        // this rare path beats a double-close racing an unrelated fd reuse.
        QFile::remove(tempPath);
        return false;
    }
    const bool written = file.write(QJsonDocument(root).toJson(QJsonDocument::Compact)) > 0;
    file.close();
    if (!written || !QFile::rename(tempPath, path)) {
        QFile::remove(tempPath);
        return false;
    }
    return true;
}

void AppleToken::forgetCached(const QString &path)
{
    QFile::remove(path);
}
