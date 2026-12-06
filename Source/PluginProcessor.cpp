#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "PbFrame.h"

using namespace juce;

//==============================================================================
AudioProcessorValueTreeState::ParameterLayout VocalDenoiseProcessor::createParameters()
{
    AudioProcessorValueTreeState::ParameterLayout layout;

    layout.add (std::make_unique<pb::Translated<AudioParameterFloat>> (
        ParameterID { "strength", 1 }, "param.strength",
        NormalisableRange<float> (0.5f, 3.0f, 0.01f), 1.5f,
        AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int) { return String (v, 2) + "x"; })));

    layout.add (std::make_unique<pb::Translated<AudioParameterFloat>> (
        ParameterID { "reduction", 1 }, "param.reduction",
        NormalisableRange<float> (3.0f, 40.0f, 0.1f), 18.0f,
        AudioParameterFloatAttributes().withLabel ("dB")
                                       .withStringFromValueFunction ([] (float v, int) { return String (v, 1) + " dB"; })));

    layout.add (std::make_unique<pb::Translated<AudioParameterFloat>> (
        ParameterID { "smoothing", 1 }, "param.smoothing",
        NormalisableRange<float> (0.0f, 100.0f, 1.0f), 50.0f,
        AudioParameterFloatAttributes().withLabel ("%")
                                       .withStringFromValueFunction ([] (float v, int) { return String (roundToInt (v)) + " %"; })));

    // Auswahl-Einträge sind Schlüssel, gespeichert wird der Index (Reihenfolge nie ändern):
    // "Live" hinten angehängt, alte Projekte behalten ihre Wahl
    const StringArray qualityChoices { "choice.quality.lowLatency", "choice.quality.highQuality", "choice.quality.live" };
    layout.add (std::make_unique<pb::Translated<AudioParameterChoice>> (
        ParameterID { "quality", 1 }, "param.quality", qualityChoices, 0, pb::translatedChoices (qualityChoices)));

    layout.add (std::make_unique<pb::Translated<AudioParameterBool>> (
        ParameterID { "listen", 1 }, "param.listen", false, pb::translatedOnOff()));

    layout.add (std::make_unique<pb::Translated<AudioParameterBool>> (
        ParameterID { "autolearn", 1 }, "param.autolearn", false, pb::translatedOnOff()));

    return layout;
}

VocalDenoiseProcessor::VocalDenoiseProcessor()
    : AudioProcessor (BusesProperties().withInput ("Input", AudioChannelSet::stereo(), true)
                                       .withOutput ("Output", AudioChannelSet::stereo(), true)),
      params (*this, nullptr, "VocalDenoise", createParameters()),
      hostLanguage (*this)
{
    strengthParam  = params.getRawParameterValue ("strength");
    reductionParam = params.getRawParameterValue ("reduction");
    smoothingParam = params.getRawParameterValue ("smoothing");
    qualityParam   = params.getRawParameterValue ("quality");
    listenParam    = params.getRawParameterValue ("listen");
    autoLearnParam = params.getRawParameterValue ("autolearn");
}

VocalDenoiseProcessor::~VocalDenoiseProcessor()
{
    cancelPendingUpdate();
}

//==============================================================================
bool VocalDenoiseProcessor::isBusesLayoutSupported (const BusesLayout& layout) const
{
    const auto in = layout.getMainInputChannelSet();
    const auto out = layout.getMainOutputChannelSet();
    return in == out && (in == AudioChannelSet::mono() || in == AudioChannelSet::stereo());
}

int VocalDenoiseProcessor::desiredFftOrder() const
{
    // Fenster: Niedrige Latenz ~11 ms, Hohe Qualität ~23 ms, Live ~6 ms - unabhängig von der Samplerate
    const int quality = qualityParam != nullptr ? roundToInt (qualityParam->load()) : 0;
    const int base = quality == 1 ? 10 : quality == 2 ? 8 : 9;
    return currentSampleRate > 50000.0 ? base + 1 : base;
}

void VocalDenoiseProcessor::storeLiveProfiles()
{
    if (! prepared)
        return;

    for (size_t ch = 0; ch < denoisers.size(); ++ch)
    {
        auto p = denoisers[ch].getProfile();
        if (p.isValid())
            savedProfiles[ch] = std::move (p);
    }
}

void VocalDenoiseProcessor::reconfigure (int fftOrder)
{
    storeLiveProfiles();

    for (size_t ch = 0; ch < denoisers.size(); ++ch)
    {
        denoisers[ch].prepare (currentSampleRate, fftOrder);

        if (savedProfiles[ch].isValid())
            denoisers[ch].setProfile (savedProfiles[ch]);
    }

    currentOrder = fftOrder;
    prepared = true;
    setLatencySamples (denoisers[0].getLatencySamples());
}

void VocalDenoiseProcessor::prepareToPlay (double sampleRate, int)
{
    currentSampleRate = sampleRate;
    reconfigure (desiredFftOrder());
}

void VocalDenoiseProcessor::handleAsyncUpdate()
{
    // Qualität wurde umgestellt: FFT-Größe wechseln (alloziert -> nicht auf dem Audio-Thread)
    const int order = desiredFftOrder();

    if (! prepared || order == currentOrder.load())
        return;

    suspendProcessing (true);
    reconfigure (order);
    suspendProcessing (false);
}

void VocalDenoiseProcessor::processBlock (AudioBuffer<float>& buffer, MidiBuffer&)
{
    ScopedNoDenormals noDenormals;

    if (! prepared)
        return;

    if (desiredFftOrder() != currentOrder.load())
        triggerAsyncUpdate();

    SpectralDenoiser::Settings s;
    s.strength = strengthParam->load();
    s.maxReductionDb = reductionParam->load();
    s.smoothing = smoothingParam->load() / 100.0f;
    s.listenToRemoved = listenParam->load() > 0.5f;
    s.autoRelearn = autoLearnParam->load() > 0.5f;

    const int numChannels = jmin (buffer.getNumChannels(), (int) denoisers.size());
    activeChannels = jmax (1, numChannels);

    for (int ch = 0; ch < numChannels; ++ch)
        denoisers[(size_t) ch].process (buffer.getWritePointer (ch), buffer.getNumSamples(), s);
}

//==============================================================================
void VocalDenoiseProcessor::startLearning()
{
    for (int ch = 0; ch < activeChannels.load(); ++ch)
        denoisers[(size_t) ch].startLearning (learnSeconds);
}

void VocalDenoiseProcessor::cancelLearning()
{
    for (auto& d : denoisers)
        d.cancelLearning();
}

bool VocalDenoiseProcessor::isLearning() const
{
    for (int ch = 0; ch < activeChannels.load(); ++ch)
        if (denoisers[(size_t) ch].isLearning())
            return true;

    return false;
}

float VocalDenoiseProcessor::getLearningProgress() const
{
    return denoisers[0].getLearningProgress();
}

bool VocalDenoiseProcessor::hasProfile() const
{
    return denoisers[0].hasProfile();
}

void VocalDenoiseProcessor::clearProfile()
{
    for (size_t ch = 0; ch < denoisers.size(); ++ch)
    {
        denoisers[ch].clearProfile();
        savedProfiles[ch] = {};
    }
}

void VocalDenoiseProcessor::copySpectra (std::vector<float>& input, std::vector<float>& output, std::vector<float>& noise) const
{
    denoisers[0].copySpectra (input, output, noise);
}

//==============================================================================
void VocalDenoiseProcessor::getStateInformation (MemoryBlock& destData)
{
    if (presetManager != nullptr)
        presetManager->writeModifiedFlag();   // "*" nach dem Neuladen erhalten
    storeLiveProfiles();

    auto state = params.copyState();
    auto xml = state.createXml();

    auto* profilesXml = xml->createNewChildElement ("PROFILES");

    for (size_t ch = 0; ch < savedProfiles.size(); ++ch)
    {
        const auto& p = savedProfiles[ch];
        if (! p.isValid())
            continue;

        auto* e = profilesXml->createNewChildElement ("PROFILE");
        e->setAttribute ("channel", (int) ch);
        e->setAttribute ("fftSize", p.fftSize);
        e->setAttribute ("sampleRate", p.sampleRate);

        MemoryBlock data (p.magnitudes.data(), p.magnitudes.size() * sizeof (float));
        e->addTextElement (data.toBase64Encoding());
    }

    copyXmlToBinary (*xml, destData);
}

void VocalDenoiseProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    auto xml = getXmlFromBinary (data, sizeInBytes);

    if (xml == nullptr || ! xml->hasTagName (params.state.getType()))
        return;

    std::array<SpectralDenoiser::Profile, 2> loaded;

    if (auto* profilesXml = xml->getChildByName ("PROFILES"))
    {
        for (auto* e : profilesXml->getChildWithTagNameIterator ("PROFILE"))
        {
            const int ch = e->getIntAttribute ("channel", -1);
            if (! isPositiveAndBelow (ch, (int) loaded.size()))
                continue;

            SpectralDenoiser::Profile p;
            p.fftSize = e->getIntAttribute ("fftSize");
            p.sampleRate = e->getDoubleAttribute ("sampleRate");

            MemoryBlock block;
            if (block.fromBase64Encoding (e->getAllSubText().trim()) && block.getSize() % sizeof (float) == 0)
            {
                p.magnitudes.resize (block.getSize() / sizeof (float));
                std::memcpy (p.magnitudes.data(), block.getData(), block.getSize());
            }

            if (p.isValid())
                loaded[(size_t) ch] = std::move (p);
        }

        xml->removeChildElement (profilesXml, true);
    }

    params.replaceState (ValueTree::fromXml (*xml));
    presets().stateRestored();
    savedProfiles = loaded;

    if (prepared)
        for (size_t ch = 0; ch < denoisers.size(); ++ch)
        {
            if (savedProfiles[ch].isValid())
                denoisers[ch].setProfile (savedProfiles[ch]);
            else
                denoisers[ch].clearProfile();
        }
}

//==============================================================================
//--- Presets / Programme (wie kit/PbPlugin.cpp) ----------------------------------
pb::PresetManager& VocalDenoiseProcessor::presets()
{
    if (presetManager == nullptr)
        presetManager = std::make_unique<pb::PresetManager> (params, getFactoryPresets(), String (JucePlugin_Name));
    return *presetManager;
}

int VocalDenoiseProcessor::getNumPrograms()
{
    return 1 + (int) presets().getFactoryPresets().size();
}

int VocalDenoiseProcessor::getCurrentProgram()
{
    auto& p = presets();
    if (p.currentIsUser())
        return 0;
    const auto& list = p.getFactoryPresets();
    for (size_t i = 0; i < list.size(); ++i)
        if (list[i].name == p.getCurrentName() && list[i].category == p.getCurrentCategory())
            return (int) i + 1;
    return 0;
}

void VocalDenoiseProcessor::setCurrentProgram (int index)
{
    // Gleiches Programm nicht neu laden: manche Hosts melden das Programm nach dem Laden eines Projekts
    // noch einmal - das würde verstellte Werte auf das Preset zurücksetzen.
    if (index == getCurrentProgram() && ! presets().currentIsUser())
        return;
    if (index <= 0) presets().loadDefault();
    else            presets().loadFactory (index - 1);
}

const String VocalDenoiseProcessor::getProgramName (int index)
{
    if (index <= 0)
        return pb::tr ("Standard");
    const auto& list = presets().getFactoryPresets();
    if (! isPositiveAndBelow (index - 1, (int) list.size()))
        return {};
    const auto& p = list[(size_t) index - 1];
    return pb::programName (p.category, p.name);
}

AudioProcessorEditor* VocalDenoiseProcessor::createEditor()
{
    return new pb::frame::Framed<VocalDenoiseEditor> (*this, pb::frame::Kind::gold);   // Goldrahmen (Vocal-Reihe)
}

AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new VocalDenoiseProcessor();
}
