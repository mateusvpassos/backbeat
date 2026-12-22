#include "ui/TransportBar.h"

#include "ui/BeatIndicator.h"
#include "ui/Icons.h"
#include "ui/LevelMeter.h"
#include "ui/ShellModel.h"
#include "ui/Theme.h"

#include <cmath>

namespace bb
{
namespace
{
    constexpr int pad = 16;
    constexpr int btnSize = 40;
    constexpr int meterWidth = 140;
    constexpr int masterWidth = 100;
}

TransportBar::TransportBar (TransportControl& c)
    : control (c),
      beatIndicator (std::make_unique<BeatIndicator>()),
      meterL (std::make_unique<LevelMeter>()),
      meterR (std::make_unique<LevelMeter>())
{
    rewindButton.getProperties().set ("variant", "ghost");
    rewindButton.getProperties().set ("icon", "skip-back");
    rewindButton.setTooltip (L"Voltar ao início. Tocando: o 1º clique para, o 2º volta ao início.");
    rewindButton.onClick = [this] { control.stopTransport(); };

    playButton.getProperties().set ("icon", "play");
    playButton.setTooltip (L"Tocar / parar");
    playButton.onClick = [this] { control.togglePlay(); };

    recordButton.getProperties().set ("icon", "record");
    recordButton.getProperties().set ("onColour", (juce::int64) theme::danger.getARGB());
    recordButton.setTooltip (L"Gravar");
    recordButton.onClick = [this] { control.toggleRecord(); };

    loopButton.getProperties().set ("icon", "repeat");
    loopButton.getProperties().set ("onColour", (juce::int64) theme::accent.getARGB());
    loopButton.setTooltip (L"Loop: repete o trecho marcado na régua da timeline (vale a partir do próximo play)");
    loopButton.onClick = [this] { control.setLoopOn (! loopButton.getToggleState()); };

    clockLabel.setFont (theme::mono (22.0f));
    clockLabel.setColour (juce::Label::textColourId, theme::text);
    clockLabel.setJustificationType (juce::Justification::centredLeft);

    barLabel.setFont (theme::font (12.0f));
    barLabel.setColour (juce::Label::textColourId, theme::muted);
    barLabel.setJustificationType (juce::Justification::centredLeft);

    theme::lbl (bpmLabel, "BPM");

    bpmField.setSliderStyle (juce::Slider::LinearBar);
    bpmField.setRange (30.0, 300.0, 1.0);
    bpmField.setValue (120.0, juce::dontSendNotification);
    bpmField.setTextBoxIsEditable (true);
    bpmField.setDoubleClickReturnValue (true, 120.0);
    bpmField.setScrollWheelEnabled (true);
    bpmField.setWantsKeyboardFocus (true);
    bpmField.setColour (juce::Slider::backgroundColourId, theme::field);
    bpmField.setColour (juce::Slider::trackColourId, theme::accentSoft());
    bpmField.setColour (juce::Slider::textBoxTextColourId, theme::text);
    bpmField.setTooltip (L"Andamento: arraste, clique duas vezes para digitar ou role com o campo focado (30 a 300)");
    bpmField.onValueChange = [this] { control.setBpm (bpmField.getValue()); };

    signatureLabel.setFont (theme::mono (13.0f));
    signatureLabel.setColour (juce::Label::textColourId, theme::text);
    signatureLabel.setJustificationType (juce::Justification::centred);

    metronomeButton.setButtonText (L"Metrônomo");
    metronomeButton.setClickingTogglesState (true);
    metronomeButton.getProperties().set ("icon", "metronome");
    metronomeButton.getProperties().set ("onColour", (juce::int64) theme::accent.getARGB());
    metronomeButton.onClick = [this] { control.setMetronomeOn (metronomeButton.getToggleState()); };

    metronomeMenuButton.getProperties().set ("variant", "ghost");
    metronomeMenuButton.getProperties().set ("icon", "chevron-down");
    metronomeMenuButton.setTooltip (L"Ajustes do metrônomo: compasso, Tap e volume do clique");
    metronomeMenuButton.onClick = [this] { control.showMetronomeSettings (metronomeMenuButton); };

    theme::lbl (countInLabel, L"Contagem");
    countInCombo.addItem (L"Sem contagem", 1);
    countInCombo.addItem (L"1 compasso", 2);
    countInCombo.addItem (L"2 compassos", 3);
    countInCombo.setSelectedId (1, juce::dontSendNotification);
    countInCombo.onChange = [this] { control.setCountInBars (countInCombo.getSelectedId() - 1); };

    meterL->setBarColour (theme::ok);
    meterR->setBarColour (theme::ok);

    masterSlider.setSliderStyle (juce::Slider::LinearHorizontal);
    masterSlider.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
    masterSlider.setRange (-60.0, 24.0, 0.1);
    masterSlider.setSkewFactorFromMidPoint (-3.0);
    masterSlider.setValue (0.0, juce::dontSendNotification);
    masterSlider.setDoubleClickReturnValue (true, 0.0);
    masterSlider.setScrollWheelEnabled (false);
    masterSlider.setPopupDisplayEnabled (true, false, nullptr);
    masterSlider.setTextValueSuffix (" dB");
    masterSlider.textFromValueFunction = [] (double v)
    {
        return v <= -59.95 ? juce::String (L"-∞") : juce::String (v, 1);
    };
    masterSlider.setTooltip (L"Volume master: tudo o que você ouve (duplo clique: 0 dB). Som baixo no notebook? Passe de 0 dB: o limitador "
                             L"não deixa estourar. Borda vermelha no medidor: ele está segurando muito, abaixe um pouco. "
                             L"Não muda a gravação.");
    masterSlider.setWantsKeyboardFocus (false);
    masterSlider.onValueChange = [this]
    {
        control.setMasterGainDb (masterSlider.getValue(), ! masterSlider.isMouseButtonDown());   // duplo clique salva
    };
    masterSlider.onDragEnd = [this] { control.setMasterGainDb (masterSlider.getValue(), true); };

    for (juce::Component* comp : std::initializer_list<juce::Component*> {
             &rewindButton, &playButton, &recordButton, &loopButton, &clockLabel, &barLabel, &bpmLabel, &bpmField,
             &signatureLabel, &metronomeButton, &metronomeMenuButton, &countInLabel, &countInCombo, &masterSlider,
             beatIndicator.get(), meterL.get(), meterR.get() })
        addAndMakeVisible (*comp);

    refresh();
}

TransportBar::~TransportBar() = default;

void TransportBar::setMasterDb (double db)
{
    masterSlider.setValue (db, juce::dontSendNotification);
}

void TransportBar::refresh()
{
    const auto s = control.transportSnapshot();

    if (s.playing != lastPlaying)
    {
        lastPlaying = s.playing;
        playButton.getProperties().set ("icon", s.playing ? "stop" : "play");
        playButton.repaint();
    }
    recordButton.setToggleState (s.recording || s.countingIn, juce::dontSendNotification);

    loopButton.setToggleState (s.loopOn, juce::dontSendNotification);

    clockLabel.setText (formatClock (s.playheadSeconds), juce::dontSendNotification);
    barLabel.setText (juce::String (L"compasso ") + formatBarBeat (s.playheadSeconds, s.bpm, s.beatsPerBar),
                      juce::dontSendNotification);

    // Não briga com o usuário arrastando ou digitando.
    if (! bpmField.isMouseButtonDown() && ! bpmField.isCurrentlyModal()
        && std::abs (bpmField.getValue() - s.bpm) > 0.5)
        bpmField.setValue (s.bpm, juce::dontSendNotification);

    signatureLabel.setText (juce::String (s.beatsPerBar) + "/4", juce::dontSendNotification);
    metronomeButton.setToggleState (s.metronomeOn, juce::dontSendNotification);
    countInCombo.setSelectedId (juce::jlimit (0, 2, s.countInBars) + 1, juce::dontSendNotification);

    const int bpb = juce::jmax (1, s.beatsPerBar);
    const int inBar = (int) (((s.beat % bpb) + bpb) % bpb);
    beatIndicator->setState (bpb, inBar, s.countingIn, s.metronomeOn || s.countingIn);

    meterL->setPeak (s.peakL);
    meterL->setClipped (s.clipped || s.peakL >= 1.0f);
    meterR->setPeak (s.peakR);
    meterR->setClipped (s.clipped || s.peakR >= 1.0f);
}

void TransportBar::paint (juce::Graphics& g)
{
    g.fillAll (theme::panel);
    g.setColour (theme::border);
    g.fillRect (0, 0, getWidth(), 1);
    g.fillRect (separatorX, 20, 1, getHeight() - 40);
    icons::draw (g, "volume", masterIcon, theme::muted);
}

void TransportBar::resized()
{
    auto r = getLocalBounds().withTrimmedTop (1).reduced (pad, 0);
    const int cy = r.getCentreY();

    // Coloca o componente à esquerda do espaço restante, centrado na vertical, e avança.
    const auto place = [&] (juce::Component& c, int w, int h, int gapAfter)
    {
        c.setBounds (r.getX(), cy - h / 2, w, h);
        r.removeFromLeft (w + gapAfter);
    };

    // Janela estreita (barra < 1200px): medidores e volume mais curtos e sem o rótulo "Contagem".
    const bool narrow = getWidth() < 1200;
    const int meterW = narrow ? 70 : meterWidth, masterW = narrow ? 70 : masterWidth;
    auto meters = r.removeFromRight (meterW);
    meterL->setBounds (meters.getX(), cy - 11, meterW, 8);
    meterR->setBounds (meters.getX(), cy + 3, meterW, 8);
    r.removeFromRight (10);
    masterSlider.setBounds (r.removeFromRight (masterW).withSizeKeepingCentre (masterW, 20));
    r.removeFromRight (6);
    masterIcon = r.removeFromRight (16).withSizeKeepingCentre (16, 16).toFloat();   // alto-falante: volume master
    r.removeFromRight (pad);

    place (rewindButton, btnSize, btnSize, 6);
    place (playButton, btnSize, btnSize, 6);
    place (recordButton, btnSize, btnSize, 6);
    place (loopButton, btnSize, btnSize, 16);
    place (clockLabel, 96, 30, 4);
    place (barLabel, 90, 20, 10);
    separatorX = r.getX();
    r.removeFromLeft (16);
    place (bpmLabel, 32, 20, 4);
    place (bpmField, 56, 30, 6);
    place (signatureLabel, 34, 20, 14);
    place (metronomeButton, 116, 32, 2);
    place (metronomeMenuButton, 26, 32, 12);
    countInLabel.setVisible (! narrow);
    if (! narrow)
        place (countInLabel, 62, 20, 4);
    place (countInCombo, juce::jmax (0, juce::jmin (132, r.getWidth())), 30, 14);   // janela estreita: encolhe
    // Janela estreita (mínimo 1100px): sem espaço, o indicador de tempo some em vez de encolher ou sobrepor.
    beatIndicator->setVisible (r.getWidth() >= 80);
    place (*beatIndicator, juce::jmax (0, juce::jmin (120, r.getWidth())), 20, 0);
}

} // namespace bb
