#pragma once

#include <juce_core/juce_core.h>

#include "looper/LooperProject.h"

#include <cstdint>
#include <memory>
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
    float pan = 0;                     // -1 esquerda .. 1 direita (som ao vivo; a gravação é antes)
    bool monitor = false;
};

// Notas de um clipe, em amostras desde o começo do material (Clip::offset 0). channel 0..15.
struct MidiNote
{
    SamplePos start = 0, length = 0;
    std::uint8_t note = 60, velocity = 100, channel = 0;

    bool operator== (const MidiNote& o) const
    {
        return start == o.start && length == o.length && note == o.note && velocity == o.velocity && channel == o.channel;
    }
};

// O resto que o instrumento recebeu (pedal, chimbal, bend, pressão): toca junto, sem edição.
struct MidiControl
{
    SamplePos pos = 0;
    std::uint8_t data[3] {};
    std::uint8_t size = 0;

    bool operator== (const MidiControl& o) const
    {
        return pos == o.pos && size == o.size && data[0] == o.data[0] && data[1] == o.data[1] && data[2] == o.data[2];
    }
};

struct MidiNotes
{
    std::vector<MidiNote> notes;         // em ordem de início
    std::vector<MidiControl> controls;   // em ordem
};

constexpr SamplePos midiClipMaxLength = (SamplePos) 1 << 40;   // clipe de notas estica à vontade

// Áudio (file) ou notas (notes, tocadas pelo instrumento da faixa; ver MidiClip.h).
struct Clip
{
    juce::String id, file;
    SamplePos start = 0, offset = 0, length = 0, fileLength = 0;
    bool missing = false;
    float gainDb = 0;
    SamplePos fadeIn = 0, fadeOut = 0;
    std::shared_ptr<const MidiNotes> notes;   // imutável e dividido entre cópias (desfazer, colar): editar troca o ponteiro

    bool isMidi() const noexcept { return notes != nullptr; }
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
    float gainDb = 0, pan = 0;
    bool mute = false, solo = false, armed = false;
    bool recordNotes = false;    // o take vira clipe de notas (o áudio fica no arquivo)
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
// Perfil de mapeamento vale para o instrumento? (Sons Backbeat é melódico: nunca mapeia notas.)
bool usesProfile (const Instrument&);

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
bool setClipGain (Project&, const juce::String& clipId, float gainDb);   // -60..+40 dB
SamplePos projectEnd (const Project&);
SamplePos snapToBeat (SamplePos, double bpm, int sampleRate);

// Faixa nova que usa o instrumento (id "" = sem origem, para clipes importados). "" se já há maxTracks ou se o id
// não existe (projeto intacto). Faixa e instrumento têm limites separados: o chamador diz qual estourou.
juce::String addTrack (Project&, const juce::String& instrumentId, const juce::String& name);
// Troca o instrumento da faixa ("" = nenhum: solta e desarma). false = faixa/instrumento inexistente ou nada mudou.
bool setTrackInstrument (Project&, const juce::String& trackId, const juce::String& instrumentId);

// Instrumento da faixa (nullptr = sem origem ou instrumento apagado).
const Instrument* trackInstrument (const Project&, const Track&);
Instrument* trackInstrument (Project&, const Track&);
// Canal de instrumento do motor da faixa = índice do instrumento dela em Project::instruments (-1 = sem
// instrumento, ou índice de faixa inválido).
int trackInstrumentIndex (const Project&, const Track&);
int trackInstrumentIndex (const Project&, int trackIndex);

// ---------------------------------------------------------------------------------------------------------------
// Origem no formato de motor/gravação (tipo de entrada, canais, programa): o motor, o Recorder e as legendas
// ainda falam em Source. Converte de/para a entrada do instrumento.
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

} // namespace bb::tl
