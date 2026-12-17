cmake_minimum_required(VERSION 3.22)
project(Transcend VERSION 1.0.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(APPLE)
    set(CMAKE_OSX_DEPLOYMENT_TARGET "10.13" CACHE STRING "" FORCE)
    set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "" FORCE)
endif()

option(TRANSCEND_VST2 "Also build VST2 (needs your own licensed VST2 SDK, see README)" OFF)
set(TRANSCEND_VST2_SDK "" CACHE PATH "Folder of the licensed VST2 SDK (contains pluginterfaces/vst2.x)")
option(TRANSCEND_STANDALONE "Also build a standalone app for quick testing" ON)
option(TRANSCEND_TESTS "Build the offline DSP test suite" ON)
set(JUCE_PATH "" CACHE PATH "Local JUCE checkout; leave empty to download JUCE 8.0.4")

if(JUCE_PATH)
    add_subdirectory(${JUCE_PATH} JUCE)
else()
    include(FetchContent)
    FetchContent_Declare(JUCE
        GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
        GIT_TAG 8.0.4
        GIT_SHALLOW TRUE)
    FetchContent_MakeAvailable(JUCE)
endif()

set(TRANSCEND_FORMATS VST3)
if(APPLE)
    list(APPEND TRANSCEND_FORMATS AU)
endif()
if(TRANSCEND_STANDALONE)
    list(APPEND TRANSCEND_FORMATS Standalone)
endif()
if(TRANSCEND_VST2)
    if(NOT TRANSCEND_VST2_SDK)
        message(FATAL_ERROR "TRANSCEND_VST2=ON requires -DTRANSCEND_VST2_SDK=<path to your licensed SDK>")
    endif()
    juce_set_vst2_sdk_path(${TRANSCEND_VST2_SDK})
    list(APPEND TRANSCEND_FORMATS VST)
endif()

juce_add_plugin(Transcend
    COMPANY_NAME "Transcend Audio"
    BUNDLE_ID "audio.transcend.transcend"
    PLUGIN_MANUFACTURER_CODE Trnc
    PLUGIN_CODE Trs1
    FORMATS ${TRANSCEND_FORMATS}
    PRODUCT_NAME "Transcend"
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    COPY_PLUGIN_AFTER_BUILD FALSE
    VST3_CATEGORIES Fx Dynamics
    AU_MAIN_TYPE kAudioUnitType_Effect)

juce_add_binary_data(TranscendFonts SOURCES
    Resources/fonts/Inter-Regular.otf
    Resources/fonts/Inter-Bold.otf
    Resources/fonts/DejaVuSansMono-Bold.ttf)
set_target_properties(TranscendFonts PROPERTIES POSITION_INDEPENDENT_CODE TRUE)

target_sources(Transcend PRIVATE
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp
    Source/gui/Display.cpp)

target_include_directories(Transcend PRIVATE Source)

target_compile_definitions(Transcend PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_DISPLAY_SPLASH_SCREEN=0)

target_link_libraries(Transcend
    PRIVATE
        TranscendFonts
        juce::juce_audio_utils
        juce::juce_dsp
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags)

if(TRANSCEND_TESTS)
    juce_add_console_app(TranscendTests PRODUCT_NAME "TranscendTests")
    target_sources(TranscendTests PRIVATE
        tests/DspTests.cpp
        tests/ProcessorTests.cpp
        Source/PluginProcessor.cpp
        Source/PluginEditor.cpp
        Source/gui/Display.cpp)
    target_include_directories(TranscendTests PRIVATE Source)
    target_compile_definitions(TranscendTests PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
    target_link_libraries(TranscendTests PRIVATE TranscendFonts juce::juce_audio_utils juce::juce_dsp
        PUBLIC juce::juce_recommended_config_flags)
endif()

option(TRANSCEND_SNAPSHOT "Build the offscreen GUI snapshot tool (development only)" OFF)
if(TRANSCEND_SNAPSHOT)
    juce_add_gui_app(TranscendSnapshot PRODUCT_NAME "TranscendSnapshot")
    target_sources(TranscendSnapshot PRIVATE
        tools/Snapshot.cpp
        Source/PluginProcessor.cpp
        Source/PluginEditor.cpp
        Source/gui/Display.cpp)
    target_include_directories(TranscendSnapshot PRIVATE Source)
    target_compile_definitions(TranscendSnapshot PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
    target_link_libraries(TranscendSnapshot PRIVATE TranscendFonts juce::juce_audio_utils juce::juce_dsp
        PUBLIC juce::juce_recommended_config_flags)
endif()
