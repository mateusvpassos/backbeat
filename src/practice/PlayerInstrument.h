#pragma once

#include <juce_core/juce_core.h>

#include "timeline/Project.h"

namespace bb::practice
{

// Instrumento do jogador no Praticar: um instrumento MIDI do projeto.
// Devolve o escolhido se existir e for MIDI; senão o primeiro MIDI; "" se não há nenhum (o jogo recusa).
juce::String resolvePlayerInstrument (const tl::Project&, const juce::String& chosenId);

// Por que o jogo não capta as notas do instrumento (vazio = pode jogar): não existe, não é MIDI, sem plugin ou
// ainda carregando. "Ouvir" desligado não impede (só o jogador deixa de ouvir o próprio som: ver playerHearHint).
juce::String playerInstrumentProblem (const tl::Project&, const juce::String& id, bool pluginLoaded);

// Dica gentil (não bloqueia): sem "ouvir" o jogador não escuta o próprio som. Vazio = nada a dizer.
juce::String playerHearHint (const tl::Project&, const juce::String& id);

} // namespace bb::practice
