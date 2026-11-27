#pragma once

#include "timeline/Project.h"

namespace bb::tl
{

juce::var toVar (const Project&);
bool fromVar (const juce::var&, Project&, juce::String& error);           // versao != 1 -> erro
bool saveProject (const Project&, const juce::File& projectJson, juce::String& error);   // .tmp + rename
bool loadProject (const juce::File& projectJson, Project&, juce::String& error);         // marca Clip::missing

} // namespace bb::tl
