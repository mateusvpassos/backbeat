#pragma once

#include <juce_audio_utils/juce_audio_utils.h>

#include "engine/AudioEngine.h"
#include "engine/InstrumentRack.h"
#include "mapping/DrumCatalog.h"
#include "mapping/ProfileManager.h"
#include "timeline/ProjectEditor.h"
#include "ui/InstrumentCard.h"

#include <functional>
#include <memory>
#include <vector>

namespace bb
{

// O que a tela Instrumentos usa do resto do app.
struct InstrumentsContext
{
    AudioEngine& engine;
    InstrumentRack& rack;
    tl::ProjectEditor& editor;
    ProfileManager& profiles;
    bool preview = false;                                       // --shot: nada abre plugin, MIDI nem captura
    juce::String initialSelection;                              // instrumento escolhido na última sessão
    std::function<void (const juce::String&, bool isError)> setStatus;
    std::function<bool()> transportIdle;                        // nem tocando nem gravando
    std::function<bool()> recordingLocked;                      // gravando (perfil e mapeamento travados)
    std::function<bool()> ensureProject;                        // cria o projeto se ainda não há (false = falhou)
    std::function<juce::StringArray()> inputNames;              // canais de entrada do dispositivo ("" = inativo)
    std::function<juce::String()> inputDeviceName;              // dispositivo de entrada atual (microfone, interface)
    std::function<void()> showAudioSettings;                    // diálogo da engrenagem (escolher a entrada)
    std::function<juce::StringArray()> profileNames;            // perfis (cache do app: relê o disco só quando mudam)
    std::function<juce::Array<juce::MidiDeviceInfo>()> midiDevices;   // lista nova (também guardada pelo app)
    std::function<bool (const juce::String& midiId)> midiOpen;
    std::function<bool (const juce::String& exe)> appCapturing;
    std::function<juce::StringArray()> extraPluginFolders;
    std::function<void (const juce::StringArray&)> setExtraPluginFolders;
    std::function<void()> addPluginFolder;
    std::function<void (std::function<void (const juce::String& exe)>)> askApp;   // pergunta o .exe de um programa
    std::function<juce::String()> takeTrackForNew;                  // faixa que recebe o instrumento novo (pedido da timeline); esvazia o pedido
    std::function<juce::StringArray (const juce::String& id)> loopUsers;   // nomes dos loops que usam o instrumento
    std::function<void (const juce::String& id)> selected;      // o instrumento escolhido mudou (mapeamento, "testar")
    std::function<void (const juce::String& id, const juce::String& profile)> setProfile;
    std::function<void (const juce::String& id)> openMapping;
    std::function<void()> refreshMidi;                          // "Atualizar" (dispositivos e perfis)
    std::function<void()> panic;
    std::function<void()> changed;                              // instrumento mudou por aqui (Tocar e legendas da timeline)
    std::function<void (int mode)> setMidiTiming;               // 0 = menor latência, 1 = ritmo estável
};

// Tela Instrumentos (Ctrl+2): barra com "Adicionar instrumento", lista de cartões e, embaixo, a área de bateria
// (pads de teste, "bata num pad") do instrumento escolhido quando ele é de bateria.
class InstrumentsPage final : public juce::Component
{
public:
    explicit InstrumentsPage (InstrumentsContext);
    ~InstrumentsPage() override;

    void refresh();              // relê o projeto e o rack (só com a tela visível)
    void tick();                 // ~30 Hz, só com a tela visível: medidores e o brilho da nota
    void setMidiTimingChoice (int mode);

    juce::String selectedId() const;           // "" = sem instrumento; sem escolha válida, o primeiro
    void select (const juce::String& id);
    void openAddMenu() { showAddMenu(); }      // "Novo instrumento..." da timeline

    // "Bata num pad": última nota, detalhe (→ peça, força, canal) e o último controle.
    void noteHit (const juce::String& title, const juce::String& detail);
    void setOtherInfo (const juce::String&);

    // Operações por id (também usadas pelos menus de origem da timeline).
    void changePlugin (const juce::String& id, const juce::String& path);          // "Trocar instrumento", com desfazer
    void chooseSonsPreset (const juce::String& id, const juce::String& presetId);
    void choosePluginFile (const juce::String& id);
    juce::PopupMenu sonsPresetMenu (const juce::String& id) const;                 // ids sonsPresetBaseId + i
    juce::String currentSonsPreset (const juce::String& id) const;
    void setMidiInput (const juce::String& id, const juce::String& identifier, const juce::String& name);
    static constexpr int sonsPresetBaseId = 30000;

    // Ctrl+Z / Ctrl+Y (ou Ctrl+Shift+Z): desfazer e refazer do projeto (travado tocando e gravando).
    bool handleKeyPressed (const juce::KeyPress&);

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    class List;
    struct InputChoice;

    int indexOf (const juce::String& id) const;
    const tl::Instrument* find (const juce::String& id) const;
    InstrumentCardView makeView (const tl::Instrument&, int index, const juce::StringArray& inputNames) const;
    void rebuildCards();
    void updateDrumArea();
    void layoutAll();

    // instrumentos
    void showAddMenu();
    void addInstrument (const tl::InstrumentInput&);
    void askRemove (const juce::String& id);
    void removeInstrument (const juce::String& id);
    void moveInstrument (const juce::String& id, int delta);   // -1 sobe, +1 desce (muda o canal do motor)
    void renameInstrument (const juce::String& id, const juce::String& name);
    void setInput (const juce::String& id, const tl::InstrumentInput&);
    void commitGain (const juce::String& id, double db);
    void toggleMonitor (const juce::String& id);

    // menus
    void showInputMenu (const juce::String& id, juce::Component& target);
    void showPluginMenu (const juce::String& id, juce::Component& target);
    void showEffectMenu (const juce::String& id, juce::Component& target);
    void showProfileMenu (const juce::String& id, juce::Component& target);
    void chooseInput (const InputChoice&, std::function<void (const tl::InstrumentInput&)> onChosen);

    // cadeia
    void chooseKit (const juce::String& id, int kit);
    void addEffect (const juce::String& id, const juce::String& path);
    void chooseEffectFile (const juce::String& id);
    void removeEffect (const juce::String& id, int index);
    void moveEffect (const juce::String& id, int index, int delta);
    void toggleEffect (const juce::String& id, int index);
    bool requireIdle (const juce::String& what);

    InstrumentsContext ctx;

    juce::Label titleLabel, infoLabel;
    juce::TextButton addButton { L"Adicionar instrumento" }, refreshButton { "Atualizar" }, panicButton { L"Pânico" };

    juce::Viewport viewport;
    std::unique_ptr<List> list;
    std::vector<std::unique_ptr<InstrumentCard>> cards;
    std::vector<juce::String> cardIds;

    // área de bateria
    juce::Label drumHeader, noteLabel, noteDetail, otherLabel, timingLabel, padsLabel;
    juce::ComboBox timingCombo;
    std::vector<std::unique_ptr<juce::TextButton>> padButtons;
    juce::String padsSignature;
    float noteFlash = 0.0f;
    bool lastLocked = false, lastRecordingLocked = false;   // para refazer os cartões quando o transporte muda
    bool drumVisible = false;
    juce::Rectangle<int> toolbarArea, drumArea;

    juce::String selection;
    std::unique_ptr<juce::FileChooser> fileChooser;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (InstrumentsPage)
};

} // namespace bb
