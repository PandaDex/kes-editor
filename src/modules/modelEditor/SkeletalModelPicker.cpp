#include "SkeletalModelPicker.h"

#include "framework/ContentPaths.h"
#include "kmodel.h"

#include <QApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDirIterator>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QVBoxLayout>
#include <algorithm>

namespace kme
{

    QStringList findSkeletalModels(const QString& contentRoot)
    {
        QStringList models;
        if (contentRoot.isEmpty()) return models;
        QDirIterator it(contentRoot, { "*.mdl" }, QDir::Files, QDirIterator::Subdirectories | QDirIterator::FollowSymlinks);
        while (it.hasNext())
        {
            const QString file = it.next();
            uint32_t bones = 0;
            if (ReadKModelBoneCount(file.toUtf8().constData(), bones) && bones > 0)
                models << forge::contentRelativePath(contentRoot, file);
        }
        std::sort(models.begin(), models.end(), [](const QString& a, const QString& b)
            { return a.compare(b, Qt::CaseInsensitive) < 0; });
        return models;
    }

    QString pickSkeletalModel(QWidget* parent, const QString& contentRoot, const QString& current)
    {
        if (!parent || !parent->isVisible()) parent = QApplication::activeWindow();

        QDialog dlg(parent);
        dlg.setWindowTitle("Skeletal Model");
        dlg.resize(420, 460);
        auto* lay = new QVBoxLayout(&dlg);

        auto* filter = new QLineEdit;
        filter->setPlaceholderText("Filter");
        filter->setClearButtonEnabled(true);
        auto* list = new QListWidget;
        auto* empty = new QLabel("No skeletal models in the content folder.");
        empty->setObjectName("Muted");
        empty->setAlignment(Qt::AlignCenter);
        auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
        lay->addWidget(filter);
        lay->addWidget(list, 1);
        lay->addWidget(empty, 1);
        lay->addWidget(buttons);

        const QStringList models = findSkeletalModels(contentRoot);
        list->addItems(models);
        list->setVisible(!models.isEmpty());
        filter->setVisible(!models.isEmpty());
        empty->setVisible(models.isEmpty());

        const QList<QListWidgetItem*> match = list->findItems(current, Qt::MatchFixedString);
        list->setCurrentItem(!match.isEmpty() ? match.first() : list->item(0));

        QPushButton* ok = buttons->button(QDialogButtonBox::Ok);
        const auto updateOk = [list, ok]
        {
            QListWidgetItem* item = list->currentItem();
            ok->setEnabled(item && !item->isHidden());
        };
        updateOk();

        QObject::connect(filter, &QLineEdit::textChanged, &dlg, [list, updateOk](const QString& text)
            {
            QListWidgetItem* first = nullptr;
            for (int i = 0; i < list->count(); ++i)
            {
                QListWidgetItem* item = list->item(i);
                item->setHidden(!item->text().contains(text, Qt::CaseInsensitive));
                if (!first && !item->isHidden()) first = item;
            }
            if (!list->currentItem() || list->currentItem()->isHidden()) list->setCurrentItem(first);
            updateOk(); });
        QObject::connect(list, &QListWidget::currentItemChanged, &dlg, updateOk);
        QObject::connect(list, &QListWidget::itemDoubleClicked, &dlg, &QDialog::accept);
        QObject::connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
        QObject::connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
        filter->setFocus();

        if (dlg.exec() != QDialog::Accepted) return {};
        QListWidgetItem* item = list->currentItem();
        return item && !item->isHidden() ? item->text() : QString();
    }

} // namespace kme
