#pragma once

#include "timeline/Project.h"

namespace bb::tl
{

juce::var toVar (const Project&);
// versao fora de 1..3 -> erro. v1/v2: a faixa Bateria vira instrumento com `legacy` (ouvir ligado).
bool fromVar (const juce::var&, Project&, juce::String& error, const LegacyDrumSettings& legacy = {});
bool saveProject (const Project&, const juce::File& projectJson, juce::String& error);   // .tmp + rename
bool loadProject (const juce::File& projectJson, Project&, juce::String& error,         // marca Clip::missing
                  const LegacyDrumSettings& legacy = {});

} // namespace bb::tl
