#include "timeline/MidiClip.h"

#include "rec/TakeFiles.h"

#include <algorithm>
#include <cmath>
#include <map>

namespace bb::tl
{

namespace
{
    int orderOf (const SequenceEvent& e) { return e.isNoteOff() ? 0 : e.isNoteOn() ? 2 : 1; }

    bool sameNotes (const MidiNotes& a, const MidiNotes& b) { return a.notes == b.notes && a.controls == b.controls; }
}

std::shared_ptr<const MidiNotes> makeNotes (MidiNotes m)
{
    for (auto& n : m.notes)
    {
        n.start = std::max<SamplePos> (0, n.start);
        n.length = std::max<SamplePos> (1, n.length);
        n.note = (std::uint8_t) std::min<int> (127, n.note);
        n.velocity = (std::uint8_t) juce::jlimit (1, 127, (int) n.velocity);
        n.channel = (std::uint8_t) (n.channel & 0x0F);
    }
    std::stable_sort (m.notes.begin(), m.notes.end(), [] (const MidiNote& a, const MidiNote& b)
                      { return a.start != b.start ? a.start < b.start : a.note < b.note; });
    std::stable_sort (m.controls.begin(), m.controls.end(), [] (const MidiControl& a, const MidiControl& b) { return a.pos < b.pos; });
    return std::make_shared<const MidiNotes> (std::move (m));
}

Clip makeMidiClip (std::shared_ptr<const MidiNotes> notes, SamplePos start, SamplePos length)
{
    Clip c;
    c.id = newId();
    c.notes = std::move (notes);
    c.start = std::max<SamplePos> (0, start);
    c.length = std::max<SamplePos> (1, length);
    c.fileLength = midiClipMaxLength;
    return c;
}

MidiNotes notesFromEvents (const std::vector<TakeEvent>& events, int sampleRate)
{
    MidiNotes out;
    std::map<int, size_t> open;   // canal e nota -> índice em out.notes
    const auto gate = (SamplePos) (0.1 * sampleRate);
    for (const auto& e : events)
    {
        const auto pos = (SamplePos) std::llround (e.timeSec * sampleRate);
        const int status = e.data[0] & 0xF0, channel = e.data[0] & 0x0F, key = channel * 128 + (e.data[1] & 0x7F);
        const bool on = status == 0x90 && e.data[2] > 0, off = status == 0x80 || (status == 0x90 && e.data[2] == 0);
        if (on || off)
        {
            if (const auto it = open.find (key); it != open.end())
            {
                auto& n = out.notes[it->second];
                n.length = std::max<SamplePos> (1, pos - n.start);
                open.erase (it);
            }
            if (on)
            {
                open[key] = out.notes.size();
                out.notes.push_back ({ pos, gate, e.data[1], e.data[2], (std::uint8_t) channel });
            }
        }
        else if (status >= 0xA0 && status < 0xF0)
        {
            out.controls.push_back ({ pos, { e.data[0], e.data[1], e.data[2] }, e.size });
        }
    }
    return out;
}

bool readMidiAsNotes (const juce::File& file, double bpm, int sampleRate, MidiNotes& out)
{
    juce::FileInputStream in (file);
    juce::MidiFile midi;
    if (! in.openedOk() || ! midi.readFrom (in))
        return false;
    double secondsPerTick = 0.0;
    if (const int format = midi.getTimeFormat(); format > 0)
        secondsPerTick = 60.0 / juce::jmax (1.0, bpm) / format;
    else   // SMPTE: já é tempo, não batida
    {
        midi.convertTimestampTicksToSeconds();
        secondsPerTick = 1.0;
    }

    std::vector<TakeEvent> events;
    for (int t = 0; t < midi.getNumTracks(); ++t)
        for (const auto* holder : *midi.getTrack (t))
        {
            const auto& m = holder->message;
            const int size = m.getRawDataSize();
            if (size < 1 || size > 3 || m.getRawData()[0] < 0x80 || m.getRawData()[0] >= 0xF0)
                continue;
            TakeEvent e;
            e.timeSec = m.getTimeStamp() * secondsPerTick;
            e.size = (std::uint8_t) size;
            std::copy (m.getRawData(), m.getRawData() + size, e.data);
            events.push_back (e);
        }
    // Num mesmo instante o fim vem antes: nota repetida colada não some.
    std::stable_sort (events.begin(), events.end(), [] (const TakeEvent& a, const TakeEvent& b)
    {
        const auto off = [] (const TakeEvent& e) { return (e.data[0] & 0xF0) == 0x80 || ((e.data[0] & 0xF0) == 0x90 && e.data[2] == 0); };
        return a.timeSec != b.timeSec ? a.timeSec < b.timeSec : off (a) && ! off (b);
    });
    out = notesFromEvents (events, sampleRate);
    return ! out.notes.empty();
}

SamplePos notesEnd (const MidiNotes& m)
{
    SamplePos end = 0;
    for (const auto& n : m.notes)
        end = std::max (end, n.start + n.length);
    return end;
}

juce::File notesFileFor (const Clip& c, const juce::File& audioDir)
{
    if (c.isMidi() || c.file.isEmpty() || audioDir == juce::File())
        return {};
    const auto file = audioDir.getChildFile (c.file).withFileExtension (".mid");
    return file.existsAsFile() ? file : juce::File();
}

bool audioClipToNotes (Clip& c, const juce::File& audioDir, int sampleRate)
{
    const auto file = notesFileFor (c, audioDir);
    if (file == juce::File())
        return false;
    auto notes = notesFromEvents (takefiles::readMidiFile (file), sampleRate);
    if (notes.notes.empty())
        return false;
    c.notes = makeNotes (std::move (notes));
    c.file = {};
    c.missing = false;
    c.fileLength = midiClipMaxLength;
    c.gainDb = 0.0f;
    c.fadeIn = c.fadeOut = 0;
    return true;
}

bool setClipNotes (Project& p, const juce::String& clipId, MidiNotes m)
{
    auto* c = findClip (p, clipId);
    if (c == nullptr || ! c->isMidi())
        return false;
    auto next = makeNotes (std::move (m));
    if (sameNotes (*next, *c->notes))
        return false;
    c->notes = std::move (next);
    return true;
}

SamplePos snapToGrid (SamplePos pos, double division, double bpm, int sampleRate)
{
    if (division <= 0.0 || bpm <= 0.0 || sampleRate <= 0)
        return pos;
    const double step = sampleRate * 60.0 / bpm / division;
    return (SamplePos) std::llround (std::round ((double) pos / step) * step);
}

bool quantizeClip (Project& p, const juce::String& clipId, double division, float strength, const std::vector<int>& only)
{
    const auto* c = findClip (p, clipId);
    if (c == nullptr || ! c->isMidi())
        return false;
    auto m = *c->notes;
    const auto toTimeline = c->start - c->offset;
    for (int i = 0; i < (int) m.notes.size(); ++i)
    {
        auto& n = m.notes[(size_t) i];
        if (n.start < c->offset || n.start >= c->offset + c->length
            || (! only.empty() && std::find (only.begin(), only.end(), i) == only.end()))
            continue;
        const auto at = n.start + toTimeline;
        const auto target = snapToGrid (at, division, p.bpm, p.sampleRate);
        // Nunca para fora do clipe: a nota do primeiro tempo tocada um pouco antes não some.
        n.start = std::max (c->offset, n.start + (SamplePos) std::llround ((double) (target - at) * strength));
        if (n.start >= c->offset + c->length)
            n.start = c->offset + c->length - 1;
    }
    return setClipNotes (p, clipId, std::move (m));
}

std::vector<SequenceEvent> trackSequence (const Track& t, int trackIndex)
{
    std::vector<SequenceEvent> out;
    const auto add = [&] (SamplePos pos, std::uint8_t a, std::uint8_t b, std::uint8_t c, std::uint8_t size)
    {
        SequenceEvent e;
        e.pos = pos;
        e.data[0] = a;
        e.data[1] = b;
        e.data[2] = c;
        e.size = size;
        e.track = (std::uint8_t) trackIndex;
        out.push_back (e);
    };
    for (const auto& c : t.clips)
    {
        if (! c.isMidi())
            continue;
        const auto from = c.offset, to = c.offset + c.length, shift = c.start - c.offset;
        std::map<int, const MidiControl*> before;   // último valor de cada controle antes do clipe aparado
        for (const auto& k : c.notes->controls)
        {
            if (k.pos < from)
            {
                const int status = k.data[0] & 0xF0;
                if (status != 0xA0 && status != 0xD0)   // pressão é da nota que ficou para trás
                    before[(k.data[0] << 8) | (status == 0xB0 ? k.data[1] : 0)] = &k;
            }
            else if (k.pos < to)
            {
                add (k.pos + shift, k.data[0], k.data[1], k.data[2], k.size);
            }
        }
        for (const auto& [key, k] : before)
            add (c.start, k->data[0], k->data[1], k->data[2], k->size);
        for (const auto& n : c.notes->notes)
        {
            if (n.start < from || n.start >= to)
                continue;
            add (n.start + shift, (std::uint8_t) (0x90 | n.channel), n.note, n.velocity, 3);
            add (std::min (n.start + n.length, to) + shift, (std::uint8_t) (0x80 | n.channel), n.note, 0, 3);
        }
    }
    std::stable_sort (out.begin(), out.end(), [] (const SequenceEvent& a, const SequenceEvent& b)
                      { return a.pos != b.pos ? a.pos < b.pos : orderOf (a) < orderOf (b); });
    return out;
}

std::shared_ptr<const MidiPlan> makeMidiPlan (const Project& p)
{
    auto plan = std::make_shared<MidiPlan>();
    for (int i = 0; i < (int) p.tracks.size() && i < maxTracks; ++i)
    {
        const auto& t = p.tracks[(size_t) i];
        const int c = trackInstrumentIndex (p, t);
        if (c < 0 || ! hasMidiClips (t))
            continue;
        auto& events = plan->channels[(size_t) c];
        const auto more = trackSequence (t, i);
        events.insert (events.end(), more.begin(), more.end());
        plan->tracks[(size_t) c] = (std::uint16_t) (plan->tracks[(size_t) c] | (1u << i));
    }
    for (auto& events : plan->channels)
        std::stable_sort (events.begin(), events.end(), [] (const SequenceEvent& a, const SequenceEvent& b)
                          { return a.pos != b.pos ? a.pos < b.pos : orderOf (a) < orderOf (b); });
    return plan;
}

bool hasMidiClips (const Track& t)
{
    return std::any_of (t.clips.begin(), t.clips.end(), [] (const Clip& c) { return c.isMidi(); });
}

bool hasMidiClips (const Project& p)
{
    return std::any_of (p.tracks.begin(), p.tracks.end(), [] (const Track& t) { return hasMidiClips (t); });
}

} // namespace bb::tl
