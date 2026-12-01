#include "ui/OnScreenKeyboard.h"

#include "ui/PlayModel.h"
#include "ui/Theme.h"

namespace bb
{

OnScreenKeyboard::OnScreenKeyboard()
{
    setWantsKeyboardFocus (false);
}

void OnScreenKeyboard::setRange (int f, int l)
{
    if (f == first && l == last)
        return;
    releaseAll();
    first = f;
    last = l;
    repaint();
}

void OnScreenKeyboard::setLit (int note, bool on)
{
    if (! juce::isPositiveAndBelow (note, 128) || lit[(size_t) note] == on)
        return;
    lit[(size_t) note] = on;
    repaint();
}

void OnScreenKeyboard::releaseAll()
{
    if (mouseNote >= 0)
    {
        const int n = mouseNote;
        mouseNote = -1;
        setLit (n, false);
        if (onNote)
            onNote (n, false);
    }
}

int OnScreenKeyboard::whiteCount() const
{
    int n = 0;
    for (int note = first; note <= last; ++note)
        if (! isBlack (note))
            ++n;
    return juce::jmax (1, n);
}

juce::Rectangle<float> OnScreenKeyboard::keyBounds (int note) const
{
    const auto area = getLocalBounds().toFloat();
    const float w = area.getWidth() / (float) whiteCount();
    int whites = 0;   // brancas antes de `note`
    for (int n = first; n < note; ++n)
        if (! isBlack (n))
            ++whites;
    if (! isBlack (note))
        return { area.getX() + (float) whites * w, area.getY(), w, area.getHeight() };
    // preta: centrada na divisa entre a branca anterior e a seguinte
    const float bw = w * 0.62f;
    return { area.getX() + (float) whites * w - bw * 0.5f, area.getY(), bw, area.getHeight() * 0.6f };
}

int OnScreenKeyboard::noteAt (juce::Point<float> p) const
{
    for (int note = first; note <= last; ++note)   // pretas primeiro (ficam por cima)
        if (isBlack (note) && keyBounds (note).contains (p))
            return note;
    for (int note = first; note <= last; ++note)
        if (! isBlack (note) && keyBounds (note).contains (p))
            return note;
    return -1;
}

void OnScreenKeyboard::pressNote (int note)
{
    if (note == mouseNote)
        return;
    releaseAll();
    if (note < 0)
        return;
    mouseNote = note;
    setLit (note, true);
    if (onNote)
        onNote (note, true);
}

void OnScreenKeyboard::mouseDown (const juce::MouseEvent& e) { pressNote (noteAt (e.position)); }
void OnScreenKeyboard::mouseDrag (const juce::MouseEvent& e) { pressNote (noteAt (e.position)); }
void OnScreenKeyboard::mouseUp (const juce::MouseEvent&) { releaseAll(); }

void OnScreenKeyboard::paint (juce::Graphics& g)
{
    using namespace theme;
    const auto whiteColour = juce::Colour (0xffd9dce8);

    for (int note = first; note <= last; ++note)
    {
        if (isBlack (note))
            continue;
        const auto r = keyBounds (note);
        const auto key = r.reduced (0.5f, 0.0f).withTrimmedBottom (0.5f);
        juce::Path p;
        p.addRoundedRectangle (key.getX(), key.getY(), key.getWidth(), key.getHeight(), 3.0f, 3.0f, false, false, true, true);
        g.setColour (lit[(size_t) note] ? accent : whiteColour);
        g.fillPath (p);
        if (note % 12 == 0)
        {
            g.setColour (lit[(size_t) note] ? juce::Colour (0xff071a3d) : juce::Colour (0xff6c7188));
            g.setFont (font (10.5f, Weight::medium));
            g.drawText (play::noteName (note), key.withTop (key.getBottom() - 16.0f).toNearestInt(), juce::Justification::centred);
        }
    }

    for (int note = first; note <= last; ++note)
    {
        if (! isBlack (note))
            continue;
        const auto key = keyBounds (note).withTrimmedBottom (0.5f);
        juce::Path p;
        p.addRoundedRectangle (key.getX(), key.getY(), key.getWidth(), key.getHeight(), 2.5f, 2.5f, false, false, true, true);
        g.setColour (lit[(size_t) note] ? accent.brighter (0.15f) : juce::Colour (0xff0d0e13));
        g.fillPath (p);
        g.setColour (border2);
        g.strokePath (p, juce::PathStrokeType (1.0f));
    }
}

} // namespace bb
