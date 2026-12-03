#pragma once

// Tipos compartilhados entre as etapas da tela Praticar (biblioteca, jogo, resultado).

#include "engine/AudioEngine.h"
#include "engine/InstrumentRack.h"
#include "practice/PracticeStore.h"
#include "timeline/ProjectEditor.h"
#include "util/Settings.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <utility>

namespace bb
{

// O que a tela Praticar usa do resto do app.
struct PracticeContext
{
    AudioEngine& engine;
    InstrumentRack& rack;
    tl::ProjectEditor& editor;
    Settings& settings;
    practice::PracticeStore& store;
    std::function<void()> createTrack;                                  // "Criar faixa de instrumento" (Sons Backbeat, ouvir ligado, um passo no desfazer)
    std::function<void (const juce::String&, bool isError)> setStatus;
    bool preview = false;                                               // --shot: sem áudio, MIDI nem plugins
};

// Tudo que a etapa Jogo precisa para começar uma partida (a biblioteca monta ao apertar Jogar).
struct PracticeLaunch
{
    practice::Song song;
    practice::Mode mode = practice::Mode::keys;
    practice::Difficulty diff = practice::Difficulty::easy;
    int part = -1;                          // parte da música que o jogador toca
    juce::String playerTrackId;             // faixa de instrumento do jogador
    std::pair<int, int> range { 48, 72 };   // extensão do teclado do jogador
    double speed = 1.0;                     // 0.5 | 0.75 | 0.9 | 1
    bool wait = false, canFail = false;
    int loopBars = 0;                       // 0 = sem repetir trecho
    int startBar = 0;                       // compasso inicial (0 = começo)
    bool bandOn = false;
    float bandGain = 0.7f;
    juce::String kit = "acustico";

    // Treino = velocidade < 1, esperar nota, repetir trecho ou compasso inicial > 0: sem recorde e sem Rubato.
    bool isPractice() const { return speed < 1.0 || wait || loopBars > 0 || startBar > 0; }
};

// Etapa que ocupa a tela no lugar da biblioteca (jogo, resultado). A Task 5 entrega a de verdade.
class PracticeStage : public juce::Component
{
public:
    virtual bool handleKeyPressed (const juce::KeyPress&) { return false; }
    virtual void refresh() {}
};

namespace practiceui
{
// Cor por tipo de música: teclado verde, pads laranja, MIDI importado ciano.
inline juce::Colour kindColour (const juce::String& kind)
{
    if (kind == "pads")
        return juce::Colour (0xffff8a4c);
    if (kind == "midi")
        return juce::Colour (0xff22c3e6);
    return juce::Colour (0xff9be15d);
}
}

} // namespace bb
