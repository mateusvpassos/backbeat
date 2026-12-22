#include "timeline/ClipEditing.h"

#include <algorithm>
#include <limits>

namespace bb::tl
{

namespace
{
    bool contains (const std::vector<juce::String>& ids, const juce::String& id)
    {
        return std::find (ids.begin(), ids.end(), id) != ids.end();
    }

    struct Found
    {
        int track = 0;
        Clip clip;
    };

    std::vector<Found> collect (const Project& p, const std::vector<juce::String>& ids)
    {
        std::vector<Found> out;
        for (int t = 0; t < (int) p.tracks.size(); ++t)
            for (const auto& c : p.tracks[(size_t) t].clips)
                if (contains (ids, c.id))
                    out.push_back ({ t, c });
        return out;
    }
}

bool moveClips (Project& p, const std::vector<juce::String>& ids, SamplePos delta, int tracksDown)
{
    auto found = collect (p, ids);
    if (found.empty())
        return false;
    auto firstStart = std::numeric_limits<SamplePos>::max();
    int top = maxTracks, bottom = 0;
    for (const auto& f : found)
    {
        firstStart = std::min (firstStart, f.clip.start);
        top = std::min (top, f.track);
        bottom = std::max (bottom, f.track);
    }
    delta = std::max (delta, -firstStart);
    tracksDown = juce::jlimit (-top, (int) p.tracks.size() - 1 - bottom, tracksDown);
    if (delta == 0 && tracksDown == 0)
        return false;

    deleteClips (p, ids);
    for (auto& f : found)
    {
        f.clip.start += delta;
        placeClip (p, p.tracks[(size_t) (f.track + tracksDown)].id, f.clip);
    }
    return true;
}

bool deleteClips (Project& p, const std::vector<juce::String>& ids)
{
    bool changed = false;
    for (auto& t : p.tracks)
    {
        const auto end = std::remove_if (t.clips.begin(), t.clips.end(), [&] (const Clip& c) { return contains (ids, c.id); });
        changed = changed || end != t.clips.end();
        t.clips.erase (end, t.clips.end());
    }
    return changed;
}

ClipClipboard copyClips (const Project& p, const std::vector<juce::String>& ids)
{
    ClipClipboard out;
    const auto found = collect (p, ids);
    if (found.empty())
        return out;
    auto first = std::numeric_limits<SamplePos>::max();
    for (const auto& f : found)
        first = std::min (first, f.clip.start);
    for (const auto& f : found)   // collect() vem por faixa: a primeira é a de cima
    {
        out.push_back ({ f.track - found.front().track, f.clip });
        out.back().clip.start -= first;
    }
    return out;
}

SamplePos clipboardLength (const ClipClipboard& board)
{
    SamplePos end = 0;
    for (const auto& b : board)
        end = std::max (end, b.clip.start + b.clip.length);
    return end;
}

std::vector<juce::String> pasteClips (Project& p, const ClipClipboard& board, SamplePos at, int trackIndex)
{
    std::vector<juce::String> ids;
    if (trackIndex < 0 || at < 0)
        return ids;
    for (const auto& b : board)
        if (trackIndex + b.trackOffset >= (int) p.tracks.size())
            return ids;
    for (const auto& b : board)
    {
        auto c = b.clip;
        c.id = newId();
        c.start += at;
        ids.push_back (c.id);
        placeClip (p, p.tracks[(size_t) (trackIndex + b.trackOffset)].id, std::move (c));
    }
    return ids;
}

int firstTrackOf (const Project& p, const std::vector<juce::String>& ids)
{
    const auto found = collect (p, ids);
    return found.empty() ? -1 : found.front().track;
}

bool setClipFades (Project& p, const juce::String& clipId, SamplePos fadeIn, SamplePos fadeOut)
{
    auto* c = findClip (p, clipId);
    if (c == nullptr)
        return false;
    fadeIn = juce::jlimit<SamplePos> (0, c->length, fadeIn);
    fadeOut = juce::jlimit<SamplePos> (0, c->length - fadeIn, fadeOut);
    if (c->fadeIn == fadeIn && c->fadeOut == fadeOut)
        return false;
    c->fadeIn = fadeIn;
    c->fadeOut = fadeOut;
    return true;
}

} // namespace bb::tl
