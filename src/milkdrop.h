#pragma once

#include <QAtomicInt>
#include <QByteArray>
#include <QMutex>
#include <QMutexLocker>
#include <QObject>
#include <QProcess>
#include <QString>
#include <QStringList>

// The Milkdrop visualizer, in its own window.
//
// Rendering happens in MilkdropItem's FBO renderer (projectm 3.x needs a current
// OpenGL context, so the engine cannot live in the window object). This class is
// the part that is NOT about GL: whether the window should be open, the audio tap
// that feeds the engine, and the preset name the window shows.
//
// Audio: mpv owns the sound, so the analyser listens to the output device --
// the same monitor source cava already reads for the panel bars (the default
// sink's `.monitor`), captured with parec as raw s16le stereo. projectM's FFT and
// beat detector then run on exactly what the user hears, including the Apple DRM
// surface and anything else on the machine that makes sound.
//
// The capture is started only while the window is open: a visualizer nobody is
// looking at must not hold an audio stream open.
class Milkdrop : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool open READ open NOTIFY openChanged)
    // True when this build has projectM AND the preset set is on the machine.
    // The window and the button both read it, so a box without libprojectM gets
    // an explanation instead of a black window.
    Q_PROPERTY(bool available READ available NOTIFY availableChanged)
    Q_PROPERTY(QString status READ status NOTIFY statusChanged)
    // Why the visualizer is running WITHOUT audio, when it is. Separate from
    // `status` because the two need different answers: no presets means there is
    // nothing to show (a black window), no audio means the visuals are simply
    // still -- and the second must not hide the first, which does render.
    Q_PROPERTY(QString audioStatus READ audioStatus NOTIFY audioStatusChanged)
    // The preset projectM is currently showing, for the window's own caption.
    Q_PROPERTY(QString presetName READ presetName NOTIFY presetNameChanged)

public:
    // captureBinary / presetDir / monitorSource are all injectable: the tests
    // hand in a stub capture and a fixture preset directory, and the monitor
    // source can be forced instead of resolved from the sound server.
    explicit Milkdrop(QObject *parent = nullptr, const QString &captureBinary = {},
                      const QString &presetDir = {}, const QString &monitorSource = {});
    ~Milkdrop() override;

    bool open() const { return m_open; }
    bool available() const { return m_available; }
    QString status() const { return m_status; }
    QString audioStatus() const { return m_audioStatus; }
    // Locked: the writer is the render thread (reportPresetName), the reader is
    // QML on the GUI thread. An unguarded QString hand-off between them is a
    // data race even though it usually "works".
    QString presetName() const
    {
        QMutexLocker lock(&m_presetMutex);
        return m_presetName;
    }

    // Opening starts the monitor capture, closing stops it. The window binds its
    // `visible` to `open`; this is the state, not the widget.
    Q_INVOKABLE void setOpen(bool open);
    Q_INVOKABLE void toggle();
    // Preset stepping is queued rather than called: projectM is not thread-safe
    // and the engine lives on the render thread. The renderer consumes these.
    Q_INVOKABLE void nextPreset();
    Q_INVOKABLE void previousPreset();

    // ---- render-thread side ------------------------------------------------
    // Interleaved s16le stereo frames copied out of the capture buffer; returns
    // the number of FRAMES (stereo pairs) written, 0 when nothing is waiting.
    int takePcm(short *destination, int maxFrames);
    // How many whole stereo frames are waiting. Reading it consumes nothing,
    // which is what makes it usable as a wait condition.
    int pendingFrames() const;
    // -1, 0 or +1; consumed once.
    int takePresetStep();
    // Called by the renderer when the active preset changes.
    void reportPresetName(const QString &name);

    QString presetDirectory() const { return m_presetDir; }
    // projectM's data directory (presets/, fonts/). Fedora installs it at
    // /usr/share/projectM; HURUWAVE_PROJECTM_DATA points somewhere else, which is
    // what lets a private copy be tried without touching the system.
    static QString dataDirectory();
    // True while the audio capture process is running (the tests' proof that
    // closing the window really releases the stream).
    bool captureRunning() const;

    // The capture command line, public and static so the exact argv can be
    // asserted without starting a process.
    static QStringList captureArguments(const QString &monitorSource);
    // A raw capture chunk -> projectM's PCM callback, in frames.
    static int framesIn(const QByteArray &pcm);
    // How many bytes to drop from the front of an overfull buffer, rounded UP to
    // a whole 4-byte stereo frame: dropping a partial frame would shift every
    // sample after it by 1-3 bytes, which is silent and permanent.
    static int bytesToTrim(int bufferedBytes, int maxBytes);

signals:
    void openChanged();
    void availableChanged();
    void statusChanged();
    void audioStatusChanged();
    void presetNameChanged();

private:
    void startCapture();
    void startCaptureWithSource(const QString &source);
    void handleSourceFinished();
    void stopCapture();
    void handleCaptureData();
    // The whole visualizer cannot work (no projectM, no presets).
    void noteUnavailable(const QString &reason);
    // It works; the audio tap does not.
    void noteAudioProblem(const QString &reason);

    QString m_captureBinary;
    QString m_presetDir;
    QString m_monitorSource;
    QProcess m_capture;
    // Resolves the monitor source (`pactl info`) without blocking the GUI
    // thread on open; see Visualizer::resolveMonitorAsync for the twin.
    QProcess m_sourceProcess;
    mutable QMutex m_pcmMutex;
    QByteArray m_pcm;
    mutable QMutex m_presetMutex;
    QAtomicInt m_presetStep{0};
    QString m_status;
    QString m_audioStatus;
    QString m_presetName;
    bool m_open = false;
    bool m_available = false;
};
