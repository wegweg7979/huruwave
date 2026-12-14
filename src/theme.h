#pragma once

#include <QFileSystemWatcher>
#include <QObject>
#include <QProcess>
#include <QString>
#include <QTimer>

// Follows the live Omarchy theme: every colour the UI needs, plus Hyprland's
// window rounding. Omarchy replaces the theme directory's contents on a theme
// switch (files are rewritten and re-symlinked), so the watcher is re-armed on
// every change rather than trusted to keep firing.
class Theme : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString name READ name NOTIFY changed)
    Q_PROPERTY(QString accent READ accent NOTIFY changed)
    Q_PROPERTY(QString darkBackground READ darkBackground NOTIFY changed)
    Q_PROPERTY(QString darkerBackground READ darkerBackground NOTIFY changed)
    Q_PROPERTY(QString foreground READ foreground NOTIFY changed)
    Q_PROPERTY(QString brightForeground READ brightForeground NOTIFY changed)
    // For hairlines and fills, never for text: across the shipped Omarchy themes
    // it lands around 2:1 against the background, which is invisible as type.
    Q_PROPERTY(QString muted READ muted NOTIFY changed)
    // The dimmest colour that is still READABLE as text -- WCAG AA against the
    // theme's own background. This is what every secondary label uses.
    Q_PROPERTY(QString subtle READ subtle NOTIFY changed)
    Q_PROPERTY(QString selection READ selection NOTIFY changed)
    Q_PROPERTY(QString red READ red NOTIFY changed)
    Q_PROPERTY(QString yellow READ yellow NOTIFY changed)
    Q_PROPERTY(int radius READ radius NOTIFY changed)
    Q_PROPERTY(QString fontFamily READ fontFamily NOTIFY changed)

public:
    // Both paths are injectable so the tests need no live desktop.
    explicit Theme(const QString &currentDirectory = {}, const QString &stateDirectory = {},
                   QObject *parent = nullptr, const QString &hyprctl = {});
    ~Theme() override;

    QString name() const { return m_name; }
    QString accent() const { return m_accent; }
    QString darkBackground() const { return m_darkBackground; }
    QString darkerBackground() const { return m_darkerBackground; }
    QString foreground() const { return m_foreground; }
    QString brightForeground() const { return m_brightForeground; }
    QString muted() const { return m_muted; }
    QString subtle() const { return m_subtle; }
    QString selection() const { return m_selection; }
    QString red() const { return m_red; }
    QString yellow() const { return m_yellow; }
    int radius() const { return m_radius; }
    QString fontFamily() const { return m_fontFamily; }

    // Parses Omarchy's colors.toml. Static and path-based for testability.
    static QHash<QString, QString> readColors(const QString &path);

    // The dimmest blend of `foreground` towards `background` that still clears
    // WCAG AA (4.5:1) for body text. The fallback is the full foreground, so a
    // theme whose own contrast is already marginal stays as readable as it was.
    static QString accessibleSecondary(const QString &foreground, const QString &background);

    // WCAG relative-luminance contrast, 1.0 .. 21.0. Public so the test binary
    // can hold the themes to the ratio the panel promised.
    static double contrastRatio(const QString &first, const QString &second);

signals:
    void changed();

private:
    void reload();
    void rearmWatcher();
    void refreshRounding();

    QString m_currentDirectory;
    QString m_stateDirectory;
    QString m_name = QStringLiteral("omarchy");
    QString m_accent = QStringLiteral("#7aa2f7");
    QString m_darkBackground = QStringLiteral("#13141c");
    QString m_darkerBackground = QStringLiteral("#0e0e14");
    QString m_foreground = QStringLiteral("#a9b1d6");
    QString m_brightForeground = QStringLiteral("#c0caf5");
    QString m_muted = QStringLiteral("#414868");
    QString m_subtle = QStringLiteral("#7f87a8");
    QString m_selection = QStringLiteral("#292e42");
    QString m_red = QStringLiteral("#f7768e");
    QString m_yellow = QStringLiteral("#e0af68");
    QString m_fontFamily = QStringLiteral("JetBrainsMono Nerd Font");
    int m_radius = 0;

    QFileSystemWatcher m_watcher;
    QTimer m_debounce;
    QString m_hyprctl;
    QProcess m_roundingProcess;
};
