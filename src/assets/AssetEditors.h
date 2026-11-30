#pragma once
#include <QString>
#include <QStringList>
#include <functional>

class EditorContext;
class QWidget;

namespace AssetEditors
{
    enum class OpenResult
    {
        Launched,
        OpenInForge,
        NoEditor,
        Failed
    };

    void setForgeOpens(std::function<bool(const QString& path)> canOpen);

    QString editorFor(const QString& path);
    QString editorLabel(const QString& path);

    OpenResult open(EditorContext* ctx, QWidget* parent, const QString& path);
    QString findProgram(EditorContext* ctx, const QString& name, QWidget* parent = nullptr);

    bool launch(EditorContext* ctx, QWidget* parent, const QString& program, const QStringList& args = {});
}
