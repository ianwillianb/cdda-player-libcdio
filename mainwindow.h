#pragma once

#include "playerthread.h"

#include <QMainWindow>

class QLabel;
class QPushButton;

class CdDisplay final : public QWidget
{
    Q_OBJECT

public:
    explicit CdDisplay(QWidget *parent = nullptr);
    void setPlaybackInfo(int track, int elapsed, int total, const QString &state);
    void setState(const QString &state);

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    int track_ = 0;
    int elapsed_ = 0;
    int total_ = 0;
    QString state_ = "INSERT DISC";
};

class MainWindow final : public QMainWindow
{
    Q_OBJECT

public:
    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow() override;
    static QString formatTime(int seconds);

private:
    CdDisplay *display_ = nullptr;
    QLabel *status_ = nullptr;
    QPushButton *playPause_ = nullptr;
    QPushButton *repeat_ = nullptr;
    PlayerThread player_;
    bool playing_ = false;
};
