#include "practice/Song.h"
#include "practice/TempoMap.h"

#include <juce_audio_basics/juce_audio_basics.h>

#include <algorithm>
#include <cmath>
#include <deque>
#include <map>

namespace bb::practice
{

// ---------------------------------------------------------------------------
// JSON
// ---------------------------------------------------------------------------

std::optional<Song> songFromJson (const juce::var& v)
{
    auto* o = v.getDynamicObject();
    if (o == nullptr)
        return std::nullopt;

    Song s;
    s.id = o->getProperty ("id").toString();
    s.title = o->getProperty ("title").toString();
    s.artist = o->getProperty ("artist").toString();
    s.kind = o->getProperty ("kind").toString();
    s.meter = o->hasProperty ("meter") ? (int) o->getProperty ("meter") : 4;
    s.player = o->hasProperty ("player") ? (int) o->getProperty ("player") : 0;
    s.lengthBeats = (double) o->getProperty ("lengthBeats");
    s.builtin = o->hasProperty ("builtin") ? (bool) o->getProperty ("builtin") : true;
    if (s.id.isEmpty() || s.meter < 1)
        return std::nullopt;

    if (auto* tempo = o->getProperty ("tempo").getArray())
        for (const auto& t : *tempo)
        {
            const double bpm = (double) t.getProperty ("bpm", 0.0);
            if (bpm <= 0.0)
                return std::nullopt;
            s.tempo.push_back ({ (double) t.getProperty ("b", 0.0), bpm });
        }

    auto* parts = o->getProperty ("parts").getArray();
    if (parts == nullptr)
        return std::nullopt;
    for (const auto& pv : *parts)
    {
        Part p;
        p.name = pv.getProperty ("name", {}).toString();
        p.preset = pv.getProperty ("preset", {}).toString();
        p.drums = (bool) pv.getProperty ("drums", false);
        p.autoPart = (bool) pv.getProperty ("auto", false);
        auto* notes = pv.getProperty ("notes", {}).getArray();
        if (notes == nullptr)
            return std::nullopt;
        for (const auto& nv : *notes)
        {
            auto* a = nv.getArray();
            if (a == nullptr || a->size() < 4)
                return std::nullopt;
            p.notes.push_back ({ (double) (*a)[0], (double) (*a)[1], (int) (*a)[2], (int) (*a)[3] });
        }
        s.parts.push_back (std::move (p));
    }
    if (s.player >= (int) s.parts.size())
        s.player = 0;
    return s;
}

juce::var songToJson (const Song& s)
{
    auto* o = new juce::DynamicObject();
    o->setProperty ("id", s.id);
    o->setProperty ("title", s.title);
    o->setProperty ("artist", s.artist);
    o->setProperty ("kind", s.kind);
    o->setProperty ("meter", s.meter);

    juce::Array<juce::var> tempo;
    for (const auto& t : s.tempo)
    {
        auto* to = new juce::DynamicObject();
        to->setProperty ("b", t.b);
        to->setProperty ("bpm", t.bpm);
        tempo.add (juce::var (to));
    }
    o->setProperty ("tempo", tempo);

    juce::Array<juce::var> parts;
    for (const auto& p : s.parts)
    {
        auto* po = new juce::DynamicObject();
        po->setProperty ("name", p.name);
        po->setProperty ("preset", p.preset);
        po->setProperty ("drums", p.drums);
        po->setProperty ("auto", p.autoPart);
        juce::Array<juce::var> notes;
        for (const auto& n : p.notes)
            notes.add (juce::var (juce::Array<juce::var> { n.b, n.d, n.n, n.v }));
        po->setProperty ("notes", notes);
        parts.add (juce::var (po));
    }
    o->setProperty ("parts", parts);
    o->setProperty ("player", s.player);
    o->setProperty ("lengthBeats", s.lengthBeats);
    o->setProperty ("builtin", s.builtin);
    return juce::var (o);
}

// ---------------------------------------------------------------------------
// MIDI
// ---------------------------------------------------------------------------

namespace
{
    // famílias GM (programa >> 3) e o som correspondente no Sons Backbeat
    const wchar_t* const kFamily[16] = { L"Piano", L"Percussão cromática", L"Órgão", L"Violão / guitarra", L"Baixo", L"Cordas", L"Ensemble", L"Metais",
                                         L"Palhetas", L"Sopros", L"Synth lead", L"Synth pad", L"Synth FX", L"Étnico", L"Percussão", L"Efeitos" };
    const char* const kPreset[16] = { "grand", "marimba", "organ", "guitar", "ebass", "strings", "strings", "brass",
                                      "flute", "flute", "lead", "pad", "pad", "pluck", "marimba", "pad" };

    struct MidiNote { double tick; int n, v, ch; double dur; };

    struct MidiTrack
    {
        juce::String name;
        std::vector<MidiNote> notes;
        std::map<int, int> programs;   // canal -> primeiro programa
    };

    // /^track\s*\d*$/i
    bool isGenericTrackName (const juce::String& name)
    {
        const auto s = name.toStdString();
        // bytes ASCII em minuscula (substr + juce::String poderia cortar um caractere UTF-8)
        static constexpr char word[] = "track";
        bool prefix = s.size() >= 5;
        for (size_t k = 0; prefix && k < 5; ++k)
            prefix = std::tolower ((unsigned char) s[k]) == word[k];
        if (! prefix)
            return false;
        size_t i = 5;
        while (i < s.size() && std::isspace ((unsigned char) s[i])) ++i;
        while (i < s.size() && std::isdigit ((unsigned char) s[i])) ++i;
        return i == s.size();
    }

    // nome de faixa MIDI: bytes em latin1
    juce::String latin1 (const juce::uint8* d, int len)
    {
        juce::String s;
        for (int i = 0; i < len; ++i)
            s += juce::String::charToString ((juce::juce_wchar) d[i]);
        return s.trim();
    }

    // "Escala_teste.mid" -> "Escala teste"
    juce::String titleFromFileName (juce::String f)
    {
        if (f.endsWithIgnoreCase (".mid")) f = f.dropLastCharacters (4);
        else if (f.endsWithIgnoreCase (".midi")) f = f.dropLastCharacters (5);
        std::string out;
        bool prevUnderscore = false;
        for (char c : f.toStdString())
        {
            if (c == '_')
            {
                if (! prevUnderscore) out += ' ';
                prevUnderscore = true;
            }
            else
            {
                out += c;
                prevUnderscore = false;
            }
        }
        return juce::String::fromUTF8 (out.c_str()).trim();
    }
}

std::optional<Song> songFromMidi (const juce::File& file, juce::String& error)
{
    juce::FileInputStream in (file);
    if (! in.openedOk())
    {
        error = L"não foi possível abrir o arquivo";
        return std::nullopt;
    }
    return songFromMidiStream (in, file.getFileName(), error);
}

std::optional<Song> songFromMidiStream (juce::InputStream& in, const juce::String& fileName, juce::String& error)
{
    juce::MidiFile mf;
    if (! mf.readFrom (in, false))
    {
        error = L"não é um arquivo MIDI";
        return std::nullopt;
    }
    const int division = mf.getTimeFormat();
    if (division < 0)
    {
        error = L"MIDI com tempo SMPTE não é suportado";
        return std::nullopt;
    }
    if (division == 0)
    {
        error = L"não é um arquivo MIDI";
        return std::nullopt;
    }
    const double ppq = division;

    std::vector<MidiTrack> tracks;
    std::vector<std::pair<double, double>> tempos;   // tick, bpm
    bool haveSig = false;
    int sigNum = 4, sigDen = 4;
    size_t totalNotes = 0;

    for (int ti = 0; ti < mf.getNumTracks(); ++ti)
    {
        const auto* seq = mf.getTrack (ti);
        MidiTrack tr;
        std::map<int, std::deque<MidiNote>> open;

        for (auto* ev : *seq)
        {
            const auto& m = ev->message;
            const double tick = m.getTimeStamp();
            if (m.isMetaEvent())
            {
                const int len = m.getMetaEventLength();
                if (m.isTempoMetaEvent() && len == 3)
                {
                    const double spq = m.getTempoSecondsPerQuarterNote();
                    if (tempos.size() >= maxTempoEvents)
                    {
                        error = L"MIDI com eventos de andamento demais";
                        return std::nullopt;
                    }
                    if (std::isfinite (spq) && spq > 0.0)
                        tempos.push_back ({ tick, juce::jlimit (20.0, 400.0, 60.0 / spq) });
                }
                else if (m.isTimeSignatureMetaEvent() && ! haveSig)
                {
                    m.getTimeSignatureInfo (sigNum, sigDen);
                    haveSig = true;
                }
                else if (m.isTrackNameEvent() && tr.name.isEmpty())
                    tr.name = latin1 (m.getMetaEventData(), len);
            }
            else if (m.isNoteOn())
            {
                if (++totalNotes > maxSongNotes)
                {
                    error = L"MIDI com notas demais";
                    return std::nullopt;
                }
                open[m.getChannel() * 128 + m.getNoteNumber()].push_back ({ tick, m.getNoteNumber(), (int) m.getVelocity(), m.getChannel() - 1, 0.0 });
            }
            else if (m.isNoteOff())
            {
                auto it = open.find (m.getChannel() * 128 + m.getNoteNumber());
                if (it != open.end() && ! it->second.empty())
                {
                    auto s = it->second.front();
                    it->second.pop_front();
                    s.dur = tick - s.tick;
                    tr.notes.push_back (s);
                }
            }
            else if (m.isProgramChange())
            {
                if (tr.programs.find (m.getChannel() - 1) == tr.programs.end())
                    tr.programs[m.getChannel() - 1] = m.getProgramChangeNumber();
            }
        }
        // notas que ficaram abertas fecham num tempo
        for (auto& kv : open)
            for (auto s : kv.second)
            {
                s.dur = ppq;
                tr.notes.push_back (s);
            }
        std::stable_sort (tr.notes.begin(), tr.notes.end(), [] (const MidiNote& a, const MidiNote& b) { return a.tick < b.tick; });
        tracks.push_back (std::move (tr));
    }

    Song song;
    if (tempos.empty())
        tempos.push_back ({ 0.0, 120.0 });
    for (const auto& t : tempos)
        song.tempo.push_back ({ t.first / ppq, std::round (t.second * 100.0) / 100.0 });

    if (! haveSig) { sigNum = 4; sigDen = 4; }
    song.meter = (sigDen > 0 && (sigNum * 4) % sigDen == 0) ? sigNum * 4 / sigDen : 4;
    song.meter = juce::jlimit (1, 16, song.meter);

    for (const auto& tr : tracks)
    {
        std::vector<int> chans;
        for (const auto& n : tr.notes)
            if (std::find (chans.begin(), chans.end(), n.ch) == chans.end())
                chans.push_back (n.ch);

        for (int ch : chans)
        {
            Part p;
            for (const auto& n : tr.notes)
                if (n.ch == ch)
                    p.notes.push_back ({ n.tick / ppq, std::max (n.dur / ppq, 0.05), n.n, n.v });
            if (p.notes.empty())
                continue;

            p.drums = (ch == 9);
            const auto pi = tr.programs.find (ch);
            const int fam = (pi != tr.programs.end() ? pi->second : 0) >> 3;
            const juce::String famName = p.drums ? juce::String (L"Bateria") : juce::String (kFamily[fam]);
            p.name = (tr.name.isNotEmpty() && ! isGenericTrackName (tr.name)) ? tr.name : famName;
            if (chans.size() > 1)
                p.name += " (canal " + juce::String (ch + 1) + ")";
            p.preset = p.drums ? juce::String() : juce::String (kPreset[fam]);
            song.parts.push_back (std::move (p));
        }
    }
    if (song.parts.empty())
    {
        error = L"o arquivo não tem notas";
        return std::nullopt;
    }
    double endBeats = 0.0;
    for (const auto& p : song.parts)
        for (const auto& x : p.notes)
            endBeats = std::max (endBeats, x.b + x.d);
    if (! std::isfinite (endBeats) || endBeats > maxSongBeats || TempoMap (song.tempo).toSeconds (endBeats) > maxSongSeconds)
    {
        error = L"música longa demais (máximo de 2 horas)";
        return std::nullopt;
    }

    song.title = titleFromFileName (fileName);
    song.id = "midi:" + fileName;
    song.artist = "MIDI importado";
    song.kind = "midi";
    song.builtin = false;

    // jogador: a parte melódica com mais notas (empate: a primeira)
    song.player = -1;
    size_t best = 0;
    for (size_t i = 0; i < song.parts.size(); ++i)
        if (! song.parts[i].drums && (song.player < 0 || song.parts[i].notes.size() > best))
        {
            song.player = (int) i;
            best = song.parts[i].notes.size();
        }
    return song;
}

} // namespace bb::practice
