// In-process asset import: ImportAsset for each source kind, and AssetImporter's queue writing into
// the project folders without the old model-importer process.
#include "asset_import.h"
#include "assets/AssetImporter.h"
#include "core/EditorContext.h"
#include "kmodel.h"
#include "sound_file.h"
#include "texture_file.h"

#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QImage>
#include <QSettings>
#include <QTemporaryDir>
#include <cmath>
#include <cstdio>
#include <cstring>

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

static void writeFile(const QString& path, const QByteArray& data)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    if (f.open(QIODevice::WriteOnly))
        f.write(data);
}

static QByteArray cubeObj()
{
    return "v -1 -1 -1\nv 1 -1 -1\nv 1 1 -1\nv -1 1 -1\nv -1 -1 1\nv 1 -1 1\nv 1 1 1\nv -1 1 1\n"
           "usemtl stone\n"
           "f 1 2 3\nf 1 3 4\nf 5 7 6\nf 5 8 7\nf 1 5 6\nf 1 6 2\n"
           "usemtl metal\n"
           "f 2 6 7\nf 2 7 3\nf 4 3 7\nf 4 7 8\nf 1 4 8\nf 1 8 5\n";
}

static QByteArray sineWav(int frames, int rate)
{
    QByteArray pcm;
    for (int i = 0; i < frames; ++i)
    {
        const int16_t s = int16_t(std::sin(i * 0.05) * 12000.0);
        pcm.append(reinterpret_cast<const char*>(&s), 2);
    }
    auto u32 = [](uint32_t v) { return QByteArray(reinterpret_cast<const char*>(&v), 4); };
    auto u16 = [](uint16_t v) { return QByteArray(reinterpret_cast<const char*>(&v), 2); };
    QByteArray wav = "RIFF" + u32(36 + pcm.size()) + "WAVE";
    wav += "fmt " + u32(16) + u16(1) + u16(1) + u32(rate) + u32(rate * 2) + u16(2) + u16(16);
    wav += "data" + u32(pcm.size()) + pcm;
    return wav;
}

static void writePng(const QString& path)
{
    QImage image(8, 4, QImage::Format_RGBA8888);
    image.fill(QColor(200, 40, 20));
    QDir().mkpath(QFileInfo(path).absolutePath());
    image.save(path, "PNG");
}

static std::string str(const QString& s) { return QDir::toNativeSeparators(s).toStdString(); }

int main(int argc, char** argv)
{
    QApplication app(argc, argv);
    QApplication::setOrganizationName("kes-tests");
    QApplication::setApplicationName("importer_test");
    QSettings().clear();

    QTemporaryDir dir;
    const QString src = dir.path() + "/source";
    writeFile(src + "/crate.obj", cubeObj());
    writeFile(src + "/beep.wav", sineWav(4000, 22050));
    writePng(src + "/brick.png");
    writeFile(src + "/notes.txt", "x");

    // ImportAsset directly
    {
        AssetImportRequest request;
        request.input = str(src + "/crate.obj");
        request.output = str(dir.path() + "/out/crate"); // no extension: .kmodel is added
        request.model.autoLodCount = 0;
        const AssetImportResult result = ImportAsset(request);
        EXPECT(result.ok);
        EXPECT(QString::fromStdString(result.output).endsWith(".kmodel"));
        KModelData model;
        std::string error;
        EXPECT(LoadKModelFile(result.output.c_str(), model, &error));
        EXPECT(!model.meshes.empty());
        EXPECT(model.materials.size() == 2);
    }
    {
        AssetImportRequest request;
        request.input = str(src + "/beep.wav");
        const AssetImportResult result = ImportAsset(request);
        EXPECT(result.ok);
        EXPECT(QString::fromStdString(result.output).endsWith(".snd"));
        SoundFileData sound;
        EXPECT(LoadSndFile(result.output.c_str(), sound));
        EXPECT(sound.sampleRate == 22050);
        EXPECT(sound.channels == 1);
        EXPECT(sound.frameCount == 4000);
        EXPECT(!sound.encoded.empty()); // QOA by default

        request.soundPcm = true;
        request.output = str(dir.path() + "/out/beep_pcm.snd");
        const AssetImportResult pcm = ImportAsset(request);
        EXPECT(pcm.ok);
        SoundFileData pcmSound;
        EXPECT(LoadSndFile(pcm.output.c_str(), pcmSound));
        EXPECT(pcmSound.samples.size() == 4000);
    }
    {
        AssetImportRequest request;
        request.input = str(src + "/brick.png");
        request.output = str(dir.path() + "/out/brick.ktex");
        const AssetImportResult result = ImportAsset(request);
        EXPECT(result.ok);
        TextureFileData texture;
        EXPECT(LoadKTexFile(result.output.c_str(), texture));
        EXPECT(texture.width == 8 && texture.height == 4);
    }
    {
        AssetImportRequest request;
        request.input = str(src + "/notes.txt");
        const AssetImportResult result = ImportAsset(request);
        EXPECT(!result.ok);
        EXPECT(!result.error.empty());

        request.input = str(src + "/missing.obj");
        const AssetImportResult missing = ImportAsset(request);
        EXPECT(!missing.ok);
        EXPECT(!missing.error.empty());
    }

    // AssetImporter: background queue into the project's folders (textures/, sounds/)
    {
        const QString content = dir.path() + "/content";
        QDir().mkpath(content);
        EditorContext ctx;
        ctx.setProjectDir(content);
        QStringList errors;
        QObject::connect(&ctx, &EditorContext::logMessage, [&errors](const QString& text, int level)
            {
            if (level == int(LogLevel::Error))
                errors << text; });

        AssetImporter importer(&ctx, nullptr);
        QStringList outputs;
        bool done = false;
        QObject::connect(&importer, &AssetImporter::imported, [&](const QStringList& o)
            {
            outputs = o;
            done = true; });
        importer.import({ src + "/brick.png", src + "/beep.wav", src + "/notes.txt" });
        EXPECT(importer.busy());

        QElapsedTimer timer;
        timer.start();
        while (!done && timer.elapsed() < 30000)
            app.processEvents(QEventLoop::AllEvents, 50);
        EXPECT(done);
        EXPECT(!importer.busy());
        EXPECT(errors.isEmpty());
        EXPECT(outputs.size() == 2);
        EXPECT(QFileInfo::exists(content + "/textures/brick.ktex"));
        EXPECT(QFileInfo::exists(content + "/sounds/beep.snd"));
        for (const QString& e : errors)
            std::printf("  log: %s\n", qPrintable(e));
    }

    if (g_failures == 0)
        std::printf("importer_test: all passed\n");
    return g_failures == 0 ? 0 : 1;
}
