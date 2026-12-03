#pragma once

// Componentes da biblioteca do Praticar: controle segmentado, lista de músicas, mapa da música e cartão de
// dificuldade, mais os desenhos pequenos (estrelas, nível) que a biblioteca também usa.

#include "practice/Chart.h"
#include "ui/Icons.h"
#include "ui/Theme.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <memory>
#include <vector>

namespace bb::practiceui
{

extern const juce::Colour starOn, gold;

float textWidth (const juce::String& text, float size, theme::Weight w = theme::Weight::regular);
juce::String groupDigits (int v);   // 12345 -> "12.345" (placar)
// Cinco estrelas alinhadas à direita de `row`; `fc` = estrelas brancas (combo perfeito).
void drawStars (juce::Graphics& g, juce::Rectangle<float> row, int on, float size, bool fc = false);
// Cinco barras crescentes (nível 1..5), a partir de x, apoiadas em `bottom`.
void drawLevel (juce::Graphics& g, float x, float bottom, int level, juce::Colour colour);
float levelWidth();

// Controle segmentado (.seg): trilho escuro com o item ativo em azul suave.
class Seg final : public juce::Component
{
public:
    struct Item { juce::String label, icon; bool enabled = true; };

    explicit Seg (bool stretchToWidth = false) : stretch (stretchToWidth) { setWantsKeyboardFocus (false); }

    void setItems (std::vector<Item> i) { items = std::move (i); repaint(); }
    void setSelected (int i) { if (i != selected) { selected = i; repaint(); } }
    void setItemEnabled (int i, bool e)
    {
        if (juce::isPositiveAndBelow (i, (int) items.size()) && items[(size_t) i].enabled != e)
        {
            items[(size_t) i].enabled = e;
            repaint();
        }
    }
    int getSelected() const { return selected; }

    int preferredWidth() const
    {
        int w = 6;
        for (size_t i = 0; i < items.size(); ++i)
            w += itemWidth ((int) i);
        return w;
    }

    std::function<void (int)> onSelect;

    void paint (juce::Graphics& g) override
    {
        const auto r = getLocalBounds().toFloat().reduced (0.5f);
        g.setColour (theme::field);
        g.fillRoundedRectangle (r, theme::radius);
        g.setColour (theme::border2);
        g.drawRoundedRectangle (r, theme::radius, 1.0f);

        for (int i = 0; i < (int) items.size(); ++i)
        {
            const auto cell = cellBounds (i).toFloat();
            const auto& it = items[(size_t) i];
            const bool on = i == selected;
            if (on)
            {
                g.setColour (theme::accentSoft());
                g.fillRoundedRectangle (cell, 6.0f);
                g.setColour (theme::accentLine());
                g.drawRoundedRectangle (cell.reduced (0.5f), 6.0f, 1.0f);
            }
            else if (i == hover && it.enabled)
            {
                g.setColour (theme::surface);
                g.fillRoundedRectangle (cell, 6.0f);
            }
            const auto colour = (on ? theme::accentText : (i == hover ? theme::text : theme::muted))
                                    .withMultipliedAlpha (it.enabled ? 1.0f : 0.35f);
            auto content = cell;
            const float tw = textWidth (it.label, fontSize, theme::Weight::medium);
            const float total = tw + (it.icon.isNotEmpty() ? 20.0f : 0.0f);
            content = content.withSizeKeepingCentre (juce::jmin (total, cell.getWidth()), cell.getHeight());
            if (it.icon.isNotEmpty())
            {
                icons::draw (g, it.icon, content.removeFromLeft (14.0f).withSizeKeepingCentre (14.0f, 14.0f), colour);
                content.removeFromLeft (6.0f);
            }
            g.setColour (colour);
            g.setFont (theme::font (fontSize, theme::Weight::medium));
            g.drawText (it.label, content, juce::Justification::centredLeft, false);
        }
    }

    void mouseMove (const juce::MouseEvent& e) override { setHover (indexAt (e.x)); }
    void mouseExit (const juce::MouseEvent&) override { setHover (-1); }
    void mouseDown (const juce::MouseEvent& e) override
    {
        const int i = indexAt (e.x);
        if (i < 0 || ! items[(size_t) i].enabled || i == selected)
            return;
        selected = i;
        repaint();
        if (onSelect)
            onSelect (i);
    }

    float fontSize = 12.5f;

private:
    int itemWidth (int i) const
    {
        const auto& it = items[(size_t) i];
        return juce::roundToInt (textWidth (it.label, fontSize, theme::Weight::medium)) + (it.icon.isNotEmpty() ? 20 : 0) + 24;
    }

    juce::Rectangle<int> cellBounds (int index) const
    {
        const auto inner = getLocalBounds().reduced (3);
        int natural = 0;
        for (int i = 0; i < (int) items.size(); ++i)
            natural += itemWidth (i);
        const int extra = stretch ? juce::jmax (0, inner.getWidth() - natural) / juce::jmax (1, (int) items.size()) : 0;
        int x = inner.getX();
        for (int i = 0; i < index; ++i)
            x += itemWidth (i) + extra;
        return { x, inner.getY(), itemWidth (index) + extra, inner.getHeight() };
    }

    int indexAt (int x) const
    {
        for (int i = 0; i < (int) items.size(); ++i)
            if (cellBounds (i).getHorizontalRange().contains (x))
                return i;
        return -1;
    }

    void setHover (int i) { if (i != hover) { hover = i; repaint(); } }

    std::vector<Item> items;
    int selected = -1, hover = -1;
    bool stretch;
};

// Lista de músicas: cabeçalhos de grupo (Teclado, Pads, Importadas) e linhas com tile, título, estrelas e nível.
// Viewport com conteúdo próprio: as linhas têm alturas diferentes (o ListBox só aceita uma).
class SongList final : public juce::Viewport
{
public:
    struct Row { juce::String header; int song = -1; };

    SongList() : content (*this)
    {
        setViewedComponent (&content, false);
        setScrollBarsShown (true, false);
        setScrollBarThickness (8);
        setWantsKeyboardFocus (false);
        content.setWantsKeyboardFocus (false);
    }

    void setRows (std::vector<Row> r) { rows = std::move (r); layoutContent(); }
    const std::vector<Row>& getRows() const { return rows; }

    void setSelectedSong (int song)
    {
        if (song == selectedSong)
            return;
        selectedSong = song;
        content.repaint();
        revealSelected();
    }

    void resized() override
    {
        Viewport::resized();
        layoutContent();
        if (! revealed && getViewHeight() > 0)
        {
            revealed = true;
            revealSelected();
        }
    }

    std::function<void (juce::Graphics&, int song, int w, int h, bool selected)> paintSong;
    std::function<void (int song)> onChoose;

private:
    struct Content final : juce::Component
    {
        explicit Content (SongList& o) : owner (o) {}
        void paint (juce::Graphics& g) override { owner.paintContent (g); }
        void mouseDown (const juce::MouseEvent& e) override { owner.clickAt (e.y); }
        SongList& owner;
    };

    void revealSelected()
    {
        if (getViewHeight() <= 0)
            return;
        for (size_t i = 0; i < rows.size(); ++i)
            if (rows[i].song == selectedSong)
            {
                const int top = tops[i], bottom = top + heightOf (rows[i]);
                if (top < getViewPositionY())
                    setViewPosition (0, juce::jmax (0, top - 30));
                else if (bottom > getViewPositionY() + getViewHeight())
                    setViewPosition (0, bottom - getViewHeight() + 4);
            }
    }

    static int heightOf (const Row& r) { return r.song < 0 ? 30 : 54; }

    void layoutContent()
    {
        tops.clear();
        int y = 2;
        for (const auto& r : rows)
        {
            tops.push_back (y);
            y += heightOf (r);
        }
        content.setSize (juce::jmax (50, getWidth() - getScrollBarThickness()), y + 2);
        content.repaint();
    }

    void paintContent (juce::Graphics& g)
    {
        const auto clip = g.getClipBounds();
        const int w = content.getWidth();
        for (size_t i = 0; i < rows.size(); ++i)
        {
            const int h = heightOf (rows[i]);
            if (tops[i] + h < clip.getY() || tops[i] > clip.getBottom())
                continue;
            juce::Graphics::ScopedSaveState save (g);
            g.setOrigin (0, tops[i]);
            if (rows[i].song < 0)
            {
                g.setColour (theme::muted);
                g.setFont (theme::font (10.5f, theme::Weight::semibold).withExtraKerningFactor (0.06f));
                g.drawText (theme::upper (rows[i].header), 8, 0, w - 16, h - 4, juce::Justification::bottomLeft);
            }
            else if (paintSong)
                paintSong (g, rows[i].song, w, h, rows[i].song == selectedSong);
        }
    }

    void clickAt (int y)
    {
        for (size_t i = 0; i < rows.size(); ++i)
            if (rows[i].song >= 0 && y >= tops[i] && y < tops[i] + heightOf (rows[i]))
            {
                if (onChoose)
                    onChoose (rows[i].song);
                return;
            }
    }

    Content content;
    std::vector<Row> rows;
    std::vector<int> tops;
    int selectedSong = -1;
    bool revealed = false;
};

// Mapa da música: densidade de notas ao longo do tempo (douradas em dourado); clicar escolhe o compasso inicial.
class SongMap final : public juce::Component
{
public:
    SongMap() { setWantsKeyboardFocus (false); setMouseCursor (juce::MouseCursor::PointingHandCursor); }

    void set (std::shared_ptr<const practice::Chart> c, juce::Colour colour, double startFraction)
    {
        chart = std::move (c);
        tint = colour;
        start = startFraction;
        repaint();
    }

    std::function<void (double)> onPick;

    void paint (juce::Graphics& g) override
    {
        const auto r = getLocalBounds().toFloat();
        g.setColour (theme::field);
        g.fillRoundedRectangle (r, theme::radius);
        g.setColour (theme::border2);
        g.drawRoundedRectangle (r.reduced (0.5f), theme::radius, 1.0f);
        if (chart == nullptr || chart->lengthSec <= 0.0 || chart->notes.empty())
            return;

        const float w = r.getWidth() - 12.0f, h = r.getHeight();
        const int n = juce::jmax (1, (int) (w / 4.0f));
        std::vector<int> bins ((size_t) n, 0);
        std::vector<bool> golden ((size_t) n, false);
        for (const auto& note : chart->notes)
        {
            const int i = juce::jlimit (0, n - 1, (int) (note.t / chart->lengthSec * n));
            ++bins[(size_t) i];
            if (note.gold)
                golden[(size_t) i] = true;
        }
        const int mx = std::max (1, *std::max_element (bins.begin(), bins.end()));
        for (int i = 0; i < n; ++i)
        {
            if (bins[(size_t) i] == 0)
                continue;
            const float bh = 6.0f + (float) bins[(size_t) i] / (float) mx * (h - 18.0f);
            g.setColour ((golden[(size_t) i] ? gold : tint).withAlpha (0.75f));
            g.fillRect (6.0f + (float) i * (w / (float) n) + 0.5f, h - 6.0f - bh, juce::jmax (1.0f, w / (float) n - 1.0f), bh);
        }
        if (start > 0.0)
        {
            const float x = 6.0f + (float) start * w;
            g.setColour (theme::bg.withAlpha (0.6f));
            g.fillRect (1.0f, 1.0f, x - 1.0f, h - 2.0f);
            g.setColour (juce::Colours::white);
            g.fillRect (x - 1.0f, 2.0f, 2.0f, h - 4.0f);
        }
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (onPick)
            onPick (juce::jlimit (0.0, 1.0, (e.x - 6.0) / juce::jmax (1.0, getWidth() - 12.0)));
    }
    void mouseDoubleClick (const juce::MouseEvent&) override
    {
        if (onPick)
            onPick (0.0);
    }

private:
    std::shared_ptr<const practice::Chart> chart;
    juce::Colour tint { theme::accent };
    double start = 0.0;
};

// Cartão de dificuldade: nome, estrelas, descrição, notas e melhor placar.
class DiffCard final : public juce::Component, public juce::SettableTooltipClient
{
public:
    DiffCard() { setWantsKeyboardFocus (false); setMouseCursor (juce::MouseCursor::PointingHandCursor); }

    struct Data
    {
        juce::String name, desc, notes, best;
        int stars = 0;
        bool fc = false, selected = false;
        juce::Colour tint { theme::accent };
    };

    void set (Data d) { data = std::move (d); repaint(); }
    std::function<void()> onClick;

    void paint (juce::Graphics& g) override
    {
        const auto r = getLocalBounds().toFloat().reduced (0.5f);
        g.setColour (data.selected ? data.tint.withAlpha (0.12f) : theme::panel2);
        g.fillRoundedRectangle (r, 10.0f);
        g.setColour (data.selected ? data.tint.withAlpha (0.7f) : (isMouseOver() ? juce::Colour (0xff3e4358) : theme::border2));
        g.drawRoundedRectangle (r, 10.0f, 1.0f);

        auto in = getLocalBounds().reduced (12, 10);
        auto top = in.removeFromTop (18);
        g.setColour (theme::text);
        g.setFont (theme::font (13.5f, theme::Weight::semibold));
        g.drawText (data.name, top.removeFromLeft (top.getWidth() - 62), juce::Justification::centredLeft, false);
        drawStars (g, top.toFloat(), data.stars, 10.0f, data.fc);

        auto bottom = in.removeFromBottom (16);
        g.setColour (theme::muted);
        g.setFont (theme::font (11.0f));
        g.drawText (data.notes, bottom.removeFromLeft (bottom.getWidth() / 2), juce::Justification::centredLeft, false);
        g.setColour (data.best == juce::String (L"—") ? theme::dim : theme::text);
        g.setFont (theme::mono (11.5f));
        g.drawText (data.best, bottom, juce::Justification::centredRight, false);

        g.setColour (theme::muted);
        g.setFont (theme::font (11.5f));
        g.drawFittedText (data.desc, in.withTrimmedTop (4), juce::Justification::topLeft, 4, 0.95f);
    }

    void mouseDown (const juce::MouseEvent&) override { if (onClick) onClick(); }
    void mouseEnter (const juce::MouseEvent&) override { repaint(); }
    void mouseExit (const juce::MouseEvent&) override { repaint(); }

private:
    Data data;
};

} // namespace bb::practiceui
