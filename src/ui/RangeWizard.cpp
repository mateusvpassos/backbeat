#include "ui/RangeWizard.h"

#include "practice/PracticePlay.h"
#include "ui/PlayModel.h"
#include "ui/PracticeWidgets.h"
#include "ui/Theme.h"

namespace bb
{

RangeWizard::RangeWizard (const PracticeContext& context) : ctx (context)
{
    setInterceptsMouseClicks (false, true);
    cancelButton.getProperties().set ("variant", "ghost");
    cancelButton.setWantsKeyboardFocus (false);
    cancelButton.onClick = [this] { finish(); };
    addAndMakeVisible (cancelButton);
}

void RangeWizard::finish()
{
    if (onDone)
        onDone();
}

void RangeWizard::handleNote (int note)
{
    if (first < 0)
    {
        first = note;
        repaint();
        return;
    }
    const auto range = practice::rangeFromNotes (first, note);
    if (! range)
    {
        ctx.setStatus (L"Precisa de pelo menos uma oitava — tente de novo", true);
    }
    else
    {
        auto prefs = practice::loadPrefs (ctx.settings);
        prefs.range = *range;
        practice::savePrefs (ctx.settings, prefs);
        ctx.settings.save();
        ctx.setStatus (L"Teclado: " + play::noteName (range->first) + L"–" + play::noteName (range->second) + " ("
                           + juce::String (range->second - range->first + 1) + " teclas)", false);
    }
    finish();
}

bool RangeWizard::handleKeyPressed (const juce::KeyPress& key)
{
    if (key == juce::KeyPress::escapeKey)
    {
        finish();
        return true;
    }
    const int code = key.getKeyCode();
    if (key.getModifiers().isCtrlDown() || key.getModifiers().isAltDown() || (code & 0x10000) != 0)
        return false;
    if (const int s = play::pcKeyToSemitone (key.getTextCharacter()); s >= 0)
    {
        handleNote (practice::pcKeysBase (practice::loadPrefs (ctx.settings).range.first, 0) + s);
        return true;
    }
    return true;   // enquanto o assistente está aberto, as outras teclas não agem na biblioteca
}

juce::Rectangle<int> RangeWizard::bar() const
{
    const int w = juce::jmin (620, getWidth() - 32);
    return { getWidth() / 2 - w / 2, getHeight() - 96, w, 48 };
}

void RangeWizard::resized()
{
    const auto b = bar();
    cancelButton.setBounds (b.getRight() - 128, b.getY() + 9, 118, 30);
}

void RangeWizard::paint (juce::Graphics& g)
{
    const auto b = bar().toFloat();
    g.setColour (juce::Colour (0xff1f2a17));
    g.fillRoundedRectangle (b, 12.0f);
    g.setColour (juce::Colour (0x809be15d));
    g.drawRoundedRectangle (b.reduced (0.5f), 12.0f, 1.0f);
    const juce::String text = first < 0 ? juce::String (L"Aperte a tecla mais grave do seu teclado (a primeira da esquerda)")
                                        : juce::String (L"Agora a tecla mais aguda (a última da direita)");
    g.setColour (theme::text);
    g.setFont (theme::font (13.5f));
    g.drawFittedText (text, (int) b.getX() + 16, (int) b.getY(), (int) b.getWidth() - 230, (int) b.getHeight(),
                      juce::Justification::centredLeft, 1);
    if (first >= 0)
    {
        g.setColour (juce::Colour (0xffbfe89a));
        g.setFont (theme::mono (13.0f));
        g.drawText (play::noteName (first) + L" – ?", (int) b.getRight() - 210, (int) b.getY(), 76, (int) b.getHeight(),
                    juce::Justification::centredRight);
    }
}

} // namespace bb
