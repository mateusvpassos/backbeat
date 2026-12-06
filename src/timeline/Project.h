#pragma once

#include <juce_core/juce_core.h>

#include "looper/LooperProject.h"

#include <cstdint>
#include <vector>

namespace bb::tl
{

using SamplePos = std::int64_t;
constexpr int maxTracks = 16;
constexpr int maxInstruments = 16, maxEffects = 8;

// Entrada de um instrumento: MIDI (id do dispositivo; midiInputName só para mostrar), canais da interface
// (right -1 = mono) ou programa (captura por processo, exe em minúsculas).
enum class InputKind { none, midi, audio, app };

struct InstrumentInput
{
    InputKind kind = InputKind::none;
    juce::String midiInput, midiInputName;
    int left = -1, right = -1;
    juce::String appExe;

    bool operator== (const InstrumentInput& o) const   // midiInputName não conta (só exibição)
    {
        return kind == o.kind && midiInput == o.midiInput && left == o.left && right == o.right && appExe == o.appExe;
    }
};

// Plugin da cadeia: caminho do .vst3 (ou builtin:*), estado (base64) e desligado (bypass, só efeitos).
struct PluginRef
{
    juce::String path, stateBase64;
    bool bypass = false;

    bool operator== (const PluginRef& o) const { return path == o.path && stateBase64 == o.stateBase64 && bypass == o.bypass; }
};

// O que você toca: entrada + cadeia de plugins (instrumento, só com entrada MIDI; depois efeitos), perfil de
// mapeamento (só MIDI) e saída ao vivo (volume, ouvir). Fica no projeto; as faixas apontam para ele pelo id.
struct Instrument
{
    juce::String id, name;
    InstrumentInput input;
    PluginRef plugin;                  // instrumento (só MIDI)
    std::vector<PluginRef> effects;    // até maxEffects, em ordem
    juce::String profile;
    float gainDb = 0;
    bool monitor = false;
};

struct Clip
{
    juce::String id, file;
    SamplePos start = 0, offset = 0, length = 0, fileLength = 0;
    bool missing = false;
};

// Ajustes antigos (settings.json) que projetos v1/v2 não guardavam: viram o instrumento da faixa Bateria.
struct LegacyDrumSettings
{
    juce::String midiInput, midiInputName, pluginPath, stateBase64, profile;
};

// Onde se grava. Volume/mudo/solo valem para a reprodução dos clipes.
struct Track
{
    juce::String id, name;
    juce::String instrumentId;   // "" = sem origem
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
    std::vector<Instrument> instruments;
    std::vector<Track> tracks;
    looper::LooperProject looper;   // fora do desfazer (como tempo e compasso)
};

juce::String newId();

juce::String addInstrument (Project&, const InstrumentInput&, const juce::String& name);   // "" no limite; nome "" = padrão
bool removeInstrument (Project&, const juce::String& id);   // faixas que usam ficam sem origem (e desarmadas)
const Instrument* findInstrument (const Project&, const juce::String& id);
Instrument* findInstrument (Project&, const juce::String& id);
// "Teclado" ou nome do plugin sem extensão ("Sons"/"Bateria" nos embutidos) (MIDI), "Entrada 1", "Entrada 1+2", "chrome".
juce::String instrumentDefaultName (const InstrumentInput&, const PluginRef& = {});
// Bateria Backbeat, SSD5 (pelo nome do .vst3) ou com perfil de mapeamento.
bool isDrumInstrument (const Instrument&);

Track* findTrack (Project&, const juce::String& trackId);
Clip* findClip (Project&, const juce::String& clipId, Track** owner = nullptr);
const Track* findTrack (const Project&, const juce::String& trackId);
const Clip* findClip (const Project&, const juce::String& clipId);
bool removeTrack (Project&, const juce::String& trackId);
bool placeClip (Project&, const juce::String& trackId, Clip clip);    // sobrescreve [start, start+length)
bool moveClip (Project&, const juce::String& clipId, const juce::String& toTrackId, SamplePos newStart);
bool trimClipStart (Project&, const juce::String& clipId, SamplePos newStart);
bool trimClipEnd (Project&, const juce::String& clipId, SamplePos newEnd);
bool splitClip (Project&, const juce::String& clipId, SamplePos at);
bool deleteClip (Project&, const juce::String& clipId);
SamplePos projectEnd (const Project&);
SamplePos snapToBeat (SamplePos, double bpm, int sampleRate);

// ---------------------------------------------------------------------------------------------------------------
// ADAPTADOR PROVISÓRIO (até as Tasks 2–5 do plano de instrumentos): o motor, o rack e as telas ainda pensam em
// "origem da faixa". Estas funções resolvem a origem pelo instrumento da faixa (track.instrumentId → instrumento)
// e as edições antigas por faixa mexem no instrumento dela, mantendo um instrumento por faixa enquanto não há tela
// de instrumentos. Apagar junto com o código que as usa.
// ---------------------------------------------------------------------------------------------------------------
enum class SourceKind { none, input, app, instrument };

// Origem no formato antigo (o motor ainda usa por slot). Entrada: canais (inputRight -1 = mono).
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
std::uint32_t sourceColour (SourceKind);
Source sourceOf (const InstrumentInput&);
InstrumentInput inputOf (const Source&);

// Origem / instrumento / ouvir da faixa (sem instrumento: Source{}, nullptr, false).
Source trackSource (const Project&, const Track&);
const Instrument* trackInstrument (const Project&, const Track&);
Instrument* trackInstrument (Project&, const Track&);
bool trackMonitor (const Project&, const Track&);
juce::String trackPluginPath (const Project&, const Track&);
juce::String trackProfile (const Project&, const Track&);
// Ganho do slot do motor: o slot ainda mistura ao vivo e reprodução, então soma o da faixa e o do instrumento.
// Projeto migrado (instrumento copia o volume da faixa) aplica o volume duas vezes no slot até a Task 2 separar.
float trackSlotGainDb (const Project&, const Track&);

// Faixa nova com um instrumento novo para a origem (Source{} = sem instrumento). "" se já há maxTracks ou
// maxInstruments (projeto intacto). Ouvir desligado. Antes de criar, apaga instrumentos que nenhuma faixa usa.
juce::String addTrack (Project&, const Source&, const juce::String& name);
// Troca a origem: mexe no instrumento da faixa se só ela o usa (o plugin fica se continuar MIDI), senão cria outro
// copiando efeitos e volume (e plugin e perfil, se MIDI); ouvir desliga; Source{} solta o instrumento e desarma.
// Apaga instrumentos que ficaram sem faixa. false se não cabe outro instrumento (projeto intacto).
bool setTrackSource (Project&, const juce::String& trackId, const Source&);
// Ouvir do instrumento da faixa. false = nada mudou (ou faixa sem instrumento).
bool setTrackMonitor (Project&, const juce::String& trackId, bool on);
void removeUnusedInstruments (Project&);

} // namespace bb::tl
