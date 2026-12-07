#pragma once

#include "engineview/EngineWidget.h"
#include "particle_sim.h"

#include <QElapsedTimer>
#include <QHash>
#include <QStringList>
#include <QTimer>
#include <QVector3D>
#include <functional>

namespace kpe
{
    // Live preview of a particle system, simulated and drawn by the engine over a floor
    // the particle lights illuminate.
    class ParticleViewport : public EngineWidget
    {
        Q_OBJECT
    public:
        explicit ParticleViewport(QWidget* parent = nullptr);
        ~ParticleViewport() override;

        // Restarts the simulation on `data` (which must stay alive).
        void setSystem(const ParticleSystemData* data);
        void restart();
        void setPlaying(bool playing);
        bool isPlaying() const { return m_playing; }
        void setSpeed(float speed) { m_speed = speed; }
        void setLooping(bool loop) { m_loop = loop; }
        void setMoving(bool moving);
        void setShowFloor(bool show);
        // 0 day (close to the engine's default ambient), 1 dusk, 2 night (particle lights stand out)
        void setLightingPreset(int preset);
        void setUserValue(const QString& name, float value);
        // content path -> absolute path, for materials and models
        void setResolver(std::function<QString(const QString&)> resolve);
        // Root that the system's content paths resolve against.
        void setContentRoot(const QString& root);
        void clearAssetCache();
        void frameParticles();
        // Advances the simulation by dt seconds of preview time (before the speed factor).
        void step(float dt);

        const QStringList& errors() const { return m_errors; }

    signals:
        void statsChanged(int particles, int lights, double simMs);
        void errorsChanged(const QStringList& errors);

    protected:
        void prepareFrame(float dt, EngineDebugGeometry& debug, EngineView::Overlay& overlay) override;
        void mousePressEvent(QMouseEvent* e) override;
        void mouseMoveEvent(QMouseEvent* e) override;
        void wheelEvent(QWheelEvent* e) override;
        void keyPressEvent(QKeyEvent* e) override;

    private:
        ParticleSystemInstance* instance();
        void tick();
        void updateTransform(float time);
        void rebuildStage();
        QVector3D eye() const;

        const ParticleSystemData* m_data = nullptr;
        quint32 m_handle = 0;
        QStringList m_errors;
        std::function<QString(const QString&)> m_resolve;
        QHash<QString, float> m_userValues;

        QTimer m_timer;
        float m_time = 0.0f;
        float m_speed = 1.0f;
        float m_completeFor = 0.0f;
        bool m_playing = true;
        bool m_loop = true;
        bool m_moving = false;
        bool m_showFloor = true;
        int m_lightingPreset = 0;
        bool m_stageDirty = true;
        quint32 m_floorMesh = 0;

        float m_yaw = 0.6f;
        float m_pitch = 0.35f;
        float m_distance = 7.0f;
        QVector3D m_target{ 0.0f, 1.0f, 0.0f };
        QPoint m_lastMouse;
        QElapsedTimer m_statsClock;
    };
}
