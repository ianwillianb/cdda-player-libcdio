#include "AudioImport.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <limits>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace
{
namespace fs = std::filesystem;
// CDDA sectors contain 588 stereo frames: 2352 bytes at 44.1 kHz, 16-bit PCM.
constexpr std::uint32_t SectorBytes = 2352;
constexpr std::uint32_t CdFramesPerSecond = 75;
constexpr std::uint32_t IsoSectorBytes = 2048;

/** A CUE track's backing file, INDEX 01 start, audio/data classification, and byte order. */
struct CueTrack
{
    fs::path source;
    int startFrame = 0;
    bool audio = false;
    bool bigEndian = false;
};

std::string lowerExtension(const fs::path &path)
{
    std::string extension = path.extension().string();
    std::transform(extension.begin(), extension.end(), extension.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return extension;
}

bool isAudioFile(const fs::path &path)
{
    const std::string extension = lowerExtension(path);
    return extension == ".wav" || extension == ".mp3" || extension == ".flac";
}

std::uint32_t readLe32(const unsigned char *data)
{
    return static_cast<std::uint32_t>(data[0])
         | (static_cast<std::uint32_t>(data[1]) << 8)
         | (static_cast<std::uint32_t>(data[2]) << 16)
         | (static_cast<std::uint32_t>(data[3]) << 24);
}

void writeLe16(std::ostream &output, std::uint16_t value)
{
    output.put(static_cast<char>(value & 0xff));
    output.put(static_cast<char>((value >> 8) & 0xff));
}

void writeLe32(std::ostream &output, std::uint32_t value)
{
    for (int shift = 0; shift < 32; shift += 8)
    {
        output.put(static_cast<char>((value >> shift) & 0xff));
    }
}

void writeWavHeader(std::ostream &output, std::uint32_t dataSize)
{
    output.write("RIFF", 4);
    writeLe32(output, dataSize + 36);
    output.write("WAVEfmt ", 8);
    writeLe32(output, 16);
    writeLe16(output, 1);
    writeLe16(output, 2);
    writeLe32(output, 44100);
    writeLe32(output, 44100 * 4);
    writeLe16(output, 4);
    writeLe16(output, 16);
    output.write("data", 4);
    writeLe32(output, dataSize);
}

int parseCueTime(const std::string &value)
{
    int minutes = 0;
    int seconds = 0;
    int frames = 0;
    if (std::sscanf(value.c_str(), "%d:%d:%d", &minutes, &seconds, &frames) != 3
        || minutes < 0
        || seconds < 0
        || seconds >= 60
        || frames < 0
        || frames >= static_cast<int>(CdFramesPerSecond))
    {
        throw std::runtime_error("The CUE sheet contains an invalid INDEX 01 time.");
    }
    // CUE time is MM:SS:FF, where FF counts 1/75-second CD frames.
    return (minutes * 60 + seconds) * static_cast<int>(CdFramesPerSecond) + frames;
}

/**
 * Parses track boundaries while resolving FILE references relative to the CUE.
 * The import-directory fallback supports Android's flattened multi-file import.
 */
std::vector<CueTrack> readCue(const fs::path &cuePath, const fs::path &importDir)
{
    std::ifstream cue(cuePath);
    if (!cue)
    {
        throw std::runtime_error("Could not open the CUE sheet.");
    }

    std::vector<CueTrack> tracks;
    fs::path source;
    bool currentTrackIsAudio = false;
    bool currentFileIsBigEndian = false;
    std::string line;
    while (std::getline(cue, line))
    {
        while (!line.empty() && line.back() == '\r')
        {
            line.pop_back();
        }
        const auto first = line.find_first_not_of(" \t");
        if (first == std::string::npos)
        {
            continue;
        }
        line.erase(0, first);
        std::string keyword;
        std::string value;
        const auto split = line.find_first_of(" \t");
        keyword = line.substr(0, split);
        std::transform(keyword.begin(), keyword.end(), keyword.begin(),
                       [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
        if (split != std::string::npos)
        {
            const auto valueStart = line.find_first_not_of(" \t", split);
            if (valueStart != std::string::npos)
            {
                value = line.substr(valueStart);
            }
        }

        if (keyword == "FILE")
        {
            const auto quoteStart = value.find('"');
            const auto quoteEnd = quoteStart == std::string::npos
                                      ? std::string::npos
                                      : value.find('"', quoteStart + 1);
            std::string filename;
            std::string fileType;
            if (quoteStart != std::string::npos && quoteEnd != std::string::npos)
            {
                filename = value.substr(quoteStart + 1, quoteEnd - quoteStart - 1);
                const auto typeStart = value.find_first_not_of(" \t", quoteEnd + 1);
                if (typeStart != std::string::npos)
                {
                    const auto typeEnd = value.find_first_of(" \t", typeStart);
                    fileType = value.substr(typeStart, typeEnd - typeStart);
                }
            }
            else
            {
                const auto nameEnd = value.find_first_of(" \t");
                filename = value.substr(0, nameEnd);
                if (nameEnd != std::string::npos)
                {
                    const auto typeStart = value.find_first_not_of(" \t", nameEnd);
                    if (typeStart != std::string::npos)
                    {
                        const auto typeEnd = value.find_first_of(" \t", typeStart);
                        fileType = value.substr(typeStart, typeEnd - typeStart);
                    }
                }
            }
            std::transform(fileType.begin(), fileType.end(), fileType.begin(),
                           [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
            // Standard CUE BINARY images store little-endian PCM matching WAV;
            // only MOTOROLA images store big-endian 16-bit samples.
            currentFileIsBigEndian = fileType == "MOTOROLA";
            std::replace(filename.begin(), filename.end(), '\\', '/');
            const fs::path cueReference(filename);
            const fs::path cueDirectory =
                cuePath.has_parent_path() ? cuePath.parent_path() : importDir;
            // Prefer the CUE sheet's own folder to preserve referenced subfolders;
            // fall back to the import root for files flattened by the Android picker.
            source = cueReference.is_absolute()
                         ? cueReference
                         : cueDirectory / cueReference;
            if (!fs::is_regular_file(source))
            {
                source = importDir / cueReference.filename();
            }
        }
        else if (keyword == "TRACK")
        {
            std::string mode = value;
            std::transform(mode.begin(), mode.end(), mode.begin(),
                           [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
            currentTrackIsAudio = mode.find("AUDIO") != std::string::npos;
            tracks.push_back({source, 0, currentTrackIsAudio, currentFileIsBigEndian});
        }
        else if (keyword == "INDEX"
                 && value.rfind("01", 0) == 0
                 && (value.size() == 2 || value[2] == ' ' || value[2] == '\t')
                 && !tracks.empty())
        {
            const auto timeStart = value.find_first_not_of(" \t", 2);
            if (timeStart != std::string::npos)
            {
                tracks.back().startFrame = parseCueTime(value.substr(timeStart));
            }
        }
    }

    if (tracks.empty())
    {
        throw std::runtime_error("The CUE sheet does not contain any tracks.");
    }
    for (const CueTrack &track : tracks)
    {
        if (track.audio && !fs::is_regular_file(track.source))
        {
            throw std::runtime_error(
                "Select the CUE sheet and its referenced BIN file together.");
        }
    }
    return tracks;
}

std::vector<std::string> extractCue(
    const fs::path &cuePath, const fs::path &importDir, const fs::path &outputDir)
{
    const auto cueTracks = readCue(cuePath, importDir);
    std::vector<std::string> outputs;
    int outputTrack = 1;
    for (std::size_t index = 0; index < cueTracks.size(); ++index)
    {
        const CueTrack &track = cueTracks[index];
        if (!track.audio)
        {
            continue;
        }

        int endFrame = static_cast<int>(fs::file_size(track.source) / SectorBytes);
        // A track ends where the next track in the same backing image begins.
        // If no later INDEX 01 exists for that file, it extends to end-of-file.
        for (std::size_t next = index + 1; next < cueTracks.size(); ++next)
        {
            if (cueTracks[next].source == track.source)
            {
                endFrame = cueTracks[next].startFrame;
                break;
            }
        }
        const int frameCount = endFrame - track.startFrame;
        if (frameCount <= 0)
        {
            throw std::runtime_error("The CUE sheet has an empty or invalid audio track.");
        }

        const std::uint64_t dataSize64 =
            static_cast<std::uint64_t>(frameCount) * SectorBytes;
        if (dataSize64 > std::numeric_limits<std::uint32_t>::max())
        {
            throw std::runtime_error("A CUE track is too large for a WAV container.");
        }
        const std::uint32_t dataSize = static_cast<std::uint32_t>(dataSize64);

        std::ifstream input(track.source, std::ios::binary);
        if (!input)
        {
            throw std::runtime_error("Could not read a BIN file referenced by the CUE sheet.");
        }
        input.seekg(static_cast<std::streamoff>(track.startFrame) * SectorBytes);
        const fs::path wavPath =
            outputDir / ("cdda-track-" + std::to_string(outputTrack++) + ".wav");
        std::ofstream output(wavPath, std::ios::binary);
        if (!output)
        {
            throw std::runtime_error("Could not create a WAV track in app storage.");
        }
        writeWavHeader(output, dataSize);

        std::array<char, 64 * 1024> buffer{};
        std::uint32_t remaining = dataSize;
        while (remaining > 0)
        {
            const auto chunk = static_cast<std::streamsize>(
                std::min<std::uint32_t>(remaining, buffer.size()));
            input.read(buffer.data(), chunk);
            if (input.gcount() != chunk)
            {
                throw std::runtime_error("The BIN image ended before a CUE track finished.");
            }
            // Only MOTOROLA CUE images store big-endian 16-bit samples;
            // BINARY images are already little-endian PCM as required by WAV.
            if (track.bigEndian)
            {
                for (std::streamsize byte = 0; byte + 1 < chunk; byte += 2)
                {
                    std::swap(buffer[static_cast<std::size_t>(byte)],
                              buffer[static_cast<std::size_t>(byte + 1)]);
                }
            }
            output.write(buffer.data(), chunk);
            remaining -= static_cast<std::uint32_t>(chunk);
        }
        outputs.push_back(wavPath.string());
    }

    if (outputs.empty())
    {
        throw std::runtime_error("The CUE sheet has no audio tracks.");
    }
    return outputs;
}

struct IsoEntry
{
    std::uint32_t extent;
    std::uint32_t size;
    bool directory;
    std::string name;
};

std::vector<IsoEntry> readIsoDirectory(
    std::ifstream &iso, std::uint32_t extent, std::uint32_t byteSize)
{
    if (byteSize > 64 * 1024 * 1024)
    {
        throw std::runtime_error("The ISO contains an unreasonably large directory.");
    }
    std::vector<unsigned char> contents(byteSize);
    iso.seekg(static_cast<std::streamoff>(extent) * IsoSectorBytes);
    iso.read(reinterpret_cast<char *>(contents.data()), byteSize);
    if (static_cast<std::uint32_t>(iso.gcount()) != byteSize)
    {
        throw std::runtime_error("The ISO image contains a truncated directory.");
    }

    std::vector<IsoEntry> entries;
    std::size_t offset = 0;
    while (offset < contents.size())
    {
        const unsigned int recordLength = contents[offset];
        if (recordLength == 0)
        {
            // ISO9660 directory records never cross a logical sector boundary;
            // a zero length marks the remaining bytes in this sector as padding.
            offset = ((offset / IsoSectorBytes) + 1) * IsoSectorBytes;
            continue;
        }
        if (recordLength < 34 || offset + recordLength > contents.size())
        {
            throw std::runtime_error("The ISO image contains an invalid directory entry.");
        }

        const unsigned int nameLength = contents[offset + 32];
        if (33 + nameLength <= recordLength && nameLength > 0
            && contents[offset + 33] != 0 && contents[offset + 33] != 1)
        {
            std::string name(
                reinterpret_cast<const char *>(contents.data() + offset + 33),
                nameLength);
            const auto version = name.find(';');
            if (version != std::string::npos)
            {
                name.erase(version);
            }
            entries.push_back({
                readLe32(contents.data() + offset + 2),
                readLe32(contents.data() + offset + 10),
                (contents[offset + 25] & 0x02) != 0,
                name});
        }
        offset += recordLength;
    }
    return entries;
}

std::string safeFilename(std::string name)
{
    // Keep extracted names portable and prevent path separators from escaping
    // the chosen output directory.
    for (char &character : name)
    {
        const auto byte = static_cast<unsigned char>(character);
        if (!std::isalnum(byte) && character != '.' && character != '-' && character != '_')
        {
            character = '_';
        }
    }
    return name.empty() ? "track" : name;
}

void extractIsoDirectory(
    std::ifstream &iso,
    std::uint32_t extent,
    std::uint32_t size,
    int depth,
    std::set<std::uint32_t> &visited,
    const fs::path &outputDir,
    std::vector<std::string> &outputs)
{
    // Directory cycles are malformed ISO input; the depth cap also bounds work
    // for unusually deep but otherwise valid directory trees.
    if (depth > 8 || !visited.insert(extent).second)
    {
        return;
    }
    for (const IsoEntry &entry : readIsoDirectory(iso, extent, size))
    {
        if (entry.directory)
        {
            extractIsoDirectory(
                iso, entry.extent, entry.size, depth + 1, visited, outputDir, outputs);
        }
        else if (isAudioFile(fs::path(entry.name)))
        {
            const fs::path destination =
                outputDir / (std::to_string(outputs.size() + 1) + "-" + safeFilename(entry.name));
            std::ofstream output(destination, std::ios::binary);
            if (!output)
            {
                throw std::runtime_error("Could not extract an audio file from the ISO image.");
            }
            iso.clear();
            iso.seekg(static_cast<std::streamoff>(entry.extent) * IsoSectorBytes);
            std::array<char, 64 * 1024> buffer{};
            std::uint32_t remaining = entry.size;
            while (remaining > 0)
            {
                const auto chunk = static_cast<std::streamsize>(
                    std::min<std::uint32_t>(remaining, buffer.size()));
                iso.read(buffer.data(), chunk);
                if (iso.gcount() != chunk)
                {
                    throw std::runtime_error("The ISO image contains a truncated audio file.");
                }
                output.write(buffer.data(), chunk);
                remaining -= static_cast<std::uint32_t>(chunk);
            }
            outputs.push_back(destination.string());
        }
    }
}

std::vector<std::string> extractIso(const fs::path &isoPath, const fs::path &outputDir)
{
    std::ifstream iso(isoPath, std::ios::binary);
    if (!iso)
    {
        throw std::runtime_error("Could not open the ISO image.");
    }
    std::array<unsigned char, IsoSectorBytes> descriptor{};
    // ISO9660 places the primary volume descriptor at logical sector 16.
    iso.seekg(static_cast<std::streamoff>(16) * IsoSectorBytes);
    iso.read(reinterpret_cast<char *>(descriptor.data()), descriptor.size());
    if (iso.gcount() != static_cast<std::streamsize>(descriptor.size())
        || descriptor[0] != 1
        || std::string(reinterpret_cast<const char *>(descriptor.data() + 1), 5) != "CD001")
    {
        throw std::runtime_error("The ISO is not a supported ISO9660 data-disc image.");
    }

    const unsigned char *root = descriptor.data() + 156;
    if (root[0] < 34)
    {
        throw std::runtime_error("The ISO image has an invalid root directory.");
    }
    const std::uint32_t rootExtent = readLe32(root + 2);
    const std::uint32_t rootSize = readLe32(root + 10);
    std::set<std::uint32_t> visited;
    std::vector<std::string> outputs;
    extractIsoDirectory(iso, rootExtent, rootSize, 0, visited, outputDir, outputs);
    if (outputs.empty())
    {
        throw std::runtime_error("No WAV, MP3, or FLAC files were found in the ISO.");
    }
    return outputs;
}
}

std::vector<std::string> prepareAudio(
    const std::string &selectedPath,
    const std::string &importDirectory,
    const std::string &outputDirectory)
{
    const fs::path input(selectedPath);
    const fs::path outputDir(outputDirectory);
    fs::create_directories(outputDir);

    const std::string extension = lowerExtension(input);
    // Dispatch by container type while keeping ordinary compressed audio
    // untouched; only image formats need extraction before playback.
    if (extension == ".cue")
    {
        return extractCue(input, fs::path(importDirectory), outputDir);
    }
    if (extension == ".iso")
    {
        return extractIso(input, outputDir);
    }
    if (isAudioFile(input))
    {
        return {input.string()};
    }
    throw std::runtime_error("Choose WAV, MP3, FLAC, CUE, or ISO files.");
}
