#pragma once

#include "instruments/BuiltinEffects.h"

namespace bb
{

// Janela dos efeitos embutidos: um knob por ajuste; o compressor mostra quanto abaixa e o afinador, a nota.
juce::AudioProcessorEditor* createBuiltinEffectEditor (inst::BuiltinEffect&);

} // namespace bb
