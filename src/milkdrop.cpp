#include "milkdrop.h"

#include "visualizer.h"

#include <QDebug>
#include <QDir>
#include <QMutexLocker>
#include <QStandardPaths>

namespace {

// projectM's data directory. The Fedora package puts it here; a COPR build of a
// newer libprojectM keeps the same path, so this is not a version detail.
constexpr auto kDataDir = "/usr/share/projectM";

// The capture keeps at most this much audio waiting. The renderer takes a chunk
// per frame, so this is only reached if rendering stalls (a minimised window, a
// slow preset) -- without a cap that backlog is unbounded memory.
constexpr int kMaxBufferedBytes = 44100 * 4 * 2;  // 2 s of s16le stereo

}  // namespace

QString Milkdrop::dataDirectory()
{
    const QByteArray override = qgetenv("HURUWAVE_PROJECTM_DATA");
    return override.isEmpty() ? QString::fromLatin1(kDataDir) : QString::fromLocal8Bit(override);
}

Milkdrop::Milkdrop(QObject *parent, const QString &captureBinary, const QString &presetDir,
                   const QString &monitorSource)
    : QObject(parent),
      m_captureBinary(captureBinary.isEmpty() ? QStringLiteral("parec") : captureBinary),
      m_presetDir(presetDir.isEmpty() ? dataDirectory() + QStringLiteral("/presets") : presetDir),
      m_monitorSource(monitorSource)
{
    // Same seam as HURUWAVE_CAVA: pointing the capture at a binary that does not
    // exist makes the failure path testable.
    const QByteArray override = qgetenv("HURUWAVE_PAREC");
    if (!override.isEmpty())
        m_captureBinary = QString::fromLocal8Bit(override);

    m_capture.setProgram(m_captureBinary);
    m_capture.setProcessChannelMode(QProcess::SeparateChannels);
    connect(&m_capture, &QProcess::readyReadStandardOutput, this, &Milkdrop::handleCaptureData);
    connect(&m_capture, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            noteAudioProblem(tr("no audio capture (%1 is missing): the visuals are still")
                                 .arg(m_captureBinary));
            return;
        }
        if (!m_open)
            return;  // the SIGTERM this class sends on close is not a failure
        noteAudioProblem(tr("the audio capture stopped: %1").arg(m_capture.errorString()));
    });
    // A parec that starts and then dies (monitor device gone) never reports
    // errorOccurred — only finished. Without this the presets silently freeze
    // their reaction while the window claims everything is fine.
    connect(&m_capture, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this,
            [this](int code, QProcess::ExitStatus) {
                if (!m_open)
                    return;  // our own stopCapture()/destructor terminate
                noteAudioProblem(tr("the audio capture stopped (exit %1): the visuals are still")
                                     .arg(code));
            });

    m_sourceProcess.setProgram(QStringLiteral("pactl"));
    m_sourceProcess.setArguments({QStringLiteral("info")});
    connect(&m_sourceProcess, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this,
            [this](int, QProcess::ExitStatus) { handleSourceFinished(); });
    connect(&m_sourceProcess, &QProcess::errorOccurred, this,
            [this](QProcess::ProcessError error) {
                if (error == QProcess::FailedToStart && m_open)
                    noteAudioProblem(tr("no monitor source found: the visuals are still"));
            });

#ifdef HURUWAVE_MILKDROP
    if (!QDir(m_presetDir).exists()) {
        noteUnavailable(tr("projectM's presets are not installed (%1)").arg(m_presetDir));
        return;
    }
    m_available = true;
#else
    noteUnavailable(tr("this build has no projectM (built with HURUWAVE_MILKDROP=OFF)"));
#endif
}

Milkdrop::~Milkdrop()
{
    // A child process outlives a destructor that does not stop it, and its
    // finished() would then land in a half-destroyed object.
    m_capture.disconnect(this);
    stopCapture();
}

void Milkdrop::noteUnavailable(const QString &reason)
{
    if (!reason.isEmpty())
        qWarning("huruwave: %s", qUtf8Printable(reason));
    m_status = reason;
    emit statusChanged();
    if (!m_available)
        return;
    m_available = false;
    emit availableChanged();
}

void Milkdrop::noteAudioProblem(const QString &reason)
{
    if (!reason.isEmpty())
        qWarning("huruwave: %s", qUtf8Printable(reason));
    if (reason == m_audioStatus)
        return;
    m_audioStatus = reason;
    emit audioStatusChanged();
}

void Milkdrop::setOpen(bool open)
{
    if (open == m_open)
        return;
    if (open && !m_available) {
        // Say why instead of opening a window that cannot draw anything.
        emit statusChanged();
        return;
    }
    m_open = open;
    emit openChanged();
    if (open)
        startCapture();
    else
        stopCapture();
}

void Milkdrop::toggle()
{
    setOpen(!m_open);
}

void Milkdrop::nextPreset()
{
    m_presetStep.storeRelaxed(1);
}

void Milkdrop::previousPreset()
{
    m_presetStep.storeRelaxed(-1);
}

int Milkdrop::takePresetStep()
{
    return m_presetStep.fetchAndStoreOrdered(0);
}

int Milkdrop::pendingFrames() const
{
    QMutexLocker lock(&m_pcmMutex);
    return m_pcm.size() / 4;
}

int Milkdrop::takePcm(short *destination, int maxFrames)
{
    QMutexLocker lock(&m_pcmMutex);
    if (m_pcm.isEmpty() || maxFrames <= 0)
        return 0;
    const int bytes = qMin(m_pcm.size(), maxFrames * 4);
    const int frames = bytes / 4;
    if (frames <= 0)
        return 0;
    memcpy(destination, m_pcm.constData(), static_cast<size_t>(frames) * 4);
    m_pcm.remove(0, frames * 4);
    return frames;
}

void Milkdrop::reportPresetName(const QString &name)
{
    {
        QMutexLocker lock(&m_presetMutex);
        if (name == m_presetName)
            return;
        m_presetName = name;
    }
    emit presetNameChanged();
}

QStringList Milkdrop::captureArguments(const QString &monitorSource)
{
    // Raw s16le stereo at 44.1 kHz: what projectM's addPCM16Data eats, and what
    // every sink monitor can provide without resampling surprises.
    return {QStringLiteral("--device=") + monitorSource,
            QStringLiteral("--format=s16le"),
            QStringLiteral("--rate=44100"),
            QStringLiteral("--channels=2"),
            QStringLiteral("--raw")};
}

int Milkdrop::framesIn(const QByteArray &pcm)
{
    return pcm.size() / 4;
}

int Milkdrop::bytesToTrim(int bufferedBytes, int maxBytes)
{
    const int excess = bufferedBytes - maxBytes;
    if (excess <= 0)
        return 0;
    // Round the drop UP to a whole frame: trimming to the exact byte would leave
    // the buffer starting mid-frame and desynchronise every later sample.
    return ((excess + 3) / 4) * 4;
}

bool Milkdrop::captureRunning() const
{
    return m_capture.state() == QProcess::Running;
}

void Milkdrop::startCapture()
{
    if (m_capture.state() != QProcess::NotRunning)
        return;

    if (!m_monitorSource.isEmpty()) {
        startCaptureWithSource(m_monitorSource);
        return;
    }
    // Resolve the monitor in a child process rather than forking pactl and
    // blocking open() for seconds (as the cava analyser used to).
    if (m_sourceProcess.state() == QProcess::NotRunning)
        m_sourceProcess.start();
}

void Milkdrop::handleSourceFinished()
{
    if (!m_open)
        return;
    if (m_sourceProcess.exitCode() != 0) {
        noteAudioProblem(tr("no monitor source found: the visuals are still"));
        return;
    }
    const QString sink =
        Visualizer::sinkFromPactlInfo(QString::fromUtf8(m_sourceProcess.readAllStandardOutput()));
    if (sink.isEmpty()) {
        noteAudioProblem(tr("no monitor source found: the visuals are still"));
        return;
    }
    const QString source = sink.endsWith(QStringLiteral(".monitor")) ? sink
                                                                      : sink + QStringLiteral(".monitor");
    startCaptureWithSource(source);
}

void Milkdrop::startCaptureWithSource(const QString &source)
{
    if (m_capture.state() != QProcess::NotRunning || source.isEmpty())
        return;
    // A capture that starts means whatever went wrong last time is over.
    noteAudioProblem(QString());

    m_pcmMutex.lock();
    m_pcm.clear();
    m_pcmMutex.unlock();

    m_capture.setArguments(captureArguments(source));
    m_capture.start();
    // No waitForStarted: a missing parec arrives via errorOccurred above.
}

void Milkdrop::stopCapture()
{
    if (m_capture.state() != QProcess::NotRunning) {
        m_capture.terminate();
        if (!m_capture.waitForFinished(500)) {
            m_capture.kill();
            m_capture.waitForFinished(500);
        }
    }
    QMutexLocker lock(&m_pcmMutex);
    m_pcm.clear();
}

void Milkdrop::handleCaptureData()
{
    const QByteArray chunk = m_capture.readAllStandardOutput();
    if (chunk.isEmpty())
        return;

    QMutexLocker lock(&m_pcmMutex);
    m_pcm.append(chunk);
    // A reader that has stalled must not turn into a memory leak; the newest
    // audio is what the visuals should react to anyway.
    const int trim = bytesToTrim(m_pcm.size(), kMaxBufferedBytes);
    if (trim > 0)
        m_pcm.remove(0, trim);
}
