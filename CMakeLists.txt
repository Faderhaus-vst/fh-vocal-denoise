cmake_minimum_required(VERSION 3.22)

# Statische MSVC-Runtime: das Plugin braucht kein extra VC++-Redistributable
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

# Versionsnummer kommt aus der Datei VERSION (wird von release.ps1 hochgezÃ¤hlt)
file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/VERSION" APP_VERSION LIMIT_COUNT 1)
string(STRIP "${APP_VERSION}" APP_VERSION)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/VERSION")

project(VocalDenoise VERSION ${APP_VERSION})

# Nach dem Bauen ins persÃ¶nliche VST3-Verzeichnis kopieren (kein Admin nÃ¶tig, wird von Hosts gefunden).
# Auf dem Build-Server (GitHub Actions) ausgeschaltet.
option(VD_INSTALL_AFTER_BUILD "Plugin nach dem Bauen nach %LOCALAPPDATA%/Programs/Common/VST3 kopieren" ON)

# Test-Build zum Ausprobieren in der DAW vor dem Release (eigener Build-Ordner build-test):
#   cmake -S . -B build-test -A x64 -DPB_TEST_BUILD=ON
# Name mit "(test)", eigener Hersteller-Code Pbts, wird nie installiert. Releases bauen ohne den Schalter.
option(PB_TEST_BUILD "Test-Build: Name mit (test), eigene Plugin-ID" OFF)
set(VD_PRODUCT "FH Vocal Denoise")
set(VD_PLUGIN_NAME "FH Vocal Denoise")
set(VD_MANUFACTURER Vchn)
set(VD_INSTALL ${VD_INSTALL_AFTER_BUILD})
if(PB_TEST_BUILD)
    set(VD_PRODUCT "FH Vocal Denoise (test)")
    set(VD_PLUGIN_NAME "FH Vocal Denoise (test)")
    set(VD_MANUFACTURER Pbts)
    set(VD_INSTALL OFF)
endif()

add_subdirectory(libs/JUCE)
include(design/DesignSystem.cmake)

juce_add_plugin(VocalDenoise
    COMPANY_NAME "Faderhaus"
    PLUGIN_MANUFACTURER_CODE ${VD_MANUFACTURER}
    PLUGIN_CODE Vdns
    FORMATS VST3
    PRODUCT_NAME "${VD_PRODUCT}"
    PLUGIN_NAME "${VD_PLUGIN_NAME}"
    VST3_CATEGORIES Fx Restoration
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    COPY_PLUGIN_AFTER_BUILD ${VD_INSTALL}
    VST3_COPY_DIR "$ENV{LOCALAPPDATA}/Programs/Common/VST3"
    NEEDS_WEB_BROWSER FALSE
    NEEDS_CURL FALSE)

target_sources(VocalDenoise
    PRIVATE
        Source/SpectralDenoiser.cpp
        Source/PluginProcessor.cpp
        Source/PluginEditor.cpp
        Source/Presets.cpp
        Source/PbPresets.cpp
        Source/PbI18n.cpp
        Source/AluParamControl.cpp
        Source/Strings.cpp)

# Gemeinsames Designsystem (Schrift, Farben, Formen, Icons) + Kontrast-Test
design_system_add(VocalDenoise)
design_system_add_test()
design_system_add_editor_snapshot(VocalDenoise)

target_compile_definitions(VocalDenoise
    PUBLIC
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_VST3_CAN_REPLACE_VST2=0)

if(MSVC)
    target_compile_options(VocalDenoise PRIVATE /utf-8)
endif()

target_link_libraries(VocalDenoise
    PRIVATE
        juce::juce_audio_utils
        juce::juce_dsp
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags)

# --- Prüfung "keine fehlende Übersetzung" (wie pb_add_i18n_test im FH Kit, I18N.md) ---
# Wörterbuch vollständig (Englisch + Deutsch), kein deutscher Text und kein unbekannter Schlüssel in Source/.
juce_add_console_app(VocalDenoiseI18nTest PRODUCT_NAME "VocalDenoiseI18nTest")
target_sources(VocalDenoiseI18nTest PRIVATE Source/Strings.cpp Source/PbI18n.cpp Tests/PbI18nTest.cpp)
target_include_directories(VocalDenoiseI18nTest PRIVATE Source)
target_compile_definitions(VocalDenoiseI18nTest PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0
    PB_I18N_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/Source"
    PB_I18N_STRINGS_FILES="${CMAKE_CURRENT_SOURCE_DIR}/Source/Strings.cpp|${CMAKE_CURRENT_SOURCE_DIR}/Source/PbI18n.cpp")
if(MSVC)
    target_compile_options(VocalDenoiseI18nTest PRIVATE /utf-8)
endif()
target_link_libraries(VocalDenoiseI18nTest
    PRIVATE
        juce::juce_gui_basics
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags)

# --- Messprogramm fÃ¼r den DSP-Kern (Rauschminderung, Latenz, Null-Test) ---
juce_add_console_app(DenoiseTest PRODUCT_NAME "DenoiseTest")

target_sources(DenoiseTest
    PRIVATE
        Source/SpectralDenoiser.cpp
        Tests/DenoiseTest.cpp)

target_compile_definitions(DenoiseTest
    PRIVATE
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0)

if(MSVC)
    target_compile_options(DenoiseTest PRIVATE /utf-8)
endif()

target_link_libraries(DenoiseTest
    PRIVATE
        juce::juce_dsp
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags)
