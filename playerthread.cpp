#include "playerthread.h"

#include <cdio/cdio.h>
#include <cdio/audio.h>
#include <cdio/track.h>
#include <ao/ao.h>

#include <chrono>
#include <cstdint>
#include <thread>
#include <vector>

namespace
{
constexpr int AudioSectorBytes = 2352;
constexpr int SectorsPerSecond = 75;

enum class PlaybackState { Playing, Paused, Stopped };
}

PlayerThread::PlayerThread(QObject *parent)
    : QThread(parent)
{
}

void PlayerThread::sendCommand(Command command)
{
    pendingCommand_.store(command);
}

void PlayerThread::play()
{
    sendCommand(Command::Play);
}

void PlayerThread::pause()
{
    sendCommand(Command::Pause);
}

void PlayerThread::stop()
{
    sendCommand(Command::Stop);
}

void PlayerThread::nextTrack()
{
    sendCommand(Command::Next);
}

void PlayerThread::previousTrack()
{
    sendCommand(Command::Previous);
}

void PlayerThread::setRepeat(bool enabled)
{
    repeat_.store(enabled);
}

void PlayerThread::run()
{
    CdIo_t *cdio = cdio_open(nullptr, DRIVER_DEVICE);
    if (cdio == nullptr)
    {
        emit errorOccurred("Could not open a CD drive.");
        return;
    }

    const track_t firstTrack = cdio_get_first_track_num(cdio);
    const unsigned int trackCount = cdio_get_num_tracks(cdio);
    if (firstTrack == CDIO_INVALID_TRACK || trackCount == 0)
    {
        emit errorOccurred("No audio CD is available in the drive.");
        cdio_destroy(cdio);
        return;
    }

    std::vector<track_t> tracks;
    tracks.reserve(trackCount);
    for (unsigned int i = 0; i < trackCount; ++i)
    {
        tracks.push_back(static_cast<track_t>(firstTrack + i));
    }

    ao_initialize();
    const int driver = ao_default_driver_id();
    ao_sample_format format{};
    format.bits = 16;
    format.channels = 2;
    format.rate = 44100;
    format.byte_format = AO_FMT_NATIVE;
    ao_device *device = ao_open_live(driver, &format, nullptr);
    if (device == nullptr)
    {
        emit errorOccurred("Could not open the system audio output.");
        ao_shutdown();
        cdio_destroy(cdio);
        return;
    }

    std::vector<lsn_t> starts;
    std::vector<lsn_t> ends;
    starts.reserve(tracks.size());
    ends.reserve(tracks.size());
    for (track_t track : tracks)
    {
        starts.push_back(cdio_get_track_lsn(cdio, track));
        ends.push_back(cdio_get_track_last_lsn(cdio, track));
    }

    std::size_t index = 0;
    lsn_t position = starts[index];
    PlaybackState state = PlaybackState::Playing;
    bool trackAnnounced = false;
    std::uint8_t buffer[AudioSectorBytes];

    emit statusChanged("Playing");
    while (!isInterruptionRequested())
    {
        const Command command = pendingCommand_.exchange(Command::None);
        switch (command)
        {
        case Command::Play:
            state = PlaybackState::Playing;
            emit statusChanged("Playing");
            break;
        case Command::Pause:
            state = state == PlaybackState::Paused
                        ? PlaybackState::Playing
                        : PlaybackState::Paused;
            emit statusChanged(state == PlaybackState::Paused ? "Paused" : "Playing");
            break;
        case Command::Stop:
            state = PlaybackState::Stopped;
            index = 0;
            position = starts[index];
            trackAnnounced = false;
            emit statusChanged("Stopped");
            break;
        case Command::Next:
            index = (index + 1) % tracks.size();
            position = starts[index];
            state = PlaybackState::Playing;
            trackAnnounced = false;
            emit statusChanged("Playing");
            break;
        case Command::Previous:
            index = index == 0 ? tracks.size() - 1 : index - 1;
            position = starts[index];
            state = PlaybackState::Playing;
            trackAnnounced = false;
            emit statusChanged("Playing");
            break;
        case Command::None:
            break;
        }

        if (state != PlaybackState::Playing)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
            continue;
        }

        if (!trackAnnounced)
        {
            const int length = static_cast<int>(
                (ends[index] - starts[index] + 1) / SectorsPerSecond);
            emit playbackInfoChanged(tracks[index], 0, length, "Playing");
            trackAnnounced = true;
        }

        if (position > ends[index])
        {
            if (index + 1 < tracks.size())
            {
                ++index;
                position = starts[index];
                trackAnnounced = false;
                continue;
            }
            if (repeat_.load())
            {
                index = 0;
                position = starts[index];
                trackAnnounced = false;
                continue;
            }

            state = PlaybackState::Stopped;
            index = 0;
            position = starts[index];
            trackAnnounced = false;
            emit statusChanged("Disc finished");
            continue;
        }

        if (cdio_read_audio_sector(cdio, buffer, position) != DRIVER_OP_SUCCESS)
        {
            emit errorOccurred(QString("Could not read audio sector %1.").arg(position));
            break;
        }
        if (!ao_play(device, reinterpret_cast<char *>(buffer), AudioSectorBytes))
        {
            emit errorOccurred("Audio output stopped unexpectedly.");
            break;
        }

        ++position;
        if ((position - starts[index]) % SectorsPerSecond == 0)
        {
            const int elapsed = static_cast<int>(
                (position - starts[index]) / SectorsPerSecond);
            const int total = static_cast<int>(
                (ends[index] - starts[index] + 1) / SectorsPerSecond);
            emit playbackInfoChanged(tracks[index], elapsed, total, "Playing");
        }
    }

    ao_close(device);
    ao_shutdown();
    cdio_destroy(cdio);
}
