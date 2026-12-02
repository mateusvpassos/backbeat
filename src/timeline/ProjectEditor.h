#pragma once

#include "timeline/Project.h"

#include <juce_data_structures/juce_data_structures.h>

#include <functional>

namespace bb::tl
{

// Dono do Project. Cada edição guarda um instantâneo antes/depois no UndoManager.
class ProjectEditor : public juce::ChangeBroadcaster
{
public:
    const Project& project() const { return current; }
    void reset (Project);                                                   // limpa o histórico
    bool apply (const juce::String& actionName, std::function<bool (Project&)> edit);   // false = nada mudou
    bool setMeta (double bpm, int beatsPerBar);   // tempo/compasso: muda o projeto sem entrar no desfazer
    // Modelo do looper (sem desfazer e sem aviso: o LooperSession põe aqui antes de salvar).
    void setLooper (looper::LooperProject l) { current.looper = std::move (l); }
    // Estado do plugin da faixa (sem desfazer e sem aviso de mudança: só vai para o próximo salvamento).
    bool setInstrumentState (const juce::String& trackId, const juce::String& stateBase64);
    // Perfil de mapeamento da faixa (sem desfazer, avisa).
    bool setInstrumentProfile (const juce::String& trackId, const juce::String& profile);
    // Perfil renomeado: toda faixa que usava `oldName` passa a usar `newName` (sem desfazer, avisa).
    bool renameInstrumentProfile (const juce::String& oldName, const juce::String& newName);
    // Entrada MIDI reencontrada pelo nome com outro identificador (sem desfazer e sem aviso, como o estado).
    bool setMidiInputId (const juce::String& trackId, const juce::String& identifier);
    bool undo();
    bool redo();
    bool canUndo() const { return history.canUndo(); }
    bool canRedo() const { return history.canRedo(); }

private:
    Project current;
    juce::UndoManager history;
};

} // namespace bb::tl
