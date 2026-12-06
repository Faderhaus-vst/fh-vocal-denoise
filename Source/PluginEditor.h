#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include "PluginProcessor.h"
#include "DesignSystem.h"
#include "AluLookAndFeel.h"
#include "AluParamControl.h"

//==============================================================================
/** Anzeige in einer dunklen Mulde (Designschema Alu §6.6). Grund, Raster und Glasreflex werden gecacht,
    pro Bild wird nur der Inhalt gezeichnet. Farben nur aus dem Alu-Theme oder der Plugin-Farbe pc. */
class WellDisplay : public juce::Component,
                    public juce::SettableTooltipClient
{
public:
    /** Vom Editor bei Theme-Wechsel aufgerufen. */
    void setLook (bool isDark, juce::Colour pluginColour);

    void paint (juce::Graphics&) override;
    void resized() override { background = {}; }

protected:
    const ds::AluTheme& theme() const { return ds::AluTheme::get (dark); }

    /** Statischer Teil (Raster, Skala) - gecacht. */
    virtual void paintBackground (juce::Graphics&, juce::Rectangle<float> well, const ds::AluTheme&, juce::Colour pc) = 0;
    /** Bewegter Inhalt, auf die Mulde geclippt. */
    virtual void paintContent (juce::Graphics&, juce::Rectangle<float> well, const ds::AluTheme&, juce::Colour pc) = 0;

private:
    bool dark = false;
    juce::Colour lookColour = ds::AluTheme::aluIndigo();
    juce::Image background, overlay;
    float cachedScale = 0.0f;
};

//==============================================================================
/** Zeigt Eingangsspektrum, Ausgangsspektrum und gelerntes Rauschprofil (logarithmische Frequenzachse). */
class SpectrumView : public WellDisplay
{
public:
    explicit SpectrumView (VocalDenoiseProcessor& p) : processor (p) {}

    void update();

    /** Nur für Editor-Bilder ohne DAW: gesangsähnliche Spektren und ein Rauschprofil. */
    void fillDemo();
    bool isDemo() const { return demo; }

protected:
    void paintBackground (juce::Graphics&, juce::Rectangle<float>, const ds::AluTheme&, juce::Colour) override;
    void paintContent (juce::Graphics&, juce::Rectangle<float>, const ds::AluTheme&, juce::Colour) override;

private:
    juce::Rectangle<float> plotArea() const;
    float xForFrequency (float freq) const;
    float yForDb (float db) const;
    juce::Path makePath (const std::vector<float>& dbValues, bool closed) const;

    VocalDenoiseProcessor& processor;
    std::vector<float> rawIn, rawOut, rawNoise;
    std::vector<float> dbIn, dbOut, dbNoise;
    int fftSize = 0;
    double sampleRate = 44100.0;
    bool demo = false;

    static constexpr float minFreq = 40.0f, maxFreq = 20000.0f, minDb = -120.0f, maxDb = -20.0f;
};

//==============================================================================
/** Statuszeile als Mulde: LED (an = Profil aktiv), Text in readout, beim Lernen Fortschritt in pc. */
class StatusWell : public juce::Component
{
public:
    void set (const juce::String& text, bool ledOn, float progress);   // progress < 0: kein Fortschritt
    void setLook (bool isDark, juce::Colour pluginColour) { dark = isDark; lookColour = pluginColour; repaint(); }
    void paint (juce::Graphics&) override;

private:
    juce::String text;
    bool led = false, dark = false;
    float progress = -1.0f;
    juce::Colour lookColour = ds::AluTheme::aluIndigo();
};

//==============================================================================
class VocalDenoiseEditor : public juce::AudioProcessorEditor,
                           private juce::Timer,
                           private pb::i18n::Listener
{
public:
    explicit VocalDenoiseEditor (VocalDenoiseProcessor&);
    ~VocalDenoiseEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

    /** Plugin-Farbe pc (Designschema Alu 7b): Orange, Kontrast >= 4,5 : 1 auf #121417. */
    static juce::Colour pluginColour() { return juce::Colour (0xFFFF9F43); }

private:
    void timerCallback() override;
    void themeChanged();
    void languageChanged() override;

    /** Kopf rechts: Latenz (Label + Mulde), kein Bypass. Ohne Graphics nur messen: linker Rand der Extras. */
    float paintHeadExtras (juce::Graphics*) const;

    VocalDenoiseProcessor& processor;
    ds::AluLookAndFeel lookAndFeel;
    juce::TooltipWindow tooltips { this, 500 };
    pb::PresetBar presetBar { processor.presets() };

    // Die Sprache wählt der Nutzer in Faderhaus (%APPDATA%\Faderhaus\settings.json) - kein Sprachknopf im Kopf
    bool compactLatency = false;   // unter 700 px Fensterbreite nur die Mulde ohne "LATENZ" (§6.12)

    // Oberer Block (7b): Statuszeile und Textknöpfe; darunter das Spektrum
    StatusWell status;
    juce::TextButton learnButton, clearButton;
    SpectrumView spectrum;

    // Reglerzeile (7b): Stärke, Max. Reduktion, ~Glättung, Qualität (Wahlschalter), gestapelte flache Tasten
    // "Nur Entferntes hören" und "Automatisch nachlernen"
    juce::OwnedArray<vocal::AluParamControl> controls;
    std::vector<vocal::RowItem> row;

    juce::String latencyText { "0 ms" };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (VocalDenoiseEditor)
};
