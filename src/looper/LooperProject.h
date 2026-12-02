#pragma once

// Modelo salvo do looper (chave `looper` do projeto.json) e os WAVs das camadas (audio/looper/<loopId>-<n>.wav,
// float 32, escritos numa thread de disco). Desfazer/refazer de camadas e de aparar não são salvos.

#include <juce_audio_basics/juce_audio_basics.h>

#include <condition_variable>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace bb::looper
{

struct LoopData
{
    juce::String id, name;
    std::uint32_t colour = 0xff2dd4bf;    // ARGB
    juce::String sourceTrackId;           // faixa de origem (id); "" = nenhuma
    int mult = 1;                         // 1, 2, 4, 8
    float gain = 0.9f;                    // 0..1,2
    bool muted = false;
    std::vector<juce::String> layers;     // caminhos relativos a audio/ ("looper/<id>-<n>.wav")
};

struct LooperProject
{
    std::int64_t masterLength = 0;   // amostras; 0 = nenhum loop gravado
    bool sync = true;
    int bars = 0;                    // 0 = livre
    float gain = 1.0f;               // volume geral
    std::vector<LoopData> loops;
};

juce::var toVar (const LooperProject&);
LooperProject fromVar (const juce::var&);   // chave ausente/inválida = looper vazio

// Paleta de 8 cores da família, pela ordem de criação dos loops.
std::uint32_t loopColour (int index) noexcept;

// "looper/<loopId>-<n>.wav" (relativo a audio/).
juce::String layerFileName (const juce::String& loopId, int n);
// n do nome de camada ("looper/abc-3.wav" → 3); -1 se não for desse loop ou desse formato.
int layerNumber (const juce::String& relativePath, const juce::String& loopId);
// Nome de camada de algum loop ("<id>-<n>.wav", sem "-mix-"): só esses são apagados quando sobram.
bool isLayerFileName (const juce::String& fileName);

bool writeLayerWav (const juce::File&, const juce::AudioBuffer<float>&, double sampleRate);   // float 32
bool readLayerWav (const juce::File&, juce::AudioBuffer<float>&);                            // estéreo (mono duplica)

// Thread de disco das camadas: write() só enfileira (thread de mensagens); o destrutor grava o que faltar.
class LayerWriter
{
public:
    LayerWriter() = default;
    ~LayerWriter();

    void write (const juce::File& file, std::shared_ptr<const juce::AudioBuffer<float>> audio, double sampleRate);
    bool isPending (const juce::File& file) const;
    bool waitUntilIdle (int timeoutMs);   // true = nada na fila nem gravando

private:
    void run();

    struct Job
    {
        juce::File file;
        std::shared_ptr<const juce::AudioBuffer<float>> audio;
        double sampleRate = 0;
    };

    mutable std::mutex lock;
    std::condition_variable wake, idle;
    std::deque<Job> jobs;
    juce::File busyFile;
    bool busy = false, quit = false;
    std::thread worker;

    JUCE_DECLARE_NON_COPYABLE (LayerWriter)
};

} // namespace bb::looper
