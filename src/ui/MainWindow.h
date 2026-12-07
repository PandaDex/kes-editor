#pragma once
#include "framework/EditorModule.h"
#include <QMainWindow>
#include <QPointer>

class AssetBrowser;
class AssetImporter;
class BuildMenu;
class EditorContext;
class EditorTab;
class MapEditorTab;
class ProblemsPanel;
class QDockWidget;
class QMenu;
class QTabWidget;
class QTimer;

// Forge's main window: a tab per open document (the map is always the first tab), the menus of
// the current tab, and the docks every editor shares (Asset Browser, Console, Problems).
class MainWindow : public QMainWindow
{
    Q_OBJECT
public:
    MainWindow();
    ~MainWindow() override;

    // Startup work main() runs behind the splash: the file from the command line, then the
    // project's startup map.
    void openStartupFiles(const QString& file);
    // The welcome dialog, when no project was loaded at startup (none last time, or "Open On Startup" is the selector).
    void promptForProjectIfNeeded();
    // Opens the file in the editor module that handles its extension.
    bool openFile(const QString& path);
    // Opens a read-only preview tab (EditorModule::previewExtensions).
    bool previewFile(const QString& path);

protected:
    void closeEvent(QCloseEvent*) override;
    void dragEnterEvent(QDragEnterEvent*) override;
    void dropEvent(QDropEvent*) override;
    bool event(QEvent*) override;
    bool eventFilter(QObject* watched, QEvent* e) override;

private:
    void createFileMenu();
    void createAssetsMenu();
    void createToolsMenu();
    void createWindowMenu();
    void placeBuildButton();
    void createDocks();
    void rebuildMenuBar();
    void syncFloatingDocks();

    EditorTab* currentTab() const;
    EditorTab* tabAt(int index) const;
    void addTab(EditorTab* tab, bool closable);
    bool closeTab(int index);
    void newDocument(const EditorModule* module);
    void openProjectTool(const EditorModule* module);
    void open();
    void save();
    void saveAs();
    void saveAll();
    void onTabTitleChanged();
    void onFileSaved(const QString& path);
    void updateTitle();
    void updateTabText(EditorTab* tab);

    bool openProject(const QString& path = QString());
    void promptForProject();
    QString projectKey() const;
    void openStartupMap();
    void chooseContentDir();
    void addRecentFile(const QString& path);
    void rebuildRecentMenu();

    EditorContext* m_ctx;
    ModuleRegistry m_modules;
    AssetImporter* m_importer = nullptr;
    AssetBrowser* m_assets = nullptr;
    ProblemsPanel* m_problems = nullptr;
    QDockWidget* m_problemsDock = nullptr;
    QTabWidget* m_tabs = nullptr;
    MapEditorTab* m_mapTab = nullptr;

    QMenu* m_fileMenu = nullptr;
    QMenu* m_recentMenu = nullptr;
    QMenu* m_assetsMenu = nullptr;
    QMenu* m_toolsMenu = nullptr;
    QPointer<QMenu> m_mergedToolsMenu;
    QList<QAction*> m_toolActions;
    QAction* m_toolsSeparator = nullptr;
    BuildMenu* m_build = nullptr;
    QWidget* m_buildButton = nullptr;
    QTimer* m_placeBuildButton = nullptr;
    QMenu* m_windowMenu = nullptr;
    QMenu* m_helpMenu = nullptr;
    QAction* m_saveAct = nullptr;
    QAction* m_saveAsAct = nullptr;
    QAction* m_closeTabAct = nullptr;
    QAction* m_projectSettingsAct = nullptr;
    QList<QDockWidget*> m_sharedDocks;
};
