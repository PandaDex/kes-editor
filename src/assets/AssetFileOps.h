#pragma once
#include <QHash>
#include <QString>
#include <QStringList>
#include <functional>

class QObject;

class EditorContext;

namespace AssetFileOps
{
    QString checkName(const QString& name);

    bool relocate(const QString& from, const QString& to, QHash<QString, QString>* moved, QString* error, QStringList* warnings);
    bool remove(const QString& path, QStringList* removed, QString* error, QStringList* warnings);

    QStringList findReferences(EditorContext* ctx, const QStringList& paths);
    void updateReferences(EditorContext* ctx, const QHash<QString, QString>& moved, QObject* context, std::function<void(const QStringList& rewritten)> done);
}
