#include "mainwindow.h"

#include "android/app/src/main/cpp/AudioImport.h"

#include <QAudioOutput>
#include <QAudioDevice>
#include <QAudioFormat>
#include <QAudioSink>
#include <QActionGroup>
#include <QComboBox>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFont>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QJsonValue>
#include <QListWidget>
#include <QListWidgetItem>
#include <QMediaMetaData>
#include <QMediaPlayer>
#include <QMediaDevices>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPushButton>
#include <QRandomGenerator>
#include <QProcess>
#include <QSet>
#include <QSettings>
#include <QStandardPaths>
#include <QTimer>
#include <QUrlQuery>
#include <QVBoxLayout>
#include <QWidget>
#include <QColor>
#include <QDial>
#include <QLabel>
#include <QPainter>
#include <QSlider>
#include <QMenu>
#include <QMouseEvent>
#include <QtMath>
#include <QVariant>

namespace
{
/** @brief Reads a named theme color, falling back when the theme omits or corrupts it. */
QColor themeColor(const QJsonObject &theme, const char *name, const QColor &fallback)
{
    const QColor color(theme.value(QLatin1String(name)).toString());
    return color.isValid() ? color : fallback;
}

/** @brief Creates a consistently sized, named receiver control button. */
QPushButton *makeButton(const QString &text, const QString &name, QWidget *parent)
{
    auto *button = new QPushButton(text, parent);
    button->setObjectName(name);
    button->setMinimumSize(76, 48);
    button->setCursor(Qt::PointingHandCursor);
    return button;
}
}

/**
 * @brief Paints the outer receiver chassis with a brushed-metal finish.
 *
 * This widget paints its own opaque background so the subtle horizontal grain
 * and corner screws remain consistent beneath child controls and on resize.
 */
class ReceiverPanel final : public QWidget
{
public:
    explicit ReceiverPanel(QWidget *parent = nullptr)
        : QWidget(parent)
    {
        setAttribute(Qt::WA_OpaquePaintEvent);
    }

    void setTheme(const QJsonObject &theme)
    {
        theme_ = theme;
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const QRectF area = rect();
        QLinearGradient gradient(area.topLeft(), area.bottomLeft());
        gradient.setColorAt(0, QColor(theme_.value("panelTop").toString("#353535")));
        gradient.setColorAt(1, QColor(theme_.value("panelBottom").toString("#1b1c1c")));
        painter.fillRect(area, gradient);

        // Alternating translucent lines add a low-contrast brushed-metal grain.
        const QColor edge(theme_.value("border").toString("#786342"));
        for (int y = 0; y < height(); y += 3)
        {
            QColor grain = (y % 2 == 0) ? QColor(255, 255, 255, 10)
                                        : QColor(0, 0, 0, 12);
            painter.setPen(grain);
            painter.drawLine(0, y, width(), y);
        }
        painter.setBrush(Qt::NoBrush);
        painter.setPen(QPen(edge, 1));
        painter.drawRect(rect().adjusted(1, 1, -2, -2));

        const qreal radius = qMin(width(), height()) * 0.012;
        const qreal offset = radius * 2.2;
        const QPointF screws[] = {
            {offset, offset}, {width() - offset, offset},
            {offset, height() - offset}, {width() - offset, height() - offset}};
        for (const QPointF &center : screws)
        {
            QRadialGradient screw(center - QPointF(radius * 0.25, radius * 0.3),
                                 radius * 1.8);
            screw.setColorAt(0, QColor("#787874"));
            screw.setColorAt(1, QColor("#1c1d1d"));
            painter.setPen(QPen(QColor("#111"), 1));
            painter.setBrush(screw);
            painter.drawEllipse(center, radius, radius);
            painter.setPen(QPen(QColor(8, 9, 9, 190), qMax(1.0, radius * 0.12)));
            painter.drawLine(center + QPointF(-radius * 0.42, radius * 0.42),
                             center + QPointF(radius * 0.42, -radius * 0.42));
        }
    }

private:
    QJsonObject theme_;
};

namespace
{
/** @brief Draws the small themed compact-disc illustration used by the track card. */
class DiscArt final : public QWidget
{
public:
    explicit DiscArt(QWidget *parent = nullptr)
        : QWidget(parent)
    {
        setMinimumSize(74, 74);
        setMaximumSize(74, 74);
    }

    void setAccent(const QColor &accent)
    {
        accent_ = accent;
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const QPointF center = rect().center();
        const qreal radius = qMin(width(), height()) * 0.44;
        QRadialGradient metal(center - QPointF(radius * 0.3, radius * 0.35),
                              radius * 1.7);
        metal.setColorAt(0, Qt::white);
        metal.setColorAt(0.55, QColor("#b4b8b5"));
        metal.setColorAt(1, QColor("#4e5353"));
        painter.setPen(Qt::NoPen);
        painter.setBrush(metal);
        painter.drawEllipse(center, radius, radius);
        // Fine concentric rings suggest reflective optical-disc grooves.
        painter.setPen(QPen(QColor(54, 58, 57, 115), radius * 0.012));
        for (int ring = 1; ring <= 7; ++ring)
        {
            const qreal ringRadius = radius * (0.42 + ring * 0.065);
            painter.drawEllipse(center, ringRadius, ringRadius);
        }
        QColor tint = property("accent").value<QColor>();
        if (!tint.isValid())
        {
            tint = accent_;
        }
        tint.setAlpha(68);
        painter.setPen(Qt::NoPen);
        painter.setBrush(tint);
        painter.drawEllipse(center, radius * 0.96, radius * 0.96);
        QRadialGradient hub(center, radius * 0.27);
        hub.setColorAt(0, QColor("#787c79"));
        hub.setColorAt(1, QColor("#1e201f"));
        painter.setBrush(hub);
        painter.drawEllipse(center, radius * 0.27, radius * 0.27);
        painter.setBrush(QColor("#090a0a"));
        painter.drawEllipse(center, radius * 0.075, radius * 0.075);
    }

private:
    QColor accent_ = QColor("#e3a64d");
};

/**
 * @brief Receiver-style volume dial with a custom 270-degree interactive arc.
 *
 * QDial supplies keyboard and accessibility behavior; these mouse handlers
 * map a pointer angle onto the visible arc so the control stays aligned with
 * its custom-painted tick marks.
 */
class ReceiverVolumeDial final : public QDial
{
public:
    explicit ReceiverVolumeDial(QWidget *parent = nullptr)
        : QDial(parent)
    {
        setRange(0, 100);
        setNotchesVisible(true);
        setWrapping(false);
    }

    void setAccent(const QColor &accent)
    {
        accent_ = accent;
        update();
    }

protected:
    void mousePressEvent(QMouseEvent *event) override
    {
        if (event->button() == Qt::LeftButton)
        {
            updateFromPoint(event->position());
            event->accept();
            return;
        }
        QDial::mousePressEvent(event);
    }

    void mouseMoveEvent(QMouseEvent *event) override
    {
        if (event->buttons().testFlag(Qt::LeftButton))
        {
            updateFromPoint(event->position());
            event->accept();
            return;
        }
        QDial::mouseMoveEvent(event);
    }

    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const QPointF center = rect().center();
        const qreal radius = qMin(width(), height()) * 0.34;
        const qreal tickRadius = radius * 1.34;
        for (int index = 0; index <= 24; ++index)
        {
            const qreal angle = qDegreesToRadians(135.0 + index * 11.25);
            const qreal inner = tickRadius * (index % 3 == 0 ? 0.86 : 0.91);
            painter.setPen(QPen(index / 24.0 <= value() / 100.0
                                    ? accent_ : QColor(190, 169, 128, 100),
                                index % 3 == 0 ? 2.4 : 1.4));
            painter.drawLine(center + QPointF(qCos(angle) * inner, qSin(angle) * inner),
                             center + QPointF(qCos(angle) * tickRadius,
                                              qSin(angle) * tickRadius));
        }
        QLinearGradient rim(center - QPointF(radius, radius),
                            center + QPointF(radius, radius));
        rim.setColorAt(0, QColor("#181919"));
        rim.setColorAt(0.5, QColor("#6f6f6a"));
        rim.setColorAt(1, QColor("#141515"));
        painter.setPen(Qt::NoPen);
        painter.setBrush(rim);
        painter.drawEllipse(center, radius * 1.15, radius * 1.15);
        QRadialGradient face(center - QPointF(radius * 0.22, radius * 0.24),
                             radius * 1.5);
        face.setColorAt(0, QColor("#5b5b56"));
        face.setColorAt(0.55, QColor("#292a29"));
        face.setColorAt(1, QColor("#111212"));
        painter.setBrush(face);
        painter.drawEllipse(center, radius, radius);
        painter.setBrush(Qt::NoBrush);
        painter.setPen(QPen(accent_, radius * 0.035));
        painter.drawEllipse(center, radius * 0.94, radius * 0.94);
        const qreal angle = qDegreesToRadians(135.0 + value() * 2.7);
        painter.setPen(QPen(QColor("#ebe2ca"), radius * 0.055));
        painter.drawLine(center, center + QPointF(qCos(angle) * radius * 0.7,
                                                  qSin(angle) * radius * 0.7));
        painter.setPen(Qt::NoPen);
        painter.setBrush(accent_);
        painter.drawEllipse(center, radius * 0.09, radius * 0.09);
    }

private:
    void updateFromPoint(const QPointF &point)
    {
        const qreal dx = point.x() - width() / 2.0;
        const qreal dy = point.y() - height() / 2.0;
        qreal angle = qRadiansToDegrees(qAtan2(dy, dx));
        if (angle < 0)
        {
            angle += 360.0;
        }
        // The dial occupies the 135..405 degree arc; clamp its dead zone to an endpoint.
        qreal offset = angle - 135.0 + 360.0;
        if (offset >= 360.0)
        {
            offset -= 360.0;
        }
        setValue(qBound(0, qRound(offset / 270.0 * 100.0), 100));
    }

    QColor accent_ = QColor("#e3a64d");
};
}

CdDisplay::CdDisplay(QWidget *parent)
    : QWidget(parent)
{
    setMinimumSize(440, 138);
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

void CdDisplay::setTheme(const QJsonObject &theme)
{
    theme_ = theme;
    update();
}

void CdDisplay::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    const QRect frame = rect().adjusted(1, 1, -1, -1);
    const QColor border = themeColor(theme_, "border", QColor("#54544e"));
    painter.setPen(QPen(border, 1));
    painter.setBrush(themeColor(theme_, "panelBottom", QColor("#8c8b83")));
    painter.drawRoundedRect(frame, 6, 6);

    const QRect glass = frame.adjusted(9, 9, -9, -9);
    QLinearGradient glassShade(glass.topLeft(), glass.bottomLeft());
    glassShade.setColorAt(0.0, themeColor(theme_, "lcdTop", QColor("#18221c")));
    glassShade.setColorAt(0.45, themeColor(theme_, "lcdBottom", QColor("#0e1712")));
    glassShade.setColorAt(1.0, themeColor(theme_, "lcdBottom", QColor("#101a14")));
    painter.setPen(QPen(border.darker(150), 1));
    painter.setBrush(glassShade);
    painter.drawRoundedRect(glass, 3, 3);
    QColor lcd = themeColor(theme_, "lcdText", QColor("#c4e39e"));
    QColor reflection = lcd;
    reflection.setAlpha(25);
    painter.setPen(QPen(reflection, 1));
    painter.drawLine(glass.left() + 8, glass.top() + 2,
                     glass.right() - 8, glass.top() + 2);

    painter.setPen(lcd);
    QFont labelFont("sans-serif", 8, QFont::DemiBold);
    labelFont.setLetterSpacing(QFont::AbsoluteSpacing, 1.4);
    painter.setFont(labelFont);
    painter.drawText(QRect(glass.left() + 18, glass.top() + 11, 220, 16),
                     Qt::AlignLeft, "NOW PLAYING  ·  CD-01");

    QFont digits("monospace", 30, QFont::DemiBold);
    digits.setStyleHint(QFont::TypeWriter);
    painter.setFont(digits);
    const QString trackText = track_ > 0
                                  ? QString("%1").arg(track_, 02, 10, QChar('0'))
                                  : QString("--");
    painter.drawText(QRect(glass.left() + 145, glass.top() + 24, 110, 50),
                     Qt::AlignLeft | Qt::AlignVCenter, trackText);
    painter.setFont(labelFont);
    painter.drawText(QRect(glass.left() + 145, glass.top() + 12, 90, 16),
                     Qt::AlignLeft, "TRACK");
    painter.drawText(QRect(glass.left() + 145, glass.top() + 74, 100, 16),
                     Qt::AlignLeft, "ELAPSED");
    painter.drawText(QRect(glass.left() + 285, glass.top() + 74, 120, 16),
                     Qt::AlignLeft, "REMAINING");
    QFont timeFont("monospace", 20, QFont::DemiBold);
    timeFont.setStyleHint(QFont::TypeWriter);
    painter.setFont(timeFont);
    painter.drawText(QRect(glass.left() + 145, glass.top() + 88, 125, 30),
                     Qt::AlignLeft | Qt::AlignVCenter, MainWindow::formatTime(elapsed_));
    // Remaining time is derived from the same authoritative elapsed/total snapshot.
    painter.drawText(QRect(glass.left() + 285, glass.top() + 88, 125, 30),
                     Qt::AlignLeft | Qt::AlignVCenter,
                     MainWindow::formatTime(qMax(0, total_ - elapsed_)));

    const QColor accent = themeColor(theme_, "accent", QColor("#b8e88d"));
    const bool active = state_.compare("Playing", Qt::CaseInsensitive) == 0
                     || state_.compare("ON AIR", Qt::CaseInsensitive) == 0;
    const int bars = 12;
    const int gap = 3;
    const int barWidth = 6;
    const int segmentGap = 2;
    const int segmentHeight = 5;
    const int spectrumLeft = glass.left() + 18;
    const int spectrumBottom = glass.top() + 108;
    for (int bar = 0; bar < bars; ++bar)
    {
        const qreal wave = active
                               ? (0.5 + 0.5 * qSin(elapsed_ * 0.35 + bar * 0.82))
                               : 0.2 + 0.08 * (bar % 3);
        const int litSegments = 2 + static_cast<int>(wave * 6);
        for (int segment = 0; segment < 9; ++segment)
        {
            painter.setPen(Qt::NoPen);
            painter.setBrush(segment < litSegments
                                 ? accent : QColor(accent.red(), accent.green(),
                                                   accent.blue(), 100));
            const int y = spectrumBottom - (segment + 1) * (segmentHeight + segmentGap);
            painter.drawRoundedRect(QRect(spectrumLeft + bar * (barWidth + gap), y,
                                          barWidth, segmentHeight), 1.5, 1.5);
        }
    }

    QFont stateFont("sans-serif", 9, QFont::DemiBold);
    stateFont.setLetterSpacing(QFont::AbsoluteSpacing, 1.1);
    painter.setFont(stateFont);
    const QRect stateRect(glass.right() - 142, glass.top() + 14, 118, 18);
    const QColor indicator = active
                                 ? accent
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
    setWindowTitle("NOVA · Digital Audio System");
    setMinimumSize(720, 760);

    QFile themeFile(":/themes.json");
    if (!themeFile.open(QIODevice::ReadOnly))
    {
        qFatal("Could not load the bundled theme catalog.");
    }
    const QJsonArray themes = QJsonDocument::fromJson(themeFile.readAll()).array();
    if (themes.isEmpty())
    {
        qFatal("The bundled theme catalog is empty.");
    }

    panel_ = new ReceiverPanel(this);
    panel_->setObjectName("panel");
    auto *layout = new QVBoxLayout(panel_);
    layout->setContentsMargins(22, 16, 22, 14);
    layout->setSpacing(9);

    auto *header = new QHBoxLayout;
    auto *emblem = new QLabel("N", panel_);
    emblem->setObjectName("emblem");
    emblem->setAlignment(Qt::AlignCenter);
    header->addWidget(emblem);
    header->addSpacing(10);
    auto *brand = new QLabel("NOVA", panel_);
    brand->setObjectName("brand");
    header->addWidget(brand);
    auto *productMark = new QLabel("DIGITAL AUDIO SYSTEM  /  CD-01", panel_);
    productMark->setObjectName("productMark");
    productMark->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    themeSelector_ = new QComboBox(panel_);
    themeSelector_->setObjectName("themeSelector");
    for (const QJsonValue &entry : themes)
    {
        const QJsonObject object = entry.toObject();
        themeSelector_->addItem(object.value("name").toString(),
                                object.value("id").toString());
    }
    header->addStretch();
    header->addWidget(productMark);
    header->addSpacing(16);
    header->addWidget(themeSelector_);
    layout->addLayout(header);

    display_ = new CdDisplay(panel_);
    layout->addWidget(display_);

    metadata_ = new QLabel("Ready when you are", panel_);
    metadata_->setObjectName("metadata");
    metadata_->setMinimumHeight(20);
    layout->addWidget(metadata_);

    auto *sourceRow = new QHBoxLayout;
    modeButton_ = makeButton("OPEN INTERNET RADIO", "featureButton", panel_);
    loadAudio_ = makeButton("OPEN AUDIO / IMAGE", "featureButton", panel_);
    sourceRow->addWidget(modeButton_, 1);
    sourceRow->addWidget(loadAudio_, 1);
    layout->addLayout(sourceRow);

    auto *radioRow = new QHBoxLayout;
    countrySelector_ = new QComboBox(panel_);
    citySelector_ = new QComboBox(panel_);
    countrySelector_->addItem("Select country");
    citySelector_->addItem("Select city");
    citySelector_->setEnabled(false);
    radioRow->addWidget(countrySelector_, 1);
    radioRow->addWidget(citySelector_, 1);
    layout->addLayout(radioRow);

    radioRetry_ = makeButton("RETRY RADIO SEARCH", "featureButton", panel_);
    radioRetry_->hide();
    layout->addWidget(radioRetry_);

    auto *trackCard = new QWidget(panel_);
    trackCard->setObjectName("trackCard");
    auto *trackLayout = new QHBoxLayout(trackCard);
    trackLayout->setContentsMargins(12, 8, 12, 8);
    trackLayout->setSpacing(12);
    auto *discArt = new DiscArt(trackCard);
    discArt->setObjectName("discArt");
    trackLayout->addWidget(discArt);
    auto *trackInfo = new QVBoxLayout;
    trackInfo->setSpacing(2);
    trackTitle_ = new QLabel("Nothing playing", trackCard);
    trackTitle_->setObjectName("trackTitle");
    trackDetail_ = new QLabel("Select a track or station", trackCard);
    trackDetail_->setObjectName("trackDetail");
    trackFormat_ = new QLabel("DIGITAL AUDIO", trackCard);
    trackFormat_->setObjectName("trackFormat");
    auto *timeline = new QHBoxLayout;
    elapsed_ = new QLabel("00:00", trackCard);
    duration_ = new QLabel("00:00", trackCard);
    positionSlider_ = new QSlider(Qt::Horizontal, trackCard);
    positionSlider_->setRange(0, 1000);
    positionSlider_->setEnabled(false);
    timeline->addWidget(elapsed_);
    timeline->addWidget(positionSlider_, 1);
    timeline->addWidget(duration_);
    trackInfo->addWidget(trackTitle_);
    trackInfo->addWidget(trackDetail_);
    trackInfo->addWidget(trackFormat_);
    trackInfo->addLayout(timeline);
    trackLayout->addLayout(trackInfo, 1);
    layout->addWidget(trackCard);

    auto *libraryHeader = new QHBoxLayout;
    libraryHeading_ = new QLabel("YOUR LIBRARY", panel_);
    libraryHeading_->setObjectName("productMark");
    libraryCount_ = new QLabel("0 TRACKS", panel_);
    libraryCount_->setObjectName("productMark");
    libraryCount_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    libraryHeader->addWidget(libraryHeading_);
    libraryHeader->addStretch();
    libraryHeader->addWidget(libraryCount_);
    layout->addLayout(libraryHeader);

    playlist_ = new QListWidget(panel_);
    playlist_->setObjectName("playlist");
    playlist_->setMinimumHeight(130);
    playlist_->setAlternatingRowColors(true);
    layout->addWidget(playlist_, 1);

    auto *transport = new QHBoxLayout;
    transport->setContentsMargins(4, 2, 4, 0);
    transport->setSpacing(8);
    auto *previous = makeButton("|◀", "transportButton", panel_);
    playPause_ = makeButton("▶", "playButton", panel_);
    auto *stopButton = makeButton("■", "transportButton", panel_);
    auto *next = makeButton("▶|", "transportButton", panel_);
    repeat_ = makeButton("REPEAT ALL", "featureButton", panel_);
    repeat_->setCheckable(true);
    shuffle_ = makeButton("SHUFFLE", "featureButton", panel_);
    shuffle_->setCheckable(true);
    equalizer_ = makeButton("EQ  ·  FLAT", "featureButton", panel_);
    transport->addWidget(previous);
    transport->addWidget(playPause_, 1);
    transport->addWidget(stopButton);
    transport->addWidget(next);
    auto *controlColumn = new QVBoxLayout;
    controlColumn->addLayout(transport);
    auto *features = new QHBoxLayout;
    features->addWidget(repeat_);
    features->addWidget(shuffle_);
    features->addWidget(equalizer_);
    controlColumn->addLayout(features);
    volumeDial_ = new ReceiverVolumeDial(panel_);
    volumeDial_->setRange(0, 100);
    volumeDial_->setValue(72);
    volumeDial_->setNotchesVisible(true);
    volumeDial_->setWrapping(false);
    volumeDial_->setObjectName("volumeDial");
    static_cast<ReceiverVolumeDial *>(volumeDial_)->setAccent(
        QColor(theme_.value("accent").toString("#e3a64d")));
    volumeValue_ = new QLabel("72%", panel_);
    volumeValue_->setObjectName("volumeValue");
    auto *volumeColumn = new QVBoxLayout;
    auto *volumeLabel = new QLabel("VOLUME", panel_);
    volumeLabel->setObjectName("productMark");
    volumeLabel->setAlignment(Qt::AlignCenter);
    volumeColumn->addWidget(volumeLabel);
    volumeColumn->addWidget(volumeDial_, 1, Qt::AlignCenter);
    volumeColumn->addWidget(volumeValue_, 0, Qt::AlignCenter);
    auto *controlDeck = new QHBoxLayout;
    controlDeck->addLayout(controlColumn, 1);
    controlDeck->addLayout(volumeColumn);
    layout->addLayout(controlDeck);

    status_ = new QLabel("READY", panel_);
    status_->setObjectName("status");
    layout->addWidget(status_);
    setCentralWidget(panel_);

    mediaPlayer_ = new QMediaPlayer(this);
    audioOutput_ = new QAudioOutput(this);
    mediaPlayer_->setAudioOutput(audioOutput_);
    network_ = new QNetworkAccessManager(this);

    connect(themeSelector_, qOverload<int>(&QComboBox::currentIndexChanged), this,
            [this](int index) {
        if (index >= 0)
        {
            applyTheme(themeSelector_->itemData(index).toString());
        }
    });
    connect(modeButton_, &QPushButton::clicked, this, [this] {
        const SourceMode nextMode = sourceMode_ == SourceMode::Local ? SourceMode::Radio
                                    : sourceMode_ == SourceMode::Radio ? SourceMode::Disc
                                                                       : SourceMode::Local;
        setSourceMode(nextMode);
    });
    connect(loadAudio_, &QPushButton::clicked, this, &MainWindow::openAudioFiles);
    connect(radioRetry_, &QPushButton::clicked, this, [this] {
        if (radioRetryAction_)
        {
            radioRetryAction_();
        }
    });
    connect(countrySelector_, &QComboBox::currentTextChanged, this, [this](const QString &country) {
        if (sourceMode_ == SourceMode::Radio && countrySelector_->currentIndex() > 0)
        {
            loadCities(country);
        }
    });
    connect(citySelector_, &QComboBox::currentTextChanged, this, [this](const QString &city) {
        if (sourceMode_ == SourceMode::Radio && citySelector_->currentIndex() > 0
            && countrySelector_->currentIndex() > 0)
        {
            loadStations(countrySelector_->currentText(), city);
        }
    });
    connect(playlist_, &QListWidget::currentRowChanged, this, [this](int index) {
        if (index < 0)
        {
            return;
        }
        if (sourceMode_ == SourceMode::Radio)
        {
            playRadioStation(index);
        }
        else if (sourceMode_ == SourceMode::Local)
        {
            playLocalTrack(index);
        }
    });
    connect(previous, &QPushButton::clicked, this, [this] {
        if (sourceMode_ == SourceMode::Disc)
        {
            player_.previousTrack();
        }
        else if (sourceMode_ == SourceMode::Radio)
        {
            skipRadio(-1);
        }
        else if (sourceMode_ == SourceMode::Local && playlist_->count() > 0)
        {
            const int current = playlist_->currentRow();
            const int previousIndex = current < 0 ? 0
                                      : current == 0 ? playlist_->count() - 1
                                                     : current - 1;
            if (previousIndex == current)
            {
                playLocalTrack(previousIndex);
            }
            else
            {
                playlist_->setCurrentRow(previousIndex);
            }
        }
    });
    connect(playPause_, &QPushButton::clicked, this, [this] {
        if (sourceMode_ == SourceMode::Disc)
        {
            playing_ = !playing_;
            if (playing_)
            {
                player_.play();
                playPause_->setText("Ⅱ");
            }
            else
            {
                player_.pause();
                playPause_->setText("▶");
            }
            return;
        }
        if (mediaPlayer_->playbackState() == QMediaPlayer::PlayingState)
        {
            mediaPlayer_->pause();
            playPause_->setText("▶");
            status_->setText("PAUSED");
        }
        else
        {
            if (sourceMode_ == SourceMode::Radio && radioAudioSink_)
            {
                if (radioAudioSink_->state() == QAudio::SuspendedState)
                {
                    radioAudioSink_->resume();
                    playPause_->setText("Ⅱ");
                    status_->setText("ON AIR");
                }
                else if (radioAudioSink_->state() == QAudio::ActiveState)
                {
                    radioAudioSink_->suspend();
                    playPause_->setText("▶");
                    status_->setText("PAUSED");
                }
                else if (radioAudioSink_->state() == QAudio::StoppedState)
                {
                    status_->setText("CONNECTING TO STATION");
                }
                return;
            }
            if (sourceMode_ == SourceMode::Radio && equalizerPreset_ != "Flat"
                && radioIndex_ >= 0)
            {
                playRadioStation(radioIndex_);
                return;
            }
            if (sourceMode_ == SourceMode::Local && playlist_->currentRow() < 0
                && playlist_->count() > 0)
            {
                playlist_->setCurrentRow(0);
            }
            else if (sourceMode_ == SourceMode::Local
                     && mediaPlayer_->mediaStatus() == QMediaPlayer::EndOfMedia)
            {
                playLocalTrack(playlist_->currentRow());
            }
            else if (sourceMode_ == SourceMode::Radio && radioIndex_ < 0)
            {
                status_->setText("CHOOSE A CITY, THEN SKIP TO A STATION");
            }
            else if (sourceMode_ == SourceMode::Local && playlist_->count() == 0)
            {
                status_->setText("OPEN WAV, MP3, FLAC, CUE/BIN OR ISO");
            }
            else
            {
                mediaPlayer_->play();
                playPause_->setText("Ⅱ");
                status_->setText("PLAYING");
            }
        }
    });
    connect(stopButton, &QPushButton::clicked, this, [this] {
        playing_ = false;
        playPause_->setText("▶");
        if (sourceMode_ == SourceMode::Disc)
        {
            player_.stop();
        }
        else
        {
            stopRadioPipeline();
            mediaPlayer_->stop();
            status_->setText("STOPPED");
            positionSlider_->setValue(0);
            elapsed_->setText("00:00");
            playPause_->setText("▶");
            trackTitle_->setText("Nothing playing");
            trackDetail_->setText("Select a track or station");
            trackFormat_->setText("DIGITAL AUDIO");
            display_->setState("STOPPED");
        }
    });
    connect(next, &QPushButton::clicked, this, [this] {
        if (sourceMode_ == SourceMode::Disc)
        {
            player_.nextTrack();
        }
        else if (sourceMode_ == SourceMode::Radio)
        {
            skipRadio(1);
        }
        else if (sourceMode_ == SourceMode::Local && playlist_->count() > 0)
        {
            const int nextIndex = shuffleEnabled_
                                      ? nextShuffledIndex(playlist_->count(),
                                                          playlist_->currentRow())
                                      : (playlist_->currentRow() + 1) % playlist_->count();
            if (nextIndex == playlist_->currentRow())
            {
                playLocalTrack(nextIndex);
            }
            else
            {
                playlist_->setCurrentRow(nextIndex);
            }
        }
    });
    connect(repeat_, &QPushButton::toggled, this, [this](bool enabled) {
        repeatAll_ = enabled;
        player_.setRepeat(enabled);
        status_->setText(enabled ? "REPEAT ALL ENABLED" : "READY");
    });
    connect(shuffle_, &QPushButton::toggled, this, [this](bool enabled) {
        shuffleEnabled_ = enabled;
        shuffleQueue_.clear();
        if (enabled)
        {
            for (int index = 0; index < audioFiles_.size(); ++index)
            {
                if (index != playlist_->currentRow())
                {
                    shuffleQueue_.push_back(index);
                }
            }
            for (int index = shuffleQueue_.size() - 1; index > 0; --index)
            {
                const int other = QRandomGenerator::global()->bounded(index + 1);
                shuffleQueue_.swapItemsAt(index, other);
            }
        }
        status_->setText(enabled ? "SHUFFLE ENABLED" : "SHUFFLE DISABLED");
        QSettings().setValue("playback/shuffle", enabled);
    });
    connect(equalizer_, &QPushButton::clicked, this, &MainWindow::chooseEqualizerPreset);
    connect(volumeDial_, &QDial::valueChanged, this, [this](int value) {
        const qreal normalized = value / 100.0;
        audioOutput_->setVolume(normalized);
        if (radioAudioSink_)
        {
            radioAudioSink_->setVolume(normalized);
        }
        player_.setVolume(value);
        volumeValue_->setText(QString("%1%").arg(value));
    });
    connect(volumeDial_, &QDial::sliderReleased, this, [this] {
        QSettings().setValue("playback/volume", volumeDial_->value());
    });
    connect(positionSlider_, &QSlider::sliderMoved, this, [this](int value) {
        if (sourceMode_ == SourceMode::Local && mediaPlayer_->duration() > 0)
        {
            const qint64 position = mediaPlayer_->duration() * value / 1000;
            elapsed_->setText(formatTime(static_cast<int>(position / 1000)));
        }
    });
    connect(positionSlider_, &QSlider::sliderReleased, this, [this] {
        if (sourceMode_ == SourceMode::Local && mediaPlayer_->duration() > 0)
        {
            mediaPlayer_->setPosition(mediaPlayer_->duration()
                                      * positionSlider_->value() / 1000);
        }
    });

    connect(mediaPlayer_, &QMediaPlayer::positionChanged, this, [this](qint64 position) {
        if (sourceMode_ == SourceMode::Local)
        {
            updateTrackProgress(position);
        }
    });
    connect(mediaPlayer_, &QMediaPlayer::durationChanged, this, [this](qint64 duration) {
        if (sourceMode_ == SourceMode::Local)
        {
            duration_->setText(formatTime(static_cast<int>(duration / 1000)));
            positionSlider_->setEnabled(duration > 0);
            if (pendingSeekMs_ >= 0 && duration > 0)
            {
                mediaPlayer_->setPosition(qMin(pendingSeekMs_, duration));
                pendingSeekMs_ = -1;
            }
            updateTrackProgress(mediaPlayer_->position());
        }
    });
    connect(mediaPlayer_, &QMediaPlayer::metaDataChanged, this, &MainWindow::updateMetadata);
    connect(mediaPlayer_, &QMediaPlayer::playbackStateChanged, this,
            [this](QMediaPlayer::PlaybackState state) {
                if (sourceMode_ == SourceMode::Disc)
                {
                    return;
                }
                if (state == QMediaPlayer::PlayingState)
                {
                    playPause_->setText("Ⅱ");
                    status_->setText(sourceMode_ == SourceMode::Radio ? "ON AIR" : "PLAYING");
                    display_->setState(sourceMode_ == SourceMode::Radio ? "ON AIR" : "Playing");
                }
                else if (state == QMediaPlayer::PausedState)
                {
                    playPause_->setText("▶");
                    status_->setText("PAUSED");
                    display_->setState("Paused");
                }
            });
    connect(mediaPlayer_, &QMediaPlayer::mediaStatusChanged, this,
            [this](QMediaPlayer::MediaStatus state) {
                if (state != QMediaPlayer::EndOfMedia)
                {
                    return;
                }
                if (sourceMode_ == SourceMode::Radio)
                {
                    skipRadio(1);
                    return;
                }
                if (sourceMode_ != SourceMode::Local)
                {
                    return;
                }
                advanceLocalTrack();
            });
    connect(mediaPlayer_, &QMediaPlayer::errorOccurred, this,
            [this](QMediaPlayer::Error, const QString &message) {
                status_->setText(message.isEmpty() ? "AUDIO PLAYBACK FAILED" : message);
                display_->setState("ERROR");
                playPause_->setText("▶");
                playPause_->setEnabled(true);
                positionSlider_->setEnabled(false);
            });

    connect(&player_, &PlayerThread::playbackInfoChanged, this,
            [this](int track, int elapsed, int total, const QString &state) {
                if (sourceMode_ == SourceMode::Disc)
                {
                    libraryCount_->setText(QString("TRACK %1").arg(track, 2, 10, QChar('0')));
                    display_->setPlaybackInfo(track, elapsed, total, state);
                }
            });
    connect(&player_, &PlayerThread::statusChanged, this, [this](const QString &status) {
        if (sourceMode_ != SourceMode::Disc)
        {
            return;
        }
        status_->setText(status.toUpper());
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
        if (sourceMode_ == SourceMode::Disc)
        {
            status_->setText(message);
            display_->setState("ERROR");
        }
    });

    const QString savedTheme = QSettings().value("appearance/theme", "graphite").toString();
    const int savedIndex = themeSelector_->findData(savedTheme);
    themeSelector_->setCurrentIndex(savedIndex >= 0 ? savedIndex : 0);
    applyTheme(themeSelector_->currentData().toString());
    const int savedVolume = QSettings().value("playback/volume", 72).toInt();
    const QStringList equalizerPresets{"Flat", "Bass Boost", "Warm", "Vocal", "Bright"};
    equalizerPreset_ = QSettings().value("playback/equalizer", "Flat").toString();
    if (!equalizerPresets.contains(equalizerPreset_))
    {
        equalizerPreset_ = "Flat";
    }
    equalizer_->setText(QString("EQ  ·  %1").arg(equalizerPreset_.toUpper()));
    equalizer_->setStyleSheet(equalizerPreset_ == "Flat"
                                  ? QString()
                                  : QString("QPushButton { background: %1; }")
                                        .arg(theme_.value("accent").toString()));
    player_.setEqualizerPreset(
        equalizerPresets.indexOf(equalizerPreset_));
    volumeDial_->setValue(qBound(0, savedVolume, 100));
    audioOutput_->setVolume(volumeDial_->value() / 100.0);
    player_.setVolume(volumeDial_->value());
    shuffle_->setChecked(QSettings().value("playback/shuffle", false).toBool());
    setSourceMode(SourceMode::Local);
}

MainWindow::~MainWindow()
{
    ++equalizerGeneration_;
    stopRadioPipeline();
    if (equalizerProcess_ && equalizerProcess_->state() != QProcess::NotRunning)
    {
        equalizerProcess_->kill();
        equalizerProcess_->waitForFinished();
    }
    if (!equalizerTemporaryPath_.isEmpty())
    {
        QFile::remove(equalizerTemporaryPath_);
    }
    player_.requestInterruption();
    player_.wait();
}

void MainWindow::applyTheme(const QString &id)
{
    QFile themeFile(":/themes.json");
    if (!themeFile.open(QIODevice::ReadOnly))
    {
        status_->setText("THEME CATALOG UNAVAILABLE");
        return;
    }
    const QJsonArray themes = QJsonDocument::fromJson(themeFile.readAll()).array();
    for (const QJsonValue &entry : themes)
    {
        const QJsonObject candidate = entry.toObject();
        if (candidate.value("id").toString() == id)
        {
            theme_ = candidate;
            break;
        }
    }
    if (theme_.isEmpty())
    {
        status_->setText("THEME COULD NOT BE LOADED");
        return;
    }
    const QString panelTop = theme_.value("panelTop").toString();
    const QString panelBottom = theme_.value("panelBottom").toString();
    const QString buttonTop = theme_.value("buttonTop").toString();
    const QString buttonBottom = theme_.value("buttonBottom").toString();
    const QString text = theme_.value("text").toString();
    const QString border = theme_.value("border").toString();
    const QString accent = theme_.value("accent").toString();
    QString style = R"(
        QWidget#panel { color: %TEXT%; }
        QLabel#emblem {
            color: %PANELTOP%;
            background: %ACCENT%;
            border: 1px solid %BORDER%;
            border-radius: 21px;
            min-width: 42px; max-width: 42px;
            min-height: 42px; max-height: 42px;
            font-size: 19px; font-weight: bold;
        }
        QLabel#brand { color: %TEXT%; font-size: 23px; font-weight: 900; letter-spacing: 5px; }
        QLabel#productMark { color: %TEXT%; font-size: 9px; font-weight: bold; letter-spacing: 1.5px; }
        QLabel#metadata { color: %TEXT%; font-size: 11px; font-weight: 600; padding: 4px 7px; }
        QWidget#trackCard {
            color: %TEXT%;
            border: 1px solid %ACCENT%;
            border-radius: 12px;
            background: qlineargradient(x1:0,y1:0,x2:0,y2:1,
                                        stop:0 %BUTTONTOP%, stop:1 %BUTTONBOTTOM%);
        }
        QLabel#trackTitle { color: %TEXT%; font-size: 15px; font-weight: bold; }
        QLabel#trackDetail { color: %TEXT%; font-size: 11px; }
        QLabel#trackFormat, QLabel#volumeValue { color: %TEXT%; font-size: 9px; }
        QLabel#status { color: %TEXT%; font-size: 9px; font-weight: bold; letter-spacing: 1.2px; padding: 4px 2px; }
        QPushButton, QComboBox {
            color: %TEXT%;
            border: 1px solid %BORDER%;
            border-radius: 9px;
            padding: 7px 10px;
            background: qlineargradient(x1:0,y1:0,x2:0,y2:1,
                                        stop:0 %BUTTONTOP%, stop:1 %BUTTONBOTTOM%);
            font-weight: bold;
        }
        QPushButton:hover, QComboBox:hover {
            border-color: %ACCENT%;
            background: qlineargradient(x1:0,y1:0,x2:0,y2:1,
                                        stop:0 %PANELTOP%, stop:1 %BUTTONTOP%);
        }
        QPushButton:pressed, QPushButton:checked {
            background: %BUTTONBOTTOM%;
            border-color: %ACCENT%;
        }
        QPushButton#playButton {
            min-width: 96px; min-height: 54px; color: %ACCENT%; font-size: 21px;
            border-radius: 7px;
        }
        QPushButton#transportButton { min-width: 58px; min-height: 48px; font-size: 17px; }
        QPushButton#featureButton { min-height: 36px; font-size: 9px; letter-spacing: 1px; }
        QSlider::groove:horizontal { height: 4px; background: %BORDER%; border-radius: 2px; }
        QSlider::sub-page:horizontal { background: %ACCENT%; border-radius: 2px; }
        QSlider::handle:horizontal {
            width: 12px; margin: -5px 0; border-radius: 6px;
            background: %ACCENT%; border: 1px solid %BORDER%;
        }
        QDial { background: transparent; }
        QListWidget {
            color: %TEXT%; background: %PANELBOTTOM%; alternate-background-color: %PANELTOP%;
            border: 1px solid %BORDER%; border-radius: 10px; padding: 4px;
            selection-background-color: %ACCENT%; selection-color: %PANELTOP%;
        }
        QComboBox QAbstractItemView {
            color: %TEXT%; background: %PANELTOP%; selection-background-color: %ACCENT%;
            selection-color: %PANELTOP%; border: 1px solid %BORDER%;
        }
    )";
    const QList<QPair<QString, QString>> substitutions = {
        {"%PANELTOP%", panelTop}, {"%PANELBOTTOM%", panelBottom},
        {"%BUTTONTOP%", buttonTop}, {"%BUTTONBOTTOM%", buttonBottom},
        {"%TEXT%", text}, {"%BORDER%", border}, {"%ACCENT%", accent}};
    for (const auto &substitution : substitutions)
    {
        style.replace(substitution.first, substitution.second);
    }
    panel_->setStyleSheet(style);
    panel_->setTheme(theme_);
    display_->setTheme(theme_);
    if (auto *discArt = panel_->findChild<QWidget *>("discArt"))
    {
        discArt->setProperty("accent", QColor(accent));
        discArt->update();
    }
    static_cast<ReceiverVolumeDial *>(volumeDial_)->setAccent(QColor(accent));
    equalizer_->setStyleSheet(equalizerPreset_ == "Flat"
                                  ? QString()
                                  : QString("QPushButton { background: %1; }").arg(accent));
    QSettings().setValue("appearance/theme", id);
}

void MainWindow::setSourceMode(SourceMode mode)
{
    // Tear down the old source before changing mode so delayed signals cannot
    // leave its playback controls or audio device active underneath the new one.
    stopRadioPipeline();
    mediaPlayer_->stop();
    ++equalizerGeneration_;
    pendingSeekMs_ = -1;
    if (equalizerProcess_)
    {
        if (equalizerProcess_->state() != QProcess::NotRunning)
        {
            equalizerProcess_->kill();
            equalizerProcess_->waitForFinished();
        }
        equalizerProcess_->deleteLater();
        equalizerProcess_ = nullptr;
    }
    playPause_->setEnabled(true);
    if (!equalizerTemporaryPath_.isEmpty())
    {
        QFile::remove(equalizerTemporaryPath_);
        equalizerTemporaryPath_.clear();
    }
    if (sourceMode_ == SourceMode::Disc && mode != SourceMode::Disc)
    {
        player_.stop();
    }
    ++radioRequestGeneration_;
    radioRetryAction_ = {};
    radioRetry_->hide();
    playing_ = false;
    playPause_->setText("▶");
    sourceMode_ = mode;
    playlist_->clear();
    radioIndex_ = -1;
    positionSlider_->setValue(0);
    positionSlider_->setEnabled(false);
    elapsed_->setText("00:00");
    duration_->setText("00:00");
    if (mode == SourceMode::Disc)
    {
        modeButton_->setText("OPEN LOCAL AUDIO");
        countrySelector_->hide();
        citySelector_->hide();
        loadAudio_->show();
        repeat_->show();
        shuffle_->hide();
        libraryHeading_->setText("CD TRACKS");
        libraryCount_->setText("PHYSICAL DISC");
        trackTitle_->setText("Audio CD");
        trackDetail_->setText("Physical disc drive");
        trackFormat_->setText("CD DIGITAL AUDIO");
        metadata_->setText("CD DRIVE  ·  READY");
        status_->setText("CD DRIVE  ·  INITIALIZING");
        player_.play();
        if (!player_.isRunning())
        {
            player_.start();
        }
        display_->setState("READY");
        return;
    }
    if (mode == SourceMode::Local)
    {
        modeButton_->setText("OPEN INTERNET RADIO");
        countrySelector_->hide();
        citySelector_->hide();
        loadAudio_->show();
        repeat_->show();
        shuffle_->show();
        libraryHeading_->setText("YOUR LIBRARY");
        refreshLocalPlaylist();
        status_->setText(audioFiles_.isEmpty() ? "OPEN WAV, MP3, FLAC, CUE OR ISO"
                                               : "LOCAL LIBRARY  ·  SELECT A TRACK");
        metadata_->setText("Ready when you are");
        trackTitle_->setText("Nothing playing");
        trackDetail_->setText("Select a track or station");
        trackFormat_->setText("DIGITAL AUDIO");
        display_->setPlaybackInfo(0, 0, 0, "LOCAL FILES");
        display_->setState("LOCAL LIBRARY");
        return;
    }

    modeButton_->setText("BACK TO LOCAL AUDIO");
    countrySelector_->show();
    citySelector_->show();
    loadAudio_->hide();
    repeat_->hide();
    shuffle_->show();
    libraryHeading_->setText("CITY STATIONS");
    countrySelector_->clear();
    countrySelector_->addItem("Loading countries...");
    citySelector_->clear();
    citySelector_->addItem("Select city");
    citySelector_->setEnabled(false);
    status_->setText("RADIO BROWSER  ·  LOADING DIRECTORY");
    metadata_->setText("Choose a country and city to browse stations.");
    trackTitle_->setText("Internet radio");
    trackDetail_->setText("Choose a country and city");
    trackFormat_->setText("LIVE INTERNET STREAM");
    display_->setState("INTERNET RADIO");
    loadCountries();
}

void MainWindow::openAudioFiles()
{
    const QStringList selected = QFileDialog::getOpenFileNames(
        this, "Open audio or disc image", QDir::homePath(),
        "Audio and disc images (*.wav *.mp3 *.flac *.cue *.bin *.iso);;All files (*)");
    if (selected.isEmpty())
    {
        return;
    }

    const QString cacheRoot = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
    if (cacheRoot.isEmpty() || !QDir().mkpath(cacheRoot))
    {
        status_->setText("CANNOT CREATE AUDIO CACHE");
        return;
    }

    QStringList prepared;
    try
    {
        int imageIndex = 0;
        QSet<QString> importedCues;
        for (const QString &path : selected)
        {
            QFileInfo inputInfo(path);
            QString importPath = inputInfo.absoluteFilePath();
            QString extension = inputInfo.suffix().toLower();
            if (extension == "bin")
            {
                // BIN files contain raw sectors but no track boundaries; the
                // same-basename CUE sheet supplies the track layout.
                const QDir directory = inputInfo.dir();
                const QFileInfoList cueSheets = directory.entryInfoList(
                    QDir::Files | QDir::Readable, QDir::Name);
                const auto matchingCue = std::find_if(
                    cueSheets.cbegin(), cueSheets.cend(), [&inputInfo](const QFileInfo &candidate) {
                        return candidate.suffix().compare("cue", Qt::CaseInsensitive) == 0
                            && candidate.completeBaseName().compare(
                                   inputInfo.completeBaseName(), Qt::CaseInsensitive) == 0;
                    });
                if (matchingCue == cueSheets.cend())
                {
                    status_->setText(QString("NO MATCHING CUE SHEET FOR %1")
                                         .arg(inputInfo.fileName()));
                    return;
                }
                importPath = matchingCue->absoluteFilePath();
                extension = "cue";
            }
            if (extension != "wav" && extension != "mp3" && extension != "flac"
                && extension != "cue" && extension != "iso")
            {
                continue;
            }
            if (extension == "cue")
            {
                const QString cueKey = QDir::cleanPath(importPath);
                if (importedCues.contains(cueKey))
                {
                    continue;
                }
                importedCues.insert(cueKey);
            }
            const QString output = QDir(cacheRoot).filePath(
                QString("import-%1-%2").arg(QCoreApplication::applicationPid()).arg(imageIndex++));
            const std::vector<std::string> tracks = prepareAudio(
                importPath.toStdString(), QFileInfo(importPath).absolutePath().toStdString(),
                output.toStdString());
            for (const std::string &track : tracks)
            {
                prepared.push_back(QString::fromStdString(track));
            }
        }
    }
    catch (const std::exception &error)
    {
        status_->setText(QString("IMPORT FAILED  ·  %1").arg(QString::fromUtf8(error.what())));
        return;
    }
    if (prepared.isEmpty())
    {
        status_->setText("NO SUPPORTED AUDIO FILES SELECTED");
        return;
    }

    audioFiles_ = prepared;
    shuffleQueue_.clear();
    if (shuffleEnabled_)
    {
        for (int index = 0; index < audioFiles_.size(); ++index)
        {
            shuffleQueue_.push_back(index);
        }
        for (int index = shuffleQueue_.size() - 1; index > 0; --index)
        {
            shuffleQueue_.swapItemsAt(index, QRandomGenerator::global()->bounded(index + 1));
        }
    }
    setSourceMode(SourceMode::Local);
    status_->setText(QString("LOCAL LIBRARY  ·  %1 TRACK%2 READY")
                         .arg(audioFiles_.size())
                         .arg(audioFiles_.size() == 1 ? "" : "S"));
}

void MainWindow::playLocalTrack(int index)
{
    if (index < 0 || index >= audioFiles_.size())
    {
        return;
    }
    const QString path = audioFiles_.at(index);
    shuffleQueue_.removeAll(index);
    playPause_->setText("Ⅱ");
    display_->setPlaybackInfo(index + 1, 0, 0, "Playing");
    trackTitle_->setText(QFileInfo(path).completeBaseName());
    trackDetail_->setText("Local audio");
    trackFormat_->setText(QString("%1 AUDIO").arg(QFileInfo(path).suffix().toUpper()));
    elapsed_->setText("00:00");
    duration_->setText("00:00");
    positionSlider_->setValue(0);
    positionSlider_->setEnabled(false);
    libraryHeading_->setText("YOUR LIBRARY");
    updateMetadata();
    prepareLocalPlayback(index, 0);
}

void MainWindow::playRadioStation(int index)
{
    if (index < 0 || index >= radioStations_.size())
    {
        return;
    }
    const QJsonObject station = radioStations_.at(index).toObject();
    const QString stream = station.value("url_resolved").toString(
        station.value("url").toString());
    if (stream.isEmpty())
    {
        status_->setText("STATION HAS NO STREAM URL");
        return;
    }
    stopRadioPipeline();
    mediaPlayer_->stop();
    if (equalizerPreset_ != "Flat")
    {
        status_->setText("EQUALIZER BYPASSED FOR INTERNET RADIO");
    }
    radioIndex_ = index;
    mediaPlayer_->setSource(QUrl(stream));
    playPause_->setText("Ⅱ");
    const QString name = station.value("name").toString("Internet radio");
    QStringList details;
    for (const QString &field : {station.value("city").toString(),
                                 station.value("country").toString(),
                                 station.value("tags").toString()})
    {
        const QString value = field.trimmed();
        if (!value.isEmpty())
        {
            details.push_back(value);
        }
    }
    metadata_->setText(details.isEmpty() ? name : details.join("  ·  "));
    trackTitle_->setText(name);
    trackDetail_->setText(details.isEmpty() ? "Internet radio" : details.join("  ·  "));
    trackFormat_->setText("LIVE INTERNET STREAM");
    duration_->setText("LIVE");
    elapsed_->setText("00:00");
    positionSlider_->setValue(0);
    positionSlider_->setEnabled(false);
    if (equalizerPreset_ == "Flat")
    {
        mediaPlayer_->play();
        status_->setText(QString("CONNECTING  ·  %1").arg(name));
    }
    else
    {
        startRadioPipeline(stream);
        status_->setText(QString("CONNECTING  ·  %1").arg(name));
    }
    display_->setState("CONNECTING");
}

void MainWindow::skipRadio(int direction)
{
    if (radioStations_.isEmpty())
    {
        status_->setText("CHOOSE A COUNTRY AND CITY FIRST");
        return;
    }
    const int count = radioStations_.size();
    int nextIndex = radioIndex_ < 0 ? (direction < 0 ? count - 1 : 0)
                                    : (radioIndex_ + direction + count) % count;
    if (shuffleEnabled_ && direction > 0 && count > 1)
    {
        if (radioIndex_ >= 0)
        {
            int candidate = QRandomGenerator::global()->bounded(count - 1);
            if (candidate >= radioIndex_)
            {
                ++candidate;
            }
            nextIndex = candidate;
        }
    }
    if (playlist_->currentRow() == nextIndex)
    {
        playRadioStation(nextIndex);
    }
    else
    {
        playlist_->setCurrentRow(nextIndex);
    }
}

void MainWindow::loadCountries()
{
    radioRetryAction_ = [this] { loadCountries(); };
    radioRetry_->setText("RETRY COUNTRY SEARCH");
    radioRetry_->hide();
    QUrl url("https://de1.api.radio-browser.info/json/countries");
    QUrlQuery query;
    query.addQueryItem("hidebroken", "true");
    query.addQueryItem("order", "stationcount");
    query.addQueryItem("reverse", "true");
    url.setQuery(query);
    sendRadioRequest(url, [this](const QJsonArray &countries) {
        countrySelector_->clear();
        countrySelector_->addItem("Select country");
        for (const QJsonValue &entry : countries)
        {
            const QJsonObject country = entry.toObject();
            const QString name = country.value("name").toString();
            if (!name.isEmpty() && country.value("stationcount").toInt() > 0)
            {
                countrySelector_->addItem(name);
            }
        }
        if (countrySelector_->count() == 1)
        {
            radioRetry_->show();
        }
        else
        {
            radioRetryAction_ = {};
        }
        status_->setText(countrySelector_->count() == 1 ? "NO COUNTRIES AVAILABLE"
                                                        : "SELECT A COUNTRY TO BROWSE");
    });
}

void MainWindow::loadCities(const QString &country)
{
    radioRetryAction_ = [this, country] { loadCities(country); };
    radioRetry_->setText("RETRY CITY SEARCH");
    radioRetry_->hide();
    citySelector_->clear();
    citySelector_->addItem("Loading cities...");
    citySelector_->setEnabled(false);
    QUrl url("https://de1.api.radio-browser.info/json/stations/search");
    QUrlQuery query;
    query.addQueryItem("country", country);
    query.addQueryItem("hidebroken", "true");
    query.addQueryItem("order", "clickcount");
    query.addQueryItem("reverse", "true");
    query.addQueryItem("limit", "2500");
    url.setQuery(query);
    sendRadioRequest(url, [this, country](const QJsonArray &stations) {
        if (sourceMode_ != SourceMode::Radio || countrySelector_->currentText() != country)
        {
            return;
        }
        QStringList cities;
        for (const QJsonValue &entry : stations)
        {
            const QString city = entry.toObject().value("city").toString().trimmed();
            if (!city.isEmpty() && !cities.contains(city, Qt::CaseInsensitive))
            {
                cities.push_back(city);
            }
        }
        cities.sort(Qt::CaseInsensitive);
        citySelector_->clear();
        citySelector_->addItem("Select city");
        citySelector_->addItems(cities);
        citySelector_->setEnabled(!cities.isEmpty());
        if (cities.isEmpty())
        {
            radioRetryAction_ = [this, country] { loadCities(country); };
            radioRetry_->setText("RETRY CITY SEARCH");
            radioRetry_->show();
        }
        else
        {
            radioRetryAction_ = {};
            radioRetry_->hide();
        }
        status_->setText(cities.isEmpty() ? "NO CITIES WITH STATIONS FOUND"
                                          : "SELECT A CITY TO SEARCH STATIONS");
    });
}

void MainWindow::loadStations(const QString &country, const QString &city)
{
    radioRetryAction_ = [this, country, city] { loadStations(country, city); };
    radioRetry_->setText("RETRY STATION SEARCH");
    radioRetry_->hide();
    QUrl url("https://de1.api.radio-browser.info/json/stations/search");
    QUrlQuery query;
    query.addQueryItem("country", country);
    query.addQueryItem("city", city);
    query.addQueryItem("hidebroken", "true");
    query.addQueryItem("order", "votes");
    query.addQueryItem("reverse", "true");
    query.addQueryItem("limit", "100");
    url.setQuery(query);
    status_->setText("SEARCHING STATIONS...");
    sendRadioRequest(url, [this, country, city](const QJsonArray &stations) {
        if (sourceMode_ != SourceMode::Radio
            || countrySelector_->currentText() != country
            || citySelector_->currentText() != city)
        {
            return;
        }
        radioStations_ = QJsonArray();
        for (const QJsonValue &entry : stations)
        {
            const QJsonObject station = entry.toObject();
            const QString stream = station.value("url_resolved").toString(
                station.value("url").toString());
            if (stream.startsWith("http://") || stream.startsWith("https://"))
            {
                radioStations_.append(station);
            }
        }
        playlist_->clear();
        for (const QJsonValue &entry : radioStations_)
        {
            const QJsonObject station = entry.toObject();
            const QString name = station.value("name").toString("Unnamed station");
            playlist_->addItem(QString("%1   %2").arg(playlist_->count() + 1, 2, 10,
                                                      QChar('0')).arg(name));
        }
        libraryCount_->setText(QString("%1 STATIONS").arg(radioStations_.size()));
        if (radioStations_.isEmpty())
        {
            radioRetryAction_ = [this, country, city] { loadStations(country, city); };
            radioRetry_->setText("RETRY STATION SEARCH");
            radioRetry_->show();
        }
        else
        {
            radioRetryAction_ = {};
            radioRetry_->hide();
        }
        status_->setText(radioStations_.isEmpty() ? "NO PLAYABLE STATIONS FOUND"
                                                  : QString("%1 STATIONS  ·  USE SKIP TO TUNE")
                                                        .arg(radioStations_.size()));
    });
}

void MainWindow::sendRadioRequest(
    const QUrl &url, const std::function<void(const QJsonArray &)> &callback)
{
    // Each request chain gets an identity. Mode changes and newer searches
    // invalidate old callbacks before they can overwrite the current results.
    const int requestId = ++radioRequestGeneration_;
    const QStringList hosts{"de1", "nl1", "at1"};
    auto attempt = std::make_shared<std::function<void(int)>>();
    // The continuation is weakly captured so asynchronous reply handlers can
    // retry mirrors without creating a shared_ptr cycle.
    const std::weak_ptr<std::function<void(int)>> weakAttempt = attempt;
    *attempt = [this, url, callback, requestId, hosts, weakAttempt](int hostIndex) {
        if (requestId != radioRequestGeneration_ || sourceMode_ != SourceMode::Radio)
        {
            return;
        }
        QUrl requestUrl = url;
        requestUrl.setHost(hosts.at(hostIndex) + ".api.radio-browser.info");
        QNetworkRequest request(requestUrl);
        request.setHeader(QNetworkRequest::UserAgentHeader, "NovaCDPlayer/1.0");
        QNetworkReply *reply = network_->get(request);
        auto *timeout = new QTimer(reply);
        timeout->setSingleShot(true);
        connect(timeout, &QTimer::timeout, reply, &QNetworkReply::abort);
        const auto continuation = weakAttempt.lock();
        connect(reply, &QNetworkReply::finished, this,
                [this, reply, timeout, callback, requestId, hostIndex, hosts, continuation] {
            timeout->stop();
            const QByteArray payload = reply->readAll();
            const QNetworkReply::NetworkError error = reply->error();
            const QString errorText = reply->errorString();
            const int httpStatus = reply->attribute(
                QNetworkRequest::HttpStatusCodeAttribute).toInt();
            reply->deleteLater();
            if (requestId != radioRequestGeneration_ || sourceMode_ != SourceMode::Radio)
            {
                return;
            }
            if (error != QNetworkReply::NoError || httpStatus < 200 || httpStatus >= 300)
            {
                if (hostIndex + 1 < hosts.size())
                {
                    if (continuation)
                    {
                        (*continuation)(hostIndex + 1);
                    }
                    return;
                }
                status_->setText(QString("RADIO DIRECTORY ERROR  ·  %1")
                                     .arg(error == QNetworkReply::NoError
                                              ? QString("HTTP %1").arg(httpStatus)
                                              : errorText));
                radioRetry_->show();
                return;
            }
            QJsonParseError parseError;
            const QJsonDocument document = QJsonDocument::fromJson(payload, &parseError);
            if (parseError.error != QJsonParseError::NoError || !document.isArray())
            {
                status_->setText("RADIO DIRECTORY RETURNED INVALID DATA");
                radioRetry_->show();
                return;
            }
            callback(document.array());
        });
        timeout->start(5000);
    };
    (*attempt)(0);
}

void MainWindow::updateMetadata()
{
    if (sourceMode_ != SourceMode::Local || playlist_->currentRow() < 0)
    {
        return;
    }
    const QMediaMetaData tags = mediaPlayer_->metaData();
    const QString path = audioFiles_.value(playlist_->currentRow());
    const QString fallback = QFileInfo(path).completeBaseName();
    const QString title = tags.value(QMediaMetaData::Title).toString().trimmed();
    const QString artist =
        tags.value(QMediaMetaData::ContributingArtist).toStringList().join(", ").trimmed();
    const QString album = tags.value(QMediaMetaData::AlbumTitle).toString().trimmed();
    const QString bitrate = tags.value(QMediaMetaData::AudioBitRate).toString().trimmed();
    trackTitle_->setText(title.isEmpty() ? fallback : title);
    QStringList details;
    if (!artist.isEmpty())
    {
        details.push_back(artist);
    }
    if (!album.isEmpty())
    {
        details.push_back(album);
    }
    trackDetail_->setText(details.isEmpty() ? "Local audio" : details.join("  ·  "));
    QString format = QFileInfo(path).suffix().toUpper() + " AUDIO";
    if (!bitrate.isEmpty())
    {
        format += QString("  ·  %1 kbps").arg(bitrate.toInt() / 1000);
    }
    trackFormat_->setText(format);
    QStringList lines{title.isEmpty() ? fallback : title};
    if (!artist.isEmpty())
    {
        lines.push_back(artist);
    }
    if (!album.isEmpty())
    {
        lines.push_back(album);
    }
    metadata_->setText(lines.join("  ·  "));
}

void MainWindow::updateTrackProgress(qint64 position)
{
    const qint64 total = mediaPlayer_->duration();
    if (total <= 0)
    {
        return;
    }
    const int track = playlist_->currentRow() + 1;
    const int elapsedSeconds = static_cast<int>(position / 1000);
    const int totalSeconds = static_cast<int>(total / 1000);
    display_->setPlaybackInfo(track, elapsedSeconds, totalSeconds,
                              mediaPlayer_->playbackState() == QMediaPlayer::PlayingState
                                  ? "Playing" : "Paused");
    if (!positionSlider_->isSliderDown())
    {
        positionSlider_->setValue(static_cast<int>(position * 1000 / total));
        elapsed_->setText(formatTime(elapsedSeconds));
    }
}

void MainWindow::refreshLocalPlaylist()
{
    playlist_->clear();
    for (int index = 0; index < audioFiles_.size(); ++index)
    {
        const QString path = audioFiles_.at(index);
        playlist_->addItem(QString("%1   %2")
                               .arg(index + 1, 2, 10, QChar('0'))
                               .arg(QFileInfo(path).completeBaseName()));
    }
    libraryCount_->setText(QString("%1 TRACKS").arg(audioFiles_.size()));
}

void MainWindow::advanceLocalTrack()
{
    if (shuffleEnabled_)
    {
        // Consume a pre-shuffled cycle rather than drawing a new random track
        // each time; this avoids repeats until the cycle is exhausted.
        if (!shuffleQueue_.isEmpty())
        {
            playLocalTrack(shuffleQueue_.takeFirst());
        }
        else if (repeatAll_ && !audioFiles_.isEmpty())
        {
            for (int index = 0; index < audioFiles_.size(); ++index)
            {
                if (index != playlist_->currentRow())
                {
                    shuffleQueue_.push_back(index);
                }
            }
            for (int index = shuffleQueue_.size() - 1; index > 0; --index)
            {
                shuffleQueue_.swapItemsAt(index, QRandomGenerator::global()->bounded(index + 1));
            }
            playLocalTrack(shuffleQueue_.isEmpty()
                               ? playlist_->currentRow() : shuffleQueue_.takeFirst());
        }
        else
        {
            status_->setText("PLAYBACK COMPLETE");
            playPause_->setText("▶");
        }
        return;
    }
    const int current = playlist_->currentRow();
    if (current + 1 < audioFiles_.size())
    {
        playLocalTrack(current + 1);
    }
    else if (repeatAll_ && !audioFiles_.isEmpty())
    {
        playLocalTrack(0);
    }
    else
    {
        status_->setText("PLAYBACK COMPLETE");
        playPause_->setText("▶");
    }
}

int MainWindow::nextShuffledIndex(int count, int current)
{
    if (count <= 1)
    {
        return qMax(0, current);
    }
    if (shuffleQueue_.isEmpty())
    {
        for (int index = 0; index < count; ++index)
        {
            if (index != current)
            {
                shuffleQueue_.push_back(index);
            }
        }
        for (int index = shuffleQueue_.size() - 1; index > 0; --index)
        {
            shuffleQueue_.swapItemsAt(index, QRandomGenerator::global()->bounded(index + 1));
        }
    }
    return shuffleQueue_.takeFirst();
}

void MainWindow::chooseEqualizerPreset()
{
    const QStringList presets{"Flat", "Bass Boost", "Warm", "Vocal", "Bright"};
    auto *menu = new QMenu(equalizer_);
    auto *group = new QActionGroup(menu);
    group->setExclusive(true);
    for (const QString &preset : presets)
    {
        QAction *action = menu->addAction(preset);
        action->setCheckable(true);
        action->setChecked(preset == equalizerPreset_);
        group->addAction(action);
        const int presetIndex = presets.indexOf(preset);
        connect(action, &QAction::triggered, this, [this, preset, presetIndex] {
            equalizerPreset_ = preset;
            equalizer_->setText(QString("EQ  ·  %1").arg(preset.toUpper()));
            equalizer_->setStyleSheet(preset == "Flat"
                                          ? QString()
                                          : QString("QPushButton { background: %1; }")
                                                .arg(theme_.value("accent").toString()));
            QSettings().setValue("playback/equalizer", preset);
            if (sourceMode_ == SourceMode::Local && playlist_->currentRow() >= 0)
            {
                prepareLocalPlayback(playlist_->currentRow(), mediaPlayer_->position());
            }
            else if (sourceMode_ == SourceMode::Disc)
            {
                player_.setEqualizerPreset(presetIndex);
                status_->setText(QString("SOUND PRESET  ·  %1").arg(preset.toUpper()));
            }
            else if (sourceMode_ == SourceMode::Radio)
            {
                if (radioIndex_ >= 0)
                {
                    playRadioStation(radioIndex_);
                }
            }
            player_.setEqualizerPreset(presetIndex);
        });
    }
    menu->setAttribute(Qt::WA_DeleteOnClose);
    menu->popup(equalizer_->mapToGlobal(QPoint(0, equalizer_->height())));
}

void MainWindow::prepareLocalPlayback(int index, qint64 position)
{
    if (index < 0 || index >= audioFiles_.size())
    {
        return;
    }

    mediaPlayer_->stop();
    playPause_->setEnabled(false);
    // Incrementing the generation makes any older FFmpeg completion callback
    // harmless if the user changes tracks, presets, or source while it runs.
    ++equalizerGeneration_;
    const int generation = equalizerGeneration_;
    if (equalizerProcess_)
    {
        if (equalizerProcess_->state() != QProcess::NotRunning)
        {
            equalizerProcess_->kill();
            equalizerProcess_->waitForFinished();
        }
        equalizerProcess_->deleteLater();
        equalizerProcess_ = nullptr;
    }
    if (!equalizerTemporaryPath_.isEmpty())
    {
        QFile::remove(equalizerTemporaryPath_);
        equalizerTemporaryPath_.clear();
    }

    const QString sourcePath = audioFiles_.at(index);
    if (equalizerPreset_ == "Flat")
    {
        playPause_->setEnabled(true);
        status_->setText(QString("PLAYING  ·  %1").arg(QFileInfo(sourcePath).completeBaseName()));
        pendingSeekMs_ = position;
        mediaPlayer_->setSource(QUrl::fromLocalFile(sourcePath));
        mediaPlayer_->play();
        return;
    }

    const QString cacheRoot = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
    const QString outputDirectory = QDir(cacheRoot).filePath("equalized");
    if (cacheRoot.isEmpty() || !QDir().mkpath(outputDirectory))
    {
        status_->setText("CANNOT CREATE EQUALIZER CACHE");
        return;
    }
    const QFileInfo sourceInfo(sourcePath);
    const QByteArray cacheKey = QCryptographicHash::hash(
        QString("%1|%2|%3|%4")
            .arg(sourceInfo.absoluteFilePath())
            .arg(sourceInfo.size())
            .arg(sourceInfo.lastModified().toMSecsSinceEpoch())
            .arg(equalizerPreset_)
            .toUtf8(),
        QCryptographicHash::Sha256).toHex();
    const QString outputPath =
        QDir(outputDirectory).filePath(QString::fromLatin1(cacheKey) + ".wav");
    const QString temporaryPath = outputPath + ".part.wav";
    const auto startPlayback = [this, index, position, generation](const QString &path) {
        if (generation != equalizerGeneration_ || index != playlist_->currentRow())
        {
            return;
        }
        playPause_->setEnabled(true);
        pendingSeekMs_ = position;
        status_->setText(QString("PLAYING  ·  %1")
                             .arg(QFileInfo(audioFiles_.at(index)).completeBaseName()));
        mediaPlayer_->setSource(QUrl::fromLocalFile(path));
        mediaPlayer_->play();
    };
    // Reuse only a completed cache file; the ".part.wav" path below is never
    // played and is atomically promoted after FFmpeg exits successfully.
    if (QFileInfo::exists(outputPath) && QFileInfo(outputPath).size() > 44)
    {
        playPause_->setEnabled(true);
        startPlayback(outputPath);
        return;
    }

    const QString filter = equalizerFilter();
    auto *process = new QProcess(this);
    equalizerProcess_ = process;
    equalizerTemporaryPath_ = temporaryPath;
    connect(process, qOverload<int, QProcess::ExitStatus>(&QProcess::finished), this,
            [this, process, startPlayback, outputPath, temporaryPath, generation](int exitCode,
                                                                   QProcess::ExitStatus) {
        const QString error = QString::fromUtf8(process->readAllStandardError()).trimmed();
        process->deleteLater();
        if (equalizerProcess_ == process)
        {
            equalizerProcess_ = nullptr;
        }
        if (generation != equalizerGeneration_)
        {
            QFile::remove(temporaryPath);
            return;
        }
        equalizerTemporaryPath_.clear();
        if (exitCode != 0 || !QFileInfo::exists(temporaryPath)
            || QFileInfo(temporaryPath).size() <= 44)
        {
            QFile::remove(temporaryPath);
            playPause_->setEnabled(true);
            status_->setText(error.isEmpty() ? "EQUALIZER PROCESSING FAILED" : error);
            return;
        }
        QFile::remove(outputPath);
        if (!QFile::rename(temporaryPath, outputPath))
        {
            QFile::remove(temporaryPath);
            playPause_->setEnabled(true);
            status_->setText("COULD NOT SAVE EQUALIZED AUDIO");
            return;
        }
        startPlayback(outputPath);
    });
    connect(process, &QProcess::errorOccurred, this, [this, process, generation] {
        if (generation == equalizerGeneration_)
        {
            status_->setText(process->errorString());
            if (process->error() == QProcess::FailedToStart)
            {
                QFile::remove(equalizerTemporaryPath_);
                equalizerTemporaryPath_.clear();
                equalizerProcess_ = nullptr;
                playPause_->setEnabled(true);
                process->deleteLater();
            }
        }
    });
    process->setProgram(QString::fromUtf8(FFMPEG_EXECUTABLE));
    process->setArguments({"-hide_banner", "-loglevel", "error", "-nostdin", "-y",
                           "-i", sourcePath, "-vn", "-af", filter, "-c:a", "pcm_s16le",
                           "-ar", "44100", "-ac", "2", temporaryPath});
    status_->setText(QString("APPLYING EQ  ·  %1").arg(equalizerPreset_.toUpper()));
    process->start();
}

QString MainWindow::equalizerFilter() const
{
    if (equalizerPreset_ == "Bass Boost")
    {
        return "equalizer=f=100:width_type=q:width=1:g=6,"
               "equalizer=f=250:width_type=q:width=1:g=3";
    }
    if (equalizerPreset_ == "Warm")
    {
        return "equalizer=f=100:width_type=q:width=1:g=3,"
               "equalizer=f=1000:width_type=q:width=1:g=1,"
               "equalizer=f=8000:width_type=q:width=1:g=-2";
    }
    if (equalizerPreset_ == "Vocal")
    {
        return "equalizer=f=120:width_type=q:width=1:g=-1,"
               "equalizer=f=1500:width_type=q:width=1:g=4,"
               "equalizer=f=4000:width_type=q:width=1:g=1";
    }
    return "equalizer=f=120:width_type=q:width=1:g=-1,"
           "equalizer=f=3000:width_type=q:width=1:g=2,"
           "equalizer=f=8000:width_type=q:width=1:g=4";
}

void MainWindow::startRadioPipeline(const QString &stream)
{
    stopRadioPipeline();
    const QAudioDevice device = QMediaDevices::defaultAudioOutput();
    if (device.isNull())
    {
        status_->setText("NO AUDIO OUTPUT DEVICE");
        return;
    }

    const QAudioFormat format = device.preferredFormat();
    QString codec;
    QString rawFormat;
    // FFmpeg must emit the device's exact sample representation because this
    // pipeline bypasses QMediaPlayer and feeds raw PCM directly to QAudioSink.
    switch (format.sampleFormat())
    {
    case QAudioFormat::UInt8:
        codec = "pcm_u8";
        rawFormat = "u8";
        break;
    case QAudioFormat::Int16:
        codec = "pcm_s16le";
        rawFormat = "s16le";
        break;
    case QAudioFormat::Int32:
        codec = "pcm_s32le";
        rawFormat = "s32le";
        break;
    case QAudioFormat::Float:
        codec = "pcm_f32le";
        rawFormat = "f32le";
        break;
    default:
        status_->setText("AUDIO OUTPUT FORMAT IS NOT SUPPORTED");
        return;
    }

    auto *sink = new QAudioSink(device, format, this);
    sink->setVolume(volumeDial_->value() / 100.0);
    radioAudioSink_ = sink;
    auto *process = new QProcess(this);
    radioProcess_ = process;
    connect(process, &QProcess::started, this, [this, process, sink] {
        if (radioProcess_ == process && radioAudioSink_ == sink)
        {
            sink->start(process);
        }
    });
    connect(sink, &QAudioSink::stateChanged, this, [this, sink](QAudio::State state) {
        if (radioAudioSink_ != sink)
        {
            return;
        }
        if (state == QAudio::ActiveState)
        {
            status_->setText("ON AIR");
            display_->setState("ON AIR");
        }
        else if (state == QAudio::SuspendedState)
        {
            status_->setText("PAUSED");
            display_->setState("Paused");
        }
        if (sink->error() != QAudio::NoError)
        {
            status_->setText("RADIO AUDIO OUTPUT FAILED");
            display_->setState("ERROR");
            stopRadioPipeline();
        }
    });
    connect(process, &QProcess::readyReadStandardError, this, [this, process] {
        const QString error = QString::fromUtf8(process->readAllStandardError()).trimmed();
        if (!error.isEmpty() && radioProcess_ == process)
        {
            status_->setText(error);
        }
    });
    connect(process, qOverload<int, QProcess::ExitStatus>(&QProcess::finished), this,
            [this, process, sink](int exitCode, QProcess::ExitStatus) {
        const QString error = QString::fromUtf8(process->readAllStandardError()).trimmed();
        if (radioProcess_ != process)
        {
            return;
        }
        radioProcess_ = nullptr;
        radioAudioSink_ = nullptr;
        sink->stop();
        sink->deleteLater();
        process->deleteLater();
        if (sourceMode_ == SourceMode::Radio && exitCode != 0)
        {
            status_->setText(error.isEmpty() ? "RADIO STREAM FAILED" : error);
            display_->setState("ERROR");
            playPause_->setText("▶");
        }
        else if (sourceMode_ == SourceMode::Radio)
        {
            skipRadio(1);
        }
    });
    connect(process, &QProcess::errorOccurred, this,
            [this, process, sink](QProcess::ProcessError error) {
        if (radioProcess_ == process)
        {
            status_->setText(process->errorString());
            display_->setState("ERROR");
            if (error == QProcess::FailedToStart)
            {
                radioProcess_ = nullptr;
                radioAudioSink_ = nullptr;
                sink->stop();
                sink->deleteLater();
                process->deleteLater();
                playPause_->setText("▶");
            }
        }
    });
    process->setProgram(QString::fromUtf8(FFMPEG_EXECUTABLE));
    // pipe:1 is a headerless PCM stream; channel count and sample rate match
    // the QAudioSink format selected above.
    process->setArguments({"-hide_banner", "-loglevel", "error", "-nostdin", "-i", stream,
                           "-vn", "-af", equalizerFilter(), "-ac", QString::number(
                               format.channelCount()), "-ar", QString::number(format.sampleRate()),
                           "-acodec", codec, "-f", rawFormat, "pipe:1"});
    process->start();
}

void MainWindow::stopRadioPipeline()
{
    QAudioSink *sink = radioAudioSink_;
    QProcess *process = radioProcess_;
    // Clear the active identities before stopping either object: stop/kill can
    // emit state or finished signals synchronously, and those handlers must
    // recognize that this pipeline is already obsolete.
    radioAudioSink_ = nullptr;
    radioProcess_ = nullptr;
    if (sink)
    {
        sink->stop();
        sink->deleteLater();
    }
    if (process)
    {
        if (process->state() != QProcess::NotRunning)
        {
            process->kill();
            process->waitForFinished();
        }
        process->deleteLater();
    }
}

QString MainWindow::formatTime(int seconds)
{
    return QString("%1:%2")
        .arg(seconds / 60, 2, 10, QChar('0'))
        .arg(seconds % 60, 2, 10, QChar('0'));
}
