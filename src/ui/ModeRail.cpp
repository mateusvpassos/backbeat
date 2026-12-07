#include "ui/ModeRail.h"

#include "ui/Icons.h"
#include "ui/Theme.h"

namespace bb
{
namespace
{
    constexpr int buttonWidth = 60;
    constexpr int buttonHeight = 56;
    constexpr int gap = 4;
    constexpr float cornerRadius = 9.0f;

    const char* iconFor (Mode m)
    {
        switch (m)
        {
            case Mode::tocar:    return "piano";
            case Mode::instrumentos: return "sliders";
            case Mode::gravar:   return "record";
            case Mode::looper:   return "repeat";
            case Mode::praticar: return "target";
        }
        return "drum";
    }
}

class ModeRail::RailButton : public juce::Button
{
public:
    RailButton (const juce::String& iconName, const juce::String& label)
        : juce::Button (label), icon (iconName), text (label) {}

    bool active = false;

    void paintButton (juce::Graphics& g, bool hover, bool down) override
    {
        const auto r = getLocalBounds().toFloat();
        const bool enabled = isEnabled();

        juce::Colour fg = enabled ? theme::muted : theme::dim;
        if (active)
        {
            g.setColour (theme::accentSoft());
            g.fillRoundedRectangle (r, cornerRadius);
            g.setColour (theme::accentLine());
            g.drawRoundedRectangle (r.reduced (0.5f), cornerRadius, 1.0f);
            fg = theme::accentText;
        }
        else if (enabled && (hover || down))
        {
            g.setColour (theme::surfaceHover);
            g.fillRoundedRectangle (r, cornerRadius);
            fg = theme::text;
        }

        const bool hasLabel = text.isNotEmpty();
        const auto iconArea = juce::Rectangle<float> (20.0f, 20.0f)
                                  .withCentre ({ r.getCentreX(), hasLabel ? r.getY() + 20.0f : r.getCentreY() });
        icons::draw (g, icon, iconArea, fg);

        if (hasLabel)
        {
            g.setColour (fg);
            g.setFont (theme::font (10.5f, theme::Weight::medium));
            g.drawText (text, getLocalBounds().withTrimmedTop (34).withHeight (14), juce::Justification::centred, false);
        }
    }

private:
    juce::String icon, text;
};

ModeRail::ModeRail()
{
    for (auto m : allModes)
    {
        auto b = std::make_unique<RailButton> (iconFor (m), modeLabel (m));
        b->setClickingTogglesState (false);
        if (modeIsAvailable (m))
            b->onClick = [this, m] { if (onModeSelected) onModeSelected (m); };
        else
        {
            b->setEnabled (false);
            b->setTooltip (L"Em breve");
        }
        addAndMakeVisible (*b);
        modeButtons.push_back (std::move (b));
    }

    settingsButton = std::make_unique<RailButton> ("gear", juce::String());
    settingsButton->setTooltip (L"Configurações");
    settingsButton->onClick = [this] { if (onSettings) onSettings(); };
    addAndMakeVisible (*settingsButton);

    setActiveMode (active);
}

ModeRail::~ModeRail() = default;

void ModeRail::setActiveMode (Mode m)
{
    active = m;
    for (size_t i = 0; i < modeButtons.size(); ++i)
    {
        modeButtons[i]->active = (allModes[i] == m);
        modeButtons[i]->repaint();
    }
}

void ModeRail::paint (juce::Graphics& g)
{
    g.fillAll (theme::panel);
    g.setColour (theme::border);
    g.fillRect (getWidth() - 1, 0, 1, getHeight());
}

void ModeRail::resized()
{
    const int x = (getWidth() - 1 - buttonWidth) / 2;
    int y = 12;
    for (auto& b : modeButtons)
    {
        b->setBounds (x, y, buttonWidth, buttonHeight);
        y += buttonHeight + gap;
    }
    settingsButton->setBounds (x, getHeight() - 12 - 40, buttonWidth, 40);
}

} // namespace bb
