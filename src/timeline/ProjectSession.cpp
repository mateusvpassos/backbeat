#include "timeline/ProjectSession.h"

#include "timeline/ProjectJson.h"

#include <juce_audio_formats/juce_audio_formats.h>

namespace bb::tl
{

namespace
{
    constexpr int saveDelayMs = 500;
    const char* const projectFileName = "projeto.json";

    // Arquivos de um take no layout de sempre, com a origem de cada WAV.
    const std::pair<Origin, const char*> takeWavs[] {
        { Origin::bateria, "bateria.wav" }, { Origin::chrome, "chrome.wav" },
        { Origin::entrada1, "entrada-1.wav" }, { Origin::entrada2, "entrada-2.wav" } };
    const char* const takeExtras[] { "bateria.mid", "sessao.json" };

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
    p.sampleRate = sampleRate;
    const auto drums = addTrack (p, Origin::bateria, originLabel (Origin::bateria));
    findTrack (p, drums)->armed = true;

    if (! saveProject (p, folder.getChildFile (projectFileName), error))
        return false;

    if (savePending)          // o projeto anterior ainda tinha mudanças por salvar
    {
        juce::String ignored;
        saveNow (ignored);
    }
    projectFolder = folder;
    editor.reset (std::move (p));
    return true;
}

bool ProjectSession::open (const juce::File& folder, juce::String& error)
{
    Project p;
    if (! loadProject (folder.getChildFile (projectFileName), p, error))
    {
        if (error.isEmpty())
            error = L"Não foi possível abrir o projeto em " + folder.getFullPathName();
        return false;
    }

    if (savePending)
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

bool ProjectSession::placeTakeFiles (const juce::String& actionName,
                                     const std::vector<std::pair<Origin, juce::File>>& files, SamplePos start)
{
    // Lê as durações antes (I/O fora da edição).
    struct NewClip { Origin origin; Clip clip; };
    std::vector<NewClip> clips;
    const auto audio = audioDir();
    for (const auto& [origin, file] : files)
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
        clips.push_back ({ origin, std::move (c) });
    }
    if (clips.empty())
        return false;

    return editor.apply (actionName, [&clips] (Project& p)
    {
        bool changed = false;
        for (const auto& nc : clips)
        {
            juce::String trackId;
            for (const auto& t : p.tracks)
                if (t.armed && t.origin == nc.origin)
                {
                    trackId = t.id;
                    break;
                }
            if (trackId.isEmpty())
            {
                trackId = addTrack (p, nc.origin, originLabel (nc.origin));
                if (trackId.isEmpty())
                    continue;     // 16 faixas: sem lugar para este arquivo
                findTrack (p, trackId)->armed = true;
            }
            changed = placeClip (p, trackId, nc.clip) || changed;
        }
        return changed;
    });
}

void ProjectSession::addRecordedTake (const Recorder::Take& take)
{
    if (isOpen())
        placeTakeFiles (L"Gravar", take.files, take.timelineStart);
}

bool ProjectSession::importOldTakeFolder (const juce::File& takeFolder, juce::String& error)
{
    if (! isOpen())
    {
        error = L"Nenhum projeto aberto.";
        return false;
    }

    std::vector<std::pair<Origin, juce::File>> sources;
    for (const auto& [origin, name] : takeWavs)
    {
        const auto f = takeFolder.getChildFile (name);
        if (! f.existsAsFile())
            continue;
        const auto info = readWavInfo (f);
        if (info.length <= 0)
            continue;
        if (juce::roundToInt (info.sampleRate) != editor.project().sampleRate)
        {
            error = L"O take está em " + juce::String (juce::roundToInt (info.sampleRate)) + L" Hz e o projeto em "
                    + juce::String (editor.project().sampleRate) + L" Hz.";
            return false;
        }
        sources.emplace_back (origin, f);
    }
    if (sources.empty())
    {
        error = L"Nenhum áudio de take em " + takeFolder.getFullPathName();
        return false;
    }

    const auto dest = nextTakeDir();
    if (! dest.createDirectory())
    {
        error = L"Não foi possível criar a pasta " + dest.getFullPathName();
        return false;
    }

    std::vector<std::pair<Origin, juce::File>> copied;
    for (const auto& [origin, f] : sources)
    {
        const auto target = dest.getChildFile (f.getFileName());
        if (! f.copyFileTo (target))
        {
            dest.deleteRecursively();
            error = L"Não foi possível copiar " + f.getFullPathName();
            return false;
        }
        copied.emplace_back (origin, target);
    }
    for (const auto* name : takeExtras)
        if (const auto f = takeFolder.getChildFile (name); f.existsAsFile())
            f.copyFileTo (dest.getChildFile (name));

    if (! placeTakeFiles (L"Abrir take antigo", copied, 0))
    {
        error = L"Não foi possível pôr o take no projeto (16 faixas?).";
        return false;
    }
    return true;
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
    return saveProject (editor.project(), projectFolder.getChildFile (projectFileName), error);
}

void ProjectSession::timerCallback()
{
    juce::String error;
    if (! saveNow (error) && onSaveError)
        onSaveError (error);
}

} // namespace bb::tl
