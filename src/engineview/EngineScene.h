#pragma once
#include "engineview/EngineSceneDesc.h"
#include <QString>
#include <memory>

struct EngineSceneState;

// The engine Scene + AssetSystem the 3D view renders: brushes become meshes (updated
// in place when they change), and render-relevant point/volume entities are created
// from the engine's own entity classes so lights, sky, fog, post-process volumes,
// decals, models and particles look as they do in game.
class EngineScene
{
public:
    EngineScene();
    ~EngineScene();
    EngineScene(const EngineScene &) = delete;
    EngineScene &operator=(const EngineScene &) = delete;

    // Engine entity classes the view creates (by name).
    static bool isRenderClass(const QString &engineClass);
    // Root that content-relative asset paths resolve against (process-wide).
    static void setContentRoot(const QString &dir);

    void build(const EngineSceneDesc &desc, EngineShading shading);
    // Drops every loaded asset (material or model files changed on disk); the next
    // build reloads them.
    void reloadAssets();

    // Per frame, before rendering: camera, volumes, animation, particles.
    void prepareFrame(const EngineViewCamera &camera, float dt);
    bool hasAnimatedContent() const;

    EngineSceneState &state() { return *m_state; }

private:
    std::unique_ptr<EngineSceneState> m_state;
};
