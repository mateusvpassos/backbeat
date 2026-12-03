#pragma once

// Modelo de música do modo Praticar (porte de songs.js / midi-file.js do Rubato).
// Tempos em tempos (semínimas); notas MIDI; força 1..127.

#include <juce_core/juce_core.h>

#include <optional>
#include <vector>

namespace bb::practice
{

struct Note { double b = 0, d = 0; int n = 60, v = 90; };      // início, duração, nota MIDI, força

struct Part
{
    juce::String name, preset;
    bool drums = false, autoPart = false;                      // autoPart: só acompanha, o jogador não toca
    std::vector<Note> notes;
};

struct TempoSeg { double b = 0, bpm = 120; };

struct Song
{
    juce::String id, title, artist, kind;                      // kind: keys | pads | midi
    int meter = 4;                                             // tempos por compasso
    std::vector<TempoSeg> tempo;
    std::vector<Part> parts;
    int player = 0;                                            // parte padrão do teclado (-1 = nenhuma)
    double lengthBeats = 0;
    bool builtin = true;
};

// JSON das músicas embutidas (assets/songs/<id>.json); notas como [b, d, n, v].
std::optional<Song> songFromJson (const juce::var&);
juce::var songToJson (const Song&);

// Limites de um MIDI importado (arquivo malformado não pode estourar memória nem tempo).
constexpr double maxSongBeats = 100000.0;
constexpr double maxSongSeconds = 2.0 * 3600.0;
constexpr size_t maxSongNotes = 200000;
constexpr size_t maxTempoEvents = 10000;

// Importa um .mid (formato 0/1, PPQ). Regras do midi-file.js: uma parte por faixa x canal,
// canal 10 = bateria, nome pela família GM, jogador = parte melódica com mais notas, 1o compasso do arquivo.
// Em erro devolve nullopt e preenche `error`.
std::optional<Song> songFromMidi (const juce::File&, juce::String& error);
std::optional<Song> songFromMidiStream (juce::InputStream&, const juce::String& fileName, juce::String& error);

} // namespace bb::practice
