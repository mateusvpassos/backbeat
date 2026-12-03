#pragma once

#include <juce_audio_devices/juce_audio_devices.h>
#include <juce_audio_processors/juce_audio_processors.h>

#include "capture/LoopbackStream.h"
#include "engine/DriftResampler.h"
#include "engine/LooperEngine.h"
#include "engine/MidiEvent.h"
#include "engine/PracticeEngine.h"
#include "mapping/MappingTable.h"
#include "timeline/Project.h"
#include "util/SeqLock.h"
#include "util/SpscQueue.h"

#include <atomic>
#include <memory>

namespace bb
{

class DiskWriter;
class TimelinePlayer;

enum class TransportState
{
    idle = 0,
    recording,
    playing,
    countIn     // contagem antes de gravar (metrônomo tocando, nada sendo gravado ainda)
};

// Origem ao vivo de um canal de faixa (o que "ouvir" soma na saída).
struct LiveSource
{
    tl::SourceKind kind = tl::SourceKind::none;
    int left = -1, right = -1;   // índice entre os canais de entrada ATIVOS; -1 = indisponível (right -1 = mono)
    int appSlot = -1;            // programa capturado (0..maxAppSources-1; -1 = sem captura)
};

// Programas capturados ao mesmo tempo (um LoopbackStream + DriftResampler por slot de programa).
constexpr int maxAppSources = 4;

// O que gravar e onde (writers podem ser nulos). Pertencem a quem pediu até takeResourcesReleased().
// Writer da faixa i = origem ao vivo do canal i antes do fader, travada no início da gravação.
struct RecordTargets
{
    DiskWriter* trackWriters[tl::maxTracks] {};   // nulo = faixa não grava
    int pluginLatency[tl::maxTracks] {};  // latência do instrumento de cada slot (só vale para faixa de instrumento)
    int inputCompensation = 0;  // entradas descartam mais isto: latência de entrada + saída (+ ajuste fino)
    int countInBeats = 0;       // tempos de contagem antes de começar (0 = grava na hora)
    tl::SamplePos timelineStart = 0;   // posição da timeline em que o take começa (cursor)
};

// Amostras que a faixa `slot` descarta do começo da gravação (`kinds[i]` = origem de cada slot; só contam
// os slots com writer):
//   instrumento = latência do próprio plugin (WAV alinhado ao MIDI que o slot recebeu);
//   entrada = inputCompensation + maior latência entre os instrumentos gravando ("como ouvido");
//   programa (e nenhuma) = essa mesma maior latência.
int maxRecordedInstrumentLatency (const RecordTargets&, const tl::SourceKind* kinds) noexcept;
int recordSkipFor (const RecordTargets&, const tl::SourceKind* kinds, int slot) noexcept;
// Mesma regra com os slots gravados dados direto (`recorded[i]` no lugar de trackWriters[i] != nullptr).
int recordSkipFor (const bool* recorded, const int* pluginLatency, int inputCompensation,
                   const tl::SourceKind* kinds, int slot) noexcept;

// Callback ASIO: recebe o MIDI das filas lock-free, roda o instrumento de cada faixa e manda pra saída.
//
// Regras da thread de áudio (audioDeviceIOCallbackWithContext):
//   - sem alocação, sem lock bloqueante, sem I/O;
//   - o instrumento de cada slot é protegido por um SpinLock usado só com tryLock: se a thread de
//     mensagens estiver trocando aquele instrumento, o slot sai em silêncio naquele bloco em vez de esperar.
class AudioEngine final : public juce::AudioIODeviceCallback
{
public:
    enum class MidiTiming
    {
        lowestLatency = 0, // nota entra no começo do próximo bloco (oscila até 1 buffer)
        steady = 1         // nota entra no ponto exato, com +1 buffer fixo de atraso
    };

    AudioEngine();
    ~AudioEngine() override;

    // ---- Instrumento por faixa (thread de mensagens) ----
    // Prepara o plugin (se o dispositivo estiver aberto) e troca o instrumento do slot de forma segura.
    // Devolve o anterior para ser destruído fora da thread de áudio (nulo = slot sem instrumento).
    std::unique_ptr<juce::AudioPluginInstance> setTrackInstrument (int slot, std::unique_ptr<juce::AudioPluginInstance>);
    juce::AudioPluginInstance* getTrackInstrument (int slot) const noexcept;
    // Dispositivo MIDI que o slot escuta (0 = teclado do PC e pads, 1..maxMidiInputs; -1 = nenhum).
    // O instrumento recebe MIDI com "ouvir" ligado ou armado (e gravando); soa só com "ouvir".
    void setTrackMidiInput (int slot, int device) noexcept;
    // Mapeamento aplicado ao MIDI que chega ao instrumento do slot (SeqLock por slot). Não vale para o
    // dispositivo 0: teclado do PC, pads e "testar" já mandam a nota do instrumento.
    // Trocar a entrada ou o mapeamento manda CC120/123 ao instrumento (o note-off viria por outro caminho).
    void setTrackMapping (int slot, const MappingTable&) noexcept;
    // Canais (bit c = canal c+1) cujas notas vindas do dispositivo MIDI o slot ignora (pads do Master25 na tela
    // Tocar viram pads, sem tocar o instrumento direto). Notas endereçadas e do dispositivo 0 passam sempre.
    // Mudar a máscara dispara pânico no slot.
    void setTrackBlockedNoteChannels (int slot, std::uint16_t channelMask) noexcept;
    int getTrackLatency (int slot) const noexcept;   // latência do instrumento do slot (0 sem instrumento)

    void setMidiTiming (MidiTiming t) noexcept   { midiTiming.store ((int) t); }
    MidiTiming getMidiTiming() const noexcept    { return (MidiTiming) midiTiming.load(); }

    void setOutputPair (int firstChannel) noexcept { outputPair.store (juce::jmax (0, firstChannel)); }
    int getOutputPair() const noexcept             { return outputPair.load(); }

    // ---- Canais de faixa (slot i = faixa i da timeline): só afetam o que você ouve ----
    // Cada canal soma a reprodução do slot e, com "ouvir", a origem ao vivo (entrada/programa/instrumento), com o
    // ganho da faixa (0 se muda, ou se há solo em outro canal). Atômicos por campo; lidos no começo do bloco.
    void setTrackSource (int slot, const LiveSource&) noexcept;
    void setTrackGain (int slot, float linear) noexcept;
    void setTrackMute (int slot, bool) noexcept;
    void setTrackSolo (int slot, bool) noexcept;
    void setTrackMonitor (int slot, bool) noexcept;
    void setTrackArmed (int slot, bool) noexcept;   // só o medidor: armada mostra a origem ao vivo
    // Pico desde a última leitura: origem ao vivo antes do fader quando armada, grava ou com "ouvir" (se disponível);
    // senão reprodução depois do fader.
    float takeTrackPeak (int slot) noexcept;
    bool takeTrackClip (int slot) noexcept;

    void setMasterGain (float g) noexcept        { masterGain.store (g); }

    // Clip: pico >= 0 dBFS desde a última leitura.
    float takeMasterPeakLeft() noexcept      { return masterPeakL.exchange (0.0f); }
    float takeMasterPeakRight() noexcept     { return masterPeakR.exchange (0.0f); }
    bool takeMasterClip() noexcept           { return masterClip.exchange (false); }
    int getNumInputChannels() const noexcept { return numDeviceInputs.load(); }

    // ---- Metrônomo (F6): clique sintetizado na thread de áudio, não vai para a gravação ----
    // A grade é a timeline: o tempo 1 do compasso 1 cai na amostra 0 do projeto (metroPos = cursor).
    // A contagem toca o clique mesmo com o metrônomo desligado.
    void setMetronomeOn (bool on) noexcept       { metronomeOn.store (on); }
    void setTempo (double bpm) noexcept          { tempoBpm.store (juce::jlimit (20.0, 400.0, bpm)); }
    void setBeatsPerBar (int n) noexcept         { beatsPerBar.store (juce::jlimit (1, 16, n)); }
    void setMetronomeGain (float g) noexcept     { metronomeGain.store (g); }
    double getTempo() const noexcept             { return tempoBpm.load(); }
    int getBeatsPerBar() const noexcept          { return beatsPerBar.load(); }
    bool isMetronomeAudible() const noexcept     { return metronomeOn.load() || getTransportState() == TransportState::countIn; }
    // Último tempo que passou (contado desde a amostra 0 da timeline; negativo só na contagem antes do 0).
    std::int64_t getMetronomeBeat() const noexcept { return metronomeBeat.load(); }

    // Para todas as notas (CC120/CC123 em todos os canais) em todos os instrumentos.
    void panic();

    std::uint32_t getDroppedMidiCount() const noexcept { return droppedMidi.load(); }
    std::uint32_t getSkippedBlockCount() const noexcept { return skippedBlocks.load(); }

    double getSampleRate() const noexcept { return sampleRate.load(); }
    bool isDeviceRunning() const noexcept { return deviceRunning.load(); }
    int getBlockSize() const noexcept     { return blockSize.load(); }

    // ---- thread MIDI (único produtor desta fila): `e.device` diz de qual dispositivo veio ----
    void pushMidi (const MidiEvent& e) noexcept
    {
        if (! midiQueue.push (e))
            droppedMidi.fetch_add (1, std::memory_order_relaxed);
    }

    // ---- thread de mensagens (teclado do PC, botão "testar"): fila separada, também SPSC; dispositivo 0 ----
    void pushUiMidi (MidiEvent e) noexcept
    {
        e.device = 0;
        if (! uiMidiQueue.push (e))
        {
            droppedMidi.fetch_add (1, std::memory_order_relaxed);
            // perdeu uma nota endereçada (talvez um note-off): o slot solta tudo em vez de deixar nota presa
            if (juce::isPositiveAndBelow ((int) e.targetSlot, tl::maxTracks))
                instruments[e.targetSlot].panicRequest.store (true);
        }
    }
    void playNote (int note, int velocity, bool on) noexcept;   // teclado do PC e pads: dispositivo 0
    // Botão "testar" da janela de mapeamento: só o slot em audição recebe (qualquer entrada MIDI, sem mapeamento).
    void auditionNote (int note, int velocity, bool on) noexcept;
    // Slot que recebe as notas de auditionNote (a faixa editada na página Bateria; -1 = nenhum).
    void setAuditionSlot (int slot) noexcept { auditionSlot.store (juce::isPositiveAndBelow (slot, tl::maxTracks) ? slot : -1); }
    // Tela Tocar: nota (canal 1) ou mensagem curta só para o slot indicado, sem mapeamento e qualquer que seja a
    // entrada MIDI dele; chega se a faixa ouve ou está armada (como o resto do MIDI do slot). Slot inválido: ignorada.
    void pushTargetedNote (int slot, int note, int velocity, bool on) noexcept;
    void pushTargetedMessage (int slot, int status, int data1, int data2) noexcept;

    // ---- Transporte (pedidos da thread de mensagens; a thread de áudio aplica no começo do próximo bloco) ----
    //
    // Tocar: o cursor começa em `start` e anda até requestStop(); dá a volta no loop (setLoop).
    // Gravar: começa em `targets.timelineStart` (depois da contagem) e ignora o loop.
    // Com um TimelinePlayer ligado, o pedido já o posiciona (cue, com o mesmo loop do cursor) e ele passa a
    // tocar no bloco exato em que o transporte começa. Devolvem false (nada pedido) com a taxa do projeto
    // diferente da do dispositivo ou se o cue não encher a tempo.
    //
    // Gravar: cada `trackWriters[i]` recebe a origem ao vivo do canal i (antes do fader), travada no início:
    // instrumento = saída do plugin do slot, programa = saída do resampler (já no relógio do ASIO), entrada =
    // canais do dispositivo (mono = 1 canal). Sempre escreve (silêncio se a origem não existe ou sem plugin).
    // As notas que o instrumento de um slot gravando recebeu saem por popRecordedMidi() com o slot e a posição
    // em amostras desde o início da gravação (mesmo contador do áudio: alinhados amostra a amostra).
    // O começo descartado de cada faixa é recordSkipFor (quem gravou completa o fim com silêncio para
    // igualar os tamanhos).
    //
    // Os recursos (writers, eventos) pertencem a quem chamou e só podem ser liberados depois que
    // takeResourcesReleased() devolver true.
    bool requestRecord (const RecordTargets& targets);
    bool requestPlayFrom (tl::SamplePos start);
    void requestStop() noexcept;

    // Cursor da timeline. Ao parar (ou no fim da gravação) volta para onde o tocar/gravar começou;
    // setPlayhead só parado.
    tl::SamplePos getPlayhead() const noexcept { return playhead.load (std::memory_order_relaxed); }
    void setPlayhead (tl::SamplePos pos) noexcept;
    // Thread de mensagens: tocando (não gravando), começou antes de `end` e o cursor passou de `end`, fora
    // do trecho do loop ativo. Quem chama decide parar (o motor nunca para sozinho na thread de áudio).
    bool playbackReachedEnd (tl::SamplePos end) const noexcept;
    // Loop do cursor (mesma regra do TimelinePlayer: volta em `end` se ligado, end > start e cursor < end).
    // Só guarda: vale a partir do próximo requestPlayFrom, que copia o loop para o transporte e para o
    // player (cue). Nunca muda no meio da reprodução; a gravação nunca dá a volta.
    void setLoop (tl::SamplePos start, tl::SamplePos end, bool on) noexcept;

    // Taxa do projeto (0 = qualquer). Diferente da do dispositivo: não toca nem grava.
    void setExpectedSampleRate (int projectRate) noexcept { expectedSampleRate.store (juce::jmax (0, projectRate)); }
    bool sampleRateMatches() const noexcept;

    TransportState getTransportState() const noexcept { return (TransportState) transportState.load(); }
    bool takeResourcesReleased() noexcept             { return resourcesReleased.exchange (false); }
    std::uint64_t getTransportPosition() const noexcept { return transportPosition.load(); }

    bool popRecordedMidi (TimedMidi& e) noexcept { return recordedMidi.pop (e); }
    std::uint32_t getRecordedMidiDropped() const noexcept { return recordedMidiDropped.load(); }

    // ---- Programas capturados (slot 0..maxAppSources-1) ----
    // Troca o fluxo do slot (nulo = desligado). Thread de mensagens; ao voltar, a thread de áudio
    // garantidamente não usa mais o fluxo anterior daquele slot, que pode então ser destruído.
    void setAppStream (int appSlot, LoopbackStream* stream) noexcept;
    const DriftResampler& getAppResampler (int appSlot) const noexcept;

    // ---- Timeline ----
    // Liga o player (nulo = nenhum). Mesmo handshake do setAppStream: ao voltar, a thread de áudio não
    // está mais dentro do render do player anterior. prepare() e destruição só com o player desligado.
    void setTimelinePlayer (TimelinePlayer* player) noexcept;

    // ---- Looper ----
    // Toca depois dos canais de faixa (soma no mixBus) e recebe a origem ao vivo antes do fader do slot pedido
    // em setRecordSource. Com a timeline parada e o looper tocando, o metrônomo segue o relógio do looper
    // (tempo 1 na âncora); com a timeline andando, segue a timeline.
    LooperEngine& getLooper() noexcept { return looper; }

    // ---- Praticar ----
    // Relógio da música, banda e contagem: toca depois dos canais de faixa (soma no mixBus). O MIDI que o slot do
    // jogador (PracticeEngine::setPlayerSlot) recebe no bloco vai para PracticeEngine::capture (só quando o
    // instrumento do slot roda: ouvir ou armada, com plugin).
    PracticeEngine& getPractice() noexcept { return practice; }

    // ---- AudioIODeviceCallback ----
    void audioDeviceIOCallbackWithContext (const float* const* inputChannelData, int numInputChannels,
                                           float* const* outputChannelData, int numOutputChannels,
                                           int numSamples, const juce::AudioIODeviceCallbackContext&) override;
    void audioDeviceAboutToStart (juce::AudioIODevice* device) override;
    void audioDeviceStopped() override;

private:
    // Transporte para os instrumentos (BPM, compasso, posição, tocando): só lê atômicos, sem alocar nem travar.
    class EnginePlayHead final : public juce::AudioPlayHead
    {
    public:
        explicit EnginePlayHead (const AudioEngine& e) noexcept : engine (e) {}
        juce::Optional<PositionInfo> getPosition() const override;

    private:
        const AudioEngine& engine;
    };

    struct InstrumentSlot;
    void preparePlugin (juce::AudioPluginInstance& p, double sr, int bs);
    static void allocateSlotBuffer (InstrumentSlot&, int bs);
    void collectMidi (int numSamples, double blockStartSec);
    void renderInstruments (int numSamples) noexcept;
    void renderChunk (int slot, int startSample, int numSamples);
    void snapshotTracks() noexcept;
    void liveSignal (int slot, const LiveSource&, const float* const* inputs, int numInputs,
                     const float*& left, const float*& right) const noexcept;
    void recordTracks (const float* const* inputs, int numInputs, int numSamples) noexcept;
    void mixTracks (const float* const* inputs, int numInputs, int numSamples) noexcept;
    void processMaster (float* const* outputs, int numOutputs, int numSamples) noexcept;
    void renderMetronome (int numSamples) noexcept;
    void renderLooper (const float* const* inputs, int numInputs, int numSamples) noexcept;
    void beginRecording() noexcept;
    static void storePeak (std::atomic<float>& target, float value) noexcept;

    // Transporte (thread de áudio)
    void applyTransportRequest (int numSamples);
    void renderTimeline (int numSamples) noexcept;
    void advanceTransport (int numSamples) noexcept;
    void captureRecordedMidi (int slot, int chunkStart);
    void endTransport();
    void processApps (int numSamples) noexcept;

    // ---- instrumentos (um por slot de faixa) ----
    struct InstrumentSlot
    {
        juce::SpinLock lock;                                  // thread de áudio: só tryLock
        std::unique_ptr<juce::AudioPluginInstance> plugin;
        juce::AudioBuffer<float> buffer;                      // processBlock (canais do plugin)
        int bufferChannels = 2;
        std::atomic<int> midiInput { -1 };
        std::atomic<std::uint16_t> blockedNoteChannels { 0 };   // notas do dispositivo nesses canais: ignoradas
        SeqLock<MappingTable> mapping { MappingTable::identity() };
        std::atomic<bool> panicRequest { false };   // entrada/mapeamento mudou: notas seguradas não fecham mais
        // Só a thread de áudio:
        bool panicPending = false;      // CC120/123 na próxima vez que o instrumento rodar
        bool wasActive = false;
        bool rendered = false;          // canais do slot no instrumentBus valem neste bloco
    };
    EnginePlayHead engineHead { *this };   // antes dos slots: os instrumentos guardam o ponteiro
    InstrumentSlot instruments[tl::maxTracks];
    juce::AudioBuffer<float> instrumentBus;   // saída crua do instrumento do slot i nos canais 2i, 2i+1

    // MIDI do bloco, recolhido das filas uma vez e distribuído aos slots (só a thread de áudio).
    struct BlockMidi
    {
        std::uint8_t data[3] {};
        std::uint8_t size = 0;
        std::uint8_t device = 0;
        bool audition = false;
        std::int8_t targetSlot = -1;
        int offset = 0;
    };
    static constexpr int maxBlockMidi = 1024 + 256;
    BlockMidi blockMidi[maxBlockMidi];
    int numBlockMidi = 0;

    SpscQueue<MidiEvent, 1024> midiQueue;
    SpscQueue<MidiEvent, 256> uiMidiQueue;
    juce::MidiBuffer midiBuffer, chunkMidi;   // MIDI do slot sendo processado (bloco inteiro / pedaço)
    std::atomic<bool> panicRequested { false };
    std::atomic<int> auditionSlot { -1 };

    std::atomic<double> sampleRate { 0.0 };
    std::atomic<int> blockSize { 0 };
    std::atomic<bool> deviceRunning { false };

    std::atomic<int> midiTiming { (int) MidiTiming::lowestLatency };
    std::atomic<int> outputPair { 0 };
    std::atomic<std::uint32_t> droppedMidi { 0 }, skippedBlocks { 0 };

    // ---- canais de faixa ----
    struct TrackChannel
    {
        SeqLock<LiveSource> source;     // publicado inteiro: a thread de áudio nunca vê tipo novo com canais velhos
        std::atomic<float> gain { 1.0f };
        std::atomic<bool> mute { false }, solo { false }, monitor { false }, armed { false };
        std::atomic<float> peak { 0.0f };
        std::atomic<bool> clip { false };
    };
    struct TrackBlock   // fotografia do canal no começo do bloco (só a thread de áudio)
    {
        float gain = 0.0f;
        bool live = false;              // "ouvir" ligado numa origem que dá para ouvir
        bool armed = false;             // armada com origem: o medidor mostra a origem ao vivo
        LiveSource source;
    };
    TrackChannel trackChannels[tl::maxTracks];
    TrackBlock trackBlocks[tl::maxTracks];
    std::atomic<float> masterGain { 1.0f };
    std::atomic<float> masterPeakL { 0.0f }, masterPeakR { 0.0f };
    std::atomic<bool> masterClip { false };
    std::atomic<int> numDeviceInputs { 0 };
    juce::AudioBuffer<float> mixBus;         // soma de tudo antes do master
    juce::AudioBuffer<float> slotBus;        // reprodução crua: slot i nos canais 2i, 2i+1
    bool timelineRendered = false;           // slotBus válido neste bloco (só a thread de áudio)

    // ---- transporte ----
    enum Request { reqNone = 0, reqRecord, reqPlay, reqStop };
    std::atomic<int> pendingRequest { reqNone };
    std::atomic<int> transportState { (int) TransportState::idle };
    std::atomic<bool> resourcesReleased { false };
    std::atomic<std::uint64_t> transportPosition { 0 };

    // Preenchidos pela thread de mensagens ANTES de publicar o pedido (release/acquire em pendingRequest).
    RecordTargets requestedTargets;
    tl::SamplePos requestedPlayStart = 0;
    tl::SamplePos requestedLoopStart = 0, requestedLoopEnd = 0;
    bool requestedLoopOn = false;

    // Cursor e loop
    std::atomic<tl::SamplePos> playhead { 0 };
    std::atomic<tl::SamplePos> transportOrigin { 0 };   // início do último tocar/gravar (endTransport volta para cá)
    std::atomic<tl::SamplePos> loopStart { 0 }, loopEnd { 0 };
    std::atomic<bool> loopOn { false };
    std::atomic<int> expectedSampleRate { 0 };
    tl::SamplePos playPos = 0;            // só a thread de áudio (enquanto toca/grava)
    tl::SamplePos transportLoopStart = 0, transportLoopEnd = 0;   // loop copiado no início (thread de áudio)
    bool transportLoopOn = false;

    // Só a thread de áudio mexe nestes.
    std::uint64_t sampleCounter = 0;      // amostras desde que o dispositivo abriu
    std::uint64_t transportStart = 0;     // sampleCounter no início da gravação/reprodução
    DiskWriter* activeTrackWriters[tl::maxTracks] {};
    LiveSource recordSources[tl::maxTracks];   // origem travada no início da gravação
    int recordSkipRemaining[tl::maxTracks] {};

    // ---- Programas ----
    std::atomic<LoopbackStream*> appStreams[maxAppSources] {};
    std::atomic<bool> appInUse[maxAppSources] {};
    DriftResampler appResamplers[maxAppSources];
    juce::AudioBuffer<float> appBuffer;      // o bloco inteiro: programa k nos canais 2k, 2k+1
    int appChunk = 0;                        // maior pedaço que o resampler processa de uma vez

    // ---- Timeline ----
    std::atomic<TimelinePlayer*> timelinePlayer { nullptr };
    std::atomic<bool> timelineInUse { false };

    // ---- Looper ----
    LooperEngine looper;
    int looperRecordSlot = -1;          // só a thread de áudio: slot que o looper grava neste bloco (-1 = nenhum)

    // ---- Praticar ----
    PracticeEngine practice;

    // ---- metrônomo ----
    std::atomic<bool> metronomeOn { false };
    std::atomic<double> tempoBpm { 120.0 };
    std::atomic<int> beatsPerBar { 4 };
    std::atomic<float> metronomeGain { 0.5f };
    std::atomic<std::int64_t> metronomeBeat { 0 };
    juce::AudioBuffer<float> clickAccent, clickBeat; // alocados em audioDeviceAboutToStart
    // Só a thread de áudio:
    std::int64_t metroPos = 0;          // = cursor enquanto toca/grava (antes do take durante a contagem)
    double metroSamplesPerBeat = 0.0;
    bool metroWasAudible = false;
    const float* clickData = nullptr;
    int clickPos = 0, clickLength = 0;
    std::int64_t countInRemaining = 0;

    SpscQueue<TimedMidi, 8192> recordedMidi;
    std::atomic<std::uint32_t> recordedMidiDropped { 0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AudioEngine)
};

} // namespace bb
