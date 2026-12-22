#pragma once

#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QTimer>
#include <QVariantList>

// What the app remembers between runs: volume, which catalog the search box
// points at, shuffle/repeat, and the window's size.
//
// One whole JSON document under ~/.local/state/huruwave/state.json, rewritten
// on change (debounced), which is the shape every app in this family uses. It is
// deliberately NOT the settings file: ~/.config/huruwave/config.toml holds
// credential-adjacent values and stays read-only (see config.h).
//
// The document <-> fields mapping is static and pure so the round trip can be
// tested against a temporary directory with no window and no desktop.
class State : public QObject {
    Q_OBJECT
    Q_PROPERTY(int volume READ volume WRITE setVolume NOTIFY volumeChanged)
    Q_PROPERTY(QString provider READ provider WRITE setProvider NOTIFY providerChanged)
    Q_PROPERTY(bool shuffle READ shuffle WRITE setShuffle NOTIFY shuffleChanged)
    Q_PROPERTY(int repeatMode READ repeatMode WRITE setRepeatMode NOTIFY repeatModeChanged)
    Q_PROPERTY(int windowWidth READ windowWidth WRITE setWindowWidth NOTIFY windowWidthChanged)
    Q_PROPERTY(int windowHeight READ windowHeight WRITE setWindowHeight NOTIFY windowHeightChanged)
    // Whether the Milkdrop window was full screen when it was last closed. The
    // window is a second surface with its own geometry, so the main window's size
    // says nothing about it.
    Q_PROPERTY(bool milkdropFullscreen READ milkdropFullscreen WRITE setMilkdropFullscreen
                   NOTIFY milkdropFullscreenChanged)
    // The queue the user had assembled, and which entry was current, so a
    // restart (or crash) resumes where listening stopped instead of starting
    // from an empty window. Restored paused — playback never auto-starts.
    Q_PROPERTY(QVariantList queue READ queue WRITE setQueue NOTIFY queueChanged)
    Q_PROPERTY(int queueIndex READ queueIndex WRITE setQueueIndex NOTIFY queueIndexChanged)
    // Main window placement. -1 = never recorded (compositor decides). The
    // maximized flag is separate: a maximized window's x/y are the screen's,
    // and persisting those as the windowed geometry would reopen huge.
    Q_PROPERTY(int windowX READ windowX WRITE setWindowX NOTIFY windowXChanged)
    Q_PROPERTY(int windowY READ windowY WRITE setWindowY NOTIFY windowYChanged)
    Q_PROPERTY(bool windowMaximized READ windowMaximized WRITE setWindowMaximized
                   NOTIFY windowMaximizedChanged)

public:
    // The path is injectable so the tests never touch the user's own state.
    explicit State(const QString &path = {}, QObject *parent = nullptr);

    static QString defaultPath();
    // The bounds the values are clamped to on load: a hand-edited file must not
    // be able to open a window smaller than the layout can draw or set a volume
    // mpv refuses.
    static constexpr int kMinVolume = 0;
    static constexpr int kMaxVolume = 130;
    static constexpr int kMinWidth = 820;
    static constexpr int kMaxWidth = 8000;
    static constexpr int kMinHeight = 560;
    static constexpr int kMaxHeight = 4000;

    int volume() const { return m_volume; }
    QString provider() const { return m_provider; }
    bool shuffle() const { return m_shuffle; }
    int repeatMode() const { return m_repeatMode; }
    int windowWidth() const { return m_windowWidth; }
    int windowHeight() const { return m_windowHeight; }
    bool milkdropFullscreen() const { return m_milkdropFullscreen; }
    QVariantList queue() const { return m_queue; }
    int queueIndex() const { return m_queueIndex; }
    int windowX() const { return m_windowX; }
    int windowY() const { return m_windowY; }
    bool windowMaximized() const { return m_windowMaximized; }

    void setVolume(int volume);
    void setProvider(const QString &provider);
    void setShuffle(bool shuffle);
    void setRepeatMode(int mode);
    void setWindowWidth(int width);
    void setWindowHeight(int height);
    void setMilkdropFullscreen(bool fullscreen);
    void setQueue(const QVariantList &queue);
    void setQueueIndex(int index);
    void setWindowX(int x);
    void setWindowY(int y);
    void setWindowMaximized(bool maximized);

    // Writes the current values now, skipping the debounce (tests, and the
    // aboutToQuit path in main.cpp).
    void flush();
    // Reads the document into the fields. Missing or malformed values keep the
    // defaults rather than failing: a corrupt state file must not stop playback.
    void load();

    static QJsonObject toJson(int volume, const QString &provider, bool shuffle, int repeatMode,
                              int width, int height, bool milkdropFullscreen);
    static QJsonObject toJson(int volume, const QString &provider, bool shuffle, int repeatMode,
                              int width, int height, bool milkdropFullscreen,
                              const QVariantList &queue, int queueIndex, int windowX, int windowY,
                              bool windowMaximized);

signals:
    void volumeChanged();
    void providerChanged();
    void shuffleChanged();
    void repeatModeChanged();
    void windowWidthChanged();
    void windowHeightChanged();
    void milkdropFullscreenChanged();
    void queueChanged();
    void queueIndexChanged();
    void windowXChanged();
    void windowYChanged();
    void windowMaximizedChanged();

private:
    void scheduleSave();
    bool writeNow() const;

    QString m_path;
    QTimer m_save;
    int m_volume = 100;
    QString m_provider = QStringLiteral("ytmusic");
    bool m_shuffle = false;
    int m_repeatMode = 0;
    int m_windowWidth = 1180;
    int m_windowHeight = 720;
    bool m_milkdropFullscreen = false;
    QVariantList m_queue;
    int m_queueIndex = -1;
    int m_windowX = -1;
    int m_windowY = -1;
    bool m_windowMaximized = false;
};
