#pragma once
#include <QElapsedTimer>
#include <QObject>
#include <QPointer>
#include <QString>

class EditorContext;
class QMenu;
class QToolButton;
class QProcess;
class QTimer;
class QWidget;

// The Build list: the Build Launcher's profiles (<engine root>/build-profiles/*.json). Picking one
// runs it through the kesbuild CLI in the background, with its output in the Console.
class BuildMenu : public QObject
{
    Q_OBJECT
public:
    BuildMenu(EditorContext* ctx, QWidget* parent);
    ~BuildMenu() override;

    QMenu* menu() const { return m_menu; }
    // A button that opens the profile list above itself when hovered or clicked.
    QWidget* createButton(QWidget* parent);
    bool isBuilding() const;
    void openLauncher();
    void cancel();

signals:
    void buildingChanged(bool building);

private:
    QString engineRoot() const;
    void rebuild();
    void start(const QString& profileName);
    void flush(bool all);
    void popupAbove(QToolButton* button);
    void checkHover();

    EditorContext* m_ctx;
    QWidget* m_parent;
    QMenu* m_menu;
    QProcess* m_process = nullptr;
    QString m_profile;
    QByteArray m_buffer;
    QElapsedTimer m_timer;
    bool m_cancelled = false;
    QTimer* m_leaveTimer = nullptr;
    QPointer<QToolButton> m_hoverButton;
    int m_outsideTicks = 0;
};
