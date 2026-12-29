#pragma once

#include <QThread>
#include <QVector>
#include <atomic>

/**
 * @brief Reads physical audio-CD sectors and sends PCM to the system audio device.
 *
 * The worker thread owns the libcdio and libao handles for the duration of
 * run(). Public transport methods publish commands for the worker to consume;
 * volume, repeat, and equalizer settings are atomic so the UI can update them
 * without blocking sector reads.
 */
class PlayerThread final : public QThread
{
    Q_OBJECT

public:
    /** @brief Creates a worker; call start() to begin reading the inserted disc. */
    explicit PlayerThread(QObject *parent = nullptr);

    /** @brief Requests playback or resumes playback after a pause. */
    void play();

    /** @brief Toggles the worker between its playing and paused states. */
    void pause();

    /** @brief Stops playback and resets the playhead to the first audio track. */
    void stop();

    /** @brief Requests playback of the next track, wrapping to the first track. */
    void nextTrack();

    /** @brief Requests playback of the previous track, wrapping to the last track. */
    void previousTrack();

    /** @brief Enables or disables repeat-all behavior at the end of the disc. */
    void setRepeat(bool enabled);

    /**
     * @brief Sets output attenuation.
     * @param percent Volume from 0 (muted) through 100 (full scale); values are clamped.
     */
    void setVolume(int percent);

    /**
     * @brief Selects a three-band equalizer preset.
     * @param preset Preset index from 0 (flat) through 4 (bright); values are clamped.
     */
    void setEqualizerPreset(int preset);

signals:
    /** @brief Reports track number, elapsed and total seconds, and playback state. */
    void playbackInfoChanged(int track, int elapsedSeconds, int totalSeconds,
                             const QString &state);

    /** @brief Reports normalized FFT spectrum levels and peak-hold values. */
    void spectrumChanged(const QVector<float> &levels, const QVector<float> &peaks);

    /** @brief Reports a user-facing playback-state change. */
    void statusChanged(const QString &status);

    /** @brief Reports a drive, sector-read, or audio-output failure. */
    void errorOccurred(const QString &message);

protected:
    /** @brief Opens the drive and audio device, then services transport commands and sectors. */
    void run() override;

private:
    /** Commands consumed by the worker at sector boundaries. */
    enum class Command { None, Play, Pause, Stop, Next, Previous };

    /**
     * @brief Publishes a transport command to the single pending-command slot.
     *
     * A newer command may replace a command that the worker has not consumed yet.
     */
    void sendCommand(Command command);

    // Atomics keep UI requests independent of the worker's blocking audio writes.
    std::atomic<Command> pendingCommand_{Command::None};
    std::atomic_bool repeat_{false};
    std::atomic<int> volumePercent_{72};
    std::atomic<int> equalizerPreset_{0};
};
