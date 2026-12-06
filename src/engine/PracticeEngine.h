#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "util/SeqLock.h"
#include "util/SpscQueue.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

namespace bb
{

// Evento da banda em segundos da música (o mapa de tempo já foi aplicado). A lista é ordenada por `sec`; no mesmo
// instante, quem monta a lista põe o note-off antes do note-on da mesma nota.
struct BandEvent
{
    double sec;
    std::uint8_t part, note, velocity;
    bool on;
};

// Lado de tempo real do modo Praticar: relógio da música, banda, contagem e captura das notas do jogador.
//
// Relógio: posição da música (s) = início + (amostras desde o início / taxa) × velocidade. A velocidade escala só o
// relógio (a banda toca as mesmas notas, sem mudar a afinação). Antecedência e contagem: start(from, lead, speed,
// beats, beatSec) põe o relógio em `from - lead` (pode ser negativo) e toca `beats` cliques em from - k × beatSec
// (k = beats..1, acento no 1º; os que cairiam antes de `from - lead` não tocam). beatSec <= 0 = lead / beats
// (cliques espalhados por toda a antecedência). A banda só toca eventos a partir de `from`. Laço (setLoop): ao chegar
// em `toSec` o relógio volta para `fromSec - lead` (a mesma antecedência do start) com os cliques de novo.
// Esperar nota (setHoldAt): o relógio para quando chega em `holdAt` (posição >= holdAt; as notas da banda nesse
// instante tocam) e volta a andar quando holdAt é limpo (-1) ou passa para depois da posição. Como no Rubato, as
// notas da banda que estavam soando continuam soando durante a espera. Pausar e parar soltam as notas da banda.
//
// Banda: um instrumento embutido por parte (Sons Backbeat com o som da parte; Bateria Backbeat no kit), criados e
// preparados em load() (thread de mensagens) e trocados com handshake (a thread de áudio nunca cria nem destrói
// instrumento). Barramento próprio com liga/desliga e volume (rampa de 10 ms); começa desligado.
//
// Captura: o AudioEngine passa o MIDI que o canal de instrumento do jogador recebeu no bloco (capture, antes do render); o render
// marca cada note-on/off com a posição da música na amostra do evento (andando, esperando ou na contagem; parado ou
// pausado, descarta) e põe na fila SPSC lida por popPlayerNote na thread de mensagens.
class PracticeEngine
{
public:
    // Cria o instrumento de uma parte (testes trocam por um plugin falso). Padrão = embutidos.
    using Factory = std::function<std::unique_ptr<juce::AudioPluginInstance> (const juce::String& preset, bool drums,
                                                                               const juce::String& kit)>;
    struct PlayerNote
    {
        double sec;
        std::uint8_t note, velocity;
        bool on;
        std::uint8_t channel = 1;   // canal MIDI 1..16
    };

    PracticeEngine();
    ~PracticeEngine();

    // ---- ciclo de vida (com o stream de áudio parado) ----
    void prepare (double sampleRate, int maxBlockSize);
    void deviceStopped();

    // ---- thread de mensagens ----
    void setInstrumentFactory (Factory f) { factory = std::move (f); }
    // Troca a banda inteira: eventos + um instrumento por parte (`partPresets[i]` = som do Sons Backbeat; com
    // `partIsDrums[i]`, Bateria Backbeat no `kit`: "acustico", "eletronico", "808" ou "lofi"). Ao voltar, a thread de
    // áudio já usa a banda nova e a anterior foi destruída aqui.
    void load (std::shared_ptr<const std::vector<BandEvent>> events, std::vector<juce::String> partPresets,
               std::vector<bool> partIsDrums, juce::String kit);
    void setBandOn (bool on) noexcept         { bandOn.store (on); }
    void setBandGain (float linear) noexcept  { bandGain.store (juce::jlimit (0.0f, 2.0f, linear)); }

    // Pedidos aplicados no começo do próximo bloco, na ordem.
    void start (double fromSec, double leadSec, double speed, int countInBeats = 4, double beatSec = -1.0);
    void pause()  noexcept;
    void resume() noexcept;
    void stop()   noexcept;

    void setHoldAt (double sec) noexcept      { holdAt.store (sec); }   // -1 = livre
    void setLoop (double fromSec, double toSec) noexcept;               // toSec <= 0 = sem laço
    void setPlayerChannel (int c) noexcept    { playerChannel.store (c); }   // canal de instrumento do jogador (-1 = nenhum)
    int getPlayerChannel() const noexcept     { return playerChannel.load (std::memory_order_relaxed); }

    double songPosition() const noexcept      { return position.load (std::memory_order_relaxed); }
    bool isPlaying() const noexcept           { return playing.load (std::memory_order_relaxed); }   // só no estado tocando (nem pausado nem parado)
    bool isRunning() const noexcept           { return running.load (std::memory_order_relaxed); }   // tocando, esperando ou pausado
    bool popPlayerNote (PlayerNote& n) noexcept { return playerNotes.pop (n); }
    std::uint32_t getPlayerNotesDropped() const noexcept { return playerDropped.load(); }

    // ---- thread de áudio ----
    void render (juce::AudioBuffer<float>& mixBus, int numSamples) noexcept;
    void capture (const juce::MidiBuffer& slotMidi, int numSamples) noexcept;

private:
    struct Band
    {
        struct Part
        {
            std::unique_ptr<juce::AudioPluginInstance> plugin;
            juce::MidiBuffer midi;
            std::array<bool, 128> sounding {};
            int noteOnsThisBlock = 0;
            bool drums = false;
        };
        std::uint64_t id = 0;
        std::shared_ptr<const std::vector<BandEvent>> events;
        std::vector<Part> parts;
        juce::AudioBuffer<float> scratch;
    };
    void prepareBand (Band&, double sr, int bs);

    enum class Cmd : std::uint8_t { start, pause, resume, stop };
    struct Command
    {
        Cmd type = Cmd::stop;
        double fromSec = 0, countInSec = 0, speed = 1, beatSec = -1;
        int beats = 4;
    };
    struct LoopRange { double from = 0, to = 0; };
    enum class State { idle, running, paused };

    bool push (const Command&) noexcept;
    void applyCommands (Band*) noexcept;
    void releaseSounding (Band*, int offset) noexcept;
    std::size_t firstEventFrom (const Band*, double sec, bool inclusive) const noexcept;
    void beginSection (Band*, double fromSec) noexcept;

    Factory factory;
    std::unique_ptr<Band> band;            // thread de mensagens (dona)
    std::uint64_t nextBandId = 1;
    std::atomic<Band*> publishedBand { nullptr };
    std::atomic<bool> bandInUse { false };
    double preparedRate = 0.0;
    int preparedBlock = 0;

    std::atomic<bool> bandOn { false };
    std::atomic<float> bandGain { 1.0f };
    std::atomic<double> holdAt { -1.0 };
    SeqLock<LoopRange> loopRange;
    std::atomic<int> playerChannel { -1 };
    std::atomic<double> position { 0.0 };
    std::atomic<bool> running { false };
    std::atomic<bool> playing { false };

    SpscQueue<Command, 32> commands;
    SpscQueue<PlayerNote, 1024> playerNotes;
    std::atomic<std::uint32_t> playerDropped { 0 };

    // só a thread de áudio
    double sr = 0.0;
    int maxBlock = 0;
    State state = State::idle;
    double base = 0.0;                 // posição em `elapsed` = 0
    std::int64_t elapsed = 0;          // amostras desde `base`
    double speed = 1.0, countIn = 0.0, clickSpacing = 0.0;   // countIn = antecedência; clickSpacing = entre cliques
    int countBeats = 4, clickIndex = 0, firstClick = 0;
    double sectionFrom = 0.0;
    double curPos = 0.0;
    bool frozen = false;
    std::size_t eventIndex = 0;
    std::uint64_t activeBandId = 0;
    bool wasBandOn = false;
    std::int64_t tailRemaining = 0;
    float level = 0.0f;                // volume da banda com rampa
    float levelStep = 0.0f;

    // Por parte e por bloco: no máximo isto de note-ons (o resto do bloco é descartado). Cada note-off fecha uma nota
    // que soava antes do bloco (<= 128) ou foi ligada nele, então o MidiBuffer da parte nunca passa de
    // 128 + 2 × maxNoteOnsPerBlock eventos (reservado no load: a thread de áudio não aloca).
    static constexpr int maxNoteOnsPerBlock = 256;

    struct Stashed { int offset; std::uint8_t note, velocity; bool on; std::uint8_t channel; };
    static constexpr int maxStashed = 256;
    std::array<Stashed, maxStashed> stashed {};
    int numStashed = 0;

    std::vector<double> blockPos;      // posição da música em cada amostra do bloco
    juce::AudioBuffer<float> bandBus;
    juce::AudioBuffer<float> clickAccent, clickBeat;
    const float* clickData = nullptr;
    int clickPos = 0, clickLength = 0;

    JUCE_DECLARE_NON_COPYABLE (PracticeEngine)
};

} // namespace bb
