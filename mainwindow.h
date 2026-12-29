#pragma once

#include "playerthread.h"

#include <QMainWindow>
#include <QJsonArray>
#include <QJsonObject>
#include <QStringList>
#include <QUrl>

#include <functional>

class QLabel;
class QComboBox;
class QListWidget;
class QMediaPlayer;
class QAudioOutput;
class QNetworkAccessManager;
class QPushButton;
class QWidget;

class CdDisplay final : public QWidget
{
    Q_OBJECT

public:
    explicit CdDisplay(QWidget *parent = nullptr);
    void setPlaybackInfo(int track, int elapsed, int total, const QString &state);
    void setState(const QString &state);
    void setTheme(const QJsonObject &theme);

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    int track_ = 0;
    int elapsed_ = 0;
    int total_ = 0;
    QString state_ = "INSERT DISC";
    QJsonObject theme_;
};

class MainWindow final : public QMainWindow
{
    Q_OBJECT

public:
    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow() override;
    static QString formatTime(int seconds);

private:
    enum class SourceMode { Disc, Local, Radio };
    void applyTheme(const QString &id);
    void setSourceMode(SourceMode mode);
    void openAudioFiles();
    void playLocalTrack(int index);
    void playRadioStation(int index);
    void skipRadio(int direction);
    void loadCountries();
    void loadCities(const QString &country);
    void loadStations(const QString &country, const QString &city);
    void sendRadioRequest(const QUrl &url, const std::function<void(const QJsonArray &)> &callback);
    void updateMetadata();

    QWidget *panel_ = nullptr;
    CdDisplay *display_ = nullptr;
    QLabel *metadata_ = nullptr;
    QLabel *status_ = nullptr;
    QPushButton *playPause_ = nullptr;
    QPushButton *repeat_ = nullptr;
    QPushButton *loadAudio_ = nullptr;
    QPushButton *modeButton_ = nullptr;
    QComboBox *themeSelector_ = nullptr;
    QComboBox *countrySelector_ = nullptr;
    QComboBox *citySelector_ = nullptr;
    QListWidget *playlist_ = nullptr;
    QMediaPlayer *mediaPlayer_ = nullptr;
    QAudioOutput *audioOutput_ = nullptr;
    QNetworkAccessManager *network_ = nullptr;
    QStringList audioFiles_;
    QJsonArray radioStations_;
    QJsonObject theme_;
    SourceMode sourceMode_ = SourceMode::Disc;
    PlayerThread player_;
    bool playing_ = false;
    bool repeatAll_ = false;
    int radioIndex_ = -1;
};
