#pragma once

#include "ui/PracticeCommon.h"

#include <map>
#include <vector>

namespace bb
{

// Calibrar atraso (Rubato): 16 cliques a 600 ms pelo PracticeEngine (4 de entrada), o jogador toca junto na faixa
// dele; os toques chegam com a posição da música (relógio de áudio) e practice::calibrate dá a mediana. O ajuste
// gravado desconta a latência de saída (ela já entra no julgamento): −150..250 ms em pratica.offsetMs.
class PracticeCalibration final : public juce::Component, private juce::Timer
{
public:
    explicit PracticeCalibration (const PracticeContext&);
    ~PracticeCalibration() override;

    std::function<void()> onClose;
    std::function<void (int offsetMs)> onApplied;

    bool handleKeyPressed (const juce::KeyPress&);
    void handleKeyStateChanged();

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    void timerCallback() override;
    void start();
    void finish();
    void stopEngine();
    void close();
    int playerSlot() const;
    int playerChannel() const;   // provisório: canal de instrumento do motor da faixa do jogador (-1)
    juce::Rectangle<int> card() const;

    PracticeContext ctx;
    std::vector<double> clicks, taps;
    bool running = false;
    int shownBeat = -1, measured = 0, offset = 0;
    double beatFlash = 0, tapFlash = 0;
    juce::String status;
    std::map<int, int> pcKeys;   // tecla do PC -> nota enviada

    juce::TextButton startButton { L"Começar" }, applyButton { "Usar esse ajuste" }, closeButton;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PracticeCalibration)
};

} // namespace bb
