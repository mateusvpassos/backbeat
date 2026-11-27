#include "ui/MainComponent.h"
#include "ui/WindowChrome.h"
#include "ui/Icons.h"

#include "ui/AboutWindow.h"
#include "timeline/AudioImporter.h"
#include "timeline/TimelineExporter.h"
#include "util/DrumNames.h"

#include "BackbeatAssets.h"

namespace bb
{

namespace
{
    // Posição fixa da origem nas 4 fontes de hoje (bateria, chrome, entrada 1, entrada 2); -1 = sem gravação.
    int fixedSlot (const tl::Source& s)
    {
        switch (s.kind)
        {
            case tl::SourceKind::drums: return 0;
            case tl::SourceKind::app:   return 1;
            case tl::SourceKind::input: return s.inputLeft == 0 ? 2 : s.inputLeft == 1 ? 3 : -1;
            case tl::SourceKind::none:  break;
        }
        return -1;
    }

    // Cores e estilos da família (ui/Theme.h).
    const juce::Colour& background = theme::bg;
    const juce::Colour& panel = theme::panel;
    const juce::Colour& accent = theme::accent;
    const juce::Colour& textDim = theme::muted;
    const juce::Colour& errorColour = theme::danger;

    const char* const trackKeys[numTracks] = { "bateria", "chrome", "entrada1", "entrada2" };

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


    styleHeader (chromeHeader, L"Navegador (Chrome)");
    styleBody (chromeStatusLabel);
    styleCaption (chromeProcessLabel, "Processo");
    styleCaption (chromeTipLabel, L"Para não ouvir o Chrome em dobro: Configurações › Sistema › Som › Mixer de volume › "
                                  L"Chrome › Dispositivo de saída = uma saída que você não usa (ex.: alto-falantes da placa-mãe). "
                                  L"A captura pega o áudio do Chrome em qualquer saída e o Backbeat toca pela sua interface de áudio.");
    chromeTipLabel.setJustificationType (juce::Justification::topLeft);
    chromeTipLabel.setMinimumHorizontalScale (1.0f);
    chromeProcessEditor.setTooltip (L"Nome do executável (ex.: chrome.exe, msedge.exe, spotify.exe)");
    mappingButton.setTooltip (L"Escolher qual peça do plugin cada pad e cada tecla toca");
    choosePluginButton.setTooltip (L"Escolher outro instrumento VST3 (os instalados aparecem na lista)");
    lastNoteLabel.setFont (theme::font (26.0f, theme::Weight::semibold));
    lastNoteLabel.setText ("bata num pad", juce::dontSendNotification);
    lastNoteLabel.setColour (juce::Label::textColourId, textDim);
    styleBody (lastNoteDetail);
    styleCaption (lastOtherLabel, {});

    styleHeader (mixerHeader, "Mixer");
    styleCaption (outputPairLabel, L"Saída");
    styleCaption (compensationLabel, L"Ajuste fino das entradas");
    styleCaption (compensationInfo, {});
    compensationInfo.setFont (theme::mono (11.5f));
    styleCaption (mixerHint, L"A gravação é sempre antes do fader: volume, mudo e solo só mudam o que você ouve.");
    mixerHint.setFont (theme::font (11.5f));
    mixerHint.setColour (juce::Label::textColourId, theme::dim);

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
             &chromeHeader, &chromeToggle, &chromeProcessLabel, &chromeProcessEditor, &chromeStatusLabel,
             &chromeTipLabel, &lastNoteLabel, &lastNoteDetail, &lastOtherLabel,
             &mixerHeader, &outputPairLabel, &outputCombo, &compensationLabel, &compensationSlider,
             &compensationInfo, &mixerHint, &statusLabel,
             &metronomeHeader, &tapButton,
             &signatureLabel, &signatureCombo, &metronomeVolumeLabel,
             &metronomeVolumeSlider, &exportButton, &aboutButton,
             &pageTitle, &pageInfo, &projectButton, &addTrackButton, &importButton, &mixerButton })
        addAndMakeVisible (c);

    openPluginButton.getProperties().set ("variant", "primary");
    for (auto [button, icon] : { std::pair<juce::Button*, const char*> { &openPluginButton, "plug" },
                                 { &choosePluginButton, "layers" }, { &saveStateButton, "save" }, { &panicButton, "zap" },
                                 { &aboutButton, "info" }, { &exportButton, "download" }, { &projectButton, "folder" },
                                 { &addTrackButton, "plus" }, { &importButton, "upload" }, { &mixerButton, "sliders" } })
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
    mixerButton.setTooltip (L"Mostrar ou esconder o mixer das fontes ao vivo (F5)");
    mixerButton.getProperties().set ("onColour", (juce::int64) theme::accent.getARGB());
    projectButton.onClick  = [this] { showProjectMenu(); };
    addTrackButton.onClick = [this] { showAddTrackMenu(); };
    importButton.onClick   = [this] { chooseAudioToImport(); };
    mixerButton.onClick    = [this] { setMixerVisible (! mixerVisible); };

    timeline = std::make_unique<TimelineView> (projectEditor, peakCache);
    addAndMakeVisible (*timeline);
    timeline->getPlayhead     = [this] { return engine.getPlayhead(); };
    timeline->onSeek          = [this] (tl::SamplePos pos) { seekTo (pos); };
    timeline->onFilesDropped  = [this] (const juce::StringArray& files) { importAudio (files); };
    timeline->sourceCaption   = [this] (const tl::Source& s) { return sourceCaption (s); };
    timeline->onStatus        = [this] (const juce::String& text) { setStatus (text); };
    timeline->onArmChanged    = [this] (int)
    {
        if (recorder.getState() != Recorder::State::idle)
            setStatus (L"A faixa armada entra na próxima gravação.");
    };

    exportButton.onClick       = [this] { exportTimeline(); };
    aboutButton.onClick        = [this] { showAbout(); };
    openPluginButton.onClick   = [this] { togglePluginWindow(); };
    choosePluginButton.onClick = [this] { showPluginMenu(); };
    saveStateButton.onClick    = [this] { savePluginState(); setStatus ("Estado do plugin salvo."); };
    panicButton.onClick        = [this] { engine.panic(); setStatus ("Todas as notas paradas."); };
    refreshMidiButton.onClick  = [this] { refreshMidiDevices(); };
    mappingButton.onClick      = [this] { toggleMappingWindow(); };

    profileCombo.onChange = [this]
    {
        const auto name = profileCombo.getText();
        if (name.isNotEmpty() && name != profiles.current().name)
            profiles.select (name);
    };

    midiCombo.onChange = [this]
    {
        const int index = midiCombo.getSelectedItemIndex();
        if (juce::isPositiveAndBelow (index, midiDevices.size()))
            openMidiInput (midiDevices[index].identifier);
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
    rail.setActiveMode (mode);

    engine.setMidiTiming (settings.get ("midi", "tempo", "rapido").toString() == "estavel"
                              ? AudioEngine::MidiTiming::steady : AudioEngine::MidiTiming::lowestLatency);
    timingCombo.setSelectedId (1 + (int) engine.getMidiTiming(), juce::dontSendNotification);

    engine.setOutputPair ((int) settings.get ("saida", "par", 0));
    loadMixerSettings();
    loadMetronomeSettings();
    mixerVisible = (bool) settings.get ("ui", "mixer", false);
    mixerButton.setToggleState (mixerVisible, juce::dontSendNotification);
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
    profiles.loadOrCreate (settings.get ("midi", "perfil").toString());
    step ("perfil carregado");

    // Gravação: último take (para o Tocar) e avisos do gravador.
    recorder.onMessage = [this] (const juce::String& text, bool isError)
    {
        juce::Logger::writeToLog ((isError ? "ERRO gravacao: " : "gravacao: ") + text);
        setStatus (text, isError);
    };
    recorder.onStateChanged = [this] { adoptFinishedTake(); updateTransportUi(); };
    recorder.loadLatestTake (recordingsDirectory());

    // Projeto da timeline: o último aberto (se houver); senão é criado na primeira gravação.
    project.onSaveError = [this] (const juce::String& error) { setStatus (L"Projeto não salvo: " + error, true); };
    projectEditor.addChangeListener (this);
    openLastProject();
    step ("projeto aberto");

    // Chrome (F4)
    chromeProcessEditor.setText (settings.get ("chrome", "processo", "chrome.exe").toString(), false);
    chromeToggle.setToggleState ((bool) settings.get ("chrome", "ativo", false), juce::dontSendNotification);

    chromeToggle.onClick = [this] { applyChromeSettings(); };
    chromeProcessEditor.onReturnKey = [this] { applyChromeSettings(); };
    chromeProcessEditor.onFocusLost = [this] { if (chromeProcessEditor.getText() != chromeCapture.getExeName()) applyChromeSettings(); };
    applyChromeSettings();
    step ("captura do Chrome configurada");
    updateTransportUi();
    step ("ultimo take lido");

    setWantsKeyboardFocus (true);

    // Carrega o plugin depois que a janela aparece (o SSD5 leva alguns segundos).
    // Primeira execução sem o SSD5 instalado: não tenta abrir, só pede para escolher um VST3.
    const auto savedPluginPath = settings.get ("plugin", "caminho").toString();
    pluginFile = savedPluginPath.isNotEmpty() ? juce::File (savedPluginPath) : PluginHost::defaultDrumPluginFile();
    if (preview)
    {
        setStatus (L"Prévia: áudio, MIDI e plugin não abertos.");
    }
    else if (savedPluginPath.isEmpty() && ! pluginFile.exists())
    {
        setStatus (L"Nenhum plugin de bateria: clique em Trocar plugin e escolha um VST3.");
        openPluginButton.setEnabled (false);
        saveStateButton.setEnabled (false);
    }
    else
    {
        setStatus ("Carregando " + pluginFile.getFileName() + "...");
        juce::Component::SafePointer<MainComponent> safe (this);
        juce::Timer::callAfterDelay (200, [safe]
        {
            if (safe != nullptr)
                safe->loadDrumPlugin (safe->pluginFile);
        });
    }

    updateDeviceStatus();
    startTimerHz (30);
}

MainComponent::~MainComponent()
{
    stopTimer();
    job.reset(); // cancela uma importação/exportação em andamento
    deviceManager.removeChangeListener (this);
    projectEditor.removeChangeListener (this);
    project.onSaveError = nullptr;

    releaseHeldKeys();
    if (metronomeSettingsDirty)
        saveMetronomeSettings();
    profiles.onChanged = nullptr;
    hotkeys.onHotkey = nullptr;
    hotkeys.onRegistrationResult = nullptr;
    mappingWindow.reset();

    savePluginState();
    saveDeviceState();

    recorder.onMessage = nullptr;
    recorder.onStateChanged = nullptr;
    chromeProcessEditor.onFocusLost = nullptr;
    recorder.stop();                           // 0. fechar com gravação em andamento: salva o take

    closePluginWindow();                       // 1. editor antes do plugin
    midiRouter.close();                        // 2. para de receber MIDI
    deviceManager.removeAudioCallback (&engine);
    deviceManager.closeAudioDevice();          // 3. para o ASIO
    recorder.poll();                           //    (áudio parado: finaliza WAV, .mid e sessao.json)
    adoptFinishedTake();                       //    e o take vira clipe no projeto
    if (project.isOpen() && ! preview)
    {
        juce::String error;
        if (! project.saveNow (error))
            juce::Logger::writeToLog ("ERRO projeto: " + error);
    }
    engine.setTimelinePlayer (nullptr);        //    o player é destruído depois, já desligado
    engine.setPlugin (nullptr);                // 4. destrói o plugin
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

    // 2 entradas já reservadas para a F5 (mic/guitarra da Behringer); 2 saídas.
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
    auto* selector = new juce::AudioDeviceSelectorComponent (deviceManager,
                                                             0, 8,   // entradas (min, max)
                                                             2, 8,   // saídas
                                                             false, false, false, false);
    selector->setSize (560, 420);

    juce::DialogWindow::LaunchOptions options;
    options.content.setOwned (selector);
    options.dialogTitle = L"Configurações de áudio";
    options.dialogBackgroundColour = panel;
    options.useNativeTitleBar = true;
    options.resizable = false;
    if (auto* dialog = options.launchAsync())
        darkTitleBar (*dialog);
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
        perfLabel.setText ({}, juce::dontSendNotification);
        return;
    }

    const double sr = device->getCurrentSampleRate();
    const int bs = device->getCurrentBufferSizeSamples();
    const int inLat = device->getInputLatencyInSamples();
    const int outLat = device->getOutputLatencyInSamples();
    const int pluginLat = engine.getPlugin() != nullptr ? engine.getPlugin()->getLatencySamples() : 0;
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
    midiCombo.clear (juce::dontSendNotification);

    for (int i = 0; i < midiDevices.size(); ++i)
        midiCombo.addItem (midiDevices[i].name, i + 1);

    if (midiDevices.isEmpty())
    {
        midiCombo.setTextWhenNoChoicesAvailable (L"Nenhuma entrada MIDI (a bateria está ligada?)");
        midiCombo.setTextWhenNothingSelected (L"Nenhuma entrada MIDI: ligue a bateria e clique em Atualizar");
        midiRouter.close();
        return;
    }

    const auto current = midiRouter.isOpen() ? midiRouter.getOpenIdentifier()
                                             : settings.get ("midi", "entrada").toString();
    const auto preferred = MidiInputRouter::findPreferredDevice (current);

    for (int i = 0; i < midiDevices.size(); ++i)
        if (midiDevices[i].identifier == preferred)
            midiCombo.setSelectedItemIndex (i, juce::dontSendNotification);

    if (! midiRouter.isOpen() || midiRouter.getOpenIdentifier() != preferred)
        openMidiInput (preferred);
}

void MainComponent::openMidiInput (const juce::String& identifier)
{
    if (midiRouter.open (identifier))
    {
        settings.set ("midi", "entrada", identifier);
        settings.set ("midi", "entradaNome", midiRouter.getOpenName());
        settings.save();
        setStatus ("MIDI: " + midiRouter.getOpenName() + " aberto.");
    }
    else
    {
        setStatus (L"Não foi possível abrir a entrada MIDI (outro programa usando?)", true);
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

        if (m.isNoteOn())
        {
            lastNoteLabel.setText (describeDrumNote (m.getNoteNumber()), juce::dontSendNotification);
            lastNoteDetail.setText ((e.mapped >= 0 ? L"→ " + pluginName + ": " + catalog.nameFor (e.mapped) + " (" + juce::String (e.mapped) + ")"
                                                   : juce::String (L"→ ignorado pelo perfil"))
                                        + L"  ·  força " + juce::String (m.getVelocity())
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

void MainComponent::loadDrumPlugin (const juce::File& file)
{
    savePluginState();
    closePluginWindow();

    const double sr = engine.getSampleRate() > 0.0 ? engine.getSampleRate() : 44100.0;
    const int bs = engine.getBlockSize() > 0 ? engine.getBlockSize() : 256;

    const auto loadStart = juce::Time::getMillisecondCounterHiRes();
    auto result = pluginHost.loadVst3 (file, sr, bs);
    juce::Logger::writeToLog ("plugin " + file.getFileName() + ": "
                              + (result.instance != nullptr ? juce::String ("ok") : "erro: " + result.error)
                              + " em " + juce::String (juce::roundToInt (juce::Time::getMillisecondCounterHiRes() - loadStart)) + " ms");
    if (result.instance == nullptr)
    {
        setStatus (result.error, true);
        openPluginButton.setEnabled (false);
        saveStateButton.setEnabled (false);
        return;
    }

    // Restaura kit e mixer interno: cada plugin guarda o seu estado (trocar e voltar não perde o kit).
    const bool restored = PluginHost::setStateBase64 (*result.instance, storedStateFor (file));

    const auto name = result.instance->getName();
    engine.setPlugin (std::move (result.instance)); // o anterior (se houver) é destruído aqui, fora do áudio

    pluginFile = file;
    pluginName = name;
    settings.set ("plugin", "caminho", file.getFullPathName());
    settings.save();

    updatePluginLabels();
    updateCatalogForPlugin();
    openPluginButton.setButtonText ("Abrir " + name);
    openPluginButton.setEnabled (true);
    saveStateButton.setEnabled (true);
    setStatus (name + " carregado" + (restored ? ", estado restaurado." : ". Escolha o kit e clique em Salvar estado."));
    updateDeviceStatus();
}

void MainComponent::savePluginState()
{
    if (auto* p = engine.getPlugin())
    {
        storeStateFor (pluginFile, PluginHost::getStateBase64 (*p));
        settings.save();
    }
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

void MainComponent::storeStateFor (const juce::File& file, const juce::String& base64)
{
    const auto path = file.getFullPathName();
    juce::Array<juce::var> list;
    if (const auto* old = settings.get ("plugin", "estados").getArray())
        for (const auto& entry : *old)
            if (! entry["caminho"].toString().equalsIgnoreCase (path))
                list.add (entry);

    // Migra o estado do formato antigo (um plugin só) para a lista.
    const auto oldPath = settings.get ("plugin", "estadoDe").toString();
    if (oldPath.isNotEmpty())
    {
        if (! oldPath.equalsIgnoreCase (path))
        {
            auto* o = new juce::DynamicObject();
            o->setProperty ("caminho", oldPath);
            o->setProperty ("estado", settings.get ("plugin", "estado"));
            list.add (juce::var (o));
        }
        settings.set ("plugin", "estadoDe", juce::var());
        settings.set ("plugin", "estado", juce::var());
    }

    auto* o = new juce::DynamicObject();
    o->setProperty ("caminho", path);
    o->setProperty ("estado", base64);
    list.add (juce::var (o));
    settings.set ("plugin", "estados", juce::var (list));
}

void MainComponent::updatePluginLabels()
{
    strips[trackDrums]->setCaption (pluginName);
    timeline->refreshTrackCaptions();
}

void MainComponent::updateCatalogForPlugin()
{
    if (PluginHost::isSsd5 (pluginFile))
    {
        if (! catalog.isSsd5)
            loadCatalog (juce::File (settings.get ("ssd5", "kit", DrumCatalog::defaultSsd5KitFile().getFullPathName()).toString()));
        return;
    }

    catalog = DrumCatalog::builtInGm();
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
    const auto extras = extraPluginFolders();
    const auto installed = PluginHost::findInstalledVst3 (extras);
    constexpr int otherFileId = 100000;
    constexpr int addFolderId = 100001;
    constexpr int removeFolderBase = 200000;

    juce::PopupMenu menu;
    menu.addSectionHeader ("Plugins VST3 instalados");
    for (int i = 0; i < installed.size(); ++i)
        menu.addItem (i + 1, installed[i].getFileNameWithoutExtension(), true, installed[i] == pluginFile);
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
                        [safe, installed, extras] (int result)
    {
        if (safe == nullptr || result == 0)
            return;
        if (result == otherFileId)
        {
            safe->choosePluginFile();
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
        if (! juce::isPositiveAndNotGreaterThan (result, installed.size()) || installed[result - 1] == safe->pluginFile)
            return;

        const auto file = installed[result - 1];
        safe->setStatus ("Carregando " + file.getFileNameWithoutExtension() + "...");
        // Dá tempo de o texto aparecer antes de abrir o plugin (pode levar alguns segundos).
        juce::Timer::callAfterDelay (50, [safe, file] { if (safe != nullptr) safe->loadDrumPlugin (file); });
    });
}

void MainComponent::togglePluginWindow()
{
    if (pluginWindow != nullptr)
    {
        pluginWindow->toFront (true);
        return;
    }

    auto* p = engine.getPlugin();
    if (p == nullptr)
        return;

    pluginWindow = std::make_unique<PluginWindow> (*p);

    juce::Component::SafePointer<MainComponent> safe (this);
    pluginWindow->onClose = [safe]
    {
        // Fechar a janela do plugin salva o estado (kit escolhido) automaticamente.
        juce::MessageManager::callAsync ([safe]
        {
            if (safe != nullptr)
            {
                safe->savePluginState();
                safe->closePluginWindow();
                safe->setStatus ("Estado do plugin salvo.");
            }
        });
    };
}

void MainComponent::closePluginWindow()
{
    pluginWindow.reset();
}

void MainComponent::choosePluginFile()
{
    fileChooser = std::make_unique<juce::FileChooser> ("Escolha um plugin VST3",
                                                       PluginHost::defaultDrumPluginFile().getParentDirectory(),
                                                       "*.vst3");

    // .vst3 é uma pasta (bundle): permite escolher pasta ou arquivo.
    const auto chooserFlags = juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles
                            | juce::FileBrowserComponent::canSelectDirectories;

    juce::Component::SafePointer<MainComponent> safe (this);
    fileChooser->launchAsync (chooserFlags, [safe] (const juce::FileChooser& fc)
    {
        const auto file = fc.getResult();
        if (safe != nullptr && file != juce::File())
            safe->loadDrumPlugin (file);
    });
}

// ---------------------------------------------------------------------------
// Timer, status e layout
// ---------------------------------------------------------------------------

void MainComponent::timerCallback()
{
    drainMidiMonitor();
    for (int t = 0; t < numTracks; ++t)
    {
        livePeaks[t] = engine.takeTrackPeak (t);
        strips[t]->setLevels (livePeaks[t], livePeaks[t], engine.takeTrackClip (t));
    }
    masterPeakL = engine.takeMasterPeakLeft();   // lido uma vez: vai para o Master e para a barra
    masterPeakR = engine.takeMasterPeakRight();
    masterStrip->setLevels (masterPeakL, masterPeakR, engine.takeMasterClip());

    if (timerTicks % 15 == 7) // 2x por segundo, defasado do status do dispositivo
    {
        chromeCapture.poll();
        chromeStatusLabel.setText (chromeCapture.getStatusText(), juce::dontSendNotification);
        chromeStatusLabel.setColour (juce::Label::textColourId, chromeCapture.hasProblem() ? theme::warn : theme::text);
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

    // Medidores das faixas: reprodução do slot ou, armada, a fonte ao vivo da origem.
    {
        const auto& p = projectEditor.project();
        for (int i = 0; i < (int) p.tracks.size(); ++i)
        {
            const auto& t = p.tracks[(size_t) i];
            float peak = timelinePlayer.takeSlotPeak (i);
            if (t.armed)
            {
                const int slot = fixedSlot (t.source);
                const int live = slot == 0 ? trackDrums : slot == 1 ? trackChrome
                               : slot == 2 ? trackInput1 : slot == 3 ? trackInput1 + 1 : -1;
                if (live >= 0)
                    peak = juce::jmax (peak, livePeaks[live]);
            }
            timeline->setTrackLevel (i, peak);
        }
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
void MainComponent::paintPanelHead (juce::Graphics& g, juce::Label& header, const char* icon, juce::Rectangle<float> panel)
{
    const auto h = header.getBounds().toFloat();
    icons::draw (g, icon, { h.getX() - 24.0f, h.getCentreY() - 8.0f, 16.0f, 16.0f }, theme::muted);
    g.setColour (theme::border);
    g.fillRect (panel.getX() + 1.0f, h.getBottom() + 10.0f, panel.getWidth() - 2.0f, 1.0f);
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
        drawPanel (pluginHeader, saveStateButton, rightColumn, "plug");
        drawLastPanel (chromeHeader, rightColumn, "waves");
    }
    else if (mode == Mode::gravar)
    {
        // Barra da página (52px), timeline e, embaixo, o mixer das fontes ao vivo; bordas de lado a lado.
        g.setColour (theme::border);
        g.fillRect (toolbarArea.getX(), toolbarArea.getBottom() - 1, toolbarArea.getWidth(), 1);
        g.fillRect (toolbarArea.getX(), timeline->getBottom(), toolbarArea.getWidth(), 1);
        if (mixerVisible)
        {
            g.setColour (theme::panel);
            g.fillRect (mixerArea);
            const auto h = mixerHeader.getBounds().toFloat();
            icons::draw (g, "sliders", { h.getX() - 24.0f, h.getCentreY() - 8.0f, 16.0f, 16.0f }, theme::muted);
        }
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
}

void MainComponent::layoutBateriaPage (juce::Rectangle<int> page)
{
    // rodapé da página: Sobre
    aboutButton.setBounds (page.removeFromBottom (28).removeFromLeft (buttonWidth (aboutButton)));
    page.removeFromBottom (24);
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

    // ================= coluna direita: plugin + Chrome =================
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
    col.removeFromTop (28);

    chromeHeader.setBounds (col.removeFromTop (18));
    col.removeFromTop (headGap);
    chromeToggle.setBounds (col.removeFromTop (26).removeFromLeft (260));
    col.removeFromTop (6);
    {
        auto row = col.removeFromTop (28);
        chromeProcessLabel.setBounds (row.removeFromLeft (70));
        chromeProcessEditor.setBounds (row.removeFromLeft (160));
    }
    col.removeFromTop (6);
    chromeStatusLabel.setBounds (col.removeFromTop (22));
    col.removeFromTop (8);
    chromeTipLabel.setBounds (col.removeFromTop (juce::jmin (col.getHeight(), 120)));

    // o ícone do .panel-head ocupa 16px + 8px à esquerda do título
    for (auto* h : { &deviceHeader, &midiHeader, &pluginHeader, &chromeHeader })
        h->setBounds (h->getBounds().withTrimmedLeft (24));
}

void MainComponent::layoutGravarPage (juce::Rectangle<int> page)
{
    // ---- barra da página (52px): título, "N faixas · mm:ss" e os botões à direita ----
    toolbarArea = page.removeFromTop (52);
    {
        auto bar = toolbarArea.reduced (16, 11);
        for (auto* b : { &exportButton, &mixerButton, &importButton, &addTrackButton, &projectButton })
        {
            b->setBounds (bar.removeFromRight (buttonWidth (*b)));
            bar.removeFromRight (8);
        }
        const int titleW = juce::roundToInt (juce::GlyphArrangement::getStringWidth (pageTitle.getFont(), pageTitle.getText())) + 10;
        pageTitle.setBounds (bar.removeFromLeft (titleW).withTrimmedLeft (-4));
        pageInfo.setBounds (bar);
    }

    // ---- mixer das fontes ao vivo embaixo (F5), quando visível ----
    mixerArea = {};
    if (mixerVisible)
    {
        mixerArea = page.removeFromBottom (juce::jlimit (230, 290, page.getHeight() / 2));
        page.removeFromBottom (1);   // linha entre a timeline e o mixer

        auto m = mixerArea.reduced (16, 12);
        auto head = m.removeFromTop (18);
        mixerHeader.setBounds (head.removeFromLeft (104).withTrimmedLeft (24));   // ícone desenhado no paint
        mixerHint.setBounds (head);
        m.removeFromTop (12);

        // Faixas ao vivo + Master à esquerda; saída/ajuste e metrônomo em duas colunas à direita.
        constexpr int stripGap = 10, sideMin = 364;
        const int stripW = juce::jlimit (100, 150, (m.getWidth() - sideMin - 24 - 5 * stripGap) / 5);
        for (int t = 0; t < numTracks; ++t)
        {
            strips[t]->setBounds (m.removeFromLeft (stripW));
            m.removeFromLeft (stripGap);
        }
        masterStrip->setBounds (m.removeFromLeft (stripW));
        m.removeFromLeft (24);

        const int colW = juce::jmin (260, (m.getWidth() - 24) / 2);
        auto side = m.removeFromLeft (colW);
        outputPairLabel.setBounds (side.removeFromTop (20));
        outputCombo.setBounds (side.removeFromTop (28));
        side.removeFromTop (12);
        compensationLabel.setBounds (side.removeFromTop (20));
        compensationSlider.setBounds (side.removeFromTop (28));
        side.removeFromTop (4);
        compensationInfo.setBounds (side.removeFromTop (juce::jmin (54, side.getHeight())));

        m.removeFromLeft (24);
        auto metro = m.removeFromLeft (colW);
        metronomeHeader.setBounds (metro.removeFromTop (20));
        metro.removeFromTop (8);
        {
            auto r = metro.removeFromTop (28);
            signatureLabel.setBounds (r.removeFromLeft (64));
            signatureCombo.setBounds (r.removeFromLeft (72));
            r.removeFromLeft (8);
            tapButton.setBounds (r.removeFromLeft (juce::jmin (64, r.getWidth())));
        }
        metro.removeFromTop (8);
        metronomeVolumeLabel.setBounds (metro.removeFromTop (20));
        metronomeVolumeSlider.setBounds (metro.removeFromTop (28));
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
                 &chromeHeader, &chromeToggle, &chromeProcessLabel, &chromeProcessEditor, &chromeStatusLabel,
                 &chromeTipLabel, &aboutButton };

    if (m == Mode::gravar)
        return { &pageTitle, &pageInfo, &projectButton, &addTrackButton, &importButton, &mixerButton, &exportButton,
                 timeline.get() };

    return {};
}

void MainComponent::applyModeVisibility()
{
    for (auto m : { Mode::bateria, Mode::gravar })
        for (auto* c : pageComponents (m))
            c->setVisible (m == mode);

    // Mixer das fontes ao vivo: painel recolhível da página Gravar.
    std::vector<juce::Component*> mixer { &mixerHeader, &mixerHint, &outputPairLabel, &outputCombo, &compensationLabel,
                                          &compensationSlider, &compensationInfo, &metronomeHeader, &signatureLabel,
                                          &signatureCombo, &tapButton, &metronomeVolumeLabel, &metronomeVolumeSlider,
                                          masterStrip.get() };
    for (auto& s : strips)
        mixer.push_back (s.get());
    for (auto* c : mixer)
        c->setVisible (mode == Mode::gravar && mixerVisible);
}

void MainComponent::setMixerVisible (bool on)
{
    mixerVisible = on;
    mixerButton.setToggleState (on, juce::dontSendNotification);
    settings.set ("ui", "mixer", on);
    settings.save();
    applyModeVisibility();
    resized();
    repaint();
}

// Só interface: visibilidade, layout e a configuração ui.modo. Nunca toca no motor, no gravador ou no dispositivo.
void MainComponent::setMode (Mode m)
{
    if (! modeIsAvailable (m))
        return;

    mode = m;
    settings.set ("ui", "modo", modeId (m));
    settings.save();
    rail.setActiveMode (m);
    applyModeVisibility();
    resized();
    repaint();
}

// ---------------------------------------------------------------------------
// Mixer e entradas (F5)
// ---------------------------------------------------------------------------

void MainComponent::setupMixer()
{
    const ChannelStrip::Config configs[numTracks] = {
        { "Bateria", theme::trackDrums, true, true, false },
        { "Chrome", theme::trackChrome, true, true, false },
        { "Entrada 1", theme::trackInput1, false, true, true, false },   // quem arma é a faixa da timeline
        { "Entrada 2", theme::trackInput2, false, true, true, false },
    };

    for (int t = 0; t < numTracks; ++t)
    {
        strips[t] = std::make_unique<ChannelStrip> (configs[t]);
        addAndMakeVisible (*strips[t]);
        const juce::String key (trackKeys[t]);

        strips[t]->onGain = [this, t] (double db) { engine.setTrackGain (t, dbToGain (db)); };
        strips[t]->onGainCommitted = [this, t, key]
        {
            settings.set ("mixer", key + "Db", strips[t]->getGainDb());
            settings.save();
        };
        strips[t]->onMute = [this, t, key] (bool on)
        {
            engine.setTrackMute (t, on);
            settings.set ("mixer", key + "Mudo", on);
            settings.save();
        };
        strips[t]->onSolo = [this, t, key] (bool on)
        {
            engine.setTrackSolo (t, on);
            settings.set ("mixer", key + "Solo", on);
            settings.save();
        };

        if (t >= trackInput1)
        {
            const int k = t - trackInput1;
            strips[t]->onMonitor = [this, k, key] (bool on)
            {
                engine.setInputMonitor (k, on);
                settings.set ("mixer", key + "Ouvir", on);
                settings.save();
            };
        }
    }

    strips[trackDrums]->setCaption (pluginName);
    strips[trackChrome]->setCaption ("Navegador");

    masterStrip = std::make_unique<ChannelStrip> (ChannelStrip::Config { "Master", theme::accent, true, false, false });
    masterStrip->setCaption (L"Saída");
    addAndMakeVisible (*masterStrip);
    masterStrip->onGain = [this] (double db) { engine.setMasterGain (dbToGain (db)); };
    masterStrip->onGainCommitted = [this]
    {
        settings.set ("mixer", "masterDb", masterStrip->getGainDb());
        settings.save();
    };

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
    // Valores das versões anteriores (F1–F4) viram o padrão do mixer.
    const double legacyDb[numTracks] = {
        (double) settings.get ("saida", "volumeBateriaDb", 0.0),
        (double) settings.get ("chrome", "volumeDb", 0.0),
        0.0, 0.0
    };
    const bool legacyMute[numTracks] = { false, (bool) settings.get ("chrome", "mudo", false), false, false };

    for (int t = 0; t < numTracks; ++t)
    {
        const juce::String key (trackKeys[t]);
        const double db = (double) settings.get ("mixer", key + "Db", legacyDb[t]);
        const bool mute = (bool) settings.get ("mixer", key + "Mudo", legacyMute[t]);
        const bool solo = (bool) settings.get ("mixer", key + "Solo", false);

        strips[t]->setGainDb (db);
        strips[t]->setMute (mute);
        strips[t]->setSolo (solo);
        engine.setTrackGain (t, dbToGain (db));
        engine.setTrackMute (t, mute);
        engine.setTrackSolo (t, solo);

        if (t >= trackInput1)
        {
            const int k = t - trackInput1;
            const bool monitor = (bool) settings.get ("mixer", key + "Ouvir", false);
            strips[t]->setMonitor (monitor);
            engine.setInputMonitor (k, monitor);
            engine.setInputChannel (k, k);
        }
    }

    const double masterDb = (double) settings.get ("mixer", "masterDb", 0.0);
    masterStrip->setGainDb (masterDb);
    engine.setMasterGain (dbToGain (masterDb));

    compensationSlider.setValue ((double) settings.get ("entradas", "ajusteMs", 0.0), juce::dontSendNotification);
}

void MainComponent::updateInputCaptions()
{
    auto* device = deviceManager.getCurrentAudioDevice();
    juce::StringArray activeNames;

    if (device != nullptr)
    {
        const auto names = device->getInputChannelNames();
        const auto active = device->getActiveInputChannels();
        for (int i = 0; i < names.size(); ++i)
            if (active[i])
                activeNames.add (names[i]);
    }

    for (int k = 0; k < numInputTracks; ++k)
        strips[trackInput1 + k]->setCaption (k < activeNames.size() ? activeNames[k]
                                                                    : juce::String (L"sem canal (ative em Áudio...)"));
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
        catalog = *fromKit;
        settings.set ("ssd5", "kit", kitFile.getFullPathName());
        settings.save();
    }
    else
    {
        catalog = DrumCatalog::builtInSsd5();
    }

    if (mappingWindow != nullptr)
        mappingWindow->refresh();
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

    midiRouter.setMapping (p.compile());
    settings.set ("midi", "perfil", p.name);
    settings.save();

    refreshProfileCombo();
    updateGlobalHotkeys();

    if (mappingWindow != nullptr)
        mappingWindow->refresh();
}

void MainComponent::refreshProfileCombo()
{
    profileCombo.clear (juce::dontSendNotification);
    const auto names = profiles.names();
    for (int i = 0; i < names.size(); ++i)
        profileCombo.addItem (names[i], i + 1);
    profileCombo.setText (profiles.current().name, juce::dontSendNotification);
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
    if (mappingWindow != nullptr)
    {
        mappingWindow->toFront (true);
        return;
    }

    mappingWindow = std::make_unique<MappingWindow> (mappingContext);
    mappingWindow->setHotkeyFailures (hotkeyFailures);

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

    const auto& p = profiles.current();

    for (const auto& b : p.keys)
    {
        if (b.key.isEmpty() || juce::KeyPress::createFromDescription (b.key) != key)
            continue;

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
            lastNoteDetail.setText (L"→ " + pluginName + ": " + catalog.nameFor (b.note) + " (" + juce::String (b.note) + L")  ·  força "
                                        + juce::String (b.velocity),
                                    juce::dontSendNotification);
            noteFlash = 1.0f;
        }
        return true;
    }

    // Depois do perfil (que ganha num empate): F5 mostra/esconde o mixer; Ctrl+1..5 troca de modo.
    const auto mods = key.getModifiers();
    if (key.getKeyCode() == juce::KeyPress::F5Key && ! mods.isAnyModifierKeyDown()
        && dynamic_cast<juce::TextEditor*> (juce::Component::getCurrentlyFocusedComponent()) == nullptr)
    {
        if (mode != Mode::gravar)
        {
            mixerVisible = false;   // setMixerVisible abaixo liga
            setMode (Mode::gravar);
        }
        setMixerVisible (! mixerVisible);
        return true;
    }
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

    // As faixas armadas da timeline decidem o que entra: a origem de cada uma escolhe a fonte gravada.
    constexpr int slotDrums = 0, slotChrome = 1, slotInput1 = 2;
    bool armed[4] {};
    for (const auto& t : projectEditor.project().tracks)
        if (t.armed && fixedSlot (t.source) >= 0)
            armed[fixedSlot (t.source)] = true;
    if (! armed[slotDrums] && ! armed[slotChrome] && ! armed[slotInput1] && ! armed[slotInput1 + 1])
    {
        setStatus (L"Arme uma faixa (●) na timeline para gravar.", true);
        return;
    }
    if (armed[slotChrome] && ! chromeCapture.isEnabled() && ! armed[slotDrums]
        && ! armed[slotInput1] && ! armed[slotInput1 + 1])
    {
        setStatus (L"Só a faixa do Chrome está armada e a captura do Chrome está desligada: ligue a captura na página Bateria.", true);
        return;
    }

    Recorder::Metadata meta;
    meta.profile = profiles.current().name;
    meta.kit = catalog.sourceDescription;
    meta.midiTiming = engine.getMidiTiming() == AudioEngine::MidiTiming::steady ? "estavel" : "rapido";
    meta.recordChrome = armed[slotChrome] && chromeCapture.isEnabled();
    meta.chromeProcess = chromeCapture.getExeName();
    meta.inputCompensationSamples = inputCompensationSamples();
    meta.bpm = engine.getTempo();
    meta.beatsPerBar = engine.getBeatsPerBar();
    meta.countInBars = countInBars;
    for (int k = 0; k < numInputTracks; ++k)
    {
        auto& strip = *strips[trackInput1 + k];
        meta.recordInput[k] = armed[slotInput1 + k];
        meta.inputName[k] = strip.getName();
    }
    if (auto* p = engine.getPlugin())
    {
        meta.plugin = p->getName();
        meta.pluginLatencySamples = p->getLatencySamples();
    }

    // O take vai para audio/take-N do projeto e começa no cursor.
    const auto folder = project.nextTakeDir();
    juce::String error;
    if (recorder.startRecording (folder, meta, engine.getPlayhead(), error))
    {
        recordingTakeDir = folder;
        std::copy (std::begin (armed), std::end (armed), std::begin (recordingOrigins));
        if (armed[slotChrome] && ! chromeCapture.isEnabled())
            setStatus (L"Faixa do Chrome armada, mas a captura está desligada (ligue na página Bateria).", true);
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
    if (project.open (juce::File (path), error))
        projectEditor.dispatchPendingMessages();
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
    projectOpened (folder, true);   // taxa, loop e plano já valem para esta gravação
    return true;
}

void MainComponent::projectOpened (const juce::File& folder, bool isNew)
{
    if (isNew)   // metronomo.* é o padrão de projeto novo
        projectEditor.setMeta (juce::jlimit (30.0, 300.0, (double) settings.get ("metronomo", "bpm", 120.0)),
                               juce::jlimit (2, 7, (int) settings.get ("metronomo", "compasso", 4)));
    projectEditor.dispatchPendingMessages();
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
    if (! project.open (folder, error))
    {
        setStatus (error, true);
        return false;
    }
    projectOpened (folder);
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

juce::String MainComponent::sourceCaption (const tl::Source& s) const
{
    switch (s.kind)
    {
        case tl::SourceKind::drums: return L"Bateria · " + pluginName;
        case tl::SourceKind::app:   return L"Chrome · " + chromeCapture.getExeName()
                                           + (chromeCapture.isEnabled() ? juce::String() : juce::String (L" (captura desligada)"));
        case tl::SourceKind::input:
        {
            const int k = juce::jmax (0, s.inputLeft);
            juce::String channel = L"sem canal";
            if (auto* device = deviceManager.getCurrentAudioDevice())
            {
                const auto names = device->getInputChannelNames();
                const auto active = device->getActiveInputChannels();
                for (int i = 0, n = 0; i < names.size(); ++i)
                    if (active[i] && n++ == k)
                        channel = names[i];
            }
            return L"Entrada " + juce::String (k + 1) + L" · " + channel;
        }
        case tl::SourceKind::none: break;
    }
    return L"Importado";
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

    for (int i = 0; i < tl::maxTracks; ++i)
    {
        const auto* t = i < (int) p.tracks.size() ? &p.tracks[(size_t) i] : nullptr;
        timelinePlayer.setSlotGain (i, t != nullptr ? dbToGain (t->gainDb) : 1.0f);
        timelinePlayer.setSlotMute (i, t != nullptr && t->mute);
        timelinePlayer.setSlotSolo (i, t != nullptr && t->solo);
    }
    updateProjectLabels();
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
        // Só as origens armadas viram clipe (a bateria.wav sempre sai do gravador; desarmada, fica só no disco).
        auto armedOnly = *take;
        std::erase_if (armedOnly.files, [this] (const auto& f) { return fixedSlot (f.first) < 0 || ! recordingOrigins[fixedSlot (f.first)]; });
        const int dropped = project.addRecordedTake (armedOnly);   // sem arquivos (take descartado): nada muda
        if (dropped > 0)
            setStatus (L"Limite de " + juce::String (tl::maxTracks) + L" faixas: " + juce::String (dropped)
                           + (dropped == 1 ? L" arquivo do take ficou fora" : L" arquivos do take ficaram fora")
                           + L" do projeto (estão em " + dir.getFileName() + ").",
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
    juce::PopupMenu menu;
    const std::pair<tl::Source, juce::String> origins[] {
        { tl::drumsSource(), L"Bateria" }, { tl::inputSource (0), L"Entrada 1" }, { tl::inputSource (1), L"Entrada 2" },
        { tl::appSource ("chrome.exe"), L"Chrome" }, { tl::Source(), L"Importado" } };
    for (int i = 0; i < 5; ++i)
        menu.addItem (1 + i, origins[i].second);

    juce::Component::SafePointer<MainComponent> safe (this);
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&addTrackButton), [safe, origins] (int id)
    {
        if (safe == nullptr || id <= 0 || ! safe->ensureProject())
            return;
        const auto source = origins[id - 1].first;
        const auto label = origins[id - 1].second;
        if (! safe->projectEditor.apply (L"Nova faixa", [source, label] (tl::Project& p)
                                         { return tl::addTrack (p, source, label).isNotEmpty(); }))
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
        safe->settings.set ("gravacao", "pasta", folder.getParentDirectory().getFullPathName());
        safe->projectOpened (folder, true);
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
    const float master = dbToGain (masterStrip->getGainDb());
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
                text << L" · abaixada " << juce::String (juce::Decibels::gainToDecibels (r.appliedGain), 1).replaceCharacter ('.', ',')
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
// Chrome (F4)
// ---------------------------------------------------------------------------

void MainComponent::applyChromeSettings()
{
    auto exe = chromeProcessEditor.getText().trim();
    if (exe.isEmpty())
        exe = "chrome.exe";
    if (! exe.endsWithIgnoreCase (".exe"))
        exe << ".exe";
    chromeProcessEditor.setText (exe, false);

    const bool on = chromeToggle.getToggleState();
    settings.set ("chrome", "ativo", on);
    settings.set ("chrome", "processo", exe);
    settings.save();

    if (recorder.getState() == Recorder::State::recording && on != chromeCapture.isEnabled())
        setStatus (L"A captura do Chrome mudou durante a gravação: o chrome.wav só existe se ela estava ligada no início.");

    if (! preview)
        chromeCapture.setEnabled (on, exe);
    chromeStatusLabel.setText (chromeCapture.getStatusText(), juce::dontSendNotification);
    timeline->refreshTrackCaptions();
}

} // namespace bb
