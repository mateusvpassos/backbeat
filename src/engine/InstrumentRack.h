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

// Instrumentos embutidos: o "caminho" do plugin é "builtin:sons" (Sons Backbeat) ou "builtin:bateria" (Bateria
// Backbeat); não passam pelo PluginHost nem pela fábrica injetável.
bool isBuiltinPath (const juce::String& path);
juce::String builtinDisplayName (const juce::String& path);   // "Sons Backbeat" / "Bateria Backbeat"; "" se não é embutido
juce::String pluginDisplayName (const juce::String& path);    // embutido: o nome dele; VST3: nome do arquivo sem extensão
std::unique_ptr<juce::AudioPluginInstance> createBuiltin (const juce::String& path, juce::String& error);

// Plugins dos instrumentos do projeto (thread de mensagens). Canal do motor c = Project::instruments[c]: o plugin
// de instrumento (só entrada MIDI; "index" -1) e os efeitos em ordem (index 0.. = posição em Instrument::effects,
// qualquer entrada). sync() segue o projeto: descarrega o que saiu, move o plugin que mudou de canal ou de posição
// (mesmo instrumento e caminho: nunca recarrega) e enfileira o que falta carregar (um por volta do laço de
// mensagens, para a interface não travar). O estado de cada plugin descarregado fica num cache por (instrumento,
// posição, caminho): desfazer o apagar volta com o estado mexido. Janelas por plugin, sempre destruídas antes dele.
class InstrumentRack final : private juce::Timer
{
public:
    // Cria o plugin a partir do .vst3 (nullptr + error se falhar); instrument = papel na cadeia (instrumento ou
    // efeito: decide o tipo preferido num .vst3 com os dois e os barramentos). Injetável nos testes.
    using Factory = std::function<std::unique_ptr<juce::AudioPluginInstance> (const juce::File&, bool instrument,
                                                                              juce::String& error)>;

    // Plugins VST3 de verdade, abertos pelo PluginHost na taxa/bloco atuais do motor.
    InstrumentRack (AudioEngine& e, PluginHost& host, ProfileManager& p)
        : InstrumentRack (e, p, [&e, &host] (const juce::File& file, bool instrument, juce::String& error)
          {
              const double sr = e.getSampleRate() > 0.0 ? e.getSampleRate() : 44100.0;
              const int bs = e.getBlockSize() > 0 ? e.getBlockSize() : 256;
              const auto start = juce::Time::getMillisecondCounterHiRes();
              auto result = host.loadVst3 (file, sr, bs, instrument);
              juce::Logger::writeToLog ("plugin " + file.getFileName() + ": "
                                        + (result.instance != nullptr ? juce::String ("ok") : "erro: " + result.error)
                                        + " em " + juce::String (juce::roundToInt (juce::Time::getMillisecondCounterHiRes() - start)) + " ms");
              error = result.error;
              return std::move (result.instance);
          }) {}

    InstrumentRack (AudioEngine&, ProfileManager&, Factory);
    ~InstrumentRack() override;   // fecha as janelas e descarrega tudo

    // Carrega/descarrega/move conforme os instrumentos. Nunca recarrega se instrumento, posição e caminho não
    // mudaram (nem depois de um erro); o estado salvo (stateBase64) vale ao carregar, se o cache não tiver um.
    void sync (const tl::Project&);
    bool loadNext();                         // carrega o próximo pendente (false = nada pendente ou cadeia travada)
    void loadAllPending();                   // tudo de uma vez (testes)
    bool isLoading() const;
    juce::String loadingName() const;        // nome do próximo plugin a carregar

    // Gravando: a cadeia de efeitos fica como está (trocar/adicionar/remover/mover/ligar efeito espera) e nada
    // carrega, para a latência do canal (recordSkipFor) não mudar no meio do take. Destravar aplica o último sync.
    void setChainLocked (bool);
    bool isChainLocked() const { return chainLocked; }

    // index: -1 = plugin de instrumento, 0.. = efeito nessa posição.
    juce::String captureState (const juce::String& instrumentId, int index = -1);   // "" sem plugin
    void captureStateOf (tl::ProjectEditor&, const juce::String& instrumentId);    // instrumento + efeitos dele
    void captureStates (tl::ProjectEditor&); // estado de cada plugin carregado -> projeto (sem desfazer)

    bool isLoaded (const juce::String& instrumentId, int index = -1) const;
    juce::String loadError (const juce::String& instrumentId, int index = -1) const;
    juce::String pluginName (const juce::String& instrumentId, int index = -1) const;   // carregado, ou do arquivo; "" sem plugin

    void openWindow (const juce::String& instrumentId, int index = -1);   // abre (ou traz para a frente)
    void closeAllWindows();
    std::function<void (const juce::String& instrumentId, int index)> onWindowClosed;   // usuário fechou (salvar o estado)

    // Plugin de instrumento x efeito, para marcar nos menus sem abrir cada .vst3: conhecido só depois de carregado
    // uma vez nesta sessão (PluginDescription::isInstrument); embutidos = instrumento.
    enum class PluginKind { unknown, instrument, effect };
    PluginKind kindOf (const juce::String& pluginPath) const;

    void setSsd5Catalog (const DrumCatalog& c) { ssd5Catalog = c; }
    // Peças do plugin: SSD5 = .ssd5kit do kit carregado; outros = General MIDI. Pelo caminho (vale sem carregar).
    DrumCatalog catalogFor (const juce::String& pluginPath) const;
    // Perfil do instrumento (o do último sync) compilado; sem perfil ou inexistente = identidade. Em cache até
    // profilesChanged().
    MappingTable mappingFor (const juce::String& instrumentId) const;
    void profilesChanged() { tableCache.clear(); }

    // Empresta os plugins do instrumento (já abertos e com as amostras carregadas) para processar fora do tempo real:
    // o canal fica mudo e o rack congelado até giveBack(). Chame captureStateOf antes. Fecha as janelas deles.
    // false + error: carregando, com erro ou nada para emprestar. withInstrument = plugin de instrumento + efeitos
    // ligados; senão só os efeitos.
    struct Borrowed
    {
        struct Item { int index = -1; juce::String path; std::unique_ptr<juce::AudioPluginInstance> plugin; };
        juce::String instrumentId;
        std::vector<Item> items;   // na ordem da cadeia

        std::vector<juce::AudioPluginInstance*> chain() const
        {
            std::vector<juce::AudioPluginInstance*> out;
            for (const auto& i : items)
                out.push_back (i.plugin.get());
            return out;
        }
    };
    bool borrow (const juce::String& instrumentId, bool withInstrument, Borrowed&, juce::String& error);
    void giveBack (Borrowed);
    bool isLending() const { return lent > 0; }

    void unloadAll();
    // Esquece os estados ao vivo guardados (trocar de projeto: ids de instrumento de outro projeto não valem mais).
    void forgetLiveStates() { liveStates.clear(); }
    // Esquece o estado ao vivo de um plugin (o estado do projeto passa a valer no próximo load: escolher um som do
    // Sons Backbeat no menu, ou um efeito novo no lugar de um apagado com o mesmo caminho).
    void forgetLiveState (const juce::String& instrumentId, int index, const juce::String& path) { liveStates.erase (liveKey (instrumentId, index, path)); }
    void forgetLiveState (const juce::String& instrumentId, const juce::String& path) { forgetLiveState (instrumentId, -1, path); }
    // Plugin de instrumento ainda carregando (pendente): troca o estado que será aplicado ao abrir. false = não está pendente.
    bool setPendingState (const juce::String& instrumentId, const juce::String& stateBase64);

    std::function<void()> onChanged;          // carregou, descarregou ou falhou

private:
    static constexpr int unitsPerChannel = 1 + tl::maxEffects;   // unidade 0 = instrumento, 1.. = efeitos

    struct Unit
    {
        juce::String path, state, projectState, error;   // state = a aplicar ao abrir; projectState = o do projeto no último sync
        bool bypass = false, pending = false;
    };
    struct Channel
    {
        juce::String instrumentId, name, profile;
        std::array<Unit, unitsPerChannel> units;
    };
    struct WantedUnit { juce::String path, state; bool bypass = false; };
    struct Wanted
    {
        juce::String instrumentId, name, profile;
        std::array<WantedUnit, unitsPerChannel> units;
    };

    static juce::String liveKey (const juce::String& instrumentId, int index, const juce::String& path)
    {
        return instrumentId + "|" + juce::String (index) + "|" + path;
    }
    static int indexOfUnit (int u) { return u - 1; }
    static int unitOfIndex (int index) { return index + 1; }

    void apply();
    void timerCallback() override;
    void startLoadingTimer();
    int channelOf (const juce::String& instrumentId) const;
    juce::AudioPluginInstance* pluginAt (int c, int unit) const;
    std::unique_ptr<juce::AudioPluginInstance> putPlugin (int c, int unit, std::unique_ptr<juce::AudioPluginInstance>);
    const Unit* unitOf (const juce::String& instrumentId, int index) const;
    bool locate (const juce::AudioPluginInstance*, int& c, int& unit) const;
    juce::String windowTitle (int c, int unit) const;   // "plugin · instrumento"
    void destroyPlugin (std::unique_ptr<juce::AudioPluginInstance>);   // janela antes
    void notify() { if (onChanged) onChanged(); }

    AudioEngine& engine;
    ProfileManager& profiles;
    Factory factory;
    std::array<Channel, tl::maxInstruments> channels;
    std::array<Wanted, tl::maxInstruments> wanted;      // último sync (reaplicado ao destravar a cadeia)
    bool chainLocked = false;
    int lent = 0;                 // instrumentos emprestados (borrow)
    bool frozen() const { return chainLocked || lent > 0; }
    std::map<const juce::AudioPluginInstance*, std::unique_ptr<PluginWindow>> windows;
    std::map<juce::String, PluginKind> kinds;           // caminho -> tipo, aprendido ao carregar
    DrumCatalog ssd5Catalog = DrumCatalog::builtInSsd5();
    mutable std::map<juce::String, MappingTable> tableCache;
    std::map<juce::String, juce::String> liveStates;    // liveKey -> estado do plugin ao descarregar

    JUCE_DECLARE_WEAK_REFERENCEABLE (InstrumentRack)
    JUCE_DECLARE_NON_COPYABLE (InstrumentRack)
};

} // namespace bb
