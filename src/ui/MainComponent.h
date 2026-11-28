#pragma once

#include <juce_audio_utils/juce_audio_utils.h>

#include "engine/AudioEngine.h"
#include "engine/InstrumentRack.h"
#include "engine/MidiInputRouter.h"
#include "engine/PluginHost.h"
#include "engine/TimelinePlayer.h"
#include "input/GlobalHotkeys.h"
#include "mapping/DrumCatalog.h"
#include "mapping/ProfileManager.h"
#include "rec/MixExporter.h"
#include "rec/Recorder.h"
#include "capture/AppCaptures.h"
#include "timeline/ProjectEditor.h"
#include "timeline/ProjectSession.h"
#include "timeline/WaveformPeaks.h"
#include "ui/LevelMeter.h"
#include "ui/MappingWindow.h"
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
    int firstInstrumentSlot() const;        // faixa de instrumento que a página Bateria edita (por enquanto, a 1ª)
    const tl::Track* editedTrack() const;   // essa faixa (nullptr sem faixa de instrumento)
    juce::String editedPluginName() const;  // nome do plugin dela ("sem plugin")
    void syncEditedTrack();                 // perfil, botões e catálogo da página Bateria seguem a faixa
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
    // Menu de origem (cabeçalho da faixa e "Faixa"): Nenhuma / Bateria / Entrada ▸ / Programa ▸.
    void showSourceMenu (juce::Component& target, const std::optional<tl::Source>& current,
                         std::function<void (const tl::Source&)> onChosen);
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
    void openMidiInput (const juce::String& identifier);
    void updateMidiCombo();
    void changeInstrument (const juce::File& file);   // plugin da faixa editada ("Trocar instrumento", com desfazer)
    juce::String defaultInstrumentPath() const;       // plugin da faixa Bateria de projeto novo

    // Persistência
    void saveDeviceState();
    bool audioFallback = false; // ASIO ocupado na abertura: WASAPI provisório, não salvo
    juce::Component::SafePointer<juce::DialogWindow> settingsDialog;
    void captureInstrumentStates();               // estado dos plugins -> projeto (sem desfazer)

    // Interface
    void showAudioSettings();
    void choosePluginFile();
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
    juce::Label profileLabel;
    juce::ComboBox profileCombo;
    juce::TextButton mappingButton { "Mapeamento..." };

    // Volume da bateria ao vivo (barramento do plugin), no painel Plugin da página Bateria.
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
    void paintPanelHead (juce::Graphics&, juce::Label& header, const char* icon, juce::Rectangle<float> panel);
    juce::Label statusLabel;

    juce::Array<juce::MidiDeviceInfo> midiDevices;
    juce::Array<int> outputPairStarts;
    int timerTicks = 0;
    float noteFlash = 0.0f;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MainComponent)
};

} // namespace bb
