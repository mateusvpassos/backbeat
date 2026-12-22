#pragma once

#include "timeline/Project.h"

#include <optional>

namespace bb
{

// Rolagem horizontal da timeline (contas puras, testadas em ShellModelTests).

// Novo começo da vista para o cursor aparecer; nullopt = já está visível. visible = amostras na largura da
// vista; endMargin = folga antes da borda direita. O cursor fica a 5% da esquerda (no início, a vista vai a 0).
inline std::optional<tl::SamplePos> viewStartToShow (tl::SamplePos cursor, tl::SamplePos viewStart,
                                                     tl::SamplePos visible, tl::SamplePos endMargin)
{
    if (cursor >= viewStart && cursor <= viewStart + visible - endMargin)
        return std::nullopt;
    return juce::jmax ((tl::SamplePos) 0, cursor - visible / 20);
}

// A roda sem Shift rola as faixas; na régua, ou quando todas as faixas cabem na tela, rola no tempo.
inline bool plainWheelScrollsTime (bool overRuler, int tracksHeight, int lanesHeight)
{
    return overRuler || tracksHeight <= lanesHeight;
}

} // namespace bb
