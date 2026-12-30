cmake_minimum_required(VERSION 3.22)
project(CoroGospel VERSION 0.4.0 LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
include(FetchContent)
FetchContent_Declare(JUCE GIT_REPOSITORY https://github.com/juce-framework/JUCE.git GIT_TAG 8.0.15 GIT_SHALLOW ON)
FetchContent_MakeAvailable(JUCE)
juce_add_plugin(CoroGospel
    COMPANY_NAME "Emmanuel Almarales"
    PLUGIN_MANUFACTURER_CODE Emal
    PLUGIN_CODE Cgsp
    FORMATS VST3
    NEEDS_MIDI_INPUT TRUE
    PRODUCT_NAME "Coro Gospel"
    VST3_CATEGORIES Fx Vocals)
target_sources(CoroGospel PRIVATE Source/Plugin.cpp)
target_compile_definitions(CoroGospel PUBLIC JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0)
target_link_libraries(CoroGospel PRIVATE juce::juce_audio_utils
    PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)

option(CORO_TESTS "Compilar la prueba del plugin completo" OFF)
if(CORO_TESTS)
    juce_add_console_app(CoroTest)
    target_sources(CoroTest PRIVATE tests/test_plugin.cpp)
    target_compile_definitions(CoroTest PRIVATE JUCE_MODAL_LOOPS_PERMITTED=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
    target_link_libraries(CoroTest PRIVATE juce::juce_audio_utils juce::juce_recommended_config_flags)
endif()
