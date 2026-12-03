#pragma once

#include "ui/PracticeCommon.h"

namespace bb
{

// Assistente "Extensão do teclado" (Rubato): faixa verde embaixo; aperte a tecla mais grave e depois a mais aguda
// (qualquer dispositivo MIDI, pela fila de monitor, ou o teclado do PC). Menos de uma oitava = tente de novo.
// Grava pratica.range.
class RangeWizard final : public juce::Component
{
public:
    explicit RangeWizard (const PracticeContext&);

    std::function<void()> onDone;   // fechou (gravou ou cancelou)

    void handleNote (int note);
    bool handleKeyPressed (const juce::KeyPress&);

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    juce::Rectangle<int> bar() const;
    void finish();

    PracticeContext ctx;
    int first = -1;
    juce::TextButton cancelButton { "Cancelar  Esc" };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (RangeWizard)
};

} // namespace bb
