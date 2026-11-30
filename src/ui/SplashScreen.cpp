#include "ui/SplashScreen.h"
#include "ui/KesStyle.h"
#include <QCoreApplication>
#include <QGuiApplication>
#include <QPainter>
#include <QScreen>

namespace
{
    SplashScreen* g_splash = nullptr;
    constexpr int kSteps = 6; // status() calls in a startup with a project and a startup map
}

SplashScreen::SplashScreen()
    : QWidget(nullptr, Qt::SplashScreen | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint)
{
    setAttribute(Qt::WA_DeleteOnClose, false);
    m_image.load(QStringLiteral(":/brand/splash.png"));
    setFixedSize(m_image.isNull() ? QSize(640, 360) : m_image.size());
    if (const QScreen* screen = QGuiApplication::primaryScreen())
        move(screen->availableGeometry().center() - rect().center());
    g_splash = this;
}

SplashScreen::~SplashScreen()
{
    if (g_splash == this)
        g_splash = nullptr;
}

void SplashScreen::status(const QString& text)
{
    if (!g_splash || !g_splash->isVisible())
        return;
    g_splash->m_status = text;
    ++g_splash->m_step;
    g_splash->repaint();
    QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
}

void SplashScreen::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    if (m_image.isNull())
        p.fillRect(rect(), kes::style::window());
    else
        p.drawPixmap(rect(), m_image);

    const QRect line(16, height() - 30, width() - 32, 18);
    QFont font = p.font();
    font.setPointSizeF(8.5);
    p.setFont(font);
    p.setPen(kes::style::muted());
    p.drawText(line, Qt::AlignLeft | Qt::AlignVCenter, m_status);
    p.drawText(line, Qt::AlignRight | Qt::AlignVCenter, QStringLiteral(FORGE_VERSION));

    const qreal progress = qMin(1.0, qreal(m_step) / kSteps);
    p.fillRect(QRectF(0, height() - 3, width(), 3), kes::style::panel());
    p.fillRect(QRectF(0, height() - 3, width() * progress, 3), kes::style::accent());
}
