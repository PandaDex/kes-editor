#pragma once
// Plain data passed from editor code to the engine side (EngineScene / EngineView).
// Engine headers and the editor's core headers both declare Camera and Ray, so no
// translation unit may include both; this header uses Qt types only.
#include <QColor>
#include <QList>
#include <QPair>
#include <QString>
#include <QVector3D>
#include <QVector>
#include <cstdint>

// Brush faces of one object that share a material, editor space (Z up, editor units).
struct EngineBrushGroup
{
    int object = 0;
    QString material; // content-relative .mat; empty = use color
    QColor color;     // faces without a known material
    QVector<float> vertices; // px py pz nx ny nz u v
    QVector<quint32> indices;
};

struct EngineEntityDesc
{
    QString engineClass; // a class EngineScene::isRenderClass accepts
    bool solid = false;
    QVector3D origin;
    QVector3D angles; // pitch yaw roll, degrees
    QVector3D size;   // solids: bounds size
    QList<QPair<QString, QString>> keyValues;
};

// Shaded helper box for a point entity without a model or sprite.
struct EngineBoxDesc
{
    QVector3D mins, maxs; // editor space
    QColor color;
};

enum class EngineShading
{
    Shaded,
    Unlit,
    Lit,
};

struct EngineSceneDesc
{
    QVector<EngineBrushGroup> brushes;
    QVector<EngineEntityDesc> entities;
    QVector<EngineBoxDesc> boxes;
};

// World-space editor lines and triangles (editor space), drawn by EngineView over the scene.
struct EngineDebugVertex
{
    float x, y, z;
    uint8_t rgba[4]; // straight alpha
};

struct EngineDebugBatch
{
    bool triangles = false;
    int first = 0;
    int count = 0;
    float occludedAlpha = 0.f; // 0: hidden behind the scene, 1: always on top
};

struct EngineDebugGeometry
{
    QVector<EngineDebugVertex> vertices;
    QVector<EngineDebugBatch> batches;
    bool engineSpace = false; // vertices already in engine space (else editor map space)
};

struct EngineViewCamera
{
    QVector3D position; // editor space
    float yawDegrees = 0.f;
    float pitchDegrees = 0.f;
    float fovYDegrees = 70.f;
};
