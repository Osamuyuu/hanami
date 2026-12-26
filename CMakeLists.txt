cmake_minimum_required(VERSION 3.22)

if(APPLE)
    # universal binary (Apple Silicon + Intel), runs on macOS 10.15+
    set(CMAKE_OSX_DEPLOYMENT_TARGET "10.15" CACHE STRING "Minimum macOS version")
    set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "Target architectures")
endif()

project(Hanami VERSION 1.2.1)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
# static MSVC runtime: the plug-in does not depend on a VC++ redistributable being installed
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

# JUCE: an existing checkout given with -DHANAMI_JUCE_DIR=..., else ./JUCE, else fetch JUCE 9.0.6
set(HANAMI_JUCE_DIR "" CACHE PATH "Existing JUCE checkout to build against (optional)")
if(HANAMI_JUCE_DIR AND EXISTS "${HANAMI_JUCE_DIR}/CMakeLists.txt")
    add_subdirectory("${HANAMI_JUCE_DIR}" "${CMAKE_BINARY_DIR}/JUCE")
elseif(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/JUCE/CMakeLists.txt")
    add_subdirectory(JUCE)
else()
    include(FetchContent)
    FetchContent_Declare(JUCE
        GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
        GIT_TAG 9.0.6
        GIT_SHALLOW TRUE)
    FetchContent_MakeAvailable(JUCE)
endif()

set(HANAMI_FORMATS VST3)
if(APPLE)
    list(APPEND HANAMI_FORMATS AU)
endif()

juce_add_plugin(Hanami
    COMPANY_NAME "Osamuyuu"
    PRODUCT_NAME "Hanami"
    PLUGIN_MANUFACTURER_CODE Rply
    PLUGIN_CODE Hnm1
    FORMATS ${HANAMI_FORMATS}
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS TRUE
    COPY_PLUGIN_AFTER_BUILD FALSE
    VST3_CATEGORIES Fx Dynamics
    AU_MAIN_TYPE kAudioUnitType_Effect
    BUNDLE_ID com.osamuyuu.hanami
    DESCRIPTION "Compressor whose harmonics follow the gain reduction"
    NEEDS_WEB_BROWSER FALSE
    NEEDS_CURL FALSE)

set(HANAMI_SOURCES
    Source/HanamiDsp.cpp
    Source/Params.cpp
    Source/PluginProcessor.cpp
    Source/HanamiTheme.cpp
    Source/HanamiLookAndFeel.cpp
    Source/PluginEditor.cpp)

target_sources(Hanami PRIVATE ${HANAMI_SOURCES})

target_compile_definitions(Hanami
    PUBLIC
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_VST3_CAN_REPLACE_VST2=0
        JUCE_DISPLAY_SPLASH_SCREEN=0)

target_compile_options(Hanami PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/utf-8>)

target_link_libraries(Hanami
    PRIVATE
        juce::juce_audio_utils
        juce::juce_dsp
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags)

# ---------------------------------------------------------------- test tools (not shipped)
option(HANAMI_BUILD_TOOLS "Build the test host / UI snapshot tools" ON)
if(HANAMI_BUILD_TOOLS)
    juce_add_console_app(HanamiHost PRODUCT_NAME "HanamiHost")
    target_sources(HanamiHost PRIVATE tools/HanamiHost.cpp)
    target_compile_definitions(HanamiHost PRIVATE JUCE_PLUGINHOST_VST3=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0
                               JUCE_MODAL_LOOPS_PERMITTED=1)
    if(APPLE)
        target_compile_definitions(HanamiHost PRIVATE JUCE_PLUGINHOST_AU=1)
        target_sources(HanamiHost PRIVATE tools/HanamiHostAU.cpp)   # AudioUnitReset for "--reset"
        target_link_libraries(HanamiHost PRIVATE "-framework CoreAudioKit")
    endif()
    if(WIN32)
        target_sources(HanamiHost PRIVATE tools/HanamiHostArgs.cpp)
    endif()
    target_compile_options(HanamiHost PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/utf-8>)
    target_link_libraries(HanamiHost PRIVATE juce::juce_audio_processors juce::juce_audio_formats
                          PUBLIC juce::juce_recommended_config_flags)

    juce_add_console_app(HanamiUiShot PRODUCT_NAME "HanamiUiShot")
    target_sources(HanamiUiShot PRIVATE tools/HanamiUiShot.cpp tools/HanamiViewTests.cpp ${HANAMI_SOURCES})
    if(WIN32)
        target_sources(HanamiUiShot PRIVATE tools/HanamiHostArgs.cpp)
    endif()
    target_compile_definitions(HanamiUiShot PRIVATE "JucePlugin_Name=\"Hanami\"" "JucePlugin_VersionString=\"${PROJECT_VERSION}\""
                               JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_MODAL_LOOPS_PERMITTED=1)
    target_compile_options(HanamiUiShot PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/utf-8>)
    target_link_libraries(HanamiUiShot PRIVATE juce::juce_audio_utils juce::juce_dsp
                          PUBLIC juce::juce_recommended_config_flags)
endif()
