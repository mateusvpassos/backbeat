#include "timeline/Project.h"

#include "util/BuiltinIds.h"

#include <algorithm>
#include <cmath>

namespace bb::tl
{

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
            if (s.inputRight >= 0)
                return L"Entrada " + juce::String (s.inputLeft + 1) + "+" + juce::String (s.inputRight + 1);
            return L"Entrada " + juce::String (s.inputLeft + 1);
        case SourceKind::app:   return s.appExe.endsWithIgnoreCase (".exe") ? s.appExe.dropLastCharacters (4) : s.appExe;
        case SourceKind::none:  break;
    }
    return L"Faixa";
}

juce::String instrumentDefaultName (const juce::String& pluginPath)
{
    if (pluginPath == builtin::sons)
        return "Sons";
    if (pluginPath == builtin::bateria)
        return "Bateria";
    auto name = pluginPath.replaceCharacter ('\\', '/').fromLastOccurrenceOf ("/", false, false);
    if (name.containsChar ('.'))
        name = name.upToLastOccurrenceOf (".", false, false);
    return name.isNotEmpty() ? name : juce::String (L"Instrumento");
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

juce::String newId()
{
    return juce::Uuid().toString().substring (0, 12);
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

juce::String addTrack (Project& p, const Source& source, const juce::String& name)
{
    if ((int) p.tracks.size() >= maxTracks)
        return {};

    Track t;
    t.id = newId();
    t.name = name;
    t.source = source;
    t.monitor = false;
    p.tracks.push_back (std::move (t));
    return p.tracks.back().id;
}

bool setTrackMonitor (Project& p, const juce::String& trackId, bool on)
{
    auto* t = findTrack (p, trackId);
    if (t == nullptr || ! t->source.canMonitor() || t->monitor == on)
        return false;
    t->monitor = on;
    return true;
}

bool setTrackSource (Project& p, const juce::String& trackId, const Source& source)
{
    auto* t = findTrack (p, trackId);
    if (t == nullptr)
        return false;
    t->source = source;
    t->monitor = false;
    if (source.kind == SourceKind::none)
        t->armed = false;
    return true;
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

} // namespace bb::tl
