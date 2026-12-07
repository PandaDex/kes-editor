#include "ParticleViewport.h"

#include "engineview/EngineScene.h"
#include "engineview/EngineSceneState.h"

#include <QKeyEvent>
#include <QMouseEvent>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>

namespace kpe
{
    namespace
    {
        QVector3D toQt(const Vector3& v) { return { v.x, v.y, v.z }; }

        MeshData floorMesh()
        {
            const float s = 200.0f;
            MeshData mesh;
            const float corners[4][2] = { { -s, -s }, { s, -s }, { s, s }, { -s, s } };
            for (const auto& c : corners)
                mesh.vertices.push_back({ c[0], 0.0f, c[1], 0.0f, 1.0f, 0.0f, c[0], c[1], 1.0f, 1.0f, 1.0f, 1.0f });
            mesh.indices = { 0, 2, 1, 0, 3, 2 };
            return mesh;
        }
    }

    ParticleViewport::ParticleViewport(QWidget* parent)
        : EngineWidget(parent)
    {
        setFocusPolicy(Qt::StrongFocus);
        setMinimumSize(200, 150);
        m_timer.setTimerType(Qt::PreciseTimer);
        connect(&m_timer, &QTimer::timeout, this, &ParticleViewport::tick);
        m_timer.start(16);
    }

    ParticleViewport::~ParticleViewport() = default;

    ParticleSystemInstance* ParticleViewport::instance()
    {
        return m_handle ? engineState().particles.Find(m_handle) : nullptr;
    }

    void ParticleViewport::setResolver(std::function<QString(const QString&)> resolve)
    {
        m_resolve = std::move(resolve);
        clearAssetCache();
    }

    void ParticleViewport::setContentRoot(const QString& root)
    {
        EngineScene::setContentRoot(root);
        clearAssetCache();
    }

    void ParticleViewport::clearAssetCache()
    {
        EngineSceneState& s = engineState();
        s.particles.Clear();
        s.assets.Clear();
        m_handle = 0;
        m_floorMesh = 0;
        m_stageDirty = true;
        restart();
    }

    void ParticleViewport::setSystem(const ParticleSystemData* data)
    {
        m_data = data;
        restart();
    }

    void ParticleViewport::restart()
    {
        EngineSceneState& s = engineState();
        if (m_handle)
            s.particles.Destroy(m_handle);
        m_handle = 0;
        std::vector<std::string> errors;
        if (m_data)
            m_handle = s.particles.SpawnFromData(*m_data, {}, &errors);
        QStringList list;
        for (const std::string& e : errors)
            list << QString::fromStdString(e);
        if (list != m_errors)
        {
            m_errors = list;
            emit errorsChanged(m_errors);
        }
        if (ParticleSystemInstance* inst = instance())
            for (auto it = m_userValues.constBegin(); it != m_userValues.constEnd(); ++it)
                inst->SetUserFloat(it.key().toStdString(), it.value());
        m_time = 0.0f;
        m_completeFor = 0.0f;
        updateTransform(0.0f);
        if (ParticleSystemInstance* inst = instance())
            inst->SetTransform(inst->GetPosition(), {}, { 1.0f, 1.0f, 1.0f }, true);
        s.particles.Update(0.0f);
        update();
    }

    void ParticleViewport::setPlaying(bool playing)
    {
        m_playing = playing;
    }

    void ParticleViewport::setMoving(bool moving)
    {
        m_moving = moving;
        updateTransform(m_time);
        if (ParticleSystemInstance* inst = instance())
            inst->SetTransform(inst->GetPosition(), {}, { 1.0f, 1.0f, 1.0f }, true);
    }

    void ParticleViewport::setShowFloor(bool show)
    {
        m_showFloor = show;
        m_stageDirty = true;
        update();
    }

    void ParticleViewport::setLightingPreset(int preset)
    {
        m_lightingPreset = std::clamp(preset, 0, 2);
        m_stageDirty = true;
        update();
    }

    void ParticleViewport::setUserValue(const QString& name, float value)
    {
        m_userValues[name] = value;
        if (ParticleSystemInstance* inst = instance())
            inst->SetUserFloat(name.toStdString(), value);
    }

    void ParticleViewport::updateTransform(float time)
    {
        Vector3 position;
        if (m_moving)
            position = { std::cos(time * 1.5f) * 2.5f, 0.0f, std::sin(time * 1.5f) * 2.5f };
        if (ParticleSystemInstance* inst = instance())
            inst->SetTransform(position, {}, { 1.0f, 1.0f, 1.0f });
    }

    // The timer only asks for frames; the simulation steps in prepareFrame by the real
    // time between frames, so it keeps pace while orbiting repaints on every mouse move.
    void ParticleViewport::tick()
    {
        if (m_playing && m_data && isVisible())
            update();
    }

    void ParticleViewport::step(float real)
    {
        const float dt = real * m_speed;
        if (!m_data || dt <= 0.0f)
            return;
        EngineSceneState& s = engineState();
        m_time += dt;
        updateTransform(m_time);
        QElapsedTimer simClock;
        simClock.start();
        s.particles.Update(dt);
        const double simMs = double(simClock.nsecsElapsed()) / 1e6;

        ParticleSystemInstance* inst = instance();
        if (inst && inst->IsComplete())
        {
            m_completeFor += dt;
            if (m_loop && m_completeFor > 0.5f)
                restart();
        }
        else
            m_completeFor = 0.0f;

        if (!m_statsClock.isValid() || m_statsClock.elapsed() > 250)
        {
            m_statsClock.start();
            inst = instance();
            emit statsChanged(inst ? int(inst->GetParticleCount()) : 0, int(s.scene.GetParticles().lights.size()), simMs);
        }
    }

    void ParticleViewport::rebuildStage()
    {
        EngineSceneState& s = engineState();
        while (!s.scene.GetObjects().empty())
            s.scene.RemoveObject(s.scene.GetObjects().back().id);
        while (!s.scene.GetLights().empty())
            s.scene.RemoveLight(s.scene.GetLights().back().id);

        if (m_showFloor)
        {
            if (m_floorMesh == 0)
                m_floorMesh = s.assets.CreateMesh(floorMesh());
            MaterialData floor;
            floor.baseColor[0] = floor.baseColor[1] = floor.baseColor[2] = 0.32f;
            floor.roughness = 0.85f;
            floor.flags |= MaterialFlag_DoubleSided;
            SceneObject object;
            object.mesh = m_floorMesh;
            object.material = s.assets.CreateMaterial(floor);
            s.scene.CreateObject(object);
        }

        // Day, dusk, night: the night keeps only a faint sky so particle lights stand out.
        struct Preset
        {
            float top[3], horizon[3], bottom[3];
            float sun[3];
            float sunIntensity;
            float ambient;
        };
        static const Preset presets[3] = {
            { { 0.20f, 0.30f, 0.48f }, { 0.52f, 0.60f, 0.70f }, { 0.20f, 0.20f, 0.22f }, { 1.0f, 0.95f, 0.85f }, 2.5f, 1.0f },
            { { 0.05f, 0.05f, 0.10f }, { 0.35f, 0.18f, 0.10f }, { 0.04f, 0.03f, 0.03f }, { 1.0f, 0.55f, 0.30f }, 0.6f, 0.35f },
            { { 0.005f, 0.006f, 0.012f }, { 0.012f, 0.014f, 0.022f }, { 0.004f, 0.004f, 0.006f }, { 0.0f, 0.0f, 0.0f }, 0.0f, 0.05f },
        };
        const Preset& p = presets[m_lightingPreset];
        SkySettings& sky = s.scene.GetSky();
        sky = {};
        sky.active = true;
        std::copy(p.top, p.top + 3, sky.topColor);
        std::copy(p.horizon, p.horizon + 3, sky.horizonColor);
        std::copy(p.bottom, p.bottom + 3, sky.bottomColor);
        std::copy(p.sun, p.sun + 3, sky.sunColor);
        sky.sunIntensity = p.sunIntensity > 0.0f ? 1.0f : 0.0f;
        sky.ambientIntensity = p.ambient;
        if (p.sunIntensity > 0.0f)
        {
            Light sun;
            sun.type = LightType::Directional;
            std::copy(p.sun, p.sun + 3, sun.color);
            sun.intensity = p.sunIntensity;
            sun.castShadows = true;
            sun.transform.rotation = { -0.9f, 0.6f, 0.0f };
            s.scene.CreateLight(sun);
            const Vector3 d = Vector3DirectionFromRotation(sun.transform.rotation);
            sky.sunDirection[0] = d.x;
            sky.sunDirection[1] = d.y;
            sky.sunDirection[2] = d.z;
        }
        PostProcessSettings& post = s.scene.GetPostProcessDefaults();
        post = {};
        post.autoExposure = false;
        s.scene.ResolvePostProcess();
        m_stageDirty = false;
    }

    QVector3D ParticleViewport::eye() const
    {
        const float cp = std::cos(m_pitch);
        return m_target + QVector3D(std::sin(m_yaw) * cp, std::sin(m_pitch), -std::cos(m_yaw) * cp) * m_distance;
    }

    void ParticleViewport::prepareFrame(float dt, EngineDebugGeometry&, EngineView::Overlay&)
    {
        if (m_playing)
            step(dt);
        EngineSceneState& s = engineState();
        if (m_stageDirty)
            rebuildStage();
        const QVector3D e = eye();
        const QVector3D f = (m_target - e).normalized();
        s.camera.x = e.x();
        s.camera.y = e.y();
        s.camera.z = e.z();
        s.camera.pitch = -std::asin(std::clamp(f.y(), -1.0f, 1.0f));
        s.camera.yaw = std::atan2(f.x(), f.z());
        s.camera.fovY = 60.0f * 3.14159265f / 180.0f;
        s.sceneState = SceneState{};
    }

    void ParticleViewport::frameParticles()
    {
        Vector3 mn, mx;
        ParticleSystemInstance* inst = instance();
        if (inst && inst->GetBounds(mn, mx))
        {
            m_target = (toQt(mn) + toQt(mx)) * 0.5f;
            m_distance = std::clamp((toQt(mx) - toQt(mn)).length() * 1.2f + 1.0f, 2.0f, 200.0f);
        }
        else
        {
            m_target = { 0.0f, 1.0f, 0.0f };
            m_distance = 7.0f;
        }
        update();
    }

    void ParticleViewport::mousePressEvent(QMouseEvent* e)
    {
        m_lastMouse = e->position().toPoint();
        setFocus();
    }

    void ParticleViewport::mouseMoveEvent(QMouseEvent* e)
    {
        const QPoint delta = e->position().toPoint() - m_lastMouse;
        m_lastMouse = e->position().toPoint();
        if (e->buttons() & Qt::LeftButton)
        {
            m_yaw -= float(delta.x()) * 0.008f;
            m_pitch = std::clamp(m_pitch + float(delta.y()) * 0.008f, -1.5f, 1.5f);
        }
        else if (e->buttons() & (Qt::RightButton | Qt::MiddleButton))
        {
            const QVector3D f = (m_target - eye()).normalized();
            const QVector3D right = QVector3D::crossProduct(QVector3D(0, 1, 0), f).normalized(); // left-handed
            const QVector3D up = QVector3D::crossProduct(f, right);
            const float scale = m_distance * 0.002f;
            m_target += right * (-float(delta.x()) * scale) + up * (float(delta.y()) * scale);
        }
        update();
    }

    void ParticleViewport::wheelEvent(QWheelEvent* e)
    {
        m_distance = std::clamp(m_distance * std::pow(0.9f, float(e->angleDelta().y()) / 120.0f), 0.5f, 300.0f);
        update();
    }

    void ParticleViewport::keyPressEvent(QKeyEvent* e)
    {
        if (e->key() == Qt::Key_F)
            frameParticles();
        else if (e->key() == Qt::Key_Space)
            setPlaying(!m_playing);
        else
            EngineWidget::keyPressEvent(e);
    }
}
