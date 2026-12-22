#include "milkdropitem.h"

#include "milkdrop.h"

#include <QDebug>
#include <QOpenGLContext>
#include <QOpenGLFramebufferObject>
#include <QOpenGLFunctions>
#include <QQuickOpenGLUtils>
#include <QTimer>

#ifdef HURUWAVE_MILKDROP
// Fedora installs the 3.1.x headers under /usr/include/libprojectM and the
// pkg-config Cflags only add /usr/include, so the directory is part of the
// include. (projectM 4.x moves to <projectM-4/projectM.h>.)
#include <libprojectM/projectM.hpp>
#endif

namespace {

// projectM's settings that matter here. The mesh is how fine the per-pixel
// warp is; 48x32 halves the geometry of projectM's own default (64x48 is not a
// default, but the frontends ship 32x24..220x125) with no visible difference at
// window sizes, and the texture size is the internal render target.
struct EngineSettings {
    static constexpr int kMeshX = 48;
    static constexpr int kMeshY = 32;
    static constexpr int kTextureSize = 1024;
};

}  // namespace

MilkdropItem::MilkdropItem(QQuickItem *parent)
    : QQuickFramebufferObject(parent)
{
    // projectM draws into the FBO Qt hands us; Qt composites that FBO into the
    // window with a flip of its own, so no manual mirroring here.
    setFlag(ItemHasContents, true);
    m_timer = new QTimer(this);
    connect(m_timer, &QTimer::timeout, this, [this] {
        // An FBO item renders ONLY when update() is requested. Without this the
        // scene graph calls render() once and the visualizer freezes on frame 0.
        if (isVisible())
            update();
    });
    applyTimer();
}

void MilkdropItem::setMilkdrop(Milkdrop *milkdrop)
{
    if (m_milkdrop == milkdrop)
        return;
    m_milkdrop = milkdrop;
    emit milkdropChanged();
    update();
}

void MilkdropItem::setFrameRate(int frameRate)
{
    frameRate = qBound(1, frameRate, 120);
    if (frameRate == m_frameRate)
        return;
    m_frameRate = frameRate;
    emit frameRateChanged();
    applyTimer();
}

void MilkdropItem::applyTimer()
{
    m_timer->start(m_frameRate > 0 ? 1000 / m_frameRate : 33);
}

class MilkdropRenderer : public QQuickFramebufferObject::Renderer
{
public:
    explicit MilkdropRenderer(MilkdropItem *item) : m_milkdrop(item->milkdrop()) {}
    ~MilkdropRenderer() override
    {
#ifdef HURUWAVE_MILKDROP
        delete m_engine;
#endif
    }

    QOpenGLFramebufferObject *createFramebufferObject(const QSize &size) override
    {
        m_size = size;
        ensureEngine();
#ifdef HURUWAVE_MILKDROP
        // projectM's renderer OWNS its render targets and one window size: given a
        // bigger framebuffer it keeps drawing the old geometry (the visuals stay
        // their original size in the corner, or stretched). `projectM_resetGL` is
        // its own resize path -- it stores the new size and rebuilds the renderer --
        // and this is the hook Qt gives us for a resize, with the context current.
        if (m_engine && size != m_engineSize) {
            m_engine->projectM_resetGL(size.width(), size.height());
            m_engineSize = size;
        }
#endif
        QOpenGLFramebufferObjectFormat format;
        format.setAttachment(QOpenGLFramebufferObject::CombinedDepthStencil);
        return new QOpenGLFramebufferObject(size, format);
    }

    void synchronize(QQuickFramebufferObject *item) override
    {
        // The item's `milkdrop` can be swapped while frames are in flight; pick it
        // up here, on the thread boundary, rather than in render().
        if (auto *visualizer = qobject_cast<MilkdropItem *>(item))
            m_milkdrop = visualizer->milkdrop();
    }

    void render() override
    {
#ifdef HURUWAVE_MILKDROP
        if (!m_milkdrop)
            return;
        ensureEngine();
        if (!m_engine)
            return;

        // Audio: whatever the monitor tap has queued, in projectM's own units.
        // 1024 stereo frames is the size its PCM ring is built around.
        short buffer[2048];
        int frames = 0;
        while ((frames = m_milkdrop->takePcm(buffer, 1024)) > 0)
            m_engine->pcm()->addPCM16Data(buffer, static_cast<short>(frames));

        // Preset stepping, queued from the window's keys.
        const int step = m_milkdrop->takePresetStep();
        if (step > 0)
            m_engine->selectNext(true);
        else if (step < 0)
            m_engine->selectPrevious(true);

        m_engine->renderFrame();

        // Report the preset for the window's caption.
        unsigned int index = 0;
        if (m_engine->selectedPresetIndex(index))
            m_milkdrop->reportPresetName(QString::fromStdString(m_engine->getPresetName(index)));

        auto *gl = QOpenGLContext::currentContext()->functions();
        // projectM draws with alpha 0, and Qt composites FBO items premultiplied
        // over the window background -- an otherwise perfect frame is invisible
        // (a plain white window). Stamp the alpha channel with the colour mask
        // off, so no colour is touched.
        gl->glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_TRUE);
        gl->glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        gl->glClear(GL_COLOR_BUFFER_BIT);
        gl->glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);

        // projectM leaves its own FBO bound and the GL state as it likes; Qt
        // needs its own back or it composites the wrong target (a white window).
        QQuickOpenGLUtils::resetOpenGLState();
#else
        Q_UNUSED(m_size);
#endif
    }

private:
    void ensureEngine()
    {
#ifdef HURUWAVE_MILKDROP
        if (m_engine || m_engineFailed || !m_milkdrop || m_size.isEmpty())
            return;
        QOpenGLContext *context = QOpenGLContext::currentContext();
        if (!context) {
            qWarning("huruwave: the Milkdrop item has no OpenGL context");
            return;
        }
        projectM::Settings settings;
        const QString data = Milkdrop::dataDirectory();
        settings.datadir = data.toStdString();
        // Left empty, projectM scans a literal "presets textures" path and finds
        // nothing, so this is stated rather than inferred.
        settings.presetURL = m_milkdrop->presetDirectory().toStdString();
        settings.titleFontURL = (data + QStringLiteral("/fonts/Vera.ttf")).toStdString();
        settings.menuFontURL = (data + QStringLiteral("/fonts/VeraMono.ttf")).toStdString();
        settings.windowWidth = m_size.width();
        settings.windowHeight = m_size.height();
        settings.fps = 30;
        settings.meshX = EngineSettings::kMeshX;
        settings.meshY = EngineSettings::kMeshY;
        settings.textureSize = EngineSettings::kTextureSize;
        // Switching within a track feels like the visualizer is alive; long
        // smooth transitions are what make a preset look static on arrival.
        settings.smoothPresetDuration = 5;
        settings.presetDuration = 20;
        settings.shuffleEnabled = true;
        settings.aspectCorrection = true;
        m_engine = new projectM(settings);
        if (m_engine->getPlaylistSize() == 0) {
            qWarning("huruwave: projectM loaded no presets from %s",
                     qUtf8Printable(m_milkdrop->presetDirectory()));
            delete m_engine;
            m_engine = nullptr;
            // Cache the failure: without this, ensureEngine() rebuilt and
            // destroyed a projectM (and logged) on every frame, ~30×/s.
            m_engineFailed = true;
            return;
        }
        m_engine->projectM_resetGL(m_size.width(), m_size.height());
        m_engineSize = m_size;
#endif
    }

#ifdef HURUWAVE_MILKDROP
    projectM *m_engine = nullptr;
    bool m_engineFailed = false;
#endif
    QPointer<Milkdrop> m_milkdrop;
    QSize m_size;
    QSize m_engineSize;
};

QQuickFramebufferObject::Renderer *MilkdropItem::createRenderer() const
{
    // The renderer takes the state object directly, so it does not depend on the
    // item staying alive for its whole life.
    return new MilkdropRenderer(const_cast<MilkdropItem *>(this));
}
