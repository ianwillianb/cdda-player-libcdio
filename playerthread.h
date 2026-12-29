#pragma once

#include <QThread>
#include <atomic>

class PlayerThread final : public QThread
{
    Q_OBJECT

public:
    explicit PlayerThread(QObject *parent = nullptr);

    void play();
    void pause();
    void stop();
    void nextTrack();
    void previousTrack();
    void setRepeat(bool enabled);

signals:
    void playbackInfoChanged(int track, int elapsedSeconds, int totalSeconds,
                             const QString &state);
    void statusChanged(const QString &status);
    void errorOccurred(const QString &message);

protected:
    void run() override;

private:
    enum class Command { None, Play, Pause, Stop, Next, Previous };

    void sendCommand(Command command);

    std::atomic<Command> pendingCommand_{Command::None};
    std::atomic_bool repeat_{false};
};
