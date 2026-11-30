#pragma once
#include <QList>
#include <QString>

class EditorContext;
class QWidget;

struct AssetTemplate
{
    QString label;
    QString suffix;
    QString folder;
    QString text;
    bool openAfterCreate = false;
};

const QList<AssetTemplate>& assetTemplates();

QString createAsset(EditorContext* ctx, QWidget* parent, const AssetTemplate& tmpl, const QString& folder = {});
