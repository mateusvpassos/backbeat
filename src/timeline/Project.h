#pragma once

#include <juce_core/juce_core.h>

#include <cstdint>
#include <vector>

namespace bb::tl
{

using SamplePos = std::int64_t;
constexpr int maxTracks = 16;

enum class Origin { bateria, chrome, entrada1, entrada2, importado };

juce::String originId (Origin);
juce::String originLabel (Origin);
std::uint32_t originColour (Origin);

struct Clip
{
    juce::String id, file;
    SamplePos start = 0, offset = 0, length = 0, fileLength = 0;
    bool missing = false;
};

struct Track
{
    juce::String id, name;
    Origin origin = Origin::importado;
    float gainDb = 0;
    bool mute = false, solo = false, armed = false;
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
juce::String addTrack (Project&, Origin, const juce::String& name);   // "" se já há maxTracks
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
