cmake_minimum_required(VERSION 3.22)
project(SoftBoom VERSION 2.0.0)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
include(FetchContent)
FetchContent_Declare(JUCE GIT_REPOSITORY https://github.com/juce-framework/JUCE.git GIT_TAG 8.0.4 GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(JUCE)
juce_add_plugin(SoftBoom PRODUCT_NAME "SoftBoom" COMPANY_NAME "MyBeats"
  PLUGIN_MANUFACTURER_CODE Mybt PLUGIN_CODE Sfbm FORMATS VST3
  IS_SYNTH TRUE NEEDS_MIDI_INPUT TRUE VST3_CATEGORIES Instrument Synth)
juce_add_binary_data(Pics SOURCES Source/bg.jpg Source/smile.png)
target_sources(SoftBoom PRIVATE Source/Plugin.cpp)
target_compile_definitions(SoftBoom PUBLIC JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0)
target_link_libraries(SoftBoom PRIVATE Pics juce::juce_audio_utils juce::juce_dsp
  PUBLIC juce::juce_recommended_config_flags)
