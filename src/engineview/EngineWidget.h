#pragma once
#include "engineview/EngineView.h"
#include <QElapsedTimer>
#include <QWidget>
#include <memory>
#include <thread>

struct EngineSceneState;

// Base for preview widgets drawn by the engine: a native window with its own renderer
// and scene (assets, scene, camera, particles). Subclasses fill the scene and camera
// in prepareFrame; paint with update() as usual.
class EngineWidget : public QWidget
{
    Q_OBJECT
public:
    explicit EngineWidget(QWidget *parent = nullptr);
    ~EngineWidget() override;

    QPaintEngine *paintEngine() const override { return nullptr; }
    // The renderer is created on a worker thread when first shown; empty until it is
    // ready or when it failed.
    QString backendName() const;

signals:
    void rendererFailed(const QString &error);

protected:
    EngineSceneState &engineState() { return *m_state; }
    QSize pixelSize() const;
    // Text drawn by QPainter into the overlay, placed in `area` (logical pixels) by Qt alignment flags.
    void overlayText(EngineView::Overlay &overlay, const QRect &area, int flags, const QString &text, const QColor &color) const;
    // Seconds since the last frame (0 for the first), clamped to 0.1.
    virtual void prepareFrame(float dt, EngineDebugGeometry &debug, EngineView::Overlay &overlay) = 0;

    void paintEvent(QPaintEvent *) override;
    void resizeEvent(QResizeEvent *) override;
    void showEvent(QShowEvent *) override;

private:
    bool ensureView();
    void adoptPendingView();
    void joinInitThread();
    void paintPlaceholder();

    std::unique_ptr<EngineSceneState> m_state;
    std::unique_ptr<EngineView> m_view;
    std::thread m_initThread;
    std::unique_ptr<EngineView> m_pendingView; // written by m_initThread, read after joining it
    QString m_pendingError;
    QElapsedTimer m_clock;
    bool m_failed = false;
};
