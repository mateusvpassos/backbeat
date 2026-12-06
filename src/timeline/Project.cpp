#include "timeline/Project.h"

#include "engine/PluginHost.h"
#include "util/BuiltinIds.h"

#include <algorithm>
#include <cmath>
#include <optional>

namespace bb::tl
{

juce::String newId()
{
    return juce::Uuid().toString().substring (0, 12);
}

juce::String addInstrument (Project& p, const InstrumentInput& input, const juce::String& name)
{
    if ((int) p.instruments.size() >= maxInstruments)
        return {};

    Instrument i;
    i.id = newId();
    i.input = input;
    i.input.appExe = input.appExe.toLowerCase();
    i.name = name.isNotEmpty() ? name : instrumentDefaultName (i.input);
    p.instruments.push_back (std::move (i));
    return p.instruments.back().id;
}

bool removeInstrument (Project& p, const juce::String& id)
{
    const auto it = std::find_if (p.instruments.begin(), p.instruments.end(), [&] (const Instrument& i) { return i.id == id; });
    if (it == p.instruments.end())
        return false;
    p.instruments.erase (it);
    for (auto& t : p.tracks)
        if (t.instrumentId == id)
        {
            t.instrumentId = {};
            t.armed = false;
        }
    return true;
}

Instrument* findInstrument (Project& p, const juce::String& id)
{
    if (id.isEmpty())
        return nullptr;
    for (auto& i : p.instruments)
        if (i.id == id)
            return &i;
    return nullptr;
}

const Instrument* findInstrument (const Project& p, const juce::String& id)
{
    return findInstrument (const_cast<Project&> (p), id);   // mesma busca, só leitura
}

namespace
{
    // Nome curto do plugin para nome padrão: "Sons"/"Bateria" nos embutidos, senão o arquivo sem extensão.
    juce::String pluginShortName (const juce::String& pluginPath)
    {
        if (pluginPath == builtin::sons)
            return "Sons";
        if (pluginPath == builtin::bateria)
            return "Bateria";
        auto name = pluginPath.replaceCharacter ('\\', '/').fromLastOccurrenceOf ("/", false, false);
        if (name.containsChar ('.'))
            name = name.upToLastOccurrenceOf (".", false, false);
        return name;
    }
}

juce::String instrumentDefaultName (const InstrumentInput& in, const PluginRef& plugin)
{
    switch (in.kind)
    {
        case InputKind::midi:
        {
            const auto name = pluginShortName (plugin.path);
            return name.isNotEmpty() ? name : juce::String ("Teclado");
        }
        case InputKind::audio:
            if (in.right >= 0)
                return L"Entrada " + juce::String (in.left + 1) + "+" + juce::String (in.right + 1);
            return L"Entrada " + juce::String (in.left + 1);
        case InputKind::app:  return in.appExe.endsWithIgnoreCase (".exe") ? in.appExe.dropLastCharacters (4) : in.appExe;
        case InputKind::none: break;
    }
    return L"Instrumento";
}

bool isDrumInstrument (const Instrument& i)
{
    const auto& path = i.plugin.path;
    if (path == builtin::bateria || i.profile.isNotEmpty())
        return true;
    return path.isNotEmpty() && ! path.startsWith ("builtin:") && PluginHost::isSsd5 (juce::File (path));
}

Track* findTrack (Project& p, const juce::String& trackId)
{
    for (auto& t : p.tracks)
        if (t.id == trackId)
            return &t;
    return nullptr;
}

Clip* findClip (Project& p, const juce::String& clipId, Track** owner)
{
    for (auto& t : p.tracks)
        for (auto& c : t.clips)
            if (c.id == clipId)
            {
                if (owner != nullptr)
                    *owner = &t;
                return &c;
            }
    return nullptr;
}

const Track* findTrack (const Project& p, const juce::String& trackId)
{
    return findTrack (const_cast<Project&> (p), trackId);   // mesma busca, só leitura
}

const Clip* findClip (const Project& p, const juce::String& clipId)
{
    return findClip (const_cast<Project&> (p), clipId);
}

bool removeTrack (Project& p, const juce::String& trackId)
{
    const auto it = std::find_if (p.tracks.begin(), p.tracks.end(), [&] (const Track& t) { return t.id == trackId; });
    if (it == p.tracks.end())
        return false;
    p.tracks.erase (it);
    return true;
}

bool placeClip (Project& p, const juce::String& trackId, Clip clip)
{
    auto* track = findTrack (p, trackId);
    if (track == nullptr || clip.length <= 0)
        return false;

    const auto s = clip.start, e = clip.start + clip.length;
    std::vector<Clip> out;
    out.reserve (track->clips.size() + 2);

    for (auto& old : track->clips)
    {
        const auto os = old.start, oe = old.start + old.length;
        if (oe <= s || os >= e)
        {
            out.push_back (old);
            continue;
        }

        if (os < s)                       // sobra a parte da esquerda
        {
            auto left = old;
            left.length = s - os;
            out.push_back (left);
        }

        if (oe > e)                       // sobra a parte da direita
        {
            auto right = old;
            right.id = os < s ? newId() : old.id;
            right.start = e;
            right.offset = old.offset + (e - os);
            right.length = oe - e;
            out.push_back (right);
        }
    }

    out.push_back (std::move (clip));
    std::stable_sort (out.begin(), out.end(), [] (const Clip& a, const Clip& b) { return a.start < b.start; });
    track->clips = std::move (out);
    return true;
}

namespace
{
    // Tira o clipe da faixa e devolve uma cópia; false se não existe.
    bool detachClip (Project& p, const juce::String& clipId, Track*& owner, Clip& copy)
    {
        owner = nullptr;
        auto* c = findClip (p, clipId, &owner);
        if (c == nullptr)
            return false;
        copy = *c;
        owner->clips.erase (owner->clips.begin() + (c - owner->clips.data()));
        return true;
    }
}

bool moveClip (Project& p, const juce::String& clipId, const juce::String& toTrackId, SamplePos newStart)
{
    if (newStart < 0 || findTrack (p, toTrackId) == nullptr)
        return false;

    Track* owner = nullptr;
    Clip clip;
    if (! detachClip (p, clipId, owner, clip))
        return false;

    clip.start = newStart;
    return placeClip (p, toTrackId, std::move (clip));
}

bool trimClipStart (Project& p, const juce::String& clipId, SamplePos newStart)
{
    Track* owner = nullptr;
    Clip clip;
    if (! detachClip (p, clipId, owner, clip))
        return false;

    const auto end = clip.start + clip.length;
    newStart = std::clamp (newStart, std::max<SamplePos> (0, clip.start - clip.offset), end - 1);
    const auto delta = newStart - clip.start;
    clip.start += delta;
    clip.offset += delta;
    clip.length -= delta;
    return placeClip (p, owner->id, std::move (clip));
}

bool trimClipEnd (Project& p, const juce::String& clipId, SamplePos newEnd)
{
    Track* owner = nullptr;
    Clip clip;
    if (! detachClip (p, clipId, owner, clip))
        return false;

    const auto lo = clip.start + 1;
    const auto hi = std::max (lo, clip.start - clip.offset + clip.fileLength);
    clip.length = std::clamp (newEnd, lo, hi) - clip.start;
    return placeClip (p, owner->id, std::move (clip));
}

bool splitClip (Project& p, const juce::String& clipId, SamplePos at)
{
    Track* owner = nullptr;
    auto* c = findClip (p, clipId, &owner);
    if (c == nullptr || at <= c->start || at >= c->start + c->length)
        return false;

    auto right = *c;
    right.id = newId();
    right.start = at;
    right.offset = c->offset + (at - c->start);
    right.length = c->start + c->length - at;
    c->length = at - c->start;

    owner->clips.insert (owner->clips.begin() + (c - owner->clips.data()) + 1, std::move (right));
    return true;
}

bool deleteClip (Project& p, const juce::String& clipId)
{
    Track* owner = nullptr;
    Clip clip;
    return detachClip (p, clipId, owner, clip);
}

SamplePos projectEnd (const Project& p)
{
    SamplePos end = 0;
    for (const auto& t : p.tracks)
        for (const auto& c : t.clips)
            end = std::max (end, c.start + c.length);
    return end;
}

SamplePos snapToBeat (SamplePos pos, double bpm, int sampleRate)
{
    if (bpm <= 0.0 || sampleRate <= 0)
        return pos;
    const double beat = sampleRate * 60.0 / bpm;
    return (SamplePos) std::llround (std::round ((double) pos / beat) * beat);
}

// ---- Adaptador provisório (ver Project.h) ----

Source instrumentSource (const juce::String& midiInput, const juce::String& midiInputName)
{
    Source s;
    s.kind = SourceKind::instrument;
    s.midiInput = midiInput;
    s.midiInputName = midiInputName;
    return s;
}

Source inputSource (int left, int right)
{
    Source s;
    s.kind = SourceKind::input;
    s.inputLeft = left;
    s.inputRight = right;
    return s;
}

Source appSource (const juce::String& exe)
{
    Source s;
    s.kind = SourceKind::app;
    s.appExe = exe.toLowerCase();
    return s;
}

juce::String sourceDefaultName (const Source& s)
{
    switch (s.kind)
    {
        case SourceKind::instrument: return L"Instrumento";
        case SourceKind::input:
        case SourceKind::app:        return instrumentDefaultName (inputOf (s));
        case SourceKind::none:       break;
    }
    return L"Faixa";
}

std::uint32_t sourceColour (SourceKind k)
{
    switch (k)
    {
        case SourceKind::instrument: return 0xffff8a3c;
        case SourceKind::app:   return 0xff8b90a4;
        case SourceKind::input: return 0xff2dd4bf;
        case SourceKind::none:  break;
    }
    return 0xffec4fc6;
}

Source sourceOf (const InstrumentInput& in)
{
    switch (in.kind)
    {
        case InputKind::midi:  return instrumentSource (in.midiInput, in.midiInputName);
        case InputKind::audio: return in.left >= 0 ? inputSource (in.left, in.right) : Source{};
        case InputKind::app:   return appSource (in.appExe);
        case InputKind::none:  break;
    }
    return {};
}

InstrumentInput inputOf (const Source& s)
{
    InstrumentInput in;
    switch (s.kind)
    {
        case SourceKind::instrument:
            in.kind = InputKind::midi;
            in.midiInput = s.midiInput;
            in.midiInputName = s.midiInputName;
            break;
        case SourceKind::input:
            in.kind = InputKind::audio;
            in.left = s.inputLeft;
            in.right = s.inputRight;
            break;
        case SourceKind::app:
            in.kind = InputKind::app;
            in.appExe = s.appExe.toLowerCase();
            break;
        case SourceKind::none: break;
    }
    return in;
}

const Instrument* trackInstrument (const Project& p, const Track& t) { return findInstrument (p, t.instrumentId); }
Instrument* trackInstrument (Project& p, const Track& t)             { return findInstrument (p, t.instrumentId); }

Source trackSource (const Project& p, const Track& t)
{
    const auto* i = trackInstrument (p, t);
    return i != nullptr ? sourceOf (i->input) : Source{};
}

bool trackMonitor (const Project& p, const Track& t)
{
    const auto* i = trackInstrument (p, t);
    return i != nullptr && i->monitor;
}

juce::String trackPluginPath (const Project& p, const Track& t)
{
    const auto* i = trackInstrument (p, t);
    return i != nullptr && i->input.kind == InputKind::midi ? i->plugin.path : juce::String();
}

juce::String trackProfile (const Project& p, const Track& t)
{
    const auto* i = trackInstrument (p, t);
    return i != nullptr && i->input.kind == InputKind::midi ? i->profile : juce::String();
}

int trackInstrumentIndex (const Project& p, const Track& t)
{
    for (int i = 0; i < (int) p.instruments.size() && i < maxInstruments; ++i)
        if (t.instrumentId.isNotEmpty() && p.instruments[(size_t) i].id == t.instrumentId)
            return i;
    return -1;
}

int trackInstrumentIndex (const Project& p, int trackIndex)
{
    return juce::isPositiveAndBelow (trackIndex, (int) p.tracks.size()) ? trackInstrumentIndex (p, p.tracks[(size_t) trackIndex]) : -1;
}

// TODO(Task 4): com a tela de Instrumentos, instrumento sem faixa é legítimo; tirar esta limpeza do adaptador.
void removeUnusedInstruments (Project& p)
{
    p.instruments.erase (std::remove_if (p.instruments.begin(), p.instruments.end(), [&] (const Instrument& i)
    {
        return std::none_of (p.tracks.begin(), p.tracks.end(), [&] (const Track& t) { return t.instrumentId == i.id; });
    }), p.instruments.end());
}

namespace
{
    // Cabe mais um instrumento depois de apagar os que nenhuma faixa usa? (não muda o projeto)
    bool roomForInstrument (const Project& p)
    {
        const auto used = std::count_if (p.instruments.begin(), p.instruments.end(), [&] (const Instrument& i)
        {
            return std::any_of (p.tracks.begin(), p.tracks.end(), [&] (const Track& t) { return t.instrumentId == i.id; });
        });
        return used < maxInstruments;
    }
}

juce::String addTrack (Project& p, const Source& source, const juce::String& name)
{
    if ((int) p.tracks.size() >= maxTracks)
        return {};

    Track t;
    t.id = newId();
    t.name = name;
    if (source.kind != SourceKind::none)
    {
        if (! roomForInstrument (p))
            return {};
        removeUnusedInstruments (p);
        t.instrumentId = addInstrument (p, inputOf (source), name);
        jassert (t.instrumentId.isNotEmpty());
    }
    p.tracks.push_back (std::move (t));
    return p.tracks.back().id;
}

bool setTrackMonitor (Project& p, const juce::String& trackId, bool on)
{
    const auto* t = findTrack (p, trackId);
    auto* i = t != nullptr ? trackInstrument (p, *t) : nullptr;
    if (i == nullptr || ! sourceOf (i->input).canMonitor() || i->monitor == on)
        return false;
    i->monitor = on;
    return true;
}

bool setTrackSource (Project& p, const juce::String& trackId, const Source& source)
{
    auto* t = findTrack (p, trackId);
    if (t == nullptr)
        return false;

    if (source.kind == SourceKind::none)
    {
        t->instrumentId = {};
        t->armed = false;
        removeUnusedInstruments (p);
        return true;
    }

    const auto users = std::count_if (p.tracks.begin(), p.tracks.end(),
                                      [&] (const Track& o) { return o.instrumentId.isNotEmpty() && o.instrumentId == t->instrumentId; });
    if (auto* i = trackInstrument (p, *t); i != nullptr && users == 1)
    {
        const auto input = inputOf (source);
        if (input.kind != InputKind::midi)   // só entrada MIDI toca plugin de instrumento e usa perfil
        {
            i->plugin = {};
            i->profile = {};
        }
        i->input = input;
        i->monitor = false;
        return true;
    }

    // Instrumento compartilhado (ou nenhum): um novo só para esta faixa, levando a cadeia e o volume do antigo
    // (plugin e perfil só se continuar MIDI).
    if (! roomForInstrument (p))
        return false;
    const auto trackName = t->name;
    const auto* shared = trackInstrument (p, *t);
    const auto old = shared != nullptr ? std::optional<Instrument> (*shared) : std::nullopt;
    removeUnusedInstruments (p);
    const auto id = addInstrument (p, inputOf (source), trackName);
    auto* added = findInstrument (p, id);
    if (added == nullptr)
        return false;
    if (old.has_value())
    {
        added->effects = old->effects;
        added->gainDb = old->gainDb;
        if (added->input.kind == InputKind::midi)
        {
            added->plugin = old->plugin;
            added->profile = old->profile;
        }
    }
    findTrack (p, trackId)->instrumentId = id;
    return true;
}

} // namespace bb::tl
