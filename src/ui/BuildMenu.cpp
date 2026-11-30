#include "ui/BuildMenu.h"
#include "assets/AssetEditors.h"
#include "core/EditorContext.h"
#include <QCoreApplication>
#include <QCursor>
#include <QDir>
#include <QEvent>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMenu>
#include <QProcess>
#include <QTimer>
#include <QToolButton>

namespace
{
    // Same test as kbl::findEngineRoot in tools/buildLauncher.
    QString findRootFrom(const QString& start)
    {
        if (start.isEmpty())
            return {};
        QDir dir(QFileInfo(start).isDir() ? start : QFileInfo(start).absolutePath());
        do
        {
            if (QFileInfo::exists(dir.absoluteFilePath("CMakeLists.txt")) &&
                QFileInfo::exists(dir.absoluteFilePath("cmake/KesPackage.cmake")))
                return dir.absolutePath();
        } while (dir.cdUp());
        return {};
    }

    struct ProfileEntry
    {
        QString name;
        QString description;
    };

    QList<ProfileEntry> loadProfiles(const QString& root)
    {
        QList<ProfileEntry> out;
        const QDir dir(root + "/build-profiles");
        for (const QFileInfo& fi : dir.entryInfoList({ "*.json" }, QDir::Files, QDir::Name | QDir::IgnoreCase))
        {
            QFile f(fi.absoluteFilePath());
            if (!f.open(QIODevice::ReadOnly))
                continue;
            const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
            const QString name = o.value("name").toString();
            if (!name.isEmpty())
                out.push_back({ name, o.value("description").toString() });
        }
        return out;
    }

    LogLevel levelOf(const QString& line)
    {
        if (line.contains(": error", Qt::CaseInsensitive) || line.contains(" FAILED") || line.startsWith("error:", Qt::CaseInsensitive))
            return LogLevel::Error;
        if (line.contains(": warning", Qt::CaseInsensitive) || line.startsWith("warning:", Qt::CaseInsensitive))
            return LogLevel::Warning;
        return LogLevel::Info;
    }
}

BuildMenu::BuildMenu(EditorContext* ctx, QWidget* parent)
    : QObject(parent), m_ctx(ctx), m_parent(parent)
{
    m_menu = new QMenu(tr("&Build"), parent);
    connect(m_menu, &QMenu::aboutToShow, this, &BuildMenu::rebuild);
    m_leaveTimer = new QTimer(this);
    m_leaveTimer->setInterval(100);
    connect(m_leaveTimer, &QTimer::timeout, this, &BuildMenu::checkHover);
    rebuild();
}

BuildMenu::~BuildMenu()
{
    if (m_process)
    {
        m_process->disconnect(this);
        m_process->kill();
        m_process->waitForFinished(2000);
    }
}

bool BuildMenu::isBuilding() const
{
    return m_process != nullptr;
}

QString BuildMenu::engineRoot() const
{
    QString root;
    if (m_ctx->project().isValid())
        root = findRootFrom(m_ctx->project().filePath);
    if (root.isEmpty())
        root = findRootFrom(m_ctx->projectDir());
    if (root.isEmpty())
        root = findRootFrom(QCoreApplication::applicationDirPath());
    return root;
}

void BuildMenu::openLauncher()
{
    const QString root = engineRoot();
    AssetEditors::launch(m_ctx, m_parent, "kesBuildLauncher",
                         root.isEmpty() ? QStringList() : QStringList{ QDir::toNativeSeparators(root) });
}

void BuildMenu::rebuild()
{
    m_menu->clear();
    const QString root = engineRoot();
    const QList<ProfileEntry> profiles = root.isEmpty() ? QList<ProfileEntry>() : loadProfiles(root);
    if (profiles.isEmpty())
        m_menu->addAction(root.isEmpty() ? tr("Engine root not found") : tr("No build profiles"))->setEnabled(false);
    for (const ProfileEntry& p : profiles)
    {
        QAction* a = m_menu->addAction(p.name, this, [this, name = p.name]
            { start(name); });
        a->setToolTip(p.description);
        a->setEnabled(!isBuilding());
        if (isBuilding() && p.name == m_profile)
            a->setText(tr("%1 (building)").arg(p.name));
    }
    m_menu->setToolTipsVisible(true);
    if (isBuilding())
    {
        m_menu->addSeparator();
        m_menu->addAction(tr("&Cancel Build"), this, &BuildMenu::cancel);
    }
}

void BuildMenu::start(const QString& profileName)
{
    if (isBuilding())
        return;
    const QString root = engineRoot();
    if (root.isEmpty())
    {
        m_ctx->log(tr("Build: engine root not found."), LogLevel::Error);
        return;
    }
    const QString program = AssetEditors::findProgram(m_ctx, "kesbuild", m_parent);
    if (program.isEmpty())
        return;

    m_profile = profileName;
    m_buffer.clear();
    m_process = new QProcess(this);
    m_process->setProgram(program);
    m_process->setArguments({ "--root", QDir::toNativeSeparators(root), profileName });
    m_process->setWorkingDirectory(root);
    m_process->setProcessChannelMode(QProcess::MergedChannels);
#ifdef Q_OS_WIN
    m_process->setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments* a)
        { a->flags |= 0x08000000; /* CREATE_NO_WINDOW */ });
#endif
    m_cancelled = false;
    m_timer.start();

    connect(m_process, &QProcess::readyRead, this, [this]
        {
        m_buffer += m_process->readAll();
        flush(false); });
    connect(m_process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError e)
        {
        if (e == QProcess::FailedToStart)
        {
            m_ctx->log(tr("Build: could not start kesbuild: %1").arg(m_process->errorString()), LogLevel::Error);
            m_process->deleteLater();
            m_process = nullptr;
            emit buildingChanged(false);
        } });
    connect(m_process, &QProcess::finished, this, [this](int code, QProcess::ExitStatus status)
        {
        m_buffer += m_process->readAll();
        flush(true);
        const QString secs = QString::number(m_timer.elapsed() / 1000.0, 'f', 1);
        if (m_cancelled)
            m_ctx->log(tr("Build \"%1\" cancelled").arg(m_profile), LogLevel::Warning);
        else if (status == QProcess::NormalExit && code == 0)
            m_ctx->log(tr("Build \"%1\" succeeded in %2 s").arg(m_profile, secs));
        else
            m_ctx->log(tr("Build \"%1\" failed after %2 s").arg(m_profile, secs), LogLevel::Error);
        m_process->deleteLater();
        m_process = nullptr;
        emit buildingChanged(false); });

    m_ctx->log(tr("Building \"%1\"...").arg(profileName));
    m_process->start();
    emit buildingChanged(true);
}

QWidget* BuildMenu::createButton(QWidget* parent)
{
    auto* button = new QToolButton(parent);
    button->setObjectName("buildButton");
    button->setText(tr("Build"));
    button->setAutoRaise(true);
    button->setToolButtonStyle(Qt::ToolButtonTextOnly);
    connect(button, &QToolButton::clicked, this, [this, button]
        { popupAbove(button); });
    connect(this, &BuildMenu::buildingChanged, button, [this, button](bool building)
        { button->setText(building ? tr("Building %1...").arg(m_profile) : tr("Build")); });

    // Hovering opens the list; the short delay keeps a passing cursor from triggering it.
    auto* hover = new QTimer(button);
    hover->setSingleShot(true);
    hover->setInterval(150);
    connect(hover, &QTimer::timeout, this, [this, button]
        {
        if (button->underMouse())
            popupAbove(button); });
    class HoverFilter : public QObject
    {
    public:
        HoverFilter(QTimer* t, QObject* parent) : QObject(parent), m_timer(t) {}
        bool eventFilter(QObject*, QEvent* e) override
        {
            if (e->type() == QEvent::Enter)
                m_timer->start();
            else if (e->type() == QEvent::Leave)
                m_timer->stop();
            return false;
        }
        QTimer* m_timer;
    };
    button->installEventFilter(new HoverFilter(hover, button));
    return button;
}

void BuildMenu::popupAbove(QToolButton* button)
{
    if (m_menu->isVisible())
        return;
    rebuild();
    const QSize size = m_menu->sizeHint();
    const QPoint topRight = button->mapToGlobal(QPoint(button->width(), 0));
    m_menu->popup(QPoint(topRight.x() - size.width(), topRight.y() - size.height()));
    m_hoverButton = button;
    m_outsideTicks = 0;
    m_leaveTimer->start();
}

// Closes the list once the cursor has been off both the button and the list for a moment.
void BuildMenu::checkHover()
{
    if (!m_menu->isVisible() || !m_hoverButton)
    {
        m_leaveTimer->stop();
        return;
    }
    const QPoint cursor = QCursor::pos();
    const QRect buttonRect(m_hoverButton->mapToGlobal(QPoint(0, 0)), m_hoverButton->size());
    const bool inside = buttonRect.contains(cursor) || m_menu->geometry().contains(cursor);
    m_outsideTicks = inside ? 0 : m_outsideTicks + 1;
    if (m_outsideTicks >= 3)
    {
        m_leaveTimer->stop();
        m_menu->close();
    }
}

void BuildMenu::cancel()
{
    if (!m_process)
        return;
    m_cancelled = true;
#ifdef Q_OS_WIN
    // kill() only ends kesbuild; cmake/msbuild under it need the whole tree taken down.
    QProcess::execute("taskkill", { "/T", "/F", "/PID", QString::number(m_process->processId()) });
#else
    m_process->kill();
#endif
}

void BuildMenu::flush(bool all)
{
    int start = 0;
    for (int nl; (nl = m_buffer.indexOf('\n', start)) >= 0; start = nl + 1)
    {
        const QString line = QString::fromLocal8Bit(m_buffer.constData() + start, nl - start).trimmed();
        if (!line.isEmpty())
            m_ctx->log(line, levelOf(line));
    }
    m_buffer.remove(0, start);
    if (all && !m_buffer.trimmed().isEmpty())
    {
        const QString line = QString::fromLocal8Bit(m_buffer).trimmed();
        m_ctx->log(line, levelOf(line));
        m_buffer.clear();
    }
}
