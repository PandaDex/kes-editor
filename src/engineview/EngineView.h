#pragma once
#include "engineview/EngineSceneDesc.h"
#include <QColor>
#include <QImage>
#include <QPoint>
#include <QRect>
#include <QSize>
#include <QString>
#include <QVector>
#include <functional>
#include <memory>

class EngineScene;
class IRenderer;
struct EngineSceneState;

// One engine renderer presenting into a native window the editor owns (a viewport
// widget). Each view has its own device.
class EngineView
{
public:
    struct Overlay
    {
        QImage image; // premultiplied RGBA8888, device pixels; may be null
        QPoint position; // device pixels
        QVector<QRect> solidRects; // device pixels, drawn in solidColor
        QColor solidColor;
    };

    EngineView();
    ~EngineView();
    EngineView(const EngineView &) = delete;
    EngineView &operator=(const EngineView &) = delete;

    // Receives every engine log line, from any thread.
    static void setLogSink(std::function<void(const QString &)> sink);

    // The X11 Display* on Linux, else 0. Call on the GUI thread.
    static quintptr nativeDisplay();

    // preview: an asset preview (one object, no map), which skips occlusion culling and
    // the costlier screen-space passes. Touches no Qt state, so it may run on a worker
    // thread; the view is then used only from the GUI thread.
    bool init(quintptr nativeWindow, quintptr nativeDisplay, QSize pixels, QString *error, bool preview = false);
    bool isReady() const { return m_renderer != nullptr; }
    QString backendName() const;
    QString fatalError() const;

    void resize(QSize pixels);
    void render(EngineScene &scene, const EngineDebugGeometry &debug, const Overlay &overlay);
    void render(EngineSceneState &state, const EngineDebugGeometry &debug, const Overlay &overlay);
    void shutdown();

private:
    std::unique_ptr<IRenderer> m_renderer;
    QSize m_size;
    quint64 m_preloadedGeneration = ~0ull;
    quint64 m_overlayTexture = 0;
};
