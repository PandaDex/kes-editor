#include "engineview/EngineScene.h"
#include "engineview/EngineSceneState.h"

#include "ent_decal.h"
#include "ent_fog_volume.h"
#include "ent_light.h"
#include "ent_particle_system.h"
#include "ent_post_process_volume.h"
#include "ent_skinned_model.h"
#include "ent_skybox.h"
#include "file_paths.h"
#include "map_file.h"

#include <QSet>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace
{
    template <typename T>
    void registerClass(EntityFactoryRegistry &registry, const char *name)
    {
        registry.Register(name, [](EntityManager &manager, GameContext &) -> Entity *
                          { return manager.CreateEntity<T>(); });
    }

    const QSet<QString> &renderClasses()
    {
        static const QSet<QString> classes = {
            "LightEntity", "SkyboxEntity", "FogVolumeEntity", "PostProcessVolumeEntity",
            "SkinnedModelEntity", "StaticMeshEntity", "ParticleSystemEntity", "DecalEntity"};
        return classes;
    }

    // Classes that only light or grade the scene: left out of the Shaded and Unlit views.
    bool isLightingClass(const QString &name)
    {
        return name == "LightEntity" || name == "SkyboxEntity" || name == "FogVolumeEntity" ||
               name == "PostProcessVolumeEntity";
    }

    Vector3 toVector(const QVector3D &v) { return {v.x(), v.y(), v.z()}; }

    float srgbToLinear(float c)
    {
        return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
    }

    std::string formatVector(const Vector3 &v)
    {
        char buffer[96];
        std::snprintf(buffer, sizeof(buffer), "%g %g %g", v.x, v.y, v.z);
        return buffer;
    }

    // Editor polygons -> engine mesh: positions swizzled and scaled, triangles re-wound
    // (the swizzle mirrors them), like the map loader.
    MeshData convertGroup(const EngineBrushGroup &group)
    {
        MeshData mesh;
        const int count = int(group.vertices.size() / 8);
        mesh.vertices.reserve(size_t(count));
        for (int i = 0; i < count; ++i)
        {
            const float *v = group.vertices.constData() + i * 8;
            const Vector3 p = ConvertMapPosition({v[0], v[1], v[2]});
            const Vector3 n = Vector3Normalize(ConvertMapDirection({v[3], v[4], v[5]}));
            mesh.vertices.push_back({p.x, p.y, p.z, n.x, n.y, n.z, v[6], v[7], 1.f, 1.f, 1.f, 1.f});
        }
        mesh.indices.reserve(size_t(group.indices.size()));
        for (int i = 0; i + 2 < group.indices.size(); i += 3)
        {
            mesh.indices.push_back(group.indices[i]);
            mesh.indices.push_back(group.indices[i + 2]);
            mesh.indices.push_back(group.indices[i + 1]);
        }
        return mesh;
    }

    bool sameMesh(const MeshData &a, const MeshData &b)
    {
        return a.vertices.size() == b.vertices.size() && a.indices.size() == b.indices.size() &&
               std::memcmp(a.vertices.data(), b.vertices.data(), a.vertices.size() * sizeof(MeshVertex)) == 0 &&
               std::memcmp(a.indices.data(), b.indices.data(), a.indices.size() * sizeof(uint32_t)) == 0;
    }

    // +-1 cube in engine space, faces shaded like the old GL view (Batch::solidBox).
    MeshData buildBoxMesh()
    {
        MeshData mesh;
        struct Face
        {
            int axis;
            float sign;
            float shade;
        };
        // Editor axes: X, Y, Z (up). Shades follow Batch::solidBox.
        const Face faces[6] = {{0, -1.f, 0.80f}, {0, 1.f, 0.80f}, {1, -1.f, 0.65f},
                               {1, 1.f, 0.65f}, {2, -1.f, 0.45f}, {2, 1.f, 1.00f}};
        for (const Face &face : faces)
        {
            const int u = (face.axis + 1) % 3, v = (face.axis + 2) % 3;
            const uint32_t base = uint32_t(mesh.vertices.size());
            const float corners[4][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}};
            for (const auto &c : corners)
            {
                float p[3], n[3] = {0, 0, 0};
                p[face.axis] = face.sign;
                p[u] = c[0];
                p[v] = c[1];
                n[face.axis] = face.sign;
                const Vector3 ep = ConvertMapDirection({p[0], p[1], p[2]});
                const Vector3 en = ConvertMapDirection({n[0], n[1], n[2]});
                mesh.vertices.push_back({ep.x, ep.y, ep.z, en.x, en.y, en.z, 0.f, 0.f,
                                         face.shade, face.shade, face.shade, 1.f});
            }
            mesh.indices.insert(mesh.indices.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
        }
        return mesh;
    }
}

EngineScene::EngineScene() : m_state(std::make_unique<EngineSceneState>())
{
    EngineSceneState &s = *m_state;
    s.particles.Init(&s.assets, nullptr, &s.scene);
    s.game.scene = &s.scene;
    s.game.assets = &s.assets;
    s.game.entities = &s.entities;
    s.game.particles = &s.particles;
    s.game.mainCamera = &s.camera;
    s.entities.SetGameContext(&s.game);
    s.scene.SetEntityManager(&s.entities);

    registerClass<LightEntity>(s.factories, "LightEntity");
    registerClass<SkyboxEntity>(s.factories, "SkyboxEntity");
    registerClass<FogVolumeEntity>(s.factories, "FogVolumeEntity");
    registerClass<PostProcessVolumeEntity>(s.factories, "PostProcessVolumeEntity");
    registerClass<SkinnedModelEntity>(s.factories, "SkinnedModelEntity");
    registerClass<SkinnedModelEntity>(s.factories, "StaticMeshEntity");
    registerClass<ParticleSystemEntity>(s.factories, "ParticleSystemEntity");
    registerClass<DecalEntity>(s.factories, "DecalEntity");
}

EngineScene::~EngineScene()
{
    m_state->entities.DestroyAll();
    m_state->particles.Clear();
}

bool EngineScene::isRenderClass(const QString &engineClass)
{
    return renderClasses().contains(engineClass);
}

void EngineScene::setContentRoot(const QString &dir)
{
    SetAssetRootOverride(dir.isEmpty() ? nullptr : dir.toUtf8().constData());
}

void EngineScene::reloadAssets()
{
    m_state->assetsInvalid = true;
}

bool EngineScene::hasAnimatedContent() const
{
    return m_state->animated;
}

void EngineScene::build(const EngineSceneDesc &desc, EngineShading shading)
{
    EngineSceneState &s = *m_state;
    s.entities.DestroyAll();
    s.scene.Clear();
    if (s.assetsInvalid)
    {
        s.particles.Clear();
        s.assets.Clear();
        s.objectMeshes.clear();
        s.freeMeshes.clear();
        s.colorMaterials.clear();
        s.unlitColorMaterials.clear();
        s.unlitMaterials.clear();
        s.boxMesh = 0;
        s.assetsInvalid = false;
    }
    s.shading = shading;
    const bool unlit = shading == EngineShading::Unlit;

    auto colorMaterial = [&](const QColor &color, bool lit)
    {
        auto &cache = lit ? s.colorMaterials : s.unlitColorMaterials;
        const QRgb key = color.rgba();
        auto found = cache.find(key);
        if (found != cache.end())
            return found->second;
        MaterialData material;
        material.baseColor[0] = srgbToLinear(float(color.redF()));
        material.baseColor[1] = srgbToLinear(float(color.greenF()));
        material.baseColor[2] = srgbToLinear(float(color.blueF()));
        material.baseColor[3] = float(color.alphaF());
        material.flags = (lit ? MaterialFlag_Lit | MaterialFlag_CastShadows : 0u) | MaterialFlag_DoubleSided;
        const MaterialHandle handle = s.assets.CreateMaterial(material);
        cache.emplace(key, handle);
        return handle;
    };
    auto unlitVariant = [&](MaterialHandle handle)
    {
        if (handle == 0)
            return handle;
        auto found = s.unlitMaterials.find(handle);
        if (found != s.unlitMaterials.end())
            return found->second;
        MaterialHandle variant = handle;
        if (const MaterialData *source = s.assets.GetMaterial(handle))
        {
            MaterialData copy = *source;
            copy.flags &= ~uint32_t(MaterialFlag_Lit);
            variant = s.assets.CreateMaterial(copy);
        }
        s.unlitMaterials.emplace(handle, variant);
        return variant;
    };

    // Brushes: each object keeps its mesh handles across builds; unchanged meshes keep
    // their GPU buffers.
    std::unordered_map<int, std::vector<MeshHandle>> meshes;
    std::unordered_map<int, size_t> used;
    for (const EngineBrushGroup &group : desc.brushes)
    {
        MeshData mesh = convertGroup(group);
        if (mesh.indices.empty())
            continue;
        std::vector<MeshHandle> &owned = s.objectMeshes[group.object];
        size_t &index = used[group.object];
        MeshHandle handle = 0;
        if (index < owned.size())
        {
            handle = owned[index];
            const MeshData *current = s.assets.GetMesh(handle);
            if (!current || !sameMesh(*current, mesh))
                s.assets.UpdateMesh(handle, std::move(mesh));
        }
        else if (!s.freeMeshes.empty())
        {
            handle = s.freeMeshes.back();
            s.freeMeshes.pop_back();
            s.assets.UpdateMesh(handle, std::move(mesh));
            owned.push_back(handle);
        }
        else
        {
            handle = s.assets.CreateMesh(std::move(mesh));
            owned.push_back(handle);
        }
        ++index;

        MaterialHandle material = 0;
        if (!group.material.isEmpty())
            material = s.assets.LoadMaterial(group.material.toUtf8().constData());
        if (material == 0)
            material = colorMaterial(group.color, !unlit);
        else if (unlit)
            material = unlitVariant(material);

        SceneObject object;
        object.mesh = handle;
        object.material = material;
        s.scene.CreateObject(object);
    }
    for (auto it = s.objectMeshes.begin(); it != s.objectMeshes.end();)
    {
        const size_t keep = used.count(it->first) ? used[it->first] : 0;
        while (it->second.size() > keep)
        {
            s.assets.UpdateMesh(it->second.back(), MeshData{});
            s.freeMeshes.push_back(it->second.back());
            it->second.pop_back();
        }
        it = it->second.empty() ? s.objectMeshes.erase(it) : std::next(it);
    }

    if (!desc.boxes.isEmpty() && s.boxMesh == 0)
        s.boxMesh = s.assets.CreateMesh(buildBoxMesh());
    for (const EngineBoxDesc &box : desc.boxes)
    {
        SceneObject object;
        object.mesh = s.boxMesh;
        object.material = colorMaterial(box.color, false);
        object.transform.position = ConvertMapPosition(toVector((box.mins + box.maxs) * 0.5f));
        object.transform.scale = ConvertMapExtents(toVector(box.maxs - box.mins)) * 0.5f;
        object.occluder = OccluderMode::Never;
        s.scene.CreateObject(object);
    }

    s.animated = false;
    for (const EngineEntityDesc &source : desc.entities)
    {
        if (shading != EngineShading::Lit && isLightingClass(source.engineClass))
            continue;
        Entity *entity = s.factories.Create(source.engineClass.toStdString(), s.entities, s.game);
        if (!entity)
            continue;
        entity->Rotation = ConvertMapAngles(toVector(source.angles));
        entity->Teleport(ConvertMapPosition(toVector(source.origin)));
        if (source.solid)
            entity->ApplyProperty("Size", formatVector(ConvertMapExtents(toVector(source.size))));
        for (const auto &[key, value] : source.keyValues)
        {
            if (key.compare(QLatin1String("Tags"), Qt::CaseInsensitive) != 0)
                entity->ApplyProperty(key.toStdString(), value.toStdString());
        }
        if (source.engineClass == "ParticleSystemEntity")
            s.animated = true;
        else if (auto *model = dynamic_cast<SkinnedModelEntity *>(entity))
            s.animated = s.animated || !model->GetAnimationClipPath().empty() || !model->GetAnimationGraphPath().empty();
    }
    s.entities.StartPending();

    if (unlit)
    {
        for (SceneObject &object : s.scene.GetObjects())
        {
            object.material = unlitVariant(object.material);
            for (MaterialHandle &slot : object.slotMaterials)
                slot = unlitVariant(slot);
        }
    }

    PostProcessSettings &post = s.scene.GetPostProcessDefaults();
    post = PostProcessSettings{};
    s.sceneState = SceneState{};
    if (shading != EngineShading::Lit)
    {
        post.autoExposure = false;
        post.bloomIntensity = 0.f;
        SkySettings &sky = s.scene.GetSky();
        sky.active = true;
        if (!unlit)
        {
            // A fixed key light from the old view's half-Lambert direction.
            const Vector3 toLight = Vector3Normalize(ConvertMapDirection({0.35f, 0.55f, 0.76f}));
            Light key;
            key.type = LightType::Directional;
            key.intensity = 2.2f;
            key.castShadows = false;
            key.transform.rotation = {std::asin(-toLight.y), std::atan2(-toLight.x, -toLight.z), 0.f};
            s.scene.CreateLight(key);
        }
    }
}

void EngineScene::prepareFrame(const EngineViewCamera &camera, float dt)
{
    EngineSceneState &s = *m_state;
    constexpr float kDegToRad = 3.14159265358979f / 180.f;
    const Vector3 position = ConvertMapPosition(toVector(camera.position));
    s.camera.x = position.x;
    s.camera.y = position.y;
    s.camera.z = position.z;
    s.camera.pitch = -camera.pitchDegrees * kDegToRad;
    s.camera.yaw = (90.f - camera.yawDegrees) * kDegToRad;
    s.camera.fovY = camera.fovYDegrees * kDegToRad;

    if (s.shading == EngineShading::Lit)
        s.scene.GetFog() = {};
    s.scene.ClearSubmittedPostProcessLayers();
    s.scene.ClearSubmittedPointLights();
    s.entities.Update(dt);
    s.particles.Update(dt);
    s.scene.ResolvePostProcess();
    s.sceneState.deltaTime = dt;
}
