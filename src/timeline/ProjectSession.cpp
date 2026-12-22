#include "timeline/ProjectSession.h"

#include "timeline/MidiClip.h"

#include "rec/TakeRecovery.h"
#include "timeline/ProjectJson.h"

#include <juce_audio_formats/juce_audio_formats.h>

namespace bb::tl
{

namespace
{
    constexpr int saveDelayMs = 500;
    const char* const projectFileName = "projeto.json";

    // Arquivos de um take no layout de sempre, com a origem de cada WAV.
    const std::pair<Source, const char*> takeWavs[] {
        { instrumentSource(), "bateria.wav" }, { appSource ("chrome.exe"), "chrome.wav" },
        { inputSource (0), "entrada-1.wav" }, { inputSource (1), "entrada-2.wav" } };
    const char* const takeExtras[] { "bateria.mid", "sessao.json" };

    // Take antigo traz a origem sem dispositivo MIDI: instrumento casa por tipo.
    // Faixa nova com um instrumento novo para a origem do take antigo; "" se não cabe (faixas ou instrumentos).
    bool sameOrigin (const Source& track, const Source& file)
    {
        return track.kind == SourceKind::instrument ? file.kind == SourceKind::instrument : track == file;
    }

    // Reaproveita um instrumento da mesma origem; só cria um novo se não há.
    juce::String addTrackForSource (Project& p, const Source& source)
    {
        if ((int) p.tracks.size() >= maxTracks)
            return {};
        const auto name = sourceDefaultName (source);
        // MIDI: reaproveita só se há exatamente um instrumento MIDI (senão a origem é ambígua).
        const Instrument* reuse = nullptr;
        int matches = 0;
        for (const auto& inst : p.instruments)
            if (sameOrigin (sourceOf (inst.input), source))
            {
                reuse = reuse != nullptr ? reuse : &inst;
                ++matches;
            }
        if (reuse != nullptr && (source.kind != SourceKind::instrument || matches == 1))
            return addTrack (p, reuse->id, name);
        if ((int) p.instruments.size() >= maxInstruments)
            return {};
        return addTrack (p, addInstrument (p, inputOf (source), name), name);
    }

    struct WavInfo { SamplePos length = 0; double sampleRate = 0; };

    WavInfo readWavInfo (const juce::File& file)
    {
        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));
        if (reader == nullptr)
            return {};
        return { (SamplePos) reader->lengthInSamples, reader->sampleRate };
    }

    template <typename Key>
    struct KeyedClip { Key key; Clip clip; };

    // Um clipe por arquivo legível, em start (I/O de leitura; chamar fora da edição). Arquivo vazio/ilegível sai.
    template <typename Key>
    std::vector<KeyedClip<Key>> buildClips (const std::vector<std::pair<Key, juce::File>>& files,
                                            const juce::File& audio, SamplePos start)
    {
        std::vector<KeyedClip<Key>> clips;
        for (const auto& [key, file] : files)
        {
            const auto info = readWavInfo (file);
            if (info.length <= 0)
                continue;
            Clip c;
            c.id = newId();
            c.file = file.getRelativePathFrom (audio).replaceCharacter ('\\', '/');
            c.start = start;
            c.length = info.length;
            c.fileLength = info.length;
            clips.push_back ({ key, std::move (c) });
        }
        return clips;
    }

    // Camadas do looper (audio/looper/<id>-<n>.wav) que o projeto salvo não usa mais (nem como camada nem como
    // clipe). As que ainda estão na memória (refazer, aparar) são regravadas pelo LooperSession se voltarem.
    void deleteUnusedLayerFiles (const juce::File& audio, const Project& p)
    {
        const auto dir = audio.getChildFile ("looper");
        if (! dir.isDirectory())
            return;
        juce::StringArray used;
        for (const auto& l : p.looper.loops)
            for (const auto& f : l.layers)
                used.add (f);
        for (const auto& t : p.tracks)
            for (const auto& c : t.clips)
                used.add (c.file);
        for (const auto& f : dir.findChildFiles (juce::File::findFiles, false, "*.wav"))
            if (looper::isLayerFileName (f.getFileName()) && ! used.contains ("looper/" + f.getFileName()))
                f.deleteFile();
    }
}

ProjectSession::ProjectSession (ProjectEditor& e) : editor (e) {}

ProjectSession::~ProjectSession()
{
    if (savePending)
    {
        juce::String error;
        saveNow (error);
    }
}

juce::File ProjectSession::audioDir() const
{
    return isOpen() ? projectFolder.getChildFile ("audio") : juce::File();
}

bool ProjectSession::create (const juce::File& folder, int sampleRate, juce::String& error)
{
    if (folder.getChildFile (projectFileName).exists())
    {
        error = L"Já existe um projeto em " + folder.getFullPathName();
        return false;
    }
    if (! folder.getChildFile ("audio").createDirectory())
    {
        error = L"Não foi possível criar a pasta " + folder.getFullPathName();
        return false;
    }

    Project p;
    p.sampleRate = sampleRate;   // sem faixas: o usuário cria as que quiser

    if (! saveProject (p, folder.getChildFile (projectFileName), error))
        return false;

    if (isOpen() && (savePending || beforeSave))   // o projeto anterior: mudanças por salvar ou estado dos plugins
    {
        juce::String ignored;
        saveNow (ignored);
    }
    projectFolder = folder;
    editor.reset (std::move (p));
    return true;
}

bool ProjectSession::open (const juce::File& folder, juce::String& error, const LegacyDrumSettings& legacy)
{
    Project p;
    if (! loadProject (folder.getChildFile (projectFileName), p, error, legacy))
    {
        if (error.isEmpty())
            error = L"Não foi possível abrir o projeto em " + folder.getFullPathName();
        return false;
    }

    if (isOpen() && (savePending || beforeSave))
    {
        juce::String ignored;
        saveNow (ignored);
    }
    projectFolder = folder;
    editor.reset (std::move (p));
    return true;
}

juce::File ProjectSession::nextTakeDir()
{
    const auto audio = audioDir();
    int highest = 0;
    for (const auto& dir : audio.findChildFiles (juce::File::findDirectories, false, "take-*"))
    {
        const auto suffix = dir.getFileName().fromFirstOccurrenceOf ("take-", false, false);
        if (suffix.isNotEmpty() && suffix.containsOnly ("0123456789"))
            highest = juce::jmax (highest, suffix.getIntValue());
    }
    return audio.getChildFile ("take-" + juce::String (highest + 1));
}

bool ProjectSession::placeTakeFiles (const juce::String& actionName, const TakeFiles& files, SamplePos start,
                                     int& dropped)
{
    dropped = 0;

    // Lê as durações antes (I/O fora da edição).
    const auto clips = buildClips (files, audioDir(), start);
    if (clips.empty())
        return false;

    return editor.apply (actionName, [&clips, &dropped] (Project& p)
    {
        bool changed = false;
        for (const auto& nc : clips)
        {
            const auto& source = nc.key;
            juce::String trackId;
            for (const auto& t : p.tracks)
                if (const auto* inst = trackInstrument (p, t); t.armed && inst != nullptr && sameOrigin (sourceOf (inst->input), source))
                {
                    trackId = t.id;
                    break;
                }
            if (trackId.isEmpty())
            {
                trackId = addTrackForSource (p, source);
                if (trackId.isEmpty())
                {
                    ++dropped;    // 16 faixas: sem lugar para este arquivo
                    continue;
                }
                findTrack (p, trackId)->armed = true;
            }
            changed = placeClip (p, trackId, nc.clip) || changed;
        }
        return changed;
    });
}

int ProjectSession::addRecordedTake (const Recorder::Take& take, const juce::String& actionName)
{
    int dropped = 0;
    if (! isOpen())
        return dropped;

    // Lê as durações antes (I/O fora da edição).
    auto clips = buildClips (take.files, audioDir(), take.timelineStart);
    if (clips.empty())
        return dropped;
    // Faixa que grava notas: o clipe é o .mid do take (sem nenhuma nota, fica o áudio).
    for (auto& nc : clips)
        if (const auto* t = findTrack (editor.project(), nc.key); t != nullptr && t->recordNotes)
            audioClipToNotes (nc.clip, audioDir(), editor.project().sampleRate);

    editor.apply (actionName, [&clips, &dropped] (Project& p)
    {
        bool changed = false;
        for (const auto& nc : clips)
        {
            auto trackId = nc.key;
            if (findTrack (p, trackId) == nullptr)
            {
                // A faixa foi apagada durante a gravação: faixa nova sem origem, com o nome do arquivo.
                // (caminho relativo "take-N/x.wav": o nome sai do texto, juce::File exige caminho absoluto)
                const auto fileName = nc.clip.file.fromLastOccurrenceOf ("/", false, false);
                trackId = addTrack (p, juce::String(), fileName.upToLastOccurrenceOf (".", false, false));
                if (trackId.isEmpty())
                {
                    ++dropped;    // 16 faixas: sem lugar para este arquivo
                    continue;
                }
            }
            changed = placeClip (p, trackId, nc.clip) || changed;
        }
        return changed;
    });
    return dropped;
}

juce::StringArray ProjectSession::recoverInterruptedTakes()
{
    juce::StringArray recovered;
    if (! isOpen())
        return recovered;

    juce::Array<juce::File> done;
    for (const auto& dir : takerecovery::findInterrupted (audioDir()))
    {
        const auto relative = [this] (const juce::File& f)
        { return f.getRelativePathFrom (audioDir()).replaceCharacter ('\\', '/'); };

        Recorder::Take take;
        if (takerecovery::rebuild (dir, take))
        {
            // Já no projeto (caiu entre salvar e apagar o marcador): não duplica.
            bool present = false;
            for (const auto& t : editor.project().tracks)
                for (const auto& c : t.clips)
                    for (const auto& [id, file] : take.files)
                        present = present || c.file == relative (file);
            if (! present)
            {
                if (addRecordedTake (take, L"Recuperar take") > 0)
                    continue;   // não coube: o marcador fica para a próxima vez
                recovered.add (dir.getFileName());
            }
        }
        done.add (dir);
    }

    juce::String error;
    if (! done.isEmpty() && saveNow (error))
        for (const auto& dir : done)
            takerecovery::clear (dir);
    return recovered;
}

bool ProjectSession::copyOldTake (const juce::File& takeFolder, const juce::File& destDir, int projectRate,
                                  TakeFiles& copied, juce::String& error, const std::function<bool (float)>& progress)
{
    copied.clear();
    TakeFiles sources;
    for (const auto& [source, name] : takeWavs)
    {
        const auto f = takeFolder.getChildFile (name);
        if (! f.existsAsFile())
            continue;
        const auto info = readWavInfo (f);
        if (info.length <= 0)
            continue;
        if (juce::roundToInt (info.sampleRate) != projectRate)
        {
            error = L"O take está em " + juce::String (juce::roundToInt (info.sampleRate)) + L" Hz e o projeto em "
                    + juce::String (projectRate) + L" Hz.";
            return false;
        }
        sources.emplace_back (source, f);
    }
    if (sources.empty())
    {
        error = L"Nenhum áudio de take em " + takeFolder.getFullPathName();
        return false;
    }

    if (! destDir.createDirectory())
    {
        error = L"Não foi possível criar a pasta " + destDir.getFullPathName();
        return false;
    }

    // Copia em blocos de 1 MB, informando o progresso pelo total de bytes (dá para cancelar no meio).
    std::vector<juce::File> all;
    for (const auto& [source, f] : sources)
        all.push_back (f);
    for (const auto* name : takeExtras)
        if (const auto f = takeFolder.getChildFile (name); f.existsAsFile())
            all.push_back (f);
    juce::int64 total = 0, done = 0;
    for (const auto& f : all)
        total += f.getSize();

    const auto fail = [&] (const juce::String& message)
    {
        destDir.deleteRecursively();
        copied.clear();
        error = message;
        return false;
    };

    std::vector<char> buffer (1 << 20);
    for (const auto& f : all)
    {
        const auto target = destDir.getChildFile (f.getFileName());
        enum class Outcome { ok, ioError, cancelled } outcome = Outcome::ok;
        {
            juce::FileInputStream in (f);
            juce::FileOutputStream out (target);
            if (! in.openedOk() || ! out.openedOk())
                outcome = Outcome::ioError;
            while (outcome == Outcome::ok)
            {
                const int n = in.read (buffer.data(), (int) buffer.size());
                if (n <= 0)
                    break;
                if (! out.write (buffer.data(), (size_t) n))
                    outcome = Outcome::ioError;
                done += n;
                if (progress && ! progress (total > 0 ? (float) ((double) done / (double) total) : 1.0f))
                    outcome = Outcome::cancelled;
            }
            out.flush();
            if (outcome == Outcome::ok && out.getStatus().failed())
                outcome = Outcome::ioError;
        }   // arquivos fechados antes de apagar a pasta
        if (outcome == Outcome::cancelled)
            return fail (L"Abrir take antigo cancelado.");
        if (outcome == Outcome::ioError)
            return fail (L"Não foi possível copiar " + f.getFullPathName());
        for (const auto& [source, src] : sources)
            if (src == f)
                copied.emplace_back (source, target);
    }
    return true;
}

bool ProjectSession::placeCopiedTake (const TakeFiles& copied, juce::String& error)
{
    if (! isOpen())
    {
        error = L"Nenhum projeto aberto.";
        return false;
    }
    int dropped = 0;
    const bool placed = placeTakeFiles (L"Abrir take antigo", copied, 0, dropped);
    if (dropped > 0)
    {
        error = L"Limite de " + juce::String (maxTracks) + L" faixas: " + juce::String (dropped)
                + (dropped == 1 ? L" arquivo do take ficou fora." : L" arquivos do take ficaram fora.");
        return false;
    }
    if (! placed)
    {
        error = L"Não foi possível pôr o take no projeto.";
        return false;
    }
    return true;
}

bool ProjectSession::importOldTakeFolder (const juce::File& takeFolder, juce::String& error)
{
    if (! isOpen())
    {
        error = L"Nenhum projeto aberto.";
        return false;
    }

    TakeFiles copied;
    if (! copyOldTake (takeFolder, nextTakeDir(), editor.project().sampleRate, copied, error))
        return false;
    return placeCopiedTake (copied, error);
}

void ProjectSession::scheduleSave()
{
    if (! isOpen())
        return;
    savePending = true;
    startTimer (saveDelayMs);
}

bool ProjectSession::saveNow (juce::String& error)
{
    stopTimer();
    savePending = false;
    if (! isOpen())
    {
        error = L"Nenhum projeto aberto.";
        return false;
    }
    if (beforeSave)
        beforeSave();
    if (! saveProject (editor.project(), projectFolder.getChildFile (projectFileName), error))
        return false;
    if (looperAttached)
        deleteUnusedLayerFiles (audioDir(), editor.project());
    return true;
}

void ProjectSession::timerCallback()
{
    juce::String error;
    if (! saveNow (error) && onSaveError)
        onSaveError (error);
}

} // namespace bb::tl
