#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "looper/LooperSession.h"

#include <functional>
#include <vector>

namespace bb
{

// O que o cartão mostra num instante (a página monta a partir da sessão).
struct LoopCardView
{
    looper::LoopInfo info;
    int index = 0;
    juce::StringArray sourceIds, sourceNames;   // instrumentos com entrada (pela ordem do projeto)
    bool sourceMissing = false;                 // o loop aponta para um instrumento que sumiu
    bool countingIn = false;
    int countBeats = 0;
    double elapsed = 0.0;                       // segundos gravados (gravando/overdub)
    float phase = -1.0f;                        // cursor 0..1 na forma de onda; < 0 = escondido
    bool canChangeMult = false;                 // loop vazio e mestre definido
    bool canTrim = false;
    bool trimming = false, trimOwner = false;   // aparar em andamento; este cartão tem o rodapé e as alças
    looper::Pos master = 0, trimStart = 0, trimLength = 0;
    double sampleRate = 48000.0;
};

// Cartão de um loop: cabeçalho, forma de onda com cursor e estado, rodapé (ou o rodapé do aparar).
class LoopCard final : public juce::Component
{
public:
    LoopCard();

    void update (const LoopCardView&);
    void setPeaks (std::vector<float> minMaxPairs);   // pares (min, max) por coluna; vazio = sem forma de onda

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;

    std::function<void()> onPress, onTrim, onUndo, onClear, onRemove, onToTimeline, onMute, onTrimApply, onTrimCancel;
    std::function<void (const juce::String&)> onRename, onSource;
    std::function<void (int)> onMult;
    std::function<void (float)> onGain;
    std::function<void (looper::Pos start, looper::Pos length)> onSetTrim;

private:
    enum class Handle { none, start, end };
    juce::Rectangle<int> waveArea() const;
    float trimX (looper::Pos samples) const;
    Handle handleAt (juce::Point<int>) const;
    void layoutFooter (juce::Rectangle<int> footer);
    void syncControls (const LoopCardView&);
    static bool sameStructure (const LoopCardView&, const LoopCardView&);

    LoopCardView view;
    std::vector<float> peaks;
    juce::String sourceSignature;

    juce::Label nameLabel, trimInfo;
    juce::ComboBox sourceCombo, multCombo;
    juce::TextButton trimButton, undoButton, clearButton, removeButton;
    juce::TextButton recButton, muteButton, toTimelineButton, cancelButton, cutButton;
    juce::Slider gainSlider;
    juce::Rectangle<int> badgeRect;

    Handle dragging = Handle::none;
    bool blinkOn = true;   // fase do pisca do texto de gravação (a cada 400 ms)

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LoopCard)
};

} // namespace bb
