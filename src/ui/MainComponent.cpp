#include "ui/MainComponent.h"
#include "ui/WindowChrome.h"
#include "ui/Icons.h"

#include "ui/AboutWindow.h"
#include "ui/LooperModel.h"
#include "timeline/AudioImporter.h"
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

    styleHeader (deviceHeader, L"Áudio");
    styleHeader (pluginHeader, "Plugin");
    deviceLabel.setFont (theme::mono (11.5f));   // status do dispositivo, à direita da barra do topo
    deviceLabel.setJustificationType (juce::Justification::centredRight);
    styleBody (latencyLabel);
    styleBody (perfLabel);
    perfLabel.setColour (juce::Label::textColourId, textDim);

    styleHeader (midiHeader, "Bateria (MIDI)");
    styleCaption (midiInputLabel, "Entrada");
    styleCaption (timingLabel, "Tempo das notas");
    styleCaption (profileLabel, "Perfil");
    styleCaption (trackLabel, "Faixa");
    styleBody (noTrackLabel);
    noTrackLabel.setText (L"Crie uma faixa de instrumento", juce::dontSendNotification);
    trackCombo.setTooltip (L"Faixa de instrumento que esta página edita (entrada MIDI, plugin, perfil e volume)");
    createTrackButton.getProperties().set ("icon", "plus");
    createTrackButton.setTooltip (L"Cria uma faixa de instrumento na timeline (sem MIDI e sem plugin)");


    lastNoteLabel.setFont (theme::font (26.0f, theme::Weight::semibold));
    lastNoteLabel.setText ("bata num pad", juce::dontSendNotification);
    lastNoteLabel.setColour (juce::Label::textColourId, textDim);
    styleBody (lastNoteDetail);
    styleCaption (lastOtherLabel, {});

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
    styleCaption (drumVolumeLabel, L"Volume");

    styleCaption (statusLabel, {});

    styleHeader (metronomeHeader, L"Metrônomo");
    styleCaption (signatureLabel, "Compasso");
    styleCaption (metronomeVolumeLabel, "Volume");
    exportButton.setTooltip (L"Junta as faixas da timeline em mixagem.wav na pasta do projeto (volume, mudo e solo das faixas)");
    aboutButton.getProperties().set ("variant", "ghost");

    timingCombo.addItem (L"Menor latência", 1 + (int) AudioEngine::MidiTiming::lowestLatency);
    timingCombo.addItem (L"Ritmo estável (+1 buffer)", 1 + (int) AudioEngine::MidiTiming::steady);


    for (auto* c : std::initializer_list<juce::Component*> {
             &titleLabel, &subtitleLabel, &openPluginButton, &choosePluginButton,
             &saveStateButton, &panicButton, &deviceHeader, &deviceLabel, &latencyLabel, &perfLabel, &pluginHeader,
             &midiHeader, &midiInputLabel, &midiCombo, &refreshMidiButton, &timingLabel, &timingCombo,
             &profileLabel, &profileCombo, &mappingButton,
             &trackLabel, &trackCombo, &noTrackLabel, &createTrackButton,
             &drumVolumeLabel, &drumVolumeSlider, &drumMeter,
             &lastNoteLabel, &lastNoteDetail, &lastOtherLabel,
             &statusLabel,
             &metronomeHeader, &tapButton,
             &signatureLabel, &signatureCombo, &metronomeVolumeLabel,
             &metronomeVolumeSlider, &exportButton, &aboutButton,
             &pageTitle, &pageInfo, &projectButton, &addTrackButton, &importButton })
        addAndMakeVisible (c);

    openPluginButton.getProperties().set ("variant", "primary");
    for (auto [button, icon] : { std::pair<juce::Button*, const char*> { &openPluginButton, "plug" },
                                 { &choosePluginButton, "layers" }, { &saveStateButton, "save" }, { &panicButton, "zap" },
                                 { &aboutButton, "info" }, { &exportButton, "download" }, { &projectButton, "folder" },
                                 { &addTrackButton, "plus" }, { &importButton, "upload" } })
        button->getProperties().set ("icon", icon);
    setupMixer();
    setupMetronome();

    // ---------- página Gravar: barra de ferramentas e timeline ----------
    theme::header (pageTitle, "Gravar");
    pageInfo.setFont (theme::font (12.0f));
    pageInfo.setColour (juce::Label::textColourId, theme::dim);
    exportButton.getProperties().set ("variant", "primary");
    projectButton.setTooltip (L"Novo, abrir, abrir take antigo, abrir a pasta do projeto");
    addTrackButton.setTooltip (L"Nova faixa: escolha a origem (o que ela grava)");
    importButton.setTooltip (L"Importar arquivos de áudio no cursor (ou solte os arquivos na timeline)");
    projectButton.onClick  = [this] { showProjectMenu(); };
    addTrackButton.onClick = [this] { showAddTrackMenu(); };
    importButton.onClick   = [this] { chooseAudioToImport(); };

    timeline = std::make_unique<TimelineView> (projectEditor, peakCache);
    addAndMakeVisible (*timeline);
    timeline->getPlayhead     = [this] { return engine.getPlayhead(); };
    timeline->onSeek          = [this] (tl::SamplePos pos) { seekTo (pos); };
    timeline->onFilesDropped  = [this] (const juce::StringArray& files) { importAudio (files); };
    timeline->describeSource  = [this] (int index, const tl::Source& s) { return describeSource (index, s); };
    timeline->chooseSource    = [this] (juce::Component& target, const juce::String& trackId, const tl::Source& current,
                                        std::function<void (const tl::Source&)> onChosen)
    {
        if (current.kind == tl::SourceKind::instrument)
            showInstrumentMenu (target, trackId, std::move (onChosen));
        else
            showSourceMenu (target, current, std::move (onChosen));
    };
    timeline->onGainPreview   = [this] (int index, double db)
    {
        if (juce::isPositiveAndBelow (index, tl::maxTracks))
            engine.setTrackGain (index, dbToGain (db));   // volume da faixa = reprodução dos clipes
    };
    timeline->onStatus        = [this] (const juce::String& text) { setStatus (text); };
    timeline->onArmChanged    = [this] (int)
    {
        if (recorder.getState() != Recorder::State::idle)
            setStatus (L"A faixa armada entra na próxima gravação.");
    };

    exportButton.onClick       = [this] { exportTimeline(); };
    aboutButton.onClick        = [this] { showAbout(); };
    openPluginButton.onClick   = [this] { rack.openWindow (editedInstrumentId()); };
    choosePluginButton.onClick = [this] { showPluginMenu(); };
    saveStateButton.onClick    = [this]
    {
        captureInstrumentStates();
        juce::String error;
        if (project.isOpen() && ! preview && ! project.saveNow (error))
            setStatus (L"Projeto não salvo: " + error, true);
        else
            setStatus ("Estado do plugin salvo no projeto.");
    };
    panicButton.onClick        = [this] { engine.panic(); setStatus ("Todas as notas paradas."); };
    refreshMidiButton.onClick  = [this] { refreshMidiDevices(); refreshProfileNames(); };
    createTrackButton.onClick  = [this] { createInstrumentTrack(); };
    trackCombo.onChange        = [this]
    {
        const int index = trackCombo.getSelectedId() - 1;
        if (juce::isPositiveAndBelow (index, trackSelectorIds.size()))
            selectEditedTrack (trackSelectorIds[index]);
    };
    mappingButton.onClick      = [this] { toggleMappingWindow(); };

    // Perfil da faixa editada (fora do desfazer, como o tempo). "Nenhum" = notas como chegam.
    profileCombo.onChange = [this]
    {
        const auto* track = editedTrack();
        if (profileCombo.getSelectedId() == missingProfileId)
            return;
        if (tempoLocked())   // o perfil muda o MIDI gravado: travado enquanto grava
        {
            refreshProfileCombo();
            return;
        }
        const bool none = profileCombo.getSelectedId() == noProfileId;
        const auto name = none ? juce::String() : profileCombo.getText();
        if (track != nullptr)
            projectEditor.setInstrumentProfile (track->instrumentId, name);
        if (name.isNotEmpty() && name != profiles.current().name)
            profiles.select (name);
        refreshProfileCombo();
    };

    // Entrada da faixa editada: dispositivo, teclado do PC e pads ou nenhuma (só muda se o usuário escolher).
    midiCombo.onChange = [this]
    {
        const auto* track = editedTrack();
        const int id = midiCombo.getSelectedId();
        if (track == nullptr || id == midiMissingId || id == 0)
            return;
        const auto trackId = track->id;
        if (id == midiPcId)
            setTrackMidiInput (trackId, "pc", {});
        else if (id == midiNoneId)
            setTrackMidiInput (trackId, {}, {});
        else if (juce::isPositiveAndBelow (id - 1, midiDevices.size()))
            setTrackMidiInput (trackId, midiDevices[id - 1].identifier, midiDevices[id - 1].name);
    };

    timingCombo.onChange = [this]
    {
        const int mode = timingCombo.getSelectedId() - 1;
        engine.setMidiTiming ((AudioEngine::MidiTiming) juce::jlimit (0, 1, mode));
        settings.set ("midi", "tempo", mode == 1 ? "estavel" : "rapido");
        settings.save();
        updateDeviceStatus();
    };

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

    mode = modeFromId (settings.get ("ui", "modo").toString());   // indisponível ou desconhecido: Bateria
    editedTrackId = settings.get ("bateria", "faixa").toString();
    rail.setActiveMode (mode);

    engine.setMidiTiming (settings.get ("midi", "tempo", "rapido").toString() == "estavel"
                              ? AudioEngine::MidiTiming::steady : AudioEngine::MidiTiming::lowestLatency);
    timingCombo.setSelectedId (1 + (int) engine.getMidiTiming(), juce::dontSendNotification);

    engine.setOutputPair ((int) settings.get ("saida", "par", 0));
    loadMixerSettings();
    loadMetronomeSettings();

    // Tela Tocar (lê as configurações tocar.*, por isso depois do settings.load()).
    PlayContext playContext { engine, rack, projectEditor, settings, *this,
                              [this] { createPlayTrack(); },
                              [this] (int mainSlot, int padSlot)
                              {
                                  // som, kit e knobs do instrumento vão para o projeto (só os slots da tela Tocar)
                                  const auto mainId = instrumentIdOf (mainSlot), padId = instrumentIdOf (padSlot);
                                  rack.captureStateOf (projectEditor, mainId);
                                  if (padId != mainId)
                                      rack.captureStateOf (projectEditor, padId);
                                  project.scheduleSave();
                                  timeline->markDirty();   // legenda da faixa mostra o som
                              },
                              [this] (const juce::String& text, bool isError) { setStatus (text, isError); },
                              [this] { return metronomeOn; },
                              [this] (const tl::Track& t) { return midiRouter.indexFor (tl::trackSource (projectEditor.project(), t).midiInput); } };
    playPage = std::make_unique<PlayPage> (std::move (playContext));
    addChildComponent (*playPage);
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
    updatePluginControls();
    if (preview)
        setStatus (L"Prévia: áudio, MIDI e plugin não abertos.");
    else if (rack.isLoading())
        setStatus (L"Carregando instrumento " + rack.loadingName() + "...");
    else if (const auto* t = editedTrack(); t != nullptr && tl::trackPluginPath (projectEditor.project(), *t).isEmpty())
        setStatus (L"Nenhum plugin na faixa de instrumento: clique em Trocar plugin e escolha um VST3.");
    else if (editedTrack() == nullptr && project.isOpen())
        setStatus (L"Nenhuma faixa de instrumento: crie uma na página Bateria ou em Gravar › Faixa › Instrumento.");

    updateDeviceStatus();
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
        const int width = 680, bottomHeight = 224;   // seção de baixo: 24 + colunas + 16

        Panel (juce::AudioDeviceManager& dm, MainComponent& o)
            : owner (o), selector (dm, 0, 8, 2, 8, false, false, false, false)
        {
            addAndMakeVisible (selector);
            for (auto* c : std::initializer_list<juce::Component*> {
                     &o.outputPairLabel, &o.outputCombo, &o.compensationLabel, &o.compensationSlider, &o.compensationInfo,
                     &o.captureHeader, &o.captureStatusLabel, &o.captureTipLabel })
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
        perfLabel.setText (L"Escolha a interface na engrenagem (Configurações de áudio), no canto inferior esquerdo.",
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

void MainComponent::setTrackMidiInput (const juce::String& trackId, const juce::String& identifier, const juce::String& name)
{
    if (! transportIdle())   // o menu pode ter sido aberto antes de tocar
    {
        setStatus (L"Pare a reprodução ou a gravação para trocar a entrada MIDI.", true);
        updateMidiCombo();
        return;
    }
    const bool changed = projectEditor.apply (L"Entrada MIDI", [&] (tl::Project& p)
    {
        const auto* t = tl::findTrack (p, trackId);
        auto* inst = t != nullptr ? tl::trackInstrument (p, *t) : nullptr;
        if (inst == nullptr || inst->input.kind != tl::InputKind::midi || inst->input.midiInput == identifier)
            return false;
        inst->input.midiInput = identifier;
        inst->input.midiInputName = name;
        return true;
    });
    if (! changed)
        return;
    projectEditor.dispatchPendingMessages();   // abre a entrada agora (applyInstrumentRouting)

    if (identifier.isEmpty())
        setStatus (L"Faixa sem entrada MIDI.");
    else if (identifier == "pc")
        setStatus (L"A faixa escuta o teclado do PC e os pads da tela.");
    else if (preview || midiRouter.isOpen (identifier))
        setStatus ("MIDI: " + name + " aberto.");
    else
        setStatus (L"Não foi possível abrir a entrada MIDI " + name + L" (outro programa usando?)", true);
}

void MainComponent::updateMidiCombo()
{
    const auto* track = editedTrack();
    const auto wanted = track != nullptr ? tl::trackSource (projectEditor.project(), *track).midiInput : juce::String();

    midiCombo.clear (juce::dontSendNotification);
    int selected = 0;
    for (int i = 0; i < midiDevices.size(); ++i)
    {
        midiCombo.addItem (midiDevices[i].name, i + 1);
        if (wanted.isNotEmpty() && midiDevices[i].identifier == wanted)
            selected = i + 1;
    }
    if (wanted.isNotEmpty() && wanted != "pc" && selected == 0)   // dispositivo da faixa desligado
    {
        const auto shown = tl::trackSource (projectEditor.project(), *track).midiInputName;
        midiCombo.addItem ((shown.isNotEmpty() ? shown : wanted)
                               + L" (desconectado)", midiMissingId);
        selected = midiMissingId;
    }
    if (midiCombo.getNumItems() > 0)
        midiCombo.addSeparator();
    midiCombo.addItem (L"Teclado do PC e pads", midiPcId);
    midiCombo.addItem (L"Nenhuma", midiNoneId);
    if (wanted == "pc")
        selected = midiPcId;
    else if (wanted.isEmpty())
        selected = midiNoneId;

    midiCombo.setSelectedId (track != nullptr ? selected : 0, juce::dontSendNotification);
    midiCombo.setTextWhenNothingSelected (track != nullptr ? juce::String() : juce::String (L"Sem faixa de instrumento"));
    if (selected == midiMissingId)
        midiCombo.setColour (juce::ComboBox::textColourId, errorColour);
    else
        midiCombo.removeColour (juce::ComboBox::textColourId);
    applyBateriaLocks();
}

// Entrada MIDI e plugin da faixa editada: só com faixa e com o transporte parado (como a origem no cabeçalho).
// Perfil e mapeamento (mudam o MIDI gravado): travados enquanto grava.
void MainComponent::applyBateriaLocks()
{
    const bool idle = transportIdle();
    midiCombo.setEnabled (editedTrack() != nullptr && idle);
    profileCombo.setEnabled (editedTrack() != nullptr && ! tempoLocked());
    if (mappingWindow != nullptr)
        mappingWindow->setEditLocked (tempoLocked());
    choosePluginButton.setEnabled (editedSlot() >= 0 && idle);
    choosePluginButton.setTooltip (idle ? juce::String (L"Escolher outro instrumento VST3 (os instalados aparecem na lista)")
                                        : juce::String (L"Pare a reprodução ou a gravação para trocar o plugin"));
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
            lastNoteLabel.setText (describeDrumNote (m.getNoteNumber()), juce::dontSendNotification);
            // "→ peça" só para o que chega pela entrada da faixa editada e com o perfil dela (existente).
            const auto* track = editedTrack();
            const auto profile = track != nullptr ? tl::trackProfile (projectEditor.project(), *track) : juce::String();
            const bool mappedHere = track != nullptr && profile.isNotEmpty() && profileNames.contains (profile)
                                 && (int) e.device == midiRouter.indexFor (tl::trackSource (projectEditor.project(), *track).midiInput);
            juce::String mapped;
            if (mappedHere)
                mapped = (e.mapped >= 0 ? L"→ " + editedPluginName() + ": " + catalog.nameFor (e.mapped) + " (" + juce::String (e.mapped) + ")"
                                        : juce::String (L"→ ignorado pelo perfil")) + L"  ·  ";
            lastNoteDetail.setText (mapped + L"força " + juce::String (m.getVelocity())
                                        + L" · canal " + juce::String (m.getChannel()),
                                    juce::dontSendNotification);
            noteFlash = 1.0f;
        }
        else if (m.isController())
        {
            // Ex.: CC4 = abertura do chimbal (pedal) na Nexus.
            lastOtherLabel.setText ("CC" + juce::String (m.getControllerNumber()) + " = "
                                        + juce::String (m.getControllerValue())
                                        + "  (canal " + juce::String (m.getChannel()) + ")",
                                    juce::dontSendNotification);
        }
        else if (m.isAftertouch() || m.isChannelPressure())
        {
            lastOtherLabel.setText ("Abafamento (aftertouch) nota " + juce::String (m.getNoteNumber()),
                                    juce::dontSendNotification);
        }
    }

    noteFlash = juce::jmax (0.0f, noteFlash - 0.06f);
    lastNoteLabel.setColour (juce::Label::textColourId,
                             textDim.interpolatedWith (accent, noteFlash).withAlpha (1.0f));
}

// ---------------------------------------------------------------------------
// Plugin
// ---------------------------------------------------------------------------

void MainComponent::changeInstrument (const juce::String& id, const juce::String& path)
{
    if (! transportIdle())
    {
        setStatus (L"Pare a reprodução ou a gravação para trocar o plugin.", true);
        return;
    }
    if (tl::findTrack (projectEditor.project(), id) == nullptr)
    {
        setStatus (L"Crie uma faixa de instrumento para escolher o plugin.", true);
        return;
    }

    // O estado do plugin atual entra no instantâneo: desfazer a troca volta o plugin com o kit que ele tinha.
    captureInstrumentStates();
    projectEditor.apply (L"Trocar instrumento", [id, path] (tl::Project& p)
    {
        const auto* t = tl::findTrack (p, id);
        auto* inst = t != nullptr ? tl::trackInstrument (p, *t) : nullptr;
        if (inst == nullptr || inst->plugin.path == path)
            return false;
        inst->plugin.path = path;
        inst->plugin.stateBase64 = {};
        return true;
    });
}

juce::String MainComponent::currentSonsPreset (int slot) const
{
    const auto* sons = dynamic_cast<inst::SonsInstrument*> (engine.getInstrumentPlugin (channelOf (slot)));
    return sons != nullptr ? sons->getPresetId() : juce::String();
}

juce::PopupMenu MainComponent::sonsPresetMenu (int slot, const juce::String& currentPath) const
{
    const auto current = currentPath == builtin::sons ? currentSonsPreset (slot) : juce::String();
    juce::PopupMenu menu;
    juce::PopupMenu category;
    juce::String categoryName;
    const auto& all = inst::presets();
    for (int i = 0; i < (int) all.size(); ++i)
    {
        const auto& p = all[(size_t) i];
        if (p.category != categoryName)
        {
            if (categoryName.isNotEmpty())
                menu.addSubMenu (categoryName, category);
            category = {};
            categoryName = p.category;
        }
        category.addItem (sonsPresetBaseId + i, p.name, true, p.id == current);
    }
    if (categoryName.isNotEmpty())
        menu.addSubMenu (categoryName, category);
    return menu;
}

void MainComponent::chooseSonsPreset (const juce::String& id, const juce::String& presetId)
{
    if (! transportIdle())
    {
        setStatus (L"Pare a reprodução ou a gravação para trocar o plugin.", true);
        return;
    }
    const auto& p = projectEditor.project();
    const auto* track = tl::findTrack (p, id);
    if (track == nullptr || inst::findPreset (presetId) == nullptr)
        return;
    const int channel = channelOf ((int) (track - p.tracks.data()));
    const auto instrumentId = track->instrumentId;
    const auto name = inst::findPreset (presetId)->name;

    if (tl::trackPluginPath (projectEditor.project(), *track) == builtin::sons)
    {
        if (auto* sons = dynamic_cast<inst::SonsInstrument*> (engine.getInstrumentPlugin (channel)))
        {
            // Como os knobs: estado do instrumento, sem desfazer.
            sons->setPreset (presetId);
            rack.captureStateOf (projectEditor, instrumentId);
        }
        else
        {
            // Ainda carregando (ou falhou): o som vai para o estado que será aplicado ao abrir.
            const auto state = inst::SonsInstrument::presetStateBase64 (presetId);
            rack.forgetLiveState (instrumentId, builtin::sons);
            rack.setPendingState (instrumentId, state);
            projectEditor.setPluginState (instrumentId, -1, state);
        }
        project.scheduleSave();
        setStatus (track->name + L": " + name);
    }
    else
    {
        captureInstrumentStates();   // desfazer volta o plugin anterior com o estado dele
        rack.forgetLiveState (instrumentId, builtin::sons);   // o som escolhido vence o Sons ao vivo guardado do instrumento
        const auto state = inst::SonsInstrument::presetStateBase64 (presetId);
        projectEditor.apply (L"Trocar instrumento", [id, state] (tl::Project& pr)
        {
            const auto* t = tl::findTrack (pr, id);
            auto* inst = t != nullptr ? tl::trackInstrument (pr, *t) : nullptr;
            if (inst == nullptr)
                return false;
            inst->plugin.path = builtin::sons;
            inst->plugin.stateBase64 = state;
            return true;
        });
    }
    if (playPage != nullptr)
        playPage->refresh();
    timeline->markDirty();
}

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

    updatePluginControls();
    timeline->refreshTrackCaptions();
    updateDeviceStatus();
}

void MainComponent::updatePluginControls()
{
    const int slot = editedSlot();
    const bool loaded = rack.isLoaded (instrumentIdOf (slot));
    openPluginButton.setButtonText (loaded ? "Abrir " + rack.pluginName (instrumentIdOf (slot)) : juce::String ("Abrir plugin"));
    openPluginButton.setEnabled (loaded);
    saveStateButton.setEnabled (loaded);
    drumVolumeSlider.setEnabled (slot >= 0);
    applyBateriaLocks();
}

void MainComponent::updateCatalog (bool force)
{
    const auto* track = editedTrack();
    auto next = rack.catalogFor (track != nullptr ? tl::trackPluginPath (projectEditor.project(), *track) : juce::String());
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

void MainComponent::showPluginMenu()
{
    if (! transportIdle())
    {
        setStatus (L"Pare a reprodução ou a gravação para trocar o plugin.", true);
        return;
    }
    const auto extras = extraPluginFolders();
    const auto installed = PluginHost::findInstalledVst3 (extras);
    const auto* track = editedTrack();
    if (track == nullptr)
        return;
    const auto trackId = track->id;
    const auto currentPath = tl::trackPluginPath (projectEditor.project(), *track);
    const auto current = currentPath.isNotEmpty() && ! isBuiltinPath (currentPath) ? juce::File (currentPath) : juce::File();
    constexpr int otherFileId = 100000;
    constexpr int addFolderId = 100001;
    constexpr int removeFolderBase = 200000;
    constexpr int sonsId = 99001;
    constexpr int bateriaId = 99002;

    juce::PopupMenu menu;
    menu.addSubMenu (builtinDisplayName (builtin::sons), sonsPresetMenu (editedSlot(), currentPath), true, nullptr,
                     currentPath == builtin::sons);
    menu.addItem (bateriaId, builtinDisplayName (builtin::bateria), true, currentPath == builtin::bateria);
    menu.addSeparator();
    menu.addSectionHeader ("Plugins VST3 instalados");
    for (int i = 0; i < juce::jmin (installed.size(), sonsPresetBaseId - 1); ++i)
        menu.addItem (i + 1, installed[i].getFileNameWithoutExtension(), true, installed[i] == current);
    if (installed.isEmpty())
        menu.addItem (-1, L"Nenhum .vst3 nas pastas de VST3", false, false);
    menu.addSeparator();
    menu.addItem (otherFileId, "Outro arquivo...");
    menu.addItem (addFolderId, L"Adicionar pasta de VST3...");
    if (! extras.isEmpty())
    {
        juce::PopupMenu remove;
        for (int i = 0; i < extras.size(); ++i)
            remove.addItem (removeFolderBase + i, extras[i]);
        menu.addSubMenu (L"Remover pasta", remove);
    }

    juce::Component::SafePointer<MainComponent> safe (this);
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&choosePluginButton),
                        [safe, installed, extras, current, currentPath, trackId] (int result)
    {
        if (safe == nullptr || result == 0)
            return;
        if (juce::isPositiveAndBelow (result - sonsPresetBaseId, (int) inst::presets().size()))
        {
            safe->chooseSonsPreset (trackId, inst::presets()[(size_t) (result - sonsPresetBaseId)].id);
            return;
        }
        if (result == sonsId || result == bateriaId)
        {
            const juce::String path = result == sonsId ? builtin::sons : builtin::bateria;
            if (path != currentPath)
                safe->changeInstrument (trackId, path);
            return;
        }
        if (result == otherFileId)
        {
            safe->choosePluginFile (trackId);
            return;
        }
        if (result == addFolderId)
        {
            safe->addPluginFolder();
            return;
        }
        if (juce::isPositiveAndBelow (result - removeFolderBase, extras.size()))
        {
            auto folders = extras;
            const auto removed = folders[result - removeFolderBase];
            folders.remove (result - removeFolderBase);
            safe->setExtraPluginFolders (folders);
            safe->setStatus (L"Pasta removida da lista: " + removed);
            return;
        }
        if (! juce::isPositiveAndNotGreaterThan (result, installed.size()) || installed[result - 1] == current)
            return;

        safe->changeInstrument (trackId, installed[result - 1].getFullPathName());   // o rack carrega na próxima volta do laço
    });
}

void MainComponent::choosePluginFile (const juce::String& trackId)
{
    if (! transportIdle())
    {
        setStatus (L"Pare a reprodução ou a gravação para trocar o plugin.", true);
        return;
    }
    fileChooser = std::make_unique<juce::FileChooser> ("Escolha um plugin VST3",
                                                       PluginHost::defaultDrumPluginFile().getParentDirectory(),
                                                       "*.vst3");

    // .vst3 é uma pasta (bundle): permite escolher pasta ou arquivo.
    const auto chooserFlags = juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles
                            | juce::FileBrowserComponent::canSelectDirectories;

    juce::Component::SafePointer<MainComponent> safe (this);
    fileChooser->launchAsync (chooserFlags, [safe, trackId] (const juce::FileChooser& fc)
    {
        const auto file = fc.getResult();
        if (safe != nullptr && file != juce::File())
            safe->changeInstrument (trackId, file.getFullPathName());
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
        // Medidor do volume da página Bateria: o instrumento da faixa editada (depois dos efeitos, antes do volume).
        const float peak = engine.takeInstrumentPeak (editedChannel());
        drumMeter.setPeak (peak);
        drumMeter.setClipped (peak >= 1.0f);
    }
    timeline->tick();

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

    // Painéis da família atrás de cada seção, na largura da coluna.
    const auto drawPanel = [&] (juce::Label& first, juce::Component& last, juce::Rectangle<int> column, const char* icon)
    {
        auto r = first.getBounds().getUnion (last.getBounds()).expanded (14, 12).toFloat();
        r.setLeft ((float) column.getX() - 14.0f);
        r.setRight ((float) column.getRight() + 14.0f);
        theme::drawPanel (g, r);
        paintPanelHead (g, first, icon, r);
    };

    // O último painel de cada coluna desce até o fim da área da página: as colunas terminam alinhadas.
    const auto drawLastPanel = [&] (juce::Label& first, juce::Rectangle<int> column, const char* icon)
    {
        auto r = juce::Rectangle<int>::leftTopRightBottom (column.getX(), first.getY(), column.getRight(), topArea.getBottom())
                     .expanded (14, 12).toFloat();
        theme::drawPanel (g, r);
        paintPanelHead (g, first, icon, r);
    };

    if (mode == Mode::bateria)
    {
        drawPanel (deviceHeader, perfLabel, leftColumn, "speaker");
        drawLastPanel (midiHeader, leftColumn, "drum");
        drawPanel (pluginHeader, drumVolumeSlider, rightColumn, "plug");
        drawLastPanel (metronomeHeader, rightColumn, "metronome");
    }
    else if (mode == Mode::gravar)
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
    layoutBateriaPage (area);
    layoutGravarPage (gravarArea);
    if (playPage != nullptr)
        playPage->setBounds (area);
    if (looperPage != nullptr)
        looperPage->setBounds (area);
    if (practicePage != nullptr)
        practicePage->setBounds (area);
}

void MainComponent::layoutBateriaPage (juce::Rectangle<int> page)
{
    // rodapé da página: Sobre
    aboutButton.setBounds (page.removeFromBottom (28).removeFromLeft (buttonWidth (aboutButton)));
    page.removeFromBottom (24);

    // seletor "Faixa" (ou o aviso sem faixa de instrumento) acima das colunas
    {
        auto row = page.removeFromTop (30);
        trackLabel.setBounds (row.removeFromLeft (110));
        trackCombo.setBounds (row.removeFromLeft (juce::jmin (320, row.getWidth())));
        auto hint = juce::Rectangle<int> (trackLabel.getX(), row.getY(), page.getWidth(), row.getHeight());
        const int labelW = juce::roundToInt (juce::GlyphArrangement::getStringWidth (noTrackLabel.getFont(), noTrackLabel.getText())) + 12;
        noTrackLabel.setBounds (hint.removeFromLeft (labelW));
        hint.removeFromLeft (8);
        createTrackButton.setBounds (hint.removeFromLeft (juce::jmin (hint.getWidth(), buttonWidth (createTrackButton))));
    }
    page.removeFromTop (34);
    topArea = page;

    const int gap = 40;
    const int colW = (page.getWidth() - gap) / 2;
    leftColumn = page.removeFromLeft (colW);
    page.removeFromLeft (gap);
    rightColumn = page;

    // ================= coluna esquerda: áudio + MIDI =================
    auto col = leftColumn;

    deviceHeader.setBounds (col.removeFromTop (18));
    col.removeFromTop (headGap);
    latencyLabel.setBounds (col.removeFromTop (22));
    perfLabel.setBounds (col.removeFromTop (20));
    col.removeFromTop (34);

    midiHeader.setBounds (col.removeFromTop (18));
    col.removeFromTop (headGap);
    {
        auto row = col.removeFromTop (28);
        midiInputLabel.setBounds (row.removeFromLeft (110));
        refreshMidiButton.setBounds (row.removeFromRight (90));
        row.removeFromRight (8);
        midiCombo.setBounds (row);
    }
    col.removeFromTop (6);
    {
        auto row = col.removeFromTop (28);
        timingLabel.setBounds (row.removeFromLeft (110));
        timingCombo.setBounds (row.removeFromLeft (juce::jmin (230, row.getWidth())));
    }
    col.removeFromTop (6);
    {
        auto row = col.removeFromTop (28);
        profileLabel.setBounds (row.removeFromLeft (110));
        mappingButton.setBounds (row.removeFromRight (130));
        row.removeFromRight (8);
        profileCombo.setBounds (row);
    }
    col.removeFromTop (8);
    lastNoteLabel.setBounds (col.removeFromTop (36));
    lastNoteDetail.setBounds (col.removeFromTop (20));
    lastOtherLabel.setBounds (col.removeFromTop (18));

    // ================= coluna direita: plugin (com o volume da bateria) + metrônomo =================
    col = rightColumn;

    pluginHeader.setBounds (col.removeFromTop (18));
    col.removeFromTop (headGap);
    for (auto [first, second] : { std::pair<juce::TextButton*, juce::TextButton*> { &openPluginButton, &choosePluginButton },
                                  { &saveStateButton, &panicButton } })
    {
        auto row = col.removeFromTop (30);
        first->setBounds (row.removeFromLeft (juce::jmin (row.getWidth(), buttonWidth (*first))));
        row.removeFromLeft (6);
        second->setBounds (row.removeFromLeft (juce::jmin (row.getWidth(), buttonWidth (*second))));
        col.removeFromTop (6);
    }
    col.removeFromTop (4);
    {
        auto row = col.removeFromTop (28);
        drumVolumeLabel.setBounds (row.removeFromLeft (110));
        const auto meterArea = row.removeFromRight (juce::jmin (120, row.getWidth() / 3));
        drumMeter.setBounds (meterArea.withSizeKeepingCentre (meterArea.getWidth(), 6));
        row.removeFromRight (12);
        drumVolumeSlider.setBounds (row);
    }
    col.removeFromTop (34);

    metronomeHeader.setBounds (col.removeFromTop (18));
    col.removeFromTop (headGap);
    {
        auto row = col.removeFromTop (28);
        signatureLabel.setBounds (row.removeFromLeft (110));
        signatureCombo.setBounds (row.removeFromLeft (80));
        row.removeFromLeft (8);
        tapButton.setBounds (row.removeFromLeft (juce::jmin (64, row.getWidth())));
    }
    col.removeFromTop (6);
    {
        auto row = col.removeFromTop (28);
        metronomeVolumeLabel.setBounds (row.removeFromLeft (110));
        metronomeVolumeSlider.setBounds (row);
    }

    // o ícone do .panel-head ocupa 16px + 8px à esquerda do título
    for (auto* h : { &deviceHeader, &midiHeader, &pluginHeader, &metronomeHeader })
        h->setBounds (h->getBounds().withTrimmedLeft (24));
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
    if (m == Mode::bateria)
        return { &deviceHeader, &latencyLabel, &perfLabel,
                 &midiHeader, &midiInputLabel, &midiCombo, &refreshMidiButton, &timingLabel, &timingCombo,
                 &profileLabel, &profileCombo, &mappingButton, &lastNoteLabel, &lastNoteDetail, &lastOtherLabel,
                 &pluginHeader, &openPluginButton, &choosePluginButton, &saveStateButton, &panicButton,
                 &drumVolumeLabel, &drumVolumeSlider, &drumMeter,
                 &trackLabel, &trackCombo, &noTrackLabel, &createTrackButton,
                 &metronomeHeader, &signatureLabel, &signatureCombo, &tapButton, &metronomeVolumeLabel,
                 &metronomeVolumeSlider, &aboutButton };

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
    refreshTrackSelector();   // seletor ou aviso sem faixa de instrumento
}

// Só interface: visibilidade, layout e a configuração ui.modo. Nunca toca no motor, no gravador ou no dispositivo.
void MainComponent::setMode (Mode m)
{
    if (! modeIsAvailable (m))
        return;

    if (mode == Mode::looper && m != Mode::looper)
        looperSession.cancelTrim();   // aparar não sobrevive à saída da tela
    mode = m;
    releaseHeldKeys();   // teclas do perfil seguradas (a tela Tocar tem o próprio mapa de teclas)
    settings.set ("ui", "modo", modeId (m));
    settings.save();
    rail.setActiveMode (m);
    if (m == Mode::bateria)
        refreshProfileNames();   // perfis podem ter mudado fora (outra instância, arquivos copiados)
    applyModeVisibility();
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
    // Volume, mudo, solo e "ouvir" das fontes moram nas faixas da timeline; o volume da página Bateria é o da
    // faixa editada. Aqui também o master (barra de transporte) e o ajuste fino das entradas (Configurações).
    drumVolumeSlider.setSliderStyle (juce::Slider::LinearHorizontal);
    drumVolumeSlider.setRange (-60.0, 6.0, 0.1);
    drumVolumeSlider.setSkewFactorFromMidPoint (-12.0);
    drumVolumeSlider.setTextBoxStyle (juce::Slider::TextBoxRight, false, 70, 22);
    drumVolumeSlider.setTextValueSuffix (" dB");
    drumVolumeSlider.setDoubleClickReturnValue (true, 0.0);
    drumVolumeSlider.setTooltip (L"Volume do instrumento (som ao vivo; a gravação é antes do volume)");
    // Provisório até a tela Instrumentos: volume do instrumento da faixa editada.
    // Arrastar só mexe no motor; soltar (ou digitar/duplo clique) muda o instrumento, com desfazer.
    const auto commitInstrumentGain = [this]
    {
        const auto* inst = editedInstrument();
        if (inst == nullptr)
            return;
        const auto id = inst->id;
        const auto db = (float) drumVolumeSlider.getValue();
        projectEditor.apply (L"Volume do instrumento", [&] (tl::Project& p)
        {
            auto* i = tl::findInstrument (p, id);
            if (i == nullptr || std::abs (i->gainDb - db) < 0.01f)
                return false;
            i->gainDb = db;
            return true;
        });
    };
    drumVolumeSlider.onValueChange = [this, commitInstrumentGain]
    {
        engine.setInstrumentGain (editedChannel(), dbToGain (drumVolumeSlider.getValue()));
        if (! drumVolumeSlider.isMouseButtonDown())   // digitado ou duplo clique
            commitInstrumentGain();
    };
    drumVolumeSlider.onDragEnd = commitInstrumentGain;
    drumMeter.setBarColour (theme::trackDrums);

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
    // O mapeamento edita o perfil da faixa: se ela usava o perfil ativo, criar, renomear ou apagar ali troca o
    // perfil dela. Vazio fica vazio; perfil ausente (nunca foi o ativo) não é sobrescrito.
    if (const auto* track = editedTrack(); track != nullptr && tl::trackProfile (projectEditor.project(), *track).isNotEmpty()
                                               && tl::trackProfile (projectEditor.project(), *track) == lastProfileName && lastProfileName != p.name)
        projectEditor.setInstrumentProfile (track->instrumentId, p.name);
    lastProfileName = p.name;
    applyInstrumentRouting();

    refreshProfileCombo();
    updateGlobalHotkeys();

    if (mappingWindow != nullptr)
        mappingWindow->refresh();
}

void MainComponent::refreshProfileCombo()
{
    profileCombo.clear (juce::dontSendNotification);
    profileCombo.addItem (L"Nenhum (notas como chegam)", noProfileId);
    for (int i = 0; i < profileNames.size(); ++i)
        profileCombo.addItem (profileNames[i], i + 1);
    const auto* track = editedTrack();
    const auto profile = track != nullptr ? tl::trackProfile (projectEditor.project(), *track) : juce::String();
    const bool missing = track != nullptr && profile.isNotEmpty()
                      && ! profileNames.contains (profile);
    if (missing)   // o mapeamento vira identidade: avisa em vermelho
    {
        profileCombo.addItem (profile + L" (perfil ausente)", missingProfileId);
        profileCombo.setSelectedId (missingProfileId, juce::dontSendNotification);
        profileCombo.setColour (juce::ComboBox::textColourId, errorColour);
        profileCombo.setTooltip (L"Esse perfil não existe mais: as notas tocam como chegam. Escolha outro perfil.");
    }
    else
    {
        profileCombo.removeColour (juce::ComboBox::textColourId);
        profileCombo.setTooltip ({});
        if (track == nullptr || profile.isEmpty())
            profileCombo.setSelectedId (noProfileId, juce::dontSendNotification);
        else
            profileCombo.setText (profile, juce::dontSendNotification);
    }
    profileCombo.setEnabled (track != nullptr && ! tempoLocked());

    // O mapeamento edita o perfil ativo, que só é o da faixa quando ela usa um perfil que existe: com "Nenhum"
    // (ou perfil ausente) não edita um perfil que a faixa não usa.
    const bool canMap = track != nullptr && profile.isNotEmpty() && ! missing;
    mappingButton.setEnabled (canMap);
    mappingButton.setTooltip (canMap ? juce::String (L"Escolher qual peça do plugin cada pad e cada tecla toca")
                            : track == nullptr ? juce::String (L"Crie uma faixa de instrumento para mapear")
                                               : juce::String (L"Escolha um perfil para a faixa (ao lado) para editar o mapeamento"));
    if (! canMap && mappingWindow != nullptr)   // fecha depois: isto pode vir de dentro da própria janela
    {
        juce::Component::SafePointer<MainComponent> safe (this);
        juce::MessageManager::callAsync ([safe]
        {
            if (safe != nullptr && ! safe->mappingButton.isEnabled())
                safe->mappingWindow.reset();
        });
    }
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
    if (! mappingButton.isEnabled())   // sem faixa ou faixa sem perfil (também pelo --mapeamento)
    {
        setStatus (editedTrack() == nullptr ? juce::String (L"Crie uma faixa de instrumento para editar o mapeamento.")
                                            : juce::String (L"Escolha um perfil para a faixa antes de editar o mapeamento."), true);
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
            lastNoteLabel.setText (L"Tecla " + b.key, juce::dontSendNotification);
            // "→ plugin: peça" só se alguma faixa ouve o teclado do PC; senão a tecla não soa em lugar nenhum.
            juce::String target = L"Nenhuma faixa ouve o teclado do PC";
            if (const int slot = pcListenerSlot(); slot >= 0)
            {
                const auto name = rack.pluginName (instrumentIdOf (slot));
                const auto pieces = slot == editedSlot() ? catalog
                                                         : rack.catalogFor (tl::trackPluginPath (projectEditor.project(), projectEditor.project().tracks[(size_t) slot]));
                target = L"→ " + (name.isNotEmpty() ? name : juce::String ("sem plugin")) + ": "
                       + pieces.nameFor (b.note) + " (" + juce::String (b.note) + L")";
            }
            lastNoteDetail.setText (target + L"  ·  força " + juce::String (b.velocity), juce::dontSendNotification);
            noteFlash = 1.0f;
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
    juce::StringArray notCaptured, stems;
    const auto& tracks = projectEditor.project().tracks;
    for (int i = 0; i < (int) tracks.size() && i < tl::maxTracks; ++i)
    {
        const auto& t = tracks[(size_t) i];
        const auto source = tl::trackSource (projectEditor.project(), t);
        if (! t.armed || source.kind == tl::SourceKind::none)
            continue;
        stems.add (uniqueFileStem (t.name, stems));   // take-N/<nome da faixa>.wav
        TrackRecordSpec spec { t.id, stems[stems.size() - 1], i, source };
        if (source.kind == tl::SourceKind::instrument)
        {
            spec.plugin = rack.pluginName (instrumentIdOf (i));
            spec.profile = tl::trackProfile (projectEditor.project(), t);
            spec.kit = rack.catalogFor (tl::trackPluginPath (projectEditor.project(), t)).sourceDescription;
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
        engine.setPlayhead (0);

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
    applyBateriaLocks();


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

TimelineView::SourceInfo MainComponent::describeSource (int trackIndex, const tl::Source& s) const
{
    const auto names = inputChannelNames();
    const bool capturing = s.kind == tl::SourceKind::app && appCaptures.isCapturing (s.appExe);
    const auto& tracks = projectEditor.project().tracks;
    const auto path = juce::isPositiveAndBelow (trackIndex, (int) tracks.size())
                          ? tl::trackPluginPath (projectEditor.project(), tracks[(size_t) trackIndex]) : juce::String();
    TimelineView::SourceInfo info;
    // A prévia nunca carrega plugins: mostra o nome do arquivo e não marca como indisponível.
    auto plugin = preview ? (path.isNotEmpty() ? pluginDisplayName (path) : juce::String())
                          : rack.pluginName (instrumentIdOf (trackIndex));
    if (path == builtin::sons && ! preview)
        if (const auto* preset = inst::findPreset (currentSonsPreset (trackIndex)))
            plugin << L" · " << preset->name;
    const bool midiOpen = preview || midiRouter.isOpen (s.midiInput);
    const auto instrumentId = instrumentIdOf (trackIndex);
    const bool pluginOk = preview ? path.isNotEmpty() : rack.isLoaded (instrumentId);
    info.caption = bb::sourceCaption (s, names, plugin);
    info.available = sourceAvailable (s, names, capturing, pluginOk, midiOpen);
    if (s.kind == tl::SourceKind::app)
        info.tooltip = preview ? juce::String (L"Prévia: sem captura") : appCaptures.statusFor (s.appExe);
    else if (s.kind == tl::SourceKind::instrument && ! info.available)
        info.tooltip = ! pluginOk ? (rack.loadError (instrumentId).isNotEmpty() ? rack.loadError (instrumentId)
                                     : path.isEmpty() ? juce::String (L"Nenhum instrumento nesta faixa")
                                                      : L"Carregando " + pluginDisplayName (path) + "...")
                                  : L"Entrada MIDI desconectada: " + midiInputCaption (s) + L" (ligue e clique em Atualizar, na página Bateria)";

    else if (! info.available)
        info.tooltip = L"Canal desligado ou inexistente no dispositivo atual (Configurações de áudio)";
    return info;
}

// Ids dos itens de áudio dos menus de origem (Faixa, cabeçalho de áudio e "Áudio ▸" do de instrumento).
namespace sourceMenu
{
    enum { none = 1, instrument = 2, mono = 100, pair = 200, app = 300, otherApp = 399 };
}

void MainComponent::addAudioSourceItems (juce::PopupMenu& into, const std::optional<tl::Source>& current,
                                         juce::StringArray& apps) const
{
    using namespace sourceMenu;
    const auto ticked = [&current] (const tl::Source& s) { return current.has_value() && *current == s; };

    // Entrada: cada canal ativo (mono) pelo nome, depois os pares consecutivos 1+2, 3+4... com os dois ativos.
    const auto names = inputChannelNames();
    juce::PopupMenu inputs;
    for (int c = 0; c < juce::jmin (names.size(), pair - mono); ++c)
        if (names[c].isNotEmpty())
            inputs.addItem (mono + c, names[c], true, ticked (tl::inputSource (c)));
    bool firstPair = true;
    for (int c = 0; c + 1 < juce::jmin (names.size(), app - pair); c += 2)
        if (names[c].isNotEmpty() && names[c + 1].isNotEmpty())
        {
            if (std::exchange (firstPair, false) && inputs.getNumItems() > 0)
                inputs.addSeparator();
            inputs.addItem (pair + c, bb::sourceCaption (tl::inputSource (c, c + 1), names, {}), true,
                            ticked (tl::inputSource (c, c + 1)));
        }
    if (inputs.getNumItems() == 0)
        inputs.addItem (-1, L"Nenhum canal de entrada ativo", false);
    into.addSubMenu (L"Entrada", inputs);

    // Programa: os abertos com janela + "Outro..." (nome do .exe).
    apps = listRunningApps();
    if (current.has_value() && current->kind == tl::SourceKind::app)
        apps.addIfNotAlreadyThere (current->appExe);
    juce::PopupMenu programs;
    for (int i = 0; i < juce::jmin (apps.size(), otherApp - app); ++i)
        programs.addItem (app + i, apps[i], true, ticked (tl::appSource (apps[i])));
    if (! apps.isEmpty())
        programs.addSeparator();
    programs.addItem (otherApp, L"Outro...");
    into.addSubMenu (L"Programa", programs);
}

bool MainComponent::chooseAudioSourceItem (int id, const juce::StringArray& apps,
                                           const std::function<void (const tl::Source&)>& onChosen)
{
    using namespace sourceMenu;
    if (! transportIdle())   // o menu pode ter sido aberto antes de tocar
    {
        setStatus (L"Pare a reprodução ou a gravação para trocar a origem.", true);
        return true;
    }
    if (id == none)                         onChosen (tl::Source{});
    else if (id == otherApp)                askOtherApp (onChosen);
    else if (id >= app && id < otherApp)    onChosen (tl::appSource (apps[id - app]));
    else if (id >= pair && id < app)        onChosen (tl::inputSource (id - pair, id - pair + 1));
    else if (id >= mono && id < pair)       onChosen (tl::inputSource (id - mono));
    else                                    return false;
    return true;
}

void MainComponent::showSourceMenu (juce::Component& target, const std::optional<tl::Source>& current,
                                    std::function<void (const tl::Source&)> onChosen)
{
    // "Faixa" (sem current): Áudio ▸ e Instrumento; cabeçalho de faixa de áudio: as opções de áudio direto.
    juce::PopupMenu menu, audioMenu;
    juce::StringArray apps;
    if (current.has_value())
    {
        menu.addItem (sourceMenu::none, L"Nenhuma", true, current->kind == tl::SourceKind::none);
        menu.addItem (sourceMenu::instrument, L"Instrumento", true, current->kind == tl::SourceKind::instrument);
        menu.addSeparator();
        addAudioSourceItems (menu, current, apps);
    }
    else
    {
        addAudioSourceItems (audioMenu, current, apps);
        audioMenu.addItem (sourceMenu::none, L"Nenhuma");
        menu.addSubMenu (L"Áudio", audioMenu);
        menu.addItem (sourceMenu::instrument, L"Instrumento");
    }

    juce::Component::SafePointer<MainComponent> safe (this);
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&target),
                        [safe, apps, current, onChosen = std::move (onChosen)] (int id)
    {
        if (safe == nullptr || id <= 0)
            return;
        if (id == sourceMenu::instrument)   // já instrumento: mantém a entrada MIDI (e o nome dela)
            onChosen (current.has_value() && current->kind == tl::SourceKind::instrument ? *current : tl::instrumentSource());
        else
            safe->chooseAudioSourceItem (id, apps, onChosen);
    });
}

void MainComponent::showInstrumentMenu (juce::Component& target, const juce::String& trackId,
                                        std::function<void (const tl::Source&)> onChosen)
{
    const auto& p = projectEditor.project();
    const auto* track = tl::findTrack (p, trackId);
    if (track == nullptr)
        return;
    const int slot = (int) (track - p.tracks.data());
    const auto midi = tl::trackSource (projectEditor.project(), *track).midiInput;

    // Acima dos ids de áudio (sourceMenu), que vão no "Áudio ▸".
    enum { idPc = 9001, idNoMidi = 9002, idOpen = 9003, idOtherFile = 9004, idSons = 9005, idBateria = 9006, idDevice = 10000, idPlugin = 20000 };

    // Entrada MIDI: dispositivos conectados (o da faixa, desligado, aparece marcado e desabilitado).
    const auto devices = MidiInputRouter::availableDevices();
    midiDevices = devices;   // lista nova: o fallback por nome não desfaz a escolha de um dispositivo que mudou de id
    juce::PopupMenu inputs;
    bool found = false;
    for (int i = 0; i < juce::jmin (devices.size(), idPlugin - idDevice); ++i)
    {
        const bool current = devices[i].identifier == midi;
        found = found || current;
        inputs.addItem (idDevice + i, devices[i].name, true, current);
    }
    if (midi.isNotEmpty() && midi != "pc" && ! found)
        inputs.addItem (-1, midiInputCaption (tl::trackSource (projectEditor.project(), *track)) + L" (desconectado)", false, true);
    if (inputs.getNumItems() > 0)
        inputs.addSeparator();
    inputs.addItem (idPc, L"Teclado do PC e pads", true, midi == "pc");
    inputs.addItem (idNoMidi, L"Nenhuma", true, midi.isEmpty());

    // Instrumento: VST3 instalados (e das pastas extras) + escolher o arquivo.
    const auto installed = PluginHost::findInstalledVst3 (extraPluginFolders());
    const auto& currentPath = tl::trackPluginPath (projectEditor.project(), *track);
    const auto currentPlugin = currentPath.isNotEmpty() && ! isBuiltinPath (currentPath) ? juce::File (currentPath) : juce::File();
    juce::PopupMenu plugins;
    plugins.addSubMenu (builtinDisplayName (builtin::sons), sonsPresetMenu (slot, currentPath), true, nullptr,
                        currentPath == builtin::sons);
    plugins.addItem (idBateria, builtinDisplayName (builtin::bateria), true, currentPath == builtin::bateria);
    plugins.addSeparator();
    for (int i = 0; i < juce::jmin (installed.size(), sonsPresetBaseId - idPlugin); ++i)
        plugins.addItem (idPlugin + i, installed[i].getFileNameWithoutExtension(), true, installed[i] == currentPlugin);
    if (installed.isEmpty())
        plugins.addItem (-1, L"Nenhum .vst3 nas pastas de VST3", false);
    plugins.addSeparator();
    plugins.addItem (idOtherFile, L"Escolher arquivo...");

    juce::PopupMenu menu;
    menu.addSubMenu (L"Entrada MIDI", inputs);
    menu.addSubMenu (L"Instrumento", plugins);
    menu.addSeparator();
    menu.addItem (idOpen, rack.isLoaded (instrumentIdOf (slot)) ? L"Abrir " + rack.pluginName (instrumentIdOf (slot)) : juce::String (L"Abrir instrumento"),
                  rack.isLoaded (instrumentIdOf (slot)));
    // Voltar a ser faixa de áudio (a escolha passa pelo "Trocar origem" da timeline, com desfazer).
    juce::PopupMenu audio;
    juce::StringArray apps;
    addAudioSourceItems (audio, tl::trackSource (projectEditor.project(), *track), apps);
    audio.addItem (sourceMenu::none, L"Nenhuma");
    menu.addSeparator();
    menu.addSubMenu (L"Áudio", audio);

    juce::Component::SafePointer<MainComponent> safe (this);
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&target),
                        [safe, trackId, devices, installed, currentPlugin, apps, onChosen = std::move (onChosen)] (int id)
    {
        if (safe == nullptr || id <= 0)
            return;
        if (id < idPc)
        {
            safe->chooseAudioSourceItem (id, apps, onChosen);
            return;
        }
        const auto& proj = safe->projectEditor.project();
        const auto* t = tl::findTrack (proj, trackId);
        if (t == nullptr)
            return;
        if (id == idPc)               safe->setTrackMidiInput (trackId, "pc", {});
        else if (id == idNoMidi)      safe->setTrackMidiInput (trackId, {}, {});
        else if (id == idOpen)        safe->rack.openWindow (t->instrumentId);
        else if (id == idOtherFile)   safe->choosePluginFile (trackId);
        else if (juce::isPositiveAndBelow (id - sonsPresetBaseId, (int) inst::presets().size()))
            safe->chooseSonsPreset (trackId, inst::presets()[(size_t) (id - sonsPresetBaseId)].id);
        else if (id == idSons || id == idBateria)
        {
            const juce::String path = id == idSons ? builtin::sons : builtin::bateria;
            if (tl::trackPluginPath (proj, *t) != path)
                safe->changeInstrument (trackId, path);
        }
        else if (id >= idPlugin && id < sonsPresetBaseId)
        {
            if (juce::isPositiveAndBelow (id - idPlugin, installed.size()) && installed[id - idPlugin] != currentPlugin)
                safe->changeInstrument (trackId, installed[id - idPlugin].getFullPathName());
        }
        else if (juce::isPositiveAndBelow (id - idDevice, devices.size()))
            safe->setTrackMidiInput (trackId, devices[id - idDevice].identifier, devices[id - idDevice].name);
    });
}

void MainComponent::askOtherApp (std::function<void (const tl::Source&)> onChosen)
{
    auto* w = new juce::AlertWindow (L"Outro programa", L"Nome do executável que a faixa vai capturar (ex.: spotify.exe).",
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

    // Canais de instrumento (canal c = instrumento c): entrada ao vivo, volume e "ouvir" (o som ao vivo).
    for (int c = 0; c < tl::maxInstruments; ++c)
    {
        if (c >= (int) p.instruments.size())
        {
            engine.setInstrumentInput (c, {});
            engine.setInstrumentGain (c, 0.0f);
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
            continue;
        }

        const auto& t = p.tracks[(size_t) i];
        engine.setTrackRecordSource (i, tl::trackInstrumentIndex (p, t));
        engine.setTrackGain (i, dbToGain (t.gainDb));
        engine.setTrackMute (i, t.mute);
        engine.setTrackSolo (i, t.solo);
        engine.setTrackArmed (i, t.armed);
    }

    // Só agora: um programa novo num slot reaproveitado nunca soa num instrumento que ainda aponta para ele.
    if (! preview)
        appCaptures.startNew();

    if (! preview)
        rack.sync (p);   // carrega/descarrega/move os plugins conforme os instrumentos (nunca na prévia)
    syncEditedTrack();
    applyInstrumentRouting();
}

int MainComponent::editedSlot() const
{
    const auto& p = projectEditor.project();
    int first = -1;
    for (int i = 0; i < juce::jmin ((int) p.tracks.size(), tl::maxTracks); ++i)
    {
        const auto& t = p.tracks[(size_t) i];
        if (tl::trackSource (projectEditor.project(), t).kind != tl::SourceKind::instrument)
            continue;
        if (t.id == editedTrackId)
            return i;
        if (first < 0)
            first = i;
    }
    return first;
}

const tl::Track* MainComponent::editedTrack() const
{
    const int slot = editedSlot();
    return slot >= 0 ? &projectEditor.project().tracks[(size_t) slot] : nullptr;
}

int MainComponent::channelOf (int trackSlot) const
{
    return tl::trackInstrumentIndex (projectEditor.project(), trackSlot);
}

juce::String MainComponent::instrumentIdOf (int trackSlot) const
{
    const auto& p = projectEditor.project();
    if (! juce::isPositiveAndBelow (trackSlot, (int) p.tracks.size()))
        return {};
    const auto* inst = tl::trackInstrument (p, p.tracks[(size_t) trackSlot]);
    return inst != nullptr ? inst->id : juce::String();
}

const tl::Instrument* MainComponent::editedInstrument() const
{
    const auto* track = editedTrack();
    return track != nullptr ? tl::trackInstrument (projectEditor.project(), *track) : nullptr;
}

int MainComponent::pcListenerSlot() const
{
    const auto& p = projectEditor.project();
    const int edited = editedSlot();
    int first = -1;
    for (int i = 0; i < juce::jmin ((int) p.tracks.size(), tl::maxTracks); ++i)
    {
        const auto& t = p.tracks[(size_t) i];
        if (const auto source = tl::trackSource (p, t);
            source.kind == tl::SourceKind::instrument && source.midiInput == "pc" && tl::trackMonitor (p, t))
        {
            if (i == edited)
                return i;   // a faixa editada tem preferência
            if (first < 0)
                first = i;
        }
    }
    return first;
}

juce::String MainComponent::editedPluginName() const
{
    const auto name = rack.pluginName (editedInstrumentId());
    return name.isNotEmpty() ? name : juce::String ("sem plugin");
}

void MainComponent::syncEditedTrack()
{
    refreshTrackSelector();
    if (const auto* inst = editedInstrument(); inst != nullptr && ! drumVolumeSlider.isMouseButtonDown())
        drumVolumeSlider.setValue (inst->gainDb, juce::dontSendNotification);

    // O perfil ativo do mapeamento é o da faixa editada (se ele existir).
    if (const auto* track = editedTrack(); track != nullptr)
        if (const auto profile = tl::trackProfile (projectEditor.project(), *track);
            profile.isNotEmpty() && profile != profiles.current().name && profileNames.contains (profile))
            profiles.select (profile);
    refreshProfileCombo();
    updatePluginControls();
    updateCatalog();
}

void MainComponent::refreshTrackSelector()
{
    const auto& p = projectEditor.project();
    const int edited = editedSlot();
    trackCombo.clear (juce::dontSendNotification);
    trackSelectorIds.clear();
    for (int i = 0; i < juce::jmin ((int) p.tracks.size(), tl::maxTracks); ++i)
    {
        const auto& t = p.tracks[(size_t) i];
        if (tl::trackSource (projectEditor.project(), t).kind != tl::SourceKind::instrument)
            continue;
        trackSelectorIds.add (t.id);
        trackCombo.addItem (t.name, trackSelectorIds.size());
        if (i == edited)
            trackCombo.setSelectedId (trackSelectorIds.size(), juce::dontSendNotification);
    }

    const bool page = mode == Mode::bateria, has = ! trackSelectorIds.isEmpty();
    trackLabel.setVisible (page && has);
    trackCombo.setVisible (page && has);
    noTrackLabel.setVisible (page && ! has);
    createTrackButton.setVisible (page && ! has);
}

void MainComponent::selectEditedTrack (const juce::String& trackId)
{
    if (trackId == editedTrackId)
        return;
    editedTrackId = trackId;
    settings.set ("bateria", "faixa", trackId);
    settings.save();
    releaseHeldKeys();
    syncEditedTrack();
    applyInstrumentRouting();   // mapeamento do monitor segue a faixa
    updateDeviceStatus();       // latência do plugin dela
}

void MainComponent::createInstrumentTrack()
{
    if (! transportIdle())
    {
        setStatus (L"Pare a reprodução ou a gravação para criar uma faixa.", true);
        return;
    }
    if (! ensureProject())
        return;
    juce::String id;
    const auto source = tl::instrumentSource();
    if (! projectEditor.apply (L"Nova faixa", [&] (tl::Project& p)
                               { id = tl::addTrack (p, source, tl::sourceDefaultName (source)); return id.isNotEmpty(); }))
    {
        setStatus (L"Limite de " + juce::String (tl::maxTracks) + L" faixas: apague uma faixa para criar outra.", true);
        return;
    }
    projectEditor.dispatchPendingMessages();
    selectEditedTrack (id);   // a página Bateria passa a editar a faixa nova
    setStatus (L"Faixa de instrumento criada: escolha a entrada MIDI e o plugin.");
}

// Botão "Criar faixa de instrumento" da tela Tocar: faixa nova com o Sons Backbeat, já ouvindo.
void MainComponent::createPlayTrack()
{
    if (! transportIdle())
    {
        setStatus (L"Pare a reprodução ou a gravação para criar uma faixa.", true);
        return;
    }
    if (! ensureProject())
        return;
    // Um passo só no desfazer: faixa + Sons Backbeat + ouvir ligado.
    juce::String id;
    const auto source = tl::instrumentSource();
    if (! projectEditor.apply (L"Nova faixa", [&] (tl::Project& p)
    {
        id = tl::addTrack (p, source, tl::instrumentDefaultName (tl::inputOf (source), { builtin::sons }));
        if (id.isEmpty())
            return false;
        if (auto* inst = tl::trackInstrument (p, *tl::findTrack (p, id)))
            inst->plugin.path = builtin::sons;
        tl::setTrackMonitor (p, id, true);
        return true;
    }))
    {
        setStatus (L"Limite de " + juce::String (tl::maxTracks) + L" faixas: apague uma faixa para criar outra.", true);
        return;
    }
    projectEditor.dispatchPendingMessages();
    selectEditedTrack (id);
    if (playPage != nullptr)
        playPage->refresh();
    if (practicePage != nullptr)
        practicePage->refresh();
}

void MainComponent::refreshProfileNames()
{
    profileNames = profiles.names();
    rack.profilesChanged();     // tabelas compiladas podem ser de arquivos que mudaram
    syncEditedTrack();          // perfil ativo e combo seguem a faixa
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

    // O monitor da página Bateria mostra o mapeamento do instrumento da faixa editada.
    const auto* edited = editedInstrument();
    midiRouter.setMapping (edited != nullptr ? rack.mappingFor (edited->id) : MappingTable::identity());
    engine.setAuditionChannel (editedChannel());   // "testar" do mapeamento toca no instrumento editado, qualquer que seja a entrada
    updateMidiCombo();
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
    }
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
                              [this] { createPlayTrack(); },
                              [this] (const juce::String& text, bool isError) { setStatus (text, isError); },
                              [this]
                              {
                                  auto* device = deviceManager.getCurrentAudioDevice();
                                  if (device == nullptr || device->getCurrentSampleRate() <= 0)
                                      return 0.0;
                                  return device->getOutputLatencyInSamples() / device->getCurrentSampleRate();
                              },
                              [this] (const tl::Track& t) { return midiRouter.indexFor (tl::trackSource (projectEditor.project(), t).midiInput); },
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

void MainComponent::showAddTrackMenu()
{
    if (! transportIdle())
    {
        setStatus (L"Pare a reprodução ou a gravação para criar uma faixa.", true);
        return;
    }

    juce::Component::SafePointer<MainComponent> safe (this);
    showSourceMenu (addTrackButton, std::nullopt, [safe] (const tl::Source& source)
    {
        if (safe != nullptr && source.kind == tl::SourceKind::instrument)
        {
            safe->createInstrumentTrack();   // também passa a ser a faixa da página Bateria
            return;
        }
        if (safe == nullptr || ! safe->transportIdle() || ! safe->ensureProject())
            return;
        const auto name = tl::sourceDefaultName (source);
        if (! safe->projectEditor.apply (L"Nova faixa", [&source, &name] (tl::Project& p)
                                         { return tl::addTrack (p, source, name).isNotEmpty(); }))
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
                                                       "*.wav;*.aif;*.aiff;*.flac;*.ogg;*.mp3");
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
    std::vector<juce::File> sources;
    for (const auto& path : paths)
        if (juce::File f (path); f.existsAsFile() && f.hasFileExtension ("wav;aif;aiff;flac;ogg;mp3"))
            sources.push_back (f);
    if (sources.empty())
    {
        setStatus (L"Nenhum arquivo de áudio (WAV, AIFF, FLAC, Ogg ou MP3).", true);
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
                        trackId = tl::addTrack (p, tl::Source(), r.file.getFileNameWithoutExtension());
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

void MainComponent::exportTimeline()
{
    if (! project.isOpen())
    {
        setStatus (L"Nenhum projeto aberto.", true);
        return;
    }
    const auto snapshot = projectEditor.project();
    const auto audio = project.audioDir();
    const auto out = project.folder().getChildFile ("mixagem.wav");
    const float master = dbToGain (masterDb);
    auto result = std::make_shared<mixexport::Result>();

    startJob (L"Exportando a mixagem", [result, snapshot, audio, out, master] (Job& j)
    {
        *result = tl::exportProject (snapshot, audio, out, master, [&j] (float p) { return j.report (p); });
    },
    [this, result]
    {
        const auto& r = *result;
        if (r.ok)
        {
            juce::String text = L"Mixagem exportada: " + r.file.getFileName() + " ("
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
    for (const auto& t : projectEditor.project().tracks)
        if (const auto exe = tl::trackSource (projectEditor.project(), t).appExe.trim().toLowerCase();
            tl::trackSource (projectEditor.project(), t).kind == tl::SourceKind::app && exe.isNotEmpty() && ! used.contains (exe))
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
    const auto text = lines.isEmpty() ? juce::String (L"Nenhuma faixa usa um programa como origem.") : lines.joinIntoString ("\n");
    captureStatusLabel.setColour (juce::Label::textColourId, problem ? theme::warn : theme::text);
    if (text != captureStatusLabel.getText())
    {
        captureStatusLabel.setText (text, juce::dontSendNotification);
        timeline->refreshTrackCaptions();   // origem em vermelho quando a captura cai
    }
}

} // namespace bb
