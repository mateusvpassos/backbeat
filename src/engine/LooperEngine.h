#pragma once

#include <juce_audio_basics/juce_audio_basics.h>

#include "looper/LooperMath.h"
#include "util/SpscQueue.h"

#include <atomic>
#include <memory>
#include <vector>

namespace bb
{

// Lado de tempo real do looper: relógio próprio, reprodução de até `maxLoops` buffers publicados e a fila de
// gravação com o sinal ao vivo da faixa de origem (o AudioEngine resolve o sinal e chama render()).
//
// Publicação (thread de mensagens -> thread de áudio): os ponteiros dos buffers, os tamanhos e a âncora são
// escritos dentro de uma atualização (contador ímpar enquanto escreve, como um SeqLock). No começo de cada bloco
// a thread de áudio copia tudo de uma vez se o contador estiver par e não mudou durante a cópia, e confirma
// (`ackSeq`, seq_cst) a versão que passou a usar. Um buffer substituído vai para a lista de aposentados e só é
// solto na thread de mensagens depois dessa confirmação (a thread de áudio nunca solta a última referência).
// beginUpdate()/endUpdate() agrupam várias trocas para valerem no mesmo bloco (ex.: aparar = todos os loops +
// shiftAnchor).
class LooperEngine
{
public:
    static constexpr int maxLoops = 12;
    using Pos = looper::Pos;
    using Buffer = juce::AudioBuffer<float>;

    LooperEngine() = default;
    ~LooperEngine() = default;

    // ---- ciclo de vida (thread de mensagens, com o stream de áudio parado) ----
    void prepare (double sampleRate, int maxBlockSize);   // aloca a fila (2 s estéreo) e o barramento
    void deviceStopped() noexcept;

    // ---- thread de mensagens ----
    // Troca o buffer do loop (nulo = loop sem som). O tamanho do buffer já é mestre × múltiplo; `loopLength` é o
    // tamanho tocado (limitado ao do buffer). Canal único vale para os dois lados.
    void publish (int loop, std::shared_ptr<const Buffer> mix, Pos loopLength);
    void setLoopGain (int loop, float linear) noexcept;
    void setLoopMute (int loop, bool muted) noexcept;   // ganho e mudo com rampa (10 ms de 0 a 1)
    void setMasterGain (float linear) noexcept;

    // Pedidos aplicados no começo do próximo bloco. `atClock` >= 0 posiciona o relógio; -1 continua de onde parou.
    // O relógio só anda tocando (a sessão também liga o relógio para gravar o primeiro loop).
    void requestPlay (Pos atClock = -1) noexcept;
    void requestStop() noexcept;

    void setMasterLength (Pos length) noexcept   { masterLen.store (juce::jmax<Pos> (0, length)); }
    Pos masterLength() const noexcept            { return masterLen.load(); }
    // Aparar sem pulo: âncora += delta (dentro de beginUpdate/endUpdate com os buffers recortados).
    void shiftAnchor (Pos delta);

    void beginUpdate() noexcept;
    void endUpdate();

    Pos clock() const noexcept       { return clockValue.load (std::memory_order_acquire); }
    Pos anchor() const noexcept      { return anchorValue.load (std::memory_order_acquire); }
    bool isPlaying() const noexcept  { return playing.load (std::memory_order_acquire); }

    // Faixa (slot) cujo sinal ao vivo antes do fader vai para a fila; -1 = nenhuma. `skipSamples` = o descarte de
    // começo que a gravação da faixa usaria (recordSkipFor): o sinal chega atrasado desse tanto, então cada bloco
    // vai para a fila marcado com `clock - skipSamples` (atraso fixo; o consumidor alinha pelo relógio).
    void setRecordSource (int slot, int skipSamples = 0) noexcept;
    void setRecording (bool on) noexcept         { recording.store (on); }
    // Slot a capturar neste bloco (-1 = não grava). Thread de áudio (o AudioEngine resolve o sinal desse slot).
    int recordSlotForBlock() const noexcept;

    struct Chunk
    {
        Pos clock = 0;          // posição do relógio da primeira amostra (já descontado o atraso da origem)
        int numSamples = 0;
        int numChannels = 0;
    };
    // Consumidor (thread de mensagens): próximo bloco gravado, na ordem. Também solta os buffers aposentados.
    bool popRecorded (Buffer& dest, Chunk& info);
    std::uint32_t getRecordDropped() const noexcept { return recordDropped.load(); }   // blocos perdidos (fila cheia)
    // Solta os buffers já confirmados pela thread de áudio (publish e popRecorded já chamam).
    void releaseRetired();

    // ---- thread de áudio (chamado pelo AudioEngine) ----
    // Aplica pedidos/publicações, soma os loops no mixBus e anda o relógio. `recordChannels` > 0 = este bloco vai
    // para a fila (com `recordSource` nulo grava silêncio, para manter o alinhamento).
    void render (Buffer& mixBus, int numSamples, const float* const* recordSource, int recordChannels) noexcept;
    // Relógio/âncora/tocando no começo do último render (para o metrônomo, na mesma thread).
    Pos blockClock() const noexcept      { return blockStartClock; }
    Pos blockAnchor() const noexcept     { return blockStartAnchor; }
    bool blockPlaying() const noexcept   { return blockWasPlaying; }

private:
    void adoptPublished() noexcept;
    void pushRecorded (Pos clockTag, int numSamples, const float* const* src, int numChannels) noexcept;
    void renderLoops (int numSamples) noexcept;

    struct Loop
    {
        // thread de mensagens
        std::shared_ptr<const Buffer> published;
        // publicados (lidos pela thread de áudio dentro da janela do contador)
        std::atomic<const Buffer*> pending { nullptr };
        std::atomic<Pos> pendingLength { 0 };
        std::atomic<float> gain { 1.0f };
        std::atomic<bool> mute { false };
        // só a thread de áudio
        const Buffer* buffer = nullptr;
        Pos length = 0;
        float currentGain = 0.0f;
    };
    Loop loops[maxLoops];

    struct Retired
    {
        std::shared_ptr<const Buffer> buffer;
        std::uint64_t seq = 0;   // solto quando ackSeq >= seq
    };
    std::vector<Retired> retired;   // thread de mensagens
    int updateDepth = 0;            // thread de mensagens

    std::atomic<std::uint64_t> updateSeq { 0 }, ackSeq { 0 };
    std::atomic<bool> audioRunning { false };
    std::atomic<Pos> anchorValue { 0 };
    std::atomic<Pos> masterLen { 0 };
    std::atomic<float> masterGain { 1.0f };

    enum Request { reqNone = 0, reqPlay, reqStop };
    std::atomic<int> pendingRequest { reqNone };
    std::atomic<Pos> requestedClock { -1 };
    std::atomic<Pos> clockValue { 0 };
    std::atomic<bool> playing { false };

    std::atomic<std::int64_t> recordSourcePacked { -1 };   // (slot << 32) | skip; -1 = nenhum
    std::atomic<bool> recording { false };
    std::atomic<std::uint32_t> recordDropped { 0 };

    // Fila de gravação: amostras num anel de 2 canais + cabeçalhos, na mesma ordem.
    juce::AbstractFifo fifo { 2 };
    Buffer ring;
    float* ringData[2] {};
    using ChunkQueue = SpscQueue<Chunk, 4096>;
    std::unique_ptr<ChunkQueue> chunks = std::make_unique<ChunkQueue>();   // no heap: o AudioEngine costuma morar na pilha

    // só a thread de áudio
    Buffer bus;                      // soma dos loops antes do ganho geral
    float rampStep = 0.0f;           // ganho por amostra (1 em 10 ms)
    float currentMaster = 1.0f;
    Pos clockPos = 0, anchorPos = 0;
    bool isRunning = false;
    std::uint64_t adoptedSeq = ~std::uint64_t (0);
    Pos blockStartClock = 0, blockStartAnchor = 0;
    bool blockWasPlaying = false;

    JUCE_DECLARE_NON_COPYABLE (LooperEngine)
};

} // namespace bb
