cmake_minimum_required(VERSION 3.16)
project(cdda_player LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

find_package(Qt6 REQUIRED COMPONENTS Widgets)
find_package(PkgConfig REQUIRED)
pkg_check_modules(CDIO REQUIRED IMPORTED_TARGET libcdio)
pkg_check_modules(AO REQUIRED IMPORTED_TARGET ao)

add_executable(cdda-player
    main.cpp
    mainwindow.cpp
    mainwindow.h
    playerthread.cpp
    playerthread.h
)

target_link_libraries(cdda-player PRIVATE
    Qt6::Widgets
    PkgConfig::CDIO
    PkgConfig::AO
)

include(CTest)
if(BUILD_TESTING)
    add_executable(audio-import-test
        android/app/src/main/cpp/AudioImport.cpp
        android/tests/AudioImportTest.cpp
    )
    add_test(NAME audio-import-core COMMAND audio-import-test)
endif()
