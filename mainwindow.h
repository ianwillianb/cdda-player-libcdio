#pragma once

#include "fftspectrum.h"
#include "playerthread.h"

#include <QAudioFormat>
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QMainWindow>
#include <QStringList>
#include <QUrl>
#include <QVector>

#include <functional>

class QAudioSink;
class QComboBox;
class QDial;
class QIODevice;
class QLabel;
class QListWidget;
class QNetworkAccessManager;
class QProcess;
class QPushButton;
class QSlider;
class QTimer;
class QWidget;
class ReceiverPanel;

/**
 * @brief Unified Vacuum Fluorescent Display (VFD) for all playback modes.
 *
 * Shows source, playback state, track index, marquee-scrolled title/detail/format,
 * live elapsed/remaining (or LIVE for radio), and a 24-band real-time FFT
 * spectrum analyzer with peak-hold caps.
 */
class CdDisplay final : public QWidget
{
    Q_OBJECT

public:
    explicit CdDisplay(QWidget *parent = nullptr);

    void setPlaybackInfo(int track, int elapsed, int total, const QString &state);
    void setState(const QString &state);
    void setSourceLabel(const QString &label);
    void setTrackInfo(const QString &title, const QString &detail, const QString &format);
    void setLiveMode(bool live);
    void setSpectrum(const QVector<float> &levels, const QVector<float> &peaks);
    void setTheme(const QJsonObject &theme);

    /** Advances smooth rolling marquee offsets; returns true if repaint is needed. */
    bool advanceMarquee(int deltaMs);

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    void drawMarqueeText(QPainter &painter, const QRect &rect, const QFont &font,
                         const QColor &color, const QString &text, qreal offsetPx);

    int track_ = 0;
    int elapsed_ = 0;
    int total_ = 0;
    bool live_ = false;
    QString state_ = "LOCAL LIBRARY";
    QString sourceLabel_ = "VFD  ·  LOCAL AUDIO";
    QString title_ = "Nothing playing";
    QString detail_ = "Select a track or station";
    QString format_ = "DIGITAL AUDIO";
    QVector<float> levels_;
    QVector<float> peaks_;
    QJsonObject theme_;

    // Rolling marquee state (milliseconds elapsed since text last changed).
    qreal marqueeTimeMs_ = 0.0;
};

/**
 * @brief Coordinates the receiver UI and the three playback source modes.
 *
 * Local audio and internet radio both stream through a single FFmpeg ->
 * QAudioSink PCM pipeline feeding the live FFT spectrum analyzer. Physical
 * CD playback runs on PlayerThread with its own direct sector-level FFT.
 */
class MainWindow final : public QMainWindow
{
    Q_OBJECT

public:
    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow() override;

    static QString formatTime(int seconds);

private:
    enum class SourceMode
    {
        Disc,
        Local,
        Radio
    };

    void applyTheme(const QString &id);
    void setSourceMode(SourceMode mode);
    void openAudioFiles();
    void playLocalTrack(int index);
    void playRadioStation(int index);
    void skipRadio(int direction);
    void loadCountries();
    void loadStates(const QString &country);
    void loadCities(const QString &country, const QString &state);
    void loadStations(const QString &country, const QString &state, const QString &city = QString());
    void applyRadioStations(const QJsonArray &stations, const QString &label);
    void sendRadioRequest(const QUrl &url, const std::function<void(const QJsonArray &)> &callback);
    void probeLocalMetadata(const QString &path, int generation);
    void refreshLocalPlaylist();
    void advanceLocalTrack();
    int nextShuffledIndex(int count, int current);
    void chooseEqualizerPreset();
    void startPcmPipeline(const QString &source, qint64 seekMs, bool isLive);
    void stopPcmPipeline();
    void pumpPcmAudio();
    QString equalizerFilter() const;
    QString formatEqTag() const;

    // Receiver view hierarchy and controls.
    ReceiverPanel *panel_ = nullptr;
    CdDisplay *display_ = nullptr;
    QLabel *elapsed_ = nullptr;
    QLabel *duration_ = nullptr;
    QLabel *libraryHeading_ = nullptr;
    QLabel *libraryCount_ = nullptr;
    QLabel *status_ = nullptr;
    QPushButton *playPause_ = nullptr;
    QPushButton *repeat_ = nullptr;
    QPushButton *shuffle_ = nullptr;
    QPushButton *equalizer_ = nullptr;
    QPushButton *loadAudio_ = nullptr;
    QPushButton *modeButton_ = nullptr;
    QPushButton *radioRetry_ = nullptr;
    QComboBox *themeSelector_ = nullptr;
    QComboBox *countrySelector_ = nullptr;
    QComboBox *stateSelector_ = nullptr;
    QComboBox *citySelector_ = nullptr;
    QWidget *radioSelectors_ = nullptr;
    QListWidget *playlist_ = nullptr;
    QSlider *positionSlider_ = nullptr;
    QDial *volumeDial_ = nullptr;
    QLabel *volumeValue_ = nullptr;

    // Unified FFmpeg -> QAudioSink PCM pipeline for local files and internet radio.
    QAudioSink *pcmAudioSink_ = nullptr;
    QIODevice *pcmOutputDevice_ = nullptr;
    QProcess *pcmProcess_ = nullptr;
    QAudioFormat pcmFormat_;
    QProcess *probeProcess_ = nullptr;
    QNetworkAccessManager *network_ = nullptr;
    QTimer *renderTimer_ = nullptr;
    SpectrumAnalyzer spectrum_;
    bool pcmIsLive_ = false;
    bool pcmActive_ = false;
    bool pcmPaused_ = false;
    bool pcmEofHandled_ = false;
    qint64 localSeekBaseMs_ = 0;
    qint64 localDurationMs_ = 0;
    int lastDisplayedSecond_ = -1;
    int pipelineGeneration_ = 0;
    int probeGeneration_ = 0;
    int currentLocalIndex_ = -1;

    // Local-library state.
    QStringList audioFiles_;
    QVector<int> shuffleQueue_;
    QString equalizerPreset_ = "Flat";

    // Radio directory state and active visual palette.
    QJsonArray radioStations_;
    QJsonObject theme_;
    QHash<QString, QString> countryIsoCodes_;
    QHash<QString, QString> countriesNowNames_;

    // Source and transport state.
    SourceMode sourceMode_ = SourceMode::Local;
    PlayerThread player_;
    bool playing_ = false;
    bool repeatAll_ = false;
    bool shuffleEnabled_ = false;
    int radioIndex_ = -1;
    int radioRequestGeneration_ = 0;
    int cityLookupGeneration_ = 0;
    std::function<void()> radioRetryAction_;
    QByteArray pcmPending_;
};
