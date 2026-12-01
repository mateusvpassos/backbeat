#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>

namespace bb
{

// Knob rotativo da família: arrastar na vertical muda o valor (Shift = fino), roda do mouse também, duplo clique
// volta ao padrão. Mostra o anel de valor, o valor e o rótulo.
class Knob final : public juce::Component, public juce::SettableTooltipClient, private juce::Timer
{
public:
    Knob();
    ~Knob() override;

    void setLabel (const juce::String&);
    // Faixa de valores (com skew, se quiser) e o padrão do duplo clique.
    void setRange (juce::NormalisableRange<double>, double defaultValue);
    void setFormatter (std::function<juce::String (double)> f) { formatter = std::move (f); repaint(); }
    void setActive (bool);                       // desligado: cinza, sem mouse

    double getValue() const noexcept { return value; }
    double getNormalized() const noexcept { return range.convertTo0to1 (value); }
    void setValue (double v, bool notify = false);
    void setNormalized (double p, bool notify = false);   // CC do teclado MIDI
    bool isDragging() const noexcept { return dragging; }
    bool isActive() const noexcept { return active; }

    std::function<void (double)> onValueChange;  // a cada mudança (arrastar, roda, duplo clique, CC com notify)
    std::function<void()> onDragEnd;             // soltou, rodou a roda ou voltou ao padrão: hora de gravar

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

private:
    void changeTo (double normalized);
    void timerCallback() override;   // fim de um gesto da roda: onDragEnd uma vez

    juce::String label;
    juce::NormalisableRange<double> range { 0.0, 1.0 };
    double value = 0.0, defaultValue = 0.0;
    std::function<juce::String (double)> formatter;
    bool active = true, dragging = false;
    double dragStart = 0.0;
    int dragStartY = 0;
    bool wheelPending = false;
};

} // namespace bb
