cmake_minimum_required(VERSION 3.22.1)
project(nova_cd_player LANGUAGES CXX)

add_library(audio_import SHARED
    native-lib.cpp
    AudioImport.cpp
)

target_compile_features(audio_import PRIVATE cxx_std_17)
target_compile_options(audio_import PRIVATE -Wall -Wextra -Wpedantic)
target_link_libraries(audio_import PRIVATE android log)
