cmake_minimum_required(VERSION 3.22.1)
project(nova_cd_player LANGUAGES CXX)

# Keep the JNI bridge and shared CUE/ISO importer in one library loaded by Kotlin.
add_library(audio_import SHARED
    native-lib.cpp
    AudioImport.cpp
)

# AudioImport uses std::filesystem; enable the same language level for Android NDK builds.
target_compile_features(audio_import PRIVATE cxx_std_17)
target_compile_options(audio_import PRIVATE -Wall -Wextra -Wpedantic)
target_link_libraries(audio_import PRIVATE android log)
