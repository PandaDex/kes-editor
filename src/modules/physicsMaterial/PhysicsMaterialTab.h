#pragma once
#include "framework/EditorModule.h"
#include "framework/EditorTab.h"
#include "physics_material.h"

class QComboBox;
class QDoubleSpinBox;

namespace kphys
{
    class PhysicsMaterialTab : public EditorTab
    {
        Q_OBJECT
    public:
        explicit PhysicsMaterialTab(EditorContext* ctx, QWidget* parent = nullptr);

        QString filePath() const override { return m_path; }
        bool isModified() const override { return m_modified; }
        bool openFile(const QString& path, QString* error) override;
        bool save() override;
        bool saveAs() override;

        const PhysicsMaterialData& data() const { return m_data; }
        void applyPreset(int index);

    private:
        void refresh();
        void edited();
        QDoubleSpinBox* spin(double min, double max, double step, int decimals);

        QString m_path;
        PhysicsMaterialData m_data;
        bool m_modified = false;
        bool m_updating = false;
        QComboBox* m_preset = nullptr;
        QDoubleSpinBox* m_density = nullptr;
        QDoubleSpinBox* m_absorption[3] = {};
        QDoubleSpinBox* m_scattering = nullptr;
        QDoubleSpinBox* m_transmission[3] = {};
    };

    class PhysicsMaterialModule : public EditorModule
    {
    public:
        QString id() const override { return QStringLiteral("physicsMaterial"); }
        QString name() const override { return QStringLiteral("Physics Material"); }
        QStringList extensions() const override { return { QStringLiteral("physmat") }; }
        EditorTab* createTab(EditorContext* ctx) const override { return new PhysicsMaterialTab(ctx); }
    };
}
