#include "ui/PracticeResult.h"

#include "ui/PracticeWidgets.h"
#include "ui/Theme.h"

#include <cmath>

namespace bb
{

namespace
{
constexpr int cardW = 600, cardH = 512;

juce::String groupDigits (int v)
{
    auto s = juce::String (std::abs (v));
    for (int i = s.length() - 3; i > 0; i -= 3)
        s = s.substring (0, i) + "." + s.substring (i);
    return v < 0 ? "-" + s : s;
}
}

PracticeResult::PracticeResult()
{
    setInterceptsMouseClicks (true, true);
    libraryButton.getProperties().set ("variant", "ghost");
    libraryButton.getProperties().set ("icon", "chevron-left");
    againButton.getProperties().set ("variant", "primary");
    againButton.getProperties().set ("icon", "repeat");
    for (auto* b : { &libraryButton, &againButton })
    {
        b->setWantsKeyboardFocus (false);
        addAndMakeVisible (*b);
    }
    libraryButton.onClick = [this] { if (onLibrary) onLibrary(); };
    againButton.onClick = [this] { if (onAgain) onAgain(); };
}

void PracticeResult::show (Info i)
{
    info = std::move (i);
    repaint();
}

juce::String PracticeResult::badgeText (const Info& i)
{
    const auto& r = i.summary;
    if (r.failed)
        return L"A plateia vaiou — tente de novo";
    if (r.practice)
        return L"Treino (sem recorde)";
    if (r.fullCombo)
        return i.newRecord ? L"Combo perfeito · novo recorde!" : L"Combo perfeito!";
    return i.newRecord ? L"Novo recorde!" : juce::String();
}

juce::String PracticeResult::hintText (const practice::Game::Summary& r)
{
    const int mean = (int) std::lround (std::abs (r.meanErrorMs));
    if (r.errorsMs.size() >= 10 && std::abs (r.meanErrorMs) > 18)
        return L"Em média você tocou " + juce::String (mean) + L" ms " + (r.meanErrorMs > 0 ? L"atrasado" : L"adiantado")
             + L". Se for sempre assim, use Calibrar.";
    if (! r.errorsMs.empty())
        return L"Média: " + (r.meanErrorMs >= 0 ? juce::String ("+") : juce::String (L"−")) + juce::String (mean) + " ms";
    return {};
}

juce::Rectangle<int> PracticeResult::card() const
{
    return getLocalBounds().withSizeKeepingCentre (juce::jmin (cardW, getWidth() - 32), juce::jmin (cardH, getHeight() - 24));
}

void PracticeResult::resized()
{
    auto foot = card().removeFromBottom (56).reduced (14, 10);
    libraryButton.setBounds (foot.removeFromLeft (150));
    againButton.setBounds (foot.removeFromRight (200));
}

void PracticeResult::paint (juce::Graphics& g)
{
    g.fillAll (juce::Colours::black.withAlpha (0.55f));
    const auto c = card();
    theme::drawPanel (g, c.toFloat());
    const auto& r = info.summary;

    // topo: estrelas, placar, selo, música
    auto top = c.withHeight (172);
    float y = (float) top.getY() + 22.0f;
    {
        const float size = 30.0f, gap = 6.0f, w = 5 * size + 4 * gap;
        practiceui::drawStars (g, { (float) c.getCentreX() - w / 2, y, w, size }, r.stars, size, r.fullCombo);
        y += size + 6.0f;
    }
    g.setColour (theme::text);
    g.setFont (theme::mono (40.0f));
    g.drawText (groupDigits (r.score), c.getX(), (int) y, c.getWidth(), 46, juce::Justification::centred);
    y += 50.0f;
    const auto badge = badgeText (info);
    if (badge.isNotEmpty())
    {
        const auto col = r.failed ? theme::danger : practiceui::gold;
        const float bw = practiceui::textWidth (badge, 12.0f, theme::Weight::semibold) + 22.0f;
        juce::Rectangle<float> pill ((float) c.getCentreX() - bw / 2, y, bw, 22.0f);
        g.setColour (col.withAlpha (0.15f));
        g.fillRoundedRectangle (pill, 11.0f);
        g.setColour (col.withAlpha (0.45f));
        g.drawRoundedRectangle (pill.reduced (0.5f), 11.0f, 1.0f);
        g.setColour (col);
        g.setFont (theme::font (12.0f, theme::Weight::semibold));
        g.drawText (badge, pill, juce::Justification::centred);
    }
    y += 26.0f;
    g.setColour (theme::muted);
    g.setFont (theme::font (13.0f));
    g.drawText (info.songLine, c.getX() + 14, (int) y, c.getWidth() - 28, 20, juce::Justification::centred);
    g.setColour (theme::border);
    g.fillRect (c.getX() + 1, top.getBottom(), c.getWidth() - 2, 1);

    // grade de contagens
    const juce::String cells[8][2] {
        { juce::String (r.perfect), L"Perfeito" }, { juce::String (r.great), L"Ótimo" }, { juce::String (r.good), L"Bom" },
        { juce::String (r.miss), L"Errou" }, { juce::String (r.accuracy * 100.0, 1) + "%", L"Precisão" },
        { juce::String (r.maxCombo), L"Maior combo" }, { juce::String (r.wrong), L"Notas erradas" }, { juce::String (r.total), L"Notas" } };
    auto grid = juce::Rectangle<int> (c.getX() + 18, top.getBottom() + 14, c.getWidth() - 36, 2 * 52 + 8);
    const int cw = (grid.getWidth() - 3 * 8) / 4;
    for (int i = 0; i < 8; ++i)
    {
        const auto cell = juce::Rectangle<int> (grid.getX() + (i % 4) * (cw + 8), grid.getY() + (i / 4) * 60, cw, 52).toFloat();
        g.setColour (theme::panel2);
        g.fillRoundedRectangle (cell, 10.0f);
        g.setColour (theme::border);
        g.drawRoundedRectangle (cell.reduced (0.5f), 10.0f, 1.0f);
        g.setColour (theme::text);
        g.setFont (theme::mono (18.0f));
        g.drawText (cells[i][0], cell.reduced (11, 7).withHeight (22), juce::Justification::centredLeft);
        g.setColour (theme::muted);
        g.setFont (theme::font (11.0f));
        g.drawText (cells[i][1], cell.reduced (11, 7).withTrimmedTop (24), juce::Justification::centredLeft);
    }

    // tempo dos acertos
    auto timing = juce::Rectangle<int> (c.getX() + 18, grid.getBottom() + 14, c.getWidth() - 36, 120);
    g.setColour (theme::muted);
    g.setFont (theme::font (11.0f, theme::Weight::semibold).withExtraKerningFactor (0.06f));
    g.drawText (theme::upper (L"Tempo dos acertos"), timing.getX(), timing.getY(), 200, 16, juce::Justification::centredLeft);
    g.setFont (theme::font (11.5f));
    g.drawText (L"adiantado ← → atrasado", timing.getX(), timing.getY(), timing.getWidth(), 16, juce::Justification::centredRight);

    const auto hist = juce::Rectangle<float> ((float) timing.getX(), (float) timing.getY() + 22.0f, (float) timing.getWidth(), 70.0f);
    g.setColour (theme::field);
    g.fillRoundedRectangle (hist, 9.0f);
    g.setColour (theme::border);
    g.drawRoundedRectangle (hist.reduced (0.5f), 9.0f, 1.0f);
    {
        constexpr double lim = 140, step = 7;
        constexpr int n = 40;
        int bins[n] {};
        for (double e : r.errorsMs)
            ++bins[juce::jlimit (0, n - 1, (int) std::floor ((e + lim) / step))];
        int mx = 1;
        for (int v : bins)
            mx = juce::jmax (mx, v);
        const float bw = hist.getWidth() / (float) n, H = hist.getHeight();
        for (int i = 0; i < n; ++i)
        {
            if (bins[i] == 0)
                continue;
            const double ms = std::abs (-lim + (i + 0.5) * step);
            g.setColour (practiceui::judgeColour (ms <= 40 ? 0 : ms <= 80 ? 1 : 2));
            const float h = (float) bins[i] / (float) mx * (H - 12.0f);
            g.fillRect (hist.getX() + (float) i * bw + 1.0f, hist.getBottom() - 4.0f - h, bw - 2.0f, h);
        }
        g.setColour (juce::Colours::white.withAlpha (0.4f));
        g.fillRect (hist.getCentreX(), hist.getY() + 4.0f, 1.0f, H - 8.0f);
    }
    g.setColour (theme::muted);
    g.setFont (theme::font (12.0f));
    g.drawText (hintText (r), timing.getX(), (int) hist.getBottom() + 6, timing.getWidth(), 18, juce::Justification::centredLeft);

    // rodapé
    g.setColour (theme::border);
    g.fillRect (c.getX() + 1, c.getBottom() - 56, c.getWidth() - 2, 1);
}

} // namespace bb
