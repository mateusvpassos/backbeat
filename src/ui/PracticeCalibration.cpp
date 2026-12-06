#include "ui/PracticeCalibration.h"

#include "practice/PracticePlay.h"
#include "ui/Icons.h"
#include "ui/PlayModel.h"
#include "ui/Theme.h"

namespace bb
{

namespace
{
constexpr int numClicks = 16, leadIn = 4;
constexpr double beatSec = 0.6;
double nowMs() { return juce::Time::getMillisecondCounterHiRes(); }
}

PracticeCalibration::PracticeCalibration (const PracticeContext& context) : ctx (context)
{
    startButton.getProperties().set ("variant", "primary");
    startButton.getProperties().set ("icon", "play");
    applyButton.getProperties().set ("icon", "check");
    closeButton.getProperties().set ("variant", "ghost");
    closeButton.getProperties().set ("icon", "x");
    closeButton.setTooltip ("Fechar (Esc)");
    for (auto* b : { &startButton, &applyButton, &closeButton })
    {
        b->setWantsKeyboardFocus (false);
        addAndMakeVisible (*b);
    }
    applyButton.setVisible (false);
    startButton.onClick = [this] { start(); };
    closeButton.onClick = [this] { close(); };
    applyButton.onClick = [this]
    {
        auto prefs = practice::loadPrefs (ctx.settings);
        prefs.offsetMs = offset;
        practice::savePrefs (ctx.settings, prefs);
        ctx.settings.save();
        ctx.setStatus (L"Ajuste de atraso: " + juce::String (offset) + " ms", false);
        if (onApplied)
            onApplied (offset);
        close();
    };

    const int current = practice::loadPrefs (ctx.settings).offsetMs;
    status = current != 0 ? L"Ajuste atual: " + juce::String (current) + " ms" : juce::String();
}

PracticeCalibration::~PracticeCalibration()
{
    stopTimer();
    stopEngine();
}

int PracticeCalibration::playerSlot() const
{
    const auto id = practice::loadPrefs (ctx.settings).playerTrack;
    const auto& tracks = ctx.editor.project().tracks;
    for (int i = 0; i < juce::jmin ((int) tracks.size(), tl::maxTracks); ++i)
        if (tracks[(size_t) i].id == id
            && tl::trackSource (ctx.editor.project(), tracks[(size_t) i]).kind == tl::SourceKind::instrument)
            return i;
    return -1;
}

int PracticeCalibration::playerChannel() const
{
    return tl::trackInstrumentIndex (ctx.editor.project(), playerSlot());
}

void PracticeCalibration::start()
{
    if (ctx.preview)
        return;
    const int slot = playerSlot();
    if (slot < 0)
    {
        status = L"Escolha a faixa do jogador na biblioteca: os toques chegam por ela.";
        repaint();
        return;
    }
    const auto& project = ctx.editor.project();
    const auto& t = project.tracks[(size_t) slot];
    if ((! tl::trackMonitor (project, t) && ! t.armed) || tl::trackPluginPath (project, t).isEmpty() || ! ctx.rack.isLoaded (playerChannel()))
    {
        status = L"A faixa do jogador precisa estar ouvindo e com instrumento.";
        repaint();
        return;
    }

    auto& pe = ctx.engine.getPractice();
    pe.setBandOn (false);
    pe.setHoldAt (-1);
    pe.setLoop (0, 0);
    pe.setPlayerChannel (playerChannel());
    // os 16 cliques são a "contagem" do motor: terminam no 0 da música
    pe.start (0.0, numClicks * beatSec, 1.0, numClicks);
    clicks.clear();
    for (int i = 0; i < numClicks; ++i)
        clicks.push_back (-numClicks * beatSec + i * beatSec);
    taps.clear();
    running = true;
    shownBeat = -1;
    status = L"Ouça…";
    applyButton.setVisible (false);
    startButton.setEnabled (false);
    startTimerHz (60);
    repaint();
}

void PracticeCalibration::stopEngine()
{
    if (const int c = playerChannel(); c >= 0 && ! ctx.preview)
        for (const auto& [code, note] : pcKeys)
            ctx.engine.pushTargetedNote (c, note, 0, false);
    pcKeys.clear();
    if (! running || ctx.preview)
        return;
    auto& pe = ctx.engine.getPractice();
    pe.stop();
    pe.setPlayerChannel (-1);
    running = false;
}

void PracticeCalibration::finish()
{
    stopTimer();
    stopEngine();
    startButton.setEnabled (true);
    const auto c = practice::calibrate (clicks, taps, leadIn);
    if (! c.ok)
    {
        status = L"Poucos toques no tempo — tente de novo";
        repaint();
        return;
    }
    measured = c.medianMs;
    const double out = ctx.outputLatencySec ? ctx.outputLatencySec() : 0.0;
    offset = practice::offsetFromMeasured (measured, out);
    status = L"Atraso medido: " + juce::String (measured) + L" ms (" + juce::String (c.taps) + L" toques, variação ±"
           + juce::String (c.spreadMs) + L" ms). Ajuste: " + juce::String (offset) + L" ms (sem a saída de "
           + juce::String (juce::roundToInt (out * 1000.0)) + " ms)";
    applyButton.setVisible (true);
    repaint();
}

void PracticeCalibration::close()
{
    stopTimer();
    stopEngine();
    if (onClose)
        onClose();
}

void PracticeCalibration::timerCallback()
{
    auto& pe = ctx.engine.getPractice();
    PracticeEngine::PlayerNote n;
    while (pe.popPlayerNote (n))
        if (n.on)
        {
            taps.push_back (n.sec);
            tapFlash = nowMs();
        }
    const double pos = pe.songPosition();
    int beat = -1;
    for (int i = 0; i < numClicks; ++i)
        if (clicks[(size_t) i] <= pos + 1e-6)
            beat = i;
    if (beat != shownBeat && beat >= 0)
    {
        shownBeat = beat;
        beatFlash = nowMs();
        status = beat < leadIn ? juce::String (leadIn - beat) + L"…" : juce::String (beat - leadIn + 1) + " / " + juce::String (numClicks - leadIn);
    }
    if (pos >= clicks.back() + 0.5)
        finish();
    repaint();
}

bool PracticeCalibration::handleKeyPressed (const juce::KeyPress& key)
{
    if (key == juce::KeyPress::escapeKey)
    {
        close();
        return true;
    }
    if (key == juce::KeyPress::returnKey)
    {
        if (! running)
            start();
        return true;
    }
    const int code = key.getKeyCode();
    if (key.getModifiers().isCtrlDown() || key.getModifiers().isAltDown() || (code & 0x10000) != 0)
        return true;   // modal: nada passa para trás
    if (pcKeys.count (code) != 0)
        return true;
    const auto c = key.getTextCharacter();
    int note = -1;
    if (key == juce::KeyPress::spaceKey)
        note = 60;
    else if (const int s = play::pcKeyToSemitone (c); s >= 0)
        note = 60 + s;
    else if (c >= '1' && c <= '8')
        note = practice::padLaneNotes[(size_t) (c - '1')];
    if (note >= 0 && running)
        if (const int player = playerChannel(); player >= 0)
        {
            ctx.engine.pushTargetedNote (player, note, 100, true);
            pcKeys[code] = note;
        }
    return true;
}

void PracticeCalibration::handleKeyStateChanged()
{
    for (auto it = pcKeys.begin(); it != pcKeys.end();)
    {
        if (! juce::KeyPress::isKeyCurrentlyDown (it->first))
        {
            if (const int player = playerChannel(); player >= 0)
                ctx.engine.pushTargetedNote (player, it->second, 0, false);
            it = pcKeys.erase (it);
        }
        else
        {
            ++it;
        }
    }
}

juce::Rectangle<int> PracticeCalibration::card() const
{
    return getLocalBounds().withSizeKeepingCentre (juce::jmin (520, getWidth() - 32), 340);
}

void PracticeCalibration::resized()
{
    const auto c = card();
    closeButton.setBounds (c.getRight() - 40, c.getY() + 8, 30, 30);
    auto foot = c.withTop (c.getBottom() - 56).reduced (14, 10);
    startButton.setBounds (foot.removeFromLeft (130));
    applyButton.setBounds (foot.removeFromRight (170));
}

void PracticeCalibration::paint (juce::Graphics& g)
{
    g.fillAll (juce::Colours::black.withAlpha (0.55f));
    const auto c = card();
    theme::drawPanel (g, c.toFloat());
    icons::draw (g, "metronome", { (float) c.getX() + 14.0f, (float) c.getY() + 15.0f, 16.0f, 16.0f }, theme::text);
    g.setColour (theme::text);
    g.setFont (theme::font (14.0f, theme::Weight::semibold));
    g.drawText ("Calibrar atraso", c.getX() + 38, c.getY() + 12, 250, 22, juce::Justification::centredLeft);
    g.setColour (theme::border);
    g.fillRect (c.getX() + 1, c.getY() + 46, c.getWidth() - 2, 1);
    g.fillRect (c.getX() + 1, c.getBottom() - 56, c.getWidth() - 2, 1);

    const double now = nowMs();
    const bool beat = now - beatFlash < 90.0, tap = now - tapFlash < 120.0;
    const juce::Rectangle<float> dot ((float) c.getCentreX() - 45.0f, (float) c.getY() + 64.0f, 90.0f, 90.0f);
    if (tap)
    {
        g.setColour (theme::accentSoft());
        g.fillEllipse (dot.expanded (8.0f));
    }
    const auto d = beat ? dot.expanded (4.0f) : dot;
    g.setColour (beat ? theme::accent : theme::surface);
    g.fillEllipse (d);
    g.setColour (beat ? theme::accent : theme::border2);
    g.drawEllipse (d.reduced (1.0f), 2.0f);

    g.setColour (theme::muted);
    g.setFont (theme::font (13.0f));
    g.drawFittedText (L"Toque qualquer tecla ou pad da sua faixa junto com o clique. São 16 cliques; os 4 primeiros só para pegar o ritmo.",
                      c.getX() + 24, (int) dot.getBottom() + 14, c.getWidth() - 48, 36, juce::Justification::centred, 2);
    g.setColour (theme::text);
    g.setFont (theme::mono (14.0f));
    g.drawFittedText (status, c.getX() + 24, (int) dot.getBottom() + 54, c.getWidth() - 48, 40, juce::Justification::centred, 2);
}

} // namespace bb
