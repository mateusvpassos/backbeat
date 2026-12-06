#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "engine/AudioEngine.h"
#include "engine/PluginHost.h"
#include "mapping/DrumCatalog.h"
#include "mapping/MappingTable.h"
#include "mapping/ProfileManager.h"
#include "timeline/ProjectEditor.h"

#include <array>
#include <functional>
#include <map>
#include <memory>

namespace bb
{

class PluginWindow;

// Instrumentos embutidos: o "caminho" da faixa é "builtin:sons" (Sons Backbeat) ou "builtin:bateria" (Bateria
// Backbeat); não passam pelo PluginHost nem pela fábrica injetável.
bool isBuiltinPath (const juce::String& path);
juce::String builtinDisplayName (const juce::String& path);   // "Sons Backbeat" / "Bateria Backbeat"; "" se não é embutido
juce::String pluginDisplayName (const juce::String& path);    // embutido: o nome dele; VST3: nome do arquivo sem extensão
std::unique_ptr<juce::AudioPluginInstance> createBuiltin (const juce::String& path, juce::String& error);

// Plugins dos instrumentos do projeto (thread de mensagens): o plugin de instrumento de cada instrumento MIDI no
// canal de instrumento do motor (slot i = canal i = Project::instruments[i]). sync() segue o projeto: descarrega o
// que saiu, move o plugin de um instrumento que mudou de posição e enfileira o que falta carregar (um por volta do
// laço de mensagens, para a interface não travar). Janelas dos plugins por instrumento, sempre destruídas antes do
// plugin. Provisório até a Task 3: só o plugin de instrumento (os efeitos ainda não são carregados).
class InstrumentRack final : private juce::Timer
{
public:
    // Cria o plugin a partir do .vst3 (nullptr + error se falhar). Injetável nos testes.
    using Factory = std::function<std::unique_ptr<juce::AudioPluginInstance> (const juce::File&, juce::String& error)>;

    // Plugins VST3 de verdade, abertos pelo PluginHost na taxa/bloco atuais do motor.
    InstrumentRack (AudioEngine& e, PluginHost& host, ProfileManager& p)
        : InstrumentRack (e, p, [&e, &host] (const juce::File& file, juce::String& error)
          {
              const double sr = e.getSampleRate() > 0.0 ? e.getSampleRate() : 44100.0;
              const int bs = e.getBlockSize() > 0 ? e.getBlockSize() : 256;
              const auto start = juce::Time::getMillisecondCounterHiRes();
              auto result = host.loadVst3 (file, sr, bs);
              juce::Logger::writeToLog ("plugin " + file.getFileName() + ": "
                                        + (result.instance != nullptr ? juce::String ("ok") : "erro: " + result.error)
                                        + " em " + juce::String (juce::roundToInt (juce::Time::getMillisecondCounterHiRes() - start)) + " ms");
              error = result.error;
              return std::move (result.instance);
          }) {}

    InstrumentRack (AudioEngine&, ProfileManager&, Factory);
    ~InstrumentRack() override;   // fecha as janelas e descarrega tudo

    // Carrega/descarrega por canal conforme o plugin dos instrumentos MIDI. Nunca recarrega se o caminho do
    // instrumento não mudou (nem depois de um erro); o estado salvo (stateBase64) vale ao carregar.
    void sync (const tl::Project&);
    bool loadNext();                         // carrega o próximo pendente (false = nada pendente)
    void loadAllPending();                   // tudo de uma vez (testes)
    bool isLoading() const;
    juce::String loadingName() const;        // nome do próximo plugin a carregar

    juce::String captureState (int slot);    // estado atual do plugin do slot ("" sem plugin)
    void captureStateOf (tl::ProjectEditor&, int slot);   // só o plugin desse slot (-1 ou sem plugin = nada)
    void captureStates (tl::ProjectEditor&); // estado de cada plugin carregado -> projeto (sem desfazer)

    bool isLoaded (int slot) const;
    juce::String loadError (int slot) const;
    juce::String pluginName (int slot) const;   // nome do plugin carregado, ou do arquivo; "" sem plugin

    void openWindow (int slot);              // abre (ou traz para a frente) a janela do plugin do slot
    void closeAllWindows();
    std::function<void (int slot)> onWindowClosed;   // usuário fechou a janela (salvar o estado)

    void setSsd5Catalog (const DrumCatalog& c) { ssd5Catalog = c; }
    // Peças do plugin: SSD5 = .ssd5kit do kit carregado; outros = General MIDI. Pelo caminho (vale sem carregar).
    DrumCatalog catalogFor (const juce::String& pluginPath) const;
    // Perfil (pelo nome) compilado; vazio ou inexistente = identidade. Em cache até profilesChanged().
    MappingTable mappingFor (int slot, const juce::String& profile) const;
    void profilesChanged() { tableCache.clear(); }

    void unloadAll();
    // Esquece os estados ao vivo guardados (trocar de projeto: ids de instrumento de outro projeto não valem mais).
    void forgetLiveStates() { liveStates.clear(); }
    // Esquece o estado ao vivo de um instrumento num caminho (o estado do projeto passa a valer no próximo load:
    // escolher um som do Sons Backbeat no menu).
    void forgetLiveState (const juce::String& instrumentId, const juce::String& path) { liveStates.erase (instrumentId + "|" + path); }
    // Instrumento ainda carregando (pendente): troca o estado que será aplicado ao abrir. false = não está pendente.
    bool setPendingState (const juce::String& instrumentId, const juce::String& stateBase64);

    std::function<void()> onChanged;          // carregou, descarregou ou falhou

private:
    struct Slot
    {
        juce::String instrumentId, name, path, state, error;
        bool pending = false;
    };

    void timerCallback() override;
    int slotOf (const juce::String& instrumentId) const;
    juce::String windowTitle (int slot) const;   // "plugin · instrumento"
    void notify() { if (onChanged) onChanged(); }

    AudioEngine& engine;
    ProfileManager& profiles;
    Factory factory;
    std::array<Slot, tl::maxInstruments> slots;
    std::map<juce::String, std::unique_ptr<PluginWindow>> windows;   // por id do instrumento
    DrumCatalog ssd5Catalog = DrumCatalog::builtInSsd5();
    mutable std::map<juce::String, MappingTable> tableCache;
    std::map<juce::String, juce::String> liveStates;   // "id do instrumento|caminho" -> estado do plugin ao descarregar

    JUCE_DECLARE_WEAK_REFERENCEABLE (InstrumentRack)
    JUCE_DECLARE_NON_COPYABLE (InstrumentRack)
};

} // namespace bb
