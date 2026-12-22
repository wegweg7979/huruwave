#include "startup.h"

Startup::Startup(QObject *parent) : QObject(parent) {}

QString Startup::normaliseProvider(const QString &name)
{
    const QString lowered = name.trimmed().toLower();
    if (lowered == QStringLiteral("apple") || lowered == QStringLiteral("soundcloud"))
        return lowered;
    return QStringLiteral("ytmusic");
}

void Startup::configure(const QString &query, const QString &provider, const QString &playlist,
                        const QString &url, const QString &appleWeb, bool appleWebAvailable,
                        const QString &appleWebCdm, const QStringList &urls)
{
    m_query = query;
    // Empty means "nothing was asked for on the command line", which is how the
    // window tells a remembered provider (State) from an explicit one.
    m_provider = provider.trimmed().isEmpty() ? QString() : normaliseProvider(provider);
    m_playlist = playlist;
    m_url = url;
    m_appleWeb = appleWeb;
    m_appleWebAvailable = appleWebAvailable;
    m_appleWebCdm = appleWebCdm;
    m_urls = urls;
}
