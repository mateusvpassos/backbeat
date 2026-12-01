#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_core/juce_core.h>

#include <atomic>
#include <map>
#include <memory>
#include <vector>

namespace bb::inst
{

// Uma amostra de instrumento: nota MIDI gravada, camada (soft/hard), áudio mono na taxa do arquivo.
struct Zone
{
    int note = 60;
    bool soft = false;
    juce::String group;   // bateria: id da peça (kick, snare...); vazio nos instrumentos
    juce::AudioBuffer<float> audio;
    double sampleRate = 44100.0;
};

// Amostras dos sons gravados (samples/<inst>/<nota>_<hard|soft>.ogg, manifesto samples.json do Overtone).
// A bateria vem da chave "drums" do manifesto ({ "kick": ["drums/kick_1.ogg", ...] }) e é o "instrumento"
// "drums": uma zona por arquivo, na ordem do manifesto, com Zone::group = id da peça.
// O manifesto é lido no construtor; cada instrumento é carregado na memória numa juce::Thread própria quando
// pedido e publicado por um ponteiro atômico (a thread de áudio só lê: nunca espera nem aloca). As zonas vivem
// até a biblioteca ser destruída; quem toca segura o shared_ptr.
class SampleLibrary
{
public:
    explicit SampleLibrary (const juce::File& samplesDir);
    ~SampleLibrary();

    // Uma biblioteca por pasta, compartilhada por todas as instâncias enquanto alguma existir.
    static std::shared_ptr<SampleLibrary> shared (const juce::File& samplesDir = defaultDir());
    static juce::File defaultDir();   // <pasta do exe>/samples

    void requestLoad (const juce::String& instrument);   // idempotente; instrumento fora do manifesto é ignorado
    const std::vector<Zone>* zonesIfLoaded (const juce::String& instrument) const noexcept;   // nullptr até terminar

    void setLoadingPaused (bool);   // testes: segura a thread de carga (para ver o fallback antes das amostras)

private:
    struct FileRef
    {
        int note;
        bool soft;
        juce::String file;
        juce::String group;
    };

    struct Entry
    {
        std::vector<FileRef> files;
        std::unique_ptr<std::vector<Zone>> owned;
        std::atomic<const std::vector<Zone>*> zones { nullptr };
        bool requested = false;   // sob lock
    };

    class Loader;

    void loadPending();
    std::unique_ptr<std::vector<Zone>> load (const Entry&);

    const juce::File dir;
    std::map<juce::String, Entry> entries;   // chaves fixas depois do construtor
    juce::CriticalSection lock;
    juce::StringArray pending;   // sob lock
    std::atomic<bool> paused { false };
    std::unique_ptr<Loader> loader;
};

// Zona mais próxima da nota na camada da força (soft se vel < 84 e houver soft); nullptr se vazio.
const Zone* pickZone (const std::vector<Zone>&, int note, int velocity) noexcept;

} // namespace bb::inst
