#include "ui/PracticeWidgets.h"

namespace bb::practiceui
{

const juce::Colour starOn { 0xffffd166 };
const juce::Colour gold { 0xffffd166 };

float textWidth (const juce::String& text, float size, theme::Weight w)
{
    return juce::GlyphArrangement::getStringWidth (theme::font (size, w), text);
}

juce::String groupDigits (int v)
{
    auto s = juce::String (std::abs (v));
    for (int i = s.length() - 3; i > 0; i -= 3)
        s = s.substring (0, i) + "." + s.substring (i);
    return v < 0 ? "-" + s : s;
}

// Cinco estrelas alinhadas à direita de `row`; `fc` = estrelas brancas (combo perfeito).
void drawStars (juce::Graphics& g, juce::Rectangle<float> row, int on, float size, bool fc)
{
    const float gap = 2.0f;
    float x = row.getRight() - (5.0f * size + 4.0f * gap);
    for (int i = 0; i < 5; ++i, x += size + gap)
    {
        juce::Path p;
        p.addStar ({ x + size * 0.5f, row.getCentreY() + 0.5f }, 5, size * 0.21f, size * 0.52f, 0.0f);
        g.setColour (i < on ? (fc ? juce::Colours::white : starOn) : theme::border2);
        g.fillPath (p);
    }
}

// Cinco barras crescentes (nível 1..5).
void drawLevel (juce::Graphics& g, float x, float bottom, int level, juce::Colour colour)
{
    for (int i = 0; i < 5; ++i)
    {
        const float h = 4.0f + 2.0f * (float) i;
        g.setColour (i < level ? colour : theme::border2);
        g.fillRoundedRectangle (x + (float) i * 5.0f, bottom - h, 3.0f, h, 1.0f);
    }
}

float levelWidth() { return 23.0f; }

} // namespace bb::practiceui
