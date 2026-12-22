#include "ui/BuiltinEffectEditor.h"

#include "ui/Knob.h"
#include "ui/Theme.h"

#include <cmath>

namespace bb
{

namespace
{

constexpr int knobW = 104, knobH = 104, pad = 20, displayH = 40;

class EffectEditor final : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit EffectEditor (inst::BuiltinEffect& e)
        : juce::AudioProcessorEditor (e), effect (e), meter (dynamic_cast<inst::CompressorMeter*> (&e)),
          tuner (dynamic_cast<inst::PitchSource*> (&e))
    {
        setOpaque (true);
        const auto& params = effect.getParams();
        for (int i = 0; i < (int) params.size(); ++i)
        {
            const auto& p = params[(size_t) i];
            auto k = std::make_unique<Knob>();
            juce::NormalisableRange<double> range (p.min, p.max, p.choices.empty() ? 0.0 : 1.0);
            if (p.choices.empty() && p.mid > p.min && p.mid < p.max)
                range.setSkewForCentre (p.mid);
            k->setLabel (p.name);
            k->setRange (range, p.def);
            k->setFormatter ([p] (double v)
            {
                if (! p.choices.empty())
                    return juce::String (p.choices[(size_t) juce::jlimit (0, (int) p.choices.size() - 1, juce::roundToInt (v))]);
                return (p.decimals > 0 ? juce::String (v, p.decimals) : juce::String (juce::roundToInt (v))).replaceCharacter ('.', ',')
                     + juce::String (p.unit);
            });
            k->setValue (effect.getValue (i));
            k->onValueChange = [this, i] (double v)
            {
                effect.setValue (i, (float) v);
                refreshActive();
            };
            addAndMakeVisible (*k);
            knobs.push_back (std::move (k));
        }
        refreshActive();
        if (tuner != nullptr)
            setSize (340, 190);
        else
            setSize (2 * pad + knobW * (int) knobs.size(), 2 * pad + knobH + (meter != nullptr ? displayH : 0));
        timerCallback();   // já abre com o valor do momento
        startTimerHz (tuner != nullptr ? 12 : 30);
    }

    void resized() override
    {
        int x = pad;
        for (auto& k : knobs)
        {
            k->setBounds (x, pad, knobW, knobH);
            x += knobW;
        }
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (theme::panel);
        if (meter != nullptr)
            paintReduction (g);
        if (tuner != nullptr)
            paintTuner (g);
    }

private:
    void refreshActive()
    {
        // Delay preso ao andamento: o tempo livre não vale.
        const auto& params = effect.getParams();
        for (int i = 0; i < (int) params.size(); ++i)
            if (juce::String (params[(size_t) i].id) == "sincronia" && i + 1 < (int) knobs.size())
                knobs[(size_t) i + 1]->setActive (effect.getValue (i) < 0.5f);
    }

    void timerCallback() override
    {
        if (meter != nullptr)
        {
            reduction = juce::jmax (meter->takeReductionDb(), reduction - 1.0f);
            repaint (0, getHeight() - displayH - pad / 2, getWidth(), displayH + pad / 2);
        }
        if (tuner != nullptr)
        {
            const double hz = tuner->readPitch();
            if (hz > 0.0)
            {
                pitch = hz;
                quiet = 0;
            }
            else if (++quiet > 12)   // ~1 s: a nota fica na tela enquanto a corda morre
                pitch = 0.0;
            repaint();
        }
    }

    void paintReduction (juce::Graphics& g)
    {
        auto r = getLocalBounds().reduced (pad, 0).removeFromBottom (displayH);
        g.setFont (theme::font (12.0f));
        g.setColour (theme::muted);
        g.drawText (L"Abaixando", r.removeFromLeft (76), juce::Justification::centredLeft);
        g.drawText (juce::String (reduction, 1).replaceCharacter ('.', ',') + " dB", r.removeFromRight (64), juce::Justification::centredRight);
        const auto bar = r.toFloat().withSizeKeepingCentre ((float) r.getWidth(), 6.0f);
        g.setColour (theme::field);
        g.fillRoundedRectangle (bar, 3.0f);
        g.setColour (theme::warn);
        g.fillRoundedRectangle (bar.withWidth (bar.getWidth() * juce::jlimit (0.0f, 1.0f, reduction / 24.0f)), 3.0f);
    }

    void paintTuner (juce::Graphics& g)
    {
        auto r = getLocalBounds().reduced (pad);
        if (pitch <= 0.0)
        {
            g.setColour (theme::muted);
            g.setFont (theme::font (14.0f));
            g.drawText (L"Toque uma corda", r, juce::Justification::centred);
            return;
        }
        const double midi = 69.0 + 12.0 * std::log2 (pitch / 440.0);
        const int note = juce::roundToInt (midi);
        const double cents = (midi - note) * 100.0;
        const bool inTune = std::abs (cents) < 4.0;
        const auto colour = inTune ? theme::ok : theme::warn;

        g.setColour (inTune ? theme::ok : theme::text);
        g.setFont (theme::font (52.0f, theme::Weight::semibold));
        g.drawText (juce::MidiMessage::getMidiNoteName (note, true, true, 4), r.removeFromTop (64), juce::Justification::centred);
        g.setColour (theme::muted);
        g.setFont (theme::mono (12.0f));
        g.drawText ((inTune ? juce::String ("afinado") : cents < 0 ? juce::String ("baixo ") + juce::String (juce::roundToInt (cents))
                                                                   : juce::String ("alto +") + juce::String (juce::roundToInt (cents)))
                        + "   " + juce::String (pitch, 1).replaceCharacter ('.', ',') + " Hz",
                    r.removeFromTop (22), juce::Justification::centred);
        const auto bar = r.toFloat().withSizeKeepingCentre ((float) r.getWidth(), 6.0f);
        g.setColour (theme::field);
        g.fillRoundedRectangle (bar, 3.0f);
        g.setColour (theme::border2);
        g.fillRect (bar.getCentreX() - 1.0f, bar.getY() - 7.0f, 2.0f, 20.0f);
        g.setColour (colour);
        const float x = bar.getCentreX() + (float) (cents / 50.0) * bar.getWidth() * 0.5f;
        g.fillEllipse (x - 7.0f, bar.getCentreY() - 7.0f, 14.0f, 14.0f);
    }

    inst::BuiltinEffect& effect;
    inst::CompressorMeter* const meter;
    inst::PitchSource* const tuner;
    std::vector<std::unique_ptr<Knob>> knobs;
    float reduction = 0.0f;
    double pitch = 0.0;
    int quiet = 0;
};

} // namespace

juce::AudioProcessorEditor* createBuiltinEffectEditor (inst::BuiltinEffect& e) { return new EffectEditor (e); }

} // namespace bb
