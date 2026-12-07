#include "PreviewCompiler.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QProcess>

namespace sne {

PreviewCompiler::PreviewCompiler(QObject* parent) : QObject(parent)
{
}

QString PreviewCompiler::engineShaderDir()
{
    const QString deployed = QCoreApplication::applicationDirPath() + QStringLiteral("/content/engine/shaders");
    if (QFile::exists(deployed + QStringLiteral("/kes_common.slang")))
        return deployed;
    return QDir::cleanPath(QStringLiteral(FORGE_SOURCE_DIR "/../../engine/shaders"));
}

void PreviewCompiler::compile(const QString& source)
{
    m_pending = source;
    m_hasPending = true;
    if (m_running == 0) start();
}

void PreviewCompiler::start()
{
    m_hasPending = false;
    m_log.clear();

    if (m_slangc.isEmpty()) {
        emit failed(QStringLiteral("slangc not found. Use File > Locate slangc."));
        return;
    }

    // A new name every compile: the renderer caches programs per shader asset.
    const QString base = m_dir.filePath(QStringLiteral("preview%1").arg(++m_serial));
    m_current = base + QStringLiteral(".slang");
    QFile f(m_current);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        emit failed(QStringLiteral("Could not write the preview shader: ") + f.errorString());
        return;
    }
    f.write(m_pending.toUtf8());
    f.close();

    struct Stage { const char* entry; const char* slangStage; const char* suffix; };
    const Stage stages[] = {{"vsMain", "vertex", "vs"}, {"psMain", "fragment", "ps"}};
    QStringList formats{QStringLiteral("spirv")};
#ifdef Q_OS_WIN
    formats << QStringLiteral("dxbc");
#endif
    const QString include = engineShaderDir();
    m_running = int(std::size(stages)) * int(formats.size());
    for (const Stage& stage : stages) {
        for (const QString& format : formats) {
            const bool spirv = format == QLatin1String("spirv");
            QStringList args{m_current, QStringLiteral("-entry"), QString::fromLatin1(stage.entry),
                             QStringLiteral("-stage"), QString::fromLatin1(stage.slangStage),
                             QStringLiteral("-target"), format, QStringLiteral("-profile"),
                             spirv ? QStringLiteral("spirv_1_3") : QString::fromLatin1(stage.suffix) + QStringLiteral("_5_0"),
                             spirv ? QStringLiteral("-DKES_TARGET_SPIRV=1") : QStringLiteral("-DKES_TARGET_DXBC=1"),
                             QStringLiteral("-matrix-layout-row-major"), QStringLiteral("-O2"),
                             QStringLiteral("-I"), include,
                             QStringLiteral("-o"),
                             base + QLatin1Char('.') + QString::fromLatin1(stage.suffix) + (spirv ? QStringLiteral(".spv") : QStringLiteral(".dxbc"))};
            launch(args);
        }
    }
}

void PreviewCompiler::launch(const QStringList& args)
{
    auto* p = new QProcess(this);
    p->setWorkingDirectory(m_dir.path());
    p->setProcessChannelMode(QProcess::MergedChannels);

    connect(p, &QProcess::finished, this, [this, p](int code, QProcess::ExitStatus status) {
        const QString text = QString::fromUtf8(p->readAll());
        if (code != 0 || status != QProcess::NormalExit)
            m_log += text.isEmpty() ? QStringLiteral("slangc failed.\n") : text;
        p->deleteLater();
        stageDone();
    });
    connect(p, &QProcess::errorOccurred, this, [this, p](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart) return;
        m_log += QStringLiteral("Could not start %1\n").arg(m_slangc);
        p->deleteLater();
        stageDone();
    });

    p->start(m_slangc, args);
}

void PreviewCompiler::stageDone()
{
    if (--m_running > 0) return;

    if (m_hasPending) {
        start();
        return;
    }
    if (!m_log.isEmpty()) {
        emit failed(m_log);
        return;
    }
    emit compiled(m_current);
}

} // namespace sne
