#pragma once
#include <QDateTime>
#include <QList>
#include <QObject>
#include <QStringList>
#include <memory>

class EditorContext;
class QThread;
class QWidget;

class AssetImporter : public QObject
{
    Q_OBJECT
public:
    AssetImporter(EditorContext* ctx, QWidget* dialogParent);
    ~AssetImporter() override;

    static bool canImport(const QString& path);
    static QString dialogFilter();

    void import(const QStringList& files, const QString& destFolder = {});
    void importDialog(const QString& destFolder = {});

    bool busy() const { return m_thread != nullptr; }

signals:
    void imported(const QStringList& outputs);

private:
    struct Job
    {
        QString input;
        QString output;
        QString clipDir;
        bool animations = true;
        bool mesh = true;
        int lodCount = -1;
        QString textureGroups;
        bool writesFile = true;
        bool writesClips = false;
    };
    void startNext();
    void finishJob();

    EditorContext* m_ctx;
    QWidget* m_parent;
    QList<Job> m_queue;
    Job m_current;
    QDateTime m_started;
    QThread* m_thread = nullptr;
    struct Outcome;
    std::shared_ptr<Outcome> m_outcome;
    QStringList m_outputs;
    bool m_texturesChanged = false;
};
