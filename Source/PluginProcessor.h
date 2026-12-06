#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include "PbPresets.h"
#include "PbI18nParams.h"
#include "SpectralDenoiser.h"

//==============================================================================
class VocalDenoiseProcessor : public juce::AudioProcessor,
                              private juce::AsyncUpdater
{
public:
    VocalDenoiseProcessor();
    ~VocalDenoiseProcessor() override;

    //==============================================================================
    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout&) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override                     { return true; }

    const juce::String getName() const override         { return JucePlugin_Name; }
    bool acceptsMidi() const override                   { return false; }
    bool producesMidi() const override                  { return false; }
    bool isMidiEffect() const override                  { return false; }
    double getTailLengthSeconds() const override        { return 0.0; }

    // Programme = Standard + Werks-Presets (für den Preset-Browser des Hosts), wie im FH Kit
    int getNumPrograms() override;
    int getCurrentProgram() override;
    void setCurrentProgram (int) override;
    const juce::String getProgramName (int) override;
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    //==============================================================================
    // Für die Oberfläche
    juce::AudioProcessorValueTreeState params;

    /** Presets laden/speichern (Message-Thread). Werks-Presets in Presets.cpp. */
    pb::PresetManager& presets();
    static std::vector<pb::Preset> getFactoryPresets();


    static constexpr double learnSeconds = 2.0;

    void startLearning();
    void cancelLearning();
    bool isLearning() const;
    float getLearningProgress() const;
    bool hasProfile() const;
    void clearProfile();

    void copySpectra (std::vector<float>& input, std::vector<float>& output, std::vector<float>& noise) const;
    double getProcessingSampleRate() const noexcept     { return currentSampleRate; }
    int getFftSize() const noexcept                     { return denoisers[0].getFftSize(); }

private:
    void handleAsyncUpdate() override;
    int desiredFftOrder() const;
    void reconfigure (int fftOrder);
    void storeLiveProfiles();
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameters();

    std::array<SpectralDenoiser, 2> denoisers;
    std::array<SpectralDenoiser::Profile, 2> savedProfiles;   // Message-Thread
    std::atomic<int> activeChannels { 2 }, currentOrder { 0 };
    double currentSampleRate = 0.0;
    bool prepared = false;

    std::atomic<float>* strengthParam = nullptr;
    std::atomic<float>* reductionParam = nullptr;
    std::atomic<float>* smoothingParam = nullptr;
    std::atomic<float>* qualityParam = nullptr;
    std::atomic<float>* listenParam = nullptr;
    std::atomic<float>* autoLearnParam = nullptr;

    std::unique_ptr<pb::PresetManager> presetManager;
    pb::HostLanguageUpdate hostLanguage;   // nach params: neue Namen an den Host nach einem Sprachwechsel

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (VocalDenoiseProcessor)
};
