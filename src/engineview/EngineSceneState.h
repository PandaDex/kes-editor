#pragma once
// Engine-side state of EngineScene. Include only from translation units that don't
// include the editor's core headers (see EngineSceneDesc.h).
#include "engineview/EngineSceneDesc.h"

#include "asset_system.h"
#include "camera.h"
#include "entity_factory_registry.h"
#include "entity_manager.h"
#include "game_context.h"
#include "particle_world.h"
#include "render_backend.h"
#include "scene.h"

#include <QRgb>
#include <unordered_map>
#include <vector>

struct EngineSceneState
{
    AssetSystem assets;
    Scene scene;
    EntityManager entities;
    EntityFactoryRegistry factories;
    ParticleWorld particles;
    GameContext game;
    Camera camera;
    SceneState sceneState;
    EngineShading shading = EngineShading::Lit;

    std::unordered_map<int, std::vector<MeshHandle>> objectMeshes; // per editor object, one per brush group
    std::vector<MeshHandle> freeMeshes;
    std::unordered_map<QRgb, MaterialHandle> colorMaterials;
    std::unordered_map<QRgb, MaterialHandle> unlitColorMaterials;
    std::unordered_map<MaterialHandle, MaterialHandle> unlitMaterials; // file material -> unlit copy
    MeshHandle boxMesh = 0;
    bool assetsInvalid = false;
    bool animated = false;
};
