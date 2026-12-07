#include "PreviewWidget.h"

#include "engineview/EngineScene.h"
#include "engineview/EngineSceneState.h"

#include <QMouseEvent>
#include <QVector3D>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>
#include <functional>

namespace sne {

namespace {

constexpr float kPi = 3.14159265f;

struct ShapeBuilder {
    MeshData mesh;

    using Surface = std::function<void(float u, float v, QVector3D& position, QVector3D& normal)>;

    void addGrid(int columns, int rows, const Surface& surface)
    {
        const uint32_t base = uint32_t(mesh.vertices.size());
        for (int y = 0; y <= rows; ++y) {
            for (int x = 0; x <= columns; ++x) {
                const float u = float(x) / columns, v = float(y) / rows;
                QVector3D p, n;
                surface(u, v, p, n);
                mesh.vertices.push_back({p.x(), p.y(), p.z(), n.x(), n.y(), n.z(), u, v, 1, 1, 1, 1});
            }
        }
        const uint32_t stride = uint32_t(columns + 1);
        for (int y = 0; y < rows; ++y) {
            for (int x = 0; x < columns; ++x) {
                const uint32_t i = base + uint32_t(y) * stride + uint32_t(x);
                addTriangle(i, i + stride, i + 1);
                addTriangle(i + 1, i + stride, i + stride + 1);
            }
        }
    }

    // Winds every triangle to face along its normals (cross(b - a, c - a) . n > 0 is
    // front-facing in the engine's left-handed space too).
    void addTriangle(uint32_t a, uint32_t b, uint32_t c)
    {
        auto pos = [&](uint32_t i) { return QVector3D(mesh.vertices[i].px, mesh.vertices[i].py, mesh.vertices[i].pz); };
        const QVector3D face = QVector3D::crossProduct(pos(b) - pos(a), pos(c) - pos(a));
        if (face.lengthSquared() < 1e-12f) return;
        const MeshVertex& va = mesh.vertices[a];
        if (QVector3D::dotProduct(face, QVector3D(va.nx, va.ny, va.nz)) < 0.0f) std::swap(b, c);
        mesh.indices.insert(mesh.indices.end(), {a, b, c});
    }
};

MeshData buildShape(PreviewShape shape)
{
    ShapeBuilder b;
    switch (shape) {
    case PreviewShape::Sphere:
        b.addGrid(96, 64, [](float u, float v, QVector3D& p, QVector3D& n) {
            const float theta = u * 2.0f * kPi, phi = v * kPi;
            n = QVector3D(std::sin(phi) * std::cos(theta), std::cos(phi), std::sin(phi) * std::sin(theta));
            p = n;
        });
        break;
    case PreviewShape::Cube: {
        const QVector3D faces[6][3] = {
            {{0, 0, 1}, {1, 0, 0}, {0, 1, 0}},   {{0, 0, -1}, {-1, 0, 0}, {0, 1, 0}}, {{1, 0, 0}, {0, 0, -1}, {0, 1, 0}},
            {{-1, 0, 0}, {0, 0, 1}, {0, 1, 0}},  {{0, 1, 0}, {1, 0, 0}, {0, 0, -1}},  {{0, -1, 0}, {1, 0, 0}, {0, 0, 1}},
        };
        for (const auto& f : faces) {
            b.addGrid(1, 1, [&f](float u, float v, QVector3D& p, QVector3D& n) {
                n = f[0];
                p = (f[0] + f[1] * (u * 2.0f - 1.0f) + f[2] * (1.0f - v * 2.0f)) * 0.75f;
            });
        }
        break;
    }
    case PreviewShape::Plane:
        b.addGrid(1, 1, [](float u, float v, QVector3D& p, QVector3D& n) {
            n = QVector3D(0, 0, -1); // faces the default camera
            p = QVector3D(u * 2.4f - 1.2f, 1.2f - v * 2.4f, 0);
        });
        break;
    case PreviewShape::Torus:
        b.addGrid(128, 48, [](float u, float v, QVector3D& p, QVector3D& n) {
            const float a = u * 2.0f * kPi, c = v * 2.0f * kPi;
            const QVector3D ring(std::cos(a), 0, std::sin(a));
            n = ring * std::cos(c) + QVector3D(0, std::sin(c), 0);
            p = ring * 0.85f + n * 0.38f;
        });
        break;
    }
    return b.mesh;
}

} // namespace

PreviewWidget::PreviewWidget(QWidget* parent) : EngineWidget(parent)
{
    setMinimumSize(160, 160);
    m_frameTimer.setInterval(16);
    m_frameTimer.setTimerType(Qt::PreciseTimer);
    connect(&m_frameTimer, &QTimer::timeout, this, [this] { update(); });
}

PreviewWidget::~PreviewWidget() = default;

void PreviewWidget::setShader(const QString& sourcePath)
{
    m_shaderPath = sourcePath;
    m_dirty = true;
    update();
}

void PreviewWidget::setShape(PreviewShape shape)
{
    m_shape = shape;
    m_meshDirty = true;
    m_dirty = true;
    update();
}

void PreviewWidget::setMaterial(const MaterialSettings& material)
{
    m_material = material;
    m_dirty = true;
    update();
}

void PreviewWidget::setContentRoot(const QString& root)
{
    EngineScene::setContentRoot(root);
    EngineSceneState& s = engineState();
    s.assets.Clear(); // textures resolve against the new root
    m_mesh = 0;
    m_shader = 0;
    m_meshDirty = true;
    m_dirty = true;
    update();
}

void PreviewWidget::setAnimated(bool animated)
{
    if (animated) m_frameTimer.start();
    else m_frameTimer.stop();
}

void PreviewWidget::rebuild()
{
    EngineSceneState& s = engineState();
    if (!m_stageReady) {
        SkySettings& sky = s.scene.GetSky();
        sky.active = true;
        Light key;
        key.type = LightType::Directional;
        key.intensity = 2.5f;
        key.castShadows = false;
        key.transform.rotation = {-0.7f, 2.4f, 0.0f};
        s.scene.CreateLight(key);
        Light fill;
        fill.type = LightType::Directional;
        fill.intensity = 0.6f;
        fill.color[0] = 0.7f;
        fill.color[1] = 0.8f;
        fill.color[2] = 1.0f;
        fill.transform.rotation = {-0.2f, -0.8f, 0.0f};
        s.scene.CreateLight(fill);
        s.scene.GetPostProcessDefaults().autoExposure = false;
        s.scene.ResolvePostProcess();
        m_stageReady = true;
    }

    if (m_meshDirty || m_mesh == 0) {
        if (m_mesh == 0)
            m_mesh = s.assets.CreateMesh(buildShape(m_shape));
        else
            s.assets.UpdateMesh(m_mesh, buildShape(m_shape));
        m_meshDirty = false;
    }

    const MaterialSettings& m = m_material;
    MaterialData material;
    for (int i = 0; i < 4; ++i) material.baseColor[i] = float(m.baseColor[size_t(i)]);
    for (int i = 0; i < 3; ++i) material.emissiveColor[i] = float(m.emissive[size_t(i)]);
    material.emissiveIntensity = float(m.emissiveIntensity);
    material.metallic = float(m.metallic);
    material.roughness = float(m.roughness);
    material.normalScale = float(m.normalScale);
    material.occlusionStrength = float(m.occlusionStrength);
    material.alphaCutoff = float(m.alphaCutoff);
    material.flags = (m.lit ? MaterialFlag_Lit : 0u) | (m.transparent ? MaterialFlag_Transparent : 0u) |
                     (m.doubleSided ? MaterialFlag_DoubleSided : 0u) | (m.castShadows ? MaterialFlag_CastShadows : 0u);
    std::string* paths[MaterialSlotCount] = {&material.baseTexturePath, &material.normalTexturePath,
                                             &material.metallicRoughnessTexturePath, &material.occlusionTexturePath,
                                             &material.emissiveTexturePath};
    for (int i = 0; i < MaterialSlotCount; ++i) *paths[i] = m.textures[size_t(i)].toStdString();
    if (!m_shaderPath.isEmpty() && (m_shader == 0 || m_shaderHandlePath != m_shaderPath)) {
        ShaderData shader;
        shader.name = "Shader Graph preview";
        shader.vertexShaderFile = shader.pixelShaderFile = m_shaderPath.toStdString();
        m_shader = s.assets.CreateShader(shader);
        m_shaderHandlePath = m_shaderPath;
    }
    material.shader = m_shaderPath.isEmpty() ? 0 : m_shader;

    while (!s.scene.GetObjects().empty())
        s.scene.RemoveObject(s.scene.GetObjects().back().id);
    SceneObject object;
    object.mesh = m_mesh;
    object.material = s.assets.CreateMaterial(material);
    object.occluder = OccluderMode::Never;
    s.scene.CreateObject(object);
    m_dirty = false;
}

void PreviewWidget::prepareFrame(float, EngineDebugGeometry&, EngineView::Overlay&)
{
    if (m_dirty) rebuild();
    EngineSceneState& s = engineState();
    const QVector3D eye = QVector3D(std::sin(m_yaw) * std::cos(m_pitch), std::sin(m_pitch), -std::cos(m_yaw) * std::cos(m_pitch)) * m_distance;
    const QVector3D f = (-eye).normalized();
    s.camera.x = eye.x();
    s.camera.y = eye.y();
    s.camera.z = eye.z();
    s.camera.pitch = -std::asin(std::clamp(f.y(), -1.0f, 1.0f));
    s.camera.yaw = std::atan2(f.x(), f.z());
    s.camera.fovY = 45.0f * kPi / 180.0f;
}

void PreviewWidget::mousePressEvent(QMouseEvent* e)
{
    m_lastMouse = e->position().toPoint();
}

void PreviewWidget::mouseMoveEvent(QMouseEvent* e)
{
    const QPoint pos = e->position().toPoint();
    const QPoint delta = pos - m_lastMouse;
    m_lastMouse = pos;
    m_yaw -= float(delta.x()) * 0.01f;
    m_pitch = std::clamp(m_pitch + float(delta.y()) * 0.01f, -1.5f, 1.5f);
    update();
}

void PreviewWidget::wheelEvent(QWheelEvent* e)
{
    m_distance = std::clamp(m_distance * std::pow(0.999f, float(e->angleDelta().y())), 1.6f, 12.0f);
    update();
}

} // namespace sne
