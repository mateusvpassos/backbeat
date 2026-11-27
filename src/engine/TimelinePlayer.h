#pragma once

#include <juce_audio_formats/juce_audio_formats.h>

#include "timeline/Project.h"

#include <array>
#include <atomic>
#include <map>
#include <memory>
#include <optional>
#include <vector>

namespace bb
{

struct PlannedClip { juce::File file; tl::SamplePos start = 0, offset = 0, length = 0; };

struct PlaybackPlan
{
    std::array<std::vector<PlannedClip>, tl::maxTracks> slots;
};

PlaybackPlan makePlan (const tl::Project&, const juce::File& audioDir);   // faixa i -> slot i; clipes missing ficam fora

// Toca a timeline: uma thread de leitura (dona dos AudioFormatReader) mistura os clipes de cada slot e
// escreve em filas lock-free (AbstractFifo, 1 s estéreo por slot); render() só lê dessas filas.
//   - Todos os slots andam juntos (mesma posição de escrita); o render tira o mesmo número de amostras de
//     todos, então os slots nunca se desalinham, nem num underrun.
//   - O plano passa da thread de mensagens para a de leitura sob planLock; a thread de áudio nunca toca
//     em lock nenhum. fillLock serializa quem escreve nas filas (thread de leitura, cue, fillNowForTests).
//   - cue() liga `cueing`, espera o render que estiver em andamento sair (handshake seq_cst com
//     `rendering`) e só então zera as filas; enquanto isso o render devolve silêncio sem ler as filas.
class TimelinePlayer final : private juce::Thread
{
public:
    TimelinePlayer();
    ~TimelinePlayer() override;

    // ---- thread de mensagens ----
    void prepare (double sampleRate, int maxBlockSize);   // com o motor parado
    void setPlan (PlaybackPlan);
    // Loop do transporte (o AudioEngine passa o mesmo que usa no cursor). Só vale a partir do próximo cue().
    void setTransportLoop (tl::SamplePos start, tl::SamplePos end, bool on);
    bool cue (tl::SamplePos startPos, int timeoutMs = 500);
    void setRunning (bool) noexcept;

    // ---- thread de áudio ----
    void render (juce::AudioBuffer<float>& mixBus, int numSamples) noexcept;
    void setSlotGain (int slot, float linear) noexcept;
    void setSlotMute (int slot, bool) noexcept;
    void setSlotSolo (int slot, bool) noexcept;
    float takeSlotPeak (int slot) noexcept;
    std::int64_t getUnderruns() const noexcept;

    void fillNowForTests();

private:
    struct SlotControl
    {
        std::atomic<float> gain { 1.0f }, peak { 0.0f };
        std::atomic<bool> mute { false }, solo { false };
    };

    struct Loop { tl::SamplePos start = 0, end = 0; bool on = false; };

    void run() override;
    void fillAvailable();                  // com fillLock
    void adoptPendingPlan();               // com fillLock
    void writeChunk (int numSamples);      // com fillLock
    int minReady() const noexcept;
    int minFree() const noexcept;

    // filas (tamanho fixo depois do prepare)
    int capacity = 0;
    std::array<std::unique_ptr<juce::AbstractFifo>, tl::maxTracks> fifos;
    juce::AudioBuffer<float> rings;        // canais 2*slot e 2*slot+1
    double sampleRate = 48000.0;

    std::array<SlotControl, tl::maxTracks> controls;
    std::atomic<std::int64_t> underruns { 0 };
    std::atomic<tl::SamplePos> deficit { 0 };   // amostras que faltaram num underrun (render descarta depois; cue zera)
    std::atomic<bool> running { false }, cueing { false }, rendering { false }, hasPlan { false };

    Loop requestedLoop;                    // só a thread de mensagens

    // plano pendente (thread de mensagens -> leitura)
    juce::CriticalSection planLock;
    std::optional<PlaybackPlan> pendingPlan;

    // estado da escrita (só com fillLock)
    juce::CriticalSection fillLock;
    juce::AudioFormatManager formats;
    PlaybackPlan plan;
    std::map<juce::String, std::unique_ptr<juce::AudioFormatReader>> readers;
    tl::SamplePos writePos = 0;
    Loop loop;                             // aplicado no cue()
    juce::AudioBuffer<float> mixChunk, readChunk;

    JUCE_DECLARE_NON_COPYABLE (TimelinePlayer)
};

} // namespace bb
