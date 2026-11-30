#pragma once
#include <QPixmap>
#include <QString>
#include <QWidget>

// Shown while the editor starts. resource/brand/splash.png is the artwork; the status line is
// drawn over its bottom edge.
class SplashScreen : public QWidget
{
public:
    SplashScreen();
    ~SplashScreen() override;

    // Updates the status line of the open splash, if any, and repaints it right away.
    static void status(const QString& text);

protected:
    void paintEvent(QPaintEvent*) override;

private:
    QPixmap m_image;
    QString m_status;
    int m_step = 0;
};
