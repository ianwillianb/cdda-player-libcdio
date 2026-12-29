# NOVA CD Player

A Qt 6 Linux desktop CD player with an original late-90s/early-2000s hi-fi
front panel, plus an Android NDK app. Both versions offer ten selectable
themes, WAV/MP3/FLAC playback, CUE/BIN CDDA imports, ISO9660 audio extraction,
track metadata, and Internet Radio browsing by country and city. The Linux
version also retains physical CD playback. An ISO is not a raw CDDA image; use
a CUE/BIN pair for audio CD images.

## Build

On Debian or Ubuntu, install the development dependencies:

```sh
sudo apt install build-essential cmake pkg-config qt6-base-dev qt6-multimedia-dev libcdio-dev libao-dev ffmpeg
```

Then configure and build:

```sh
cmake -S . -B build
cmake --build build
```

Run `./build/cdda-player` to open the local audio library. Use the source button
to switch between local files, Internet Radio, and physical CD playback.
Local playback includes seeking, volume, repeat, shuffle, and equalizer presets
for files, radio, and physical CDs; theme, volume, shuffle, and equalizer
preferences are saved between launches. Open a CUE sheet or select its matching
BIN file to import the split audio tracks; the CUE-referenced BIN can be in a
relative subfolder.
Radio Browser provides the station directory without requiring a user-owned
database or API key, and the Linux client retries alternate directory hosts if
one is unavailable.

## Build Android APK

Install Android Studio or the Android command-line SDK with platform 35,
NDK `27.2.12479018`, CMake `3.22.1`, and Gradle 8.9. Then run:

```sh
gradle --no-daemon -p android :app:assembleRelease
```

The APK is written to
`android/app/build/outputs/apk/release/app-release.apk`. It is signed with the
debug key for sideload testing, not Play Store publication. In the app, choose
WAV/MP3/FLAC files, an ISO image containing audio files, or select a CUE sheet
and its referenced BIN file together. Embedded title, artist, and album tags
are shown when available. Android system-bar insets keep controls above the
status and navigation bars.

## GitHub releases

Pushing a tag such as `v1.0.0` starts `.github/workflows/release.yml`. It builds
the Linux executable and Android APK, then attaches both to a GitHub Release.
The workflow also supports manual builds from the Actions tab; manual runs
upload artifacts without creating a release.
