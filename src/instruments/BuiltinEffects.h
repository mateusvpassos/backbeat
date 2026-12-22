#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include <atomic>
#include <functional>
#include <memory>
#include <vector>

namespace bb::inst
{

// Ajuste de um efeito embutido (vira um knob na janela). `choices` = valores discretos com nome (0, 1, 2...).
struct EffectParam
{
    const char* id;
    const wchar_t* name;
    float min, max, def;
    float mid;                 // valor no meio do curso do knob
    const wchar_t* unit;
    int decimals = 0;
    std::vector<const wchar_t*> choices = {};
};

// Efeito embutido: estéreo → estéreo, sem latência. Os ajustes são atômicos (a janela escreve, a thread de áudio lê);
// o estado é um XML com os ids. O motor e o rack usam como qualquer efeito VST3.
class BuiltinEffect : public juce::AudioPluginInstance
{
public:
    BuiltinEffect (juce::String name, juce::String identifier, std::vector<EffectParam> params);

    const std::vector<EffectParam>& getParams() const noexcept { return params; }
    float getValue (int index) const noexcept { return values[(size_t) index].load (std::memory_order_relaxed); }
    void setValue (int index, float v) noexcept;
    const juce::String& getIdentifier() const noexcept { return identifier; }

    // A janela com knobs mora em ui/ (os testes não a ligam); vazio = sem janela própria.
    static std::function<juce::AudioProcessorEditor* (BuiltinEffect&)> editorFactory;

    void fillInPluginDescription (juce::PluginDescription&) const override;
    const juce::String getName() const override { return name; }
    bool isBusesLayoutSupported (const BusesLayout&) const override;
    double getTailLengthSeconds() const override { return 0.0; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    juce::AudioProcessorEditor* createEditor() override { return editorFactory ? editorFactory (*this) : nullptr; }
    bool hasEditor() const override { return editorFactory != nullptr; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}
    void releaseResources() override {}
    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) final;

protected:
    virtual void process (float* left, float* right, int numSamples) noexcept = 0;

private:
    const juce::String name, identifier;
    const std::vector<EffectParam> params;
    std::vector<std::atomic<float>> values;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (BuiltinEffect)
};

// Medição que a janela mostra: compressor = quanto está abaixando (dB).
class CompressorMeter
{
public:
    virtual ~CompressorMeter() = default;
    virtual float takeReductionDb() noexcept = 0;
};

// Afinador: o som passa direto. A janela chama readPitch() (thread de mensagens).
class PitchSource
{
public:
    virtual ~PitchSource() = default;
    virtual double readPitch() = 0;   // Hz; 0 = nada tocando
};

bool isBuiltinEffect (const juce::String& path);
juce::String builtinEffectName (const juce::String& path);   // "" se não é efeito embutido
std::unique_ptr<BuiltinEffect> createBuiltinEffect (const juce::String& path);

} // namespace bb::inst
