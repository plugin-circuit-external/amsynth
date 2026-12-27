# amsynth as a WCLAP, see circuit-forge/cmake/circuit-forge.cmake for the two configurations. The original is built with autotools.
cmake_minimum_required(VERSION 3.25)
project(amsynth-wclap VERSION 2.0.1 LANGUAGES C CXX ASM)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CIRCUIT_FORGE "${CMAKE_CURRENT_LIST_DIR}/../../circuit-forge" CACHE PATH "circuit-forge checkout")

set(CIRCUIT_FORGE_JUCE_DEFINITIONS
    JucePlugin_Name="amsynth" JucePlugin_Desc="amsynth" JucePlugin_Manufacturer="Nick Dowell"
    JucePlugin_VersionString="${PROJECT_VERSION}" JucePlugin_IsSynth=1 JucePlugin_WantsMidiInput=1
    JucePlugin_ProducesMidiOutput=0 JucePlugin_IsMidiEffect=0 JucePlugin_EditorRequiresKeyboardFocus=1)
include("${CIRCUIT_FORGE}/cmake/circuit-forge-juce.cmake")

set(ROOT "${CMAKE_CURRENT_LIST_DIR}/..")
set(BUNDLE "${CMAKE_BINARY_DIR}/amsynth.wclap")

# The first preset of the factory bank, in the format of a state
set(FACTORY_BANK "${ROOT}/data/banks/amsynth_factory.bank")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${FACTORY_BANK}")
file(READ "${FACTORY_BANK}" FIRST_PRESET LIMIT 8192)
string(FIND "${FIRST_PRESET}" "<preset>" START)
string(SUBSTRING "${FIRST_PRESET}" ${START} -1 FIRST_PRESET)
string(SUBSTRING "${FIRST_PRESET}" 8 -1 REST)
string(FIND "${REST}" "<preset>" END)
math(EXPR END "${END} + 8")
string(SUBSTRING "${FIRST_PRESET}" 0 ${END} FIRST_PRESET)
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/generated/FirstPreset.h"
    CONTENT "static const char firstPreset[] = R\"(amSynth1.0preset\n@FIRST_PRESET@)\";\n" @ONLY)

file(GLOB SYNTH CONFIGURE_DEPENDS "${ROOT}/src/core/synth/*.cpp" "${ROOT}/external/freeverb/*.cpp")
set(SOURCES processor.cpp filesystem.cpp ${SYNTH})

if(CIRCUIT_FORGE_VARIANT STREQUAL "editor")
    circuit_forge_binary_data(WEB_FONTS WebFonts "${CIRCUIT_FORGE}/.toolchains/fonts/DejaVuSans.ttf")
    add_executable(plugin_editor editor.cpp ${SOURCES} "${ROOT}/src/core/Configuration.cpp" "${ROOT}/src/core/gui/ControlPanel.cpp"
        "${ROOT}/src/core/gui/Controls.cpp" "${ROOT}/src/core/gui/MainComponent.cpp" ${WEB_FONTS})
    set(TARGET plugin_editor)
    target_compile_definitions(plugin_editor PRIVATE AMSYNTH_EDITOR=1)
    file(GLOB FILES CONFIGURE_DEPENDS "${ROOT}/data/banks/*.bank" "${ROOT}/data/skins/default/*.png" "${ROOT}/data/skins/default/layout.ini")
    foreach(FILE IN LISTS FILES)
        cmake_path(RELATIVE_PATH FILE BASE_DIRECTORY "${ROOT}/data" OUTPUT_VARIABLE NAME)
        target_link_options(plugin_editor PRIVATE "SHELL:--embed-file \"${FILE}@/amsynth/${NAME}\"")
    endforeach()
    set_property(TARGET plugin_editor PROPERTY LINK_DEPENDS ${FILES})
    circuit_forge_editor(plugin_editor BUNDLE "${BUNDLE}" PAGE "${CMAKE_CURRENT_LIST_DIR}/index.html")
else()
    add_executable(plugin_module module.cpp ${SOURCES} "${CIRCUIT_FORGE}/modules/wclap_juce/plugin.cpp")
    set(TARGET plugin_module)
    circuit_forge_module(plugin_module BUNDLE "${BUNDLE}")
    add_custom_command(TARGET plugin_module POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy "${ROOT}/COPYING" "${BUNDLE}/LICENSE" VERBATIM)
endif()

target_include_directories(${TARGET} PRIVATE "${CMAKE_CURRENT_LIST_DIR}" "${ROOT}/src" "${ROOT}/external" "${CMAKE_CURRENT_BINARY_DIR}/generated")
target_compile_definitions(${TARGET} PRIVATE PACKAGE_VERSION="${PROJECT_VERSION}")
target_compile_options(${TARGET} PRIVATE -w)
target_link_libraries(${TARGET} PRIVATE circuit_forge_juce)
