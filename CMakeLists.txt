cmake_minimum_required(VERSION 3.16)
project(cdda_player LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

find_package(Qt6 REQUIRED COMPONENTS Widgets Multimedia Network)
find_package(PkgConfig REQUIRED)
pkg_check_modules(CDIO REQUIRED IMPORTED_TARGET libcdio)
pkg_check_modules(AO REQUIRED IMPORTED_TARGET ao)
find_program(FFMPEG_EXECUTABLE NAMES ffmpeg)
if(NOT FFMPEG_EXECUTABLE)
    message(FATAL_ERROR "FFmpeg is required for Linux equalizer presets.")
endif()

add_executable(cdda-player
    main.cpp
    mainwindow.cpp
    mainwindow.h
    playerthread.cpp
    playerthread.h
    resources.qrc
    android/app/src/main/cpp/AudioImport.cpp
)

target_link_libraries(cdda-player PRIVATE
    Qt6::Widgets
    Qt6::Multimedia
    Qt6::Network
    PkgConfig::CDIO
    PkgConfig::AO
)
target_compile_definitions(cdda-player PRIVATE
    FFMPEG_EXECUTABLE="${FFMPEG_EXECUTABLE}"
)

include(CTest)
if(BUILD_TESTING)
    add_executable(audio-import-test
        android/app/src/main/cpp/AudioImport.cpp
        android/tests/AudioImportTest.cpp
    )
    add_test(NAME audio-import-core COMMAND audio-import-test)
endif()
