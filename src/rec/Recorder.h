#pragma once

#include <juce_core/juce_core.h>

#include "engine/AudioEngine.h"
#include "rec/DiskWriter.h"
#include "rec/TakeFiles.h"
#include "timeline/Project.h"

#include <functional>
#include <memory>
#include <utility>
#include <vector>

namespace bb
{

// Orquestra a gravação na thread de mensagens (o AudioEngine faz a parte de tempo real).
//
// Cada gravação vai direto para a pasta do take indicada por quem chamou, com:
//   bateria.mid   notas que o plugin recebeu (depois do mapeamento), canal original
//   bateria.wav   saída do plugin, 24 bits estéreo, alinhada amostra a amostra com o .mid
//   sessao.json   metadados (taxa, duração, perfil, kit, perdas)
class Recorder
{
public:
    struct Metadata
    {
        juce::String profile, kit, plugin, midiTiming;
        double bpm = 120.0;            // andamento do metrônomo (vai para o .mid e o sessao.json)
        int beatsPerBar = 4;
        int countInBars = 0;           // compassos de contagem antes de começar
        int pluginLatencySamples = 0;
        bool recordChrome = false;     // gravar também o chrome.wav (captura ligada)
        juce::String chromeProcess;

        // Entradas da Behringer (F5): armadas para gravar, nome e compensação de latência.
        bool recordInput[maxRecordInputs] {};
        juce::String inputName[maxRecordInputs];
        int inputCompensationSamples = 0;   // entrada + saída (+ ajuste fino), em amostras
    };

    struct Take
    {
        juce::File folder;
        std::vector<TakeEvent> events; // em segundos
        double durationSec = 0.0;
        int noteCount = 0;
        tl::SamplePos timelineStart = 0;                        // posição da timeline em que o take começa
        std::vector<std::pair<tl::Source, juce::File>> files;   // WAVs que saíram
    };

    enum class State { idle, recording, finishing };

    explicit Recorder (AudioEngine&);
    ~Recorder();

    // Grava direto em `takeDir` (criada se não existir; recusada se já tiver arquivos), começando em
    // `timelineStart` na timeline.
    bool startRecording (const juce::File& takeDir, const Metadata&, tl::SamplePos timelineStart, juce::String& error);
    void stop();

    // Chamar ~30x/s: recolhe o MIDI gravado e finaliza quando a thread de áudio libera os recursos.
    void poll();

    State getState() const noexcept { return state; }
    bool isCountingIn() const noexcept { return state == State::recording && engine.getTransportState() == TransportState::countIn; }
    double getPositionSeconds() const;
    int getRecordingNoteCount() const noexcept { return liveNoteCount; }
    float getDiskFillLevel() const noexcept { return drumWriter != nullptr ? drumWriter->getFillLevel() : 0.0f; }

    const Take* getLastTake() const noexcept { return lastTake.get(); }
    bool loadLatestTake (const juce::File& recordingsDir); // ao abrir o app

    std::function<void (const juce::String& message, bool isError)> onMessage;
    std::function<void()> onStateChanged;

    static juce::File defaultRecordingsDirectory();

private:
    void drainRecordedMidi();
    void finishRecording();
    void deleteTakeFiles();
    void setState (State s);
    void message (const juce::String& text, bool isError = false) { if (onMessage) onMessage (text, isError); }

    AudioEngine& engine;
    State state = State::idle;
    State finishingFrom = State::idle;

    // Gravação em andamento
    std::unique_ptr<DiskWriter> drumWriter, chromeWriter;
    std::unique_ptr<DiskWriter> inputWriters[maxRecordInputs];
    void finishAllWriters();
    std::uint32_t chromeUnderrunsAtStart = 0;
    juce::File currentFolder;
    tl::SamplePos currentTimelineStart = 0;
    bool createdTakeDir = false;   // a pasta do take foi criada por esta gravação
    Metadata currentMeta;
    juce::Time startedAt;
    double recordSampleRate = 44100.0;
    std::vector<TimedMidi> recorded;
    int liveNoteCount = 0;
    std::uint32_t midiDroppedAtStart = 0;

    std::unique_ptr<Take> lastTake;
};

} // namespace bb
