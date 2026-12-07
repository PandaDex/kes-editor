#include "assets/AssetImporter.h"
#include "assets/AssetEditors.h"
#include "assets/AssetTypeMap.h"
#include "assets/ModelImportDialog.h"
#include "core/EditorContext.h"
#include "core/TextureFile.h"
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QMessageBox>
#include <QThread>
#include <QSettings>
#include <algorithm>
#include "asset_import.h"

namespace
{
    const ImportRule* ruleFor(const QString& path)
    {
        const QString suffix = QFileInfo(path).suffix().toLower();
        for (const ImportRule& rule : kImportRules)
            if (rule.sources.contains(suffix))
                return &rule;
        return nullptr;
    }

    QString patterns(const QStringList& suffixes)
    {
        QStringList out;
        for (const QString& s : suffixes)
            out << "*." + s;
        return out.join(' ');
    }
}

AssetImporter::AssetImporter(EditorContext* ctx, QWidget* dialogParent)
    : QObject(dialogParent), m_ctx(ctx), m_parent(dialogParent)
{
}

AssetImporter::~AssetImporter()
{
    if (m_thread)
        m_thread->wait();
}

bool AssetImporter::canImport(const QString& path)
{
    return ruleFor(path) != nullptr;
}

QString AssetImporter::dialogFilter()
{
    QStringList all;
    QStringList filters;
    for (const ImportRule& rule : kImportRules)
    {
        all << rule.sources;
        filters << QString("%1 (%2)").arg(rule.label, patterns(rule.sources));
    }
    filters.prepend(tr("All importable files (%1)").arg(patterns(all)));
    return filters.join(";;");
}

void AssetImporter::importDialog(const QString& destFolder)
{
    QSettings settings;
    const QStringList files = QFileDialog::getOpenFileNames(m_parent, tr("Import Assets"),
        settings.value("import/lastDir").toString(), dialogFilter());
    if (files.isEmpty())
        return;
    settings.setValue("import/lastDir", QFileInfo(files.first()).absolutePath());
    import(files, destFolder);
}

void AssetImporter::import(const QStringList& files, const QString& destFolder)
{
    const QString content = m_ctx->projectDir();
    if (content.isEmpty())
    {
        m_ctx->log(tr("Open a project before importing assets."), LogLevel::Warning);
        return;
    }

    QStringList models;
    for (const QString& file : files)
    {
        const ImportRule* rule = ruleFor(file);
        if (rule && rule->output == "kmodel")
            models << file;
    }
    ModelImportChoice modelChoice;
    if (!models.isEmpty() && !ModelImportDialog::ask(models, content, m_parent, modelChoice))
        return;
    const bool animationsOnly = !modelChoice.mesh;

    QList<Job> jobs;
    QStringList existing;
    for (const QString& file : files)
    {
        const ImportRule* rule = ruleFor(file);
        if (!rule)
        {
            m_ctx->log(tr("Can't import %1: unsupported file type.").arg(QFileInfo(file).fileName()), LogLevel::Warning);
            continue;
        }
        const QString folder = destFolder.isEmpty() ? QDir(content).absoluteFilePath(rule->folder) : destFolder;
        Job job;
        job.input = QFileInfo(file).absoluteFilePath();
        job.output = QDir(folder).absoluteFilePath(QFileInfo(file).completeBaseName() + "." + rule->output);
        if (rule->output == "kmodel")
        {
            job.writesFile = modelChoice.mesh;
            job.writesClips = modelChoice.animations;
            job.mesh = modelChoice.mesh;
            job.animations = modelChoice.animations;
            if (modelChoice.mesh)
                job.lodCount = modelChoice.lodCount;
            if (animationsOnly && !modelChoice.targetModel.isEmpty())
                job.output = QFileInfo(modelChoice.targetModel).absoluteFilePath();
            job.clipDir = folder;
        }
        else if (rule->output == "ktex")
        {
            const QString groups = TextureFile::groupsPath(m_ctx->project());
            if (!groups.isEmpty() && QFileInfo::exists(groups))
                job.textureGroups = groups;
        }
        QDir().mkpath(QFileInfo(job.output).absolutePath());
        if (job.writesFile && QFileInfo::exists(job.output))
            existing << QDir(content).relativeFilePath(job.output);
        jobs << job;
    }
    if (jobs.isEmpty())
        return;

    if (!existing.isEmpty())
    {
        const auto answer = QMessageBox::question(m_parent, tr("Overwrite assets"),
            tr("These assets already exist:\n\n%1\n\nOverwrite them? \"No\" skips them.").arg(existing.join('\n')),
            QMessageBox::Yes | QMessageBox::No | QMessageBox::Cancel, QMessageBox::Yes);
        if (answer == QMessageBox::Cancel)
            return;
        if (answer == QMessageBox::No)
            jobs.erase(std::remove_if(jobs.begin(), jobs.end(), [](const Job& j)
                           { return j.writesFile && QFileInfo::exists(j.output); }),
                jobs.end());
    }

    m_queue << jobs;
    if (!busy())
        startNext();
}

struct AssetImporter::Outcome
{
    AssetImportResult result;
};

void AssetImporter::startNext()
{
    if (m_queue.isEmpty())
    {
        if (m_texturesChanged)
            m_ctx->materials()->reload();
        if (!m_outputs.isEmpty())
            emit imported(m_outputs);
        m_outputs.clear();
        m_texturesChanged = false;
        return;
    }

    m_current = m_queue.takeFirst();
    m_started = QDateTime::currentDateTime();
    m_ctx->log(tr("Importing %1 ...").arg(QFileInfo(m_current.input).fileName()));

    AssetImportRequest request;
    request.input = QDir::toNativeSeparators(m_current.input).toStdString();
    request.output = QDir::toNativeSeparators(m_current.output).toStdString();
    request.model.mesh = m_current.mesh;
    request.model.animations = m_current.animations;
    request.model.autoLodCount = m_current.lodCount;
    if (m_current.writesClips)
        request.model.animationDir = QDir::toNativeSeparators(m_current.clipDir).toStdString();
    request.texture.groupsPath = QDir::toNativeSeparators(m_current.textureGroups).toStdString();

    auto outcome = std::make_shared<Outcome>();
    m_outcome = outcome;
    m_thread = QThread::create([outcome, request]() { outcome->result = ImportAsset(request); });
    connect(m_thread, &QThread::finished, this, &AssetImporter::finishJob);
    m_thread->start();
}

void AssetImporter::finishJob()
{
    if (!m_thread)
        return;
    m_thread->deleteLater();
    m_thread = nullptr;
    const AssetImportResult result = std::move(m_outcome->result);
    m_outcome.reset();

    const QString content = m_ctx->projectDir();
    const bool ok = result.ok && (!m_current.writesFile || QFileInfo::exists(m_current.output));
    if (ok)
    {
        if (m_current.writesFile)
        {
            m_outputs << m_current.output;
            m_ctx->log(tr("Imported %1").arg(QDir(content).relativeFilePath(m_current.output)));
        }
        else
        {
            m_ctx->log(tr("Imported animations from %1").arg(QFileInfo(m_current.input).fileName()));
        }
        if (m_current.output.endsWith(".ktex", Qt::CaseInsensitive))
            m_texturesChanged = true;

        for (const std::string& warning : result.warnings)
            m_ctx->log(tr("Warning: %1").arg(QString::fromStdString(warning)), LogLevel::Warning);

        const QFileInfo model(m_current.output);
        if (m_current.writesClips)
        {
            const QFileInfoList clips = QDir(m_current.clipDir).entryInfoList({ model.completeBaseName() + "_*.kanim" }, QDir::Files);
            for (const QFileInfo& clip : clips)
                if (clip.lastModified() >= m_started.addSecs(-2))
                {
                    m_outputs << clip.absoluteFilePath();
                    m_ctx->log(tr("  animation %1").arg(QDir(content).relativeFilePath(clip.absoluteFilePath())));
                }
        }
    }
    else
    {
        const QString reason = result.ok ? tr("no output was written") : QString::fromStdString(result.error);
        m_ctx->log(tr("Import of %1 failed: %2").arg(QFileInfo(m_current.input).fileName(), reason), LogLevel::Error);
    }
    startNext();
}
