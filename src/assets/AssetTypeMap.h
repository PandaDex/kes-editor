#pragma once
#include <QList>
#include <QMap>
#include <QString>
#include <QStringList>

extern const QMap<QString, QString> kAssetEditors;

extern const QStringList kToolSearchDirs;

extern const QString kImporterProgram;

struct ImportRule
{
    QString label;
    QStringList sources;
    QString output;
    QString folder;
};
extern const QList<ImportRule> kImportRules;
