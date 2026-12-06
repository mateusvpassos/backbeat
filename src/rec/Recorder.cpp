#include "rec/Recorder.h"

namespace bb
{

namespace
{
    bool isNoteOnBytes (const std::uint8_t* d, int size) { return size >= 3 && (d[0] & 0xF0) == 0x90 && d[2] > 0; }

    bool isMono (const tl::Source& s) { return s.kind == tl::SourceKind::input && s.inputRight < 0; }

    juce::String kindName (tl::SourceKind k)
    {
        switch (k)
        {
            case tl::SourceKind::instrument: return "bateria";
            case tl::SourceKind::input: return "entrada";
            case tl::SourceKind::app:   return "programa";
            case tl::SourceKind::none:  break;
        }
        return "nenhuma";
    }
}

Recorder::Recorder (AudioEngine& e) : engine (e)
{
    recorded.reserve (1 << 16);
}

Recorder::~Recorder()
{
    // O dono deve parar o áudio antes. Se ainda houver gravação, fecha os arquivos do jeito possível.
    if (state == State::recording || state == State::finishing)
    {
        engine.requestStop();
        drainRecordedMidi();
    }
    for (auto& w : writers)
        if (w != nullptr)
            w->finish();
}

void Recorder::finishAllWriters()
{
    for (auto& w : writers)
        if (w != nullptr)
            w->finish();
    writers.clear();
}

float Recorder::getDiskFillLevel() const noexcept
{
    float level = 0.0f;
    for (const auto& w : writers)
        if (w != nullptr)
            level = juce::jmax (level, w->getFillLevel());
    return level;
}

juce::File Recorder::defaultRecordingsDirectory()
{
    return juce::File::getSpecialLocation (juce::File::userMusicDirectory).getChildFile ("Backbeat");
}

void Recorder::setState (State s)
{
    if (state == s)
        return;
    state = s;
    if (onStateChanged)
        onStateChanged();
}

double Recorder::getPositionSeconds() const
{
    const double sr = engine.getSampleRate();
    return sr > 0.0 ? (double) engine.getTransportPosition() / sr : 0.0;
}

// ---------------------------------------------------------------------------
// Gravar
// ---------------------------------------------------------------------------

bool Recorder::startRecording (const juce::File& takeDir, const Metadata& meta, tl::SamplePos timelineStart,
                               juce::String& error)
{
    if (state != State::idle)
    {
        error = L"Pare antes de gravar de novo.";
        return false;
    }

    const double sr = engine.getSampleRate();
    if (sr <= 0.0)
    {
        error = L"O dispositivo de áudio não está aberto.";
        return false;
    }

    if (meta.tracks.empty())
    {
        error = L"Nenhuma faixa armada para gravar.";
        return false;
    }
    if ((int) meta.tracks.size() > tl::maxTracks)
    {
        error = L"Faixas demais para gravar.";
        return false;
    }
    // Última guarda (a UI já manda stems sanitizados e únicos): nada de caminho, nome vazio ou repetido.
    juce::StringArray stems;
    bool slotUsed[tl::maxTracks] {};
    for (const auto& spec : meta.tracks)
    {
        if (! juce::isPositiveAndBelow (spec.slot, tl::maxTracks))
        {
            error = L"Faixa fora do limite do motor (slot " + juce::String (spec.slot) + L").";
            return false;
        }
        if (slotUsed[spec.slot])
        {
            error = L"Duas faixas gravando no mesmo canal (slot " + juce::String (spec.slot) + L").";
            return false;
        }
        slotUsed[spec.slot] = true;

        const auto stem = spec.fileStem.trim().toLowerCase();
        const bool badName = stem.isEmpty() || spec.fileStem.containsAnyOf ("/\\:") || stem == ".."
                          || spec.fileStem.endsWithChar ('.') || spec.fileStem.endsWithChar (' ');
        if (badName || stems.contains (stem))
        {
            error = L"Nome de arquivo de faixa inválido ou repetido: " + spec.fileStem;
            return false;
        }
        stems.add (stem);
    }

    startedAt = juce::Time::getCurrentTime();
    const auto folder = takeDir;
    if (folder.exists() && (! folder.isDirectory() || folder.getNumberOfChildFiles (juce::File::findFilesAndDirectories) > 0))
    {
        error = L"A pasta do take já tem arquivos: " + folder.getFullPathName();
        return false;
    }
    currentFolder = folder;
    currentMeta = meta;   // deleteTakeFiles usa os stems
    createdTakeDir = ! folder.exists();

    if (! folder.createDirectory())
    {
        error = L"Não foi possível criar a pasta " + folder.getFullPathName();
        return false;
    }

    // 10 s de folga no FIFO: o disco pode engasgar sem perder áudio.
    for (const auto& spec : meta.tracks)
    {
        auto w = DiskWriter::createWav (folder.getChildFile (spec.fileStem + ".wav"), sr, isMono (spec.source) ? 1 : 2,
                                        24, 10.0, error);
        if (w == nullptr)
        {
            finishAllWriters();
            deleteTakeFiles();
            return false;
        }
        writers.push_back (std::move (w));
    }

    TimedMidi leftover;
    while (engine.popRecordedMidi (leftover)) {} // descarta restos
    recorded.clear();
    liveNoteCount = 0;
    midiDroppedAtStart = engine.getRecordedMidiDropped();
    currentTimelineStart = timelineStart;
    recordSampleRate = sr;

    RecordTargets targets;
    tl::SourceKind kinds[tl::maxTracks] {};
    for (size_t k = 0; k < meta.tracks.size(); ++k)
    {
        const auto& spec = meta.tracks[k];
        targets.trackWriters[spec.slot] = writers[k].get();
        kinds[spec.slot] = spec.source.kind;
        // Canal de instrumento que a faixa grava: instrumento + efeitos ligados (entrada/programa: só efeitos).
        targets.latency[spec.slot] = engine.getInstrumentLatency (engine.getTrackRecordSource (spec.slot));
    }
    targets.inputCompensation = meta.inputCompensationSamples;

    // Cada faixa descarta um começo diferente (recordSkipFor): o fim é completado para igualar os tamanhos.
    endPadding.clear();
    latencies.clear();
    // Referência: o menor começo descartado (programas e nenhuma descartam a maior latência, então só
    // instrumentos ficam abaixo dela; um take só de entradas completa a compensação inteira).
    const int maxLatency = maxRecordedInstrumentLatency (targets, kinds);
    int minSkip = maxLatency;
    for (const auto& spec : meta.tracks)
        minSkip = juce::jmin (minSkip, recordSkipFor (targets, kinds, spec.slot));
    for (const auto& spec : meta.tracks)
    {
        endPadding.push_back (recordSkipFor (targets, kinds, spec.slot) - minSkip);
        latencies.push_back (spec.source.kind == tl::SourceKind::instrument ? targets.latency[spec.slot]
                                                                            : maxLatency + targets.latency[spec.slot]);
    }
    targets.countInBeats = juce::jmax (0, meta.countInBars) * juce::jmax (1, meta.beatsPerBar);
    targets.timelineStart = timelineStart;

    if (! engine.requestRecord (targets))
    {
        finishAllWriters();
        deleteTakeFiles();
        error = engine.sampleRateMatches() ? juce::String (L"O transporte está ocupado.")
                                           : juce::String (L"A taxa de amostragem do dispositivo é diferente da do projeto.");
        return false;
    }

    setState (State::recording);
    message (targets.countInBeats > 0 ? juce::String (L"Contagem... a gravação começa no tempo 1.")
                                      : L"Gravando em " + folder.getFileName());
    return true;
}

void Recorder::deleteTakeFiles()
{
    // Só o que esta gravação cria (a pasta começou vazia); a pasta só se foi criada aqui e ficou vazia.
    for (const auto& spec : currentMeta.tracks)
        currentFolder.getChildFile (spec.fileStem + ".wav").deleteFile();
    for (const auto& spec : currentMeta.tracks)
        if (spec.source.kind == tl::SourceKind::instrument)
            currentFolder.getChildFile (spec.fileStem + ".mid").deleteFile();
    for (const auto* name : { "sessao.json" })
        currentFolder.getChildFile (name).deleteFile();
    if (createdTakeDir && currentFolder.isDirectory()
        && currentFolder.getNumberOfChildFiles (juce::File::findFilesAndDirectories) == 0)
        currentFolder.deleteFile();
}

void Recorder::drainRecordedMidi()
{
    TimedMidi e;
    while (engine.popRecordedMidi (e))
    {
        recorded.push_back (e);
        if (isNoteOnBytes (e.data, e.size))
            ++liveNoteCount;
    }
}

void Recorder::finishRecording()
{
    drainRecordedMidi();

    // Faixas que descartaram mais do começo (entradas, latências diferentes) foram gravadas adiantadas:
    // completa o fim com o mesmo tanto de silêncio para terem o mesmo tamanho das outras. A thread de áudio
    // já largou os writers: aqui a escrita é só desta thread.
    // Fecha antes de medir: getWrittenSamples só conta o que a thread de disco já gravou.
    const int compensation = juce::jmax (0, currentMeta.inputCompensationSamples);
    std::int64_t lengthSamples = 0;     // tamanho dos WAVs (já completados)
    std::int64_t capturedSamples = 0;   // o que veio do áudio (sem o silêncio do fim): 0 = parou antes de começar
    std::uint64_t droppedAudio = 0;
    for (size_t k = 0; k < writers.size(); ++k)
    {
        const int pad = k < endPadding.size() ? endPadding[k] : 0;
        for (int left = pad; left > 0; left -= 4096)
            writers[k]->writeSilence (juce::jmin (4096, left));
        writers[k]->finish();
        droppedAudio += writers[k]->getDroppedSamples();
        const auto written = (std::int64_t) writers[k]->getWrittenSamples();
        lengthSamples = juce::jmax (lengthSamples, written);
        capturedSamples = juce::jmax (capturedSamples, written - pad);
    }
    writers.clear();
    const double duration = (double) lengthSamples / recordSampleRate;

    // Parou na contagem (ou antes do primeiro bloco): não sobra take vazio.
    if (capturedSamples <= 0 && recorded.empty())
    {
        deleteTakeFiles();
        message (L"Gravação cancelada antes de começar.");
        return;
    }

    auto take = std::make_unique<Take>();
    take->folder = currentFolder;
    take->noteCount = liveNoteCount;
    take->timelineStart = currentTimelineStart;
    for (const auto& spec : currentMeta.tracks)
    {
        take->files.emplace_back (spec.trackId, currentFolder.getChildFile (spec.fileStem + ".wav"));
    }

    // Uma .mid por faixa de instrumento, só com as notas do slot dela (canal original).
    bool midiOk = true;
    for (const auto& spec : currentMeta.tracks)
    {
        if (spec.source.kind != tl::SourceKind::instrument)
            continue;
        std::vector<TakeEvent> events;
        for (const auto& r : recorded)
        {
            if ((int) r.slot != spec.slot)
                continue;
            TakeEvent e;
            e.timeSec = (double) r.samplePos / recordSampleRate;
            e.size = r.size;
            for (int i = 0; i < 3; ++i)
                e.data[i] = r.data[i];
            events.push_back (e);
        }
        midiOk = takefiles::writeMidiFile (currentFolder.getChildFile (spec.fileStem + ".mid"), events,
                                           currentMeta.bpm, spec.fileStem, currentMeta.beatsPerBar) && midiOk;
        take->events.insert (take->events.end(), events.begin(), events.end());
    }
    std::stable_sort (take->events.begin(), take->events.end(),
                      [] (const TakeEvent& a, const TakeEvent& b) { return a.timeSec < b.timeSec; });
    take->durationSec = juce::jmax (duration, take->events.empty() ? 0.0 : take->events.back().timeSec);

    const auto droppedMidi = engine.getRecordedMidiDropped() - midiDroppedAtStart;

    // sessao.json
    auto* root = new juce::DynamicObject();
    root->setProperty ("versao", 2);
    root->setProperty ("inicio", startedAt.toISO8601 (true));
    root->setProperty ("duracaoSegundos", take->durationSec);
    root->setProperty ("taxaAmostragem", recordSampleRate);
    root->setProperty ("bpm", currentMeta.bpm);
    root->setProperty ("compasso", juce::String (currentMeta.beatsPerBar) + "/4");
    root->setProperty ("contagemCompassos", currentMeta.countInBars);
    root->setProperty ("tempoDasNotas", currentMeta.midiTiming);
    root->setProperty ("notas", take->noteCount);

    juce::Array<juce::var> tracks;
    for (size_t k = 0; k < currentMeta.tracks.size(); ++k)
    {
        const auto& spec = currentMeta.tracks[k];
        const int latency = k < latencies.size() ? latencies[k] : 0;
        auto* t = new juce::DynamicObject();
        t->setProperty ("tipo", "audio");
        t->setProperty ("faixa", spec.trackId);
        t->setProperty ("arquivo", spec.fileStem + ".wav");
        t->setProperty ("origem", kindName (spec.source.kind));
        t->setProperty ("canais", isMono (spec.source) ? 1 : 2);
        t->setProperty ("bits", 24);
        switch (spec.source.kind)
        {
            case tl::SourceKind::input:
            {
                juce::Array<juce::var> channels { spec.source.inputLeft };
                if (spec.source.inputRight >= 0)
                    channels.add (spec.source.inputRight);
                t->setProperty ("canaisDeEntrada", channels);
                t->setProperty ("compensacaoDeLatenciaAmostras", compensation);
                t->setProperty ("compensacaoDeLatenciaMs", compensation * 1000.0 / recordSampleRate);
                break;
            }
            case tl::SourceKind::app:
                t->setProperty ("processo", spec.source.appExe);
                t->setProperty ("latenciaPluginCompensadaAmostras", latency);
                break;
            case tl::SourceKind::instrument:
                t->setProperty ("plugin", spec.plugin);
                t->setProperty ("perfil", spec.profile);
                t->setProperty ("kit", spec.kit);
                t->setProperty ("arquivoMidi", spec.fileStem + ".mid");
                t->setProperty ("latenciaPluginCompensadaAmostras", latency);
                break;
            case tl::SourceKind::none:
                break;
        }
        tracks.add (juce::var (t));
    }
    root->setProperty ("faixas", tracks);

    auto* losses = new juce::DynamicObject();
    losses->setProperty ("eventosMidi", (int) droppedMidi);
    losses->setProperty ("amostrasDeAudio", (juce::int64) droppedAudio);
    root->setProperty ("perdas", juce::var (losses));

    currentFolder.getChildFile ("sessao.json").replaceWithText (juce::JSON::toString (juce::var (root)), false, false, "\n");

    lastTake = std::move (take);
    recorded.clear();

    if (droppedAudio > 0 || droppedMidi > 0)
        message (L"Gravação salva, mas com perdas (áudio: " + juce::String ((juce::int64) droppedAudio)
                     + " amostras, MIDI: " + juce::String ((int) droppedMidi) + L" eventos). O disco está lento?", true);
    else if (! midiOk)
        message (L"Áudio salvo, mas não foi possível gravar o .mid de uma faixa.", true);
    else
        message (L"Gravação salva: " + currentFolder.getFileName() + " (" + juce::String (lastTake->noteCount)
                 + L" notas, " + juce::String (lastTake->durationSec, 1).replaceCharacter ('.', ',') + " s)");
}

// ---------------------------------------------------------------------------
// Parar e acompanhar
// ---------------------------------------------------------------------------

void Recorder::stop()
{
    if (state != State::recording)
        return;

    finishingFrom = state;
    engine.requestStop();
    setState (State::finishing);
}

void Recorder::poll()
{
    if (state == State::recording)
    {
        drainRecordedMidi();

        // A thread de áudio parou sozinha (ex.: dispositivo fechou)?
        if (engine.takeResourcesReleased())
        {
            finishingFrom = State::recording;
            setState (State::finishing);
        }
    }

    if (state != State::finishing)
        return;

    drainRecordedMidi();

    if (engine.getTransportState() != TransportState::idle && ! engine.takeResourcesReleased())
        return; // a thread de áudio ainda não largou os recursos

    engine.takeResourcesReleased(); // zera o aviso, se ainda estiver marcado

    if (finishingFrom == State::recording)
        finishRecording();

    setState (State::idle);
}

} // namespace bb
