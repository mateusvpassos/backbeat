#pragma once

#include "instruments/BuiltinInstrument.h"
#include "instruments/DrumSynth.h"
#include "instruments/SampleLibrary.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>

namespace bb::inst
{

enum class Kit { acustico, eletronico, b808, lofi };

// "Bateria Backbeat" (builtin:bateria): as 23 peças do Overtone em 4 kits. Acústico = amostras (cai no som
// sintetizado enquanto não carregam), Eletrônico e 808 = sintetizados, Lo-fi = amostras → tanh em 12 degraus
// → passa-baixa 2600 Hz. Mapa GM (gmNoteFor); one-shot (ignora note-off); o chimbal fechado e o do pé cortam o
// aberto. Seleção por força no bumbo/caixa, round robin nas outras, ±0,75% de taxa aleatória, ganho 0,85.
class DrumKitInstrument final : public BuiltinInstrument
{
public:
    static constexpr int maxVoices = 24;

    explicit DrumKitInstrument (std::shared_ptr<SampleLibrary> samples = SampleLibrary::shared());
    ~DrumKitInstrument() override;

    void setKit (Kit);   // vale no próximo note-on (pede as amostras se o kit usa)
    Kit getKit() const;
    static juce::String kitStateBase64 (Kit);   // estado salvo de um kit (para escolher o kit antes de o plugin carregar)

    void seedRandom (std::uint32_t seed);   // teste: torna a variação de taxa e o ruído reproduzíveis
    int getActiveVoiceCount() const noexcept { return activeVoices.load (std::memory_order_relaxed); }

    void prepareToPlay (double sampleRate, int maximumExpectedSamplesPerBlock) override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    double getTailLengthSeconds() const override { return 2.0; }

    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

private:
    static constexpr int chunk = 256;
    static constexpr int maxZonesPerDrum = 4;

    class Voice;

    void handleMidi (const juce::uint8* data, int size);
    void noteOn (int note, int velocity);
    void refreshZones();
    void renderChunk (float* left, float* right, int numSamples);
    std::uint32_t nextRandom() noexcept;

    const std::shared_ptr<SampleLibrary> samples;
    std::atomic<int> kit { (int) Kit::acustico };
    std::atomic<std::uint32_t> pendingSeed { 0 };

    // thread de áudio
    double sr = 48000.0;
    std::unique_ptr<Voice[]> voices;
    std::uint64_t nextAge = 1;
    std::uint32_t rng = 0x9e3779b9u;
    std::atomic<int> activeVoices { 0 };

    const std::vector<Zone>* zonesBuiltFor = nullptr;
    std::array<std::array<const Zone*, maxZonesPerDrum>, numDrums> zoneTable {};
    std::array<int, numDrums> zoneCount {}, roundRobin {};

    Biquad lofiFilter;
    float dry[chunk] {}, lofi[chunk] {}, scratch[chunk] {};
};

int gmNoteFor (const juce::String& drumId);      // 36 → kick...; ghost = 38; -1 se o id não existe
juce::String drumIdForNote (int note);           // inverso (38 → snare); vazio se a nota não tem peça

} // namespace bb::inst
