#pragma once
#include "framework/Problem.h"
#include <QKeySequence>
#include <QList>
#include <QMainWindow>
#include <functional>

class EditorContext;
class QAction;
class QDockWidget;
class QMenu;

// One document tab in Forge's main window. A tab is a QMainWindow of its own, so it keeps its
// docks, toolbars and status bar; its menus are shown in Forge's menu bar while it is current.
// Shortcuts of actions added to the tab or its menus only fire while the tab is current.
class EditorTab : public QMainWindow
{
    Q_OBJECT
public:
    EditorTab(EditorContext* ctx, const QString& moduleId, QWidget* parent = nullptr);

    EditorContext* context() const { return m_ctx; }
    const QString& moduleId() const { return m_moduleId; }

    // The asset this tab edits; empty while it has never been saved.
    virtual QString filePath() const = 0;
    virtual QString displayName() const;
    virtual bool isModified() const = 0;

    virtual bool openFile(const QString& path, QString* error) = 0;
    // File > New: on a fresh tab, or on the shared tab after canClose(). false = cancelled.
    virtual bool newDocument() { return true; }
    virtual bool save() = 0; // falls back to saveAs() without a path
    virtual bool saveAs() = 0;
    // Asks to save unsaved changes; false = the user cancelled.
    virtual bool canClose();
    virtual bool handlesFile(const QString& path) const;

    // Forge-wide events
    virtual void projectChanged() {}
    virtual void assetSaved(const QString& path) { Q_UNUSED(path); }
    virtual void activated() {}

    const QList<QMenu*>& menus() const { return m_menus; }

    // Shown in Forge's Problems dock.
    const ProblemList& problems() const { return m_problems; }
    void setProblems(const ProblemList& problems);
    int problemCount(ProblemSeverity severity) const;

    // Dock layout in QSettings. Restoring is applied once the tab is shown: a nested main window
    // restored before it has its real size loses the dock sizes on the first resize.
    virtual void restoreLayout();
    virtual void saveLayout();

signals:
    void titleChanged();
    void fileSaved(const QString& path);
    void openRequested(const QString& path);
    void problemsChanged();
    void showProblemsRequested();

protected:
    void showEvent(QShowEvent* event) override;
    QMenu* addTabMenu(const QString& title);
    QDockWidget* addDock(const QString& title, const QString& objectName, QWidget* widget, Qt::DockWidgetArea area);
    QAction* makeAction(const QString& text, const QKeySequence& shortcut, std::function<void()> slot, const QString& icon = {});
    void showStatus(const QString& text, int timeoutMs = 4000);

private:
    EditorContext* m_ctx;
    QString m_moduleId;
    QList<QMenu*> m_menus;
    ProblemList m_problems;
    QByteArray m_pendingState;
};
