#include "core/EditorContext.h"
#include "modules/physicsMaterial/PhysicsMaterialTab.h"
#include "modules/shaderGraph/MaterialSettings.h"

#include <QApplication>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFile>
#include <QSettings>
#include <QTemporaryDir>
#include <cmath>
#include <cstdio>

static int g_failures = 0;
#define EXPECT(cond)                                                       \
    do                                                                     \
    {                                                                      \
        if (!(cond))                                                       \
        {                                                                  \
            std::printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #cond);  \
            ++g_failures;                                                  \
        }                                                                  \
    } while (0)

static bool near(float a, float b) { return std::fabs(a - b) < 1e-4f; }

int main(int argc, char** argv)
{
    QApplication app(argc, argv);
    QApplication::setOrganizationName("kes-tests");
    QApplication::setApplicationName("physmat_test");
    QSettings().clear();

    QTemporaryDir dir;
    const QString path = dir.filePath("brick.physmat");
    {
        QFile f(path);
        EXPECT(f.open(QIODevice::WriteOnly));
        f.write(QByteArray::fromStdString(WritePhysicsMaterial(PhysicsMaterialPresets()[1].data)));
    }

    EditorContext ctx;
    {
        kphys::PhysicsMaterialTab tab(&ctx);
        QString error;
        EXPECT(tab.openFile(path, &error));
        EXPECT(!tab.isModified());
        QComboBox* preset = tab.findChild<QComboBox*>();
        EXPECT(preset && preset->currentText() == "Brick");

        tab.applyPreset(2); // Concrete
        EXPECT(tab.isModified());
        EXPECT(near(tab.data().density, 2400.0f) && near(tab.data().transmission[1], 0.002f));
        EXPECT(preset && preset->currentText() == "Concrete");

        QDoubleSpinBox* density = nullptr;
        for (QDoubleSpinBox* s : tab.findChildren<QDoubleSpinBox*>())
            if (s->suffix().contains("kg"))
                density = s;
        EXPECT(density != nullptr);
        if (density)
            density->setValue(2000.0);
        EXPECT(near(tab.data().density, 2000.0f));
        EXPECT(preset && preset->currentText() == "Custom");

        EXPECT(tab.save());
        EXPECT(!tab.isModified());
        QFile f(path);
        EXPECT(f.open(QIODevice::ReadOnly));
        PhysicsMaterialData saved;
        EXPECT(ParsePhysicsMaterial(f.readAll().toStdString(), saved));
        EXPECT(near(saved.density, 2000.0f) && near(saved.absorption[0], 0.05f));
    }

    {
        sne::MaterialSettings m = sne::MaterialSettings::fromMatFile("Material {\n    Roughness = 0.5\n    PhysicsMaterial = \"physics/brick.physmat\"\n}\n");
        EXPECT(m.physicsMaterial == "physics/brick.physmat");
        EXPECT(m.toMatFile({}).contains("PhysicsMaterial = \"physics/brick.physmat\""));
        EXPECT(sne::MaterialSettings::fromJson(m.toJson()).physicsMaterial == m.physicsMaterial);
        m.physicsMaterial.clear();
        EXPECT(!m.toMatFile({}).contains("PhysicsMaterial"));
    }

    std::printf(g_failures ? "%d check(s) failed\n" : "all checks passed\n", g_failures);
    return g_failures ? 1 : 0;
}
