#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <functional>

namespace bb
{

// Teclado na tela: teclas brancas e pretas de `first` a `last` (MIDI). Clicar toca; arrastar passa de uma tecla
// para a outra (glissando). onNote entrega a nota da tecla (sem oitava/transposição: a tela Tocar aplica).
class OnScreenKeyboard final : public juce::Component
{
public:
    OnScreenKeyboard();

    void setRange (int first, int last);
    void setLit (int note, bool lit);          // notas do teclado do PC (a tela não tem como saber)
    void releaseAll();                         // solta o que o mouse segura

    std::function<void (int note, bool on)> onNote;

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;

private:
    static bool isBlack (int note) { const int n = note % 12; return n == 1 || n == 3 || n == 6 || n == 8 || n == 10; }
    int whiteCount() const;
    juce::Rectangle<float> keyBounds (int note) const;
    int noteAt (juce::Point<float>) const;
    void pressNote (int note);

    int first = 48, last = 72;
    std::array<bool, 128> lit {};
    int mouseNote = -1;
};

} // namespace bb
