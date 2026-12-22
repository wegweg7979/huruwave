#include "state.h"

#include "startup.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>
#include <QStandardPaths>

namespace {

int clamped(const QJsonValue &value, int fallback, int low, int high)
{
    if (!value.isDouble())
        return fallback;
    return qBound(low, value.toInt(fallback), high);
}

}  // namespace

State::State(const QString &path, QObject *parent)
    : QObject(parent),
      m_path(path.isEmpty() ? defaultPath()
                            : path)
{
    m_save.setSingleShot(true);
    m_save.setInterval(600);
    connect(&m_save, &QTimer::timeout, this, &State::flush);
    load();
}

QString State::defaultPath()
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericStateLocation)
           + QStringLiteral("/huruwave/state.json");
}

QJsonObject State::toJson(int volume, const QString &provider, bool shuffle, int repeatMode,
                          int width, int height, bool milkdropFullscreen)
{
    return toJson(volume, provider, shuffle, repeatMode, width, height, milkdropFullscreen,
                  QVariantList(), -1, -1, -1, false);
}

QJsonObject State::toJson(int volume, const QString &provider, bool shuffle, int repeatMode,
                          int width, int height, bool milkdropFullscreen,
                          const QVariantList &queue, int queueIndex, int windowX, int windowY,
                          bool windowMaximized)
{
    QJsonObject document;
    document.insert(QStringLiteral("volume"), volume);
    document.insert(QStringLiteral("provider"), provider);
    document.insert(QStringLiteral("shuffle"), shuffle);
    document.insert(QStringLiteral("repeat"), repeatMode);
    document.insert(QStringLiteral("windowWidth"), width);
    document.insert(QStringLiteral("windowHeight"), height);
    document.insert(QStringLiteral("milkdropFullscreen"), milkdropFullscreen);
    document.insert(QStringLiteral("queue"), QJsonArray::fromVariantList(queue));
    document.insert(QStringLiteral("queueIndex"), queueIndex);
    document.insert(QStringLiteral("windowX"), windowX);
    document.insert(QStringLiteral("windowY"), windowY);
    document.insert(QStringLiteral("windowMaximized"), windowMaximized);
    return document;
}

void State::load()
{
    QFile file(m_path);
    // A first run has no file, and that is not an error.
    if (!file.open(QIODevice::ReadOnly))
        return;
    const QJsonObject document = QJsonDocument::fromJson(file.readAll()).object();
    if (document.isEmpty())
        return;

    m_volume = clamped(document.value(QStringLiteral("volume")), m_volume, kMinVolume, kMaxVolume);
    m_shuffle = document.value(QStringLiteral("shuffle")).toBool(m_shuffle);
    m_milkdropFullscreen = document.value(QStringLiteral("milkdropFullscreen")).toBool(m_milkdropFullscreen);
    m_repeatMode = clamped(document.value(QStringLiteral("repeat")), m_repeatMode, 0, 2);
    m_windowWidth = clamped(document.value(QStringLiteral("windowWidth")), m_windowWidth,
                            kMinWidth, kMaxWidth);
    m_windowHeight = clamped(document.value(QStringLiteral("windowHeight")), m_windowHeight,
                             kMinHeight, kMaxHeight);
    const QString stored = document.value(QStringLiteral("provider")).toString();
    if (!stored.isEmpty())
        m_provider = Startup::normaliseProvider(stored);

    const QJsonArray queueArray = document.value(QStringLiteral("queue")).toArray();
    if (!queueArray.isEmpty())
        m_queue = queueArray.toVariantList();
    if (document.contains(QStringLiteral("queueIndex")))
        m_queueIndex = qBound(-1, document.value(QStringLiteral("queueIndex")).toInt(-1),
                              m_queue.size() - 1);
    // Window placement: absent keys keep the -1 sentinel ("compositor decides").
    // Multi-monitor coordinates can legitimately be negative, hence the wide
    // clamp rather than the size clamps above.
    if (document.contains(QStringLiteral("windowX")))
        m_windowX = clamped(document.value(QStringLiteral("windowX")), -1, -10000, 10000);
    if (document.contains(QStringLiteral("windowY")))
        m_windowY = clamped(document.value(QStringLiteral("windowY")), -1, -10000, 10000);
    m_windowMaximized = document.value(QStringLiteral("windowMaximized")).toBool(false);
}

bool State::writeNow() const
{
    const QString directory = QFileInfo(m_path).absolutePath();
    if (!QDir().mkpath(directory))
        return false;

    // QSaveFile: a half-written document is how a state file becomes a startup
    // crash, and it is a one-line difference to avoid.
    QSaveFile file(m_path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text))
        return false;
    file.write(QJsonDocument(toJson(m_volume, m_provider, m_shuffle, m_repeatMode, m_windowWidth,
                                    m_windowHeight, m_milkdropFullscreen, m_queue, m_queueIndex,
                                    m_windowX, m_windowY, m_windowMaximized))
                   .toJson(QJsonDocument::Indented));
    return file.commit();
}

void State::flush()
{
    m_save.stop();
    writeNow();
}

void State::scheduleSave()
{
    m_save.start();
}

void State::setVolume(int volume)
{
    volume = qBound(kMinVolume, volume, kMaxVolume);
    if (volume == m_volume)
        return;
    m_volume = volume;
    emit volumeChanged();
    scheduleSave();
}

void State::setProvider(const QString &provider)
{
    const QString normalised = Startup::normaliseProvider(provider);
    if (normalised == m_provider)
        return;
    m_provider = normalised;
    emit providerChanged();
    scheduleSave();
}

void State::setShuffle(bool shuffle)
{
    if (shuffle == m_shuffle)
        return;
    m_shuffle = shuffle;
    emit shuffleChanged();
    scheduleSave();
}

void State::setRepeatMode(int mode)
{
    mode = qBound(0, mode, 2);
    if (mode == m_repeatMode)
        return;
    m_repeatMode = mode;
    emit repeatModeChanged();
    scheduleSave();
}

void State::setMilkdropFullscreen(bool fullscreen)
{
    if (fullscreen == m_milkdropFullscreen)
        return;
    m_milkdropFullscreen = fullscreen;
    emit milkdropFullscreenChanged();
    scheduleSave();
}

void State::setWindowWidth(int width)
{
    const int value = qBound(kMinWidth, width, kMaxWidth);
    if (value == m_windowWidth)
        return;
    m_windowWidth = value;
    emit windowWidthChanged();
    scheduleSave();
}

void State::setWindowHeight(int height)
{
    const int value = qBound(kMinHeight, height, kMaxHeight);
    if (value == m_windowHeight)
        return;
    m_windowHeight = value;
    emit windowHeightChanged();
    scheduleSave();
}

void State::setQueue(const QVariantList &queue)
{
    if (queue == m_queue)
        return;
    m_queue = queue;
    emit queueChanged();
    scheduleSave();
}

void State::setQueueIndex(int index)
{
    const int value = qBound(-1, index, m_queue.size() - 1);
    if (value == m_queueIndex)
        return;
    m_queueIndex = value;
    emit queueIndexChanged();
    scheduleSave();
}

void State::setWindowX(int x)
{
    const int value = qBound(-10000, x, 10000);
    if (value == m_windowX)
        return;
    m_windowX = value;
    emit windowXChanged();
    scheduleSave();
}

void State::setWindowY(int y)
{
    const int value = qBound(-10000, y, 10000);
    if (value == m_windowY)
        return;
    m_windowY = value;
    emit windowYChanged();
    scheduleSave();
}

void State::setWindowMaximized(bool maximized)
{
    if (maximized == m_windowMaximized)
        return;
    m_windowMaximized = maximized;
    emit windowMaximizedChanged();
    scheduleSave();
}
