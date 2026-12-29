#include "../app/src/main/cpp/AudioImport.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace fs = std::filesystem;

/** Fails the test with a diagnostic when an import invariant is not satisfied. */
void require(bool condition, const std::string &message)
{
    if (!condition)
    {
        throw std::runtime_error(message);
    }
}

void putLe32(std::vector<unsigned char> &data, std::size_t offset, std::uint32_t value)
{
    for (int shift = 0; shift < 32; shift += 8)
    {
        data[offset++] = static_cast<unsigned char>((value >> shift) & 0xff);
    }
}

int main()
{
    // Use a unique temporary root so repeated or parallel test runs do not
    // share generated media or extraction outputs.
    const fs::path root = fs::temp_directory_path()
        / ("cdda-import-test-" + std::to_string(
            std::chrono::steady_clock::now().time_since_epoch().count()));
    const fs::path imported = root / "imported";
    const fs::path output = root / "output";

    try
    {
        fs::create_directories(imported);
        const fs::path cueDirectory = imported / "cue";
        const fs::path binDirectory = cueDirectory / "assets";
        fs::create_directories(binDirectory);
        std::array<char, 2352 * 2> sectors{};
        constexpr double pi = 3.14159265358979323846;
        // Create two CDDA sectors of big-endian 44.1 kHz stereo sine samples.
        // Importing this fixture must reverse each sample's byte order for WAV.
        for (std::size_t frame = 0; frame < sectors.size() / 4; ++frame)
        {
            const auto sample = static_cast<std::int16_t>(
                std::lround(12000.0 * std::sin(2.0 * pi * 440.0 * frame / 44100.0)));
            const auto encoded = static_cast<std::uint16_t>(sample);
            for (std::size_t channel = 0; channel < 2; ++channel)
            {
                const std::size_t offset = frame * 4 + channel * 2;
                sectors[offset] = static_cast<char>((encoded >> 8) & 0xff);
                sectors[offset + 1] = static_cast<char>(encoded & 0xff);
            }
        }
        {
            std::ofstream bin(binDirectory / "disc.bin", std::ios::binary);
            bin.write(sectors.data(), sectors.size());
        }
        {
            std::ofstream cue(cueDirectory / "disc.cue");
            // The referenced BIN is nested relative to the CUE, exercising
            // path resolution as well as splitting at INDEX 01 boundaries.
            cue << "FILE \"assets/disc.bin\" BINARY\n"
                << "  TRACK 01 AUDIO\n"
                << "    INDEX 01 00:00:00\n"
                << "  TRACK 02 AUDIO\n"
                << "    INDEX 01 00:00:01\n";
        }

        const auto tracks = prepareAudio(
            (cueDirectory / "disc.cue").string(), imported.string(), output.string());
        require(tracks.size() == 2, "CUE import should produce both audio tracks");

        for (const auto &track : tracks)
        {
            require(fs::file_size(track) == 44 + 2352,
                    "Each generated WAV should contain one CD audio sector");
            std::ifstream wav(track, std::ios::binary);
            std::array<unsigned char, 44> header{};
            wav.read(reinterpret_cast<char *>(header.data()), header.size());
            require(std::string(reinterpret_cast<char *>(header.data()), 4) == "RIFF",
                    "Generated audio should have a RIFF/WAV header");
            std::array<unsigned char, 2352> pcm{};
            wav.read(reinterpret_cast<char *>(pcm.data()), pcm.size());
            const std::size_t firstFrame = track == tracks.front() ? 0 : sectors.size() / 8;
            for (std::size_t frame = 0; frame < 588; ++frame)
            {
                const auto expected = static_cast<std::int16_t>(std::lround(
                    12000.0 * std::sin(2.0 * pi * 440.0 * (firstFrame + frame) / 44100.0)));
                for (std::size_t channel = 0; channel < 2; ++channel)
                {
                    const std::size_t offset = frame * 4 + channel * 2;
                    const auto encoded = static_cast<std::uint16_t>(
                        pcm[offset] | (static_cast<unsigned int>(pcm[offset + 1]) << 8));
                    const auto sample = static_cast<std::int16_t>(encoded);
                    require(sample == expected,
                            "CUE/BIN audio must decode to undistorted little-endian PCM");
                }
            }
        }

        // Construct the smallest ISO9660 tree containing one WAV file so the
        // test covers descriptor parsing, directory traversal, and extraction.
        std::vector<unsigned char> isoImage(22 * 2048);
        const std::size_t descriptor = 16 * 2048;
        isoImage[descriptor] = 1;
        std::copy_n("CD001", 5, isoImage.begin() + descriptor + 1);
        isoImage[descriptor + 6] = 1;

        const std::size_t rootRecord = descriptor + 156;
        isoImage[rootRecord] = 34;
        putLe32(isoImage, rootRecord + 2, 20);
        putLe32(isoImage, rootRecord + 10, 2048);
        isoImage[rootRecord + 25] = 2;
        isoImage[rootRecord + 32] = 1;
        isoImage[rootRecord + 33] = 0;

        const std::string isoName = "song.WAV;1";
        const std::size_t fileRecord = 20 * 2048;
        isoImage[fileRecord] = 44;
        putLe32(isoImage, fileRecord + 2, 21);
        putLe32(isoImage, fileRecord + 10, 4);
        isoImage[fileRecord + 32] = static_cast<unsigned char>(isoName.size());
        std::copy(isoName.begin(), isoName.end(), isoImage.begin() + fileRecord + 33);
        std::copy_n("WAVE", 4, isoImage.begin() + 21 * 2048);

        const fs::path isoPath = imported / "music.iso";
        {
            std::ofstream iso(isoPath, std::ios::binary);
            iso.write(reinterpret_cast<const char *>(isoImage.data()), isoImage.size());
        }
        const auto extracted = prepareAudio(
            isoPath.string(), imported.string(), (root / "iso-output").string());
        require(extracted.size() == 1, "ISO import should find its audio file");
        std::ifstream extractedAudio(extracted.front(), std::ios::binary);
        std::array<char, 4> audioBytes{};
        extractedAudio.read(audioBytes.data(), audioBytes.size());
        require(std::string(audioBytes.data(), audioBytes.size()) == "WAVE",
                "ISO import should extract the audio file contents");
    }
    catch (const std::exception &error)
    {
        std::error_code ignored;
        fs::remove_all(root, ignored);
        std::cerr << error.what() << '\n';
        return 1;
    }

    std::error_code ignored;
    fs::remove_all(root, ignored);
    return 0;
}
