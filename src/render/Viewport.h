#pragma once
#include "core/MapObject.h"
#include "render/Batch.h"
#include "render/Camera.h"
#include "engineview/EngineSceneDesc.h"
#include <QElapsedTimer>
#include <QHash>
#include <QImage>
#include <QOpenGLBuffer>
#include <QOpenGLFunctions>
#include <QOpenGLShaderProgram>
#include <QOpenGLVertexArrayObject>
#include <QPoint>
#include <QSet>
#include <QTimer>
#include <QWidget>
#include <memory>

class AssetDrop;
class EditorContext;
class EngineScene;
class EngineView;
class ViewportCanvas;
struct ModelAsset;

class QMimeData;
class QPainter;

// The 3D view is a native window the engine renderer presents into; the 2D views draw
// their lines with GL on a child canvas.
class Viewport : public QWidget, protected QOpenGLFunctions
{
    Q_OBJECT
public:
    Viewport(EditorContext *ctx, ViewKind kind, QWidget *parent = nullptr);
    ~Viewport() override;

    Camera &camera() { return m_cam; }
    const Camera &camera() const { return m_cam; }
    ViewKind kind() const { return m_cam.kind; }
    bool isOrtho() const { return m_cam.isOrtho(); }
    bool isLooking() const { return m_look; }
    QString title() const;

    ObjectId pickObject(const QPointF &p) const;
    bool planePoint(const QPointF &p, int axis, float value, QVector3D &out) const;
    bool pickPoint(const QPointF &p, QVector3D &out) const;

    // Hides QWidget::update so the 2D canvas repaints too.
    void update();

    QPaintEngine *paintEngine() const override;

protected:
    void paintEvent(QPaintEvent *) override;
    void resizeEvent(QResizeEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;
    void wheelEvent(QWheelEvent *) override;
    void keyPressEvent(QKeyEvent *) override;
    void keyReleaseEvent(QKeyEvent *) override;
    void enterEvent(QEnterEvent *) override;
    void focusOutEvent(QFocusEvent *) override;
    void mouseDoubleClickEvent(QMouseEvent *) override;
    void dragEnterEvent(QDragEnterEvent *) override;
    void dragMoveEvent(QDragMoveEvent *) override;
    void dropEvent(QDropEvent *) override;
    void dragLeaveEvent(QDragLeaveEvent *) override;
    bool focusNextPrevChild(bool) override { return false; } // Tab belongs to the tools

private:
    friend class ViewportCanvas;

    // 2D (GL canvas)
    void initializeGL();
    void paintGL();
    void releaseGL();
    void drawVerts(const QVector<Vertex> &v, GLenum mode);
    void drawCachedVerts(int first, int count, GLenum mode);
    void rebuildSceneCache();
    void drawGrid2D(Batch &b);
    void drawScene2D(Batch &b);
    void drawOverlayGL();

    // 3D (engine)
    void renderEngineFrame();
    void rebuildEngineScene();
    void invalidateEngineAssets();
    QSize pixelSize() const;

    void drawGrid3D(Batch &b);
    void drawSelection(Batch &b);
    void paintOverlay(QPainter &p, bool border);
    void flyTick();
    void markSceneDirty();
    QColor objectColor(const MapObject &o) const;
    QString assetPath(const QString &path) const;
    const ModelAsset *entityModel(const MapObject &o) const;
    AABB objectBounds(const MapObject &o) const;
    const QImage *spriteImage(const QString &path);
    QString entityAsset(const MapObject &o, bool sprite) const;
    QString engineClassFor(const MapObject &o) const;

    EditorContext *m_ctx;
    Camera m_cam;
    bool m_sceneDirty = true;
    QImage m_overlayImage;

    ViewportCanvas *m_canvas = nullptr;
    QOpenGLShaderProgram m_prog;
    // Screen-space labels/sprites are painted with the raster engine and drawn as one quad:
    // starting a QPainter on the GL surface costs ~10 ms per frame.
    QOpenGLShaderProgram m_overlayProg;
    GLuint m_overlayTex = 0;
    QSize m_overlayTexSize;
    QOpenGLVertexArrayObject m_vao;
    QOpenGLBuffer m_vbo{QOpenGLBuffer::VertexBuffer};
    QOpenGLBuffer m_sceneVbo{QOpenGLBuffer::VertexBuffer};
    int m_sceneLineCount = 0;

    std::unique_ptr<EngineView> m_engine;
    std::unique_ptr<EngineScene> m_engineScene;
    EngineDebugGeometry m_sceneDebug;
    bool m_engineFailed = false;
    bool m_engineErrorReported = false;
    QElapsedTimer m_frameClock;
    QTimer m_animationTimer;

    QPoint m_lastPos;
    QPoint m_lookAnchorGlobal;
    bool m_look = false, m_pan = false, m_space = false;
    float m_moveSpeed = 500.f;
    QSet<int> m_keys;
    QHash<QString, QImage> m_spriteCache;
    QSet<QString> m_failedSprites;
    QTimer m_flyTimer;
    QElapsedTimer m_clock;
    std::unique_ptr<AssetDrop> m_drop;
};
