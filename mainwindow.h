#pragma once

#include "playerthread.h"

#include <QMainWindow>
#include <QJsonArray>
#include <QJsonObject>
#include <QStringList>
#include <QUrl>
#include <QVector>

#include <functional>

class QLabel;
class QComboBox;
class QDial;
class QAudioSink;
class QListWidget;
class QMediaPlayer;
class QAudioOutput;
class QNetworkAccessManager;
class QPushButton;
class QProcess;
class QSlider;
class QWidget;
class ReceiverPanel;

/**
 * @brief Paints the receiver's simulated CD-player LCD.
 *
 * The display is a view only: playback state and timing are supplied by
 * MainWindow, while paintEvent() renders the current values using the active
 * theme. Keeping the data separate from painting lets both physical-CD and
 * file playback use the same display.
 */
class CdDisplay final : public QWidget
{
    Q_OBJECT

public:
    /** @brief Creates an LCD display with its default "disc absent" state. */
    explicit CdDisplay(QWidget *parent = nullptr);

    /**
     * @brief Replaces the displayed track timing and playback state.
     * @param track One-based track number, or zero when no track is selected.
     * @param elapsed Elapsed playback time in whole seconds.
     * @param total Total track duration in whole seconds.
     * @param state Human-readable state used by the status indicator.
     */
    void setPlaybackInfo(int track, int elapsed, int total, const QString &state);

    /** @brief Updates only the state indicator without changing track timing. */
    void setState(const QString &state);

    /** @brief Supplies the palette used by the next LCD repaint. */
    void setTheme(const QJsonObject &theme);

protected:
    /** @brief Paints the themed LCD frame, timing, spectrum bars, and state. */
    void paintEvent(QPaintEvent *event) override;

private:
    // Display snapshot; mutations are made through the setters above.
    int track_ = 0;
    int elapsed_ = 0;
    int total_ = 0;
    QString state_ = "INSERT DISC";
    QJsonObject theme_;
};

/**
 * @brief Coordinates the receiver UI and the three playback source modes.
 *
 * MainWindow owns the UI-facing playback state. QMediaPlayer handles local
 * files and unfiltered radio; filtered radio is streamed from FFmpeg into a
 * QAudioSink; PlayerThread owns direct physical-CD playback. Long-running
 * equalizer jobs and asynchronous radio-directory requests are invalidated
 * when the selected source or track changes.
 */
class MainWindow final : public QMainWindow
{
    Q_OBJECT

public:
    /** @brief Builds the receiver UI, connects its controls, and restores settings. */
    explicit MainWindow(QWidget *parent = nullptr);

    /** @brief Stops child playback pipelines and waits for the CD worker to exit. */
    ~MainWindow() override;

    /**
     * @brief Formats a non-negative number of seconds as MM:SS.
     * @param seconds Duration in seconds.
     * @return A zero-padded minute-and-second string.
     */
    static QString formatTime(int seconds);

private:
    /** Identifies the active source and determines which playback path owns audio. */
    enum class SourceMode
    {
        Disc,  ///< Physical CD read by PlayerThread.
        Local, ///< Files or extracted image tracks played by QMediaPlayer.
        Radio  ///< Live streams browsed through the radio directory.
    };

    /** @brief Applies the selected bundled palette to the receiver and its controls. */
    void applyTheme(const QString &id);

    /**
     * @brief Switches playback source and resets source-specific UI and pipelines.
     * @param mode Source to activate.
     */
    void setSourceMode(SourceMode mode);

    /** @brief Imports selected audio, CUE/BIN, or ISO inputs into the local playlist. */
    void openAudioFiles();

    /** @brief Starts a local playlist entry, applying the selected EQ preset if needed. */
    void playLocalTrack(int index);

    /** @brief Starts the selected internet-radio station using the current EQ setting. */
    void playRadioStation(int index);

    /** @brief Selects another radio station, optionally choosing randomly when shuffled. */
    void skipRadio(int direction);

    /** @brief Requests and displays countries that have available radio stations. */
    void loadCountries();

    /** @brief Requests distinct station cities for the chosen country. */
    void loadCities(const QString &country);

    /** @brief Requests playable stations for the chosen country and city. */
    void loadStations(const QString &country, const QString &city);

    /**
     * @brief Performs a radio-directory JSON request with timeout and host failover.
     * @param url Request URL before the directory mirror host is selected.
     * @param callback Receives the parsed JSON array after a successful response.
     */
    void sendRadioRequest(const QUrl &url, const std::function<void(const QJsonArray &)> &callback);

    /** @brief Updates local-track labels from embedded tags, falling back to its filename. */
    void updateMetadata();

    /** @brief Synchronizes elapsed time, seek position, and LCD timing from QMediaPlayer. */
    void updateTrackProgress(qint64 position);

    /** @brief Rebuilds the visible local playlist from the imported audio paths. */
    void refreshLocalPlaylist();

    /** @brief Advances to the next sequential or shuffled track, honoring repeat-all. */
    void advanceLocalTrack();

    /**
     * @brief Returns the next queued shuffle entry, creating a shuffled cycle if empty.
     * @param count Number of entries in the playlist.
     * @param current Current playlist row, excluded from a newly created cycle.
     * @return Playlist row to play.
     */
    int nextShuffledIndex(int count, int current);

    /** @brief Shows the preset menu and applies the chosen preset to the active source. */
    void chooseEqualizerPreset();

    /**
     * @brief Prepares the selected file for playback, asynchronously rendering EQ if needed.
     * @param index Playlist row to prepare.
     * @param position Resume position in milliseconds.
     */
    void prepareLocalPlayback(int index, qint64 position);

    /** @brief Starts FFmpeg-to-audio-sink streaming for an EQ-processed radio station. */
    void startRadioPipeline(const QString &stream);

    /** @brief Stops and releases the active FFmpeg radio process and audio sink. */
    void stopRadioPipeline();

    /** @brief Returns the FFmpeg audio-filter expression for the selected EQ preset. */
    QString equalizerFilter() const;

    // Receiver view hierarchy and controls. Child widgets are owned by Qt parents.
    ReceiverPanel *panel_ = nullptr;
    CdDisplay *display_ = nullptr;
    QLabel *metadata_ = nullptr;
    QLabel *trackTitle_ = nullptr;
    QLabel *trackDetail_ = nullptr;
    QLabel *trackFormat_ = nullptr;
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
    QComboBox *citySelector_ = nullptr;
    QListWidget *playlist_ = nullptr;
    QSlider *positionSlider_ = nullptr;
    QDial *volumeDial_ = nullptr;
    QLabel *volumeValue_ = nullptr;

    // Playback backends: file playback, direct radio output, and radio directory.
    QMediaPlayer *mediaPlayer_ = nullptr;
    QAudioOutput *audioOutput_ = nullptr;
    QAudioSink *radioAudioSink_ = nullptr;
    QProcess *radioProcess_ = nullptr;
    QNetworkAccessManager *network_ = nullptr;

    // Local-library state. Shuffle entries are playlist row indices, not file paths.
    QStringList audioFiles_;
    QVector<int> shuffleQueue_;
    QString equalizerPreset_ = "Flat";

    // Async local-EQ cache job. The generation rejects callbacks from obsolete jobs.
    QProcess *equalizerProcess_ = nullptr;
    QString equalizerTemporaryPath_;
    int equalizerGeneration_ = 0;

    // Radio directory results and the currently applied visual palette.
    QJsonArray radioStations_;
    QJsonObject theme_;

    // Source and transport state shared by UI callbacks.
    SourceMode sourceMode_ = SourceMode::Local;
    PlayerThread player_;
    bool playing_ = false;
    bool repeatAll_ = false;
    bool shuffleEnabled_ = false;
    int radioIndex_ = -1;
    int radioRequestGeneration_ = 0;

    // QMediaPlayer may report duration after a seek was requested.
    qint64 pendingSeekMs_ = -1;

    // Action to retry whichever radio-directory query most recently failed.
    std::function<void()> radioRetryAction_;
};
