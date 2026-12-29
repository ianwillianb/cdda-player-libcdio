#include "mainwindow.h"

#include <QFont>
#include <QGridLayout>
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QVBoxLayout>

namespace
{
QPushButton *makeButton(const QString &text, const QString &name, QWidget *parent)
{
    auto *button = new QPushButton(text, parent);
    button->setObjectName(name);
    button->setMinimumSize(76, 48);
    button->setCursor(Qt::PointingHandCursor);
    return button;
}
}

CdDisplay::CdDisplay(QWidget *parent)
    : QWidget(parent)
{
    setMinimumSize(440, 150);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

void CdDisplay::setPlaybackInfo(int track, int elapsed, int total, const QString &state)
{
    track_ = track;
    elapsed_ = elapsed;
    total_ = total;
    state_ = state;
    update();
}

void CdDisplay::setState(const QString &state)
{
    state_ = state;
    update();
}

void CdDisplay::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    const QRect frame = rect().adjusted(1, 1, -1, -1);
    painter.setPen(QPen(QColor("#54544e"), 1));
    painter.setBrush(QColor("#8c8b83"));
    painter.drawRoundedRect(frame, 6, 6);

    const QRect glass = frame.adjusted(9, 9, -9, -9);
    QLinearGradient glassShade(glass.topLeft(), glass.bottomLeft());
    glassShade.setColorAt(0.0, QColor("#18221c"));
    glassShade.setColorAt(0.45, QColor("#0e1712"));
    glassShade.setColorAt(1.0, QColor("#101a14"));
    painter.setPen(QPen(QColor("#252a24"), 1));
    painter.setBrush(glassShade);
    painter.drawRoundedRect(glass, 3, 3);
    painter.setPen(QPen(QColor(199, 231, 164, 25), 1));
    painter.drawLine(glass.left() + 8, glass.top() + 2,
                     glass.right() - 8, glass.top() + 2);

    const QColor lcd("#c4e39e");
    painter.setPen(lcd);
    QFont labelFont("sans-serif", 8, QFont::DemiBold);
    labelFont.setLetterSpacing(QFont::AbsoluteSpacing, 1.4);
    painter.setFont(labelFont);
    painter.drawText(QRect(glass.left() + 18, glass.top() + 12, 90, 16),
                     Qt::AlignLeft, "TRACK");
    painter.drawText(QRect(glass.left() + 18, glass.top() + 83, 100, 16),
                     Qt::AlignLeft, "ELAPSED");
    painter.drawText(QRect(glass.left() + 180, glass.top() + 83, 100, 16),
                     Qt::AlignLeft, "REMAINING");

    QFont digits("monospace", 30, QFont::DemiBold);
    digits.setStyleHint(QFont::TypeWriter);
    painter.setFont(digits);
    const QString trackText = track_ > 0
                                  ? QString("%1").arg(track_, 02, 10, QChar('0'))
                                  : QString("--");
    painter.drawText(QRect(glass.left() + 18, glass.top() + 28, 130, 50),
                     Qt::AlignLeft | Qt::AlignVCenter, trackText);
    QFont timeFont("monospace", 20, QFont::DemiBold);
    timeFont.setStyleHint(QFont::TypeWriter);
    painter.setFont(timeFont);
    painter.drawText(QRect(glass.left() + 18, glass.top() + 98, 130, 30),
                     Qt::AlignLeft | Qt::AlignVCenter, MainWindow::formatTime(elapsed_));
    painter.drawText(QRect(glass.left() + 180, glass.top() + 98, 150, 30),
                     Qt::AlignLeft | Qt::AlignVCenter,
                     MainWindow::formatTime(qMax(0, total_ - elapsed_)));

    QFont stateFont("sans-serif", 9, QFont::DemiBold);
    stateFont.setLetterSpacing(QFont::AbsoluteSpacing, 1.1);
    painter.setFont(stateFont);
    const QRect stateRect(glass.right() - 142, glass.top() + 14, 118, 18);
    const QColor indicator = state_ == "Playing" ? QColor("#b8e88d")
                             : state_ == "ERROR" ? QColor("#f07e62")
                                                 : QColor("#79836d");
    painter.setPen(Qt::NoPen);
    painter.setBrush(indicator);
    painter.drawEllipse(QRect(stateRect.left(), stateRect.top() + 4, 8, 8));
    painter.setPen(lcd);
    painter.setBrush(Qt::NoBrush);
    painter.drawText(stateRect.adjusted(14, 0, 0, 0),
                     Qt::AlignRight | Qt::AlignVCenter, state_.toUpper());
}

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent)
{
    setWindowTitle("CD Player");
    setMinimumSize(640, 410);

    auto *panel = new QWidget(this);
    panel->setObjectName("panel");
    auto *layout = new QVBoxLayout(panel);
    layout->setContentsMargins(30, 24, 30, 22);
    layout->setSpacing(14);

    auto *header = new QHBoxLayout;
    auto *brand = new QLabel("NOVA", panel);
    brand->setObjectName("brand");
    brand->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    auto *productMark = new QLabel("DIGITAL AUDIO SYSTEM   /   CD-01", panel);
    productMark->setObjectName("productMark");
    productMark->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    header->addWidget(brand);
    header->addStretch();
    header->addWidget(productMark);
    layout->addLayout(header);

    display_ = new CdDisplay(panel);
    layout->addWidget(display_);

    auto *transport = new QGridLayout;
    transport->setContentsMargins(12, 2, 12, 0);
    transport->setSpacing(12);
    auto *previous = makeButton("|◀", "transportButton", panel);
    playPause_ = makeButton("▶", "playButton", panel);
    auto *stopButton = makeButton("■", "transportButton", panel);
    auto *next = makeButton("▶|", "transportButton", panel);
    transport->addWidget(previous, 0, 0);
    transport->addWidget(playPause_, 0, 1);
    transport->addWidget(stopButton, 0, 2);
    transport->addWidget(next, 0, 3);
    layout->addLayout(transport);

    auto *features = new QGridLayout;
    features->setSpacing(10);
    repeat_ = makeButton("REPEAT ALL", "featureButton", panel);
    repeat_->setCheckable(true);
    features->addWidget(repeat_, 0, 0, Qt::AlignHCenter);
    layout->addLayout(features);

    status_ = new QLabel("Starting CD drive...", panel);
    status_->setObjectName("status");
    layout->addWidget(status_);
    setCentralWidget(panel);

    setStyleSheet(R"(
        QWidget#panel {
            background: qlineargradient(x1:0, y1:0, x2:0, y2:1,
                                        stop:0 #d9d8d0, stop:0.45 #c8c7bf,
                                        stop:1 #aaa9a1);
            color: #252722;
            border: 1px solid #797970;
        }
        QLabel#brand {
            color: #343832;
            font-size: 19px;
            font-weight: 800;
            letter-spacing: 4px;
        }
        QLabel#productMark {
            color: #53544d;
            font-size: 9px;
            font-weight: bold;
            letter-spacing: 1.6px;
        }
        QPushButton {
            border: 1px solid #74746c;
            border-radius: 4px;
            background: qlineargradient(x1:0, y1:0, x2:0, y2:1,
                                        stop:0 #f2f1eb, stop:0.48 #deddd6,
                                        stop:1 #c3c2ba);
            color: #30332d;
            font-weight: bold;
        }
        QPushButton:hover {
            background: qlineargradient(x1:0, y1:0, x2:0, y2:1,
                                        stop:0 #ffffff, stop:1 #deddd6);
        }
        QPushButton:pressed, QPushButton:checked {
            background: #9d9d94;
            border-color: #595a53;
        }
        QPushButton#playButton {
            min-width: 94px;
            min-height: 58px;
            color: #315a32;
            font-size: 20px;
        }
        QPushButton#transportButton { font-size: 17px; }
        QPushButton#featureButton {
            min-width: 132px;
            min-height: 34px;
            font-size: 9px;
            letter-spacing: 1px;
        }
        QLabel#status {
            color: #505149;
            font-size: 10px;
            padding-left: 2px;
        }
    )");

    connect(previous, &QPushButton::clicked, &player_, &PlayerThread::previousTrack);
    connect(playPause_, &QPushButton::clicked, this, [this] {
        playing_ = !playing_;
        if (!playing_)
        {
            player_.pause();
            playPause_->setText("▶");
        }
        else
        {
            player_.play();
            playPause_->setText("Ⅱ");
        }
    });
    connect(stopButton, &QPushButton::clicked, this, [this] {
        playing_ = false;
        playPause_->setText("▶");
        player_.stop();
    });
    connect(next, &QPushButton::clicked, &player_, &PlayerThread::nextTrack);
    connect(repeat_, &QPushButton::toggled, &player_, &PlayerThread::setRepeat);

    connect(&player_, &PlayerThread::playbackInfoChanged, this,
            [this](int track, int elapsed, int total, const QString &state) {
                display_->setPlaybackInfo(track, elapsed, total, state);
            });
    connect(&player_, &PlayerThread::statusChanged, this, [this](const QString &status) {
        status_->setText(status);
        display_->setState(status);
        if (status == "Playing")
        {
            playing_ = true;
            playPause_->setText("Ⅱ");
        }
        else if (status == "Paused" || status == "Stopped" || status == "Disc finished")
        {
            playing_ = false;
            playPause_->setText("▶");
        }
    });
    connect(&player_, &PlayerThread::errorOccurred, this, [this](const QString &message) {
        status_->setText(message);
        display_->setState("ERROR");
    });

    player_.start();
}

MainWindow::~MainWindow()
{
    player_.requestInterruption();
    player_.wait();
}

QString MainWindow::formatTime(int seconds)
{
    return QString("%1:%2")
        .arg(seconds / 60, 2, 10, QChar('0'))
        .arg(seconds % 60, 2, 10, QChar('0'));
}
