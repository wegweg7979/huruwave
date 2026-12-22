#include "theme.h"

#include <QColor>
#include <QDebug>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QTextStream>

#include <cmath>

namespace {

// WCAG 2.1 relative luminance. Used instead of a colour distance because the
// question being answered is "can somebody read this", and only a contrast ratio
// answers that.
double linearised(double channel)
{
    return channel <= 0.216 ? channel / 12.92 : std::pow((channel + 0.055) / 1.055, 2.4);
}

double luminanceOf(const QColor &color)
{
    return 0.2126 * linearised(color.redF()) + 0.7152 * linearised(color.greenF())
           + 0.0722 * linearised(color.blueF());
}

// `amount` of `foreground` over `background`: the same thing a QML
// `color: fg; opacity: a` draws, resolved once here so the QML side keeps a
// plain colour and never has to reason about how dark the theme is.
QColor blend(const QColor &foreground, const QColor &background, double amount)
{
    return QColor::fromRgbF(foreground.redF() * amount + background.redF() * (1.0 - amount),
                            foreground.greenF() * amount + background.greenF() * (1.0 - amount),
                            foreground.blueF() * amount + background.blueF() * (1.0 - amount));
}

// Omarchy's colors.toml is a flat list of `key = "#rrggbb"`, so a line parser is
// enough and avoids a TOML dependency. The custom delimiter keeps the embedded
// double quotes legal inside the raw literal.
const QRegularExpression &colorLine()
{
    static const QRegularExpression re(
        QStringLiteral(R"re(^\s*([A-Za-z_][A-Za-z0-9_]*)\s*=\s*"([^"]*)"\s*$)re"));
    return re;
}

QString valueFor(const QHash<QString, QString> &colors, const QString &key, const QString &fallback)
{
    const QString value = colors.value(key);
    // A malformed hex in a hand-edited theme must not flow into a QML colour
    // binding (invalid colour = silent black/warnings); keep the last good one.
    if (value.isEmpty() || !QColor(value).isValid())
        return fallback;
    return value;
}

// The hardcoded family is Omarchy's, but a box without that font installed
// silently falls back per-glyph and the layout metrics change underfoot.
// Pick the first family that actually exists; "monospace" always resolves.
QString availableFontFamily()
{
    const QStringList wanted{
        QStringLiteral("JetBrainsMono Nerd Font"),
        QStringLiteral("JetBrainsMono"),
        QStringLiteral("monospace"),
    };
    if (!QGuiApplication::instance())
        return wanted.first();
    const QFontDatabase db;
    for (const QString &family : wanted) {
        if (db.hasFamily(family))
            return family;
    }
    return QStringLiteral("monospace");
}

}  // namespace

Theme::Theme(const QString &currentDirectory, const QString &stateDirectory, QObject *parent, const QString &hyprctl)
    : QObject(parent),
      m_currentDirectory(currentDirectory),
      m_stateDirectory(stateDirectory),
      m_hyprctl(hyprctl)
{
    if (m_currentDirectory.isEmpty()) {
        m_stateDirectory = m_stateDirectory.isEmpty()
            ? QDir::homePath() + QStringLiteral("/.local/state/omarchy")
            : m_stateDirectory;
        m_currentDirectory = m_stateDirectory + QStringLiteral("/current/theme");
    } else if (m_stateDirectory.isEmpty()) {
        m_stateDirectory = QFileInfo(m_currentDirectory).absolutePath() + QStringLiteral("/..");
    }
    if (m_hyprctl.isEmpty())
        m_hyprctl = QStringLiteral("hyprctl");

    m_fontFamily = availableFontFamily();

    m_debounce.setSingleShot(true);
    m_debounce.setInterval(120);
    connect(&m_debounce, &QTimer::timeout, this, &Theme::reload);

    // Rounding is read asynchronously (see refreshRounding): no synchronous
    // hyprctl wait on the startup path.
    connect(&m_roundingProcess,
            QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this,
            [this](int, QProcess::ExitStatus) {
                const QJsonObject root =
                    QJsonDocument::fromJson(m_roundingProcess.readAllStandardOutput()).object();
                if (!root.contains(QStringLiteral("int")))
                    return;
                const int radius = root.value(QStringLiteral("int")).toInt();
                if (radius != m_radius) {
                    m_radius = radius;
                    emit changed();
                }
            });

    reload();
}

Theme::~Theme() = default;

QHash<QString, QString> Theme::readColors(const QString &path)
{
    QHash<QString, QString> colors;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
        return colors;

    QTextStream stream(&file);
    while (!stream.atEnd()) {
        const auto match = colorLine().match(stream.readLine());
        if (match.hasMatch())
            colors.insert(match.captured(1), match.captured(2));
    }
    return colors;
}

double Theme::contrastRatio(const QString &first, const QString &second)
{
    const QColor a(first);
    const QColor b(second);
    if (!a.isValid() || !b.isValid())
        return 21.0;  // an unparseable colour never dims anything
    const double brighter = qMax(luminanceOf(a), luminanceOf(b));
    const double darker = qMin(luminanceOf(a), luminanceOf(b));
    return (brighter + 0.05) / (darker + 0.05);
}

QString Theme::accessibleSecondary(const QString &foreground, const QString &background)
{
    const QColor text(foreground);
    const QColor canvas(background);
    if (!text.isValid() || !canvas.isValid())
        return foreground;

    // Walk from "just dimmed" towards the full foreground and take the first step
    // that clears AA. Starting at 55% keeps the result visibly secondary instead
    // of answering every request with the foreground colour.
    for (int step = 55; step <= 100; ++step) {
        const QColor mixed = blend(text, canvas, step / 100.0);
        if (contrastRatio(mixed.name(), background) >= 4.5)
            return mixed.name();
    }
    return foreground;
}

void Theme::reload()
{
    const QString colorsPath = m_currentDirectory + QStringLiteral("/colors.toml");
    const QHash<QString, QString> colors = readColors(colorsPath);

    m_accent = valueFor(colors, QStringLiteral("accent"), m_accent);
    m_darkBackground = valueFor(colors, QStringLiteral("dark_background"), m_darkBackground);
    m_darkerBackground = valueFor(colors, QStringLiteral("darker_background"), m_darkerBackground);
    m_foreground = valueFor(colors, QStringLiteral("foreground"), m_foreground);
    m_brightForeground = valueFor(colors, QStringLiteral("bright_foreground"), m_brightForeground);
    m_muted = valueFor(colors, QStringLiteral("muted"), m_muted);
    m_selection = valueFor(colors, QStringLiteral("selection"), m_selection);
    m_red = valueFor(colors, QStringLiteral("red"), m_red);
    m_yellow = valueFor(colors, QStringLiteral("yellow"), m_yellow);

    // Derived, not read: secondary text is held to a readable contrast against
    // THIS theme's background, so a theme whose `muted` is nearly invisible still
    // gets legible artist names, row numbers and status lines.
    m_subtle = accessibleSecondary(m_foreground, m_darkBackground);

    // The theme name is the directory Omarchy's `current` symlink points at.
    const QFileInfo current(m_stateDirectory + QStringLiteral("/current"));
    const QString target = current.isSymLink() ? current.symLinkTarget() : QString();
    if (!target.isEmpty())
        m_name = QFileInfo(target).fileName();

    rearmWatcher();
    emit changed();

    // A theme switch can carry a different rounding with it. This was promised
    // by the original comment but never actually called from reload(), so the
    // radius stayed at its startup value until the next launch.
    refreshRounding();
}

void Theme::rearmWatcher()
{
    // A theme switch replaces the watched files, and QFileSystemWatcher drops
    // paths that are removed or replaced, so re-add the directory every reload.
    const QStringList watched = m_watcher.files() + m_watcher.directories();
    if (!watched.isEmpty())
        m_watcher.removePaths(watched);
    if (QFileInfo::exists(m_currentDirectory))
        m_watcher.addPath(m_currentDirectory);
    const QString colorsPath = m_currentDirectory + QStringLiteral("/colors.toml");
    if (QFileInfo::exists(colorsPath))
        m_watcher.addPath(colorsPath);
    const QString currentLink = m_stateDirectory + QStringLiteral("/current");
    if (QFileInfo::exists(currentLink))
        m_watcher.addPath(currentLink);
}

void Theme::refreshRounding()
{
    // Fire and forget: the finished handler in the constructor parses the
    // answer. The old version blocked the GUI thread for up to 1.2 s at
    // startup (and on every theme switch) waiting for hyprctl.
    if (m_roundingProcess.state() != QProcess::NotRunning)
        return;
    m_roundingProcess.start(m_hyprctl,
                            {QStringLiteral("-j"), QStringLiteral("getoption"),
                             QStringLiteral("decoration:rounding")});
}
