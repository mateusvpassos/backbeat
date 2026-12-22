#pragma once

#include <juce_audio_devices/juce_audio_devices.h>
#include <juce_audio_processors/juce_audio_processors.h>

#include "capture/LoopbackStream.h"
#include "engine/DriftResampler.h"
#include "engine/LooperEngine.h"
#include "engine/MidiEvent.h"
#include "timeline/MidiClip.h"
#include "engine/OutputLimiter.h"
#include "engine/PracticeEngine.h"
#include "mapping/MappingTable.h"
#include "timeline/Project.h"
#include "util/SeqLock.h"
#include "util/SpscQueue.h"

#include <array>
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

// Entrada ao vivo de um canal de instrumento (instrument = MIDI -> plugin; input = canais; app = programa).
struct LiveSource
{
    tl::SourceKind kind = tl::SourceKind::none;
    int left = -1, right = -1;   // índice entre os canais de entrada ATIVOS; -1 = indisponível (right -1 = mono)
    int appSlot = -1;            // programa capturado (0..maxAppSources-1; -1 = sem captura)
};

// Programas capturados ao mesmo tempo (um LoopbackStream + DriftResampler por slot de programa).
constexpr int maxAppSources = 4;

// O que gravar e onde (writers podem ser nulos). Pertencem a quem pediu até takeResourcesReleased().
// Writer da faixa i = sinal do canal de instrumento que a faixa grava (setTrackRecordSource), depois dos efeitos e
// antes do ganho/ouvir; o canal é travado no início da gravação.
struct RecordTargets
{
    DiskWriter* trackWriters[tl::maxTracks] {};   // nulo = faixa não grava
    int latency[tl::maxTracks] {};  // latência do canal de instrumento de cada faixa (getInstrumentLatency)
    int inputCompensation = 0;  // entradas descartam mais isto: latência de entrada + saída (+ ajuste fino)
    int countInBeats = 0;       // tempos de contagem antes de começar (0 = grava na hora)
    tl::SamplePos timelineStart = 0;   // posição da timeline em que o take começa (cursor)
};

// Amostras que a faixa `slot` descarta do começo da gravação (`kinds[i]` = entrada do canal de instrumento da
// faixa i; `latency[i]` = latência desse canal: instrumento + efeitos ligados; só contam as faixas com writer):
//   instrumento (MIDI) = a própria latência (WAV alinhado ao MIDI que o canal recebeu);
//   entrada = inputCompensation + maior latência entre os instrumentos MIDI gravando ("como ouvido") + a dos
//   próprios efeitos;
//   programa (e nenhuma) = essa mesma maior latência + a dos próprios efeitos.
int maxRecordedInstrumentLatency (const RecordTargets&, const tl::SourceKind* kinds) noexcept;
int recordSkipFor (const RecordTargets&, const tl::SourceKind* kinds, int slot) noexcept;
// Mesma regra com as faixas gravadas dadas direto (`recorded[i]` no lugar de trackWriters[i] != nullptr). Serve
// também indexada por canal de instrumento (looper): os vetores têm tl::maxTracks == tl::maxInstruments posições.
int recordSkipFor (const bool* recorded, const int* latency, int inputCompensation,
                   const tl::SourceKind* kinds, int slot) noexcept;
static_assert (tl::maxTracks == tl::maxInstruments, "recordSkipFor indexa faixas e canais com o mesmo tamanho");

// Callback ASIO: recebe o MIDI das filas lock-free, roda os canais de instrumento (entrada ao vivo -> plugin de
// instrumento -> efeitos -> volume/ouvir), soma a reprodução das faixas e manda pra saída.
//
// Regras da thread de áudio (audioDeviceIOCallbackWithContext):
//   - sem alocação, sem lock bloqueante, sem I/O;
//   - o plugin de instrumento e cada efeito de um canal têm um SpinLock usado só com tryLock: trocando o
//     instrumento, o canal sai em silêncio naquele bloco; trocando um efeito, o sinal passa direto por ele.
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

    // ---- Canais de instrumento c (0..tl::maxInstruments-1; thread de mensagens) ----
    // Entrada ao vivo do canal (tipo + canais ativos / slot de programa). SeqLock: o áudio nunca vê tipo novo com
    // canais velhos.
    void setInstrumentInput (int c, const LiveSource&) noexcept;
    // Prepara o plugin (se o dispositivo estiver aberto) e troca de forma segura o instrumento (MIDI -> áudio) ou o
    // efeito `index` (0..tl::maxEffects-1, em série na ordem dos índices; nulo = vaga vazia, pulada). Devolvem o
    // anterior para ser destruído fora da thread de áudio.
    std::unique_ptr<juce::AudioPluginInstance> setInstrumentPlugin (int c, std::unique_ptr<juce::AudioPluginInstance>);
    std::unique_ptr<juce::AudioPluginInstance> setInstrumentEffect (int c, int index, std::unique_ptr<juce::AudioPluginInstance>);
    juce::AudioPluginInstance* getInstrumentPlugin (int c) const noexcept;
    juce::AudioPluginInstance* getInstrumentEffect (int c, int index) const noexcept;
    void setInstrumentEffectBypass (int c, int index, bool) noexcept;   // desligado = pulado (não conta na latência)
    void setInstrumentGain (int c, float linear) noexcept;   // só o som ao vivo (a gravação é antes do ganho)
    void setInstrumentPan (int c, float pan) noexcept;       // -1..1, só o som ao vivo
    void setInstrumentMonitor (int c, bool) noexcept;        // "ouvir": o canal soa no mixBus
    // Dispositivo MIDI que o canal escuta (0 = teclado do PC e pads, 1..maxMidiInputs; -1 = nenhum).
    // O canal roda (recebe MIDI) com "ouvir", armado por alguma faixa (setTrackRecordSource + setTrackArmed),
    // gravando, como origem do looper ou do jogador do Praticar; soa só com "ouvir".
    void setInstrumentMidiInput (int c, int device) noexcept;
    // Mapeamento aplicado ao MIDI que chega ao instrumento do canal (SeqLock por canal). Não vale para o
    // dispositivo 0: teclado do PC, pads e "testar" já mandam a nota do instrumento.
    // Trocar a entrada ou o mapeamento manda CC120/123 ao instrumento (o note-off viria por outro caminho).
    void setInstrumentMapping (int c, const MappingTable&) noexcept;
    // Canais MIDI (bit k = canal k+1) cujas notas vindas do dispositivo o canal ignora (pads do Master25 na tela
    // Tocar viram pads, sem tocar o instrumento direto). Notas endereçadas e do dispositivo 0 passam sempre.
    // Mudar a máscara dispara pânico no canal.
    void setInstrumentBlockedNoteChannels (int c, std::uint16_t channelMask) noexcept;
    // Pico do sinal do canal (depois dos efeitos, antes do ganho) desde a última leitura; 0 se o canal não roda.
    float takeInstrumentPeak (int c) noexcept;
    // Latência do canal: plugin de instrumento + efeitos ligados (0 sem plugins). O que a gravação descarta.
    int getInstrumentLatency (int c) const noexcept;

    void setMidiTiming (MidiTiming t) noexcept   { midiTiming.store ((int) t); }
    MidiTiming getMidiTiming() const noexcept    { return (MidiTiming) midiTiming.load(); }

    void setOutputPair (int firstChannel) noexcept { outputPair.store (juce::jmax (0, firstChannel)); }
    int getOutputPair() const noexcept             { return outputPair.load(); }

    // ---- Faixas t (= faixa t da timeline): reprodução dos clipes + gravação ----
    // Ganho/mudo/solo valem para a reprodução (o solo nunca cala o som ao vivo dos instrumentos). Armar só liga o
    // medidor (mostra o canal de instrumento gravado) e faz o canal rodar; a gravação usa os writers do pedido.
    void setTrackRecordSource (int t, int instrumentChannel) noexcept;   // -1 = nenhum
    int getTrackRecordSource (int t) const noexcept;
    void setTrackGain (int t, float linear) noexcept;
    void setTrackPan (int t, float pan) noexcept;        // -1..1
    // Grava notas (o áudio não é usado): os clipes de notas do mesmo instrumento continuam tocando durante o take.
    // Sem isto o canal gravado cala os clipes dele, para não entrarem no áudio.
    void setTrackRecordsNotes (int t, bool) noexcept;
    void setTrackMute (int t, bool) noexcept;
    void setTrackSolo (int t, bool) noexcept;
    void setTrackArmed (int t, bool) noexcept;
    // Pico desde a última leitura: armada ou gravando = canal de instrumento gravado (antes do ganho, se rodando);
    // senão reprodução depois do fader.
    float takeTrackPeak (int t) noexcept;
    bool takeTrackClip (int t) noexcept;

    void setMasterGain (float g) noexcept        { masterGain.store (g); }
    // Sempre ligado no app; os testes de mixagem desligam para conferir a soma crua.
    void setOutputLimiterOn (bool on) noexcept   { outputLimiterOn.store (on); }

    // Pico já limitado (o que vai para a placa). Clip: o limitador abaixou 6 dB ou mais desde a última leitura.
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

    // Para todas as notas (CC120/CC123 em todos os canais MIDI) em todos os instrumentos.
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
            // perdeu uma nota endereçada (talvez um note-off): o canal solta tudo em vez de deixar nota presa
            if (juce::isPositiveAndBelow ((int) e.targetChannel, tl::maxInstruments))
                instruments[e.targetChannel].panicRequest.store (true);
        }
    }
    void playNote (int note, int velocity, bool on) noexcept;   // teclado do PC e pads: dispositivo 0
    // Botão "testar" da janela de mapeamento: só o canal em audição recebe (qualquer entrada MIDI, sem mapeamento).
    void auditionNote (int note, int velocity, bool on) noexcept;
    // Canal de instrumento que recebe as notas de auditionNote (o instrumento editado; -1 = nenhum).
    void setAuditionChannel (int c) noexcept { auditionChannel.store (juce::isPositiveAndBelow (c, tl::maxInstruments) ? c : -1); }
    // Tela Tocar/Praticar: nota (canal MIDI 1) ou mensagem curta só para o canal de instrumento indicado, sem
    // mapeamento e qualquer que seja a entrada MIDI dele; chega se o canal roda (ouvir, armado, looper, jogador).
    // Canal inválido: ignorada.
    void pushTargetedNote (int c, int note, int velocity, bool on) noexcept;
    void pushTargetedMessage (int c, int status, int data1, int data2) noexcept;

    // ---- Transporte (pedidos da thread de mensagens; a thread de áudio aplica no começo do próximo bloco) ----
    //
    // Tocar: o cursor começa em `start` e anda até requestStop(); dá a volta no loop (setLoop).
    // Gravar: começa em `targets.timelineStart` (depois da contagem) e ignora o loop.
    // Com um TimelinePlayer ligado, o pedido já o posiciona (cue, com o mesmo loop do cursor) e ele passa a
    // tocar no bloco exato em que o transporte começa. Devolvem false (nada pedido) com a taxa do projeto
    // diferente da do dispositivo ou se o cue não encher a tempo.
    //
    // Gravar: cada `trackWriters[i]` recebe o canal de instrumento da faixa i (setTrackRecordSource, travado no
    // início) depois dos efeitos e antes do ganho: plugin de instrumento, programa (saída do resampler, já no
    // relógio do ASIO) ou canais do dispositivo (mono = 1 canal), passados pelos efeitos. Sempre escreve (silêncio
    // se a entrada não existe ou sem plugin). Duas faixas no mesmo canal gravam o mesmo sinal.
    // As notas que o instrumento de um canal gravado recebeu saem por popRecordedMidi(), uma vez por faixa que o
    // grava (TimedMidi::slot = a faixa), com a posição em amostras desde o início da gravação (mesmo contador do
    // áudio: alinhados amostra a amostra).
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

    // Clipes de notas: cada canal toca as faixas dele no plano, com o volume/pan do instrumento e da faixa (se duas
    // faixas usam o mesmo instrumento, vale o da primeira audível), adiantado pela latência do canal. O canal roda e
    // soa mesmo sem "ouvir". Pode trocar tocando: as notas em curso são soltas. Thread de mensagens.
    void setMidiPlan (std::shared_ptr<const tl::MidiPlan>);

    // ---- Looper ----
    // Toca depois das faixas e instrumentos (soma no mixBus) e recebe o sinal do canal de instrumento pedido em
    // setRecordSource (depois dos efeitos, antes do ganho; o canal roda por isso). Com a timeline parada e o looper tocando, o metrônomo segue o relógio do looper
    // (tempo 1 na âncora); com a timeline andando, segue a timeline.
    LooperEngine& getLooper() noexcept { return looper; }

    // ---- Praticar ----
    // Relógio da música, banda e contagem: toca depois das faixas e instrumentos (soma no mixBus). O MIDI que o
    // canal do jogador (PracticeEngine::setPlayerChannel) recebe no bloco vai para PracticeEngine::capture (o canal
    // roda por ser o do jogador; precisa de plugin).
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

    struct InstrumentChannel;
    struct EffectSlot;
    void preparePlugin (juce::AudioPluginInstance& p, double sr, int bs);
    // Prepara o plugin novo, troca sob o lock (o áudio só faz tryLock) e devolve o anterior já liberado.
    std::unique_ptr<juce::AudioPluginInstance> swapPlugin (juce::SpinLock&, std::unique_ptr<juce::AudioPluginInstance>& current,
                                                           juce::AudioBuffer<float>& buffer, int& channels,
                                                           std::unique_ptr<juce::AudioPluginInstance> newPlugin);
    static void allocatePluginBuffer (juce::AudioBuffer<float>& buffer, int& channels,
                                      const juce::AudioPluginInstance* plugin, int bs);
    void collectMidi (int numSamples, double blockStartSec);
    void renderInstruments (const float* const* inputs, int numInputs, int numSamples) noexcept;
    bool renderInstrumentPlugin (int c, int numSamples) noexcept;
    void renderChunk (int c, int startSample, int numSamples);
    void takeMidiPlan() noexcept;
    int channelLatency (int c) const noexcept;
    void sequenceNotes (int c, int numSamples) noexcept;
    void emitSequence (int c, tl::SamplePos from, int count, int offset, bool atOnce) noexcept;
    void releaseSequence (int c, int offset, bool resetPedals) noexcept;
    void chaseSequence (int c, tl::SamplePos before, int offset) noexcept;
    void addSequence (int c, const std::uint8_t* data, int size, int offset) noexcept;
    void processEffects (int c, int numSamples) noexcept;
    void snapshotTracks() noexcept;
    void inputSignal (const LiveSource&, const float* const* inputs, int numInputs,
                      const float*& left, const float*& right) const noexcept;
    void channelSignal (int c, const float*& left, const float*& right) const noexcept;
    void recordTracks (int numSamples) noexcept;
    void mixTracks (int numSamples) noexcept;
    void mixInstruments (int numSamples) noexcept;
    void processMaster (float* const* outputs, int numOutputs, int numSamples) noexcept;
    void renderMetronome (int numSamples) noexcept;
    void renderLooper (int numSamples) noexcept;
    void beginRecording() noexcept;
    static void storePeak (std::atomic<float>& target, float value) noexcept;

    // Transporte (thread de áudio)
    void applyTransportRequest (int numSamples);
    void renderTimeline (int numSamples) noexcept;
    void advanceTransport (int numSamples) noexcept;
    void captureRecordedMidi (int c, int chunkStart);
    void endTransport();
    void processApps (int numSamples) noexcept;

    // ---- canais de instrumento ----
    struct EffectSlot
    {
        juce::SpinLock lock;                                  // thread de áudio: só tryLock
        std::unique_ptr<juce::AudioPluginInstance> plugin;
        juce::AudioBuffer<float> buffer;                      // processBlock (canais do plugin)
        int bufferChannels = 2;
        std::atomic<bool> bypass { false };
    };
    struct InstrumentChannel
    {
        juce::SpinLock lock;                                  // plugin de instrumento; thread de áudio: só tryLock
        std::unique_ptr<juce::AudioPluginInstance> plugin;
        juce::AudioBuffer<float> buffer;                      // processBlock (canais do plugin)
        int bufferChannels = 2;
        EffectSlot effects[tl::maxEffects];
        SeqLock<LiveSource> input;
        std::atomic<float> gain { 1.0f }, pan { 0.0f };
        std::atomic<bool> monitor { false };
        std::atomic<float> peak { 0.0f };
        std::atomic<int> midiInput { -1 };
        std::atomic<std::uint16_t> blockedNoteChannels { 0 };   // notas do dispositivo nesses canais: ignoradas
        SeqLock<MappingTable> mapping { MappingTable::identity() };
        std::atomic<bool> panicRequest { false };   // entrada/mapeamento mudou: notas seguradas não fecham mais
        // Só a thread de áudio (fotografia do começo do bloco e estado do bloco):
        LiveSource source;
        float blockGain = 0.0f, blockPan = 0.0f;
        bool live = false;              // "ouvir" ligado numa entrada que existe
        bool needed = false;            // roda neste bloco (ouvir, armado, gravando, looper, jogador)
        bool panicPending = false;      // CC120/123 na próxima vez que o instrumento rodar
        bool wasActive = false;
        bool rendered = false;          // canais do canal no instrumentBus valem neste bloco
        // Clipes de notas:
        bool sequenced = false;         // o plano tem faixas neste canal
        bool hearsDevice = true;        // recebe o MIDI do dispositivo dele
        bool sequenceRunning = false;   // já começou neste transporte
        float sequenceL = 1.0f, sequenceR = 1.0f;   // volume e pan da faixa neste bloco
        bool releaseNotes = false;      // o plano mudou com notas soando
        int sequenceLatency = 0;        // quanto adiantar (medida no começo do transporte)
        std::uint8_t noteOwner[16][128] {};   // faixa + 1 que ligou a nota (0 = desligada)
        int notesOn = 0;
        std::uint16_t usedMidiChannels = 0;
    };
    EnginePlayHead engineHead { *this };   // antes dos canais: os plugins guardam o ponteiro
    // No heap (alocado no construtor): o motor fica pequeno o bastante para morar na pilha (testes).
    std::unique_ptr<std::array<InstrumentChannel, tl::maxInstruments>> instrumentStorage {
        std::make_unique<std::array<InstrumentChannel, tl::maxInstruments>>() };
    std::array<InstrumentChannel, tl::maxInstruments>& instruments = *instrumentStorage;
    juce::AudioBuffer<float> instrumentBus;   // sinal do canal c (depois dos efeitos, antes do ganho) em 2c, 2c+1

    // MIDI do bloco, recolhido das filas uma vez e distribuído aos canais (só a thread de áudio).
    struct BlockMidi
    {
        std::uint8_t data[3] {};
        std::uint8_t size = 0;
        std::uint8_t device = 0;
        bool audition = false;
        std::int8_t targetChannel = -1;
        int offset = 0;
    };
    static constexpr int maxBlockMidi = 1024 + 256;
    BlockMidi blockMidi[maxBlockMidi];
    int numBlockMidi = 0;

    SpscQueue<MidiEvent, 1024> midiQueue;
    SpscQueue<MidiEvent, 256> uiMidiQueue;
    // Plano de notas: a thread de mensagens deixa em pendingPlan; a de áudio pega e devolve o velho em retiredPlan.
    struct PlanBox { std::shared_ptr<const tl::MidiPlan> plan; };
    std::atomic<PlanBox*> pendingPlan { nullptr }, retiredPlan { nullptr };
    PlanBox* currentPlan = nullptr;           // só a thread de áudio (e o destrutor)
    juce::MidiBuffer sequenceMidi;            // notas dos clipes no bloco do canal; fora da gravação do .mid
    juce::MidiBuffer midiBuffer, chunkMidi;   // MIDI do canal sendo processado (bloco inteiro / pedaço)
    std::atomic<bool> panicRequested { false };
    std::atomic<int> auditionChannel { -1 };

    std::atomic<double> sampleRate { 0.0 };
    std::atomic<int> blockSize { 0 };
    std::atomic<bool> deviceRunning { false };

    std::atomic<int> midiTiming { (int) MidiTiming::lowestLatency };
    std::atomic<int> outputPair { 0 };
    std::atomic<std::uint32_t> droppedMidi { 0 }, skippedBlocks { 0 };

    // ---- faixas (reprodução + gravação) ----
    struct TrackChannel
    {
        std::atomic<int> recordSource { -1 };   // canal de instrumento gravado/medido
        std::atomic<float> gain { 1.0f }, pan { 0.0f };
        std::atomic<bool> mute { false }, solo { false }, armed { false }, recordsNotes { false };
        std::atomic<float> peak { 0.0f };
        std::atomic<bool> clip { false };
    };
    struct TrackBlock   // fotografia da faixa no começo do bloco (só a thread de áudio)
    {
        float gain = 0.0f, pan = 0.0f;
        int armedChannel = -1;          // armada com canal: o medidor mostra o canal
    };
    TrackChannel trackChannels[tl::maxTracks];
    TrackBlock trackBlocks[tl::maxTracks];
    std::atomic<float> masterGain { 1.0f };
    std::atomic<float> masterPeakL { 0.0f }, masterPeakR { 0.0f };
    std::atomic<bool> masterClip { false };
    std::atomic<bool> outputLimiterOn { true };
    OutputLimiter outputLimiter;             // só a thread de áudio (prepare com o stream parado)
    std::atomic<int> numDeviceInputs { 0 };
    juce::AudioBuffer<float> mixBus;         // soma de tudo antes do master
    juce::AudioBuffer<float> slotBus;        // reprodução crua: faixa i nos canais 2i, 2i+1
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
    int recordChannels[tl::maxTracks] {};      // canal de instrumento de cada faixa, travado no início da gravação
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
    int looperRecordChannel = -1;       // só a thread de áudio: canal que o looper grava neste bloco (-1 = nenhum)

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
