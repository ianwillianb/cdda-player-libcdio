#include "../app/src/main/cpp/AudioImport.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace fs = std::filesystem;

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
    const fs::path root = fs::temp_directory_path()
        / ("cdda-import-test-" + std::to_string(
            std::chrono::steady_clock::now().time_since_epoch().count()));
    const fs::path imported = root / "imported";
    const fs::path output = root / "output";

    try
    {
        fs::create_directories(imported);
        std::array<char, 2352 * 2> sectors{};
        for (std::size_t index = 0; index < sectors.size(); index += 2)
        {
            sectors[index] = static_cast<char>(0x11);
            sectors[index + 1] = static_cast<char>(0x22);
        }
        {
            std::ofstream bin(imported / "disc.bin", std::ios::binary);
            bin.write(sectors.data(), sectors.size());
        }
        {
            std::ofstream cue(imported / "disc.cue");
            cue << "FILE \"disc.bin\" BINARY\n"
                << "  TRACK 01 AUDIO\n"
                << "    INDEX 01 00:00:00\n"
                << "  TRACK 02 AUDIO\n"
                << "    INDEX 01 00:00:01\n";
        }

        const auto tracks = prepareAudio(
            (imported / "disc.cue").string(), imported.string(), output.string());
        require(tracks.size() == 2, "CUE import should produce both audio tracks");

        for (const auto &track : tracks)
        {
            require(fs::file_size(track) == 44 + 2352,
                    "Each generated WAV should contain one CD audio sector");
            std::ifstream wav(track, std::ios::binary);
            std::array<unsigned char, 48> headerAndSample{};
            wav.read(reinterpret_cast<char *>(headerAndSample.data()),
                     headerAndSample.size());
            require(std::string(
                        reinterpret_cast<char *>(headerAndSample.data()), 4) == "RIFF",
                    "Generated audio should have a RIFF/WAV header");
            require(headerAndSample[44] == 0x22 && headerAndSample[45] == 0x11,
                    "CDDA samples should be byte-swapped to little-endian WAV");
        }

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
