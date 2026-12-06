#pragma once

#include "practice/Judge.h"
#include "practice/PracticeStore.h"
#include "practice/TempoMap.h"
#include "ui/PracticeCommon.h"
#include "ui/PracticeResult.h"

#include <map>
#include <memory>
#include <vector>

namespace bb
{

// Etapa Jogo da tela Praticar (porte do Game do Rubato, game.js): relógio = PracticeEngine (posição da música na
// thread de áudio), notas do jogador pela captura do slot da faixa dele (popPlayerNote), julgamento pelo
// practice::Game, desenho a 60 fps (Teclado: notas caindo sobre o teclado; Pads: pista em perspectiva com o bumbo
// como barra), faíscas, textos de julgamento, HUD, pausa com 3-2-1 e o resultado no fim.
class PracticeGameStage final : public PracticeStage, private juce::Timer
{
public:
    // --pratica-demo (só no --shot): sem motor, o jogo é simulado até `atSec` e congela; `result` = já no resultado.
    struct Demo { double atSec = -1; bool result = false; };

    PracticeGameStage (const PracticeContext&, const PracticeLaunch&, std::function<void()> back, Demo = {});
    ~PracticeGameStage() override;

    bool handleKeyPressed (const juce::KeyPress&) override;
    void handleKeyStateChanged() override;
    void handleController (int device, int cc, int value) override;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    enum class Phase { playing, paused, countdown, result };
    struct Spark { float x, y, vx, vy, life, r; juce::Colour c; };
    struct Pop { juce::String text; float x, y; juce::Colour c; bool big; double t0; };
    struct Flash { double t; juce::Colour c; bool bad; };
    class PauseOverlay;

    void timerCallback() override;
    void startPlay();
    void simulateDemo();
    void seedDemoFx();
    void pauseGame (const juce::String& warning = {});
    void resumeGame();
    void finish();
    void quit();
    void releaseEngine();

    int playerSlot() const;               // slot da faixa do jogador (-1 = sumiu)
    int playerChannel() const;            // provisório: canal de instrumento do motor da faixa do jogador (-1)
    juce::String trackProblem() const;    // por que a faixa do jogador não capta notas (vazio = tudo certo)
    double drawTime() const;              // instante desenhado na linha de acerto = o instante julgado (songNow - compensação)
    double compensationSec() const;       // (latência de saída + ajuste) em segundos da música
    void playerNote (int note, int velocity, bool on, int channel, double sec);
    void showHit (const practice::HitResult&, int velocity);
    void showMisses (const std::vector<practice::HitResult>&, int comboBefore);
    void activateRubato();
    void sendPcNote (int note, int velocity, bool on);

    // efeitos
    juce::Point<float> laneCentre (int lane) const;
    juce::Colour noteColour (const practice::ChartNote&) const;
    void spark (int lane, juce::Colour, int n);
    void pop (const juce::String& text, int lane, juce::Colour, bool big);
    void updateFx (float dt);

    // desenho
    void paintHud (juce::Graphics&, juce::Rectangle<int>);
    void paintKeys (juce::Graphics&, juce::Rectangle<float>);
    void paintPads (juce::Graphics&, juce::Rectangle<float>);
    void paintFx (juce::Graphics&);
    void paintBanner (juce::Graphics&);

    PracticeContext ctx;
    PracticeLaunch launch;
    std::function<void()> back;
    Demo demo;
    practice::Prefs prefs;
    practice::Chart chart;
    practice::TempoMap tempo;
    std::unique_ptr<practice::Game> game;
    std::vector<int> padCols;             // pistas de pads desenhadas como alvos (sem o bumbo)
    bool engineOwned = false, demoFxPending = false;

    Phase phase = Phase::playing;
    double fromSec = 0, loopEndSec = 0, leadSec = 0, beatSec = 0.5;
    double songNow = 0, lastPos = 0;
    double countdownStart = 0;
    juce::String warning, subtitle;

    std::vector<Spark> sparks;
    std::vector<Pop> pops;
    std::map<int, double> down;           // pista apertada -> quando (ms)
    std::map<int, Flash> flash;
    std::map<int, int> pcKeys;            // tecla do PC segurada -> nota enviada (-1 = nada)
    int pcOctave = 0;
    double lastFrameMs = 0;

    juce::Rectangle<int> hudArea, gameArea;
    juce::TextButton pauseButton;
    std::unique_ptr<PauseOverlay> pauseOverlay;
    PracticeResult result;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PracticeGameStage)
};

} // namespace bb
