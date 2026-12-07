#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

// Ícones da família (Lucide, 24x24, traço 2). Nomes: gear, plug, layers, save, zap, info, record,
// play, pause, stop, skip-back, chevron-left, speaker, drum, metronome, waves, sliders, folder, download, piano, repeat, target,
// plus, upload, more, scissors, undo, trash, x, arrow-right, eraser, volume-x, check, search, star, music, file, headphones, power, arrow-up, arrow-down.
namespace bb::icons
{
const juce::Drawable* get (const juce::String& name, juce::Colour colour);
void draw (juce::Graphics& g, const juce::String& name, juce::Rectangle<float> area, juce::Colour colour);
}
