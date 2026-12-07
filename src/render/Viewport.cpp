#include "render/Viewport.h"
#include "core/EditorContext.h"
#include "core/ModelCache.h"
#include "engineview/EngineScene.h"
#include "engineview/EngineView.h"
#include "tools/AssetDrop.h"
#include "tools/MaterialTool.h"
#include "ui/AssetDrag.h"
#include <QApplication>
#include <QCursor>
#include <QDir>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFile>
#include <QFileInfo>
#include <QKeyEvent>
#include <QLineF>
#include <QMouseEvent>
#include <QOpenGLWidget>
#include <QPainter>
#include <QPointer>
#include <QTextStream>
#include <algorithm>
#include <cmath>

namespace
{
    const QColor kOrange(245, 181, 74); // kes::style accent
    constexpr float kDeg2Rad = 3.14159265358979f / 180.f;

    void appendDebug(EngineDebugGeometry &out, const QVector<Vertex> &vertices, bool triangles, float occludedAlpha)
    {
        if (vertices.isEmpty())
            return;
        EngineDebugBatch batch;
        batch.triangles = triangles;
        batch.first = int(out.vertices.size());
        batch.count = int(vertices.size());
        batch.occludedAlpha = occludedAlpha;
        auto byte = [](float v)
        { return uint8_t(std::clamp(v, 0.f, 1.f) * 255.f + 0.5f); };
        for (const Vertex &v : vertices)
            out.vertices.push_back({v.x, v.y, v.z, {byte(v.r), byte(v.g), byte(v.b), byte(v.a)}});
        out.batches.push_back(batch);
    }

    // Smallest rectangle holding every non-transparent pixel (premultiplied: transparent is 0).
    QRect paintedBounds(const QImage &image)
    {
        int minX = image.width(), minY = image.height(), maxX = -1, maxY = -1;
        for (int y = 0; y < image.height(); ++y)
        {
            const auto *row = reinterpret_cast<const quint32 *>(image.constScanLine(y));
            int first = -1, last = -1;
            for (int x = 0; x < image.width(); ++x)
            {
                if (row[x])
                {
                    if (first < 0)
                        first = x;
                    last = x;
                }
            }
            if (first < 0)
                continue;
            minX = std::min(minX, first);
            maxX = std::max(maxX, last);
            minY = std::min(minY, y);
            maxY = y;
        }
        return maxX < 0 ? QRect() : QRect(QPoint(minX, minY), QPoint(maxX, maxY));
    }

    // Engine log lines go to the Console of the context that last started a 3D view.
    QPointer<EditorContext> gLogContext;
}

class ViewportCanvas : public QOpenGLWidget
{
public:
    explicit ViewportCanvas(Viewport *vp) : QOpenGLWidget(vp), m_vp(vp)
    {
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setFocusPolicy(Qt::NoFocus);
    }

protected:
    void initializeGL() override { m_vp->initializeGL(); }
    void paintGL() override { m_vp->paintGL(); }

private:
    Viewport *m_vp;
};

Viewport::Viewport(EditorContext *ctx, ViewKind kind, QWidget *parent) : QWidget(parent), m_ctx(ctx)
{
    m_cam.kind = kind;
    if (kind != ViewKind::Perspective)
    {
        m_cam.zoom = 0.35f;
        m_canvas = new ViewportCanvas(this);
    }
    else
    {
        // The engine presents straight into this widget's own native window.
        setAttribute(Qt::WA_DontCreateNativeAncestors);
        setAttribute(Qt::WA_NativeWindow);
        setAttribute(Qt::WA_PaintOnScreen);
        setAttribute(Qt::WA_NoSystemBackground);
        setAttribute(Qt::WA_OpaquePaintEvent);
        m_animationTimer.setSingleShot(true);
        m_animationTimer.setTimerType(Qt::PreciseTimer);
        connect(&m_animationTimer, &QTimer::timeout, this, [this]
                { update(); });
    }
    setFocusPolicy(Qt::StrongFocus);
    setMouseTracking(true);
    setAcceptDrops(true);
    setMinimumSize(120, 90);
    ctx->registerViewport(this);

    auto refresh = [this]
    { update(); };
    auto reloadAssets = [this]
    {
        invalidateEngineAssets();
        markSceneDirty();
    };
    connect(ctx->doc(), &MapDocument::objectsChanged, this, [this]
            { markSceneDirty(); });
    connect(ctx->doc(), &MapDocument::selectionChanged, this, refresh);
    connect(ctx, &EditorContext::gridChanged, this, refresh);
    connect(ctx, &EditorContext::activeViewportChanged, this, refresh);
    connect(ctx->registry(), &EntityRegistry::changed, this, [this]
            { markSceneDirty(); });
    connect(ctx, &EditorContext::projectDirChanged, this, reloadAssets);
    connect(ctx->materials(), &MaterialLibrary::changed, this, reloadAssets);
    connect(ctx->models(), &ModelCache::changed, this, reloadAssets);
    connect(ctx, &EditorContext::shadingModeChanged, this, [this]
            { if (!isOrtho()) markSceneDirty(); });
    connect(ctx, &EditorContext::focusRequested, this, [this](const AABB &b)
            { m_cam.focus(b); update(); });

    m_flyTimer.setInterval(16);
    connect(&m_flyTimer, &QTimer::timeout, this, &Viewport::flyTick);
}

Viewport::~Viewport()
{
    m_engine.reset();
    m_engineScene.reset();
    // GL objects must be released with the canvas context current.
    if (m_canvas && m_canvas->context())
    {
        m_canvas->makeCurrent();
        releaseGL();
        m_canvas->doneCurrent();
    }
}

void Viewport::update()
{
    QWidget::update();
    if (m_canvas)
        m_canvas->update();
}

void Viewport::markSceneDirty()
{
    m_sceneDirty = true;
    update();
}

QPaintEngine *Viewport::paintEngine() const
{
    return isOrtho() ? QWidget::paintEngine() : nullptr;
}

QSize Viewport::pixelSize() const
{
    return (QSizeF(size()) * devicePixelRatioF()).toSize();
}

QString Viewport::title() const
{
    switch (m_cam.kind)
    {
    case ViewKind::Top:
        return tr("Top (X/Y)");
    case ViewKind::Front:
        return tr("Front (X/Z)");
    case ViewKind::Side:
        return tr("Side (Y/Z)");
    default:
        return tr("3D Perspective");
    }
}

void Viewport::resizeEvent(QResizeEvent *e)
{
    QWidget::resizeEvent(e);
    if (m_canvas)
        m_canvas->setGeometry(rect());
    else
        update();
}

void Viewport::paintEvent(QPaintEvent *)
{
    if (!isOrtho())
        renderEngineFrame();
}

// ---------------------------------------------------------------- 2D views (GL canvas)

void Viewport::initializeGL()
{
    initializeOpenGLFunctions();
    m_prog.addShaderFromSourceCode(QOpenGLShader::Vertex,
                                   "#version 330 core\n"
                                   "layout(location=0) in vec3 aPos;\n"
                                   "layout(location=1) in vec4 aCol;\n"
                                   "uniform mat4 uMvp;\n"
                                   "out vec4 vCol;\n"
                                   "void main(){ vCol = aCol; gl_Position = uMvp * vec4(aPos, 1.0); }\n");
    m_prog.addShaderFromSourceCode(QOpenGLShader::Fragment,
                                   "#version 330 core\n"
                                   "in vec4 vCol;\n"
                                   "out vec4 oCol;\n"
                                   "void main(){ oCol = vCol; }\n");
    if (!m_prog.link())
        m_ctx->log("Viewport shader link failed: " + m_prog.log(), LogLevel::Error);

    // full-screen triangle; the overlay image is premultiplied and stored top row first
    m_overlayProg.addShaderFromSourceCode(QOpenGLShader::Vertex,
                                          "#version 330 core\n"
                                          "out vec2 vUv;\n"
                                          "void main(){ vec2 p = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);\n"
                                          "  vUv = vec2(p.x, 1.0 - p.y); gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0); }\n");
    m_overlayProg.addShaderFromSourceCode(QOpenGLShader::Fragment,
                                          "#version 330 core\n"
                                          "in vec2 vUv;\n"
                                          "uniform sampler2D uTex;\n"
                                          "out vec4 oCol;\n"
                                          "void main(){ oCol = texture(uTex, vUv); }\n");
    if (!m_overlayProg.link())
        m_ctx->log("Viewport overlay shader link failed: " + m_overlayProg.log(), LogLevel::Error);

    m_vao.create();
    m_vbo.create();
    m_sceneVbo.create();
}

void Viewport::releaseGL()
{
    m_vbo.destroy();
    m_sceneVbo.destroy();
    m_vao.destroy();
    m_prog.removeAllShaders();
    m_overlayProg.removeAllShaders();
    if (m_overlayTex)
        glDeleteTextures(1, &m_overlayTex);
    m_overlayTex = 0;
}

void Viewport::drawVerts(const QVector<Vertex> &v, GLenum mode)
{
    if (v.isEmpty())
        return;
    m_vbo.bind();
    m_vbo.allocate(v.constData(), int(v.size() * sizeof(Vertex)));
    m_prog.enableAttributeArray(0);
    m_prog.setAttributeBuffer(0, GL_FLOAT, 0, 3, sizeof(Vertex));
    m_prog.enableAttributeArray(1);
    m_prog.setAttributeBuffer(1, GL_FLOAT, 3 * sizeof(float), 4, sizeof(Vertex));
    glDrawArrays(mode, 0, int(v.size()));
}

void Viewport::drawCachedVerts(int first, int count, GLenum mode)
{
    if (count <= 0)
        return;
    m_sceneVbo.bind();
    m_prog.enableAttributeArray(0);
    m_prog.setAttributeBuffer(0, GL_FLOAT, 0, 3, sizeof(Vertex));
    m_prog.enableAttributeArray(1);
    m_prog.setAttributeBuffer(1, GL_FLOAT, 3 * sizeof(float), 4, sizeof(Vertex));
    glDrawArrays(mode, first, count);
}

void Viewport::rebuildSceneCache()
{
    Batch scene;
    drawScene2D(scene);
    m_sceneLineCount = int(scene.lines.size());
    m_sceneVbo.bind();
    if (!scene.lines.isEmpty())
        m_sceneVbo.allocate(scene.lines.constData(), int(scene.lines.size() * sizeof(Vertex)));
    m_sceneVbo.release();
    m_sceneDirty = false;
}

void Viewport::paintGL()
{
    m_cam.size = size();
    m_cam.update();
    if (m_sceneDirty)
        rebuildSceneCache();

    glClearColor(0.055f, 0.063f, 0.086f, 1.f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    Batch b;
    drawGrid2D(b);
    drawSelection(b);
    if (Tool *t = m_ctx->tools()->current())
        t->draw(this, b);

    {
        QOpenGLVertexArrayObject::Binder vao(&m_vao);
        m_prog.bind();
        m_prog.setUniformValue("uMvp", m_cam.viewProj);
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glDisable(GL_DEPTH_TEST);
        drawVerts(b.tris, GL_TRIANGLES);
        drawCachedVerts(0, m_sceneLineCount, GL_LINES);
        drawVerts(b.lines, GL_LINES);
        drawVerts(b.otris, GL_TRIANGLES);
        drawVerts(b.olines, GL_LINES);
        glDisable(GL_BLEND);
        m_vbo.release();
        m_sceneVbo.release();
        m_prog.release();
    }
    drawOverlayGL();
}

void Viewport::drawOverlayGL()
{
    const qreal dpr = devicePixelRatioF();
    const QSize pixels = pixelSize();
    if (pixels.isEmpty())
        return;
    if (m_overlayImage.size() != pixels)
        m_overlayImage = QImage(pixels, QImage::Format_RGBA8888_Premultiplied);
    m_overlayImage.setDevicePixelRatio(dpr);
    m_overlayImage.fill(Qt::transparent);
    {
        QPainter p(&m_overlayImage);
        paintOverlay(p, true);
    }

    if (!m_overlayTex)
    {
        glGenTextures(1, &m_overlayTex);
        glBindTexture(GL_TEXTURE_2D, m_overlayTex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    }
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, m_overlayTex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    if (m_overlayTexSize != pixels)
    {
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, pixels.width(), pixels.height(), 0, GL_RGBA, GL_UNSIGNED_BYTE, m_overlayImage.constBits());
        m_overlayTexSize = pixels;
    }
    else
    {
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, pixels.width(), pixels.height(), GL_RGBA, GL_UNSIGNED_BYTE, m_overlayImage.constBits());
    }

    QOpenGLVertexArrayObject::Binder vao(&m_vao);
    m_overlayProg.bind();
    m_overlayProg.setUniformValue("uTex", 0);
    glDisable(GL_DEPTH_TEST);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glDisable(GL_BLEND);
    m_overlayProg.release();
    glBindTexture(GL_TEXTURE_2D, 0);
}

void Viewport::drawGrid2D(Batch &b)
{
    const int h = m_cam.axisH(), v = m_cam.axisV(), d = m_cam.axisD();
    float step = float(std::max(1, m_ctx->gridSize()));
    while (step * m_cam.zoom < 7.f)
        step *= 2.f;

    const float halfW = m_cam.size.width() * 0.5f / m_cam.zoom;
    const float halfH = m_cam.size.height() * 0.5f / m_cam.zoom;
    const float x0 = m_cam.center.x() - halfW, x1 = m_cam.center.x() + halfW;
    const float y0 = m_cam.center.y() - halfH, y1 = m_cam.center.y() + halfH;

    auto P = [&](float a, float c)
    { QVector3D p; p[h] = a; p[v] = c; p[d] = 0.f; return p; };
    const QColor minor(255, 255, 255, 18), major(255, 255, 255, 42);

    for (long i = long(std::floor(x0 / step)); i * step <= x1; ++i)
    {
        const float x = i * step;
        if (i == 0)
            continue;
        b.line(P(x, y0), P(x, y1), (i % 8 == 0) ? major : minor);
    }
    for (long i = long(std::floor(y0 / step)); i * step <= y1; ++i)
    {
        const float y = i * step;
        if (i == 0)
            continue;
        b.line(P(x0, y), P(x1, y), (i % 8 == 0) ? major : minor);
    }
    static const QColor axisCol[3] = {QColor(230, 70, 70, 150), QColor(80, 200, 80, 150), QColor(80, 130, 240, 150)};
    b.line(P(0, y0), P(0, y1), axisCol[v]);
    b.line(P(x0, 0), P(x1, 0), axisCol[h]);
}

void Viewport::drawScene2D(Batch &b)
{
    const MapDocument *doc = m_ctx->doc();
    for (const auto &kvp : doc->objects())
    {
        const MapObject &o = kvp.second;
        if (!doc->isVisible(o))
            continue;
        const QColor col = objectColor(o);
        if (o.solid)
        {
            for (const Brush &br : o.worldBrushes())
                b.brushEdges(br, col);
            continue;
        }
        // 2D views show a model as its bounds
        const AABB bb = objectBounds(o);
        const bool hasSprite = spriteImage(entityAsset(o, true)) != nullptr;
        if (!hasSprite)
            b.wireBox(bb, col);
        if (!hasSprite && !entityModel(o))
        {
            const float cp = std::cos(o.angles.x() * kDeg2Rad);
            const QVector3D dir(cp * std::cos(o.angles.y() * kDeg2Rad), cp * std::sin(o.angles.y() * kDeg2Rad), std::sin(o.angles.x() * kDeg2Rad));
            const QVector3D sz = bb.size();
            b.line(o.origin, o.origin + dir * (std::max({sz.x(), sz.y(), sz.z()}) * 0.5f + 12.f), col.lighter(160));
        }
    }
}

// ---------------------------------------------------------------- 3D view (engine)

void Viewport::invalidateEngineAssets()
{
    if (isOrtho())
        return;
    EngineScene::setContentRoot(m_ctx->projectDir());
    if (m_engineScene)
        m_engineScene->reloadAssets();
}

QString Viewport::engineClassFor(const MapObject &o) const
{
    QStringList queue{o.classname};
    QSet<QString> seen;
    while (!queue.isEmpty())
    {
        const QString name = queue.takeFirst();
        if (name.isEmpty() || seen.contains(name))
            continue;
        seen.insert(name);
        if (EngineScene::isRenderClass(name))
            return name;
        if (const ClassDef *def = m_ctx->registry()->resolved(name))
            queue += def->bases;
    }
    return {};
}

void Viewport::rebuildEngineScene()
{
    const MapDocument *doc = m_ctx->doc();
    EngineSceneDesc desc;
    Batch helpers;
    for (const auto &kvp : doc->objects())
    {
        const MapObject &o = kvp.second;
        if (!doc->isVisible(o))
            continue;
        const QColor col = objectColor(o);

        if (o.solid)
        {
            QHash<QString, int> groups; // material ("" + color) -> index in desc.brushes
            for (const Brush &br : o.worldBrushes())
            {
                for (const BrushFace &f : br.faces)
                {
                    if (f.points.size() < 3)
                        continue;
                    const MaterialInfo *info = f.material.isEmpty() ? nullptr : m_ctx->materials()->find(f.material);
                    const QString key = info ? f.material : QString();
                    auto found = groups.constFind(key);
                    int index = found != groups.cend() ? found.value() : -1;
                    if (index < 0)
                    {
                        index = int(desc.brushes.size());
                        groups.insert(key, index);
                        EngineBrushGroup group;
                        group.object = o.id;
                        group.material = key;
                        group.color = col;
                        desc.brushes.push_back(group);
                    }
                    EngineBrushGroup &group = desc.brushes[index];
                    const QSize texSize = info ? m_ctx->materials()->textureSize(f.material) : QSize(64, 64);
                    const QVector3D n = f.normal();
                    const quint32 base = quint32(group.vertices.size() / 8);
                    for (const QVector3D &p : f.points)
                    {
                        const QVector2D uv = f.textureCoord(p, float(texSize.width()), float(texSize.height()));
                        group.vertices << p.x() << p.y() << p.z() << n.x() << n.y() << n.z() << uv.x() << uv.y();
                    }
                    for (int i = 1; i + 1 < f.points.size(); ++i)
                        group.indices << base << base + quint32(i) << base + quint32(i + 1);
                }
                helpers.brushEdges(br, QColor(15, 15, 15, 170));
            }
        }
        else
        {
            const bool hasSprite = spriteImage(entityAsset(o, true)) != nullptr;
            const ModelAsset *model = hasSprite ? nullptr : entityModel(o);
            if (!hasSprite && !model)
            {
                const AABB bb = objectBounds(o);
                desc.boxes.push_back({bb.mn, bb.mx, col.darker(110)});
                helpers.wireBox(bb, col.lighter(150));
                const float cp = std::cos(o.angles.x() * kDeg2Rad);
                const QVector3D dir(cp * std::cos(o.angles.y() * kDeg2Rad), cp * std::sin(o.angles.y() * kDeg2Rad), std::sin(o.angles.x() * kDeg2Rad));
                const QVector3D sz = bb.size();
                helpers.line(o.origin, o.origin + dir * (std::max({sz.x(), sz.y(), sz.z()}) * 0.5f + 12.f), col.lighter(160));
            }
        }

        QString engineClass = engineClassFor(o);
        const bool modelClass = engineClass == "StaticMeshEntity" || engineClass == "SkinnedModelEntity";
        const QString modelPath = o.solid ? QString() : entityAsset(o, false);
        if (engineClass.isEmpty() && !o.solid && entityModel(o))
            engineClass = QStringLiteral("StaticMeshEntity"); // a game class the editor only knows by its model
        if (engineClass.isEmpty())
            continue;
        EngineEntityDesc entity;
        entity.engineClass = engineClass;
        entity.solid = o.solid;
        entity.origin = o.origin;
        entity.angles = o.angles;
        entity.size = o.maxs - o.mins;
        for (auto it = o.kv.cbegin(); it != o.kv.cend(); ++it)
            entity.keyValues.push_back({it.key(), it.value()});
        if ((modelClass || engineClass == "StaticMeshEntity") && !modelPath.isEmpty() &&
            objectValue(o, QStringLiteral("Model")).trimmed().isEmpty())
            entity.keyValues.push_back({QStringLiteral("Model"), modelPath});
        desc.entities.push_back(entity);
    }

    m_engineScene->build(desc, m_ctx->shadingMode() == ShadingMode::Lit     ? EngineShading::Lit
                               : m_ctx->shadingMode() == ShadingMode::Unlit ? EngineShading::Unlit
                                                                            : EngineShading::Shaded);
    m_sceneDebug = {};
    appendDebug(m_sceneDebug, helpers.lines, false, 0.f);
    m_sceneDirty = false;
}

void Viewport::renderEngineFrame()
{
    if (m_engineFailed || !isVisible())
        return;
    const QSize pixels = pixelSize();
    if (pixels.isEmpty())
        return;
    if (!m_engine)
    {
        gLogContext = m_ctx;
        EngineView::setLogSink([](const QString &text)
                               { QMetaObject::invokeMethod(qApp, [text]
                                                           { if (gLogContext) gLogContext->log(QStringLiteral("Engine: ") + text); }, Qt::QueuedConnection); });
        EngineScene::setContentRoot(m_ctx->projectDir());
        m_engine = std::make_unique<EngineView>();
        QString error;
        if (!m_engine->init(quintptr(winId()), EngineView::nativeDisplay(), pixels, &error))
        {
            m_engine.reset();
            m_engineFailed = true;
            m_ctx->log(tr("3D view: %1").arg(error), LogLevel::Error);
            return;
        }
        m_frameClock.start();
    }
    m_engine->resize(pixels);
    if (!m_engineScene)
        m_engineScene = std::make_unique<EngineScene>();

    m_cam.size = size();
    m_cam.update();
    if (m_sceneDirty)
        rebuildEngineScene();

    const float aspect = float(std::max(1, width())) / float(std::max(1, height()));
    EngineViewCamera camera;
    camera.position = m_cam.pos;
    camera.yawDegrees = m_cam.yaw;
    camera.pitchDegrees = m_cam.pitch;
    camera.fovYDegrees = std::min(2.f * std::atan(std::tan(m_cam.fovH * kDeg2Rad * 0.5f) / aspect) / kDeg2Rad, 150.f);
    const float dt = std::min(0.1f, float(m_frameClock.restart()) / 1000.f);
    m_engineScene->prepareFrame(camera, dt);

    Batch b;
    drawGrid3D(b);
    drawSelection(b);
    if (Tool *t = m_ctx->tools()->current())
        t->draw(this, b);
    EngineDebugGeometry debug = m_sceneDebug;
    appendDebug(debug, b.tris, true, 0.f);
    appendDebug(debug, b.lines, false, 0.f);
    appendDebug(debug, b.otris, true, 1.f);
    appendDebug(debug, b.olines, false, 1.f);

    const qreal dpr = devicePixelRatioF();
    if (m_overlayImage.size() != pixels)
        m_overlayImage = QImage(pixels, QImage::Format_RGBA8888_Premultiplied);
    m_overlayImage.setDevicePixelRatio(dpr);
    m_overlayImage.fill(Qt::transparent);
    {
        QPainter p(&m_overlayImage);
        paintOverlay(p, false);
    }
    EngineView::Overlay overlay;
    const QRect painted = paintedBounds(m_overlayImage);
    if (!painted.isEmpty())
    {
        overlay.image = m_overlayImage.copy(painted);
        overlay.image.setDevicePixelRatio(1.0);
        overlay.position = painted.topLeft();
    }
    if (m_ctx->activeViewport() == this)
    {
        const int w = pixels.width(), h = pixels.height(), t = std::max(1, int(std::round(2 * dpr)));
        overlay.solidRects = {QRect(0, 0, w, t), QRect(0, h - t, w, t), QRect(0, t, t, h - 2 * t), QRect(w - t, t, t, h - 2 * t)};
        overlay.solidColor = QColor(245, 181, 74, 210);
    }
    m_engine->render(*m_engineScene, debug, overlay);

    const QString fatal = m_engine->fatalError();
    if (!fatal.isEmpty() && !m_engineErrorReported)
    {
        m_engineErrorReported = true;
        m_ctx->log(tr("3D view: %1").arg(fatal), LogLevel::Error);
    }
    if (m_engineScene->hasAnimatedContent() && !m_animationTimer.isActive())
        m_animationTimer.start(std::max(0, 16 - int(m_frameClock.elapsed())));
}

// ---------------------------------------------------------------- shared

QColor Viewport::objectColor(const MapObject &o) const
{
    if (!o.classname.isEmpty())
    {
        if (const ClassDef *d = m_ctx->registry()->resolved(o.classname))
        {
            if (d->hasColor)
                return d->color;
        }
        return o.solid ? QColor(0, 120, 220) : QColor(255, 0, 255);
    }
    return o.solid ? QColor(190, 190, 195) : QColor(80, 160, 255);
}

QString Viewport::assetPath(const QString &path) const
{
    if (path.isEmpty())
        return {};
    const QFileInfo info(path);
    return QDir::cleanPath(info.isAbsolute() ? info.absoluteFilePath()
                                             : QDir(m_ctx->projectDir()).absoluteFilePath(path));
}

QString Viewport::entityAsset(const MapObject &o, bool sprite) const
{
    const QString objectPath = objectValue(o, sprite ? QStringLiteral("sprite") : QStringLiteral("model")).trimmed();
    if (!objectPath.isEmpty())
        return objectPath;
    if (const ClassDef *def = m_ctx->registry()->resolved(o.classname))
        return sprite ? def->sprite : def->model;
    return {};
}

const ModelAsset *Viewport::entityModel(const MapObject &o) const
{
    if (o.solid)
        return nullptr;
    return m_ctx->models()->find(entityAsset(o, false));
}

AABB Viewport::objectBounds(const MapObject &o) const
{
    if (const ModelAsset *model = entityModel(o))
    {
        const AABB bounds = ModelCache::worldBounds(*model, ModelCache::placement(o));
        if (bounds.valid())
            return bounds;
    }
    return o.worldBounds();
}

const QImage *Viewport::spriteImage(const QString &path)
{
    const QString resolved = assetPath(path);
    if (resolved.isEmpty())
        return nullptr;
    auto found = m_spriteCache.constFind(resolved);
    if (found != m_spriteCache.cend())
        return &found.value();
    if (m_failedSprites.contains(resolved))
        return nullptr;

    const QString suffix = QFileInfo(resolved).suffix().toLower();
    if (suffix != "png" && suffix != "jpg" && suffix != "jpeg" && suffix != "bmp")
    {
        m_failedSprites.insert(resolved);
        m_ctx->log(tr("Unsupported sprite image format (PNG, JPEG, or BMP only): %1").arg(resolved),
                   LogLevel::Warning);
        return nullptr;
    }
    QImage image(resolved);
    if (image.isNull())
    {
        m_failedSprites.insert(resolved);
        m_ctx->log(tr("Could not load sprite image (PNG, JPEG, or BMP): %1").arg(resolved), LogLevel::Warning);
        return nullptr;
    }
    m_spriteCache.insert(resolved, image);
    return &m_spriteCache[resolved];
}

void Viewport::drawGrid3D(Batch &b)
{
    const float s = float(std::max(64, m_ctx->gridSize()));
    const float R = 2048.f;
    const QColor minor(255, 255, 255, 26), major(255, 255, 255, 60);
    for (float t = -R; t <= R; t += s)
    {
        const bool mj = std::fmod(std::abs(t), 512.f) < 0.01f;
        b.line({t, -R, 0}, {t, R, 0}, mj ? major : minor);
        b.line({-R, t, 0}, {R, t, 0}, mj ? major : minor);
    }
    b.line({-R, 0, 0}, {R, 0, 0}, QColor(230, 70, 70, 200));
    b.line({0, -R, 0}, {0, R, 0}, QColor(80, 200, 80, 200));
    b.line({0, 0, 0}, {0, 0, R}, QColor(80, 130, 240, 200));
}

void Viewport::drawSelection(Batch &b)
{
    const MapDocument *doc = m_ctx->doc();
    const bool ortho = isOrtho();
    for (ObjectId id : doc->selection())
    {
        const MapObject *o = doc->find(id);
        if (!o || !doc->isVisible(*o))
            continue;
        const AABB bb = objectBounds(*o);
        if (o->solid)
        {
            for (const Brush &br : o->worldBrushes())
            {
                b.brushEdges(br, ortho ? QColor(255, 70, 50) : kOrange, true);
                if (!ortho)
                    b.brushFaces(br, QColor(kOrange.red(), kOrange.green(), kOrange.blue(), 50), true, false);
            }
        }
        else
        {
            b.wireBox(bb, ortho ? QColor(255, 70, 50) : kOrange, true);
            if (!ortho)
                b.solidBox(bb, QColor(kOrange.red(), kOrange.green(), kOrange.blue(), 55), true);
        }
        for (const Connection &c : o->outputs)
        {
            if (const MapObject *target = doc->findByGuid(c.target))
                b.line(o->origin, target->origin, QColor(80, 220, 255), true);
        }
    }
}

void Viewport::paintOverlay(QPainter &p, bool border)
{
    p.setRenderHint(QPainter::TextAntialiasing);
    QFont f = font();
    f.setPointSize(9);
    p.setFont(f);

    auto pill = [&p](const QPointF &at, const QString &text, const QColor &fg, bool accent)
    {
        const QFontMetrics fm(p.font());
        const QRectF r(at.x(), at.y(), fm.horizontalAdvance(text) + 14, fm.height() + 6);
        p.save();
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(accent ? QPen(QColor(245, 181, 74, 210), 1) : Qt::NoPen);
        p.setBrush(QColor(11, 13, 18, 205));
        p.drawRoundedRect(r, 6, 6);
        p.setPen(fg);
        p.drawText(r, Qt::AlignCenter, text);
        p.restore();
        return r;
    };
    const bool active = m_ctx->activeViewport() == this;
    QString heading = title();
    if (!isOrtho())
    {
        const ShadingMode mode = m_ctx->shadingMode();
        heading += mode == ShadingMode::Lit ? tr(" - Lit") : mode == ShadingMode::Unlit ? tr(" - Unlit") : tr(" - Shaded");
    }
    pill(QPointF(6, 6), heading, active ? QColor(255, 217, 154) : QColor(223, 226, 232), active);

    if (isOrtho())
    {
        const QString info = tr("Grid %1   Zoom %2%").arg(m_ctx->gridSize()).arg(int(m_cam.zoom * 100));
        pill(QPointF(6, height() - QFontMetrics(p.font()).height() - 12), info, QColor(190, 195, 205), false);
        if (m_cam.zoom >= 0.25f)
        {
            p.setPen(QColor(220, 220, 220, 170));
            for (const auto &kvp : m_ctx->doc()->objects())
            {
                const MapObject &o = kvp.second;
                if (o.solid || !m_ctx->doc()->isVisible(o))
                    continue;
                QPointF s;
                if (!m_cam.project(o.worldBounds().corner(1), s))
                    continue;
                p.drawText(QPointF(s.x() + 4, s.y() + 12), o.name.isEmpty() ? o.classname : o.name);
            }
        }
    }
    else
    {
        pill(QPointF(6, height() - QFontMetrics(p.font()).height() - 12), tr("Speed %1").arg(int(m_moveSpeed)), QColor(190, 195, 205), false);
    }
    const QMatrix4x4 inverseView = m_cam.view.inverted();
    const QVector3D right = inverseView.mapVector({1.f, 0.f, 0.f}).normalized();
    const QVector3D up = inverseView.mapVector({0.f, 1.f, 0.f}).normalized();
    for (const auto &entry : m_ctx->doc()->objects())
    {
        const MapObject &object = entry.second;
        if (object.solid || !m_ctx->doc()->isVisible(object))
            continue;
        const QImage *image = spriteImage(entityAsset(object, true));
        if (!image || image->height() <= 0)
            continue;
        const QVector3D half = object.worldBounds().size() * 0.5f;
        const float span = std::max({half.x(), half.y(), half.z(), 8.f}) * 2.f;
        QPointF center, rightPoint, upPoint;
        if (!m_cam.project(object.origin, center) ||
            !m_cam.project(object.origin + right * (span * 0.5f), rightPoint) ||
            !m_cam.project(object.origin + up * (span * 0.5f), upPoint))
            continue;
        float width = std::max(8.f, float(QLineF(center, rightPoint).length() * 2.0));
        float height = std::max(8.f, float(QLineF(center, upPoint).length() * 2.0));
        const float aspect = float(image->width()) / float(image->height());
        if (aspect > 1.f)
            width *= aspect;
        else
            height /= aspect;
        p.drawImage(QRectF(center.x() - width * 0.5f, center.y() - height * 0.5f, width, height), *image);
    }
    if (active && border)
    {
        p.setPen(QPen(QColor(245, 181, 74, 210), 2));
        p.setBrush(Qt::NoBrush);
        p.drawRect(rect().adjusted(1, 1, -1, -1));
    }
    if (Tool *t = m_ctx->tools()->current())
        t->paintOverlay(this, p);
}

ObjectId Viewport::pickObject(const QPointF &pt) const
{
    const Ray r = m_cam.ray(pt);
    const int h = m_cam.axisH(), v = m_cam.axisV();
    float best = 1e30f;
    ObjectId id = 0;
    for (const auto &kvp : m_ctx->doc()->objects())
    {
        const MapObject &o = kvp.second;
        if (!m_ctx->doc()->isVisible(o))
            continue;
        const ModelAsset *model = entityModel(o);
        const AABB bb = model ? objectBounds(o) : o.worldBounds();
        float t = 0.f;
        if (model ? !bb.intersect(r, &t) : !o.intersectRay(r, &t))
            continue;
        // 2D: prefer the smallest footprint so small objects inside big ones stay clickable.
        const float score = isOrtho() ? bb.size()[h] * bb.size()[v] : t;
        if (score < best)
        {
            best = score;
            id = o.id;
        }
    }
    return id;
}

bool Viewport::planePoint(const QPointF &p, int axis, float value, QVector3D &out) const
{
    const Ray r = m_cam.ray(p);
    if (std::abs(r.dir[axis]) < 1e-6f)
        return false;
    const float t = (value - r.origin[axis]) / r.dir[axis];
    if (!isOrtho() && t < 0.f)
        return false;
    out = r.origin + r.dir * t;
    return true;
}

bool Viewport::pickPoint(const QPointF &p, QVector3D &out) const
{
    if (isOrtho())
        return planePoint(p, m_cam.axisD(), 0.f, out);
    const Ray r = m_cam.ray(p);
    float best = 1e30f;
    bool hit = false;
    for (const auto &kvp : m_ctx->doc()->objects())
    {
        if (!m_ctx->doc()->isVisible(kvp.second))
            continue;
        float t;
        if (kvp.second.intersectRay(r, &t) && t < best && t > 0.f)
        {
            best = t;
            hit = true;
        }
    }
    if (hit)
    {
        out = r.origin + r.dir * best;
        return true;
    }
    return planePoint(p, 2, 0.f, out);
}

void Viewport::enterEvent(QEnterEvent *e)
{
    QWidget::enterEvent(e);
    setFocus();
}

void Viewport::focusOutEvent(QFocusEvent *e)
{
    QWidget::focusOutEvent(e);

    m_keys.clear();
    m_space = false;
    m_flyTimer.stop();
    // Switching to another application mid-drag can swallow the mouse release; abort cleanly so
    // the tool doesn't stay "busy" and block undo.
    if (e->reason() == Qt::ActiveWindowFocusReason)
        if (Tool *t = m_ctx->tools()->current(); t && t->isBusy())
            t->cancel();

    if (m_look)
    {
        m_look = false;
        m_flyTimer.stop();
        unsetCursor();
    }

    if (m_pan)
    {
        m_pan = false;
        unsetCursor();
    }
}

void Viewport::mousePressEvent(QMouseEvent *e)
{
    m_ctx->setActiveViewport(this);
    setFocus();

    m_lastPos = e->pos();

    if (!isOrtho() && e->button() == Qt::RightButton)
    {
        m_look = true;
        m_lookAnchorGlobal = e->globalPosition().toPoint();
        setCursor(Qt::BlankCursor);
        m_clock.restart();
        m_flyTimer.start();
        return;
    }

    if (isOrtho() &&
        (e->button() == Qt::MiddleButton ||
         e->button() == Qt::RightButton ||
         (e->button() == Qt::LeftButton && m_space)))
    {
        m_pan = true;
        setCursor(Qt::ClosedHandCursor);
        return;
    }

    if (Tool *t = m_ctx->tools()->current())
        t->mousePress(this, e);
}

void Viewport::mouseDoubleClickEvent(QMouseEvent *e) { mousePressEvent(e); }

void Viewport::dragEnterEvent(QDragEnterEvent *e)
{
    m_drop.reset(AssetDrop::create(m_ctx, this, e->mimeData()));
    if (!m_drop)
        return;
    e->setDropAction(Qt::CopyAction);
    e->accept();
    m_ctx->setActiveViewport(this);
    m_drop->move(e->position(), QApplication::keyboardModifiers() & Qt::ShiftModifier);
}

void Viewport::dragMoveEvent(QDragMoveEvent *e)
{
    if (!m_drop)
        return;
    e->setDropAction(Qt::CopyAction);
    e->accept();
    m_drop->move(e->position(), QApplication::keyboardModifiers() & Qt::ShiftModifier);
}

void Viewport::dragLeaveEvent(QDragLeaveEvent *)
{
    m_drop.reset(); // reverts the preview
}

void Viewport::dropEvent(QDropEvent *e)
{
    if (!m_drop)
        return;
    e->setDropAction(Qt::CopyAction);
    e->accept();
    m_drop->commit(e->position(), QApplication::keyboardModifiers() & Qt::ShiftModifier);
    m_drop.reset();
    setFocus();
}

void Viewport::mouseMoveEvent(QMouseEvent *e)
{
    if (isOrtho())
    {
        QVector3D w;

        if (planePoint(e->position(), m_cam.axisD(), 0.f, w))
        {
            const char *names = "XYZ";

            m_ctx->setCursorText(
                QString("%1 %2   %3 %4")
                    .arg(names[m_cam.axisH()])
                    .arg(int(std::round(w[m_cam.axisH()])))
                    .arg(names[m_cam.axisV()])
                    .arg(int(std::round(w[m_cam.axisV()]))));
        }
    }

    if (m_look)
    {
        const QPoint delta =
            e->globalPosition().toPoint() - m_lookAnchorGlobal;
        QCursor::setPos(m_lookAnchorGlobal);

        if (!delta.isNull())
        {
            constexpr float sensitivity = 0.15f;

            m_cam.yaw -= float(delta.x()) * sensitivity;
            m_cam.pitch = std::clamp(
                m_cam.pitch - float(delta.y()) * sensitivity,
                -89.f,
                89.f);

            update();
        }

        return;
    }

    if (m_pan)
    {
        const QPoint current = e->pos();
        const QPoint delta = current - m_lastPos;
        m_lastPos = current;

        m_cam.center -= QVector2D(
            float(delta.x()) / m_cam.zoom,
            -float(delta.y()) / m_cam.zoom);

        update();
        return;
    }

    if (Tool *t = m_ctx->tools()->current())
        t->mouseMove(this, e);
}

void Viewport::mouseReleaseEvent(QMouseEvent *e)
{
    if (m_look && e->button() == Qt::RightButton)
    {
        m_look = false;
        m_flyTimer.stop();
        unsetCursor();
        return;
    }

    if (m_pan)
    {
        m_pan = false;
        unsetCursor();
        return;
    }

    if (Tool *t = m_ctx->tools()->current())
        t->mouseRelease(this, e);
}

void Viewport::wheelEvent(QWheelEvent *e)
{
    const float steps = e->angleDelta().y() / 120.f;
    if (isOrtho())
    {
        QVector3D before;
        planePoint(e->position(), m_cam.axisD(), 0.f, before);
        m_cam.zoom = std::clamp(m_cam.zoom * std::pow(1.2f, steps), 0.01f, 32.f);
        m_cam.update();
        QVector3D after;
        if (planePoint(e->position(), m_cam.axisD(), 0.f, after))
        {
            m_cam.center += QVector2D(before[m_cam.axisH()] - after[m_cam.axisH()],
                                      before[m_cam.axisV()] - after[m_cam.axisV()]);
        }
    }
    else
    {
        m_moveSpeed = std::clamp(m_moveSpeed * std::pow(1.2f, steps), 50.f, 5000.f);
    }
    update();
}

void Viewport::keyPressEvent(QKeyEvent *e)
{
    if (e->key() == Qt::Key_Space && isOrtho())
    {
        m_space = true;
        setCursor(m_look ? Qt::BlankCursor : Qt::OpenHandCursor);
    }
    if (!e->isAutoRepeat())
        m_keys.insert(e->key());
    if (Tool *t = m_ctx->tools()->current())
        t->keyPress(this, e);
    QWidget::keyPressEvent(e);
}

void Viewport::keyReleaseEvent(QKeyEvent *e)
{
    if (e->key() == Qt::Key_Space && !e->isAutoRepeat())
    {
        m_space = false;
        if (m_look)
            setCursor(Qt::BlankCursor);
        else
            unsetCursor();
    }
    if (!e->isAutoRepeat())
        m_keys.remove(e->key());
    QWidget::keyReleaseEvent(e);
}

void Viewport::flyTick()
{
    const float dt = std::min(0.05f, m_clock.restart() / 1000.f);
    QVector3D move;
    const QVector3D fwd = m_cam.forward(), right = m_cam.right();
    if (m_keys.contains(Qt::Key_W))
        move += fwd;
    if (m_keys.contains(Qt::Key_S))
        move -= fwd;
    if (m_keys.contains(Qt::Key_D))
        move += right;
    if (m_keys.contains(Qt::Key_A))
        move -= right;
    if (m_keys.contains(Qt::Key_E) || m_keys.contains(Qt::Key_Space))
        move += QVector3D(0, 0, 1);
    if (m_keys.contains(Qt::Key_Q) || m_keys.contains(Qt::Key_C))
        move -= QVector3D(0, 0, 1);
    if (move.isNull())
        return;
    m_cam.pos += move.normalized() * m_moveSpeed * dt;
    update();
}
