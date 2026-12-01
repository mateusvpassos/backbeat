#include "ui/Knob.h"

#include "ui/Theme.h"

#include <cmath>

namespace bb
{

namespace
{
constexpr float sweepStart = -0.75f * juce::MathConstants<float>::pi;   // 7h30, a partir de 12h no sentido horário
constexpr float sweepEnd = 0.75f * juce::MathConstants<float>::pi;      // 4h30
constexpr float dragRangePx = 160.0f;                                   // altura do arrasto para varrer o curso todo
} // namespace

Knob::Knob()
{
    setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
    setWantsKeyboardFocus (false);
}

Knob::~Knob()
{
    stopTimer();
}

void Knob::timerCallback()
{
    stopTimer();
    if (wheelPending)
    {
        wheelPending = false;
        if (onDragEnd)
            onDragEnd();
    }
}

void Knob::setLabel (const juce::String& text)
{
    label = text;
    repaint();
}

void Knob::setRange (juce::NormalisableRange<double> r, double def)
{
    range = std::move (r);
    defaultValue = def;
    value = range.snapToLegalValue (juce::jlimit (range.start, range.end, value));
    repaint();
}

void Knob::setActive (bool a)
{
    if (active == a)
        return;
    active = a;
    setInterceptsMouseClicks (a, false);
    setMouseCursor (a ? juce::MouseCursor::UpDownResizeCursor : juce::MouseCursor::NormalCursor);
    repaint();
}

void Knob::setValue (double v, bool notify)
{
    v = range.snapToLegalValue (juce::jlimit (range.start, range.end, v));
    if (v == value)
        return;
    value = v;
    repaint();
    if (notify && onValueChange)
        onValueChange (value);
}

void Knob::setNormalized (double p, bool notify)
{
    setValue (range.convertFrom0to1 (juce::jlimit (0.0, 1.0, p)), notify);
}

void Knob::changeTo (double normalized)
{
    setNormalized (normalized, true);
}

void Knob::mouseDown (const juce::MouseEvent& e)
{
    dragging = true;
    dragStart = getNormalized();
    dragStartY = e.getPosition().y;
}

void Knob::mouseDrag (const juce::MouseEvent& e)
{
    if (! dragging)
        return;
    const float scale = e.mods.isShiftDown() ? 4.0f : 1.0f;   // Shift: 4x mais fino
    changeTo (dragStart + (double) (dragStartY - e.getPosition().y) / (double) (dragRangePx * scale));
}

void Knob::mouseUp (const juce::MouseEvent&)
{
    if (! dragging)
        return;
    dragging = false;
    if (onDragEnd)
        onDragEnd();
}

void Knob::mouseDoubleClick (const juce::MouseEvent&)
{
    setValue (defaultValue, true);
    if (onDragEnd)
        onDragEnd();
}

void Knob::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    if (w.deltaY == 0.0f)
        return;
    // proporcional ao giro (um clique da roda ~ 0,2): Shift = fino; grava uma vez, quando o gesto para
    const double scale = e.mods.isShiftDown() ? 0.025 : 0.1;
    changeTo (getNormalized() + (double) w.deltaY * scale * (w.isReversed ? -1.0 : 1.0));
    wheelPending = true;
    startTimer (300);
}

void Knob::paint (juce::Graphics& g)
{
    using namespace theme;
    const float alpha = active ? 1.0f : 0.4f;
    auto b = getLocalBounds().toFloat();

    auto labelArea = b.removeFromBottom (14.0f);
    auto valueArea = b.removeFromBottom (15.0f);
    b.removeFromBottom (2.0f);

    const float d = juce::jmin (b.getWidth() - 6.0f, b.getHeight(), 56.0f);
    const auto dial = juce::Rectangle<float> (d, d).withCentre (b.getCentre());
    const float cx = dial.getCentreX(), cy = dial.getCentreY(), r = d * 0.5f - 3.0f;

    // anel: trilho + valor
    juce::Path track;
    track.addCentredArc (cx, cy, r, r, 0.0f, sweepStart, sweepEnd, true);
    g.setColour (border2.withMultipliedAlpha (alpha));
    g.strokePath (track, juce::PathStrokeType (3.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    const float norm = (float) getNormalized();
    const float angle = sweepStart + (sweepEnd - sweepStart) * norm;
    if (norm > 0.001f)
    {
        juce::Path arc;
        arc.addCentredArc (cx, cy, r, r, 0.0f, sweepStart, angle, true);
        g.setColour ((active ? accent : dim).withMultipliedAlpha (active ? 1.0f : 0.8f));
        g.strokePath (arc, juce::PathStrokeType (3.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }

    // corpo + ponteiro
    const float body = r - 6.0f;
    g.setColour (surface.withMultipliedAlpha (alpha));
    g.fillEllipse (cx - body, cy - body, body * 2.0f, body * 2.0f);
    g.setColour (border2.withMultipliedAlpha (alpha));
    g.drawEllipse (cx - body + 0.5f, cy - body + 0.5f, body * 2.0f - 1.0f, body * 2.0f - 1.0f, 1.0f);
    g.setColour ((active ? text : muted).withMultipliedAlpha (alpha));
    g.drawLine (cx + std::sin (angle) * body * 0.3f, cy - std::cos (angle) * body * 0.3f,
                cx + std::sin (angle) * body * 0.82f, cy - std::cos (angle) * body * 0.82f, 2.0f);

    // valor e rótulo
    g.setFont (font (11.5f, Weight::medium));
    g.setColour ((active ? text : muted).withMultipliedAlpha (alpha));
    g.drawText (formatter ? formatter (value) : juce::String (value, 2), valueArea.toNearestInt(), juce::Justification::centred);
    g.setFont (font (10.5f, Weight::semibold).withExtraKerningFactor (0.06f));
    g.setColour (muted.withMultipliedAlpha (alpha));
    g.drawText (upper (label), labelArea.toNearestInt(), juce::Justification::centred);
}

} // namespace bb
