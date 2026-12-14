#pragma once

#include <QString>
#include <QStringList>

class QWidget;

namespace kme
{

    // Content-relative paths of every .mdl under the content root that has bones.
    QStringList findSkeletalModels(const QString& contentRoot);

    // Content-relative path of the chosen model; empty when cancelled.
    QString pickSkeletalModel(QWidget* parent, const QString& contentRoot, const QString& current = {});

} // namespace kme
