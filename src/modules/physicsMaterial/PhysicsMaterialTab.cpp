#include "modules/physicsMaterial/PhysicsMaterialTab.h"
#include "core/EditorContext.h"
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QGridLayout>
#include <QLabel>
#include <QSaveFile>
#include <QVBoxLayout>
#include <cmath>

namespace kphys
{
    namespace
    {
        const char* kBandTips[3] = { "Low band, about 400 Hz", "Mid band, about 2.5 kHz", "High band, about 15 kHz" };

        bool same(const PhysicsMaterialData& a, const PhysicsMaterialData& b)
        {
            auto eq = [](float x, float y) { return std::fabs(x - y) < 1e-4f; };
            for (int i = 0; i < 3; ++i)
                if (!eq(a.absorption[i], b.absorption[i]) || !eq(a.transmission[i], b.transmission[i]))
                    return false;
            return eq(a.scattering, b.scattering) && eq(a.density, b.density);
        }
    }

    PhysicsMaterialTab::PhysicsMaterialTab(EditorContext* ctx, QWidget* parent)
        : EditorTab(ctx, QStringLiteral("physicsMaterial"), parent)
    {
        auto* page = new QWidget;
        auto* root = new QVBoxLayout(page);
        root->setContentsMargins(16, 16, 16, 16);
        auto* grid = new QGridLayout;
        grid->setHorizontalSpacing(10);
        grid->setVerticalSpacing(8);
        root->addLayout(grid);
        root->addStretch(1);

        int row = 0;
        m_preset = new QComboBox;
        for (const PhysicsMaterialPreset& p : PhysicsMaterialPresets())
            m_preset->addItem(QString::fromLatin1(p.name));
        m_preset->addItem(tr("Custom"));
        m_preset->setToolTip(tr("Steam Audio material presets"));
        connect(m_preset, &QComboBox::activated, this, &PhysicsMaterialTab::applyPreset);
        grid->addWidget(new QLabel(tr("Preset")), row, 0);
        grid->addWidget(m_preset, row++, 1, 1, 3);

        m_density = spin(0.0, 50000.0, 10.0, 1);
        m_density->setSuffix(" kg/m³");
        grid->addWidget(new QLabel(tr("Density")), row, 0);
        grid->addWidget(m_density, row++, 1, 1, 3);

        const char* bands[3] = { "Low", "Mid", "High" };
        for (int b = 0; b < 3; ++b)
        {
            auto* label = new QLabel(tr(bands[b]));
            label->setObjectName("Muted");
            label->setToolTip(tr(kBandTips[b]));
            grid->addWidget(label, row, 1 + b);
        }
        ++row;
        grid->addWidget(new QLabel(tr("Absorption")), row, 0);
        for (int b = 0; b < 3; ++b)
        {
            m_absorption[b] = spin(0.0, 1.0, 0.01, 3);
            m_absorption[b]->setToolTip(tr("Share of sound energy absorbed when it reflects (%1)").arg(tr(kBandTips[b])));
            grid->addWidget(m_absorption[b], row, 1 + b);
        }
        ++row;
        grid->addWidget(new QLabel(tr("Transmission")), row, 0);
        for (int b = 0; b < 3; ++b)
        {
            m_transmission[b] = spin(0.0, 1.0, 0.01, 3);
            m_transmission[b]->setToolTip(tr("Share of sound passing through the surface (%1)").arg(tr(kBandTips[b])));
            grid->addWidget(m_transmission[b], row, 1 + b);
        }
        ++row;
        m_scattering = spin(0.0, 1.0, 0.01, 3);
        m_scattering->setToolTip(tr("Share of reflected sound scattered in random directions"));
        grid->addWidget(new QLabel(tr("Scattering")), row, 0);
        grid->addWidget(m_scattering, row++, 1);
        grid->setColumnStretch(4, 1);

        setCentralWidget(page);
        refresh();
    }

    QDoubleSpinBox* PhysicsMaterialTab::spin(double min, double max, double step, int decimals)
    {
        auto* s = new QDoubleSpinBox;
        s->setRange(min, max);
        s->setSingleStep(step);
        s->setDecimals(decimals);
        s->setKeyboardTracking(false);
        s->setMinimumWidth(90);
        connect(s, &QDoubleSpinBox::valueChanged, this, &PhysicsMaterialTab::edited);
        return s;
    }

    void PhysicsMaterialTab::refresh()
    {
        m_updating = true;
        m_density->setValue(m_data.density);
        m_scattering->setValue(m_data.scattering);
        for (int b = 0; b < 3; ++b)
        {
            m_absorption[b]->setValue(m_data.absorption[b]);
            m_transmission[b]->setValue(m_data.transmission[b]);
        }
        const std::vector<PhysicsMaterialPreset>& presets = PhysicsMaterialPresets();
        int index = int(presets.size()); // Custom
        for (int i = 0; i < int(presets.size()); ++i)
            if (same(presets[size_t(i)].data, m_data))
                index = i;
        m_preset->setCurrentIndex(index);
        m_updating = false;
    }

    void PhysicsMaterialTab::edited()
    {
        if (m_updating)
            return;
        m_data.density = float(m_density->value());
        m_data.scattering = float(m_scattering->value());
        for (int b = 0; b < 3; ++b)
        {
            m_data.absorption[b] = float(m_absorption[b]->value());
            m_data.transmission[b] = float(m_transmission[b]->value());
        }
        m_modified = true;
        refresh();
        emit titleChanged();
    }

    void PhysicsMaterialTab::applyPreset(int index)
    {
        const std::vector<PhysicsMaterialPreset>& presets = PhysicsMaterialPresets();
        if (index < 0 || index >= int(presets.size()))
            return;
        m_data = presets[size_t(index)].data;
        m_modified = true;
        refresh();
        emit titleChanged();
    }

    bool PhysicsMaterialTab::openFile(const QString& path, QString* error)
    {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly))
        {
            if (error)
                *error = file.errorString();
            return false;
        }
        PhysicsMaterialData data;
        std::string message;
        if (!ParsePhysicsMaterial(file.readAll().toStdString(), data, &message))
        {
            if (error)
                *error = QString::fromStdString(message);
            return false;
        }
        m_path = QFileInfo(path).absoluteFilePath();
        m_data = data;
        m_modified = false;
        refresh();
        emit titleChanged();
        return true;
    }

    bool PhysicsMaterialTab::save()
    {
        if (m_path.isEmpty())
            return saveAs();
        QSaveFile file(m_path);
        const QByteArray text = QByteArray::fromStdString(WritePhysicsMaterial(m_data));
        if (!file.open(QIODevice::WriteOnly) || file.write(text) != text.size() || !file.commit())
        {
            context()->log(tr("Saving %1 failed: %2").arg(QFileInfo(m_path).fileName(), file.errorString()), LogLevel::Error);
            return false;
        }
        m_modified = false;
        emit titleChanged();
        emit fileSaved(m_path);
        showStatus(tr("Saved %1").arg(QFileInfo(m_path).fileName()));
        return true;
    }

    bool PhysicsMaterialTab::saveAs()
    {
        const QString path = QFileDialog::getSaveFileName(this, tr("Save Physics Material As"), m_path, tr("Physics materials (*.physmat)"));
        if (path.isEmpty())
            return false;
        m_path = path;
        return save();
    }
}
