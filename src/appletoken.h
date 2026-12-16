#pragma once

#include <QByteArray>
#include <QString>

// The developer JWT the Apple Music web player itself uses.
//
// It is not issued to this app and it is not a credential: music.apple.com ships
// its own developer token inside the player's JavaScript bundle, so it is read
// from there (browse page -> its `/assets/index~<hash>.js` -> the one JWT whose
// payload says `iss: AMPWebPlay`), then cached until shortly before it expires.
//
// Measured on this machine (2026-12): the bundle carries three JWTs, and only the
// AMPWebPlay one is accepted by amp-api -- the others are metrics/SDK tokens that
// come back 401. The token's own `exp` is ~a year out, but a token inside its last
// hour is treated as dead: sending one alongside a session header makes every call
// 401 until the process restarts.
namespace AppleToken {

// The file name and the shape stay internal; a Token is what callers cache.
struct Token {
    QByteArray jwt;
    qint64 exp = 0;  // seconds since the epoch, from the JWT payload
    bool isValid() const { return !jwt.isEmpty() && exp > 0; }
};

// How long before `exp` a token stops being used. One hour, as above.
constexpr qint64 kFreshSlackSeconds = 3600;

// `/assets/index~<hash>.js` from the player's HTML, preferring the `index~` form.
QString parseBundlePath(const QByteArray &html);

// The AMPWebPlay JWT inside a bundle, or the first JWT with an `exp` if the
// issuer is not there (an empty result means "re-scrape failed").
QByteArray selectDeveloperToken(const QByteArray &javascript);

// Payload `exp` in seconds. No signature check: it only decides reuse.
qint64 jwtExpiry(const QByteArray &jwt);

// True while `exp` is more than `kFreshSlackSeconds` after `now`.
bool fresh(qint64 exp, qint64 now);

qint64 nowSeconds();

// Where the token is cached by default
// (~/.cache/huruwave/apple-devtoken.json, or the XDG cache dir).
QString defaultCachePath();

// A cached token is used only if it is still fresh; every failure to read is a
// miss, never an error, so a corrupt cache costs one scrape.
bool loadCached(const QString &path, qint64 now, Token &out);
// Written owner-only (0600): it is a bearer token for an Apple-hosted API.
bool saveCached(const QString &path, const Token &token);
void forgetCached(const QString &path);

}  // namespace AppleToken
