#include "config.h"

#include <QDir>
#include <QFile>
#include <QRegularExpression>

namespace Config {

QString path()
{
    return QDir::homePath() + QStringLiteral("/.config/huruwave/config.toml");
}

QString read(const QString &key)
{
    return readFrom(path(), key);
}

QString readFrom(const QString &filePath, const QString &key)
{
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
        return {};

    // `key = "quoted"` or `key = bare`, optionally followed by a comment. The
    // quoted alternative comes first and is anchored on the closing quote, so
    // a `#` inside the quotes is part of the value (the old `(.*?)` non-greedy
    // form stopped at the first `#` and truncated `"a#b"` to `"a`).
    const QRegularExpression re(QStringLiteral(R"re(^\s*%1\s*=\s*(?:"([^"]*)"|(.*?))\s*(?:#.*)?$)re")
                                    .arg(QRegularExpression::escape(key)));
    while (!file.atEnd()) {
        const auto match = re.match(QString::fromUtf8(file.readLine()));
        if (!match.hasMatch())
            continue;
        if (match.capturedStart(1) >= 0)
            return match.captured(1);
        return match.captured(2).trimmed();
    }
    return {};
}

}  // namespace Config
