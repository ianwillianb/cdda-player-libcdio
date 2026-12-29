#pragma once

#include <QVector>

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

/**
 * @brief Lightweight real-time radix-2 Cooley-Tukey FFT spectrum analyzer.
 *
 * Accepts interleaved PCM samples of any supported sample format, applies a
 * Hann window over the latest 1024 mono frames, and maps FFT magnitudes onto
 * logarithmically spaced bands with smooth attack/decay and peak-hold caps.
 */
class SpectrumAnalyzer final
{
public:
    static constexpr std::size_t FftSize = 1024;
    static constexpr int BandCount = 24;

    enum class SampleFormat { UInt8, Int16, Int32, Float };

    SpectrumAnalyzer()
    {
        for (std::size_t i = 0; i < FftSize; ++i)
        {
            window_[i] = 0.5f * (1.0f - std::cos(
                2.0f * Pi * static_cast<float>(i) / static_cast<float>(FftSize - 1)));
        }
        ring_.fill(0.0f);
        levels_.fill(0.0f);
        peaks_.fill(0.0f);
    }

    /** Resets history and smoothed bar levels (e.g., on stop or track change). */
    void reset()
    {
        ring_.fill(0.0f);
        levels_.fill(0.0f);
        peaks_.fill(0.0f);
        writePos_ = 0;
    }

    /** Appends interleaved PCM bytes, downmixing channels to mono float [-1, 1]. */
    void pushPcm(const char *data, int byteCount, int channels, int sampleRate,
                 SampleFormat format)
    {
        if (!data || byteCount <= 0 || channels <= 0)
        {
            return;
        }
        if (sampleRate > 0)
        {
            sampleRate_ = sampleRate;
        }
        const int bytesPerSample = format == SampleFormat::UInt8 ? 1
                                 : format == SampleFormat::Int16 ? 2
                                                                 : 4;
        const int frameBytes = bytesPerSample * channels;
        const int frames = byteCount / frameBytes;
        for (int f = 0; f < frames; ++f)
        {
            float sum = 0.0f;
            const char *framePtr = data + f * frameBytes;
            for (int c = 0; c < channels; ++c)
            {
                const char *samplePtr = framePtr + c * bytesPerSample;
                float sample = 0.0f;
                switch (format)
                {
                case SampleFormat::UInt8:
                    sample = (static_cast<std::uint8_t>(*samplePtr) - 128.0f) / 128.0f;
                    break;
                case SampleFormat::Int16:
                {
                    std::int16_t s = 0;
                    std::memcpy(&s, samplePtr, sizeof(s));
                    sample = static_cast<float>(s) / 32768.0f;
                    break;
                }
                case SampleFormat::Int32:
                {
                    std::int32_t s = 0;
                    std::memcpy(&s, samplePtr, sizeof(s));
                    sample = static_cast<float>(s) / 2147483648.0f;
                    break;
                }
                case SampleFormat::Float:
                {
                    float s = 0.0f;
                    std::memcpy(&s, samplePtr, sizeof(s));
                    sample = std::clamp(s, -1.0f, 1.0f);
                    break;
                }
                }
                sum += sample;
            }
            ring_[writePos_] = sum / static_cast<float>(channels);
            writePos_ = (writePos_ + 1) % FftSize;
        }
    }

    /**
     * Runs the FFT over the current ring buffer and updates smoothed levels.
     * When [active] is false, bars gently decay toward zero.
     */
    void compute(bool active)
    {
        std::array<float, BandCount> target{};
        if (active)
        {
            std::array<std::complex<float>, FftSize> buf;
            for (std::size_t i = 0; i < FftSize; ++i)
            {
                const std::size_t idx = (writePos_ + i) % FftSize;
                buf[i] = std::complex<float>(ring_[idx] * window_[i], 0.0f);
            }
            fft(buf);

            const double nyquist = static_cast<double>(sampleRate_) * 0.5;
            const double minFreq = 45.0;
            const double maxFreq = std::min(16000.0, nyquist * 0.95);
            const double binWidth = static_cast<double>(sampleRate_) / static_cast<double>(FftSize);
            const double norm = 2.0 / static_cast<double>(FftSize);

            for (int band = 0; band < BandCount; ++band)
            {
                const double t0 = static_cast<double>(band) / BandCount;
                const double t1 = static_cast<double>(band + 1) / BandCount;
                const double f0 = minFreq * std::pow(maxFreq / minFreq, t0);
                const double f1 = minFreq * std::pow(maxFreq / minFreq, t1);
                const int b0 = std::clamp(static_cast<int>(std::floor(f0 / binWidth)),
                                          1, static_cast<int>(FftSize / 2 - 1));
                const int b1 = std::clamp(static_cast<int>(std::ceil(f1 / binWidth)),
                                          b0, static_cast<int>(FftSize / 2 - 1));
                double sumSq = 0.0;
                int count = 0;
                for (int b = b0; b <= b1; ++b)
                {
                    const double mag = std::abs(buf[b]) * norm * 2.0; // Hann gain comp
                    sumSq += mag * mag;
                    ++count;
                }
                const double rms = count > 0 ? std::sqrt(sumSq / count) : 0.0;
                // Gentle tilt lifts highs slightly so musical content looks balanced.
                const double tilt = 1.0 + 1.4 * t0;
                const double db = 20.0 * std::log10(std::max(rms * tilt, 1e-6));
                const double normalized = (db + 58.0) / 52.0;
                target[band] = static_cast<float>(std::clamp(normalized, 0.0, 1.0));
            }
        }

        for (int band = 0; band < BandCount; ++band)
        {
            const float current = levels_[band];
            const float desired = target[band];
            if (desired > current)
            {
                levels_[band] = current + (desired - current) * 0.62f;
            }
            else
            {
                levels_[band] = std::max(0.0f, current - 0.055f);
            }
            if (levels_[band] >= peaks_[band])
            {
                peaks_[band] = levels_[band];
            }
            else
            {
                peaks_[band] = std::max(levels_[band], peaks_[band] - 0.015f);
            }
        }
    }

    QVector<float> levels() const
    {
        return QVector<float>(levels_.cbegin(), levels_.cend());
    }

    QVector<float> peaks() const
    {
        return QVector<float>(peaks_.cbegin(), peaks_.cend());
    }

private:
    static constexpr float Pi = 3.14159265358979323846f;

    static void fft(std::array<std::complex<float>, FftSize> &data)
    {
        // Bit-reversal permutation.
        for (std::size_t i = 1, j = 0; i < FftSize; ++i)
        {
            std::size_t bit = FftSize >> 1;
            for (; j & bit; bit >>= 1)
            {
                j ^= bit;
            }
            j ^= bit;
            if (i < j)
            {
                std::swap(data[i], data[j]);
            }
        }
        // Iterative Cooley-Tukey butterflies.
        for (std::size_t len = 2; len <= FftSize; len <<= 1)
        {
            const float angle = -2.0f * Pi / static_cast<float>(len);
            const std::complex<float> wlen(std::cos(angle), std::sin(angle));
            for (std::size_t i = 0; i < FftSize; i += len)
            {
                std::complex<float> w(1.0f, 0.0f);
                const std::size_t half = len >> 1;
                for (std::size_t j = 0; j < half; ++j)
                {
                    const std::complex<float> u = data[i + j];
                    const std::complex<float> v = data[i + j + half] * w;
                    data[i + j] = u + v;
                    data[i + j + half] = u - v;
                    w *= wlen;
                }
            }
        }
    }

    std::array<float, FftSize> window_{};
    std::array<float, FftSize> ring_{};
    std::array<float, BandCount> levels_{};
    std::array<float, BandCount> peaks_{};
    std::size_t writePos_ = 0;
    int sampleRate_ = 44100;
};
