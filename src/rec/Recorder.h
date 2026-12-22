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
//   <stem>.wav    um por faixa armada (canal de instrumento da faixa depois dos efeitos, antes do ganho), 24 bits;
//                 mono só para entrada mono. Todos do mesmo tamanho; o de instrumento alinhado amostra a amostra
//                 com o MIDI do canal
//   <stem>.mid    uma por faixa de instrumento: as notas que o instrumento daquela faixa recebeu (depois do mapeamento)
//   sessao.json   metadados (taxa, duração, perfil, kit, faixas gravadas, perdas)
struct TrackRecordSpec
{
    juce::String trackId, fileStem;   // stem já sanitizado e único (o Recorder recusa repetidos)
    int slot = 0;                     // faixa do motor (= índice da faixa na timeline; o canal de instrumento
                                      // gravado é o setTrackRecordSource dela)
    tl::Source source;
    juce::String plugin, profile, kit;   // faixa de instrumento: nome do plugin, perfil e kit dela (sessao.json)
};

class Recorder
{
public:
    struct Metadata
    {
        juce::String midiTiming;
        double bpm = 120.0;            // andamento do metrônomo (vai para o .mid e o sessao.json)
        int beatsPerBar = 4;
        int countInBars = 0;           // compassos de contagem antes de começar
        int inputCompensationSamples = 0;   // entradas: entrada + saída (+ ajuste fino), em amostras
        std::vector<TrackRecordSpec> tracks;   // faixas armadas (pelo menos uma)
    };

    struct Take
    {
        juce::File folder;
        std::vector<TakeEvent> events; // em segundos
        double durationSec = 0.0;
        int noteCount = 0;
        tl::SamplePos timelineStart = 0;                        // posição da timeline em que o take começa
        std::vector<std::pair<juce::String /*trackId*/, juce::File>> files;   // WAVs que saíram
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
    float getDiskFillLevel() const noexcept;

    const Take* getLastTake() const noexcept { return lastTake.get(); }

    std::function<void (const juce::String& message, bool isError)> onMessage;
    std::function<void()> onStateChanged;

    static juce::File defaultRecordingsDirectory();

    // Trocáveis nos testes: espaço livre (bytes) na pasta e stream de cada WAV (nulo = arquivo normal).
    std::function<juce::int64 (const juce::File&)> freeSpace = [] (const juce::File& f) { return f.getBytesFreeOnVolume(); };
    std::function<std::unique_ptr<juce::OutputStream> (const juce::File&)> openStream;

    // Entrada da interface com pico abaixo disto: avisa que o ganho está baixo.
    static constexpr float lowSignalDb = -24.0f;

private:
    void drainRecordedMidi();
    void finishRecording();
    void deleteTakeFiles();
    void setState (State s);
    void message (const juce::String& text, bool isError = false) { if (onMessage) onMessage (text, isError); }

    AudioEngine& engine;
    State state = State::idle;
    State finishingFrom = State::idle;

    // Gravação em andamento: writers[k] grava currentMeta.tracks[k].
    std::vector<std::unique_ptr<DiskWriter>> writers;
    std::vector<int> endPadding;   // silêncio que completa o fim de writers[k] (descartou mais do começo)
    std::vector<int> latencies;    // latência compensada de currentMeta.tracks[k] (sessao.json)
    void finishAllWriters();
    std::unique_ptr<juce::FileOutputStream> midiLog;   // diário das notas (TakeRecovery)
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
