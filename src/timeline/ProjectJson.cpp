#include "timeline/ProjectJson.h"

#include "timeline/MidiClip.h"

#include <algorithm>

namespace bb::tl
{

namespace
{
    // v1: a origem era um texto fixo.
    Source sourceFromV1 (const juce::String& s)
    {
        if (s == "bateria")  return instrumentSource();
        if (s == "chrome")   return appSource ("chrome.exe");
        if (s == "entrada1") return inputSource (0);
        if (s == "entrada2") return inputSource (1);
        return {};
    }

    // v2/v3: objeto "origem" da faixa.
    Source sourceFromVar (const juce::var& v)
    {
        const auto kind = v.getProperty ("tipo", {}).toString();
        if (kind == "bateria")  return instrumentSource();   // v1/v2; o instrumento vem de LegacyDrumSettings
        if (kind == "instrumento")
            return instrumentSource (v.getProperty ("midi", {}).toString(), v.getProperty ("midiNome", {}).toString());
        if (kind == "entrada")
        {
            const int left = (int) v.getProperty ("esq", 0);
            if (left < 0)
                return {};   // canal inválido: sem origem
            return inputSource (left, juce::jmax (-1, (int) v.getProperty ("dir", -1)));
        }

        if (kind == "programa") return appSource (v.getProperty ("exe", {}).toString());
        return {};
    }

    float panFromVar (const juce::var& v) { return juce::jlimit (-1.0f, 1.0f, (float) (double) v.getProperty ("pan", 0.0)); }

    juce::var obj (juce::DynamicObject* o) { return juce::var (o); }

    juce::var inputToVar (const InstrumentInput& in)
    {
        auto* o = new juce::DynamicObject();
        switch (in.kind)
        {
            case InputKind::midi:
                o->setProperty ("tipo", "midi");
                o->setProperty ("midi", in.midiInput);
                o->setProperty ("midiNome", in.midiInputName);
                break;
            case InputKind::audio:
                o->setProperty ("tipo", "audio");
                o->setProperty ("esq", in.left);
                o->setProperty ("dir", in.right);
                break;
            case InputKind::app:
                o->setProperty ("tipo", "programa");
                o->setProperty ("exe", in.appExe);
                break;
            case InputKind::none: o->setProperty ("tipo", "nenhuma"); break;
        }
        return obj (o);
    }

    InstrumentInput inputFromVar (const juce::var& v)
    {
        InstrumentInput in;
        const auto kind = v.getProperty ("tipo", {}).toString();
        if (kind == "midi")
        {
            in.kind = InputKind::midi;
            in.midiInput = v.getProperty ("midi", {}).toString();
            in.midiInputName = v.getProperty ("midiNome", {}).toString();
        }
        else if (kind == "audio")
        {
            const int left = (int) v.getProperty ("esq", -1);
            if (left >= 0)   // canal inválido: sem entrada
            {
                in.kind = InputKind::audio;
                in.left = left;
                in.right = juce::jmax (-1, (int) v.getProperty ("dir", -1));
            }
        }
        else if (kind == "programa")
        {
            in.kind = InputKind::app;
            in.appExe = v.getProperty ("exe", {}).toString().toLowerCase();
        }
        return in;
    }

    // Compacto (um take tem milhares): nota = [inicio, duracao, nota, forca, canal]; controle = [posicao, bytes...].
    void notesToVar (const MidiNotes& m, juce::DynamicObject& clip)
    {
        juce::Array<juce::var> notes, controls;
        for (const auto& n : m.notes)
            notes.add (juce::Array<juce::var> { (juce::int64) n.start, (juce::int64) n.length, (int) n.note, (int) n.velocity, (int) n.channel });
        for (const auto& k : m.controls)
        {
            juce::Array<juce::var> one { (juce::int64) k.pos };
            for (int i = 0; i < k.size; ++i)
                one.add ((int) k.data[i]);
            controls.add (one);
        }
        clip.setProperty ("notas", notes);
        if (! controls.isEmpty())
            clip.setProperty ("controles", controls);
    }

    std::shared_ptr<const MidiNotes> notesFromVar (const juce::var& clip)
    {
        MidiNotes m;
        if (const auto* notes = clip.getProperty ("notas", {}).getArray())
            for (const auto& v : *notes)
                if (const auto* a = v.getArray(); a != nullptr && a->size() >= 5)
                    m.notes.push_back ({ (juce::int64) (*a)[0], (juce::int64) (*a)[1], (std::uint8_t) juce::jlimit (0, 127, (int) (*a)[2]),
                                         (std::uint8_t) juce::jlimit (1, 127, (int) (*a)[3]), (std::uint8_t) juce::jlimit (0, 15, (int) (*a)[4]) });
        if (const auto* controls = clip.getProperty ("controles", {}).getArray())
            for (const auto& v : *controls)
                if (const auto* a = v.getArray(); a != nullptr && a->size() >= 3 && a->size() <= 4)
                {
                    MidiControl k;
                    k.pos = (juce::int64) (*a)[0];
                    k.size = (std::uint8_t) (a->size() - 1);
                    for (int i = 0; i < k.size; ++i)
                        k.data[i] = (std::uint8_t) ((int) (*a)[i + 1] & (i == 0 ? 0xFF : 0x7F));
                    if (k.data[0] >= 0xA0 && k.data[0] < 0xF0)
                        m.controls.push_back (k);
                }
        return makeNotes (std::move (m));
    }

    juce::var pluginToVar (const PluginRef& r)
    {
        auto* o = new juce::DynamicObject();
        o->setProperty ("caminho", r.path);
        o->setProperty ("estado", r.stateBase64);
        o->setProperty ("desligado", r.bypass);
        return obj (o);
    }

    PluginRef pluginFromVar (const juce::var& v)
    {
        PluginRef r;
        r.path = v.getProperty ("caminho", {}).toString();
        r.stateBase64 = v.getProperty ("estado", {}).toString();
        r.bypass = (bool) v.getProperty ("desligado", false);
        return r;
    }

    juce::var instrumentToVar (const Instrument& i)
    {
        auto* o = new juce::DynamicObject();
        o->setProperty ("id", i.id);
        o->setProperty ("nome", i.name);
        o->setProperty ("entrada", inputToVar (i.input));
        o->setProperty ("plugin", pluginToVar (i.plugin));
        juce::Array<juce::var> effects;
        for (const auto& e : i.effects)
            effects.add (pluginToVar (e));
        o->setProperty ("efeitos", effects);
        o->setProperty ("perfil", i.profile);
        o->setProperty ("ganhoDb", (double) i.gainDb);
        o->setProperty ("pan", (double) i.pan);
        o->setProperty ("ouvir", i.monitor);
        return obj (o);
    }

    Instrument instrumentFromVar (const juce::var& v)
    {
        Instrument i;
        i.id = v.getProperty ("id", {}).toString();
        i.name = v.getProperty ("nome", {}).toString();
        i.input = inputFromVar (v.getProperty ("entrada", {}));
        i.plugin = pluginFromVar (v.getProperty ("plugin", {}));
        if (const auto* effects = v.getProperty ("efeitos", {}).getArray())
            for (const auto& e : *effects)
                if ((int) i.effects.size() < maxEffects)
                    i.effects.push_back (pluginFromVar (e));
        i.profile = v.getProperty ("perfil", {}).toString();
        i.gainDb = (float) (double) v.getProperty ("ganhoDb", 0.0);
        i.pan = panFromVar (v);
        i.monitor = (bool) v.getProperty ("ouvir", false);
        return i;
    }

    // v1–v3: a origem e o instrumento eram da faixa. Vira um instrumento do projeto (o mesmo para faixas de
    // origem idêntica: mesma entrada e, se MIDI, mesmo plugin, estado e perfil); ouvir vai para o instrumento
    // (OU entre as faixas) e o volume é copiado (o da primeira faixa); a faixa mantém o volume dela.
    void migrateTrackSource (Project& p, Track& t, const juce::var& tv, int version, const LegacyDrumSettings& legacy)
    {
        const auto origem = tv.getProperty ("origem", {});
        auto source = version == 1 ? sourceFromV1 (origem.toString()) : sourceFromVar (origem);
        bool monitor = version == 1 ? source.kind == SourceKind::app : (bool) tv.getProperty ("ouvir", false);
        Instrument inst;
        inst.input = inputOf (source);
        if (version < 3 && source.kind == SourceKind::instrument)
        {
            // Antiga faixa Bateria: leva os ajustes únicos de antes e segue soando como antes.
            inst.input = inputOf (instrumentSource (legacy.midiInput, legacy.midiInputName));
            inst.plugin = { legacy.pluginPath, legacy.stateBase64 };
            inst.profile = legacy.profile;
            monitor = true;
        }
        else if (const auto iv = tv.getProperty ("instrumento", {}); iv.isObject() && source.kind == SourceKind::instrument)
        {
            inst.plugin.path = iv.getProperty ("plugin", {}).toString();
            inst.plugin.stateBase64 = iv.getProperty ("estado", {}).toString();
            inst.profile = iv.getProperty ("perfil", {}).toString();
        }

        // A faixa fica com o volume (vale para a reprodução dos clipes); o instrumento copia para o som ao vivo.
        t.gainDb = (float) (double) tv.getProperty ("ganhoDb", 0.0);
        if (inst.input.kind == InputKind::none)
            return;

        for (auto& other : p.instruments)
            if (other.input == inst.input && other.plugin == inst.plugin && other.profile == inst.profile)
            {
                other.monitor = other.monitor || monitor;
                t.instrumentId = other.id;
                return;
            }

        const auto id = addInstrument (p, inst.input, t.name.isNotEmpty() ? t.name : instrumentDefaultName (inst.input, inst.plugin));
        if (auto* added = findInstrument (p, id))
        {
            added->plugin = inst.plugin;
            added->profile = inst.profile;
            added->monitor = monitor;
            added->gainDb = t.gainDb;
            t.instrumentId = id;
        }
    }
}

juce::var toVar (const Project& p)
{
    auto* root = new juce::DynamicObject();
    // Versão 5 só com clipe de notas: um Backbeat antigo recusa o projeto em vez de apagar as notas ao salvar.
    root->setProperty ("versao", hasMidiClips (p) ? 5 : 4);
    root->setProperty ("taxa", p.sampleRate);
    root->setProperty ("bpm", p.bpm);
    root->setProperty ("compasso", p.beatsPerBar);

    auto* loop = new juce::DynamicObject();
    loop->setProperty ("inicio", (juce::int64) p.loopStart);
    loop->setProperty ("fim", (juce::int64) p.loopEnd);
    loop->setProperty ("ligado", p.loopOn);
    root->setProperty ("loop", obj (loop));

    juce::Array<juce::var> instruments;
    for (const auto& i : p.instruments)
        instruments.add (instrumentToVar (i));
    root->setProperty ("instrumentos", instruments);

    juce::Array<juce::var> tracks;
    for (const auto& t : p.tracks)
    {
        auto* to = new juce::DynamicObject();
        to->setProperty ("id", t.id);
        to->setProperty ("nome", t.name);
        to->setProperty ("instrumento", t.instrumentId);
        to->setProperty ("ganhoDb", (double) t.gainDb);
        to->setProperty ("pan", (double) t.pan);
        to->setProperty ("mudo", t.mute);
        to->setProperty ("solo", t.solo);
        to->setProperty ("armada", t.armed);
        if (t.recordNotes)
            to->setProperty ("gravarNotas", true);

        juce::Array<juce::var> clips;
        for (const auto& c : t.clips)
        {
            auto* co = new juce::DynamicObject();
            co->setProperty ("id", c.id);
            if (c.isMidi())
                notesToVar (*c.notes, *co);
            else
                co->setProperty ("arquivo", c.file);
            co->setProperty ("inicio", (juce::int64) c.start);
            co->setProperty ("deslocamento", (juce::int64) c.offset);
            co->setProperty ("duracao", (juce::int64) c.length);
            if (! c.isMidi())
                co->setProperty ("duracaoArquivo", (juce::int64) c.fileLength);
            if (c.gainDb != 0.0f)
                co->setProperty ("ganhoDb", (double) c.gainDb);
            if (c.fadeIn > 0)
                co->setProperty ("fadeEntrada", (juce::int64) c.fadeIn);
            if (c.fadeOut > 0)
                co->setProperty ("fadeSaida", (juce::int64) c.fadeOut);
            clips.add (obj (co));
        }
        to->setProperty ("clipes", clips);
        tracks.add (obj (to));
    }
    root->setProperty ("faixas", tracks);
    root->setProperty ("looper", looper::toVar (p.looper));
    return obj (root);
}

bool fromVar (const juce::var& v, Project& out, juce::String& error, const LegacyDrumSettings& legacy)
{
    if (! v.isObject())
    {
        error = L"Arquivo de projeto inválido.";
        return false;
    }
    const int version = (int) v.getProperty ("versao", 0);
    if (version < 1 || version > 5)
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

    if (version >= 4)
        if (const auto* instruments = v.getProperty ("instrumentos", {}).getArray())
            for (const auto& iv : *instruments)
            {
                if ((int) p.instruments.size() >= maxInstruments)
                    break;
                auto inst = instrumentFromVar (iv);
                if (inst.id.isEmpty() || findInstrument (p, inst.id) != nullptr)
                    continue;   // sem id ou repetido: nenhuma faixa consegue apontar para ele
                p.instruments.push_back (std::move (inst));
            }

    if (const auto* tracks = v.getProperty ("faixas", {}).getArray())
        for (const auto& tv : *tracks)
        {
            if ((int) p.tracks.size() >= maxTracks)
                break;

            Track t;
            t.id = tv.getProperty ("id", {}).toString();
            t.name = tv.getProperty ("nome", {}).toString();
            if (version >= 4)
            {
                t.instrumentId = tv.getProperty ("instrumento", {}).toString();
                if (findInstrument (p, t.instrumentId) == nullptr)
                    t.instrumentId = {};
                t.gainDb = (float) (double) tv.getProperty ("ganhoDb", 0.0);
            }
            else
            {
                migrateTrackSource (p, t, tv, version, legacy);
            }
            t.pan = panFromVar (tv);
            t.mute = (bool) tv.getProperty ("mudo", false);
            t.solo = (bool) tv.getProperty ("solo", false);
            t.recordNotes = (bool) tv.getProperty ("gravarNotas", false);
            t.armed = (bool) tv.getProperty ("armada", false) && t.instrumentId.isNotEmpty();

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
                    c.gainDb = juce::jlimit (-60.0f, 40.0f, (float) (double) cv.getProperty ("ganhoDb", 0.0));
                    c.fadeIn = juce::jlimit<SamplePos> (0, juce::jmax<SamplePos> (0, c.length), (juce::int64) cv.getProperty ("fadeEntrada", 0));
                    c.fadeOut = juce::jlimit<SamplePos> (0, juce::jmax<SamplePos> (0, c.length), (juce::int64) cv.getProperty ("fadeSaida", 0));
                    if (cv.getProperty ("notas", {}).isArray())
                    {
                        c.notes = notesFromVar (cv);
                        c.fileLength = midiClipMaxLength;
                        c.offset = juce::jmax<SamplePos> (0, c.offset);
                    }
                    if (c.length > 0)
                        t.clips.push_back (std::move (c));
                }

            std::stable_sort (t.clips.begin(), t.clips.end(), [] (const Clip& a, const Clip& b) { return a.start < b.start; });
            p.tracks.push_back (std::move (t));
        }

    p.looper = looper::fromVar (v.getProperty ("looper", {}));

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

bool loadProject (const juce::File& projectJson, Project& out, juce::String& error, const LegacyDrumSettings& legacy)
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
    if (! fromVar (parsed, p, error, legacy))
        return false;

    const auto audio = projectJson.getSiblingFile ("audio");
    for (auto& t : p.tracks)
        for (auto& c : t.clips)
            c.missing = ! c.isMidi() && ! audio.getChildFile (c.file).existsAsFile();

    out = std::move (p);
    return true;
}

} // namespace bb::tl
