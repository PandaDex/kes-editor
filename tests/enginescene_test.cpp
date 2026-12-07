// EngineScene (the 3D view's engine scene) without a renderer: brush meshes are reused and
// updated in place, entities come from the engine's classes, shading modes swap the lighting.
// Engine headers only: the editor's core headers can't share a translation unit with them.
#include "engineview/EngineScene.h"
#include "engineview/EngineSceneState.h"

#include <cstdio>

static int g_failures = 0;
#define EXPECT(cond)                                                       \
    do                                                                     \
    {                                                                      \
        if (!(cond))                                                       \
        {                                                                  \
            std::printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #cond);  \
            ++g_failures;                                                  \
        }                                                                  \
    } while (0)

namespace
{
    // An axis-aligned quad as two triangles, editor space.
    EngineBrushGroup quad(int object, float z, const QColor &color)
    {
        EngineBrushGroup g;
        g.object = object;
        g.color = color;
        const float p[4][2] = {{0, 0}, {64, 0}, {64, 64}, {0, 64}};
        for (const auto &c : p)
            g.vertices << c[0] << c[1] << z << 0.f << 0.f << 1.f << 0.f << 0.f;
        g.indices << 0 << 1 << 2 << 0 << 2 << 3;
        return g;
    }

    EngineEntityDesc light()
    {
        EngineEntityDesc e;
        e.engineClass = "LightEntity";
        e.origin = QVector3D(32, 32, 128);
        e.keyValues.push_back({"Intensity", "3"});
        return e;
    }

    const SceneObject *objectWithMesh(const Scene &scene, MeshHandle mesh)
    {
        for (const SceneObject &o : scene.GetObjects())
            if (o.mesh == mesh)
                return &o;
        return nullptr;
    }
}

int main()
{
    EXPECT(EngineScene::isRenderClass("LightEntity"));
    EXPECT(EngineScene::isRenderClass("StaticMeshEntity"));
    EXPECT(!EngineScene::isRenderClass("TriggerEntity"));

    EngineScene scene;
    EngineSceneState &s = scene.state();

    EngineSceneDesc desc;
    desc.brushes << quad(1, 0.f, QColor(200, 10, 10)) << quad(2, 16.f, QColor(10, 200, 10));
    desc.boxes << EngineBoxDesc{QVector3D(-8, -8, -8), QVector3D(8, 8, 8), QColor(255, 0, 255)};
    desc.entities << light();
    EngineEntityDesc unknown;
    unknown.engineClass = "NoSuchEntity";
    desc.entities << unknown;

    scene.build(desc, EngineShading::Lit);
    EXPECT(s.scene.GetObjects().size() == 3); // two brush groups + the box
    EXPECT(s.scene.GetLights().size() == 1);
    EXPECT(s.objectMeshes.size() == 2);
    const MeshHandle first = s.objectMeshes[1].at(0);
    const MeshHandle second = s.objectMeshes[2].at(0);
    const uint32_t firstRevision = s.assets.GetMeshRevision(first);
    const uint64_t generation = s.assets.GetGeneration();
    if (const Light *l = s.scene.GetLights().empty() ? nullptr : &s.scene.GetLights()[0])
    {
        EXPECT(l->intensity == 3.f);
        EXPECT(std::abs(l->transform.position.y - 128.f * 0.0254f) < 1e-4f); // Z up -> Y up, inches -> meters
    }
    if (const MeshData *mesh = s.assets.GetMesh(second))
        EXPECT(!mesh->vertices.empty() && std::abs(mesh->vertices[0].py - 16.f * 0.0254f) < 1e-4f);

    // Unchanged geometry keeps its handle and revision; changed geometry is updated in place.
    desc.brushes[1] = quad(2, 32.f, QColor(10, 200, 10));
    scene.build(desc, EngineShading::Lit);
    EXPECT(s.objectMeshes[1].at(0) == first);
    EXPECT(s.assets.GetMeshRevision(first) == firstRevision);
    EXPECT(s.objectMeshes[2].at(0) == second);
    EXPECT(s.assets.GetMeshRevision(second) > 0);
    EXPECT(s.assets.GetGeneration() == generation);
    EXPECT(objectWithMesh(s.scene, second) != nullptr);

    // A removed object frees its mesh for the next new one.
    desc.brushes.removeAt(1);
    scene.build(desc, EngineShading::Lit);
    EXPECT(s.objectMeshes.count(2) == 0);
    EXPECT(s.freeMeshes.size() == 1);
    EXPECT(objectWithMesh(s.scene, second) == nullptr);
    desc.brushes << quad(3, 8.f, QColor(10, 10, 200));
    scene.build(desc, EngineShading::Lit);
    EXPECT(s.objectMeshes[3].at(0) == second);
    EXPECT(s.freeMeshes.empty());

    // Shaded: the map's lights are left out for the fixed key light.
    scene.build(desc, EngineShading::Shaded);
    EXPECT(s.scene.GetLights().size() == 1);
    EXPECT(!s.scene.GetLights().empty() && s.scene.GetLights()[0].type == LightType::Directional);
    EXPECT(s.scene.GetSky().active);

    // Unlit: no lights, every material without MaterialFlag_Lit.
    scene.build(desc, EngineShading::Unlit);
    EXPECT(s.scene.GetLights().empty());
    for (const SceneObject &o : s.scene.GetObjects())
    {
        const MaterialData *m = s.assets.GetMaterial(o.material);
        EXPECT(m && (m->flags & MaterialFlag_Lit) == 0);
    }

    // Reloading assets starts a new generation; meshes are recreated.
    scene.reloadAssets();
    scene.build(desc, EngineShading::Lit);
    EXPECT(s.assets.GetGeneration() != generation);
    EXPECT(s.scene.GetObjects().size() == 3);

    EngineViewCamera camera;
    camera.position = QVector3D(0, 0, 64);
    camera.yawDegrees = 90.f; // editor +Y
    camera.pitchDegrees = 0.f;
    scene.prepareFrame(camera, 0.016f);
    const Vector3 forward = CameraGetForward(s.camera);
    EXPECT(std::abs(forward.z - 1.f) < 1e-4f); // editor +Y is engine +Z
    EXPECT(std::abs(s.camera.y - 64.f * 0.0254f) < 1e-4f);

    std::printf(g_failures ? "%d failure(s)\n" : "all passed\n", g_failures);
    return g_failures ? 1 : 0;
}
