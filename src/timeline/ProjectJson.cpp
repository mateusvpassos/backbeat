#include "timeline/ProjectJson.h"

#include <algorithm>

namespace bb::tl
{

namespace
{
    Origin originFromId (const juce::String& s)
    {
        for (auto o : { Origin::bateria, Origin::chrome, Origin::entrada1, Origin::entrada2 })
            if (originId (o) == s)
                return o;
        return Origin::importado;
    }

    juce::var obj (juce::DynamicObject* o) { return juce::var (o); }
}

juce::var toVar (const Project& p)
{
    auto* root = new juce::DynamicObject();
    root->setProperty ("versao", 1);
    root->setProperty ("taxa", p.sampleRate);
    root->setProperty ("bpm", p.bpm);
    root->setProperty ("compasso", p.beatsPerBar);

    auto* loop = new juce::DynamicObject();
    loop->setProperty ("inicio", (juce::int64) p.loopStart);
    loop->setProperty ("fim", (juce::int64) p.loopEnd);
    loop->setProperty ("ligado", p.loopOn);
    root->setProperty ("loop", obj (loop));

    juce::Array<juce::var> tracks;
    for (const auto& t : p.tracks)
    {
        auto* to = new juce::DynamicObject();
        to->setProperty ("id", t.id);
        to->setProperty ("nome", t.name);
        to->setProperty ("origem", originId (t.origin));
        to->setProperty ("ganhoDb", (double) t.gainDb);
        to->setProperty ("mudo", t.mute);
        to->setProperty ("solo", t.solo);
        to->setProperty ("armada", t.armed);

        juce::Array<juce::var> clips;
        for (const auto& c : t.clips)
        {
            auto* co = new juce::DynamicObject();
            co->setProperty ("id", c.id);
            co->setProperty ("arquivo", c.file);
            co->setProperty ("inicio", (juce::int64) c.start);
            co->setProperty ("deslocamento", (juce::int64) c.offset);
            co->setProperty ("duracao", (juce::int64) c.length);
            co->setProperty ("duracaoArquivo", (juce::int64) c.fileLength);
            clips.add (obj (co));
        }
        to->setProperty ("clipes", clips);
        tracks.add (obj (to));
    }
    root->setProperty ("faixas", tracks);
    return obj (root);
}

bool fromVar (const juce::var& v, Project& out, juce::String& error)
{
    if (! v.isObject())
    {
        error = L"Arquivo de projeto inválido.";
        return false;
    }
    if ((int) v.getProperty ("versao", 0) != 1)
    {
        error = L"Versão de projeto não suportada: " + v.getProperty ("versao", 0).toString();
        return false;
    }

    Project p;
    p.sampleRate = (int) v.getProperty ("taxa", 48000);
    p.bpm = (double) v.getProperty ("bpm", 120.0);
    p.beatsPerBar = (int) v.getProperty ("compasso", 4);

    const auto loop = v.getProperty ("loop", {});
    p.loopStart = (juce::int64) loop.getProperty ("inicio", 0);
    p.loopEnd = (juce::int64) loop.getProperty ("fim", 0);
    p.loopOn = (bool) loop.getProperty ("ligado", false);

    if (const auto* tracks = v.getProperty ("faixas", {}).getArray())
        for (const auto& tv : *tracks)
        {
            if ((int) p.tracks.size() >= maxTracks)
                break;

            Track t;
            t.id = tv.getProperty ("id", {}).toString();
            t.name = tv.getProperty ("nome", {}).toString();
            t.origin = originFromId (tv.getProperty ("origem", {}).toString());
            t.gainDb = (float) (double) tv.getProperty ("ganhoDb", 0.0);
            t.mute = (bool) tv.getProperty ("mudo", false);
            t.solo = (bool) tv.getProperty ("solo", false);
            t.armed = (bool) tv.getProperty ("armada", false);

            if (const auto* clips = tv.getProperty ("clipes", {}).getArray())
                for (const auto& cv : *clips)
                {
                    Clip c;
                    c.id = cv.getProperty ("id", {}).toString();
                    c.file = cv.getProperty ("arquivo", {}).toString();
                    c.start = (juce::int64) cv.getProperty ("inicio", 0);
                    c.offset = (juce::int64) cv.getProperty ("deslocamento", 0);
                    c.length = (juce::int64) cv.getProperty ("duracao", 0);
                    c.fileLength = (juce::int64) cv.getProperty ("duracaoArquivo", 0);
                    if (c.length > 0)
                        t.clips.push_back (std::move (c));
                }

            std::stable_sort (t.clips.begin(), t.clips.end(), [] (const Clip& a, const Clip& b) { return a.start < b.start; });
            p.tracks.push_back (std::move (t));
        }

    out = std::move (p);
    return true;
}

bool saveProject (const Project& p, const juce::File& projectJson, juce::String& error)
{
    if (! projectJson.getParentDirectory().createDirectory())
    {
        error = L"Não foi possível criar a pasta do projeto.";
        return false;
    }

    const auto tmp = projectJson.getSiblingFile (projectJson.getFileName() + ".tmp");
    if (! tmp.replaceWithText (juce::JSON::toString (toVar (p)), false, false, "\n")
        || ! tmp.replaceFileIn (projectJson))
    {
        tmp.deleteFile();
        error = L"Não foi possível gravar o projeto.";
        return false;
    }
    return true;
}

bool loadProject (const juce::File& projectJson, Project& out, juce::String& error)
{
    // Sem projeto.json mas com o .tmp (queda no meio de um salvamento): carrega o .tmp.
    auto source = projectJson;
    if (! source.existsAsFile())
        source = projectJson.getSiblingFile (projectJson.getFileName() + ".tmp");
    if (! source.existsAsFile())
    {
        error = L"Projeto não encontrado.";
        return false;
    }

    juce::var parsed;
    if (juce::JSON::parse (source.loadFileAsString(), parsed).failed())
    {
        error = L"O arquivo do projeto está corrompido.";
        return false;
    }

    Project p;
    if (! fromVar (parsed, p, error))
        return false;

    const auto audio = projectJson.getSiblingFile ("audio");
    for (auto& t : p.tracks)
        for (auto& c : t.clips)
            c.missing = ! audio.getChildFile (c.file).existsAsFile();

    out = std::move (p);
    return true;
}

} // namespace bb::tl
