#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "ui/Theme.h"

#include <functional>

namespace bb
{

// Pan compacto: arrastar para os lados, duplo clique centraliza. Mostra C, E30 ou D30.
class PanControl final : public juce::Component, public juce::SettableTooltipClient
{
public:
    PanControl()
    {
        setTooltip (L"Pan: arraste para a esquerda ou a direita (duplo clique: centro)");
        setMouseCursor (juce::MouseCursor::LeftRightResizeCursor);
        setWantsKeyboardFocus (false);
    }

    std::function<void (float)> onPreview, onCommit;   // -1..1

    float getPan() const noexcept { return pan; }
    bool isDragging() const noexcept { return dragging; }
    void setPan (float p)
    {
        if (! dragging && p != pan)
        {
            pan = p;
            repaint();
        }
    }

    void paint (juce::Graphics& g) override
    {
        const auto r = getLocalBounds().toFloat().reduced (0.5f);
        g.setColour (theme::field);
        g.fillRoundedRectangle (r, 4.0f);
        const float cx = r.getCentreX(), x = cx + pan * r.getWidth() * 0.5f;
        g.setColour (theme::accent.withAlpha (0.35f));
        g.fillRect (juce::Rectangle<float>::leftTopRightBottom (juce::jmin (cx, x), r.getY() + 1, juce::jmax (cx, x), r.getBottom() - 1));
        g.setColour (theme::border2);
        g.drawRoundedRectangle (r, 4.0f, 1.0f);
        const int amount = juce::roundToInt (std::abs (pan) * 100.0f);
        g.setColour (amount == 0 ? theme::muted : theme::text);
        g.setFont (theme::font (10.5f, theme::Weight::medium));
        g.drawText (amount == 0 ? juce::String ("C") : (pan < 0 ? "E" : "D") + juce::String (amount), getLocalBounds(), juce::Justification::centred);
    }

    void mouseDown (const juce::MouseEvent&) override { start = pan; dragging = true; }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        float p = juce::jlimit (-1.0f, 1.0f, start + (float) e.getDistanceFromDragStartX() / 60.0f);
        if (std::abs (p) < 0.05f)
            p = 0.0f;   // gruda no centro
        change (std::round (p * 100.0f) / 100.0f);
    }
    void mouseUp (const juce::MouseEvent&) override
    {
        dragging = false;
        if (pan != start && onCommit)
            onCommit (pan);
    }
    void mouseDoubleClick (const juce::MouseEvent&) override
    {
        change (0.0f);
        if (onCommit)
            onCommit (0.0f);
        start = 0.0f;
    }

private:
    void change (float p)
    {
        if (p == pan)
            return;
        pan = p;
        repaint();
        if (onPreview)
            onPreview (pan);
    }

    float pan = 0.0f, start = 0.0f;
    bool dragging = false;
};

} // namespace bb
