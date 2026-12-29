cmake_minimum_required(VERSION 3.22)
project(SoftBoom VERSION 4.0.0)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
include(FetchContent)
FetchContent_Declare(JUCE GIT_REPOSITORY https://github.com/juce-framework/JUCE.git GIT_TAG 8.0.4 GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(JUCE)
juce_add_plugin(SoftBoom PRODUCT_NAME "pelmenone vst" COMPANY_NAME "pelmenone"
  PLUGIN_MANUFACTURER_CODE Mybt PLUGIN_CODE Sfbm FORMATS VST3
  IS_SYNTH TRUE NEEDS_MIDI_INPUT TRUE VST3_CATEGORIES Instrument Synth)
# шрифты скачиваются при сборке из Google Fonts
set(GF https://raw.githubusercontent.com/google/fonts/main/ofl)
function(get_font url out)
  file(DOWNLOAD ${url} ${CMAKE_BINARY_DIR}/fonts/${out} STATUS st)
  list(GET st 0 code)
  if(NOT code EQUAL 0)
    message(FATAL_ERROR "Font download failed: ${url} ${st}")
  endif()
endfunction()
get_font(${GF}/newrocker/NewRocker-Regular.ttf main.ttf)
get_font(${GF}/nosifer/Nosifer-Regular.ttf title.ttf)
juce_add_binary_data(Pics SOURCES Source/bg.jpg Source/bgbw.jpg Source/bgpink.jpg Source/smile.png
  ${CMAKE_BINARY_DIR}/fonts/main.ttf ${CMAKE_BINARY_DIR}/fonts/title.ttf)
target_sources(SoftBoom PRIVATE Source/Plugin.cpp)
target_compile_definitions(SoftBoom PUBLIC JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0)
target_link_libraries(SoftBoom PRIVATE Pics juce::juce_audio_utils juce::juce_dsp
  PUBLIC juce::juce_recommended_config_flags)
