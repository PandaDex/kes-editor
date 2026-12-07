#pragma once

#include "MaterialSettings.h"
#include "engineview/EngineWidget.h"

#include <QPoint>
#include <QTimer>

namespace sne {

enum class PreviewShape { Sphere, Cube, Plane, Torus };

// The material on a preview shape, drawn by the engine with the compiled graph shader.
class PreviewWidget : public EngineWidget {
    Q_OBJECT
public:
    explicit PreviewWidget(QWidget* parent = nullptr);
    ~PreviewWidget() override;

    // Absolute .slang path with the engine binaries beside it (PreviewCompiler::compiled).
    void setShader(const QString& sourcePath);
    void setShape(PreviewShape shape);
    // Texture paths are content-relative, like in a .mat.
    void setMaterial(const MaterialSettings& material);
    void setContentRoot(const QString& root);
    void setAnimated(bool animated);

protected:
    void prepareFrame(float dt, EngineDebugGeometry& debug, EngineView::Overlay& overlay) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void wheelEvent(QWheelEvent* e) override;

private:
    void rebuild();

    QString m_shaderPath;
    PreviewShape m_shape = PreviewShape::Sphere;
    MaterialSettings m_material;
    bool m_dirty = true;
    bool m_meshDirty = true;
    bool m_stageReady = false;
    quint32 m_mesh = 0;
    quint32 m_shader = 0;
    QString m_shaderHandlePath;

    float m_yaw = 0.6f;
    float m_pitch = 0.3f;
    float m_distance = 3.6f;
    QPoint m_lastMouse;
    QTimer m_frameTimer;
};

} // namespace sne
