#pragma once

#include <juce_core/juce_core.h>

#include "timeline/Project.h"

#include <array>
#include <optional>

namespace bb
{

// Modelo da casca do Studio: modos do trilho, atalhos e formatação do transporte. Só juce_core.
enum class Mode { tocar, instrumentos, gravar, looper, praticar };

constexpr std::array<Mode, 5> allModes { Mode::tocar, Mode::instrumentos, Mode::gravar, Mode::looper, Mode::praticar };

juce::String modeId (Mode);
juce::String modeLabel (Mode);
bool modeIsAvailable (Mode);                         // todos os modos
Mode modeFromId (const juce::String&);               // indisponível ou desconhecido -> instrumentos

// Ctrl (sem Shift/Alt) + '1'..'5'. Ignora teclas com o bit 0x10000 (F-keys/setas do JUCE).
std::optional<Mode> modeForShortcut (int keyCode, bool ctrl, bool shift, bool alt);

juce::String formatClock (double seconds);           // "mm:ss.d"
juce::String formatBarBeat (double seconds, double bpm, int beatsPerBar);   // "compasso.tempo", 1-based

// Entrada MIDI de uma faixa de instrumento: "Sem MIDI", "Teclado do PC" ou o nome do dispositivo.
juce::String midiInputCaption (const tl::Source&);

// Origem da faixa. inputNames = nomes dos canais de entrada do dispositivo pelo índice do canal ("" = inativo).
// "Entrada 1+2 · In 1 / In 2", "EDRUM · SSD5" (instrumento: entrada MIDI · plugin; "Sem MIDI", "Teclado do PC",
// "sem instrumento"), "chrome.exe", "Sem origem"; canal inativo ou que não existe: "Entrada 3 · indisponível".
juce::String sourceCaption (const tl::Source&, const juce::StringArray& inputNames, const juce::String& pluginName);
// false = canal fora de inputNames/inativo, programa sem captura ativa ou instrumento sem plugin carregado ou com
// o dispositivo MIDI fechado (midiOpen; "pc" e vazio não dependem dele) (botão de origem em vermelho).
bool sourceAvailable (const tl::Source&, const juce::StringArray& inputNames, bool appCapturing, bool hasPlugin,
                      bool midiOpen = true);


// Tela Instrumentos. Entrada do instrumento: "Teclado do PC", nome do dispositivo MIDI ("Sem MIDI" se vazio), "Entrada 1+2 · In 1 / In 2",
// "chrome.exe", "Sem entrada".
juce::String inputCaption (const tl::InstrumentInput&, const juce::StringArray& inputNames);
// Nome livre para um instrumento novo: "Teclado", "Teclado 2", "Teclado 3"... (sem diferenciar maiúsculas).
juce::String uniqueInstrumentName (const tl::Project&, const juce::String& wanted);
// Nomes das faixas que usam o instrumento (as sem nome aparecem como "Faixa N") e o texto da confirmação de remover.
juce::StringArray instrumentUsers (const tl::Project&, const juce::String& instrumentId, const juce::StringArray& loopNames = {});   // faixas e loops
juce::String removeInstrumentMessage (const juce::String& name, const juce::StringArray& users);
juce::String instrumentCountText (int count);   // "Nenhum instrumento", "1 instrumento", "3 instrumentos"

// Nome do arquivo (sem extensão) de uma faixa gravada: troca \ / : * ? " < > | e controles por espaço, junta
// espaços, apara (também pontos no fim), nome reservado do Windows ganha "-faixa", vazio vira "faixa" e
// repetido (sem diferenciar maiúsculas) vira "nome-2", "nome-3"...
juce::String uniqueFileStem (const juce::String& trackName, const juce::StringArray& taken);

} // namespace bb
