#include "engineview/EngineView.h"
#include "engineview/EngineScene.h"
#include "engineview/EngineSceneState.h"

#include "logger.h"
#include "map_file.h"

#include <QGuiApplication>

#include <algorithm>
#include <mutex>

namespace
{
    std::mutex gSinkMutex;
    std::function<void(const QString &)> gSink;

    void forwardLog(const std::string &message, bool, void *)
    {
        std::lock_guard<std::mutex> lock(gSinkMutex);
        if (gSink)
            gSink(QString::fromStdString(message));
    }
}

void EngineView::setLogSink(std::function<void(const QString &)> sink)
{
    {
        std::lock_guard<std::mutex> lock(gSinkMutex);
        gSink = std::move(sink);
    }
    // Outside gSinkMutex: the logger holds its own lock while calling forwardLog.
    SetLogListener(&forwardLog, nullptr);
}

EngineView::EngineView() = default;

EngineView::~EngineView()
{
    shutdown();
}

quintptr EngineView::nativeDisplay()
{
#if defined(Q_OS_LINUX) && QT_CONFIG(xcb)
    if (auto *x11 = qGuiApp->nativeInterface<QNativeInterface::QX11Application>())
        return quintptr(x11->display());
#endif
    return 0;
}

bool EngineView::init(quintptr nativeWindow, quintptr nativeDisplay, QSize pixels, QString *error, bool preview)
{
    shutdown();
    pixels = pixels.expandedTo(QSize(1, 1));
    AppConfig config;
    config.windowWidth = config.renderWidth = pixels.width();
    config.windowHeight = config.renderHeight = pixels.height();
    // Editor views draw on demand or from timers; a vsync wait would block the UI thread.
    config.vsync = false;

    NativeRenderSurface surface;
    surface.window = reinterpret_cast<void *>(nativeWindow);
    surface.display = reinterpret_cast<void *>(nativeDisplay);
    QStringList failures;
    for (RendererBackend backend : BuildRendererCandidateList(RendererBackend::Auto))
    {
        std::unique_ptr<IRenderer> renderer = CreateRenderer(backend);
        if (renderer && renderer->InitEmbedded(surface, config))
        {
            m_renderer = std::move(renderer);
            break;
        }
        if (renderer)
            renderer->Shutdown();
        failures << QString::fromUtf8(RendererBackendName(backend));
    }
    if (!m_renderer)
    {
        if (error)
            *error = QStringLiteral("No renderer could start (%1); see the log.").arg(failures.join(", "));
        return false;
    }

    GraphicsOptions options = m_renderer->GetGraphicsOptions();
    options.depthPrepass = true; // editor lines are hidden behind the scene
    options.motionBlur = false;
    options.postAntiAliasing = PostAntiAliasing::Off;
    if (preview)
    {
        options.occlusionCulling = false;
        options.screenSpaceReflections = false;
        options.depthOfField = false;
    }
    m_renderer->SetGraphicsOptions(options);
    m_size = pixels;
    m_preloadedGeneration = ~0ull;
    return true;
}

QString EngineView::backendName() const
{
    return m_renderer ? QString::fromUtf8(RendererBackendName(m_renderer->GetBackend())) : QString();
}

QString EngineView::fatalError() const
{
    return m_renderer ? QString::fromStdString(m_renderer->GetFatalError()) : QString();
}

void EngineView::shutdown()
{
    if (!m_renderer)
        return;
    if (m_overlayTexture)
        m_renderer->DestroyUiTexture(m_overlayTexture);
    m_overlayTexture = 0;
    m_renderer->Shutdown();
    m_renderer.reset();
}

void EngineView::resize(QSize pixels)
{
    pixels = pixels.expandedTo(QSize(1, 1));
    if (!m_renderer || pixels == m_size)
        return;
    m_size = pixels;
    m_renderer->Resize(pixels.width(), pixels.height());
    m_renderer->SetRenderResolution(pixels.width(), pixels.height());
}

void EngineView::render(EngineScene &scene, const EngineDebugGeometry &debug, const Overlay &overlay)
{
    render(scene.state(), debug, overlay);
}

void EngineView::render(EngineSceneState &state, const EngineDebugGeometry &debug, const Overlay &overlay)
{
    if (!m_renderer || !m_renderer->GetFatalError().empty())
        return;
    // After the assets were reloaded: keeps the textures still in use instead of dropping them all.
    if (m_preloadedGeneration != state.assets.GetGeneration())
    {
        m_renderer->PreloadAssets(state.assets);
        m_preloadedGeneration = state.assets.GetGeneration();
    }

    m_renderer->RenderScene(state.sceneState, state.camera, state.scene, state.assets);
    m_renderer->BeginBackbufferOverlay();

    if (!debug.batches.isEmpty())
    {
        DebugDrawList list;
        list.vertices.reserve(size_t(debug.vertices.size()));
        for (const EngineDebugVertex &v : debug.vertices)
        {
            const Vector3 p = debug.engineSpace ? Vector3{v.x, v.y, v.z} : ConvertMapPosition({v.x, v.y, v.z});
            DebugVertex out;
            out.x = p.x;
            out.y = p.y;
            out.z = p.z;
            std::copy(v.rgba, v.rgba + 4, out.color);
            list.vertices.push_back(out);
        }
        for (const EngineDebugBatch &b : debug.batches)
        {
            DebugDrawBatch batch;
            batch.topology = b.triangles ? DebugTopology::Triangles : DebugTopology::Lines;
            batch.firstVertex = uint32_t(b.first);
            batch.vertexCount = uint32_t(b.count);
            batch.occludedAlpha = b.occludedAlpha;
            list.batches.push_back(batch);
        }
        m_renderer->RenderDebug(list);
    }

    // The overlay image changes with the camera, so it is a new texture every frame.
    if (m_overlayTexture)
        m_renderer->DestroyUiTexture(m_overlayTexture);
    m_overlayTexture = 0;
    UiDrawList ui;
    auto quad = [&ui](const QRectF &r, UiTextureHandle texture, const uint8_t color[4])
    {
        const uint32_t base = uint32_t(ui.vertices.size());
        const float x0 = float(r.left()), y0 = float(r.top()), x1 = float(r.right()), y1 = float(r.bottom());
        const float corners[4][4] = {{x0, y0, 0, 0}, {x1, y0, 1, 0}, {x1, y1, 1, 1}, {x0, y1, 0, 1}};
        for (const auto &c : corners)
        {
            UiVertex v;
            v.x = c[0];
            v.y = c[1];
            v.u = c[2];
            v.v = c[3];
            std::copy(color, color + 4, v.color);
            ui.vertices.push_back(v);
        }
        UiDrawCommand command;
        command.texture = texture;
        command.firstIndex = uint32_t(ui.indices.size());
        command.indexCount = 6;
        ui.indices.insert(ui.indices.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
        ui.commands.push_back(command);
    };
    if (!overlay.image.isNull())
    {
        const QImage image = overlay.image.format() == QImage::Format_RGBA8888_Premultiplied
                                 ? overlay.image
                                 : overlay.image.convertToFormat(QImage::Format_RGBA8888_Premultiplied);
        QImage packed = image.bytesPerLine() == image.width() * 4 ? image : image.copy();
        m_overlayTexture = m_renderer->CreateUiTexture(packed.width(), packed.height(), packed.constBits());
        if (m_overlayTexture)
        {
            const uint8_t white[4] = {255, 255, 255, 255};
            quad(QRectF(overlay.position, packed.size()), m_overlayTexture, white);
        }
    }
    if (!overlay.solidRects.isEmpty())
    {
        const float a = float(overlay.solidColor.alphaF());
        const uint8_t color[4] = {uint8_t(overlay.solidColor.red() * a), uint8_t(overlay.solidColor.green() * a),
                                  uint8_t(overlay.solidColor.blue() * a), uint8_t(overlay.solidColor.alpha())};
        for (const QRect &r : overlay.solidRects)
            quad(QRectF(r), 0, color);
    }
    if (!ui.Empty())
        m_renderer->RenderUi(ui);
    m_renderer->Present();
}
