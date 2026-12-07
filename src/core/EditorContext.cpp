#include "core/EditorContext.h"
#include "framework/EditorSettings.h"
#include "tools/BuiltinTools.h"
#include "tools/MaterialTool.h"
#include <QFileInfo>
#include <QSettings>
#include <QCoreApplication>
#include <QGuiApplication>
#include <QDir>
#include <QStandardPaths>
#include <algorithm>

EditorContext::EditorContext(QObject *parent) : QObject(parent)
{
    m_doc = new MapDocument(this);
    m_registry = new EntityRegistry(this);
    m_tools = new ToolManager(this);
    m_materials = new MaterialLibrary(this);
    m_models = new ModelCache(this);
    m_shading = ShadingMode(std::clamp(QSettings().value("shadingMode", 0).toInt(), 0, 2));
    connect(m_models, &ModelCache::message, this, &EditorContext::logMessage);
    if (auto *app = qobject_cast<QGuiApplication *>(QCoreApplication::instance()))
        connect(app, &QGuiApplication::applicationStateChanged, m_models, [this](Qt::ApplicationState state)
                {
                    if (state == Qt::ApplicationActive)
                        m_models->refresh();
                });

    m_tools->add(new SelectTool(this));
    m_tools->add(new EntityTool(this));
    m_tools->add(new BlockTool(this));
    m_tools->add(new ClipTool(this));
    m_tools->add(new VertexTool(this));
    m_tools->add(new MaterialTool(this));
    m_tools->setCurrent("select");

    connect(m_registry, &EntityRegistry::message, this, [this](const QString &t, int l)
            { emit logMessage(t, l); });
    connect(m_registry, &EntityRegistry::changed, this, [this]
            { m_doc->syncEntityBounds(*m_registry); });

    const QString exeDir = QCoreApplication::applicationDirPath();
    m_registry->addSearchPath(exeDir + "/entities");
#ifdef FORGE_SOURCE_DIR
    m_registry->addSearchPath(QString(FORGE_SOURCE_DIR) + "/entities");
#endif
    QDir().mkpath(userEntityDir());
    m_registry->addSearchPath(userEntityDir());
    m_registry->reloadAll();

    if (m_entityClass.isEmpty())
    {
        const auto pts = m_registry->classes(ClassKind::Point);
        if (!pts.isEmpty())
            m_entityClass = pts.first()->name;
    }

    // Project: the last .kproject opened. Without one, fall back to a content directory:
    // the last one chosen, else the KES game content next to this tool, else bundled content.
    if (editorSettings::startupProject() == editorSettings::StartupProject::LastProject)
    {
        const QString lastProject = QSettings().value("project").toString();
        if (!lastProject.isEmpty() && QFileInfo::exists(lastProject) && loadProject(lastProject))
            return;
    }

    QStringList candidates;
    const QString saved = QSettings().value("contentDir").toString();
    if (!saved.isEmpty())
        candidates << saved;
#ifdef FORGE_SOURCE_DIR
    candidates << QDir::cleanPath(QString(FORGE_SOURCE_DIR) + "/../../game/content");
#endif
    candidates << exeDir + "/content";
#ifdef FORGE_SOURCE_DIR
    candidates << QString(FORGE_SOURCE_DIR) + "/content";
#endif
    candidates << QDir::homePath();
    for (const QString &c : candidates)
    {
        if (QDir(c).exists())
        {
            m_projectDir = QDir::cleanPath(c);
            break;
        }
    }
    m_materials->setRoot(m_projectDir);
    m_models->setRoot(m_projectDir);
}

void EditorContext::setShadingMode(ShadingMode mode)
{
    if (mode == m_shading)
        return;
    m_shading = mode;
    QSettings().setValue("shadingMode", int(mode));
    emit shadingModeChanged();
}

bool EditorContext::loadProject(const QString &kprojectPath, QString *error, bool remember)
{
    KesProject project;
    if (!KesProject::load(kprojectPath, project, error))
        return false;
    m_project = project;
    m_projectDir = project.assetRoot;
    m_materials->setRoot(project.assetRoot, project.materialsDir, project.texturesDir);
    m_models->setRoot(project.assetRoot);
    if (m_registry->setProjectPaths(project.entityDefDirs))
        m_registry->reloadAll();
    if (remember)
    {
        QSettings settings;
        settings.setValue("project", project.filePath);
        QStringList recent = settings.value("recentProjects").toStringList();
        recent.removeAll(project.filePath);
        recent.prepend(project.filePath);
        settings.setValue("recentProjects", recent.mid(0, 8));
    }
    emit projectDirChanged();
    emit projectChanged();
    return true;
}

QString EditorContext::mapsDir() const
{
    if (m_project.isValid() && QDir(m_project.mapsDir).exists())
        return m_project.mapsDir;
    const QString maps = QDir(m_projectDir).filePath("maps");
    return QDir(maps).exists() ? maps : m_projectDir;
}

void EditorContext::setCurrentMaterial(const QString &path)
{
    if (path == m_currentMaterial)
        return;
    m_currentMaterial = path;
    emit currentMaterialChanged();
}

QString EditorContext::userEntityDir() const
{
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/entities";
}

void EditorContext::setGridSize(int g)
{
    g = std::clamp(g, 1, 1024);
    if (g == m_grid)
        return;
    m_grid = g;
    emit gridChanged();
}

void EditorContext::setSnapEnabled(bool s)
{
    if (s == m_snap)
        return;
    m_snap = s;
    emit snapChanged();
}

void EditorContext::setEntityClass(const QString &c)
{
    if (c == m_entityClass)
        return;
    m_entityClass = c;
    emit entityClassChanged();
}

void EditorContext::setProjectDir(const QString &d)
{
    if (d == m_projectDir)
        return;
    m_projectDir = d;
    m_project = {};
    QSettings().setValue("contentDir", d);
    QSettings().remove("project");
    m_materials->setRoot(d);
    m_models->setRoot(d);
    if (m_registry->setProjectPaths({}))
        m_registry->reloadAll();
    emit projectDirChanged();
    emit projectChanged();
}

void EditorContext::setActiveViewport(Viewport *v)
{
    if (v == m_active)
        return;
    m_active = v;
    emit activeViewportChanged();
}
