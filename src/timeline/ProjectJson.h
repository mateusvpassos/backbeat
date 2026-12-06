#pragma once

#include "timeline/Project.h"

namespace bb::tl
{

juce::var toVar (const Project&);
// versao fora de 1..4 -> erro. v1–v3: cada faixa com origem vira instrumento do projeto (faixas de origem idêntica
// compartilham; ouvir vai para o instrumento e o volume é copiado, a faixa mantém o dela); v1/v2: a faixa Bateria usa `legacy` (ouvir ligado).
bool fromVar (const juce::var&, Project&, juce::String& error, const LegacyDrumSettings& legacy = {});
bool saveProject (const Project&, const juce::File& projectJson, juce::String& error);   // .tmp + rename
bool loadProject (const juce::File& projectJson, Project&, juce::String& error,         // marca Clip::missing
                  const LegacyDrumSettings& legacy = {});

} // namespace bb::tl
