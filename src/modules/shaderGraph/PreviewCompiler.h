#pragma once

#include <QObject>
#include <QString>
#include <QStringList>
#include <QTemporaryDir>

namespace sne {

// Runs slangc on the exported shader with the engine's shader folder on the include
// path, producing the engine's binaries (.vs/.ps .spv, and .dxbc on Windows) next to a
// copy of the source. One compile runs at a time; only the newest pending source is kept.
class PreviewCompiler : public QObject {
    Q_OBJECT
public:
    explicit PreviewCompiler(QObject* parent = nullptr);

    void setSlangc(const QString& path) { m_slangc = path; }
    QString slangc() const { return m_slangc; }

    void compile(const QString& source);

    // The engine's shader sources (kes_common.slang and the files it includes).
    static QString engineShaderDir();

signals:
    // sourcePath: absolute .slang path whose compiled binaries sit beside it.
    void compiled(const QString& sourcePath);
    void failed(const QString& log);

private:
    void start();
    void launch(const QStringList& args);
    void stageDone();

    QString m_slangc;
    QTemporaryDir m_dir;
    QString m_pending;
    QString m_current; // source path of the running compile
    int m_serial = 0;
    bool m_hasPending = false;
    int m_running = 0;
    QString m_log;
};

} // namespace sne
