#pragma once

#include <QString>

// The one duration formatter. This used to exist four times (YTM raw seconds,
// Apple amp-api, Apple iTunes, SoundCloud — plus a fifth in TransportBar.qml),
// and the copies had drifted: Apple's had no hours branch, so a two-hour track
// rendered as "125:20" while its neighbours handled it correctly.
namespace Duration {

inline QString fromSeconds(qint64 seconds)
{
    if (seconds <= 0)
        return {};
    if (seconds >= 3600)
        return QStringLiteral("%1:%2:%3")
            .arg(seconds / 3600)
            .arg((seconds / 60) % 60, 2, 10, QLatin1Char('0'))
            .arg(seconds % 60, 2, 10, QLatin1Char('0'));
    return QStringLiteral("%1:%2")
        .arg(seconds / 60)
        .arg(seconds % 60, 2, 10, QLatin1Char('0'));
}

inline QString fromMilliseconds(qint64 milliseconds)
{
    if (milliseconds <= 0)
        return {};
    return fromSeconds(milliseconds / 1000);
}

}  // namespace Duration
