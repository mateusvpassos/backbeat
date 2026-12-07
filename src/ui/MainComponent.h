#pragma once

#include <juce_audio_utils/juce_audio_utils.h>

#include "engine/AudioEngine.h"
#include "engine/InstrumentRack.h"
#include "engine/MidiInputRouter.h"
#include "engine/PluginHost.h"
#include "engine/TimelinePlayer.h"
#include "input/GlobalHotkeys.h"
#include "looper/LooperSession.h"
#include "mapping/DrumCatalog.h"
#include "mapping/ProfileManager.h"
#include "practice/PracticeStore.h"
#include "rec/MixExporter.h"
#include "rec/Recorder.h"
#include "capture/AppCaptures.h"
#include "timeline/ProjectEditor.h"
#include "timeline/ProjectSession.h"
#include "timeline/WaveformPeaks.h"
#include "ui/LevelMeter.h"
#include "ui/LooperPage.h"
#include "ui/MappingWindow.h"
#include "ui/PlayPage.h"
#include "ui/PracticePage.h"
#include "ui/ModeRail.h"
#include "ui/PluginWindow.h"
#include "ui/ShellModel.h"
#include "ui/TimelineView.h"
#include "ui/TransportBar.h"
#include "util/Settings.h"

#include <map>
#include <memory>
#include <optional>
#include <vector>

namespace bb
{

class MainComponent final : public juce::Component,
                            public TransportControl,
                            private juce::Timer,
                            private juce::ChangeListener
{
public:
    // preview = true: só a interface (sem áudio, MIDI, plugin, Chrome e atalhos globais), para o --shot.
    explicit MainComponent (bool preview = false);
    ~MainComponent() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    bool keyPressed (const juce::KeyPress&) override;
    bool keyStateChanged (bool isKeyDown) override;

    void openMappingWindow() { setMode (Mode::bateria); toggleMappingWindow(); } // também via linha de comando: --mapeamento

    // Modo do trilho: troca só a página visível (o motor e a gravação não são tocados). Salvo em ui.modo.
    void setMode (Mode);
    void showPracticeDemo (const juce::String& kind) { if (practicePage != nullptr) practicePage->showDemo (kind); }   // --pratica-demo

    // TransportControl (barra de transporte)
    TransportSnapshot transportSnapshot() override;
    void togglePlay() override;
    void toggleRecord() override;
    void stopTransport() override;
    void setBpm (double) override;
    void setMetronomeOn (bool) override;
    void setCountInBars (int) override;
    void setLoopOn (bool) override;
    void setMasterGainDb (double db, bool commit) override;

    // Abre um projeto (Projeto › Abrir; no --shot, --projeto=<pasta>, só leitura).
    bool openProject (const juce::File& folder);

    // Conteúdo do diálogo Configurações de áudio (engrenagem); também usado pelo --shot --configuracoes.
    std::unique_ptr<juce::Component> createAudioSettingsPanel();

private:
    // Mapeamento (F2)
    void loadCatalog (const juce::File& kitFile);
    void chooseKitFile();
    void onProfileChanged();
    void refreshProfileCombo();
    void updateGlobalHotkeys();
    void runCommand (Command c);
    void toggleMappingWindow();
    void releaseHeldKeys();

    // Gravação (F3)
    void updateTransportUi();
    void updateCaptureStatus();             // status das capturas dos programas usados pelas faixas

    // Volumes (master na barra, bateria na página Bateria) e entradas
    void setupMixer();
    void loadMixerSettings();
    juce::StringArray inputChannelNames() const;   // pelo índice do canal do dispositivo; "" = inativo
    void updateInputCaptions();
    void syncEngineTracks();                // faixas da timeline -> canais de faixa do motor (slot i = faixa i)
    void applyInstrumentRouting (bool retryMidi = false);        // entrada MIDI e mapeamento das faixas de instrumento
    // Faixa de instrumento que a página Bateria edita: a do seletor "Faixa" (bateria.faixa, por id); se ela não
    // existe mais, a primeira faixa de instrumento. -1 / nullptr sem faixa de instrumento.
    int editedSlot() const;
    const tl::Track* editedTrack() const;
    juce::String editedPluginName() const;  // nome do plugin dela ("sem plugin")
    // Provisório (Tasks 4–5 trocam a página Bateria e as telas por instrumentos): canal de instrumento do motor da
    // faixa no slot (= índice do instrumento dela; -1 sem instrumento) e o da faixa editada.
    int channelOf (int trackSlot) const;
    int editedChannel() const { return channelOf (editedSlot()); }
    juce::String instrumentIdOf (int trackSlot) const;   // id do instrumento da faixa no slot ("" sem instrumento)
    juce::String editedInstrumentId() const { return instrumentIdOf (editedSlot()); }
    const tl::Instrument* editedInstrument() const;
    int pcListenerSlot() const;             // primeira faixa de instrumento que ouve o teclado do PC com "ouvir" (-1)
    void syncEditedTrack();                 // seletor, perfil, botões, volume e catálogo da página Bateria seguem a faixa
    void refreshTrackSelector();            // itens do seletor "Faixa" (ou o aviso sem faixa de instrumento)
    void selectEditedTrack (const juce::String& trackId);   // escolha no seletor (salva em bateria.faixa)
    void createInstrumentTrack();           // "Faixa › Instrumento" e o botão da página Bateria
    void createPlayTrack();                 // botão da tela Tocar: faixa nova com Sons Backbeat, ouvindo
    void refreshProfileNames();             // relê os perfis do disco (Atualizar e ao mostrar a página Bateria)
    void updateCompensationInfo();
    int inputCompensationSamples() const;
    juce::File recordingsDirectory() const;

    // Projeto da timeline
    void openLastProject();                 // projeto.ultimo; na prévia só leitura
    void projectOpened (const juce::File& folder, bool isNew = false);   // depois de criar/abrir: configurações, cursor e zoom (novo: tempo das configurações)
    void setProjectMeta();                  // BPM/compasso do motor -> projeto (sem desfazer)
    bool ensureProject();                   // cria "Projeto AAAA-MM-DD" na pasta de gravação se não houver
    void onProjectChanged();                // salvar, plano do player, taxa e loop do motor
    void prepareTimelinePlayer();           // dispositivo abriu ou trocou de taxa
    void adoptFinishedTake();               // take que acabou de gravar vira clipe
    bool checkSampleRate();                 // taxa do projeto x dispositivo (mensagem na linha de status)
    void updateProjectLabels();
    bool transportIdle() const;             // nem tocando nem gravando
    void seekTo (tl::SamplePos);            // clique na régua/timeline (tocando: para e volta a tocar dali)
    TimelineView::SourceInfo describeSource (int trackIndex, const tl::Source&) const;
    // Menu de origem. Sem current ("Faixa"): Áudio ▸ (Entrada ▸ / Programa ▸ / Nenhuma) e Instrumento. Faixa de
    // áudio: Nenhuma / Instrumento / Entrada ▸ / Programa ▸. Faixa de instrumento: showInstrumentMenu.
    void showSourceMenu (juce::Component& target, const std::optional<tl::Source>& current,
                         std::function<void (const tl::Source&)> onChosen);
    // Cabeçalho da faixa de instrumento: Entrada MIDI ▸ / Instrumento ▸ / Abrir instrumento / Áudio ▸ (onChosen).
    void showInstrumentMenu (juce::Component& target, const juce::String& trackId,
                             std::function<void (const tl::Source&)> onChosen);
    // Itens de áudio dos menus de origem: Entrada ▸ e Programa ▸ (apps = programas listados, pelo id do item).
    void addAudioSourceItems (juce::PopupMenu& into, const std::optional<tl::Source>& current, juce::StringArray& apps) const;
    bool chooseAudioSourceItem (int id, const juce::StringArray& apps, const std::function<void (const tl::Source&)>& onChosen);
    // Entrada MIDI da faixa ("" = nenhuma, "pc" = teclado do PC e pads), com desfazer; não mexe em "ouvir".
    void setTrackMidiInput (const juce::String& trackId, const juce::String& identifier, const juce::String& name);
    void askOtherApp (std::function<void (const tl::Source&)> onChosen);

    // Página Gravar: barra de ferramentas (Projeto, + Faixa, Importar áudio, Exportar mix)
    void showProjectMenu();
    void showAddTrackMenu();
    void newProject();
    void chooseProjectToOpen();
    void chooseOldTake();
    void importOldTake (const juce::File& takeFolder);
    void chooseAudioToImport();
    void importAudio (const juce::StringArray& files);
    void exportTimeline();

    // Metrônomo, contagem e exportação (F6)
    void setupMetronome();
    void setupPractice();                   // biblioteca e recordes do Praticar
    void setupLooper();                     // sessão, tela, atalhos e configurações looper.*
    void looperProjectOpened (bool load);   // load: lê o looper do projeto (abrir/novo); senão só liga (projeto criado na 1ª gravação)
    void onLooperChanged();
    void loadMetronomeSettings();
    void saveMetronomeSettings();
    void tapTempo();
    bool tempoLocked() const;   // andamento e compasso vão para o .mid: travados enquanto grava

    // Trabalho de disco da interface (importar, abrir take antigo, exportar): um por vez, numa juce::Thread.
    class Job;
    std::unique_ptr<Job> job;
    bool startJob (const juce::String& label, std::function<void (Job&)> work, std::function<void()> finished);
    void pollJob();
    void showAbout();

    // Inicialização
    void openAudioDevice();
    void applyPreferredAsioSetup();
    void updateMidiCombo();
    void applyBateriaLocks();                         // entrada MIDI e Trocar plugin travados ao tocar/gravar
    void changeInstrument (const juce::String& trackId, const juce::String& path);   // "Trocar instrumento", com desfazer (path: .vst3 ou "builtin:...")
    // Som do Sons Backbeat escolhido no menu da faixa: faixa já com o Sons carregado = só troca o som (sem desfazer);
    // senão "Trocar instrumento" para o Sons já com esse som (vence o estado ao vivo guardado no rack).
    void chooseSonsPreset (const juce::String& trackId, const juce::String& presetId);
    juce::PopupMenu sonsPresetMenu (int slot, const juce::String& currentPath) const;   // "Sons Backbeat ▸" (ids sonsPresetBaseId + i)
    juce::String currentSonsPreset (int slot) const;   // som do Sons carregado no slot ("" se não é Sons ou não carregou)
    static constexpr int sonsPresetBaseId = 30000;

    // Persistência
    void saveDeviceState();
    bool audioFallback = false; // ASIO ocupado na abertura: WASAPI provisório, não salvo
    juce::Component::SafePointer<juce::DialogWindow> settingsDialog;
    void captureInstrumentStates();               // estado dos plugins -> projeto (sem desfazer)

    // Interface
    void showAudioSettings();
    void choosePluginFile (const juce::String& trackId);
    void showPluginMenu();                        // VST3 instalados + "Outro arquivo..." + pastas extras
    void addPluginFolder();
    juce::StringArray extraPluginFolders() const; // settings "plugin.pastas"
    void setExtraPluginFolders (const juce::StringArray& folders);
    // plugin.caminho/estados (e o formato antigo estadoDe/estado) só são lidos aqui, para migrar projetos v1/v2.
    tl::LegacyDrumSettings legacyDrumSettings() const;
    juce::String storedStateFor (const juce::File& file) const;
    void onRackChanged();                         // plugin carregou/falhou/saiu: status, botões, cabeçalhos
    void updatePluginControls();                  // botões do painel Plugin pela faixa editada
    void updateCatalog (bool force = false);      // peças do plugin da faixa editada (SSD5 = .ssd5kit; outros = GM)
    static constexpr int noProfileId = 10000;     // item "Nenhum" do combo de perfil
    static constexpr int missingProfileId = 10001;// perfil da faixa que não existe mais (identidade)
    juce::StringArray profileNames;               // cache de profiles.names() (atualizado quando um perfil muda)
    juce::String lastProfileName;                 // perfil ativo antes da última mudança no mapeamento
    juce::String editedTrackId;                   // escolha do seletor "Faixa" (bateria.faixa)
    juce::StringArray trackSelectorIds;           // id da faixa de cada item do seletor (id do item = índice + 1)
    static constexpr int midiPcId = 1000, midiNoneId = 1001, midiMissingId = 1002;   // itens fixos do combo de entrada
    void refreshMidiDevices();
    void refreshOutputPairs();
    void updateDeviceStatus();
    void drainMidiMonitor();
    void setStatus (const juce::String& text, bool isError = false);

    void timerCallback() override;
    void changeListenerCallback (juce::ChangeBroadcaster*) override;

    // Casca do Studio
    void applyModeVisibility();
    std::vector<juce::Component*> pageComponents (Mode);
    void layoutBateriaPage (juce::Rectangle<int> page);
    void layoutGravarPage (juce::Rectangle<int> page);

    const bool preview;

    // ---- núcleo (ordem de destruição tratada no destrutor) ----
    Settings settings { Settings::defaultDataDirectory() };
    juce::AudioDeviceManager deviceManager;
    AudioEngine engine;
    Recorder recorder { engine };
    tl::ProjectEditor projectEditor;
    tl::ProjectSession project { projectEditor };
    looper::LooperSession looperSession { engine, projectEditor };   // depois do motor e do projeto (destruído antes)
    practice::PracticeStore practiceStore { settings.getDataDirectory(), practice::PracticeStore::defaultBuiltinDirectory() };
    TimelinePlayer timelinePlayer;          // desligado do motor antes de prepare() e da destruição
    double playerSampleRate = 0.0;
    juce::File recordingTakeDir;            // take em gravação (vira clipe ao terminar)
    std::optional<tl::SamplePos> pendingSeek;   // clique durante a reprodução: toca dali quando parar
    AppCaptures appCaptures { engine };     // capturas dos programas usados pelas faixas
    MidiInputRouter midiRouter { engine };
    PluginHost pluginHost;
    std::unique_ptr<juce::FileChooser> fileChooser;

    DrumCatalog catalog = DrumCatalog::builtInSsd5();
    ProfileManager profiles { settings.getDataDirectory() };
    InstrumentRack rack { engine, pluginHost, profiles };   // plugins das faixas de instrumento e janelas deles
    bool rackWasLoading = false;
    MappingContext mappingContext { profiles, catalog, engine, [this] { chooseKitFile(); } };
    std::unique_ptr<MappingWindow> mappingWindow;
    GlobalHotkeys hotkeys;
    std::map<int, int> heldKeys;  // keyCode → nota tocando (teclado do PC)
    juce::StringArray hotkeyFailures;

    // ---- interface ----
    juce::Label titleLabel, subtitleLabel;
    juce::TextButton openPluginButton { "Abrir plugin" },
                     choosePluginButton { "Trocar plugin" }, saveStateButton { "Salvar estado" },
                     panicButton { L"Pânico" }, refreshMidiButton { "Atualizar" };

    juce::Label deviceHeader, deviceLabel, latencyLabel, perfLabel, pluginHeader;
    juce::Label midiHeader, midiInputLabel, timingLabel, lastNoteLabel, lastNoteDetail, lastOtherLabel;
    juce::ComboBox midiCombo, timingCombo;
    juce::Label trackLabel, noTrackLabel;         // seletor "Faixa" da página Bateria (ou o aviso sem faixa)
    juce::ComboBox trackCombo;
    juce::TextButton createTrackButton { "Criar faixa de instrumento" };
    juce::Label profileLabel;
    juce::ComboBox profileCombo;
    juce::TextButton mappingButton { "Mapeamento..." };

    // Volume da faixa editada (o mesmo do cabeçalho na timeline), no painel Plugin da página Bateria.
    juce::Label drumVolumeLabel;
    juce::Slider drumVolumeSlider;
    LevelMeter drumMeter;
    juce::Rectangle<int> leftColumn, rightColumn, topArea, toolbarArea;

    juce::Label metronomeHeader, signatureLabel, metronomeVolumeLabel;
    juce::Slider metronomeVolumeSlider;
    juce::TextButton tapButton { "Tap" }, exportButton { "Exportar mix" }, aboutButton { "Sobre" };
    juce::ComboBox signatureCombo;
    std::vector<double> tapTimes;

    // Estado do transporte que antes morava nos widgets (mesmas chaves de configuração: metronomo.*).
    bool metronomeOn = false;
    int countInBars = 1;
    bool metronomeSettingsDirty = false;   // BPM arrastado na barra: salvo pelo timer, não a cada passo
    float masterPeakL = 0.0f, masterPeakR = 0.0f;
    bool masterClipped = false;
    double masterDb = 0.0;                 // volume master (barra de transporte; mixer.masterDb)

    ModeRail rail;
    std::unique_ptr<TransportBar> transportBar;
    Mode mode = Mode::bateria;

    // Página Gravar: timeline (o PeakCache vive mais que ela).
    tl::PeakCache peakCache { [this] { if (timeline != nullptr) timeline->markDirty(); } };
    std::unique_ptr<TimelineView> timeline;
    std::unique_ptr<PlayPage> playPage;      // modo Tocar
    std::unique_ptr<LooperPage> looperPage;  // modo Looper
    std::unique_ptr<PracticePage> practicePage;   // modo Praticar
    struct LooperTicker final : juce::Timer
    {
        std::function<void()> tick;
        void timerCallback() override { if (tick) tick(); }
    } looperTicker;                          // 60 Hz: poll do looper (sempre) e cartões (com a tela aberta)
    juce::StringArray looperErrorsShown;     // cada arquivo de camada que falhou é avisado uma vez
    juce::Label pageTitle, pageInfo;
    juce::TextButton projectButton { "Projeto" }, addTrackButton { "Faixa" }, importButton { L"Importar áudio" };

    // Seção extra das Configurações de áudio (engrenagem): saída, ajuste fino das entradas e capturas.
    // Os widgets moram aqui e são emprestados ao diálogo enquanto ele está aberto.
    juce::Label outputPairLabel, compensationLabel, compensationInfo, captureHeader, captureStatusLabel, captureTipLabel;
    juce::ComboBox outputCombo;
    juce::Slider compensationSlider;
    std::unique_ptr<juce::Drawable> logo;

    // Layout da família: barra do topo de 40px; título do painel, linha do .panel-head e conteúdo.
    static constexpr int headerHeight = 40;
    static constexpr int headGap = 22;
    static int buttonWidth (juce::TextButton& b);  // texto + ícone + padding de 11px
    void paintPanelHead (juce::Graphics&, juce::Label& header, const char* icon, juce::Rectangle<float> panelArea);
    juce::Label statusLabel;

    juce::Array<juce::MidiDeviceInfo> midiDevices;
    juce::Array<int> outputPairStarts;
    int timerTicks = 0;
    float noteFlash = 0.0f;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MainComponent)
};

} // namespace bb
