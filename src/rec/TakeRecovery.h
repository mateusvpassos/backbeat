#pragma once

#include "rec/Recorder.h"

namespace bb::takerecovery
{

// Gravação em andamento: a pasta do take leva um marcador (gravando.json: posição, faixas, andamento) e um diário
// das notas (gravando.notas), que saem só depois que o take entrou no projeto e o projeto foi salvo. Marcador
// presente ao abrir o projeto = o app caiu no meio: o take é recuperado. Thread de mensagens.

bool writeMarker (const juce::File& takeDir, const Recorder::Metadata&, tl::SamplePos timelineStart, double sampleRate);
juce::File midiLogFile (const juce::File& takeDir);
juce::String midiLogLine (const TimedMidi&);

// O take está no projeto salvo: apaga o marcador e o diário.
void clear (const juce::File& takeDir);

// Pastas audio/take-N com marcador, em ordem.
juce::Array<juce::File> findInterrupted (const juce::File& audioDir);

// Conserta os WAVs (cabeçalho), refaz os .mid e monta o take. false = marcador ilegível ou nenhum áudio.
bool rebuild (const juce::File& takeDir, Recorder::Take& take);

// Faz o cabeçalho cobrir todo o áudio que está no arquivo. Só mexe em WAV RIFF cujo chunk de dados é o último
// (o que o DiskWriter escreve); outro formato fica como está. false = não é um WAV legível.
bool repairWav (const juce::File& file);

} // namespace bb::takerecovery
