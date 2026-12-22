#include "ui/MainComponent.h"

#include "rec/TakeRecovery.h"
#include "timeline/EffectRender.h"
#include "timeline/MidiClip.h"
#include "ui/WindowChrome.h"
#include "ui/Icons.h"

#include "ui/AboutWindow.h"
#include "ui/LooperModel.h"
#include "timeline/AudioImporter.h"
#include "timeline/Mp3Encoder.h"
#include "timeline/TimelineExporter.h"
#include "instruments/SonsInstrument.h"
#include "instruments/SynthPresets.h"
#include "util/BuiltinIds.h"
#include "util/DrumNames.h"

#include "BackbeatAssets.h"

namespace bb
{

namespace
{
    // Cores e estilos da família (ui/Theme.h).
    const juce::Colour& background = theme::bg;
    const juce::Colour& panel = theme::panel;
    const juce::Colour& accent = theme::accent;
    const juce::Colour& textDim = theme::muted;
    const juce::Colour& errorColour = theme::danger;

    float dbToGain (double db) { return mixexport::dbToGain (db); }

    // 44100 -> "44,1"; 48000 -> "48"
    juce::String khz (double rate)
    {
        auto t = juce::String (rate / 1000.0, 2);
        while (t.containsChar ('.') && (t.endsWithChar ('0') || t.endsWithChar ('.')))
            t = t.dropLastCharacters (1);
        return t.replaceCharacter ('.', ',');
    }

    juce::String ms (double samples, double sampleRate)
    {
        if (sampleRate <= 0.0)
            return "?";
        return juce::String (samples * 1000.0 / sampleRate, 1).replaceCharacter ('.', ',') + " ms";
    }

    void styleHeader (juce::Label& l, const juce::String& text) { theme::header (l, text); }

    void styleBody (juce::Label& l)
    {
        l.setFont (theme::font (13.5f));
        l.setColour (juce::Label::textColourId, theme::text);
    }

    void styleCaption (juce::Label& l, const juce::String& text) { theme::caption (l, text); }
}

// Trabalho de disco da interface (importar áudio, abrir take antigo, exportar a mixagem) numa thread própria.
// `work` roda na thread e informa o progresso por report(); `finished` roda depois na thread de mensagens.
class MainComponent::Job final : public juce::Thread
{
public:
    Job (juce::String what, std::function<void (Job&)> w, std::function<void()> f)
        : juce::Thread ("Backbeat: " + what), label (std::move (what)), work (std::move (w)), finished (std::move (f))
    {
        startThread();
    }

    ~Job() override { stopThread (10000); } // fechar no meio: report() devolve false e o trabalho cancela

    void run() override
    {
        work (*this);
        done.store (true);
    }

    bool report (float p)
    {
        progress.store (p);
        return ! threadShouldExit();
    }

    const juce::String label;
    std::function<void (Job&)> work;
    std::function<void()> finished;
    std::atomic<float> progress { 0.0f };
    std::atomic<bool> done { false };
};

MainComponent::MainComponent (bool previewOnly)
    : preview (previewOnly)
{
    settings.setReadOnly (preview);   // a prévia nunca grava configurações

    // ---------- casca do Studio: trilho de modos e transporte ----------
    transportBar = std::make_unique<TransportBar> (*this);
    addAndMakeVisible (*transportBar);
    addAndMakeVisible (rail);
    rail.onModeSelected = [this] (Mode m) { setMode (m); };
    rail.onSettings     = [this] { showAudioSettings(); };

    // ---------- interface ----------
    titleLabel.setText ("Backbeat Studio", juce::dontSendNotification);
    titleLabel.setFont (theme::font (13.5f, theme::Weight::semibold).withExtraKerningFactor (-0.01f));
    titleLabel.setColour (juce::Label::textColourId, theme::text);
    subtitleLabel.setText (L"nenhum projeto", juce::dontSendNotification);
    subtitleLabel.setFont (theme::font (12.5f));
    subtitleLabel.setColour (juce::Label::textColourId, textDim);
    logo = juce::Drawable::createFromImageData (BackbeatAssets::icon_svg, BackbeatAssets::icon_svgSize);

    deviceLabel.setFont (theme::mono (11.5f));   // status do dispositivo, à direita da barra do topo
    deviceLabel.setJustificationType (juce::Justification::centredRight);
    styleBody (latencyLabel);
    styleBody (perfLabel);
    perfLabel.setColour (juce::Label::textColourId, textDim);

    styleCaption (outputPairLabel, L"Canais de saída do Backbeat");
    styleCaption (compensationLabel, L"Ajuste fino das entradas");
    styleCaption (compensationInfo, {});
    compensationInfo.setFont (theme::mono (11.5f));
    compensationInfo.setJustificationType (juce::Justification::topLeft);
    styleCaption (captureHeader, L"Programas capturados");
    styleBody (captureStatusLabel);
    captureStatusLabel.setJustificationType (juce::Justification::topLeft);
    styleCaption (captureTipLabel, L"Para não ouvir um programa em dobro: Configurações do Windows › Sistema › Som › "
                                   L"Mixer de volume › o programa › Dispositivo de saída = uma saída que você não usa. "
                                   L"A captura pega o áudio dele em qualquer saída e o Backbeat toca pela interface.");
    captureTipLabel.setFont (theme::font (11.5f));
    captureTipLabel.setColour (juce::Label::textColourId, theme::dim);
    captureTipLabel.setJustificationType (juce::Justification::topLeft);
    captureTipLabel.setMinimumHorizontalScale (1.0f);

    styleCaption (statusLabel, {});

    // Compasso, Tap e volume do clique moram no menu do botão Metrônomo (showMetronomeSettings).
    styleCaption (signatureLabel, "Compasso");
    styleCaption (metronomeVolumeLabel, "Volume do clique");
    exportButton.setTooltip (L"Exportar a mixagem (WAV ou MP3) ou uma faixa por arquivo, na pasta do projeto");
    aboutButton.getProperties().set ("variant", "ghost");
    aboutButton.setButtonText ({});
    aboutButton.setTooltip (L"Sobre o Backbeat Studio");

    for (auto* c : std::initializer_list<juce::Component*> {
             &titleLabel, &subtitleLabel, &deviceLabel, &statusLabel, &exportButton, &aboutButton,
             &pageTitle, &pageInfo, &projectButton, &addTrackButton, &importButton })
        addAndMakeVisible (c);

    for (auto [button, icon] : { std::pair<juce::Button*, const char*> { &aboutButton, "info" }, { &exportButton, "download" },
                                 { &projectButton, "folder" }, { &addTrackButton, "plus" }, { &importButton, "upload" } })
        button->getProperties().set ("icon", icon);
    setupMixer();
    setupMetronome();

    // ---------- página Gravar: barra de ferramentas e timeline ----------
    theme::header (pageTitle, "Gravar");
    pageInfo.setFont (theme::font (12.0f));
    pageInfo.setColour (juce::Label::textColourId, theme::dim);
    exportButton.getProperties().set ("variant", "primary");
    projectButton.setTooltip (L"Novo, abrir, abrir take antigo, abrir a pasta do projeto");
    addTrackButton.setTooltip (L"Nova faixa: escolha o instrumento (o que ela grava) ou sem instrumento");
    importButton.setTooltip (L"Importar arquivos de áudio no cursor (ou solte os arquivos na timeline)");
    projectButton.onClick  = [this] { showProjectMenu(); };
    addTrackButton.onClick = [this] { showAddTrackMenu(); };
    importButton.onClick   = [this] { chooseAudioToImport(); };

    timeline = std::make_unique<TimelineView> (projectEditor, peakCache);
    addAndMakeVisible (*timeline);
    timeline->getPlayhead     = [this] { return engine.getPlayhead(); };
    timeline->onSeek          = [this] (tl::SamplePos pos) { seekTo (pos); };
    timeline->onFilesDropped  = [this] (const juce::StringArray& files) { importAudio (files); };
    timeline->onNewInstrument = [this] (const juce::String& trackId) { showNewInstrument (trackId); };
    timeline->instrumentProblem = [this] (const tl::Instrument& inst) { return instrumentProblem (inst); };
    timeline->instrumentNote = [this] (const tl::Instrument& inst) { return instrumentNote (inst); };
    timeline->onGainPreview   = [this] (int index, double db)
    {
        if (juce::isPositiveAndBelow (index, tl::maxTracks))
            engine.setTrackGain (index, dbToGain (db));   // volume da faixa = reprodução dos clipes
    };
    timeline->onPanPreview    = [this] (int index, float pan) { engine.setTrackPan (index, pan); };
    timeline->onApplyEffects  = [this] (const juce::String& clipId, const juce::String& instrumentId) { applyEffectsToClip (clipId, instrumentId); };
    timeline->onEditNotes     = [this] (const juce::String& clipId) { openNoteEditor (clipId); };
    timeline->onNotesToAudio  = [this] (const juce::String& clipId) { renderNotesToAudio (clipId); };
    timeline->onStatus        = [this] (const juce::String& text) { setStatus (text); };
    timeline->onArmChanged    = [this] (int)
    {
        if (recorder.getState() != Recorder::State::idle)
            setStatus (L"A faixa armada entra na próxima gravação.");
    };

    exportButton.onClick       = [this] { showExportMenu(); };
    aboutButton.onClick        = [this] { showAbout(); };
    outputCombo.onChange = [this]
    {
        const int index = outputCombo.getSelectedItemIndex();
        if (juce::isPositiveAndBelow (index, outputPairStarts.size()))
        {
            engine.setOutputPair (outputPairStarts[index]);
            settings.set ("saida", "par", outputPairStarts[index]);
            settings.save();
        }
    };

    setSize (1440, 820);

    // ---------- núcleo ----------
    const auto t0 = juce::Time::getMillisecondCounterHiRes();
    const auto step = [t0] (const char* what)
    {
        juce::Logger::writeToLog (juce::String (juce::roundToInt (juce::Time::getMillisecondCounterHiRes() - t0))
                                  + " ms  " + what);
    };

    settings.load();
    step ("configuracoes lidas");

    mode = modeFromId (settings.get ("ui", "modo").toString());   // indisponível ou desconhecido: Instrumentos
    rail.setActiveMode (mode);

    engine.setMidiTiming (settings.get ("midi", "tempo", "rapido").toString() == "estavel"
                              ? AudioEngine::MidiTiming::steady : AudioEngine::MidiTiming::lowestLatency);

    engine.setOutputPair ((int) settings.get ("saida", "par", 0));
    loadMixerSettings();
    loadMetronomeSettings();

    // Tela Tocar (lê as configurações tocar.*, por isso depois do settings.load()).
    PlayContext playContext { engine, rack, projectEditor, settings, *this,
                              [this] { createPlayInstrument(); },
                              [this] (int mainChannel, int padChannel)
                              {
                                  // som, kit e knobs do instrumento vão para o projeto (só os instrumentos da tela Tocar)
                                  const auto mainId = instrumentIdAt (mainChannel), padId = instrumentIdAt (padChannel);
                                  rack.captureStateOf (projectEditor, mainId);
                                  if (padId != mainId)
                                      rack.captureStateOf (projectEditor, padId);
                                  project.scheduleSave();
                                  timeline->markDirty();   // legenda da faixa mostra o som
                              },
                              [this] (const juce::String& text, bool isError) { setStatus (text, isError); },
                              [this] { return metronomeOn; },
                              [this] (const tl::Instrument& inst) { return midiRouter.indexFor (inst.input.midiInput); } };
    playPage = std::make_unique<PlayPage> (std::move (playContext));
    addChildComponent (*playPage);

    // Tela Instrumentos (lê instrumentos.selecionado, por isso depois do settings.load()).
    InstrumentsContext instrumentsContext { engine, rack, projectEditor, profiles, preview,
                                            settings.get ("instrumentos", "selecionado").toString() };
    instrumentsContext.setStatus = [this] (const juce::String& text, bool isError) { setStatus (text, isError); };
    instrumentsContext.transportIdle = [this] { return transportIdle(); };
    instrumentsContext.recordingLocked = [this]   // gravando, ou um take do looper em andamento (a latência dos efeitos não muda no meio)
    {
        if (tempoLocked())
            return true;
        for (const auto& l : looperSession.loops())
            if (l.state == looper::LoopState::armed || l.state == looper::LoopState::recording || l.state == looper::LoopState::overdub)
                return true;
        return false;
    };
    instrumentsContext.ensureProject = [this] { return ensureProject(); };
    instrumentsContext.inputNames = [this] { return inputChannelNames(); };
    instrumentsContext.inputDeviceName = [this]
    {
        auto* device = deviceManager.getCurrentAudioDevice();
        if (device == nullptr)
            return juce::String();
        const auto name = deviceManager.getAudioDeviceSetup().inputDeviceName;
        return name.isNotEmpty() ? name : device->getName();   // ASIO: entrada e saída são o mesmo dispositivo
    };
    instrumentsContext.showAudioSettings = [this] { showAudioSettings(); };
    instrumentsContext.profileNames = [this] { return profileNames; };
    instrumentsContext.midiDevices = [this]
    {
        midiDevices = MidiInputRouter::availableDevices();   // lista nova: o fallback por nome não desfaz a escolha de um dispositivo que mudou de id
        return midiDevices;
    };
    instrumentsContext.midiOpen = [this] (const juce::String& id) { return midiRouter.isOpen (id); };
    instrumentsContext.appCapturing = [this] (const juce::String& exe) { return appCaptures.isCapturing (exe); };
    instrumentsContext.extraPluginFolders = [this] { return extraPluginFolders(); };
    instrumentsContext.setExtraPluginFolders = [this] (const juce::StringArray& folders) { setExtraPluginFolders (folders); };
    instrumentsContext.addPluginFolder = [this] { addPluginFolder(); };
    instrumentsContext.askApp = [this] (std::function<void (const juce::String&)> onChosen)
    {
        askOtherApp ([onChosen] (const tl::Source& s) { onChosen (s.appExe); });
    };
    instrumentsContext.takeTrackForNew = [this] { return std::exchange (newInstrumentForTrack, juce::String()); };
    instrumentsContext.loopUsers = [this] (const juce::String& id)
    {
        juce::StringArray names;
        for (const auto& l : looperSession.loops())
            if (l.sourceInstrumentId == id)
                names.add (l.name);
        return names;
    };
    instrumentsContext.selected = [this] (const juce::String& id) { onInstrumentSelected (id); };
    instrumentsContext.setProfile = [this] (const juce::String& id, const juce::String& name) { setInstrumentProfile (id, name); };
    instrumentsContext.openMapping = [this] (const juce::String&) { toggleMappingWindow(); };
    instrumentsContext.refreshMidi = [this] { refreshMidiDevices(); refreshProfileNames(); };
    instrumentsContext.panic = [this] { releaseHeldKeys(); engine.panic(); setStatus ("Todas as notas paradas."); };
    instrumentsContext.changed = [this]
    {
        if (playPage != nullptr)
            playPage->refresh();
        if (timeline != nullptr)
            timeline->markDirty();   // legenda da faixa mostra o som
        project.scheduleSave();
    };
    instrumentsContext.setMidiTiming = [this] (int timing)
    {
        engine.setMidiTiming ((AudioEngine::MidiTiming) juce::jlimit (0, 1, timing));
        settings.set ("midi", "tempo", timing == 1 ? "estavel" : "rapido");
        settings.save();
        updateDeviceStatus();
    };
    instrumentsPage = std::make_unique<InstrumentsPage> (std::move (instrumentsContext));
    instrumentsPage->setMidiTimingChoice ((int) engine.getMidiTiming());
    addChildComponent (*instrumentsPage);
    setupLooper();
    setupPractice();
    applyModeVisibility();

    if (! preview)
        openAudioDevice();
    step ("dispositivo de audio aberto");
    deviceManager.addAudioCallback (&engine);
    deviceManager.addChangeListener (this);
    if (! preview)
        prepareTimelinePlayer();
    refreshOutputPairs();
    updateInputCaptions();

    if (! preview)
        refreshMidiDevices();
    step ("entrada MIDI aberta");

    // Mapeamento: peças do kit do SSD5, perfil ativo e atalhos globais.
    loadCatalog (juce::File (settings.get ("ssd5", "kit", DrumCatalog::defaultSsd5KitFile().getFullPathName()).toString()));
    step ("catalogo de pecas lido");

    hotkeys.onHotkey = [this] (int index)
    {
        const auto& keys = profiles.current().keys;
        if (engine.getPractice().isPlaying())
            return;   // o jogo do Praticar manda: atalhos globais do perfil não agem
        if (juce::isPositiveAndBelow (index, keys.size()))
            runCommand (keys.getReference (index).command);
    };
    hotkeys.onRegistrationResult = [this] (const juce::StringArray& failed)
    {
        hotkeyFailures = failed;
        juce::Logger::writeToLog ("atalhos globais registrados"
                                  + (failed.isEmpty() ? juce::String() : ", falharam: " + failed.joinIntoString (", ")));
        if (! failed.isEmpty())
            setStatus (L"Atalho global não registrado: " + failed.joinIntoString (", ") + " (outro programa usa?)", true);
        if (mappingWindow != nullptr)
            mappingWindow->setHotkeyFailures (failed);
    };

    profiles.onChanged = [this] { onProfileChanged(); };
    // Renomear um perfil renomeia em todas as faixas que o usavam (fora do desfazer, como o perfil).
    profiles.onRenamed = [this] (const juce::String& oldName, const juce::String& newName)
    {
        projectEditor.renameInstrumentProfile (oldName, newName);
        if (lastProfileName == oldName)
            lastProfileName = newName;
    };
    // midi.perfil só é lido: perfil inicial e migração de projetos v1/v2 (o perfil mora em cada faixa).
    profiles.loadOrCreate (settings.get ("midi", "perfil").toString());
    step ("perfil carregado");

    // Gravação: último take (para o Tocar) e avisos do gravador.
    recorder.onMessage = [this] (const juce::String& text, bool isError)
    {
        juce::Logger::writeToLog ((isError ? "ERRO gravacao: " : "gravacao: ") + text);
        setStatus (text, isError);
    };
    recorder.onStateChanged = [this]
    {
        rack.setChainLocked (tempoLocked());   // efeitos e carregamentos esperam: a latência gravada não muda no take
        adoptFinishedTake();
        updateTransportUi();
    };

    // Instrumentos das faixas: carregados um por vez conforme o projeto (nunca na prévia); o estado de cada plugin
    // vai para o projeto antes de salvar e ao fechar a janela dele.
    rack.onChanged = [this] { onRackChanged(); };
    rack.onWindowClosed = [this] (const juce::String&, int)
    {
        captureInstrumentStates();
        project.scheduleSave();
        setStatus ("Estado do plugin salvo no projeto.");
    };
    if (! preview)   // a prévia nunca salva
        project.beforeSave = [this]
        {
            rack.captureStates (projectEditor);
            looperSession.store (project.audioDir());
        };

    // Projeto da timeline: o último aberto (se houver); senão é criado na primeira gravação.
    project.onSaveError = [this] (const juce::String& error) { setStatus (L"Projeto não salvo: " + error, true); };
    projectEditor.addChangeListener (this);
    openLastProject();
    step ("projeto aberto");

    updateCaptureStatus();
    updateTransportUi();
    step ("ultimo take lido");

    setWantsKeyboardFocus (true);

    // Os plugins das faixas carregam pelo rack, um por vez, depois que a janela aparece (o SSD5 leva segundos).
    if (preview)
        setStatus (L"Prévia: áudio, MIDI e plugin não abertos.");
    else if (rack.isLoading())
        setStatus (L"Carregando instrumento " + rack.loadingName() + "...");
    else if (const auto* inst = editedInstrument(); inst != nullptr && inst->input.kind == tl::InputKind::midi && inst->plugin.path.isEmpty())
        setStatus (L"Nenhum plugin no instrumento: escolha um na tela Instrumentos (Ctrl+2).");
    else if (editedInstrument() == nullptr && project.isOpen())
        setStatus (L"Nenhum instrumento: adicione um na tela Instrumentos (Ctrl+2).");

    updateDeviceStatus();
    instrumentsPage->refresh();
    startTimerHz (30);
}

MainComponent::~MainComponent()
{
    stopTimer();
    looperTicker.stopTimer();
    looperTicker.tick = nullptr;
    if (settingsDialog != nullptr)   // usa widgets e o deviceManager daqui: fecha antes
        delete settingsDialog.getComponent();
    job.reset(); // cancela uma importação/exportação em andamento
    deviceManager.removeChangeListener (this);
    projectEditor.removeChangeListener (this);
    project.onSaveError = nullptr;

    releaseHeldKeys();
    if (metronomeSettingsDirty)
        saveMetronomeSettings();
    profiles.onChanged = nullptr;
    profiles.onRenamed = nullptr;
    hotkeys.onHotkey = nullptr;
    hotkeys.onRegistrationResult = nullptr;
    mappingWindow.reset();
    noteWindow.reset();

    captureInstrumentStates();
    saveDeviceState();

    recorder.onMessage = nullptr;
    recorder.onStateChanged = nullptr;
    recorder.stop();                           // 0. fechar com gravação em andamento: salva o take

    rack.onWindowClosed = nullptr;
    rack.closeAllWindows();                    // 1. editores antes dos plugins
    midiRouter.closeAll();                     // 2. para de receber MIDI
    deviceManager.removeAudioCallback (&engine);
    deviceManager.closeAudioDevice();          // 3. para o ASIO
    recorder.poll();                           //    (áudio parado: finaliza WAV, .mid e sessao.json)
    adoptFinishedTake();                       //    e o take vira clipe no projeto
    if (project.isOpen() && ! preview)
    {
        juce::String error;
        if (! project.saveNow (error))
            juce::Logger::writeToLog ("ERRO projeto: " + error);
        looperSession.flushWrites (5000);      //    camadas do looper no disco
        for (const auto& f : looperSession.takeWriteFailures())
            juce::Logger::writeToLog ("ERRO looper: camada nao gravada " + f.getFullPathName());
    }
    looperSession.onChanged = nullptr;
    looperSession.onError = nullptr;
    engine.setTimelinePlayer (nullptr);        //    o player é destruído depois, já desligado
    project.beforeSave = nullptr;
    rack.onChanged = nullptr;
    rack.unloadAll();                          // 4. destrói os plugins
}

// ---------------------------------------------------------------------------
// Áudio
// ---------------------------------------------------------------------------

void MainComponent::openAudioDevice()
{
    std::unique_ptr<juce::XmlElement> saved;
    const auto xmlText = settings.get ("audio", "dispositivo").toString();
    if (xmlText.isNotEmpty())
        saved = juce::parseXML (xmlText);

    // 2 entradas (mic/guitarra) e 2 saídas.
    const auto error = deviceManager.initialise (2, 2, saved.get(), saved == nullptr);

    // Só procura um ASIO na primeira vez ou se o dispositivo salvo não abriu. Um dispositivo
    // salvo que abriu (ASIO ou WASAPI, escolhido em Áudio...) é respeitado.
    if (saved == nullptr || error.isNotEmpty() || deviceManager.getCurrentAudioDevice() == nullptr)
        applyPreferredAsioSetup();
}

void MainComponent::applyPreferredAsioSetup()
{
    // Procura os drivers ASIO antes de trocar de tipo: o tipo ASIO existe mesmo sem nenhum driver
    // instalado, e trocar para ele fecharia o dispositivo que já abriu (WASAPI).
    juce::StringArray names;
    for (auto* t : deviceManager.getAvailableDeviceTypes())
        if (t->getTypeName() == "ASIO")
        {
            t->scanForDevices();
            names = t->getDeviceNames (false);
        }

    juce::String chosen;
    for (const auto& n : names)
        if (n.containsIgnoreCase ("BEHRINGER"))
            chosen = n;

    if (chosen.isEmpty() && ! names.isEmpty())
        chosen = names[0];

    if (chosen.isEmpty())
    {
        if (auto* device = deviceManager.getCurrentAudioDevice())
            setStatus (L"Nenhum driver ASIO: usando " + device->getTypeName() + " (" + device->getName()
                       + L"). Para menor atraso, instale o driver ASIO da sua interface.");
        else
            setStatus (L"Nenhum driver ASIO encontrado. Escolha um dispositivo em Áudio...", true);
        return;
    }

    auto fallbackType = deviceManager.getCurrentAudioDeviceType();
    if (fallbackType.isEmpty() || fallbackType == "ASIO")
        fallbackType = "Windows Audio";

    deviceManager.setCurrentAudioDeviceType ("ASIO", true);

    auto setup = deviceManager.getAudioDeviceSetup();
    setup.outputDeviceName = chosen;
    setup.inputDeviceName = chosen;
    setup.sampleRate = 44100.0;
    setup.bufferSize = 256;
    setup.useDefaultInputChannels = true;
    setup.useDefaultOutputChannels = true;

    const auto error = deviceManager.setAudioDeviceSetup (setup, true);
    if (error.isEmpty())
    {
        saveDeviceState();
        return;
    }

    // ASIO ocupado (Voicemeeter, DAW aberta...): volta para o WASAPI só nesta sessão. Não salva,
    // para tentar o ASIO de novo na próxima vez que abrir.
    audioFallback = true;
    deviceManager.setCurrentAudioDeviceType (fallbackType, true);
    const juce::String reason = L"Não abriu " + chosen + ": " + error + L" (outro programa está usando o ASIO?)";
    if (auto* device = deviceManager.getCurrentAudioDevice())
        setStatus (reason + L" Usando " + device->getName() + L" por enquanto.", true);
    else
        setStatus (reason, true);
}

void MainComponent::saveDeviceState()
{
    if (audioFallback)
        return; // dispositivo provisório: não substitui o que o usuário escolheu

    if (auto xml = deviceManager.createStateXml())
    {
        settings.set ("audio", "dispositivo", xml->toString (juce::XmlElement::TextFormat().singleLine()));
        settings.save();
    }
}

void MainComponent::showAudioSettings()
{
    audioFallback = false; // a partir daqui, o dispositivo é escolha do usuário e é salvo
    if (settingsDialog != nullptr)   // um só: os widgets emprestados não podem estar em dois diálogos
    {
        settingsDialog->toFront (true);
        return;
    }

    juce::DialogWindow::LaunchOptions options;
    options.content.setOwned (createAudioSettingsPanel().release());
    options.dialogTitle = L"Configurações de áudio";
    options.dialogBackgroundColour = panel;
    options.useNativeTitleBar = true;
    options.resizable = false;
    if (auto* dialog = options.launchAsync())
    {
        darkTitleBar (*dialog);
        settingsDialog = dialog;
    }
}

std::unique_ptr<juce::Component> MainComponent::createAudioSettingsPanel()
{
    // Dispositivo do JUCE em cima; embaixo, em duas colunas, saída + ajuste fino das entradas e o status das
    // capturas de programa (até 4 linhas). Esses widgets são do MainComponent: o painel só os empresta (o
    // destrutor do Component os solta sem apagar).
    struct Panel final : public juce::Component, private juce::ComponentListener
    {
        const int width = 680, bottomHeight = 292;   // seção de baixo: 24 + latência/CPU (42) + 16 + colunas + 16

        Panel (juce::AudioDeviceManager& dm, MainComponent& o)
            : owner (o), selector (dm, 0, 8, 2, 8, false, false, false, false)
        {
            addAndMakeVisible (selector);
            for (auto* c : std::initializer_list<juce::Component*> {
                     &o.outputPairLabel, &o.outputCombo, &o.compensationLabel, &o.compensationSlider, &o.compensationInfo,
                     &o.captureHeader, &o.captureStatusLabel, &o.captureTipLabel,
                     &o.latencyLabel, &o.perfLabel })
                addAndMakeVisible (c);
            // O seletor do JUCE ajusta a própria altura ao conteúdo (driver, canais): o painel acompanha.
            selector.setSize (width, 360);
            selector.addComponentListener (this);
            setSize (width, selector.getHeight() + bottomHeight);
        }

        ~Panel() override { selector.removeComponentListener (this); }

        void componentMovedOrResized (juce::Component&, bool, bool wasResized) override
        {
            if (wasResized)
                setSize (width, selector.getHeight() + bottomHeight);
        }

        void paint (juce::Graphics& g) override
        {
            g.fillAll (theme::panel);
            g.setColour (theme::border);
            g.fillRect (16, selector.getBottom() + 8, getWidth() - 32, 1);
        }

        void resized() override
        {
            selector.setBounds (0, 0, getWidth(), selector.getHeight());
            auto r = getLocalBounds().withTop (selector.getBottom()).withTrimmedTop (24).reduced (24, 0).withTrimmedBottom (16);
            owner.latencyLabel.setBounds (r.removeFromTop (22));
            owner.perfLabel.setBounds (r.removeFromTop (20));
            r.removeFromTop (16);
            const int colW = (r.getWidth() - 32) / 2;
            auto left = r.removeFromLeft (colW);
            r.removeFromLeft (32);
            auto right = r;

            owner.outputPairLabel.setBounds (left.removeFromTop (20));
            owner.outputCombo.setBounds (left.removeFromTop (28));
            left.removeFromTop (12);
            owner.compensationLabel.setBounds (left.removeFromTop (20));
            owner.compensationSlider.setBounds (left.removeFromTop (28));
            left.removeFromTop (4);
            owner.compensationInfo.setBounds (left.removeFromTop (54));

            owner.captureHeader.setBounds (right.removeFromTop (20));
            owner.captureStatusLabel.setBounds (right.removeFromTop (5 * 18 + 6));   // 4 programas + a linha do limite

            right.removeFromTop (6);
            owner.captureTipLabel.setBounds (right);
        }

        MainComponent& owner;
        juce::AudioDeviceSelectorComponent selector;
    };

    updateCaptureStatus();
    updateCompensationInfo();
    return std::make_unique<Panel> (deviceManager, *this);
}

// Por que o instrumento não soa/grava agora (vazio = usável): alimenta o nome em vermelho no cabeçalho da faixa.
juce::String MainComponent::instrumentProblem (const tl::Instrument& inst) const
{
    if (preview)
        return {};
    switch (inst.input.kind)
    {
        case tl::InputKind::midi:
        {
            if (inst.plugin.path.isNotEmpty())
            {
                const auto error = rack.loadError (inst.id);
                if (error.isNotEmpty())
                    return L"Plugin com erro: " + error;
            }
            if (inst.input.midiInput.isNotEmpty() && inst.input.midiInput != "pc" && ! midiRouter.isOpen (inst.input.midiInput))
                return L"Dispositivo MIDI desconectado (ligue e clique em Atualizar na tela Instrumentos)";
            return {};
        }
        case tl::InputKind::app:
            return appCaptures.isCapturing (inst.input.appExe) ? juce::String() : juce::String (L"Programa sem captura ativa");
        case tl::InputKind::audio:
            return sourceAvailable (tl::sourceOf (inst.input), inputChannelNames(), true, true)
                       ? juce::String() : juce::String (L"Canal de entrada indisponível no dispositivo atual (Configurações de áudio)");
        case tl::InputKind::none: break;
    }
    return {};
}

// Aviso neutro (não é problema): o plugin ainda está carregando.
juce::String MainComponent::instrumentNote (const tl::Instrument& inst) const
{
    if (! preview && inst.input.kind == tl::InputKind::midi && inst.plugin.path.isNotEmpty()
        && rack.loadError (inst.id).isEmpty() && ! rack.isLoaded (inst.id))
        return L"Carregando " + pluginDisplayName (inst.plugin.path) + "...";
    return {};
}

void MainComponent::showMetronomeSettings (juce::Component& anchor)
{
    // Os widgets são do MainComponent: o conteúdo só os empresta (o destrutor do Component não os apaga).
    struct Content final : public juce::Component
    {
        explicit Content (MainComponent& o) : owner (o)
        {
            for (auto* c : std::initializer_list<juce::Component*> {
                     &o.signatureLabel, &o.signatureCombo, &o.tapButton, &o.metronomeVolumeLabel, &o.metronomeVolumeSlider })
                addAndMakeVisible (c);
            setSize (300, 104);
        }

        void resized() override
        {
            auto r = getLocalBounds().reduced (14);
            auto row = r.removeFromTop (28);   // compasso + Tap
            owner.signatureLabel.setBounds (row.removeFromLeft (70));
            owner.signatureCombo.setBounds (row.removeFromLeft (84));
            row.removeFromLeft (12);
            owner.tapButton.setBounds (row.removeFromLeft (64));
            r.removeFromTop (12);
            owner.metronomeVolumeLabel.setBounds (r.removeFromTop (18));
            r.removeFromTop (2);
            owner.metronomeVolumeSlider.setBounds (r.removeFromTop (22));
        }

        MainComponent& owner;
    };

    juce::CallOutBox::launchAsynchronously (std::make_unique<Content> (*this), anchor.getScreenBounds(), nullptr);
}

void MainComponent::changeListenerCallback (juce::ChangeBroadcaster* source)
{
    if (source == &projectEditor)
    {
        onProjectChanged();
        return;
    }

    // Dispositivo mudou (diálogo de áudio, driver resetou, etc.).
    prepareTimelinePlayer();
    saveDeviceState();
    refreshOutputPairs();
    updateInputCaptions();
    updateDeviceStatus();
}

void MainComponent::refreshOutputPairs()
{
    outputCombo.clear (juce::dontSendNotification);
    outputPairStarts.clear();

    auto* device = deviceManager.getCurrentAudioDevice();
    if (device == nullptr)
        return;

    // O callback recebe só os canais ativos, em sequência: o índice do par é a posição entre os ativos.
    const auto names = device->getOutputChannelNames();
    const auto active = device->getActiveOutputChannels();

    juce::StringArray activeNames;
    for (int i = 0; i < names.size(); ++i)
        if (active[i])
            activeNames.add (names[i]);

    for (int k = 0; k + 1 < activeNames.size(); k += 2)
    {
        outputPairStarts.add (k);
        outputCombo.addItem (activeNames[k] + " + " + activeNames[k + 1], k + 1);
    }

    if (activeNames.size() == 1)
    {
        outputPairStarts.add (0);
        outputCombo.addItem (activeNames[0], 1);
    }

    const int wanted = engine.getOutputPair();
    const int index = juce::jmax (0, outputPairStarts.indexOf (wanted));
    outputCombo.setSelectedItemIndex (index, juce::dontSendNotification);
    if (! outputPairStarts.isEmpty())
        engine.setOutputPair (outputPairStarts[index]);
}

void MainComponent::updateDeviceStatus()
{
    auto* device = deviceManager.getCurrentAudioDevice();

    if (device == nullptr)
    {
        deviceLabel.setText (L"Nenhum dispositivo de áudio aberto", juce::dontSendNotification);
        deviceLabel.setColour (juce::Label::textColourId, errorColour);
        latencyLabel.setText ({}, juce::dontSendNotification);
        perfLabel.setText (L"Escolha o driver, a saída e a entrada acima.",
                           juce::dontSendNotification);
        return;
    }

    const double sr = device->getCurrentSampleRate();
    const int bs = device->getCurrentBufferSizeSamples();
    const int inLat = device->getInputLatencyInSamples();
    const int outLat = device->getOutputLatencyInSamples();
    const int pluginLat = engine.getInstrumentLatency (editedChannel());
    const bool steady = engine.getMidiTiming() == AudioEngine::MidiTiming::steady;

    deviceLabel.setColour (juce::Label::textColourId, theme::muted);
    updateCompensationInfo();
    deviceLabel.setText (device->getTypeName() + L" · " + device->getName() + L" · "
                             + juce::String ((int) sr) + L" Hz · buffer " + juce::String (bs)
                             + " (" + ms (bs, sr) + ")",
                         juce::dontSendNotification);

    // Pad → som: o MIDI espera o próximo bloco (até 1 buffer, ou 1 buffer fixo no modo estável),
    // o plugin processa, e o driver leva a latência de saída até o conversor.
    const double padToSoundMin = (steady ? bs : 0) + outLat + pluginLat;
    const double padToSoundMax = bs + outLat + pluginLat;

    juce::String latency = L"Latência  entrada " + ms (inLat, sr) + L" · saída " + ms (outLat, sr);
    if (pluginLat > 0)
        latency << L" · plugin " << ms (pluginLat, sr);
    latency << L"   |   pad → som: ";
    latency << (steady ? ms (padToSoundMax, sr)
                       : ms (padToSoundMin, sr) + " a " + ms (padToSoundMax, sr));
    latencyLabel.setText (latency, juce::dontSendNotification);

    const int xruns = device->getXRunCount();
    juce::String perf = L"CPU do áudio " + juce::String (juce::roundToInt (deviceManager.getCpuUsage() * 100.0)) + "%";
    perf << L" · falhas (xruns) " << (xruns >= 0 ? juce::String (xruns) : juce::String ("n/d"));
    if (const auto dropped = engine.getDroppedMidiCount())
        perf << L" · MIDI perdido " << (int) dropped;
    perfLabel.setText (perf, juce::dontSendNotification);
}

// ---------------------------------------------------------------------------
// MIDI
// ---------------------------------------------------------------------------

void MainComponent::refreshMidiDevices()
{
    midiDevices = MidiInputRouter::availableDevices();
    applyInstrumentRouting (true);   // abre/fecha as entradas das faixas e atualiza o combo
}

// Perfil e mapeamento (mudam o MIDI gravado): travados enquanto grava. Entrada, instrumento e efeitos: a tela
// Instrumentos os trava com o transporte (refresh).
// O mapeamento edita o perfil ativo, que só é o do instrumento escolhido quando ele usa um perfil que existe.
bool MainComponent::mappingAvailable() const
{
    const auto* inst = editedInstrument();
    return inst != nullptr && inst->input.kind == tl::InputKind::midi && inst->profile.isNotEmpty()
        && profileNames.contains (inst->profile);
}

void MainComponent::applyInstrumentLocks()
{
    if (mappingWindow == nullptr)
        return;
    mappingWindow->setEditLocked (tempoLocked());
    if (! mappingAvailable())   // fecha depois: isto pode vir de dentro da própria janela
    {
        juce::Component::SafePointer<MainComponent> safe (this);
        juce::MessageManager::callAsync ([safe]
        {
            if (safe != nullptr && ! safe->mappingAvailable())
                safe->mappingWindow.reset();
        });
    }
}

void MainComponent::drainMidiMonitor()
{
    MidiEvent e;
    while (midiRouter.popMonitorEvent (e))
    {
        const auto m = juce::MidiMessage (e.data, (int) e.size);

        if (mappingWindow != nullptr)
            mappingWindow->handleMidi (e);
        if (playPage != nullptr && m.isController())   // knobs do Master25 em qualquer tela
            playPage->handleController ((int) e.device, m.getControllerNumber(), m.getControllerValue());
        if (mode == Mode::tocar && playPage != nullptr && (m.isNoteOn() || m.isNoteOff()))
            playPage->handleMidiPad ((int) e.device, m.getChannel(), m.getNoteNumber(), m.isNoteOn() ? m.getVelocity() : 0);
        if (mode == Mode::praticar && practicePage != nullptr)
            practicePage->handleMidiMonitor ((int) e.device, m);

        if (m.isNoteOn())
        {
            // "→ peça" só para o que chega pela entrada do instrumento escolhido e com o perfil dele (existente).
            const auto* inst = editedInstrument();
            const bool mappedHere = inst != nullptr && inst->input.kind == tl::InputKind::midi && inst->profile.isNotEmpty()
                                 && profileNames.contains (inst->profile) && (int) e.device == midiRouter.indexFor (inst->input.midiInput);
            juce::String mapped;
            if (mappedHere)
            {
                const auto plugin = rack.pluginName (inst->id);
                mapped = (e.mapped >= 0 ? L"→ " + (plugin.isNotEmpty() ? plugin : juce::String ("sem plugin")) + ": "
                                              + catalog.nameFor (e.mapped) + " (" + juce::String (e.mapped) + ")"
                                        : juce::String (L"→ ignorado pelo perfil")) + L"  ·  ";
            }
            if (instrumentsPage != nullptr)
                instrumentsPage->noteHit (describeDrumNote (m.getNoteNumber()),
                                          mapped + L"força " + juce::String (m.getVelocity()) + L" · canal " + juce::String (m.getChannel()));
        }
        else if (m.isController())
        {
            // Ex.: CC4 = abertura do chimbal (pedal) na Nexus.
            if (instrumentsPage != nullptr)
                instrumentsPage->setOtherInfo ("CC" + juce::String (m.getControllerNumber()) + " = " + juce::String (m.getControllerValue())
                                               + "  (canal " + juce::String (m.getChannel()) + ")");
        }
        else if (m.isAftertouch() || m.isChannelPressure())
        {
            if (instrumentsPage != nullptr)
                instrumentsPage->setOtherInfo ("Abafamento (aftertouch) nota " + juce::String (m.getNoteNumber()));
        }
    }
}

// ---------------------------------------------------------------------------
// Plugin
// ---------------------------------------------------------------------------

void MainComponent::captureInstrumentStates()
{
    rack.captureStates (projectEditor);
}

tl::LegacyDrumSettings MainComponent::legacyDrumSettings() const
{
    tl::LegacyDrumSettings l;
    l.midiInput = settings.get ("midi", "entrada").toString();
    l.midiInputName = settings.get ("midi", "entradaNome").toString();
    l.pluginPath = settings.get ("plugin", "caminho").toString();
    if (l.pluginPath.isNotEmpty())
        l.stateBase64 = storedStateFor (juce::File (l.pluginPath));
    l.profile = settings.get ("midi", "perfil").toString();
    return l;
}

juce::String MainComponent::storedStateFor (const juce::File& file) const
{
    const auto path = file.getFullPathName();
    if (const auto* list = settings.get ("plugin", "estados").getArray())
        for (const auto& entry : *list)
            if (entry["caminho"].toString().equalsIgnoreCase (path))
                return entry["estado"].toString();

    // Formato antigo (um estado só, de um plugin).
    if (settings.get ("plugin", "estadoDe").toString().equalsIgnoreCase (path))
        return settings.get ("plugin", "estado").toString();
    return {};
}

void MainComponent::onRackChanged()
{
    if (rack.isLoading())
    {
        setStatus (L"Carregando instrumento " + rack.loadingName() + "...");
        rackWasLoading = true;
    }
    else if (std::exchange (rackWasLoading, false))
    {
        juce::StringArray errors, loaded;
        const auto& p = projectEditor.project();
        for (int i = 0; i < juce::jmin ((int) p.instruments.size(), tl::maxInstruments); ++i)
        {
            const auto& inst = p.instruments[(size_t) i];
            const int numEffects = juce::jmin ((int) inst.effects.size(), tl::maxEffects);
            for (int index = inst.input.kind == tl::InputKind::midi ? -1 : 0; index < numEffects; ++index)
            {
                if (rack.loadError (inst.id, index).isNotEmpty())
                    errors.addIfNotAlreadyThere (rack.loadError (inst.id, index));
                else if (rack.isLoaded (inst.id, index))
                    loaded.addIfNotAlreadyThere (rack.pluginName (inst.id, index));
            }
        }
        if (! errors.isEmpty())
            setStatus (errors.joinIntoString (" | "), true);
        else if (! loaded.isEmpty())
            setStatus (loaded.joinIntoString (", ") + " carregado.");
    }

    applyInstrumentLocks();
    if (instrumentsPage != nullptr)
        instrumentsPage->refresh();
    timeline->refreshTrackCaptions();
    updateDeviceStatus();
}

void MainComponent::updateCatalog (bool force)
{
    const auto* inst = editedInstrument();
    auto next = rack.catalogFor (inst != nullptr ? inst->plugin.path : juce::String());
    if (! force && next.isSsd5 == catalog.isSsd5 && next.sourceDescription == catalog.sourceDescription)
        return;
    catalog = std::move (next);
    if (mappingWindow != nullptr)
        mappingWindow->refresh();
}

juce::StringArray MainComponent::extraPluginFolders() const
{
    juce::StringArray folders;
    if (const auto* list = settings.get ("plugin", "pastas").getArray())
        for (const auto& entry : *list)
            if (entry.toString().isNotEmpty())
                folders.addIfNotAlreadyThere (entry.toString(), true);
    return folders;
}

void MainComponent::setExtraPluginFolders (const juce::StringArray& folders)
{
    juce::Array<juce::var> list;
    for (const auto& f : folders)
        list.add (f);
    settings.set ("plugin", "pastas", list);
    settings.save();
}

void MainComponent::addPluginFolder()
{
    fileChooser = std::make_unique<juce::FileChooser> (L"Escolha uma pasta com plugins VST3",
                                                       PluginHost::defaultVst3Folders()[0]);

    juce::Component::SafePointer<MainComponent> safe (this);
    fileChooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
                              [safe] (const juce::FileChooser& fc)
    {
        const auto folder = fc.getResult();
        if (safe == nullptr || ! folder.isDirectory())
            return;

        auto folders = safe->extraPluginFolders();
        if (folders.contains (folder.getFullPathName(), true) || PluginHost::defaultVst3Folders().contains (folder))
        {
            safe->setStatus (L"Essa pasta já está na lista de VST3.");
            return;
        }
        folders.add (folder.getFullPathName());
        safe->setExtraPluginFolders (folders);

        const auto found = PluginHost::findVst3In (folder).size();
        safe->setStatus (L"Pasta adicionada: " + folder.getFullPathName() + " (" + juce::String (found)
                             + (found == 1 ? " plugin)." : " plugins)."),
                         found == 0);
    });
}

// ---------------------------------------------------------------------------
// Timer, status e layout
// ---------------------------------------------------------------------------

void MainComponent::timerCallback()
{
    drainMidiMonitor();
    masterPeakL = engine.takeMasterPeakLeft();   // lido uma vez: vai para a barra de transporte
    masterPeakR = engine.takeMasterPeakRight();
    masterClipped = engine.takeMasterClip();

    if (timerTicks % 15 == 7) // 2x por segundo, defasado do status do dispositivo
    {
        appCaptures.poll();
        updateCaptureStatus();
    }

    recorder.poll();
    if (recorder.getState() != Recorder::State::idle || engine.getTransportState() == TransportState::playing
        || timerTicks % 10 == 0)
        updateTransportUi();
    transportBar->refresh();
    pollJob();

    // Tocar para sozinho no fim do projeto (exceto dentro do loop); o cursor volta ao início do play.
    if (! pendingSeek && recorder.getState() == Recorder::State::idle
        && engine.playbackReachedEnd (tl::projectEnd (projectEditor.project())))
        engine.requestStop();

    // Clique na timeline durante a reprodução: assim que o transporte parar, toca a partir dali.
    if (pendingSeek && engine.getTransportState() == TransportState::idle)
    {
        const auto pos = *pendingSeek;
        pendingSeek.reset();
        engine.setPlayhead (pos);
        if (! engine.requestPlayFrom (pos))
            setStatus (L"Não foi possível tocar: transporte ocupado ou disco lento.", true);
    }

    // Medidores das faixas: armada = instrumento gravado (antes do volume), senão reprodução depois do fader.
    {
        const auto& p = projectEditor.project();
        for (int i = 0; i < (int) p.tracks.size(); ++i)
        {
            const bool clipped = engine.takeTrackClip (i);
            const float peak = engine.takeTrackPeak (i);
            timeline->setTrackLevel (i, peak, clipped);
        }
    }
    timeline->tick();
    if (instrumentsPage != nullptr)
        instrumentsPage->tick();

    if (metronomeSettingsDirty && timerTicks % 15 == 0)
        saveMetronomeSettings();

    if (++timerTicks % 15 == 0) // 2x por segundo
        updateDeviceStatus();
}

void MainComponent::setStatus (const juce::String& text, bool isError)
{
    statusLabel.setText (text, juce::dontSendNotification);
    statusLabel.setColour (juce::Label::textColourId, isError ? errorColour : textDim);
    if (isError)
        juce::Logger::writeToLog ("ERRO: " + text);
}

int MainComponent::buttonWidth (juce::TextButton& b)
{
    const auto font = b.getLookAndFeel().getTextButtonFont (b, 30);
    const bool hasIcon = b.getProperties()["icon"].toString().isNotEmpty();
    return juce::roundToInt (juce::GlyphArrangement::getStringWidth (font, b.getButtonText())) + (hasIcon ? 21 : 0) + 24;
}

// .panel-head: ícone 16px cinza à esquerda do título e linha da borda embaixo, de lado a lado do painel.
void MainComponent::paintPanelHead (juce::Graphics& g, juce::Label& header, const char* icon, juce::Rectangle<float> panelArea)
{
    const auto h = header.getBounds().toFloat();
    icons::draw (g, icon, { h.getX() - 24.0f, h.getCentreY() - 8.0f, 16.0f, 16.0f }, theme::muted);
    g.setColour (theme::border);
    g.fillRect (panelArea.getX() + 1.0f, h.getBottom() + 10.0f, panelArea.getWidth() - 2.0f, 1.0f);
}

void MainComponent::paint (juce::Graphics& g)
{
    g.fillAll (background);

    // Barra do topo (40px): logo 18px + nome + "·" + subtítulo; status do dispositivo à direita.
    if (logo != nullptr)
        logo->drawWithin (g, juce::Rectangle<float> (16.0f, 11.0f, 18.0f, 18.0f), juce::RectanglePlacement::centred, 1.0f);
    g.setColour (theme::dim);
    g.setFont (theme::font (13.5f));
    g.drawText (juce::String (L"·"), juce::Rectangle<int> (titleLabel.getRight(), 0, 14, headerHeight),
                juce::Justification::centred);

    if (mode == Mode::gravar)
    {
        // Barra da página (52px) e timeline; bordas de lado a lado.
        g.setColour (theme::border);
        g.fillRect (toolbarArea.getX(), toolbarArea.getBottom() - 1, toolbarArea.getWidth(), 1);
        g.fillRect (toolbarArea.getX(), timeline->getBottom(), toolbarArea.getWidth(), 1);
    }

    // linha da barra de título
    g.setColour (theme::border);
    g.fillRect (0, headerHeight, getWidth(), 1);
}

void MainComponent::resized()
{
    auto area = getLocalBounds();

    // ---- barra do topo: marca à esquerda, status do dispositivo à direita ----
    {
        auto top = area.removeFromTop (headerHeight).reduced (16, 0);
        top.removeFromLeft (18 + 9); // logo 18px + gap
        const int titleW = juce::roundToInt (juce::GlyphArrangement::getStringWidth (titleLabel.getFont(), titleLabel.getText())) + 12;
        titleLabel.setBounds (top.removeFromLeft (titleW));
        top.removeFromLeft (14); // "·" desenhado no paint
        aboutButton.setBounds (top.removeFromRight (30).withSizeKeepingCentre (30, 28));   // ⓘ: Sobre, em todas as telas
        top.removeFromRight (8);
        deviceLabel.setBounds (top.removeFromRight (top.getWidth() / 2));
        top.removeFromRight (16);
        subtitleLabel.setBounds (top);
    }
    area.removeFromTop (1); // linha

    // ---- transporte fixo embaixo, trilho à esquerda ----
    if (transportBar != nullptr)
        transportBar->setBounds (area.removeFromBottom (TransportBar::height));
    rail.setBounds (area.removeFromLeft (ModeRail::width));

    // ---- conteúdo do modo; a linha de status fica logo acima do transporte ----
    statusLabel.setBounds (area.removeFromBottom (28).reduced (24, 4));
    const auto gravarArea = area;   // a timeline vai de borda a borda
    area = area.reduced (24, 0);
    area.removeFromTop (20);
    area.removeFromBottom (12);

    // As duas páginas têm posição sempre calculada; só a do modo ativo fica visível.
    layoutInstrumentsPage (gravarArea.reduced (16, 0).withTrimmedBottom (12));   // barra da página na mesma posição da Gravar
    layoutGravarPage (gravarArea);
    if (playPage != nullptr)
        playPage->setBounds (area);
    if (looperPage != nullptr)
        looperPage->setBounds (area);
    if (practicePage != nullptr)
        practicePage->setBounds (area);
}

void MainComponent::layoutInstrumentsPage (juce::Rectangle<int> page)
{
    if (instrumentsPage != nullptr)
        instrumentsPage->setBounds (page);
}

void MainComponent::layoutGravarPage (juce::Rectangle<int> page)
{
    // ---- barra da página (52px): título, "N faixas · mm:ss" e os botões à direita ----
    toolbarArea = page.removeFromTop (52);
    {
        auto bar = toolbarArea.reduced (16, 11);
        for (auto* b : { &exportButton, &importButton, &addTrackButton, &projectButton })
        {
            b->setBounds (bar.removeFromRight (buttonWidth (*b)));
            bar.removeFromRight (8);
        }
        const int titleW = juce::roundToInt (juce::GlyphArrangement::getStringWidth (pageTitle.getFont(), pageTitle.getText())) + 10;
        pageTitle.setBounds (bar.removeFromLeft (titleW).withTrimmedLeft (-4));
        pageInfo.setBounds (bar);
    }

    timeline->setBounds (page);
}

// ---------------------------------------------------------------------------
// Casca do Studio: modos
// ---------------------------------------------------------------------------

std::vector<juce::Component*> MainComponent::pageComponents (Mode m)
{
    if (m == Mode::instrumentos)
        return { instrumentsPage.get() };

    if (m == Mode::gravar)
        return { &pageTitle, &pageInfo, &projectButton, &addTrackButton, &importButton, &exportButton, timeline.get() };

    if (m == Mode::tocar)
        return { playPage.get() };

    if (m == Mode::looper)
        return { looperPage.get() };

    if (m == Mode::praticar)
        return { practicePage.get() };

    return {};
}

void MainComponent::applyModeVisibility()
{
    for (auto m : allModes)
        for (auto* c : pageComponents (m))
            if (c != nullptr)   // páginas criadas no fim do construtor
                c->setVisible (m == mode);
}

// Só interface: visibilidade, layout e a configuração ui.modo. Nunca toca no motor, no gravador ou no dispositivo.
void MainComponent::setMode (Mode m)
{
    if (! modeIsAvailable (m))
        return;

    if (mode == Mode::looper && m != Mode::looper)
        looperSession.cancelTrim();   // aparar não sobrevive à saída da tela
    if (m != Mode::instrumentos)
        newInstrumentForTrack = {};   // saiu da tela sem criar: o pedido da faixa caduca
    mode = m;
    releaseHeldKeys();   // teclas do perfil seguradas (a tela Tocar tem o próprio mapa de teclas)
    settings.set ("ui", "modo", modeId (m));
    settings.save();
    rail.setActiveMode (m);
    if (m == Mode::instrumentos)
        refreshProfileNames();   // perfis podem ter mudado fora (outra instância, arquivos copiados)
    applyModeVisibility();
    if (m == Mode::instrumentos && instrumentsPage != nullptr)
        instrumentsPage->refresh();
    if (m == Mode::looper && looperPage != nullptr)
        looperPage->refresh();
    resized();
    repaint();
}

// ---------------------------------------------------------------------------
// Volumes e entradas
// ---------------------------------------------------------------------------

void MainComponent::setupMixer()
{
    // Volume, mudo, solo e "ouvir" moram nos cartões da tela Instrumentos (instrumento) e nas faixas da timeline
    // (reprodução). Aqui o ajuste fino das entradas (Configurações); o master fica na barra de transporte.

    compensationSlider.setSliderStyle (juce::Slider::LinearHorizontal);
    compensationSlider.setRange (-50.0, 50.0, 0.5);
    compensationSlider.setTextBoxStyle (juce::Slider::TextBoxRight, false, 70, 22);
    compensationSlider.setTextValueSuffix (" ms");
    compensationSlider.setDoubleClickReturnValue (true, 0.0);
    compensationSlider.setTooltip (L"Se a guitarra gravada ficar atrasada em relação à bateria, aumente; adiantada, diminua.");
    compensationSlider.onValueChange = [this] { updateCompensationInfo(); };
    compensationSlider.onDragEnd = [this]
    {
        settings.set ("entradas", "ajusteMs", compensationSlider.getValue());
        settings.save();
    };
}

void MainComponent::loadMixerSettings()
{
    masterDb = (double) settings.get ("mixer", "masterDb", 0.0);
    transportBar->setMasterDb (masterDb);
    engine.setMasterGain (dbToGain (masterDb));

    compensationSlider.setValue ((double) settings.get ("entradas", "ajusteMs", 0.0), juce::dontSendNotification);
}

void MainComponent::setMasterGainDb (double db, bool commit)
{
    masterDb = db;
    engine.setMasterGain (dbToGain (db));
    if (commit)
    {
        settings.set ("mixer", "masterDb", db);
        settings.save();
    }
}

juce::StringArray MainComponent::inputChannelNames() const
{
    juce::StringArray names;
    if (auto* device = deviceManager.getCurrentAudioDevice())
    {
        const auto all = device->getInputChannelNames();
        const auto active = device->getActiveInputChannels();
        for (int i = 0; i < all.size(); ++i)
            names.add (active[i] ? (all[i].trim().isNotEmpty() ? all[i].trim() : L"Canal " + juce::String (i + 1))
                                 : juce::String());
    }
    return names;
}

void MainComponent::updateInputCaptions()
{
    syncEngineTracks();   // os índices entre canais ativos mudam com o dispositivo
    updateCompensationInfo();
    timeline->refreshTrackCaptions();
}

int MainComponent::inputCompensationSamples() const
{
    auto* device = deviceManager.getCurrentAudioDevice();
    if (device == nullptr)
        return 0;

    const double sr = device->getCurrentSampleRate();
    const int total = device->getInputLatencyInSamples() + device->getOutputLatencyInSamples()
                    + juce::roundToInt (compensationSlider.getValue() * sr / 1000.0);
    return juce::jmax (0, total);
}

void MainComponent::updateCompensationInfo()
{
    looperSession.setInputCompensation (inputCompensationSamples());
    auto* device = deviceManager.getCurrentAudioDevice();
    if (device == nullptr)
    {
        compensationInfo.setText ({}, juce::dontSendNotification);
        return;
    }

    const double sr = device->getCurrentSampleRate();
    juce::String text = L"Entradas gravadas adiantadas em\n";
    text << "entrada " << ms (device->getInputLatencyInSamples(), sr)
         << " + " << L"saída " << ms (device->getOutputLatencyInSamples(), sr);
    if (std::abs (compensationSlider.getValue()) > 0.01)
        text << (compensationSlider.getValue() > 0 ? juce::String (" + ") : juce::String (L" − "))
             << juce::String (std::abs (compensationSlider.getValue()), 1).replaceCharacter ('.', ',') << " ms";
    text << "\n= " << ms (inputCompensationSamples(), sr);
    compensationInfo.setText (text, juce::dontSendNotification);
}

// ---------------------------------------------------------------------------
// Mapeamento (F2)
// ---------------------------------------------------------------------------

void MainComponent::loadCatalog (const juce::File& kitFile)
{
    if (auto fromKit = DrumCatalog::fromSsd5KitFile (kitFile))
    {
        rack.setSsd5Catalog (*fromKit);
        settings.set ("ssd5", "kit", kitFile.getFullPathName());
        settings.save();
    }
    else
    {
        rack.setSsd5Catalog (DrumCatalog::builtInSsd5());
    }

    updateCatalog (true);
}

void MainComponent::chooseKitFile()
{
    fileChooser = std::make_unique<juce::FileChooser> ("Escolha um kit do SSD5 (.ssd5kit)",
                                                       DrumCatalog::defaultSsd5KitFile().getParentDirectory(),
                                                       "*.ssd5kit");

    juce::Component::SafePointer<MainComponent> safe (this);
    fileChooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                              [safe] (const juce::FileChooser& fc)
    {
        const auto file = fc.getResult();
        if (safe == nullptr || file == juce::File())
            return;

        if (DrumCatalog::fromSsd5KitFile (file))
        {
            safe->loadCatalog (file);
            safe->setStatus (L"Peças lidas de " + file.getFileNameWithoutExtension() + ".");
        }
        else
        {
            safe->setStatus (L"Não encontrei peças em " + file.getFileName(), true);
        }
    });
}

void MainComponent::onProfileChanged()
{
    const auto& p = profiles.current();

    rack.profilesChanged();
    profileNames = profiles.names();
    // O mapeamento edita o perfil do instrumento escolhido: se ele usava o perfil ativo, criar, renomear ou apagar ali troca o
    // perfil dela. Vazio fica vazio; perfil ausente (nunca foi o ativo) não é sobrescrito.
    if (const auto* inst = editedInstrument(); inst != nullptr && inst->profile.isNotEmpty()
                                               && inst->profile == lastProfileName && lastProfileName != p.name)
        projectEditor.setInstrumentProfile (inst->id, p.name);
    lastProfileName = p.name;
    applyInstrumentRouting();
    updateGlobalHotkeys();

    if (mappingWindow != nullptr)
        mappingWindow->refresh();
}

void MainComponent::updateGlobalHotkeys()
{
    if (preview)
        return; // não registra atalhos globais (tiraria do Backbeat aberto)

    std::vector<GlobalHotkeys::Binding> bindings;
    const auto& p = profiles.current();

    if (p.globalCommandKeys)
        for (int i = 0; i < p.keys.size(); ++i)
        {
            const auto& k = p.keys.getReference (i);
            const auto key = juce::KeyPress::createFromDescription (k.key);
            if (k.command != Command::none && GlobalHotkeys::canRegister (key))
                bindings.push_back ({ i, key });
        }

    hotkeys.setBindings (bindings);
}

void MainComponent::runCommand (Command c)
{
    juce::Logger::writeToLog ("comando: " + commandId (c));

    switch (c)
    {
        case Command::panic:
            releaseHeldKeys();
            engine.panic();
            setStatus (L"Pânico: todas as notas paradas.");
            break;

        case Command::record: toggleRecord();  break;
        case Command::play:   togglePlay();    break;
        case Command::stop:   stopTransport(); break;
        case Command::metronome:
            setMetronomeOn (! metronomeOn);   // não troca de página: o botão está na barra de transporte
            break;

        case Command::none:
            break;
    }
}

void MainComponent::toggleMappingWindow()
{
    if (! mappingAvailable())   // sem instrumento MIDI ou sem perfil (também pelo --mapeamento)
    {
        setStatus (editedInstrument() == nullptr ? juce::String (L"Crie um instrumento MIDI para editar o mapeamento.")
                                                 : juce::String (L"Escolha um perfil para o instrumento antes de editar o mapeamento."), true);
        return;
    }
    if (mappingWindow != nullptr)
    {
        mappingWindow->toFront (true);
        return;
    }

    mappingWindow = std::make_unique<MappingWindow> (mappingContext);
    mappingWindow->setHotkeyFailures (hotkeyFailures);
    mappingWindow->setEditLocked (tempoLocked());

    juce::Component::SafePointer<MainComponent> safe (this);
    mappingWindow->onClose = [safe]
    {
        juce::MessageManager::callAsync ([safe]
        {
            if (safe != nullptr)
                safe->mappingWindow.reset();
        });
    };
}

bool MainComponent::keyPressed (const juce::KeyPress& key)
{
    // Timeline (S, Delete com clipe selecionado; Ctrl+Z/Y) ganha das teclas do perfil na página Gravar.
    if (mode == Mode::gravar && timeline->handleShortcut (key))
        return true;

    // Tela Instrumentos: Ctrl+Z/Y desfazem as edições dos instrumentos.
    if (mode == Mode::instrumentos && instrumentsPage != nullptr && instrumentsPage->handleKeyPressed (key))
        return true;

    // Tela Looper: Espaço, 1-9, Shift+1-9, Ctrl+Z/Y (do looper, não da timeline), Enter/Esc no aparar.
    if (mode == Mode::looper && looperPage != nullptr && looperPage->handleKeyPressed (key))
        return true;

    // Tela Tocar: o teclado do PC é o mapa do Overtone (notas, pads 1-8, Z/X); as teclas de nota do perfil ficam mudas.
    if (mode == Mode::tocar && playPage != nullptr && playPage->handleKeyPressed (key))
        return true;

    // Tela Praticar: Enter joga, ↑/↓ escolhem a música, no jogo Esc/Espaço/teclas de nota; as teclas de nota do perfil ficam mudas.
    if (mode == Mode::praticar && practicePage != nullptr && practicePage->handleKeyPressed (key))
        return true;

    const auto& p = profiles.current();

    for (const auto& b : p.keys)
    {
        if (b.key.isEmpty() || juce::KeyPress::createFromDescription (b.key) != key)
            continue;
        if ((mode == Mode::tocar || mode == Mode::looper || mode == Mode::praticar) && b.command == Command::none)
            continue;   // teclas de nota do perfil ficam mudas nessas telas

        if (b.command != Command::none)
        {
            // Com atalhos globais ligados, o RegisterHotKey já entrega o comando (a tecla nem chega aqui).
            if (! p.globalCommandKeys)
                runCommand (b.command);
            return true;
        }

        const int code = key.getKeyCode();
        if (heldKeys.count (code) == 0) // ignora a repetição automática da tecla segurada
        {
            heldKeys[code] = b.note;
            engine.playNote (b.note, b.velocity, true);
            // "→ plugin: peça" só se algum instrumento ouve o teclado do PC; senão a tecla não soa em lugar nenhum.
            juce::String target = L"Nenhum instrumento ouve o teclado do PC";
            if (const auto* listener = pcListener(); listener != nullptr)
            {
                const auto name = rack.pluginName (listener->id);
                const auto pieces = rack.catalogFor (listener->plugin.path);
                target = L"→ " + (name.isNotEmpty() ? name : juce::String ("sem plugin")) + ": "
                       + pieces.nameFor (b.note) + " (" + juce::String (b.note) + L")";
            }
            if (instrumentsPage != nullptr)
                instrumentsPage->noteHit (L"Tecla " + b.key, target + L"  ·  força " + juce::String (b.velocity));
        }
        return true;
    }

    // Depois do perfil (que ganha num empate): Ctrl+1..5 troca de modo.
    const auto mods = key.getModifiers();
    if (const auto m = modeForShortcut (key.getKeyCode(), mods.isCtrlDown(), mods.isShiftDown(), mods.isAltDown()))
    {
        if (modeIsAvailable (*m))
            setMode (*m);
        return true;
    }

    return false;
}

bool MainComponent::keyStateChanged (bool)
{
    if (playPage != nullptr)
        playPage->handleKeyStateChanged();
    if (practicePage != nullptr)
        practicePage->handleKeyStateChanged();
    for (auto it = heldKeys.begin(); it != heldKeys.end();)
    {
        if (! juce::KeyPress::isKeyCurrentlyDown (it->first))
        {
            engine.playNote (it->second, 0, false);
            it = heldKeys.erase (it);
        }
        else
        {
            ++it;
        }
    }
    return false;
}

void MainComponent::releaseHeldKeys()
{
    for (const auto& [code, note] : heldKeys)
        engine.playNote (note, 0, false);
    heldKeys.clear();
}

// ---------------------------------------------------------------------------
// Gravação (F3)
// ---------------------------------------------------------------------------

juce::File MainComponent::recordingsDirectory() const
{
    const auto saved = settings.get ("gravacao", "pasta").toString();
    return saved.isNotEmpty() ? juce::File (saved) : Recorder::defaultRecordingsDirectory();
}

void MainComponent::toggleRecord()
{
    if (rack.isLending())   // os plugins estão com o processamento em andamento
    {
        setStatus (L"Aguarde: " + (job != nullptr ? job->label.toLowerCase() : juce::String (L"processamento")) + L" em andamento.", true);
        return;
    }
    const auto state = recorder.getState();

    if (state == Recorder::State::recording)
    {
        stopTransport();
        return;
    }

    if (state != Recorder::State::idle)
    {
        setStatus (L"Pare a reprodução antes de gravar.", true);
        return;
    }

    if (! checkSampleRate() || ! ensureProject())
        return;

    // Cada faixa armada (com origem) grava um arquivo com a origem dela, travada no início da gravação.
    Recorder::Metadata meta;
    juce::StringArray notCaptured, stems, loading, failed;
    const auto& tracks = projectEditor.project().tracks;
    for (int i = 0; i < (int) tracks.size() && i < tl::maxTracks; ++i)
    {
        const auto& t = tracks[(size_t) i];
        const auto* inst = tl::trackInstrument (projectEditor.project(), t);
        const auto source = inst != nullptr ? tl::sourceOf (inst->input) : tl::Source{};
        if (! t.armed || source.kind == tl::SourceKind::none)
            continue;
        stems.add (uniqueFileStem (t.name, stems));   // take-N/<nome da faixa>.wav
        TrackRecordSpec spec { t.id, stems[stems.size() - 1], i, source };
        if (source.kind == tl::SourceKind::instrument)
        {
            spec.plugin = rack.pluginName (inst->id);
            spec.profile = inst->profile;
            spec.kit = rack.catalogFor (inst->plugin.path).sourceDescription;
        }
        // Plugin do instrumento ou efeito ainda carregando (ou com erro): o take sairia em silêncio ou seco.
        if (inst != nullptr && ! preview)
            for (int index = inst->input.kind == tl::InputKind::midi ? -1 : 0; index < (int) inst->effects.size(); ++index)
            {
                const auto& path = index < 0 ? inst->plugin.path : inst->effects[(size_t) index].path;
                if (path.isEmpty() || rack.isLoaded (inst->id, index))
                    continue;
                (rack.loadError (inst->id, index).isEmpty() ? loading : failed).addIfNotAlreadyThere (inst->name + ": " + pluginDisplayName (path));
            }
        meta.tracks.push_back (std::move (spec));
        if (source.kind == tl::SourceKind::app && ! appCaptures.isCapturing (source.appExe))
            notCaptured.addIfNotAlreadyThere (source.appExe);
    }
    if (meta.tracks.empty())
    {
        setStatus (L"Arme uma faixa (●) na timeline para gravar.", true);
        return;
    }
    if (! loading.isEmpty())
    {
        setStatus (L"Aguarde carregar: " + loading.joinIntoString (", ") + L" (a gravação sairia sem o plugin).", true);
        return;
    }

    meta.midiTiming = engine.getMidiTiming() == AudioEngine::MidiTiming::steady ? "estavel" : "rapido";
    meta.inputCompensationSamples = inputCompensationSamples();
    meta.bpm = engine.getTempo();
    meta.beatsPerBar = engine.getBeatsPerBar();
    meta.countInBars = countInBars;

    // O take vai para audio/take-N do projeto e começa no cursor.
    const auto folder = project.nextTakeDir();
    juce::String error;
    if (recorder.startRecording (folder, meta, engine.getPlayhead(), error))
    {
        recordingTakeDir = folder;
        if (! notCaptured.isEmpty())
            setStatus (L"Sem captura agora (grava silêncio): " + notCaptured.joinIntoString (", "), true);
        else if (! failed.isEmpty())
            setStatus (L"Plugin com erro (grava sem ele): " + failed.joinIntoString (", "), true);
    }
    else
    {
        setStatus (error, true);
    }

    updateTransportUi();
}

TransportSnapshot MainComponent::transportSnapshot()
{
    TransportSnapshot s;
    const auto state = recorder.getState();
    s.countingIn = state == Recorder::State::recording && recorder.isCountingIn();
    s.recording = state == Recorder::State::recording && ! s.countingIn;
    s.playing = engine.getTransportState() == TransportState::playing;
    const double sr = engine.getSampleRate();
    s.positionSeconds = sr > 0.0 ? (double) engine.getPlayhead() / sr : 0.0;   // cursor da timeline
    s.playheadSeconds = s.positionSeconds;
    s.loopOn = project.isOpen() && projectEditor.project().loopOn;
    s.bpm = engine.getTempo();
    s.beatsPerBar = engine.getBeatsPerBar();
    s.metronomeOn = metronomeOn;
    s.countInBars = countInBars;
    s.peakL = masterPeakL;
    s.peakR = masterPeakR;
    s.clipped = masterClipped;
    s.beat = engine.getMetronomeBeat();
    return s;
}

void MainComponent::togglePlay()
{
    if (rack.isLending())   // os plugins estão com o processamento em andamento
    {
        setStatus (L"Aguarde: " + (job != nullptr ? job->label.toLowerCase() : juce::String (L"processamento")) + L" em andamento.", true);
        return;
    }
    if (engine.getTransportState() == TransportState::playing)
    {
        stopTransport();
        return;
    }

    if (recorder.getState() != Recorder::State::idle)
    {
        setStatus (L"Pare a gravação antes de tocar.", true);
        return;
    }

    if (! checkSampleRate())
        return;

    // Toca a timeline a partir do cursor (o motor posiciona o player antes de começar).
    if (! engine.requestPlayFrom (engine.getPlayhead()))
        setStatus (L"Não foi possível tocar: transporte ocupado ou disco lento.", true);

    updateTransportUi();
}

void MainComponent::stopTransport()
{
    pendingSeek.reset();
    // Já parado: volta o cursor ao início (o botão de voltar e o F8 param no 1º toque, voltam no 2º).
    if (engine.getTransportState() == TransportState::idle && recorder.getState() == Recorder::State::idle)
    {
        engine.setPlayhead (0);
        timeline->revealPlayhead();
    }

    if (engine.getTransportState() == TransportState::playing)
        engine.requestStop();
    recorder.stop();
    updateTransportUi();
}

void MainComponent::updateTransportUi()
{
    // O andamento e o compasso vão para o .mid: ficam travados enquanto grava (BPM e contagem: setBpm/setCountInBars).
    const bool lockTempo = tempoLocked();
    for (auto* c : std::initializer_list<juce::Component*> { &tapButton, &signatureCombo })
        c->setEnabled (! lockTempo);

    const bool idle = recorder.getState() == Recorder::State::idle;
    exportButton.setEnabled (project.isOpen() && job == nullptr && idle);
    importButton.setEnabled (job == nullptr);
    // Tocando ou gravando: nada de criar/apagar faixas nem trocar origem (o slot de um programa ou a ordem
    // das faixas não pode mudar no meio de um take).
    addTrackButton.setEnabled (transportIdle());
    timeline->setEditLocked (! transportIdle());
    applyInstrumentLocks();


    if (recorder.getState() == Recorder::State::recording && ! recorder.isCountingIn() && timerTicks % 30 == 0)
    {
        const int disk = juce::roundToInt (recorder.getDiskFillLevel() * 100.0f);
        if (disk > 50)
            setStatus (L"Fila do disco em " + juce::String (disk) + L"%: o disco está lento.", true);
    }

    updateProjectLabels();
}

// ---------------------------------------------------------------------------
// Projeto da timeline
// ---------------------------------------------------------------------------

void MainComponent::openLastProject()
{
    const auto path = settings.get ("projeto", "ultimo").toString();
    if (path.isEmpty())
        return;

    juce::String error;
    if (project.open (juce::File (path), error, legacyDrumSettings()))
    {
        rack.forgetLiveStates();   // só se abriu; antes do dispatch que sincroniza o rack com o projeto novo
        projectEditor.dispatchPendingMessages();
        looperProjectOpened (true);
        recoverInterruptedTakes();
    }
    else
        juce::Logger::writeToLog ("projeto: " + error);
    updateProjectLabels();
}

bool MainComponent::ensureProject()
{
    if (project.isOpen())
        return true;
    if (preview)
        return false;

    const double sr = engine.getSampleRate();
    if (sr <= 0.0)
    {
        setStatus (L"O dispositivo de áudio não está aberto.", true);
        return false;
    }

    const auto dir = recordingsDirectory();
    const auto base = L"Projeto " + juce::Time::getCurrentTime().formatted ("%Y-%m-%d");
    auto folder = dir.getChildFile (base);
    for (int n = 2; folder.exists(); ++n)
        folder = dir.getChildFile (base + " (" + juce::String (n) + ")");

    juce::String error;
    if (! project.create (folder, juce::roundToInt (sr), error))
    {
        setStatus (error, true);
        return false;
    }
    rack.forgetLiveStates();   // só se criou: estados de outro projeto não valem no novo
    projectOpened (folder, true);   // taxa, loop e plano já valem para esta gravação
    looperProjectOpened (false);    // criado na 1ª gravação: o looper em memória só é salvo (nunca recarregado vazio)
    return true;
}

void MainComponent::projectOpened (const juce::File& folder, bool isNew)
{
    if (isNew)   // metronomo.* é o padrão de projeto novo
        projectEditor.setMeta (juce::jlimit (30.0, 300.0, (double) settings.get ("metronomo", "bpm", 120.0)),
                               juce::jlimit (2, 7, (int) settings.get ("metronomo", "compasso", 4)));
    projectEditor.dispatchPendingMessages();
    rack.forgetLiveStates();   // e o que o sync acima guardou das faixas do projeto anterior
    settings.set ("projeto", "ultimo", folder.getFullPathName());
    settings.save();
    engine.setPlayhead (0);
    timeline->zoomToFit();
    updateProjectLabels();
}

bool MainComponent::openProject (const juce::File& folder)
{
    if (! transportIdle() || job != nullptr)
    {
        setStatus (L"Pare a reprodução (e espere a importação) antes de trocar de projeto.", true);
        return false;
    }

    juce::String error;
    if (! project.open (folder, error, legacyDrumSettings()))
    {
        setStatus (error, true);
        return false;
    }
    rack.forgetLiveStates();
    projectOpened (folder);
    looperProjectOpened (true);
    setStatus (L"Projeto aberto: " + project.name());
    recoverInterruptedTakes();
    return true;
}

bool MainComponent::transportIdle() const
{
    return engine.getTransportState() == TransportState::idle && recorder.getState() == Recorder::State::idle;
}

void MainComponent::seekTo (tl::SamplePos pos)
{
    pos = juce::jmax ((tl::SamplePos) 0, pos);
    if (recorder.getState() != Recorder::State::idle)
        return;   // gravando: o cursor é o da gravação

    if (engine.getTransportState() != TransportState::idle)
    {
        pendingSeek = pos;   // o timer volta a tocar daqui assim que parar
        engine.requestStop();
        return;
    }
    engine.setPlayhead (pos);
    timeline->markDirty();
}

void MainComponent::askOtherApp (std::function<void (const tl::Source&)> onChosen)
{
    auto* w = new juce::AlertWindow (L"Outro programa", L"Nome do executável que o instrumento vai capturar (ex.: spotify.exe).",
                                     juce::MessageBoxIconType::NoIcon);
    w->addTextEditor ("exe", {}, L"Programa");
    w->addButton ("OK", 1, juce::KeyPress (juce::KeyPress::returnKey));
    w->addButton ("Cancelar", 0, juce::KeyPress (juce::KeyPress::escapeKey));
    w->enterModalState (true, juce::ModalCallbackFunction::create ([w, onChosen] (int result)
    {
        if (result != 1)
            return;
        // Só o nome do arquivo, em minúsculas, com .exe.
        auto exe = w->getTextEditorContents ("exe").trim().fromLastOccurrenceOf ("\\", false, false)
                       .fromLastOccurrenceOf ("/", false, false).trim().toLowerCase();
        if (exe.isEmpty() || exe == ".exe")
            return;
        if (! exe.endsWith (".exe"))
            exe << ".exe";
        onChosen (tl::appSource (exe));
    }), true);
}

void MainComponent::onProjectChanged()
{
    const auto& p = projectEditor.project();

    if (! preview)
        project.scheduleSave();

    engine.setExpectedSampleRate (p.sampleRate);
    engine.setLoop (p.loopStart, p.loopEnd, p.loopOn);
    if (project.isOpen())   // tempo e compasso moram no projeto: o clique segue a grade da timeline
    {
        engine.setTempo (p.bpm);
        engine.setBeatsPerBar (p.beatsPerBar);
        signatureCombo.setSelectedId (p.beatsPerBar, juce::dontSendNotification);
    }
    timelinePlayer.setPlan (makePlan (p, project.audioDir()));
    timeline->setAudioDir (project.audioDir());

    syncEngineTracks();
    syncMidiPlan();
    looperSession.onTracksChanged();
    updateProjectLabels();
}

void MainComponent::syncEngineTracks()
{
    const auto& p = projectEditor.project();

    // Canal do dispositivo -> índice entre os canais de entrada ativos (o que o callback recebe); -1 = inativo.
    juce::BigInteger active;
    if (auto* device = deviceManager.getCurrentAudioDevice())
        active = device->getActiveInputChannels();
    const auto activeIndex = [&active] (int deviceChannel)
    {
        if (deviceChannel < 0 || ! active[deviceChannel])
            return -1;
        int index = 0;
        for (int c = 0; c < deviceChannel; ++c)
            index += active[c] ? 1 : 0;
        return index;
    };

    // Programas: uma captura por .exe usado por algum instrumento (até maxAppSources); slot estável. Aqui só
    // escolhe os slots e para os que mudaram; as capturas novas começam depois de publicar as entradas.

    if (! preview)
    {
        juce::StringArray wanted;
        for (const auto& inst : p.instruments)
            if (inst.input.kind == tl::InputKind::app)
                wanted.add (inst.input.appExe);
        appCaptures.setWanted (wanted);
    }

    // Canal que passou a ser de outro instrumento (trocar a ordem, apagar): silencia antes de o rack mover os plugins,
    // para a entrada de um instrumento nunca passar pelo plugin do outro.
    if (! preview)
    {
        channelInstrumentIds.resize ((size_t) tl::maxInstruments);
        for (int c = 0; c < tl::maxInstruments; ++c)
        {
            const auto id = c < (int) p.instruments.size() ? p.instruments[(size_t) c].id : juce::String();
            if (id != channelInstrumentIds[(size_t) c])
            {
                engine.setInstrumentInput (c, {});
                engine.setInstrumentMonitor (c, false);
                engine.setInstrumentMidiInput (c, -1);
                channelInstrumentIds[(size_t) c] = id;
            }
        }
        rack.sync (p);   // carrega/descarrega/move os plugins conforme os instrumentos (nunca na prévia)
    }

    // Canais de instrumento (canal c = instrumento c): entrada ao vivo, volume e "ouvir" (o som ao vivo).
    for (int c = 0; c < tl::maxInstruments; ++c)
    {
        if (c >= (int) p.instruments.size())
        {
            engine.setInstrumentInput (c, {});
            engine.setInstrumentGain (c, 0.0f);
            engine.setInstrumentPan (c, 0.0f);
            engine.setInstrumentMonitor (c, false);
            continue;
        }

        const auto& inst = p.instruments[(size_t) c];
        const auto source = tl::sourceOf (inst.input);
        LiveSource src;
        src.kind = source.kind;
        if (source.kind == tl::SourceKind::input)
        {
            src.left = activeIndex (source.inputLeft);
            src.right = source.inputRight >= 0 ? activeIndex (source.inputRight) : -1;
            if (source.inputRight >= 0 && src.right < 0)
                src.left = -1;   // par estéreo com um lado inativo: indisponível
        }
        else if (source.kind == tl::SourceKind::app)
        {
            src.appSlot = appCaptures.slotFor (source.appExe);   // -1: sem captura (silêncio)
        }
        engine.setInstrumentInput (c, src);
        engine.setInstrumentGain (c, dbToGain (inst.gainDb));
        engine.setInstrumentPan (c, inst.pan);
        engine.setInstrumentMonitor (c, inst.monitor);
    }

    // Faixas: reprodução dos clipes (volume/mudo/solo) e o canal de instrumento que gravam (armar).
    for (int i = 0; i < tl::maxTracks; ++i)
    {
        if (i >= (int) p.tracks.size())
        {
            engine.setTrackRecordSource (i, -1);
            engine.setTrackGain (i, 0.0f);
            engine.setTrackMute (i, false);
            engine.setTrackSolo (i, false);
            engine.setTrackArmed (i, false);
            engine.setTrackRecordsNotes (i, false);
            continue;
        }

        const auto& t = p.tracks[(size_t) i];
        engine.setTrackRecordSource (i, tl::trackInstrumentIndex (p, t));
        engine.setTrackGain (i, dbToGain (t.gainDb));
        engine.setTrackPan (i, t.pan);
        engine.setTrackMute (i, t.mute);
        engine.setTrackSolo (i, t.solo);
        engine.setTrackArmed (i, t.armed);
        engine.setTrackRecordsNotes (i, t.recordNotes);
    }

    // Só agora: um programa novo num slot reaproveitado nunca soa num instrumento que ainda aponta para ele.
    if (! preview)
        appCaptures.startNew();

    syncEditedInstrument();
    applyInstrumentRouting();
}

juce::String MainComponent::editedInstrumentId() const
{
    if (instrumentsPage != nullptr)
        return instrumentsPage->selectedId();
    const auto& p = projectEditor.project();
    return p.instruments.empty() ? juce::String() : p.instruments.front().id;
}

const tl::Instrument* MainComponent::editedInstrument() const
{
    return tl::findInstrument (projectEditor.project(), editedInstrumentId());
}

int MainComponent::editedChannel() const
{
    const auto id = editedInstrumentId();
    const auto& p = projectEditor.project();
    for (int i = 0; i < juce::jmin ((int) p.instruments.size(), tl::maxInstruments); ++i)
        if (p.instruments[(size_t) i].id == id)
            return i;
    return -1;
}

juce::String MainComponent::instrumentIdAt (int channel) const
{
    const auto& p = projectEditor.project();
    return juce::isPositiveAndBelow (channel, (int) p.instruments.size()) ? p.instruments[(size_t) channel].id : juce::String();
}

const tl::Instrument* MainComponent::pcListener() const
{
    const auto edited = editedInstrumentId();
    const tl::Instrument* first = nullptr;
    for (const auto& inst : projectEditor.project().instruments)
        if (inst.input.kind == tl::InputKind::midi && inst.input.midiInput == "pc" && inst.monitor)
        {
            if (inst.id == edited)
                return &inst;   // o escolhido tem preferência
            if (first == nullptr)
                first = &inst;
        }
    return first;
}

void MainComponent::syncEditedInstrument()
{
    // O perfil ativo do mapeamento é o do instrumento escolhido (se ele existir).
    if (const auto* inst = editedInstrument(); inst != nullptr && inst->input.kind == tl::InputKind::midi)
        if (inst->profile.isNotEmpty() && inst->profile != profiles.current().name && profileNames.contains (inst->profile))
            profiles.select (inst->profile);
    updateCatalog();
    applyInstrumentLocks();
    if (instrumentsPage != nullptr)
        instrumentsPage->refresh();
}

void MainComponent::onInstrumentSelected (const juce::String& id)
{
    settings.set ("instrumentos", "selecionado", id);
    settings.save();
    releaseHeldKeys();
    syncEditedInstrument();
    applyInstrumentRouting();   // mapeamento do monitor e "testar" seguem o instrumento
    updateDeviceStatus();       // latência do plugin dele
}

// Perfil do instrumento escolhido na tela Instrumentos (fora do desfazer, como o tempo). Vazio = notas como chegam.
void MainComponent::setInstrumentProfile (const juce::String& id, const juce::String& profile)
{
    if (tempoLocked())   // o perfil muda o MIDI gravado: travado enquanto grava
    {
        if (instrumentsPage != nullptr)
            instrumentsPage->refresh();
        return;
    }
    projectEditor.setInstrumentProfile (id, profile);
    if (profile.isNotEmpty() && id == editedInstrumentId() && profile != profiles.current().name)
        profiles.select (profile);
    syncEditedInstrument();
}

// "Novo instrumento..." do cabeçalho da faixa: leva à tela Instrumentos com o menu de adicionar aberto.
void MainComponent::showNewInstrument (const juce::String& forTrackId)
{
    if (! transportIdle())
    {
        setStatus (L"Pare a reprodução ou a gravação para criar um instrumento.", true);
        return;
    }
    if (! ensureProject() || instrumentsPage == nullptr)
        return;
    setMode (Mode::instrumentos);
    newInstrumentForTrack = forTrackId;   // setMode já limpou o pedido anterior
    instrumentsPage->openAddMenu();
}

// Botão "Criar instrumento" das telas Tocar e Praticar: instrumento novo com o Sons Backbeat, já ouvindo.
void MainComponent::createPlayInstrument()
{
    if (! transportIdle())
    {
        setStatus (L"Pare a reprodução ou a gravação para criar um instrumento.", true);
        return;
    }
    if (! ensureProject())
        return;
    // Um passo só no desfazer: instrumento + Sons Backbeat + ouvir ligado.
    juce::String id;
    tl::InstrumentInput input;
    input.kind = tl::InputKind::midi;
    input.midiInput = "pc";
    if (! projectEditor.apply (L"Novo instrumento", [&] (tl::Project& p)
    {
        id = tl::addInstrument (p, input, tl::instrumentDefaultName (input, { builtin::sons }));
        if (auto* inst = tl::findInstrument (p, id))
        {
            inst->plugin.path = builtin::sons;
            inst->monitor = true;
        }
        return id.isNotEmpty();
    }))
    {
        setStatus (L"Limite de " + juce::String (tl::maxInstruments) + L" instrumentos: remova um na tela Instrumentos.", true);
        return;
    }
    projectEditor.dispatchPendingMessages();
    if (instrumentsPage != nullptr)
        instrumentsPage->select (id);
    if (playPage != nullptr)
        playPage->refresh();
    if (practicePage != nullptr)
        practicePage->refresh();
}

void MainComponent::refreshProfileNames()
{
    profileNames = profiles.names();
    rack.profilesChanged();     // tabelas compiladas podem ser de arquivos que mudaram
    syncEditedInstrument();     // perfil ativo e cartões seguem o instrumento
    applyInstrumentRouting();   // tabelas do motor e do monitor
}

// Faixas de instrumento escutam o dispositivo da própria entrada ("pc" = teclado do PC e pads; vazio ou
// dispositivo que não abriu = nenhuma) com o perfil atual. As entradas abertas acompanham as faixas.
void MainComponent::applyInstrumentRouting (bool retryMidi)
{
    const auto& p = projectEditor.project();

    if (! preview)
    {
        // Dispositivo que voltou com outro identificador (outra porta USB): reencontra pelo nome, se for o único.
        for (const auto& inst : p.instruments)
            if (inst.input.kind == tl::InputKind::midi)
                if (const auto id = resolveMidiInput (inst.input.midiInput, inst.input.midiInputName, midiDevices);
                    id != inst.input.midiInput)
                    projectEditor.setMidiInputId (inst.id, id);

        juce::StringArray wanted;
        for (const auto& inst : p.instruments)
            if (inst.input.kind == tl::InputKind::midi)
                wanted.add (inst.input.midiInput);
        midiRouter.setWanted (wanted, retryMidi);
    }

    for (int c = 0; c < tl::maxInstruments; ++c)
    {
        int device = -1;
        if (c < (int) p.instruments.size() && p.instruments[(size_t) c].input.kind == tl::InputKind::midi)
        {
            const auto& inst = p.instruments[(size_t) c];
            device = midiRouter.indexFor (inst.input.midiInput);
            engine.setInstrumentMapping (c, rack.mappingFor (inst.id));   // perfil do instrumento
        }
        engine.setInstrumentMidiInput (c, device);
    }

    // O monitor da tela Instrumentos mostra o mapeamento do instrumento escolhido.
    const auto* edited = editedInstrument();
    midiRouter.setMapping (edited != nullptr ? rack.mappingFor (edited->id) : MappingTable::identity());
    engine.setAuditionChannel (editedChannel());   // "testar" do mapeamento toca no instrumento editado, qualquer que seja a entrada
    applyInstrumentLocks();
    if (instrumentsPage != nullptr)
        instrumentsPage->refresh();
    if (! preview && timeline != nullptr)
        timeline->refreshTrackCaptions();   // entrada aberta agora: o cabeçalho deixa de mostrar em vermelho
}

void MainComponent::prepareTimelinePlayer()
{
    const double sr = engine.getSampleRate();
    if (sr <= 0.0 || sr == playerSampleRate)
        return;   // as filas dependem só da taxa

    engine.setTimelinePlayer (nullptr);        // prepare() só com o player desligado
    timelinePlayer.prepare (sr, engine.getBlockSize());
    playerSampleRate = sr;
    engine.setTimelinePlayer (&timelinePlayer);
}

void MainComponent::adoptFinishedTake()
{
    if (recordingTakeDir == juce::File() || recorder.getState() != Recorder::State::idle)
        return;

    const auto dir = recordingTakeDir;
    recordingTakeDir = juce::File();
    if (const auto* take = recorder.getLastTake(); take != nullptr && take->folder == dir)
    {
        // Cada arquivo vira clipe na faixa que o gravou.
        const int dropped = project.addRecordedTake (*take);   // sem arquivos (take descartado): nada muda
        if (dropped > 0)
            setStatus (juce::String (dropped)
                           + (dropped == 1 ? L" arquivo do take ficou fora" : L" arquivos do take ficaram fora")
                           + L" do projeto: a faixa não existe mais (estão em " + dir.getFileName() + ").",
                       true);
        // Take no projeto e projeto no disco: a recuperação após queda não precisa mais do marcador.
        juce::String error;
        if (! project.saveNow (error))
            setStatus (L"Projeto não salvo: " + error, true);
        else
            takerecovery::clear (dir);
    }
}

// Só depois do looperProjectOpened: salvar antes de carregar o looper apagaria os loops do projeto.
void MainComponent::recoverInterruptedTakes()
{
    if (preview)
        return;
    const auto names = project.recoverInterruptedTakes();
    if (names.isEmpty())
        return;
    projectEditor.dispatchPendingMessages();
    const auto text = L"O app fechou durante uma gravação. Recuperado: " + names.joinIntoString (", ") + L" (Ctrl+Z tira da timeline).";
    juce::Logger::writeToLog (text);
    setStatus (text);
}

bool MainComponent::checkSampleRate()
{
    if (engine.sampleRateMatches())
        return true;

    setStatus (L"Projeto em " + khz (projectEditor.project().sampleRate) + L" kHz e dispositivo em "
                   + khz (engine.getSampleRate()) + L" kHz: troque a taxa em Áudio.",
               true);
    return false;
}

void MainComponent::updateProjectLabels()
{
    subtitleLabel.setText (project.isOpen() ? project.name() : juce::String (L"nenhum projeto"), juce::dontSendNotification);

    juce::String info = L"nenhum projeto";
    if (project.isOpen())
    {
        const auto& p = projectEditor.project();
        const int n = (int) p.tracks.size();
        const int secs = (int) (tl::projectEnd (p) / juce::jmax (1, p.sampleRate));
        info = juce::String (n) + (n == 1 ? L" faixa · " : L" faixas · ")
             + juce::String (secs / 60).paddedLeft ('0', 2) + ":" + juce::String (secs % 60).paddedLeft ('0', 2);
    }
    pageInfo.setText (info, juce::dontSendNotification);
}

// ---------------------------------------------------------------------------
// Metrônomo, contagem e exportação (F6)
// ---------------------------------------------------------------------------

// ---------------------------------------------------------------------------
// Praticar
// ---------------------------------------------------------------------------

void MainComponent::setupPractice()
{
    PracticeContext context { engine, rack, projectEditor, settings, practiceStore,
                              [this] { createPlayInstrument(); },
                              [this] (const juce::String& text, bool isError) { setStatus (text, isError); },
                              [this]
                              {
                                  auto* device = deviceManager.getCurrentAudioDevice();
                                  if (device == nullptr || device->getCurrentSampleRate() <= 0)
                                      return 0.0;
                                  return device->getOutputLatencyInSamples() / device->getCurrentSampleRate();
                              },
                              [this] (const tl::Instrument& inst) { return midiRouter.indexFor (inst.input.midiInput); },
                              [this]
                              {
                                  stopTransport();
                                  if (looperSession.playing())
                                      looperSession.togglePlay();
                              },
                              preview };
    practicePage = std::make_unique<PracticePage> (std::move (context));
    addChildComponent (*practicePage);
}

// ---------------------------------------------------------------------------
// Looper
// ---------------------------------------------------------------------------

void MainComponent::setupLooper()
{
    // Esperar som e limiar valem para o app (looper.*), não para o projeto; o volume geral mora no projeto.
    looperSession.setWaitForSound ((bool) settings.get ("looper", "esperarSom", false),
                                   (float) (double) settings.get ("looper", "limiarDb", -36.0));
    looperSession.onChanged = [this] { onLooperChanged(); };
    looperSession.onError = [this] (const juce::String& message)
    {
        if (looperErrorsShown.contains (message))
            return;
        looperErrorsShown.add (message);
        setStatus (message, true);
    };

    LooperContext context { looperSession, engine, projectEditor, settings,
                            [this] (const juce::String& text, bool isError) { setStatus (text, isError); },
                            [this] (int loop)
                            {
                                if (! project.isOpen())
                                    return;
                                if (! transportIdle())
                                {
                                    setStatus (L"Pare o transporte para mandar loops para a timeline.", true);
                                    return;
                                }
                                juce::String error;
                                const auto n = looperSession.sendToTimeline (loop < 0 ? std::vector<int>{} : std::vector<int> { loop },
                                                                             engine.getPlayhead(), 4, error);
                                if (error.isNotEmpty())
                                    setStatus (error, true);
                                else if (n == 0)
                                    setStatus (L"Nenhum loop com camadas.", false);
                                else
                                    setStatus (n == 1 ? juce::String (L"Loop na timeline.") : juce::String (n) + L" loops na timeline.", false);
                            } };
    looperPage = std::make_unique<LooperPage> (std::move (context));
    addChildComponent (*looperPage);
    applyModeVisibility();

    looperTicker.tick = [this]
    {
        if (! preview)
            looperSession.poll();
        if (mode == Mode::looper && looperPage != nullptr)
            looperPage->refresh();
    };
    looperTicker.startTimerHz (60);
}

void MainComponent::looperProjectOpened (bool load)
{
    if (preview && ! load)
        return;
    if (load)
    {
        looperErrorsShown.clear();
        looperSession.load (project.audioDir());   // primeiro: o looper do projeto entra na sessão
    }
    if (! preview)
        project.setLooperAttached (true);          // só depois: a partir daqui o salvamento apaga camadas que sobraram
}

void MainComponent::onLooperChanged()
{
    if (preview)
        return;
    if (! project.isOpen())
    {
        // Primeira gravação do looper sem projeto: cria um (só store; nunca load por cima dos loops em memória).
        bool any = false;
        for (const auto& l : looperSession.loops())
            any = any || l.layers > 0 || l.state != looper::LoopState::empty;
        if (! any || ! ensureProject())
            return;
    }
    project.scheduleSave();
}

void MainComponent::setupMetronome()
{
    tapButton.setTooltip (L"Clique no ritmo da música (4 vezes ou mais) para achar o BPM");
    tapButton.onClick = [this] { tapTempo(); };

    for (int n = 2; n <= 7; ++n)
        signatureCombo.addItem (juce::String (n) + "/4", n);
    signatureCombo.onChange = [this]
    {
        engine.setBeatsPerBar (signatureCombo.getSelectedId());
        setProjectMeta();
        saveMetronomeSettings();
    };

    metronomeVolumeSlider.setSliderStyle (juce::Slider::LinearHorizontal);
    metronomeVolumeSlider.setRange (-40.0, 0.0, 0.5);
    metronomeVolumeSlider.setTextBoxStyle (juce::Slider::TextBoxRight, false, 70, 22);
    metronomeVolumeSlider.setTextValueSuffix (" dB");
    metronomeVolumeSlider.setDoubleClickReturnValue (true, -6.0);
    metronomeVolumeSlider.setTooltip (L"Volume do clique (passa pelo Master; nunca vai para a gravação)");
    metronomeVolumeSlider.onValueChange = [this] { engine.setMetronomeGain (dbToGain (metronomeVolumeSlider.getValue())); };
    metronomeVolumeSlider.onDragEnd = [this] { saveMetronomeSettings(); };
}

void MainComponent::loadMetronomeSettings()
{
    const bool on = (bool) settings.get ("metronomo", "ligado", false);
    const double bpm = juce::jlimit (30.0, 300.0, (double) settings.get ("metronomo", "bpm", 120.0));
    const int bpb = juce::jlimit (2, 7, (int) settings.get ("metronomo", "compasso", 4));
    const int countIn = juce::jlimit (0, 2, (int) settings.get ("metronomo", "contagem", 1));
    const double volumeDb = juce::jlimit (-40.0, 0.0, (double) settings.get ("metronomo", "volumeDb", -6.0));

    metronomeOn = on;
    countInBars = countIn;
    looperSession.setCountIn (countIn > 0);
    signatureCombo.setSelectedId (bpb, juce::dontSendNotification);
    metronomeVolumeSlider.setValue (volumeDb, juce::dontSendNotification);

    engine.setMetronomeOn (on);
    engine.setTempo (bpm);
    engine.setBeatsPerBar (bpb);
    engine.setMetronomeGain (dbToGain (volumeDb));
}

void MainComponent::saveMetronomeSettings()
{
    settings.set ("metronomo", "ligado", metronomeOn);
    settings.set ("metronomo", "bpm", engine.getTempo());
    settings.set ("metronomo", "compasso", signatureCombo.getSelectedId());
    settings.set ("metronomo", "contagem", countInBars);
    settings.set ("metronomo", "volumeDb", metronomeVolumeSlider.getValue());
    settings.save();
    metronomeSettingsDirty = false;
}

bool MainComponent::tempoLocked() const
{
    const auto state = recorder.getState();
    return state == Recorder::State::recording || state == Recorder::State::finishing;
}

// A barra só fala por estes setters. Travado durante a gravação: a barra volta ao valor do motor no próximo refresh.
void MainComponent::setBpm (double bpm)
{
    if (tempoLocked())
        return;
    engine.setTempo (juce::jlimit (30.0, 300.0, bpm));
    setProjectMeta();
    metronomeSettingsDirty = true;   // arrastando: salvo pelo timer
}

void MainComponent::setProjectMeta()
{
    if (project.isOpen() && ! preview)
        projectEditor.setMeta (engine.getTempo(), engine.getBeatsPerBar());
}

void MainComponent::setMetronomeOn (bool on)
{
    metronomeOn = on;
    engine.setMetronomeOn (on);
    saveMetronomeSettings();
}

void MainComponent::setCountInBars (int bars)
{
    if (tempoLocked())
        return;
    countInBars = juce::jlimit (0, 2, bars);
    looperSession.setCountIn (countInBars > 0);
    saveMetronomeSettings();
}

void MainComponent::tapTempo()
{
    const double now = juce::Time::getMillisecondCounterHiRes() * 0.001;
    if (! tapTimes.empty() && now - tapTimes.back() > 2.0)
        tapTimes.clear(); // pausa longa: recomeça
    tapTimes.push_back (now);
    if (tapTimes.size() > 8)
        tapTimes.erase (tapTimes.begin());

    if (tapTimes.size() < 3)
    {
        setStatus (L"Tap: continue batendo no ritmo...");
        return;
    }

    const double interval = (tapTimes.back() - tapTimes.front()) / (double) (tapTimes.size() - 1);
    const double bpm = juce::jlimit (30.0, 300.0, std::round (60.0 / interval));
    engine.setTempo (bpm);
    setProjectMeta();
    saveMetronomeSettings();
    setStatus ("Tap: " + juce::String ((int) bpm) + " BPM");
}

void MainComponent::setLoopOn (bool on)
{
    if (! project.isOpen())
    {
        setStatus (L"Abra ou crie um projeto para usar o loop.");
        return;
    }
    const auto& p = projectEditor.project();
    if (on && p.loopEnd <= p.loopStart)
    {
        setStatus (L"Arraste na régua da timeline para marcar o trecho do loop.");
        return;
    }
    projectEditor.apply (on ? L"Ligar loop" : L"Desligar loop", [on] (tl::Project& proj)
    {
        if (proj.loopOn == on)
            return false;
        proj.loopOn = on;
        return true;
    });
    if (engine.getTransportState() == TransportState::playing)
        setStatus (L"O loop vale a partir do próximo play.");
}

// ---------------------------------------------------------------------------
// Página Gravar: barra de ferramentas
// ---------------------------------------------------------------------------

void MainComponent::showProjectMenu()
{
    juce::PopupMenu menu;
    menu.addItem (1, L"Novo...");
    menu.addItem (2, L"Abrir...");
    menu.addItem (3, L"Abrir take antigo...");
    menu.addSeparator();
    menu.addItem (4, L"Abrir pasta");

    juce::Component::SafePointer<MainComponent> safe (this);
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&projectButton), [safe] (int id)
    {
        if (safe == nullptr)
            return;
        switch (id)
        {
            case 1: safe->newProject(); break;
            case 2: safe->chooseProjectToOpen(); break;
            case 3: safe->chooseOldTake(); break;
            case 4: (safe->project.isOpen() ? safe->project.folder() : safe->recordingsDirectory()).startAsProcess(); break;
            default: break;
        }
    });
}

// "Faixa": nova faixa com um instrumento do projeto (ou sem instrumento, para clipes importados).
void MainComponent::showAddTrackMenu()
{
    if (! transportIdle())
    {
        setStatus (L"Pare a reprodução ou a gravação para criar uma faixa.", true);
        return;
    }

    constexpr int none = 1000, create = 1001;   // o projeto só é criado depois da escolha (fechar o menu não cria pasta)
    const auto& instruments = projectEditor.project().instruments;
    juce::PopupMenu menu;
    std::vector<juce::String> ids;
    for (const auto& inst : instruments)
    {
        ids.push_back (inst.id);
        menu.addItem ((int) ids.size(), inst.name);
    }
    if (! ids.empty())
        menu.addSeparator();
    menu.addItem (none, L"Sem instrumento");
    menu.addItem (create, L"Novo instrumento...");

    juce::Component::SafePointer<MainComponent> safe (this);
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&addTrackButton), [safe, ids = std::move (ids)] (int id)
    {
        if (safe == nullptr || id <= 0 || ! safe->transportIdle() || ! safe->ensureProject())
            return;
        if (id == create)
        {
            safe->showNewInstrument();
            return;
        }
        const auto instrumentId = id == none ? juce::String() : ids[(size_t) id - 1];
        const auto* inst = tl::findInstrument (safe->projectEditor.project(), instrumentId);
        const auto name = inst != nullptr ? inst->name : juce::String (L"Faixa");
        if (! safe->projectEditor.apply (L"Nova faixa", [&] (tl::Project& p)
                                         { return tl::addTrack (p, instrumentId, name).isNotEmpty(); }))
            safe->setStatus (L"Limite de " + juce::String (tl::maxTracks) + L" faixas: apague uma faixa para criar outra.", true);
    });
}

void MainComponent::newProject()
{
    if (! transportIdle() || job != nullptr)
    {
        setStatus (L"Pare a reprodução (e espere a importação) antes de trocar de projeto.", true);
        return;
    }
    const double sr = engine.getSampleRate();
    if (sr <= 0.0)
    {
        setStatus (L"O dispositivo de áudio não está aberto.", true);
        return;
    }

    const auto dir = recordingsDirectory();
    const auto base = L"Projeto " + juce::Time::getCurrentTime().formatted ("%Y-%m-%d");
    auto suggestion = dir.getChildFile (base);
    for (int n = 2; suggestion.exists(); ++n)
        suggestion = dir.getChildFile (base + " (" + juce::String (n) + ")");

    fileChooser = std::make_unique<juce::FileChooser> (L"Novo projeto (nome da pasta)", suggestion);
    juce::Component::SafePointer<MainComponent> safe (this);
    fileChooser->launchAsync (juce::FileBrowserComponent::saveMode, [safe, sr] (const juce::FileChooser& fc)
    {
        const auto folder = fc.getResult();
        if (safe == nullptr || folder == juce::File())
            return;
        juce::String error;
        if (! safe->project.create (folder, juce::roundToInt (sr), error))
        {
            safe->setStatus (error, true);
            return;
        }
        safe->rack.forgetLiveStates();
        safe->settings.set ("gravacao", "pasta", folder.getParentDirectory().getFullPathName());
        safe->projectOpened (folder, true);
        safe->looperProjectOpened (true);   // projeto novo: looper vazio
        safe->setStatus (L"Projeto criado: " + safe->project.name());
    });
}

void MainComponent::chooseProjectToOpen()
{
    fileChooser = std::make_unique<juce::FileChooser> (L"Abrir projeto (pasta ou projeto.json)", recordingsDirectory(),
                                                       "projeto.json");
    juce::Component::SafePointer<MainComponent> safe (this);
    fileChooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles
                                  | juce::FileBrowserComponent::canSelectDirectories,
                              [safe] (const juce::FileChooser& fc)
    {
        auto folder = fc.getResult();
        if (safe == nullptr || folder == juce::File())
            return;
        if (folder.existsAsFile())
            folder = folder.getParentDirectory();
        safe->openProject (folder);
    });
}

void MainComponent::chooseOldTake()
{
    fileChooser = std::make_unique<juce::FileChooser> (L"Pasta do take antigo", recordingsDirectory());
    juce::Component::SafePointer<MainComponent> safe (this);
    fileChooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
                              [safe] (const juce::FileChooser& fc)
    {
        const auto dir = fc.getResult();
        if (safe != nullptr && dir != juce::File())
            safe->importOldTake (dir);
    });
}

void MainComponent::importOldTake (const juce::File& takeFolder)
{
    if (job != nullptr)
    {
        setStatus (L"Aguarde: " + job->label.toLowerCase() + L" em andamento.", true);
        return;
    }
    if (! ensureProject())
        return;

    // A pasta do take é reservada aqui (o próximo take gravado não pega o mesmo número).
    const auto dest = project.nextTakeDir();
    dest.createDirectory();
    const int rate = projectEditor.project().sampleRate;
    struct Result { tl::ProjectSession::TakeFiles files; juce::String error; bool ok = false; };
    auto r = std::make_shared<Result>();

    startJob (L"Abrindo take antigo", [r, takeFolder, dest, rate] (Job& j)
    {
        r->ok = tl::ProjectSession::copyOldTake (takeFolder, dest, rate, r->files, r->error,
                                                 [&j] (float p) { return j.report (p); });
    },
    [this, r, dest]
    {
        if (! r->ok)
        {
            if (dest.isDirectory() && dest.getNumberOfChildFiles (juce::File::findFilesAndDirectories) == 0)
                dest.deleteFile();
            setStatus (r->error, true);
            return;
        }
        juce::String error;
        if (project.placeCopiedTake (r->files, error))
            setStatus (L"Take antigo aberto em " + dest.getFileName() + ".");
        else
            setStatus (error, true);
    });
}

void MainComponent::chooseAudioToImport()
{
    fileChooser = std::make_unique<juce::FileChooser> (L"Importar áudio", juce::File::getSpecialLocation (juce::File::userMusicDirectory),
                                                       "*.wav;*.aif;*.aiff;*.flac;*.ogg;*.mp3;*.mid;*.midi");
    juce::Component::SafePointer<MainComponent> safe (this);
    fileChooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles
                                  | juce::FileBrowserComponent::canSelectMultipleItems,
                              [safe] (const juce::FileChooser& fc)
    {
        juce::StringArray files;
        for (const auto& f : fc.getResults())
            files.add (f.getFullPathName());
        if (safe != nullptr && ! files.isEmpty())
            safe->importAudio (files);
    });
}

void MainComponent::importAudio (const juce::StringArray& paths)
{
    std::vector<juce::File> sources, midi;
    for (const auto& path : paths)
        if (juce::File f (path); f.existsAsFile() && f.hasFileExtension ("mid;midi"))
            midi.push_back (f);
        else if (f.hasFileExtension ("wav;aif;aiff;flac;ogg;mp3"))
            sources.push_back (f);
    if (! midi.empty() && ensureProject())
        importNotes (midi);
    if (sources.empty())
    {
        if (midi.empty())
            setStatus (L"Nenhum arquivo de áudio (WAV, AIFF, FLAC, Ogg ou MP3) ou .mid.", true);
        return;
    }
    if (job != nullptr)
    {
        setStatus (L"Aguarde: " + job->label.toLowerCase() + L" em andamento.", true);
        return;
    }
    if (! ensureProject())
        return;

    const auto audio = project.audioDir();
    const auto dest = audio.getChildFile ("importados");
    const int rate = projectEditor.project().sampleRate;
    const auto targetTrack = timeline->getSelectedTrackId();   // vazio: uma faixa importada nova por arquivo
    const auto start = engine.getPlayhead();
    auto results = std::make_shared<std::vector<tl::ImportResult>>();

    startJob (L"Importando áudio", [results, sources, dest, rate] (Job& j)
    {
        dest.createDirectory();
        const auto n = (float) sources.size();
        for (size_t i = 0; i < sources.size() && ! j.threadShouldExit(); ++i)
            results->push_back (tl::convertToProjectWav (sources[i], dest, rate, [&j, i, n] (float p)
            {
                return j.report (((float) i + p) / n);
            }));
    },
    [this, results, audio, targetTrack, start]
    {
        juce::StringArray errors;
        std::vector<tl::ImportResult> ok;
        for (const auto& r : *results)
            if (r.ok)
                ok.push_back (r);
            else
                errors.add (r.error);

        int dropped = 0;
        if (! ok.empty())
            projectEditor.apply (L"Importar áudio", [&] (tl::Project& p)
            {
                bool changed = false;
                auto pos = start;
                for (const auto& r : ok)
                {
                    auto trackId = targetTrack;
                    if (trackId.isEmpty() || tl::findTrack (p, trackId) == nullptr)
                    {
                        trackId = tl::addTrack (p, juce::String(), r.file.getFileNameWithoutExtension());
                        if (trackId.isEmpty())
                        {
                            ++dropped;   // 16 faixas
                            continue;
                        }
                    }
                    tl::Clip clip;
                    clip.id = tl::newId();
                    clip.file = r.file.getRelativePathFrom (audio).replaceCharacter ('\\', '/');
                    clip.start = pos;
                    clip.length = clip.fileLength = r.length;
                    changed = tl::placeClip (p, trackId, clip) || changed;
                    if (targetTrack.isNotEmpty())
                        pos += r.length;   // na mesma faixa: um depois do outro
                }
                return changed;
            });

        const int placed = (int) ok.size() - dropped;
        juce::String text;
        if (placed > 0)
            text << L"Importado" << (placed == 1 ? L": " : L"s: ") << placed << (placed == 1 ? L" arquivo." : L" arquivos.");
        if (dropped > 0)
            text << L" Limite de " << tl::maxTracks << L" faixas: " << dropped
                 << (dropped == 1 ? L" arquivo ficou fora" : L" arquivos ficaram fora") << L" (em audio/importados).";
        if (! errors.isEmpty())
            text << " " << errors.joinIntoString (" ");
        setStatus (text.trim(), dropped > 0 || ! errors.isEmpty());
    });
}

void MainComponent::showExportMenu()
{
    juce::PopupMenu menu;
    menu.addItem (1, L"Mixagem em WAV");
    menu.addItem (2, L"Mixagem em MP3 (320 kbps)");
    menu.addItem (3, L"Uma faixa por arquivo (WAV)");
    juce::Component::SafePointer<MainComponent> safe (this);
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&exportButton), [safe] (int id)
    {
        if (safe != nullptr && id > 0)
            safe->exportTimeline (id == 2 ? ExportKind::mp3 : id == 3 ? ExportKind::tracks : ExportKind::wav);
    });
}

void MainComponent::exportTimeline (ExportKind kind)
{
    if (! project.isOpen())
    {
        setStatus (L"Nenhum projeto aberto.", true);
        return;
    }
    const auto snapshot = projectEditor.project();
    const auto audio = project.audioDir();
    const auto out = project.folder().getChildFile (kind == ExportKind::tracks ? "faixas" : kind == ExportKind::mp3 ? "mixagem.mp3" : "mixagem.wav");
    const float master = dbToGain (masterDb);
    auto result = std::make_shared<mixexport::Result>();

    // Faixas de notas que soam: os instrumentos delas são emprestados e tocam para arquivos temporários.
    struct NotesTrack { int track; size_t lent; tl::EffectRenderJob job; };
    auto lent = std::make_shared<Lent>();
    auto noteTracks = std::make_shared<std::vector<NotesTrack>>();
    if (tl::hasMidiClips (snapshot))
    {
        if (! transportIdle())
        {
            setStatus (L"Pare a reprodução ou a gravação para exportar.", true);
            return;
        }
        if (job != nullptr)
        {
            setStatus (L"Aguarde: " + job->label.toLowerCase() + L" em andamento.", true);
            return;
        }
        const bool anySolo = std::any_of (snapshot.tracks.begin(), snapshot.tracks.end(), [] (const tl::Track& t) { return t.solo; });
        for (int i = 0; i < (int) snapshot.tracks.size(); ++i)
        {
            const auto& t = snapshot.tracks[(size_t) i];
            if (! tl::hasMidiClips (t) || t.mute || (anySolo && ! t.solo))
                continue;
            juce::String error = L"sem instrumento.";
            const auto owned = std::find_if (lent->begin(), lent->end(), [&] (const InstrumentRack::Borrowed& b) { return b.instrumentId == t.instrumentId; });
            size_t index = (size_t) (owned - lent->begin());
            if (owned == lent->end())
            {
                InstrumentRack::Borrowed b;
                rack.captureStateOf (projectEditor, t.instrumentId);
                if (t.instrumentId.isEmpty() || ! rack.borrow (t.instrumentId, true, b, error))
                {
                    giveBack (lent);
                    setStatus (L"As notas da faixa " + t.name + L" não podem ser exportadas: " + error, true);
                    return;
                }
                lent->push_back (std::move (b));
            }
            noteTracks->push_back ({ i, index, tl::notesRenderJob (snapshot, i) });
        }
    }

    startJob (kind == ExportKind::tracks ? L"Exportando as faixas" : L"Exportando a mixagem", [result, original = snapshot, audio, out, master, kind, lent, noteTracks] (Job& j)
    {
        auto snapshot = original;
        std::vector<std::unique_ptr<juce::TemporaryFile>> rendered;
        const float notesShare = noteTracks->empty() ? 0.0f : 0.5f;
        for (size_t n = 0; n < noteTracks->size(); ++n)
        {
            auto& one = (*noteTracks)[n];
            rendered.push_back (std::make_unique<juce::TemporaryFile> (".wav"));
            one.job.dest = rendered.back()->getFile();
            const auto r = tl::renderEffects (one.job, (*lent)[one.lent].chain(), [&] (float f)
            { return j.report (notesShare * ((float) n + f) / (float) noteTracks->size()); });
            if (! r.ok)
            {
                result->error = r.error;
                result->cancelled = r.cancelled;
                return;
            }
            tl::replaceNotesWithAudio (snapshot.tracks[(size_t) one.track], one.job.dest.getFullPathName(), one.job.timelineStart, r.length);
        }
        const auto report = [&j, notesShare] (float p) { return j.report (notesShare + (1.0f - notesShare) * p); };
        if (kind == ExportKind::tracks)
        {
            *result = tl::exportTracks (snapshot, audio, out, report);
            return;
        }
        if (kind == ExportKind::wav)
        {
            *result = tl::exportProject (snapshot, audio, out, master, report);
            return;
        }
        // MP3: mixa num WAV temporário e converte.
        const juce::TemporaryFile temp (".wav");
        *result = tl::exportProject (snapshot, audio, temp.getFile(), master, [&report] (float p) { return report (p * 0.6f); });
        if (! result->ok)
            return;
        juce::String error;
        result->ok = tl::encodeMp3 (temp.getFile(), out, error, [&report] (float p) { return report (0.6f + p * 0.4f); });
        result->error = error;
        result->cancelled = ! result->ok && error.isEmpty();
        result->file = out;
    },
    [this, result, kind, lent]
    {
        giveBack (lent);
        const auto& r = *result;
        if (r.ok)
        {
            juce::String text = (kind == ExportKind::tracks ? L"Faixas exportadas na pasta " : L"Mixagem exportada: ") + r.file.getFileName() + " ("
                              + juce::String (r.tracksUsed) + (r.tracksUsed == 1 ? " faixa, " : " faixas, ")
                              + juce::String (r.seconds, 1).replaceCharacter ('.', ',') + " s)";
            if (r.appliedGain < 1.0f)
                text << L" · abaixada "
                     << juce::String (juce::Decibels::gainToDecibels (r.appliedGain), 1).replaceCharacter ('.', ',')
                     << L" dB para não clipar";

            setStatus (text);
            juce::Logger::writeToLog ("mixagem exportada: " + r.file.getFullPathName());
            r.file.revealToUser();
        }
        else if (r.cancelled)
        {
            setStatus (L"Exportação cancelada.");
        }
        else
        {
            setStatus (r.error, true);
        }
    });
}

// ---------------------------------------------------------------------------
// Clipes de notas
// ---------------------------------------------------------------------------

void MainComponent::syncMidiPlan()
{
    const auto& p = projectEditor.project();
    std::vector<tl::Clip> clips;
    std::vector<int> channels;
    for (int i = 0; i < (int) p.tracks.size(); ++i)
        for (const auto& c : p.tracks[(size_t) i].clips)
            if (c.isMidi())
            {
                clips.push_back (c);
                channels.push_back (i * tl::maxInstruments + tl::trackInstrumentIndex (p, i));
            }
    const auto same = [] (const tl::Clip& a, const tl::Clip& b)
    { return a.notes == b.notes && a.start == b.start && a.offset == b.offset && a.length == b.length; };
    if (channels == sequencedChannels && std::equal (clips.begin(), clips.end(), sequencedClips.begin(), sequencedClips.end(), same))
        return;   // mexer num volume não solta as notas que estão soando
    sequencedClips = std::move (clips);
    sequencedChannels = std::move (channels);
    engine.setMidiPlan (tl::makeMidiPlan (p));
}

std::unique_ptr<NoteEditor> MainComponent::createNoteEditor (const juce::String& wanted)
{
    const auto& p = projectEditor.project();
    juce::String target;
    const tl::Instrument* inst = nullptr;
    for (const auto& t : p.tracks)
        for (const auto& c : t.clips)
            if (c.isMidi() && target.isEmpty() && (wanted.isEmpty() || c.id == wanted))
            {
                target = c.id;
                inst = tl::trackInstrument (p, t);
            }
    if (target.isEmpty())
        return nullptr;
    std::vector<std::pair<int, juce::String>> pieces;
    if (inst != nullptr && tl::isDrumInstrument (*inst))
    {
        const auto kit = rack.catalogFor (inst->plugin.path);   // getPieces() é referência: precisa do dono vivo
        for (const auto& piece : kit.getPieces())
            pieces.emplace_back (piece.note, piece.name);
    }
    auto view = std::make_unique<NoteEditor> (projectEditor, target, std::move (pieces));
    view->getPlayhead = [this] { return engine.getPlayhead(); };
    view->onAudition = [this, id = inst != nullptr ? inst->id : juce::String()] (int note, int velocity, bool on)
    {
        const auto& instruments = projectEditor.project().instruments;
        for (int c = 0; c < (int) instruments.size(); ++c)
            if (instruments[(size_t) c].id == id)
                engine.pushTargetedNote (c, note, velocity, on);
    };
    return view;
}

void MainComponent::openNoteEditor (const juce::String& clipId)
{
    const auto* clip = tl::findClip (projectEditor.project(), clipId);
    if (clip == nullptr || ! clip->isMidi())
        return;
    auto view = createNoteEditor (clipId);
    juce::Component::SafePointer<MainComponent> safe (this);
    const auto close = [safe]
    {
        juce::MessageManager::callAsync ([safe]   // fora do callback da própria janela
        {
            if (safe != nullptr)
                safe->noteWindow.reset();
        });
    };
    view->onClipGone = [safe, clipId, close]
    {
        // Só se a janela ainda é deste clipe quando a mensagem chegar.
        juce::MessageManager::callAsync ([safe, clipId]
        {
            if (safe == nullptr)
                return;
            const auto* c = tl::findClip (safe->projectEditor.project(), clipId);
            if (c == nullptr || ! c->isMidi())
                safe->noteWindow.reset();
        });
    };
    view->onOtherKey = [this] (const juce::KeyPress& key)
    {
        // Desfazer e os comandos do perfil (tocar, parar...); S e Delete são da timeline, não daqui.
        const bool history = key.getModifiers().isCommandDown() && juce::String ("ZYzy").containsChar ((juce::juce_wchar) key.getKeyCode());
        if (history)
            return timeline->handleShortcut (key);
        if (key == juce::KeyPress (juce::KeyPress::spaceKey))
        {
            togglePlay();
            return true;
        }
        for (const auto& b : profiles.current().keys)
            if (b.command != Command::none && b.key.isNotEmpty() && juce::KeyPress::createFromDescription (b.key) == key)
            {
                if (! profiles.current().globalCommandKeys)
                    runCommand (b.command);
                return true;
            }
        return false;
    };
    noteWindow.reset();
    noteWindow = std::make_unique<NoteEditorWindow> (std::move (view), L"Notas");
    noteWindow->onClose = close;
}

juce::File MainComponent::newAudioFile (const juce::String& stem) const
{
    const auto audio = project.audioDir();
    auto file = audio.getChildFile (stem + ".wav");
    for (int n = 2; file.exists(); ++n)
        file = audio.getChildFile (stem + " " + juce::String (n) + ".wav");
    return file;
}

void MainComponent::giveBack (const std::shared_ptr<Lent>& lent)
{
    for (auto& b : *lent)
        if (! b.items.empty())
            rack.giveBack (std::move (b));
    lent->clear();
}

void MainComponent::renderNotesToAudio (const juce::String& clipId)
{
    if (engine.getTransportState() != TransportState::idle)
    {
        setStatus (L"Pare a reprodução ou a gravação antes.", true);
        return;
    }
    if (job != nullptr)
    {
        setStatus (L"Aguarde: " + job->label.toLowerCase() + L" em andamento.", true);
        return;
    }
    const auto& p = projectEditor.project();
    for (int i = 0; i < (int) p.tracks.size(); ++i)
        for (const auto& c : p.tracks[(size_t) i].clips)
        {
            if (c.id != clipId || ! c.isMidi())
                continue;
            const auto* inst = tl::trackInstrument (p, p.tracks[(size_t) i]);
            if (inst == nullptr)
            {
                setStatus (L"A faixa está sem instrumento.", true);
                return;
            }
            const auto original = c;
            rack.captureStateOf (projectEditor, inst->id);
            juce::String error;
            auto lent = std::make_shared<Lent> (1);
            if (! rack.borrow (inst->id, true, lent->front(), error))
            {
                setStatus (error, true);
                return;
            }
            auto r = std::make_shared<tl::EffectRenderJob> (tl::notesRenderJob (p, i, original.id));
            r->dest = newAudioFile ("notas/" + juce::File::createLegalFileName (inst->name));
            const auto name = r->dest.getRelativePathFrom (project.audioDir()).replaceCharacter ('\\', '/');
            auto result = std::make_shared<tl::EffectRenderResult>();
            startJob (L"Transformando em áudio", [result, lent, r] (Job& j)
            {
                *result = tl::renderEffects (*r, lent->front().chain(), [&j] (float f) { return j.report (f); });
            },
            [this, result, lent, r, original, name]
            {
                giveBack (lent);
                if (! result->ok)
                {
                    setStatus (result->cancelled ? juce::String (L"Cancelado.") : result->error, ! result->cancelled);
                    return;
                }
                const bool changed = projectEditor.apply (L"Transformar em áudio", [&] (tl::Project& proj)
                {
                    auto* one = tl::findClip (proj, original.id);
                    if (one == nullptr || one->notes != original.notes || one->offset != original.offset || one->length != original.length)
                        return false;
                    one->notes = nullptr;
                    one->file = name;
                    one->offset = 0;
                    one->length = one->fileLength = result->length;
                    return true;
                });
                if (! changed)
                    r->dest.deleteFile();
                setStatus (changed ? L"O clipe virou áudio. Ctrl+Z volta as notas." : L"O clipe mudou durante o processamento: nada foi feito.", ! changed);
            });
            return;
        }
}

void MainComponent::importNotes (const std::vector<juce::File>& files)
{
    const auto start = engine.getPlayhead();
    const auto selected = timeline->getSelectedTrackId();
    int placed = 0, failed = 0;
    bool silent = false;
    projectEditor.apply (L"Importar notas", [&] (tl::Project& p)
    {
        for (const auto& file : files)
        {
            tl::MidiNotes notes;
            if (! tl::readMidiAsNotes (file, p.bpm, p.sampleRate, notes))
            {
                ++failed;
                continue;
            }
            // Na faixa selecionada, se ela toca notas; senão numa faixa nova com o primeiro instrumento MIDI.
            const auto isMidi = [] (const tl::Instrument* i) { return i != nullptr && i->input.kind == tl::InputKind::midi; };
            const auto* target = tl::findTrack (p, selected);
            juce::String trackId;
            if (target != nullptr && isMidi (tl::trackInstrument (p, *target)))
                trackId = selected;
            else
            {
                const auto inst = std::find_if (p.instruments.begin(), p.instruments.end(), [&] (const tl::Instrument& i) { return isMidi (&i); });
                silent = silent || inst == p.instruments.end();
                trackId = tl::addTrack (p, inst != p.instruments.end() ? inst->id : juce::String(), file.getFileNameWithoutExtension());
            }
            const auto length = tl::notesEnd (notes);
            if (trackId.isEmpty() || ! tl::placeClip (p, trackId, tl::makeMidiClip (tl::makeNotes (std::move (notes)), start, length)))
                ++failed;
            else
                ++placed;
        }
        return placed > 0;
    });
    juce::String text;
    if (placed > 0)
        text << L"Notas importadas: " << placed << (placed == 1 ? L" arquivo." : L" arquivos.");
    if (silent && placed > 0)
        text << L" Escolha um instrumento MIDI na faixa para ouvir.";
    if (failed > 0)
        text << L" " << failed << (failed == 1 ? L" arquivo .mid sem notas ou sem lugar." : L" arquivos .mid sem notas ou sem lugar.");
    setStatus (text.trim(), failed > 0 || silent);
}

void MainComponent::applyEffectsToClip (const juce::String& clipId, const juce::String& instrumentId)
{
    if (engine.getTransportState() != TransportState::idle)
    {
        setStatus (L"Pare a reprodução ou a gravação para aplicar efeitos.", true);
        return;
    }
    if (job != nullptr)
    {
        setStatus (L"Aguarde: " + job->label.toLowerCase() + L" em andamento.", true);
        return;
    }
    rack.captureStateOf (projectEditor, instrumentId);   // o que está nos knobs agora
    const auto& p = projectEditor.project();
    const auto* clip = tl::findClip (p, clipId);
    const auto* inst = tl::findInstrument (p, instrumentId);
    if (clip == nullptr || inst == nullptr || clip->missing)
        return;

    juce::String error;
    auto lent = std::make_shared<Lent> (1);
    if (! rack.borrow (instrumentId, false, lent->front(), error))
    {
        setStatus (error, true);
        return;
    }

    tl::EffectRenderJob r;
    r.source = project.audioDir().getChildFile (clip->file);
    const auto base = clip->file.upToLastOccurrenceOf (".", false, false).upToLastOccurrenceOf (" (efeitos", false, false);
    r.dest = newAudioFile ((base.isNotEmpty() ? base : clip->file.upToLastOccurrenceOf (".", false, false)) + " (efeitos)");
    const auto name = r.dest.getRelativePathFrom (project.audioDir()).replaceCharacter ('\\', '/');
    r.offset = clip->offset;
    r.length = clip->length;
    r.timelineStart = clip->start;
    r.bpm = p.bpm;
    r.beatsPerBar = p.beatsPerBar;
    // A cauda vai até 6 s ou até o próximo clipe da faixa.
    r.maxTail = 6 * (tl::SamplePos) p.sampleRate;
    const auto end = clip->start + clip->length;
    for (const auto& t : p.tracks)
        if (std::any_of (t.clips.begin(), t.clips.end(), [&] (const tl::Clip& c) { return c.id == clipId; }))
            for (const auto& c : t.clips)
                if (c.id != clipId && c.start >= end)
                    r.maxTail = juce::jmin (r.maxTail, c.start - end);

    auto result = std::make_shared<tl::EffectRenderResult>();
    const auto original = *clip;
    const auto instrumentName = inst->name;
    startJob (L"Aplicando efeitos", [result, lent, r] (Job& j)
    {
        *result = tl::renderEffects (r, lent->front().chain(), [&j] (float f) { return j.report (f); });
    },
    [this, result, lent, r, original, name, instrumentName]
    {
        giveBack (lent);
        if (! result->ok)
        {
            setStatus (result->cancelled ? juce::String (L"Efeitos cancelados.") : result->error, ! result->cancelled);
            return;
        }
        const bool changed = projectEditor.apply (L"Aplicar efeitos", [&] (tl::Project& proj)
        {
            auto* c = tl::findClip (proj, original.id);
            if (c == nullptr || c->file != original.file || c->offset != original.offset || c->length != original.length)
                return false;   // mudou enquanto processava
            c->file = name;
            c->offset = 0;
            c->length = c->fileLength = result->length;
            c->fadeOut = juce::jmin (c->fadeOut, c->length);
            return true;
        });
        if (! changed)
            r.dest.deleteFile();
        setStatus (changed ? L"Efeitos de " + instrumentName + L" aplicados ao clipe. Ctrl+Z volta o som original."
                           : juce::String (L"O clipe mudou durante o processamento: nada foi aplicado."), ! changed);
    });
}

bool MainComponent::startJob (const juce::String& label, std::function<void (Job&)> work, std::function<void()> finished)
{
    if (job != nullptr)
    {
        setStatus (L"Aguarde: " + job->label.toLowerCase() + L" em andamento.", true);
        return false;
    }
    job = std::make_unique<Job> (label, std::move (work), std::move (finished));
    setStatus (label + "...");
    updateTransportUi();
    return true;
}

void MainComponent::pollJob()
{
    if (job == nullptr)
        return;

    if (! job->done.load())
    {
        if (timerTicks % 5 == 0)
            setStatus (job->label + "... " + juce::String (juce::roundToInt (job->progress.load() * 100.0f)) + "%");
        return;
    }

    auto finished = std::move (job->finished);
    job.reset();
    if (finished)
        finished();
    updateTransportUi();
}

void MainComponent::showAbout()
{
    juce::StringArray lines;
    for (const auto& k : profiles.current().keys)
        if (k.command != Command::none && k.key.isNotEmpty())
            lines.add (k.key + "|" + commandLabel (k.command));
    showAboutWindow (lines, settings.getDataDirectory());
}

// ---------------------------------------------------------------------------
// Capturas de programa
// ---------------------------------------------------------------------------

void MainComponent::updateCaptureStatus()
{
    juce::StringArray lines, used, overflow;
    for (const auto& inst : projectEditor.project().instruments)
        if (const auto exe = inst.input.appExe.trim().toLowerCase();
            inst.input.kind == tl::InputKind::app && exe.isNotEmpty() && ! used.contains (exe))
        {
            used.add (exe);
            const bool hasSlot = preview ? used.size() <= maxAppSources : appCaptures.slotFor (exe) >= 0;
            if (! hasSlot)
                overflow.add (exe);   // os que passam do limite dividem uma linha só
            else
                lines.add (preview ? exe + L": prévia, sem captura" : appCaptures.statusFor (exe));
        }
    if (! overflow.isEmpty())
        lines.add (overflow.joinIntoString (", ") + L": sem captura (limite de " + juce::String (maxAppSources)
                   + L" programas)");
    bool problem = false;
    for (const auto& exe : used)
        problem = problem || ! appCaptures.isCapturing (exe);
    const auto text = lines.isEmpty() ? juce::String (L"Nenhum instrumento usa um programa como entrada.") : lines.joinIntoString ("\n");
    captureStatusLabel.setColour (juce::Label::textColourId, problem ? theme::warn : theme::text);
    if (text != captureStatusLabel.getText())
    {
        captureStatusLabel.setText (text, juce::dontSendNotification);
        timeline->refreshTrackCaptions();   // origem em vermelho quando a captura cai
    }
}

} // namespace bb
