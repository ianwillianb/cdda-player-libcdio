#include "mainwindow.h"

#include "android/app/src/main/cpp/AudioImport.h"

#include <QAudioOutput>
#include <QComboBox>
#include <QCoreApplication>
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
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPushButton>
#include <QSettings>
#include <QStandardPaths>
#include <QTimer>
#include <QUrlQuery>
#include <QVBoxLayout>
#include <QWidget>
#include <QColor>
#include <QLabel>
#include <QPainter>
#include <QVariant>

namespace
{
QColor themeColor(const QJsonObject &theme, const char *name, const QColor &fallback)
{
    const QColor color(theme.value(QLatin1String(name)).toString());
    return color.isValid() ? color : fallback;
}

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
    const QColor indicator = state_ == "Playing"
                                 ? themeColor(theme_, "accent", QColor("#b8e88d"))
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
    setMinimumSize(720, 720);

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

    panel_ = new QWidget(this);
    panel_->setObjectName("panel");
    auto *layout = new QVBoxLayout(panel_);
    layout->setContentsMargins(30, 24, 30, 22);
    layout->setSpacing(12);

    auto *header = new QHBoxLayout;
    auto *brand = new QLabel("NOVA", panel_);
    brand->setObjectName("brand");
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
    header->addWidget(brand);
    header->addStretch();
    header->addWidget(productMark);
    header->addSpacing(16);
    header->addWidget(themeSelector_);
    layout->addLayout(header);

    display_ = new CdDisplay(panel_);
    layout->addWidget(display_);

    metadata_ = new QLabel("READY  ·  Select a source to begin", panel_);
    metadata_->setObjectName("metadata");
    metadata_->setMinimumHeight(32);
    layout->addWidget(metadata_);

    auto *sourceRow = new QHBoxLayout;
    modeButton_ = makeButton("SOURCE  ·  DISC", "featureButton", panel_);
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

    playlist_ = new QListWidget(panel_);
    playlist_->setObjectName("playlist");
    playlist_->setMinimumHeight(130);
    playlist_->setAlternatingRowColors(true);
    layout->addWidget(playlist_, 1);

    auto *transport = new QHBoxLayout;
    transport->setContentsMargins(12, 2, 12, 0);
    transport->setSpacing(12);
    auto *previous = makeButton("|◀", "transportButton", panel_);
    playPause_ = makeButton("▶", "playButton", panel_);
    auto *stopButton = makeButton("■", "transportButton", panel_);
    auto *next = makeButton("▶|", "transportButton", panel_);
    repeat_ = makeButton("REPEAT ALL", "featureButton", panel_);
    repeat_->setCheckable(true);
    transport->addWidget(previous);
    transport->addWidget(playPause_, 1);
    transport->addWidget(stopButton);
    transport->addWidget(next);
    transport->addWidget(repeat_);
    layout->addLayout(transport);

    status_ = new QLabel("CD DRIVE  ·  INITIALIZING", panel_);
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
        const SourceMode nextMode = sourceMode_ == SourceMode::Disc ? SourceMode::Local
                                    : sourceMode_ == SourceMode::Local ? SourceMode::Radio
                                                                       : SourceMode::Disc;
        setSourceMode(nextMode);
    });
    connect(loadAudio_, &QPushButton::clicked, this, &MainWindow::openAudioFiles);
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
        else if (playlist_->currentRow() > 0)
        {
            playlist_->setCurrentRow(playlist_->currentRow() - 1);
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
            mediaPlayer_->play();
            playPause_->setText("Ⅱ");
            status_->setText("PLAYING");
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
            mediaPlayer_->stop();
            status_->setText("STOPPED");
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
        else if (playlist_->currentRow() + 1 < playlist_->count())
        {
            playlist_->setCurrentRow(playlist_->currentRow() + 1);
        }
    });
    connect(repeat_, &QPushButton::toggled, this, [this](bool enabled) {
        repeatAll_ = enabled;
        player_.setRepeat(enabled);
    });

    connect(mediaPlayer_, &QMediaPlayer::positionChanged, this, [this](qint64 position) {
        if (sourceMode_ == SourceMode::Local)
        {
            const int track = playlist_->currentRow() + 1;
            const int duration = static_cast<int>(mediaPlayer_->duration() / 1000);
            display_->setPlaybackInfo(track, static_cast<int>(position / 1000), duration,
                                      "Playing");
        }
    });
    connect(mediaPlayer_, &QMediaPlayer::metaDataChanged, this, &MainWindow::updateMetadata);
    connect(mediaPlayer_, &QMediaPlayer::mediaStatusChanged, this,
            [this](QMediaPlayer::MediaStatus state) {
                if (sourceMode_ != SourceMode::Local || state != QMediaPlayer::EndOfMedia)
                {
                    return;
                }
                const int nextIndex = playlist_->currentRow() + 1;
                if (nextIndex < playlist_->count())
                {
                    playlist_->setCurrentRow(nextIndex);
                }
                else if (repeatAll_ && playlist_->count() > 0)
                {
                    playlist_->setCurrentRow(0);
                }
                else
                {
                    status_->setText("PLAYBACK COMPLETE");
                    playPause_->setText("▶");
                }
            });
    connect(mediaPlayer_, &QMediaPlayer::errorOccurred, this,
            [this](QMediaPlayer::Error, const QString &message) {
                status_->setText(message.isEmpty() ? "AUDIO PLAYBACK FAILED" : message);
                display_->setState("ERROR");
                playPause_->setText("▶");
            });

    connect(&player_, &PlayerThread::playbackInfoChanged, this,
            [this](int track, int elapsed, int total, const QString &state) {
                if (sourceMode_ == SourceMode::Disc)
                {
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

    const QString savedTheme = QSettings().value("appearance/theme", "silver").toString();
    const int savedIndex = themeSelector_->findData(savedTheme);
    themeSelector_->setCurrentIndex(savedIndex >= 0 ? savedIndex : 0);
    applyTheme(themeSelector_->currentData().toString());
    setSourceMode(SourceMode::Disc);
    player_.start();
}

MainWindow::~MainWindow()
{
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
        QWidget#panel {
            background: qlineargradient(x1:0,y1:0,x2:0,y2:1,
                                        stop:0 %PANELTOP%, stop:1 %PANELBOTTOM%);
            color: %TEXT%;
            border: 1px solid %BORDER%;
        }
        QLabel#brand { color: %TEXT%; font-size: 23px; font-weight: 900; letter-spacing: 5px; }
        QLabel#productMark { color: %TEXT%; font-size: 9px; font-weight: bold; letter-spacing: 1.5px; }
        QLabel#metadata { color: %TEXT%; font-size: 11px; font-weight: 600; padding: 4px 7px; }
        QLabel#status { color: %TEXT%; font-size: 9px; font-weight: bold; letter-spacing: 1.2px; padding: 4px 2px; }
        QPushButton, QComboBox {
            color: %TEXT%;
            border: 1px solid %BORDER%;
            border-radius: 4px;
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
        QListWidget {
            color: %TEXT%; background: %PANELBOTTOM%; alternate-background-color: %PANELTOP%;
            border: 1px solid %BORDER%; border-radius: 5px; padding: 4px;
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
    display_->setTheme(theme_);
    QSettings().setValue("appearance/theme", id);
}

void MainWindow::setSourceMode(SourceMode mode)
{
    mediaPlayer_->stop();
    if (mode != SourceMode::Disc)
    {
        player_.stop();
    }
    sourceMode_ = mode;
    playlist_->clear();
    radioIndex_ = -1;
    if (mode == SourceMode::Disc)
    {
        modeButton_->setText("SOURCE  ·  DISC");
        countrySelector_->hide();
        citySelector_->hide();
        loadAudio_->show();
        repeat_->show();
        status_->setText("CD DRIVE  ·  READY");
        display_->setState("READY");
        player_.play();
        return;
    }
    if (mode == SourceMode::Local)
    {
        modeButton_->setText("SOURCE  ·  FILES");
        countrySelector_->hide();
        citySelector_->hide();
        loadAudio_->show();
        repeat_->show();
        for (const QString &path : audioFiles_)
        {
            playlist_->addItem(QFileInfo(path).completeBaseName());
        }
        status_->setText(audioFiles_.isEmpty() ? "OPEN WAV, MP3, FLAC, CUE OR ISO"
                                               : "LOCAL LIBRARY  ·  SELECT A TRACK");
        display_->setState("LOCAL LIBRARY");
        return;
    }

    modeButton_->setText("SOURCE  ·  INTERNET RADIO");
    countrySelector_->show();
    citySelector_->show();
    loadAudio_->hide();
    repeat_->hide();
    countrySelector_->clear();
    countrySelector_->addItem("Loading countries...");
    citySelector_->clear();
    citySelector_->addItem("Select city");
    citySelector_->setEnabled(false);
    status_->setText("RADIO BROWSER  ·  LOADING DIRECTORY");
    display_->setState("INTERNET RADIO");
    loadCountries();
}

void MainWindow::openAudioFiles()
{
    const QStringList selected = QFileDialog::getOpenFileNames(
        this, "Open audio or disc image", QDir::homePath(),
        "Audio and disc images (*.wav *.mp3 *.flac *.cue *.iso);;All files (*)");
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
        for (const QString &path : selected)
        {
            const QString extension = QFileInfo(path).suffix().toLower();
            if (extension != "wav" && extension != "mp3" && extension != "flac"
                && extension != "cue" && extension != "iso")
            {
                continue;
            }
            const QString output = QDir(cacheRoot).filePath(
                QString("import-%1-%2").arg(QCoreApplication::applicationPid()).arg(imageIndex++));
            const std::vector<std::string> tracks = prepareAudio(
                path.toStdString(), QFileInfo(path).absolutePath().toStdString(),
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
    mediaPlayer_->setSource(QUrl::fromLocalFile(path));
    mediaPlayer_->play();
    playPause_->setText("Ⅱ");
    status_->setText(QString("PLAYING  ·  %1").arg(QFileInfo(path).completeBaseName()));
    display_->setPlaybackInfo(index + 1, 0, 0, "Playing");
    updateMetadata();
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
    radioIndex_ = index;
    mediaPlayer_->setSource(QUrl(stream));
    mediaPlayer_->play();
    playPause_->setText("Ⅱ");
    const QString name = station.value("name").toString("Internet radio");
    metadata_->setText(QString("%1  ·  %2").arg(name, station.value("tags").toString()));
    status_->setText(QString("CONNECTING  ·  %1").arg(name));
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
    const int nextIndex = radioIndex_ < 0 ? 0 : (radioIndex_ + direction + count) % count;
    playlist_->setCurrentRow(nextIndex);
}

void MainWindow::loadCountries()
{
    QUrl url("https://de1.api.radio-browser.info/json/countries");
    QUrlQuery query;
    query.addQueryItem("order", "stationcount");
    query.addQueryItem("reverse", "true");
    url.setQuery(query);
    sendRadioRequest(url, [this](const QJsonArray &countries) {
        countrySelector_->clear();
        countrySelector_->addItem("Select country");
        for (const QJsonValue &entry : countries)
        {
            const QString name = entry.toObject().value("name").toString();
            if (!name.isEmpty())
            {
                countrySelector_->addItem(name);
            }
        }
        status_->setText(countries.isEmpty() ? "NO COUNTRIES AVAILABLE"
                                             : "SELECT A COUNTRY TO BROWSE");
    });
}

void MainWindow::loadCities(const QString &country)
{
    citySelector_->clear();
    citySelector_->addItem("Loading cities...");
    citySelector_->setEnabled(false);
    QUrl url("https://de1.api.radio-browser.info/json/stations/search");
    QUrlQuery query;
    query.addQueryItem("country", country);
    query.addQueryItem("hidebroken", "true");
    query.addQueryItem("limit", "1000");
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
        status_->setText(cities.isEmpty() ? "NO CITIES WITH STATIONS FOUND"
                                          : "SELECT A CITY TO SEARCH STATIONS");
    });
}

void MainWindow::loadStations(const QString &country, const QString &city)
{
    QUrl url("https://de1.api.radio-browser.info/json/stations/search");
    QUrlQuery query;
    query.addQueryItem("country", country);
    query.addQueryItem("city", city);
    query.addQueryItem("hidebroken", "true");
    query.addQueryItem("order", "clickcount");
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
        radioStations_ = stations;
        playlist_->clear();
        for (const QJsonValue &entry : stations)
        {
            const QJsonObject station = entry.toObject();
            const QString name = station.value("name").toString("Unknown station");
            playlist_->addItem(name);
        }
        status_->setText(stations.isEmpty() ? "NO STATIONS FOUND"
                                            : QString("%1 STATIONS  ·  USE SKIP TO TUNE")
                                                  .arg(stations.size()));
    });
}

void MainWindow::sendRadioRequest(
    const QUrl &url, const std::function<void(const QJsonArray &)> &callback)
{
    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::UserAgentHeader, "NOVA-CD-Player/1.0");
    QNetworkReply *reply = network_->get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply, callback] {
        const QByteArray payload = reply->readAll();
        const QNetworkReply::NetworkError error = reply->error();
        const QString errorText = reply->errorString();
        reply->deleteLater();
        if (sourceMode_ != SourceMode::Radio)
        {
            return;
        }
        if (error != QNetworkReply::NoError)
        {
            status_->setText(QString("RADIO DIRECTORY ERROR  ·  %1").arg(errorText));
            return;
        }
        QJsonParseError parseError;
        const QJsonDocument document = QJsonDocument::fromJson(payload, &parseError);
        if (parseError.error != QJsonParseError::NoError || !document.isArray())
        {
            status_->setText("RADIO DIRECTORY RETURNED INVALID DATA");
            return;
        }
        callback(document.array());
    });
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

QString MainWindow::formatTime(int seconds)
{
    return QString("%1:%2")
        .arg(seconds / 60, 2, 10, QChar('0'))
        .arg(seconds % 60, 2, 10, QChar('0'));
}
