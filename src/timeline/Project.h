#pragma once

#include <juce_core/juce_core.h>

#include "looper/LooperProject.h"

#include <cstdint>
#include <vector>

namespace bb::tl
{

using SamplePos = std::int64_t;
constexpr int maxTracks = 16;

enum class SourceKind { none, input, app, instrument };

// De onde a faixa grava/escuta. Entrada: canais do dispositivo (inputRight -1 = mono).
// Instrumento: entrada MIDI (id do dispositivo; midiInputName só para mostrar) tocando um plugin VST3 da faixa.
struct Source
{
    SourceKind kind = SourceKind::none;
    int inputLeft = -1, inputRight = -1;
    juce::String appExe;                   // ex. "chrome.exe" (minúsculas)
    juce::String midiInput, midiInputName; // instrumento: id do dispositivo MIDI ("" = nenhum) e nome para exibir

    bool operator== (const Source& o) const   // midiInputName não conta (só exibição)
    {
        return kind == o.kind && inputLeft == o.inputLeft && inputRight == o.inputRight && appExe == o.appExe
            && midiInput == o.midiInput;
    }
    bool isStereo() const { return kind == SourceKind::instrument || kind == SourceKind::app
                                   || (kind == SourceKind::input && inputRight >= 0); }
    bool canRecord() const { return kind != SourceKind::none; }
    bool canMonitor() const { return kind == SourceKind::input || kind == SourceKind::app || kind == SourceKind::instrument; }
};

Source instrumentSource (const juce::String& midiInput = {}, const juce::String& midiInputName = {});
Source inputSource (int left, int right = -1);
Source appSource (const juce::String& exe);
juce::String sourceDefaultName (const Source&);   // "Instrumento", "Entrada 1", "Entrada 1+2", "chrome", "Faixa"
juce::String instrumentDefaultName (const juce::String& pluginPath);   // nome do plugin sem extensão ("Sons"/"Bateria" nos embutidos), ou "Instrumento"
std::uint32_t sourceColour (SourceKind);

struct Clip
{
    juce::String id, file;
    SamplePos start = 0, offset = 0, length = 0, fileLength = 0;
    bool missing = false;
};

// Plugin da faixa de instrumento: caminho do .vst3, estado (base64) e nome do perfil de mapeamento.
struct Instrument
{
    juce::String pluginPath, stateBase64, profile;
};

// Ajustes antigos (settings.json) que projetos v1/v2 não guardavam: viram o instrumento da faixa Bateria.
struct LegacyDrumSettings
{
    juce::String midiInput, midiInputName, pluginPath, stateBase64, profile;
};

struct Track
{
    juce::String id, name;
    Source source;
    Instrument instrument;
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
    looper::LooperProject looper;   // fora do desfazer (como tempo e compasso)
};

juce::String newId();
Track* findTrack (Project&, const juce::String& trackId);
Clip* findClip (Project&, const juce::String& clipId, Track** owner = nullptr);
const Track* findTrack (const Project&, const juce::String& trackId);
const Clip* findClip (const Project&, const juce::String& clipId);
juce::String addTrack (Project&, const Source&, const juce::String& name);   // "" se já há maxTracks; monitor = false
// Liga/desliga "ouvir" da faixa (só origens que podem ser ouvidas). false = nada mudou.
bool setTrackMonitor (Project&, const juce::String& trackId, bool on);
bool setTrackSource (Project&, const juce::String& trackId, const Source&);   // monitor desliga; desarma se none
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
