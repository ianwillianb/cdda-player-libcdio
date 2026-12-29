# NOVA CD Player

A Qt 6 Linux desktop CD player with a vintage component-player front panel,
plus an Android NDK app. Android uses the device media decoders for WAV, MP3,
and FLAC files; CUE/BIN imports convert CDDA tracks to WAV, and ISO imports
extract supported audio files from ISO9660 data discs. An ISO is not a raw
CDDA image; use a CUE/BIN pair for audio CD images.

## Build

On Debian or Ubuntu, install the development dependencies:

```sh
sudo apt install build-essential cmake pkg-config qt6-base-dev libcdio-dev libao-dev
```

Then configure and build:

```sh
cmake -S . -B build
cmake --build build
```

Run `./build/cdda-player` with an audio CD in the drive. The desktop app
provides play/pause, stop, previous/next track, and repeat-all controls.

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
are shown when available. The Internet Radio view uses Radio Browser to choose
a country and city; previous/next skip through stations returned for that city.
Android system-bar insets keep the controls above the status and navigation bars.

## GitHub releases

Pushing a tag such as `v1.0.0` starts `.github/workflows/release.yml`. It builds
the Linux executable and Android APK, then attaches both to a GitHub Release.
The workflow also supports manual builds from the Actions tab; manual runs
upload artifacts without creating a release.
