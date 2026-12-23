cmake_minimum_required(VERSION 3.22)
project(BimbaTune VERSION 1.2.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

add_library(bimbadsp STATIC dsp/engine.cpp dsp/keydetect.cpp dsp/tone.cpp dsp/chain.cpp)
target_include_directories(bimbadsp PUBLIC dsp)
if(MSVC)
  target_compile_options(bimbadsp PRIVATE /W4 /fp:fast)
endif()

add_executable(bimbarender render/render.cpp)
target_link_libraries(bimbarender PRIVATE bimbadsp)

add_executable(bimbatests tests/tests.cpp)
target_link_libraries(bimbatests PRIVATE bimbadsp)

option(BIMBA_PLUGIN "Build the VST3 (downloads JUCE on first configure)" ON)
if(BIMBA_PLUGIN)
  include(FetchContent)
  FetchContent_Declare(juce GIT_REPOSITORY https://github.com/juce-framework/JUCE.git GIT_TAG 8.0.18-security GIT_SHALLOW TRUE)
  FetchContent_MakeAvailable(juce)

  juce_add_plugin(BimbaTune
    PRODUCT_NAME "Bimba-Tune"
    COMPANY_NAME "Bimba"
    PLUGIN_MANUFACTURER_CODE Bmba
    PLUGIN_CODE Btun
    FORMATS VST3 Standalone
    NEEDS_MIDI_INPUT TRUE
    VST3_CATEGORIES Fx "Pitch Shift"
    COPY_PLUGIN_AFTER_BUILD FALSE)
  juce_add_binary_data(BimbaArt SOURCES
    assets/layers/bg.png assets/layers/man.png assets/layers/left.png
    assets/layers/right.png assets/layers/hand.png assets/layers/title.png)
  target_sources(BimbaTune PRIVATE plugin/Processor.cpp plugin/Editor.cpp)
  target_compile_definitions(BimbaTune PUBLIC
    JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0 JUCE_USE_MP3AUDIOFORMAT=1
    JUCE_MODAL_LOOPS_PERMITTED=1)
  target_link_libraries(BimbaTune
    PRIVATE bimbadsp BimbaArt juce::juce_audio_utils
    PUBLIC juce::juce_recommended_config_flags)

  # Host-style checks of the real processor, and the interface snapshot.
  add_executable(plugintests tests/plugin_tests.cpp)
  target_include_directories(plugintests PRIVATE plugin $<TARGET_PROPERTY:BimbaTune,INCLUDE_DIRECTORIES>)
  target_compile_definitions(plugintests PRIVATE $<TARGET_PROPERTY:BimbaTune,COMPILE_DEFINITIONS>)
  target_link_libraries(plugintests PRIVATE BimbaTune)

  # Bimba-Key: key, tempo and tuning of a beat.
  juce_add_plugin(BimbaKey
    PRODUCT_NAME "Bimba-Key"
    COMPANY_NAME "Bimba"
    PLUGIN_MANUFACTURER_CODE Bmba
    PLUGIN_CODE Bkey
    FORMATS VST3 Standalone
    VST3_CATEGORIES Fx Analyzer
    COPY_PLUGIN_AFTER_BUILD FALSE)
  target_sources(BimbaKey PRIVATE plugin/KeyPlugin.cpp)
  target_compile_definitions(BimbaKey PUBLIC
    JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0 JUCE_USE_MP3AUDIOFORMAT=1
    JUCE_MODAL_LOOPS_PERMITTED=1)
  target_link_libraries(BimbaKey
    PRIVATE bimbadsp BimbaArt juce::juce_audio_utils
    PUBLIC juce::juce_recommended_config_flags)

  add_executable(keytests tests/key_tests.cpp)
  target_include_directories(keytests PRIVATE plugin $<TARGET_PROPERTY:BimbaKey,INCLUDE_DIRECTORIES>)
  target_compile_definitions(keytests PRIVATE $<TARGET_PROPERTY:BimbaKey,COMPILE_DEFINITIONS>)
  target_link_libraries(keytests PRIVATE BimbaKey)

  # Bimba-Tone: centres every note of a whole vocal.
  juce_add_plugin(BimbaTone
    PRODUCT_NAME "Bimba-Tone"
    COMPANY_NAME "Bimba"
    PLUGIN_MANUFACTURER_CODE Bmba
    PLUGIN_CODE Bton
    FORMATS VST3 Standalone
    VST3_CATEGORIES Fx "Pitch Shift"
    COPY_PLUGIN_AFTER_BUILD FALSE)
  target_sources(BimbaTone PRIVATE plugin/TonePlugin.cpp)
  target_compile_definitions(BimbaTone PUBLIC
    JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0 JUCE_USE_MP3AUDIOFORMAT=1
    JUCE_MODAL_LOOPS_PERMITTED=1)
  target_link_libraries(BimbaTone
    PRIVATE bimbadsp BimbaArt juce::juce_audio_utils
    PUBLIC juce::juce_recommended_config_flags)

  add_executable(tonetests tests/tone_tests.cpp)
  target_include_directories(tonetests PRIVATE plugin $<TARGET_PROPERTY:BimbaTone,INCLUDE_DIRECTORIES>)
  target_compile_definitions(tonetests PRIVATE $<TARGET_PROPERTY:BimbaTone,COMPILE_DEFINITIONS>)
  target_link_libraries(tonetests PRIVATE BimbaTone)
endif()

enable_testing()
add_test(NAME engine COMMAND bimbatests)
