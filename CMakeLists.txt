cmake_minimum_required(VERSION 3.20)
project(aethel_instrument_shell VERSION 2.0.0 LANGUAGES C CXX)

if (APPLE)
    enable_language(OBJCXX)
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

# Keep plugin DSOs cleanly isolated on Linux/macOS: only explicit entry symbols
# (clap_entry, GetPluginFactory, ModuleEntry/Exit, lv2_descriptor) are exported,
# preventing STB_GNU_UNIQUE DSO pinning & cross-plugin static collisions on dlclose.
set(CMAKE_C_VISIBILITY_PRESET hidden)
set(CMAKE_CXX_VISIBILITY_PRESET hidden)
set(CMAKE_VISIBILITY_INLINES_HIDDEN ON)
if (CMAKE_CXX_COMPILER_ID MATCHES "GNU")
    add_compile_options($<$<COMPILE_LANGUAGE:CXX>:-fno-gnu-unique>)
endif()

option(AUDIO_CORE_BUILD_CLAP_PLUGIN "Build CLAP/VST3/AUv2/LV2 plugins" ON)
option(BUILD_STANDALONE_PLUGINS "Build standalone plugin targets" ON)
option(AUDIO_CORE_BUILD_GUI "Ignored compatibility flag" OFF)

if (EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/third_party/clap-wrapper/CMakeLists.txt" AND
    EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/third_party/clap/include/clap/clap.h" AND
    EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/third_party/vst3sdk/CMakeLists.txt")
    set(AETHEL_HAS_CLAP_WRAPPER TRUE)
    set(CLAP_WRAPPER_BUILD_TESTS OFF CACHE BOOL "" FORCE)
    set(CLAP_SDK_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/third_party/clap" CACHE PATH "" FORCE)
    set(VST3_SDK_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/third_party/vst3sdk" CACHE PATH "" FORCE)
    if (APPLE AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/third_party/AudioUnitSDK/src/AudioUnitSDK")
        set(AUDIOUNIT_SDK_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/third_party/AudioUnitSDK" CACHE PATH "" FORCE)
        set(AETHEL_HAS_AUV2 TRUE)
    else()
        set(AETHEL_HAS_AUV2 FALSE)
    endif()
    set(CLAP_WRAPPER_DOWNLOAD_DEPENDENCIES FALSE CACHE BOOL "" FORCE)
    set(CLAP_INCLUDE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/clap/include")
    add_subdirectory(third_party/clap-wrapper third_party/clap-wrapper-build EXCLUDE_FROM_ALL)
else()
    set(AETHEL_HAS_CLAP_WRAPPER FALSE)
    set(AETHEL_HAS_AUV2 FALSE)
    if (EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/third_party/clap/include/clap/clap.h")
        set(CLAP_INCLUDE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/clap/include")
    else()
        include(FetchContent)
        FetchContent_Declare(
            clap_sdk
            GIT_REPOSITORY https://github.com/free-audio/clap.git
            GIT_TAG 1.2.11
            GIT_SHALLOW TRUE
        )
        FetchContent_MakeAvailable(clap_sdk)
        set(CLAP_INCLUDE_DIR "${clap_sdk_SOURCE_DIR}/include")
    endif()
endif()

add_subdirectory(plugins/aethel_liquid_ode)
add_subdirectory(plugins/aethel_resonanz)
add_subdirectory(plugins/aethel_zerfall)
add_subdirectory(plugins/aethel_meter)
add_subdirectory(plugins/aethel_prep)
add_subdirectory(plugins/aethel_ode_comp)
add_subdirectory(plugins/aethel_karplus)
add_subdirectory(plugins/aethel_transient)
add_subdirectory(plugins/aethel_glassfm)
add_subdirectory(plugins/aethel_koerper)
add_subdirectory(plugins/aethel_formel)
