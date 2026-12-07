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
    // Estado de um plugin do instrumento (index -1 = instrumento, 0.. = efeito); sem desfazer e sem aviso de mudança:
    // só vai para o próximo salvamento.
    bool setPluginState (const juce::String& instrumentId, int index, const juce::String& stateBase64);
    // Efeito ligado/desligado (bypass; sem desfazer, avisa: o rack segue o projeto).
    bool setEffectBypass (const juce::String& instrumentId, int index, bool bypass);
    // Perfil de mapeamento do instrumento (sem desfazer, avisa).
    bool setInstrumentProfile (const juce::String& instrumentId, const juce::String& profile);
    // Perfil renomeado: todo instrumento que usava `oldName` passa a usar `newName` (sem desfazer, avisa).
    bool renameInstrumentProfile (const juce::String& oldName, const juce::String& newName);
    // Entrada MIDI reencontrada pelo nome com outro identificador (sem desfazer e sem aviso, como o estado).
    bool setMidiInputId (const juce::String& instrumentId, const juce::String& identifier);
    // ADAPTADOR PROVISÓRIO (o rack ainda é por faixa; Task 3 troca): estado do plugin do instrumento da faixa.
    bool setTrackInstrumentState (const juce::String& trackId, const juce::String& stateBase64);
    bool undo();
    bool redo();
    bool canUndo() const { return history.canUndo(); }
    bool canRedo() const { return history.canRedo(); }

private:
    Project current;
    juce::UndoManager history;
};

} // namespace bb::tl
