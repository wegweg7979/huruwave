#pragma once

#include <QPointer>
#include <QQuickFramebufferObject>
#include <QSize>

class Milkdrop;
class QTimer;

// The visualizer surface, as a QML item, so the Milkdrop window is ordinary QML
// (and could later be a pane instead of a window without touching C++).
//
// This is an FBO item because projectM 3.x renders with raw OpenGL into the
// currently bound framebuffer: the renderer gets a context on the scene graph's
// render thread, hands projectM the FBO Qt made for it, and returns. The three
// things that must happen on the way back (reset the GL state, force the alpha
// channel opaque, keep the item redrawing) are in milkdropitem.cpp with the
// evidence for each.
class MilkdropItem : public QQuickFramebufferObject {
    Q_OBJECT
    // The engine/window state object; the renderer pulls PCM and preset steps
    // from it on the render thread.
    Q_PROPERTY(Milkdrop *milkdrop READ milkdrop WRITE setMilkdrop NOTIFY milkdropChanged)
    // Frames per second the item asks the scene graph to redraw. 30 keeps the
    // presets smooth without making the visualizer the app's biggest GPU cost.
    Q_PROPERTY(int frameRate READ frameRate WRITE setFrameRate NOTIFY frameRateChanged)

public:
    explicit MilkdropItem(QQuickItem *parent = nullptr);

    Milkdrop *milkdrop() const { return m_milkdrop; }
    void setMilkdrop(Milkdrop *milkdrop);
    int frameRate() const { return m_frameRate; }
    void setFrameRate(int frameRate);

    Renderer *createRenderer() const override;

signals:
    void milkdropChanged();
    void frameRateChanged();

private:
    void applyTimer();

    QPointer<Milkdrop> m_milkdrop;
    QTimer *m_timer = nullptr;
    int m_frameRate = 30;
};
