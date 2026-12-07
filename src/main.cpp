#include "ui/MainWindow.h"
#include "ui/KesStyle.h"
#include "ui/SplashScreen.h"
#include "compile/MapCompiler.h"
#include "core/EditorContext.h"
#include <QApplication>
#include <QCoreApplication>
#include <QFileInfo>
#include <QTextStream>
#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QFile>
#include <QSettings>
#include <QStandardPaths>
#include <QSurfaceFormat>

int main(int argc, char** argv)
{
    if (argc == 4 && QString::fromLocal8Bit(argv[1]) == "--compile")
    {
        QCoreApplication app(argc, argv);
        QCoreApplication::setApplicationName("KES Editor");
        QCoreApplication::setOrganizationName("kes");

        EditorContext context;
        QString error;
        const QString mapPath = QString::fromLocal8Bit(argv[2]);
        const QString projectPath = KesProject::findUpwards(QFileInfo(mapPath).absolutePath());
        if (!projectPath.isEmpty() && !context.loadProject(projectPath, &error, false))
            QTextStream(stderr) << "Warning: " << error << '\n';
        if (context.project().isValid())
            QTextStream(stdout) << "Project: " << context.project().filePath << '\n';
        if (!context.doc()->load(mapPath, &error))
        {
            QTextStream(stderr) << "Error: " << error << '\n';
            return 1;
        }

        CompileContext compile;
        compile.settings.outputPath = QString::fromLocal8Bit(argv[3]);
        compile.registry = context.registry();
        compile.materials = context.materials();
        compile.map = context.doc()->snapshot();
        const bool success = createMapCompiler()->compile(compile);
        for (const QString& line : compile.log)
            QTextStream(success ? stdout : stderr) << line << '\n';
        return success ? 0 : 1;
    }

    QSurfaceFormat fmt;
    fmt.setVersion(4, 5);
    fmt.setProfile(QSurfaceFormat::CoreProfile);
    fmt.setDepthBufferSize(24);
    fmt.setSamples(4);
    QSurfaceFormat::setDefaultFormat(fmt);
    QApplication::setAttribute(Qt::AA_ShareOpenGLContexts);
    // Qt's native Windows file dialogs keep the main thread blocked for seconds after closing.
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
#ifdef Q_OS_LINUX
    // The engine's embedded views only have an X11 surface path; Wayland sessions go through XWayland.
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))
        qputenv("QT_QPA_PLATFORM", "xcb");
#endif

    QApplication app(argc, argv);
    QApplication::setApplicationName("KES Editor");
    QApplication::setOrganizationName("kes");
    kes::style::apply(app);

    auto* splash = new SplashScreen;
    splash->show();
    SplashScreen::status(QObject::tr("Starting"));

    MainWindow w;
    w.openStartupFiles(argc > 1 ? QString::fromLocal8Bit(argv[1]) : QString());

    SplashScreen::status(QObject::tr("Preparing viewports"));
    w.setWindowOpacity(0.0);
    w.show();
    QElapsedTimer warmup;
    warmup.start();
    while (warmup.elapsed() < 150)
        QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents, 16);
    w.setWindowOpacity(1.0);
    w.raise();
    w.activateWindow();
    delete splash;

    w.promptForProjectIfNeeded();
    return app.exec();
}
