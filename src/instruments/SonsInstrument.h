#pragma once

#include "instruments/BuiltinInstrument.h"
#include "instruments/FxChain.h"
#include "instruments/SampleLibrary.h"
#include "instruments/SynthPresets.h"
#include "instruments/SynthVoice.h"

#include <array>
#include <atomic>
#include <memory>

namespace bb::inst
{

// Knobs da tela Tocar, todos 0..1 (padrões do Overtone).
struct Knobs
{
    float cutoff = .5f, reso = .15f, attack = .5f, release = .5f, reverb = .25f, delay = 0, vibrato = 0;
};

// "Sons Backbeat": o sintetizador do Overtone (27 sons; os 9 gravados tocam amostras da SampleLibrary, e o
// fallback sintetizado enquanto elas não carregam). 32 vozes (rouba a mais antiga), pitch bend ±200 cents, mod wheel e knob de vibrato (× 45
// cents), CC64 sustain, CC120/123 soltam tudo. Reverb + delay sincronizado ao BPM do AudioPlayHead.
class SonsInstrument final : public BuiltinInstrument
{
public:
    static constexpr int maxVoices = 32;

    explicit SonsInstrument (std::shared_ptr<SampleLibrary> samples = SampleLibrary::shared());

    void setPreset (const juce::String& id);      // thread de mensagens; vale no próximo note-on (pede as amostras)
    juce::String getPresetId() const;
    // Estado (base64, formato de getStateInformation/PluginHost::setStateBase64) só com o som; knobs no padrão.
    static juce::String presetStateBase64 (const juce::String& presetId);
    void setKnobs (const Knobs&);                 // atômicos; lidos no bloco
    Knobs getKnobs() const;

    int getActiveVoiceCount() const noexcept { return activeVoices.load (std::memory_order_relaxed); }

    void prepareToPlay (double sampleRate, int maximumExpectedSamplesPerBlock) override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    double getTailLengthSeconds() const override { return 3.0; }

    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

private:
    void handleMidi (const juce::uint8* data, int size);
    void noteOn (int note, int velocity);
    void noteOff (int note);
    void releaseAll();
    void renderChunk (float* left, float* right, int numSamples);

    const std::shared_ptr<SampleLibrary> samples;
    std::atomic<int> presetIndex { 0 };
    std::atomic<float> cutoff { .5f }, reso { .15f }, attack { .5f }, release { .5f },
                       reverb { .25f }, delay { 0.0f }, vibrato { 0.0f };
    std::atomic<int> activeVoices { 0 };
    std::atomic<float> pendingVib { -1.0f };   // vibrato do som escolhido em setPreset (-1 = nada novo)

    // thread de áudio
    double sr = 48000.0;
    std::array<SynthVoice, maxVoices> voices;
    std::uint64_t nextAge = 1;
    bool sustainPedal = false;
    float bendCents = 0, bendTarget = 0, bendCoef = 0;
    float wheel = 0, presetVib = 0, vibDepth = 0, vibCoef = 0;
    double lfoPhase = 0;
    float attackMul = 1, releaseMul = 1;
    VoiceControls controls;
    FxChain fx;

    float mono[FxChain::maxChunk] {}, pitch[FxChain::maxChunk] {};
};

} // namespace bb::inst
