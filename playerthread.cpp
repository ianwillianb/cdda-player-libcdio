#include "playerthread.h"
#include "fftspectrum.h"

#include <cdio/cdio.h>
#include <cdio/audio.h>
#include <cdio/track.h>
#include <ao/ao.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <thread>
#include <vector>

namespace
{
constexpr int AudioSectorBytes = 2352;
constexpr int SectorsPerSecond = 75;
constexpr double Pi = 3.14159265358979323846;

enum class PlaybackState { Playing, Paused, Stopped };

/**
 * Direct Form II Transposed peaking biquad. z1/z2 hold independent delay
 * samples for the left and right channel so stereo history never mixes.
 */
struct Biquad
{
    double b0 = 1.0;
    double b1 = 0.0;
    double b2 = 0.0;
    double a1 = 0.0;
    double a2 = 0.0;
    std::array<double, 2> z1{};
    std::array<double, 2> z2{};

    void configure(double frequency, double gainDb)
    {
        constexpr double sampleRate = 44100.0;
        constexpr double q = 1.0;
        const double amplitude = std::pow(10.0, gainDb / 40.0);
        const double omega = 2.0 * Pi * frequency / sampleRate;
        const double cosine = std::cos(omega);
        const double alpha = std::sin(omega) / (2.0 * q);
        // RBJ peaking-EQ coefficients, normalized by a0 for the sample loop.
        const double a0 = 1.0 + alpha / amplitude;
        b0 = (1.0 + alpha * amplitude) / a0;
        b1 = (-2.0 * cosine) / a0;
        b2 = (1.0 - alpha * amplitude) / a0;
        a1 = (-2.0 * cosine) / a0;
        a2 = (1.0 - alpha / amplitude) / a0;
        z1.fill(0.0);
        z2.fill(0.0);
    }

    double process(double input, std::size_t channel)
    {
        const double output = b0 * input + z1[channel];
        z1[channel] = b1 * input - a1 * output + z2[channel];
        z2[channel] = b2 * input - a2 * output;
        return output;
    }
};

std::array<double, 3> presetGains(int preset)
{
    // The bands correspond to the same bass, midrange, and treble controls
    // exposed by the file/radio FFmpeg presets in MainWindow.
    switch (preset)
    {
    case 1: return {6.0, 0.0, 0.0};
    case 2: return {3.0, 1.0, -2.0};
    case 3: return {-1.0, 4.0, 1.0};
    case 4: return {-1.0, 2.0, 4.0};
    default: return {0.0, 0.0, 0.0};
    }
}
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

void PlayerThread::setVolume(int percent)
{
    volumePercent_.store(std::clamp(percent, 0, 100));
}

void PlayerThread::setEqualizerPreset(int preset)
{
    equalizerPreset_.store(std::clamp(preset, 0, 4));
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
    std::array<Biquad, 3> equalizer;
    SpectrumAnalyzer spectrum;
    int configuredPreset = -1;

    emit statusChanged("Playing");
    while (!isInterruptionRequested())
    {
        // Commands are sampled between sector reads so UI calls never block on
        // the drive or audio device; state changes take effect at sector edges.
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
        const int volume = volumePercent_.load();
        const int preset = equalizerPreset_.load();
        if (preset != configuredPreset)
        {
            const auto gains = presetGains(preset);
            constexpr std::array<double, 3> frequencies{120.0, 1500.0, 8000.0};
            for (std::size_t band = 0; band < equalizer.size(); ++band)
            {
                equalizer[band].configure(frequencies[band], gains[band]);
            }
            configuredPreset = preset;
        }
        if (volume < 100 || preset != 0)
        {
            // CDDA is interleaved signed 16-bit stereo PCM. Keep the biquad's
            // two histories separate while applying gain/filtering in place.
            for (std::size_t offset = 0, frame = 0; offset < AudioSectorBytes;
                 offset += sizeof(std::int16_t), ++frame)
            {
                std::int16_t sample = 0;
                std::memcpy(&sample, buffer + offset, sizeof(sample));
                double processed = static_cast<double>(sample) * volume / 100.0;
                if (preset != 0)
                {
                    processed = equalizer[0].process(processed, frame % 2);
                    processed = equalizer[1].process(processed, frame % 2);
                    processed = equalizer[2].process(processed, frame % 2);
                }
                sample = static_cast<std::int16_t>(
                    std::clamp(processed, -32768.0, 32767.0));
                std::memcpy(buffer + offset, &sample, sizeof(sample));
            }
        }
        if (!ao_play(device, reinterpret_cast<char *>(buffer), AudioSectorBytes))
        {
            emit errorOccurred("Audio output stopped unexpectedly.");
            break;
        }

        spectrum.pushPcm(reinterpret_cast<const char *>(buffer), AudioSectorBytes,
                         2, 44100, SpectrumAnalyzer::SampleFormat::Int16);
        if ((position - starts[index]) % 3 == 0)
        {
            spectrum.compute(true);
            emit spectrumChanged(spectrum.levels(), spectrum.peaks());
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
