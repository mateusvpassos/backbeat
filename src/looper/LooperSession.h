#pragma once

// Looper na thread de mensagens: estados dos loops, gravação a partir da fila do LooperEngine, esperar som,
// primeiro loop (fechar, sincronizar, compassos, contagem), loops armados nas voltas, camadas de overdub com
// desfazer/refazer, aparar, limpar/remover e a origem de cada loop (faixa por id; grava o canal do instrumento dela).
// Só um loop grava por vez (o motor tem uma origem de gravação).

#include <juce_graphics/juce_graphics.h>

#include "engine/LooperEngine.h"
#include "looper/LooperMath.h"
#include "looper/LayerFiles.h"
#include "looper/LooperProject.h"

#include <functional>
#include <memory>
#include <vector>

namespace bb
{
class AudioEngine;
namespace tl { class ProjectEditor; }
}

namespace bb::looper
{

enum class LoopState { empty, armed, recording, overdub, playing };

struct LoopInfo
{
    juce::String id, name;
    juce::Colour colour;
    juce::String sourceTrackId;
    int mult = 1;
    float gain = 0.9f;
    bool muted = false;
    int layers = 0;
    LoopState state = LoopState::empty;
    bool waitingForSound = false;   // armado esperando o primeiro pico acima do limiar
    Pos recordStart = 0;            // relógio do looper em que a gravação começa/começou (armado/gravando/overdub)
};

class LooperSession
{
public:
    static constexpr int maxLoops = LooperEngine::maxLoops;
    static constexpr double prerollSeconds = 0.030;
    static constexpr int maxOverdubPasses = 8;   // overdub aberto fecha sozinho depois de tantas voltas

    LooperSession (AudioEngine&, tl::ProjectEditor&);
    ~LooperSession();

    // ---- projeto ----
    // Lê `editor.project().looper` e as camadas de `audioDir` (para tudo, zera desfazer/refazer).
    void load (const juce::File& audioDir);
    // Põe o modelo no projeto (sem desfazer) e garante os WAVs das camadas atuais em audioDir (thread de disco).
    // Chamar no beforeSave do ProjectSession.
    void store (const juce::File& audioDir);
    bool flushWrites (int timeoutMs = 10000) { return writer.waitUntilIdle (timeoutMs); }
    std::vector<juce::File> takeWriteFailures() { return writer.takeFailures(); }   // camadas que não gravaram

    // Ajustes de fora do looper: contagem do transporte ligada e compensação das entradas (recordSkipFor).
    void setCountIn (bool on) { countIn = on; }
    void setInputCompensation (int samples) { inputCompensation = juce::jmax (0, samples); }

    // ---- loops ----
    int addLoop();                      // -1 se já há maxLoops
    void removeLoop (int);
    void clearLoop (int);
    void clearAll();
    void setSource (int loop, const juce::String& trackId);
    void setMult (int, int);            // 1/2/4/8; só com o loop vazio e o mestre definido
    void setGain (int, float);          // 0..1,2
    void setMute (int, bool);
    void rename (int, const juce::String&);
    void setMasterGain (float);

    void press (int loop);              // gravar / overdub / fechar / cancelar conforme o estado
    void togglePlay();                  // tocando: para (descarta gravação do 1º loop e overdub); parado: toca da fase 0

    bool undo();                        // aparar se foi a última ação; senão camada do último loop mexido
    bool redo();

    void setSync (bool);
    void setBars (int);                 // 0 = livre
    void setWaitForSound (bool, float db);

    bool beginTrim();                   // só com todos os loops gravados em 1× e nada gravando/armado
    void setTrim (Pos start, Pos length);
    bool applyTrim();                   // true = cortou
    void cancelTrim();
    bool isTrimming() const { return trimming; }
    Pos trimStart() const { return trimFrom; }
    Pos trimLength() const;             // já encaixado (tempos com sincronizar; mín. 0,1 s)

    // Re-resolve a origem da gravação em andamento (faixa movida/apagada, latência nova): chamar ao mudar o projeto.
    void onTracksChanged() { if (refreshRecordSource()) changed(); }

    void poll();                        // ~60 Hz: consome a fila, detecta som, fecha/arma nas voltas, publica

    std::vector<LoopInfo> loops() const;
    int numLoops() const { return (int) loopList.size(); }
    Pos masterLength() const { return master; }
    bool playing() const { return running; }
    bool sync() const { return syncOn; }
    int bars() const { return barsCount; }
    float masterGain() const { return masterGainValue; }
    bool waitForSound() const { return waitOn; }
    float waitThresholdDb() const { return thresholdDb; }
    int lastTouched() const { return lastLoop; }
    juce::AudioBuffer<float> mixOf (int loop) const;   // soma das camadas (vazio sem camadas)

    // Manda a soma de cada loop com camadas para a timeline (índices; vazio = todos): WAV audio/looper/<id>-mix-<n>.wav
    // gravado na hora (disco síncrono: ação única do usuário), faixa nova sem origem com o nome do loop e `repeats`
    // clipes seguidos a partir de `cursor`, tudo num passo de desfazer ("Loop para a timeline"). Loop sem camadas é
    // ignorado. Sem lugar para as faixas (maxTracks) ou falha de disco: nada muda e `error` diz o motivo.
    // Devolve quantas faixas criou.
    int sendToTimeline (const std::vector<int>& loops, std::int64_t cursor, int repeats, juce::String& error);

    std::function<void()> onChanged;
    // Camada que não pôde ser gravada no disco (thread de mensagens, no poll/store); o próximo store tenta de novo.
    std::function<void (const juce::String& message)> onError;

private:
    using Buffer = juce::AudioBuffer<float>;
    struct Layer
    {
        std::shared_ptr<const Buffer> audio;
        juce::String file;   // relativo a audio/
    };
    struct Loop
    {
        juce::String id, name, source;
        std::uint32_t colour = 0;
        int mult = 1;
        float gain = 0.9f;
        bool muted = false;
        std::vector<Layer> layers, redo;
        std::shared_ptr<const Buffer> mix;
        LoopState state = LoopState::empty;
        int nextLayer = 1;
    };
    enum class TakeKind { none, first, cycle, overdub };
    struct Take
    {
        TakeKind kind = TakeKind::none;
        bool waiting = false, countingIn = false;
        Pos start = 0, end = -1;   // relógio; end -1 = aberto
        std::vector<float> data[2];
        Pos received = 0;          // amostras a partir de start já cobertas
        struct Chunk { Pos clock; Buffer audio; };
        std::vector<Chunk> recent; // esperando som: o último meio segundo
    };
    struct TrimStep
    {
        Pos master = 0, shift = 0;
        std::vector<std::pair<juce::String, std::vector<Layer>>> layers;   // id do loop -> camadas antes
    };

    double sampleRate() const;
    double bpm() const;
    int beatsPerBar() const;
    Pos barLength() const;
    // Canal de instrumento da faixa de origem (provisório até a origem do loop ser o instrumento).
    int sourceSlot (const juce::String& trackId) const;    // -1 = faixa sumiu ou sem origem ao vivo
    int sourceSkip (int channel) const;
    void setRecordSource (int channel);                    // só avisa o motor quando canal/descarte mudam
    void reportWriteFailures();
    bool refreshRecordSource();                            // true = cancelou o take (origem sumiu)

    void startFirst (int);
    void startCycle (int);
    void startOverdub (int);
    void beginTake (int loop, TakeKind, int slot);
    void closeFirst();
    void cancelTake();
    void stopRecording();
    void feed (const Buffer&, Pos clock);
    void append (const Buffer&, Pos clock);
    void finishTake();
    void addLayer (int loop, std::shared_ptr<Buffer>);
    void remix (int loop);
    void publishAll();
    void startPlaying();
    void stopAll();
    void checkEmpty();
    void writeLayer (const Layer&);
    void layerOpDone();   // última ação = camada (o aparar não se desfaz mais)
    bool undoTrim();
    Pos loopLength (const Loop& l) const { return master * l.mult; }
    void changed() { if (onChanged) onChanged(); }

    AudioEngine& engine;
    LooperEngine& looperEngine;
    tl::ProjectEditor& editor;
    LayerWriter writer;
    juce::File audioFolder;

    std::vector<Loop> loopList;
    Pos master = 0;
    bool running = false;
    bool syncOn = true, waitOn = false, countIn = false;
    int barsCount = 0, inputCompensation = 0;
    float thresholdDb = -36.0f, masterGainValue = 1.0f;

    int takeLoop = -1;
    int recordSlot = -1, recordSkip = 0;   // último setRecordSource enviado (canal de instrumento, descarte)
    Take take;
    int lastLoop = -1;

    bool trimming = false;
    Pos trimFrom = 0, trimLen = 0;
    std::vector<TrimStep> trims;
    bool lastOpTrim = false;

    Buffer chunk;   // reaproveitado no poll

    JUCE_DECLARE_NON_COPYABLE (LooperSession)
};

} // namespace bb::looper
