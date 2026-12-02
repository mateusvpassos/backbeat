#pragma once

// WAVs das camadas do looper (audio/looper/<loopId>-<n>.wav, float 32) e a thread de disco que os grava.

#include <juce_audio_basics/juce_audio_basics.h>

#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

namespace bb::looper
{

bool writeLayerWav (const juce::File&, const juce::AudioBuffer<float>&, double sampleRate);   // float 32, .tmp + rename
// Estéreo (mono duplica). fileRate (opcional) recebe a taxa de amostragem do arquivo.
bool readLayerWav (const juce::File&, juce::AudioBuffer<float>&, double* fileRate = nullptr);

// Thread de disco das camadas: write() só enfileira (thread de mensagens); o destrutor grava o que faltar.
// Falhas ficam guardadas até takeFailures() (o arquivo não existe: quem chamou tenta de novo depois).
class LayerWriter
{
public:
    LayerWriter() = default;
    ~LayerWriter();

    void write (const juce::File& file, std::shared_ptr<const juce::AudioBuffer<float>> audio, double sampleRate);
    bool isPending (const juce::File& file) const;
    bool waitUntilIdle (int timeoutMs);   // true = nada na fila nem gravando
    std::vector<juce::File> takeFailures();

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
    std::vector<juce::File> failures;
    juce::File busyFile;
    bool busy = false, quit = false;
    std::thread worker;

    JUCE_DECLARE_NON_COPYABLE (LayerWriter)
};

} // namespace bb::looper
