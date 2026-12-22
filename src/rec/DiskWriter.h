#pragma once

#include <juce_audio_formats/juce_audio_formats.h>

#include <atomic>
#include <memory>

namespace bb
{

// Grava áudio em WAV sem bloquear a thread de áudio.
//   - write()/writeSilence(): thread de áudio. Só copiam para um FIFO lock-free (AbstractFifo) pré-alocado;
//     não alocam, não travam e não acordam ninguém (nada de notify/condition variable).
//   - Uma thread própria acorda a cada poucos ms, esvazia o FIFO e grava no arquivo.
//   - O cabeçalho WAV é atualizado a cada ~2 s: se o app cair, o arquivo continua legível até ali.
//   - finish(): thread de mensagens. Grava o que sobrou e fecha o arquivo (cabeçalho WAV correto).
class DiskWriter final : private juce::Thread
{
public:
    static std::unique_ptr<DiskWriter> createWav (const juce::File& file, double sampleRate, int numChannels,
                                                  int bitsPerSample, double bufferSeconds, juce::String& error);
    // Igual, num stream já aberto (os testes simulam disco cheio). stream nulo = erro ao criar.
    static std::unique_ptr<DiskWriter> createWav (const juce::File& file, std::unique_ptr<juce::OutputStream> stream,
                                                  double sampleRate, int numChannels, int bitsPerSample,
                                                  double bufferSeconds, juce::String& error);
    ~DiskWriter() override;

    // ---- thread de áudio ----
    // Canais além de numChannels são ignorados; se vierem menos, o resto é preenchido com o último canal.
    bool write (const float* const* channels, int numChannelsIn, int numSamples) noexcept;
    bool writeSilence (int numSamples) noexcept;

    // ---- qualquer thread (leitura) ----
    float getFillLevel() const noexcept;                         // 0..1: quanto do FIFO está ocupado
    std::uint64_t getDroppedSamples() const noexcept { return droppedSamples.load(); }
    std::uint64_t getWrittenSamples() const noexcept { return writtenSamples.load(); }
    bool hasFailed() const noexcept { return failed.load(); }    // o disco recusou a escrita (cheio?): o resto se perde
    float getPeak() const noexcept { return peak.load(); }       // maior |amostra| gravada até agora
    int getNumChannels() const noexcept { return numChannels; }
    const juce::File& getFile() const noexcept { return file; }

    // ---- thread de mensagens ----
    void finish(); // chame só depois que a thread de áudio parou de escrever

private:
    DiskWriter (const juce::File&, std::unique_ptr<juce::AudioFormatWriter>, int numChannels, int capacity, int headerEvery);

    void run() override;
    void drain();
    void writeBlock (int start, int num);

    juce::File file;
    std::unique_ptr<juce::AudioFormatWriter> writer;
    const int numChannels;

    juce::AbstractFifo fifo;
    juce::AudioBuffer<float> ring;

    std::atomic<std::uint64_t> droppedSamples { 0 }, writtenSamples { 0 };
    std::atomic<bool> failed { false };
    std::atomic<float> peak { 0.0f };
    const int headerInterval;      // amostras entre atualizações do cabeçalho
    int sinceHeader = 0;           // thread de disco
    bool finished = false;
};

} // namespace bb
