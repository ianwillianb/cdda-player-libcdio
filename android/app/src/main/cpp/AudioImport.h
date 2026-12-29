#pragma once

#include <string>
#include <vector>

/**
 * @brief Prepares a selected audio source for playback and returns playable paths.
 *
 * Supported audio files are returned directly. CUE sheets are split into WAV
 * tracks, and supported ISO9660 images have their WAV, MP3, and FLAC files
 * extracted. Generated files are placed in outputDirectory.
 *
 * @param selectedPath Selected audio file, CUE sheet, or ISO image.
 * @param importDirectory Directory containing selected/imported files; used as
 *                        a fallback for flattened imports with relative CUE paths.
 * @param outputDirectory Destination for extracted WAV tracks or ISO audio files.
 * @return Paths to files that can be added to the playback playlist.
 * @throws std::runtime_error If the selected container is invalid, unreadable,
 *                            or has no supported audio tracks.
 */
std::vector<std::string> prepareAudio(
    const std::string &selectedPath,
    const std::string &importDirectory,
    const std::string &outputDirectory);
