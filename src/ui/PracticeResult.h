#pragma once

#include "practice/Judge.h"
#include "ui/PracticeCommon.h"

namespace bb
{

// Resultado da partida (showResult do Rubato): estrelas, placar, selo (recorde, combo perfeito, treino, falhou),
// contagens, precisão, maior combo, histograma adiantado/atrasado e dica de calibrar. Enter = de novo, Esc = volta.
class PracticeResult final : public juce::Component
{
public:
    struct Info
    {
        practice::Game::Summary summary;
        juce::String songLine;   // "Música · Teclado · Fácil"
        bool newRecord = false;
    };

    PracticeResult();
    void show (Info);

    std::function<void()> onAgain, onLibrary;

    static juce::String badgeText (const Info&);
    static juce::String hintText (const practice::Game::Summary&);

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    juce::Rectangle<int> card() const;

    Info info;
    juce::TextButton libraryButton { "Biblioteca  Esc" }, againButton { "Tocar de novo  Enter" };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PracticeResult)
};

} // namespace bb
