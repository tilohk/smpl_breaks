cmake_minimum_required(VERSION 3.22)

# macOS: runs from 10.13 on (set before project()). Local builds are for this Mac's CPU;
# CI builds the release universal (CMAKE_OSX_ARCHITECTURES="arm64;x86_64").
set(CMAKE_OSX_DEPLOYMENT_TARGET "10.13" CACHE STRING "Minimum macOS version")
# Windows: link the C++ runtime statically, so the plugin needs no Visual C++ redistributable.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

# The one place the version lives: plugin metadata and bundle versions.
project(SmplBreaks VERSION 1.0.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)

# --- JUCE ---
# Point SMPL_JUCE_DIR (or the JUCE_DIR environment variable) at a local JUCE checkout;
# without one, the pinned JUCE release is downloaded at configure time.
set(SMPL_JUCE_VERSION "8.0.14")
set(SMPL_JUCE_DIR "$ENV{JUCE_DIR}" CACHE PATH "Local JUCE checkout (empty = download JUCE ${SMPL_JUCE_VERSION})")
if (SMPL_JUCE_DIR AND EXISTS "${SMPL_JUCE_DIR}/CMakeLists.txt")
    add_subdirectory("${SMPL_JUCE_DIR}" JUCE_build)
else()
    include(FetchContent)
    FetchContent_Declare(JUCE
            GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
            GIT_TAG        ${SMPL_JUCE_VERSION}
            GIT_SHALLOW    TRUE)
    FetchContent_MakeAvailable(JUCE)
endif()

# Copying into the system plug-in folders is handy while developing; CI turns it off.
option(SMPL_COPY_PLUGIN "Copy the plug-ins into the system plug-in folders after building" ON)

set(SMPL_FORMATS VST3 Standalone)
if (APPLE)
    list(APPEND SMPL_FORMATS AU)
elseif (UNIX)
    list(APPEND SMPL_FORMATS LV2)
endif()

juce_add_plugin(SmplBreaks
        PRODUCT_NAME "smpl_breaks"
        COMPANY_NAME "Tilo Hauk"
        BUNDLE_ID com.tilohauk.smplbreaks
        IS_SYNTH TRUE
        NEEDS_MIDI_INPUT TRUE
        NEEDS_MIDI_OUTPUT FALSE
        IS_MIDI_EFFECT FALSE
        COPY_PLUGIN_AFTER_BUILD ${SMPL_COPY_PLUGIN}
        VST3_CATEGORIES Instrument Sampler
        AU_MAIN_TYPE kAudioUnitType_MusicDevice
        LV2URI https://github.com/tilohk/smpl_breaks

        PLUGIN_MANUFACTURER_CODE Tlhk
        PLUGIN_CODE Smbk

        FORMATS ${SMPL_FORMATS}
)

target_sources(SmplBreaks PRIVATE
        src/PluginProcessor.cpp
        src/PluginProcessor.h
        src/PluginEditor.h
        src/dsp/Character.h
        src/dsp/Crunch.h
        src/dsp/Drive.h
        src/dsp/Filter.h
        src/dsp/Limiter.h
        src/dsp/Space.h
        src/dsp/TransientShaper.h
        src/engine/Chain.h
        src/engine/GlitchDice.h
        src/engine/Loop.h
        src/engine/Random.h
        src/engine/LoopAnalysis.h
        src/engine/NoteValues.h
        src/engine/Player.h
        src/engine/Sequencer.h
        src/engine/SliceMap.h
        src/engine/SliceVoice.h
        src/library/LoopLibrary.h
        src/library/LoopLoader.h
        src/params/Parameters.h
        src/params/Presets.h
        src/ui/Controls.h
        src/ui/SlotView.h
        src/ui/Theme.h
)

target_include_directories(SmplBreaks PRIVATE src)

target_compile_definitions(SmplBreaks PUBLIC
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_VST3_CAN_REPLACE_VST2=0
)

target_compile_features(SmplBreaks PRIVATE cxx_std_20)

target_link_libraries(SmplBreaks
        PRIVATE
            juce::juce_audio_utils
        PUBLIC
            juce::juce_recommended_config_flags
            juce::juce_recommended_lto_flags
            juce::juce_recommended_warning_flags
)

# --- Factory loops ---
# Rendered by tools/breakgen (see README) into assets/factory. The plug-in reads them from the
# user's app-support folder; this target copies them there for development.
if (APPLE)
    set(SMPL_FACTORY_DEST "$ENV{HOME}/Library/Application Support/smpl_breaks/Factory")
elseif (WIN32)
    set(SMPL_FACTORY_DEST "$ENV{APPDATA}/smpl_breaks/Factory")
else()
    set(SMPL_FACTORY_DEST "$ENV{HOME}/.config/smpl_breaks/Factory")
endif()
add_custom_target(install_factory_loops
        COMMAND ${CMAKE_COMMAND} -E make_directory "${SMPL_FACTORY_DEST}"
        COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_SOURCE_DIR}/assets/factory" "${SMPL_FACTORY_DEST}"
        COMMENT "Copying factory loops to ${SMPL_FACTORY_DEST}")

# --- Tests: offline engine checks (plain C++, no JUCE) ---
enable_testing()
add_executable(SmplEngineTest tests/EngineTest.cpp)
target_include_directories(SmplEngineTest PRIVATE src)
target_compile_features(SmplEngineTest PRIVATE cxx_std_20)
target_compile_definitions(SmplEngineTest PRIVATE $<$<CXX_COMPILER_ID:MSVC>:_USE_MATH_DEFINES>)
add_test(NAME EngineTest COMMAND SmplEngineTest)

# --- Dev tool: render the real processor offline to a WAV (no host needed) ---
option(SMPL_BUILD_RENDER_CHECK "Build the SmplRenderCheck tool" OFF)
if (SMPL_BUILD_RENDER_CHECK)
    juce_add_console_app(SmplRenderCheck PRODUCT_NAME "SmplRenderCheck")
    target_sources(SmplRenderCheck PRIVATE tools/RenderCheck.cpp src/PluginProcessor.cpp)
    target_include_directories(SmplRenderCheck PRIVATE src)
    target_compile_definitions(SmplRenderCheck PRIVATE
            JucePlugin_Name="smpl_breaks"
            JucePlugin_VersionString="${PROJECT_VERSION}"
            JUCE_WEB_BROWSER=0
            JUCE_USE_CURL=0
            JUCE_MODAL_LOOPS_PERMITTED=1)
    target_compile_features(SmplRenderCheck PRIVATE cxx_std_20)
    target_link_libraries(SmplRenderCheck PRIVATE juce::juce_audio_utils juce::juce_recommended_config_flags)
endif()

# --- Dev tool: real-time performance check (timing + audio-thread allocations) ---
option(SMPL_BUILD_PERF_CHECK "Build the SmplPerfCheck tool (and run it in ctest)" ON)
if (SMPL_BUILD_PERF_CHECK)
    juce_add_console_app(SmplPerfCheck PRODUCT_NAME "SmplPerfCheck")
    target_sources(SmplPerfCheck PRIVATE tools/PerfCheck.cpp src/PluginProcessor.cpp)
    target_include_directories(SmplPerfCheck PRIVATE src)
    target_compile_definitions(SmplPerfCheck PRIVATE
            JucePlugin_Name="smpl_breaks"
            JucePlugin_VersionString="${PROJECT_VERSION}"
            JUCE_WEB_BROWSER=0
            JUCE_USE_CURL=0
            JUCE_MODAL_LOOPS_PERMITTED=1)
    target_compile_features(SmplPerfCheck PRIVATE cxx_std_20)
    target_link_libraries(SmplPerfCheck PRIVATE juce::juce_audio_utils juce::juce_recommended_config_flags)
    # part of ctest: fails on any audio-thread allocation or a block using > 50 % of its time budget
    add_test(NAME PerfCheck COMMAND SmplPerfCheck 3)
endif()
