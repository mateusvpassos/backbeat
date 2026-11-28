#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

namespace bb::inst
{

// Base dos instrumentos embutidos (Sons Backbeat, Bateria Backbeat): plugin interno sem janela, saída estéreo
// sem entrada, recebe MIDI. O InstrumentRack cria pelo caminho (fileOrIdentifier, ex. "builtin:sons") e o
// motor usa como qualquer VST3 (prepareToPlay/processBlock/get/setStateInformation).
class BuiltinInstrument : public juce::AudioPluginInstance
{
public:
    BuiltinInstrument (juce::String name, juce::String identifier);

    void fillInPluginDescription (juce::PluginDescription&) const override;
    const juce::String getName() const override { return name; }

    bool isBusesLayoutSupported (const BusesLayout&) const override;
    double getTailLengthSeconds() const override { return 0.0; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    juce::AudioProcessorEditor* createEditor() override { return nullptr; }
    bool hasEditor() const override { return false; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void releaseResources() override {}

    const juce::String& getIdentifier() const noexcept { return identifier; }

private:
    const juce::String name, identifier;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (BuiltinInstrument)
};

} // namespace bb::inst
