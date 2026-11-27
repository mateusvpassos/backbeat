#pragma once

#include <juce_core/juce_core.h>

#include <cstdint>
#include <vector>

namespace bb::tl
{

using SamplePos = std::int64_t;
constexpr int maxTracks = 16;

enum class SourceKind { none, drums, input, app };

// De onde a faixa grava/escuta. Entrada: canais do dispositivo (inputRight -1 = mono).
struct Source
{
    SourceKind kind = SourceKind::none;
    int inputLeft = -1, inputRight = -1;
    juce::String appExe;                   // ex. "chrome.exe" (minúsculas)

    bool operator== (const Source& o) const
    {
        return kind == o.kind && inputLeft == o.inputLeft && inputRight == o.inputRight && appExe == o.appExe;
    }
    bool isStereo() const { return kind == SourceKind::drums || kind == SourceKind::app
                                   || (kind == SourceKind::input && inputRight >= 0); }
    bool canRecord() const { return kind != SourceKind::none; }
    bool canMonitor() const { return kind == SourceKind::input || kind == SourceKind::app; }
};

Source drumsSource();
Source inputSource (int left, int right = -1);
Source appSource (const juce::String& exe);
juce::String sourceDefaultName (const Source&);   // "Bateria", "Entrada 1", "Entrada 1+2", "chrome", "Faixa"
std::uint32_t sourceColour (SourceKind);

struct Clip
{
    juce::String id, file;
    SamplePos start = 0, offset = 0, length = 0, fileLength = 0;
    bool missing = false;
};

struct Track
{
    juce::String id, name;
    Source source;
    float gainDb = 0;
    bool mute = false, solo = false, armed = false, monitor = false;
    std::vector<Clip> clips;
};

struct Project
{
    int sampleRate = 48000;
    double bpm = 120.0;
    int beatsPerBar = 4;
    SamplePos loopStart = 0, loopEnd = 0;
    bool loopOn = false;
    std::vector<Track> tracks;
};

juce::String newId();
Track* findTrack (Project&, const juce::String& trackId);
Clip* findClip (Project&, const juce::String& clipId, Track** owner = nullptr);
const Track* findTrack (const Project&, const juce::String& trackId);
const Clip* findClip (const Project&, const juce::String& clipId);
juce::String addTrack (Project&, const Source&, const juce::String& name);   // "" se já há maxTracks; monitor = app
bool setTrackSource (Project&, const juce::String& trackId, const Source&);   // monitor ao padrão da origem; desarma se none
bool removeTrack (Project&, const juce::String& trackId);
bool placeClip (Project&, const juce::String& trackId, Clip clip);    // sobrescreve [start, start+length)
bool moveClip (Project&, const juce::String& clipId, const juce::String& toTrackId, SamplePos newStart);
bool trimClipStart (Project&, const juce::String& clipId, SamplePos newStart);
bool trimClipEnd (Project&, const juce::String& clipId, SamplePos newEnd);
bool splitClip (Project&, const juce::String& clipId, SamplePos at);
bool deleteClip (Project&, const juce::String& clipId);
SamplePos projectEnd (const Project&);
SamplePos snapToBeat (SamplePos, double bpm, int sampleRate);

} // namespace bb::tl
