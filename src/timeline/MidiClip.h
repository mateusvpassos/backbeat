#pragma once

#include "timeline/Project.h"

#include <array>
#include <functional>
#include <memory>
#include <vector>

namespace bb
{
struct TakeEvent;
}

namespace bb::tl
{

// Clipes de notas (Clip::notes): criar, ler de .mid, quantizar e virar eventos para o motor e para a exportação.
// Posições em amostras, como nos clipes de áudio: mudar o BPM não mexe no que foi gravado.

// Mensagem de um clipe já na posição da timeline.
struct SequenceEvent
{
    SamplePos pos = 0;
    std::uint8_t data[3] {};
    std::uint8_t size = 0;
    std::uint8_t track = 0;   // índice da faixa

    bool isNoteOn() const noexcept  { return (data[0] & 0xF0) == 0x90 && data[2] > 0; }
    bool isNoteOff() const noexcept { return (data[0] & 0xF0) == 0x80 || ((data[0] & 0xF0) == 0x90 && data[2] == 0); }
};

// O que cada canal de instrumento toca. Imutável depois de entregue ao motor.
struct MidiPlan
{
    std::array<std::vector<SequenceEvent>, maxInstruments> channels;
    std::array<std::uint16_t, maxInstruments> tracks {};   // faixas (bits) com clipes de notas no canal
};

std::shared_ptr<const MidiNotes> makeNotes (MidiNotes);   // ordena e limita aos valores válidos
Clip makeMidiClip (std::shared_ptr<const MidiNotes>, SamplePos start, SamplePos length);

// Eventos de um take/.mid -> notas. Nota sem fim vai até a próxima igual (ou 100 ms).
MidiNotes notesFromEvents (const std::vector<TakeEvent>&, int sampleRate);
// .mid de outro programa: segue os tempos dele no andamento do projeto. false = ilegível ou sem notas.
bool readMidiAsNotes (const juce::File&, double projectBpm, int sampleRate, MidiNotes&);
SamplePos notesEnd (const MidiNotes&);
// Take gravado com instrumento MIDI: o .mid fica ao lado do WAV, alinhado amostra a amostra.
juce::File notesFileFor (const Clip&, const juce::File& audioDir);   // File() = não tem
// O clipe de áudio vira o de notas do mesmo trecho. false (clipe intacto) = sem .mid ou sem notas.
bool audioClipToNotes (Clip&, const juce::File& audioDir, int sampleRate);

// Troca as notas (e os controles) do clipe; false se nada mudou ou o clipe não é de notas.
bool setClipNotes (Project&, const juce::String& clipId, MidiNotes);
// Leva o começo das notas do trecho audível para a grade (`division` por tempo: 1 = semínima, 4 = 1/16, 3 = tercina
// de colcheia). strength 0..1 = quanto anda até a grade. `only` vazio = todas (índices em notes).
bool quantizeClip (Project&, const juce::String& clipId, double division, float strength, const std::vector<int>& only = {});
SamplePos snapToGrid (SamplePos, double division, double bpm, int sampleRate);

// Mensagens da faixa em ordem (no mesmo instante: fim de nota, controles, começo de nota). Clipe aparado: só as notas
// que começam dentro dele, cortadas no fim; os controles de antes entram no começo.
std::vector<SequenceEvent> trackSequence (const Track&, int trackIndex);
std::shared_ptr<const MidiPlan> makeMidiPlan (const Project&);
bool hasMidiClips (const Project&);
bool hasMidiClips (const Track&);

} // namespace bb::tl
