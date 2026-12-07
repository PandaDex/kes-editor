#include "engineview/EngineWidget.h"
#include "engineview/EngineSceneState.h"

#include <QCoreApplication>
#include <QShowEvent>
#include <QPainter>
#include <QTimer>
#include <QResizeEvent>
#include <algorithm>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif


EngineWidget::EngineWidget(QWidget *parent) : QWidget(parent), m_state(std::make_unique<EngineSceneState>())
{
    setAttribute(Qt::WA_DontCreateNativeAncestors);
    setAttribute(Qt::WA_NativeWindow);
    setAttribute(Qt::WA_PaintOnScreen);
    setAttribute(Qt::WA_NoSystemBackground);
    setAttribute(Qt::WA_OpaquePaintEvent);

    EngineSceneState &s = *m_state;
    s.particles.Init(&s.assets, nullptr, &s.scene);
    s.game.scene = &s.scene;
    s.game.assets = &s.assets;
    s.game.entities = &s.entities;
    s.game.particles = &s.particles;
    s.game.mainCamera = &s.camera;
    s.entities.SetGameContext(&s.game);
    s.scene.SetEntityManager(&s.entities);
}

EngineWidget::~EngineWidget()
{
    joinInitThread();
    m_pendingView.reset();
    m_view.reset();
    m_state->entities.DestroyAll();
    m_state->particles.Clear();
}

QString EngineWidget::backendName() const
{
    return m_view ? m_view->backendName() : QString();
}

QSize EngineWidget::pixelSize() const
{
    return (QSizeF(size()) * devicePixelRatioF()).toSize();
}

void EngineWidget::overlayText(EngineView::Overlay &overlay, const QRect &area, int flags, const QString &text,
                               const QColor &color) const
{
    const QRect bounds = fontMetrics().boundingRect(area, flags, text).adjusted(-2, -2, 2, 2);
    const qreal dpr = devicePixelRatioF();
    QImage image((QSizeF(bounds.size()) * dpr).toSize(), QImage::Format_RGBA8888_Premultiplied);
    image.fill(Qt::transparent);
    image.setDevicePixelRatio(dpr);
    {
        QPainter p(&image);
        p.setFont(font());
        p.setPen(color);
        p.drawText(QRect(QPoint(0, 0), bounds.size()), Qt::AlignCenter, text);
    }
    image.setDevicePixelRatio(1.0);
    overlay.image = image;
    overlay.position = (QPointF(bounds.topLeft()) * dpr).toPoint();
}

void EngineWidget::showEvent(QShowEvent *e)
{
    QWidget::showEvent(e);
    ensureView();
}

void EngineWidget::resizeEvent(QResizeEvent *e)
{
    QWidget::resizeEvent(e);
    update();
}

// Making a renderer (device, swapchain, pipelines) takes about a second in Debug, so it
// runs on a worker thread; the native window is created here on the GUI thread.
bool EngineWidget::ensureView()
{
    if (m_view)
        return true;
    if (m_failed || m_initThread.joinable())
        return false;
    const quintptr window = quintptr(winId());
    const quintptr display = EngineView::nativeDisplay();
    const QSize pixels = pixelSize().expandedTo(QSize(1, 1));
    m_initThread = std::thread([this, window, display, pixels]
    {
        auto view = std::make_unique<EngineView>();
        QString error;
        if (view->init(window, display, pixels, &error, true))
            m_pendingView = std::move(view);
        else
            m_pendingError = error;
        // Dropped by Qt if the widget is gone; the destructor joins first.
        QMetaObject::invokeMethod(this, &EngineWidget::adoptPendingView, Qt::QueuedConnection);
    });
    return false;
}

void EngineWidget::adoptPendingView()
{
    joinInitThread();
    if (m_view || m_failed)
        return;
    if (!m_pendingView)
    {
        m_failed = true;
        emit rendererFailed(m_pendingError);
        return;
    }
    m_view = std::move(m_pendingView);
    m_clock.start();
    update();
}

// DXGI may send messages to the window (owned by this thread) while the worker creates
// the swapchain, so the wait must keep dispatching sent messages or it can deadlock.
void EngineWidget::joinInitThread()
{
    if (!m_initThread.joinable())
        return;
#ifdef Q_OS_WIN
    HANDLE thread = m_initThread.native_handle();
    while (MsgWaitForMultipleObjects(1, &thread, FALSE, INFINITE, QS_SENDMESSAGE) == WAIT_OBJECT_0 + 1)
    {
        MSG msg;
        PeekMessageW(&msg, nullptr, 0, 0, PM_NOREMOVE | PM_QS_SENDMESSAGE);
    }
#endif
    m_initThread.join();
}

// Until the renderer is ready the native window would show stale pixels.
void EngineWidget::paintPlaceholder()
{
#ifdef Q_OS_WIN
    HWND hwnd = reinterpret_cast<HWND>(winId());
    if (HDC dc = GetDC(hwnd))
    {
        RECT rc;
        GetClientRect(hwnd, &rc);
        HBRUSH brush = CreateSolidBrush(RGB(14, 16, 22));
        FillRect(dc, &rc, brush);
        DeleteObject(brush);
        ReleaseDC(hwnd, dc);
    }
#endif
}

void EngineWidget::paintEvent(QPaintEvent *)
{
    if (!isVisible())
        return;
    const QSize pixels = pixelSize();
    if (pixels.isEmpty())
        return;
    if (!ensureView())
    {
        if (!m_failed)
            paintPlaceholder();
        return;
    }
    m_view->resize(pixels);
    const float dt = m_clock.isValid() ? std::min(0.1f, float(m_clock.restart()) / 1000.f) : 0.f;
    EngineDebugGeometry debug;
    EngineView::Overlay overlay;
    prepareFrame(dt, debug, overlay);
    m_view->render(*m_state, debug, overlay);
}
