#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <cstdint>
#include <memory>

namespace bb
{

class LevelMeter;
class BeatIndicator;

struct TransportSnapshot
{
    bool recording = false, playing = false, countingIn = false;
    double positionSeconds = 0.0;
    double playheadSeconds = 0.0;       // cursor da timeline (o relógio mostra este)
    bool loopOn = false;
    double bpm = 120.0;
    int beatsPerBar = 4;
    bool metronomeOn = false;
    int countInBars = 0;
    float peakL = 0.0f, peakR = 0.0f;   // já consumidos (take*Peak)
    bool clipped = false;               // takeMasterClip
    std::int64_t beat = 0;              // AudioEngine::getMetronomeBeat
};

// Ponte entre a barra e o motor: a barra só fala por aqui.
class TransportControl
{
public:
    virtual ~TransportControl() = default;
    virtual TransportSnapshot transportSnapshot() = 0;
    virtual void togglePlay() = 0;
    virtual void toggleRecord() = 0;
    virtual void stopTransport() = 0;
    virtual void setBpm (double) = 0;
    virtual void setMetronomeOn (bool) = 0;
    virtual void setCountInBars (int) = 0;
    virtual void setLoopOn (bool) = 0;
    virtual void showMetronomeSettings (juce::Component& anchor) = 0;   // compasso, Tap e volume do clique
    virtual void setMasterGainDb (double db, bool commit) = 0;   // commit = soltou o slider (salvar)
};

// Barra de transporte fixa (64px) no rodapé do Studio.
// Slider cuja roda só age com foco de teclado (evita mudar o andamento sem querer).
class FocusWheelSlider : public juce::Slider
{
public:
    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
    {
        if (hasKeyboardFocus (true))
            juce::Slider::mouseWheelMove (e, w);
    }
};

class TransportBar : public juce::Component
{
public:
    static constexpr int height = 64;

    explicit TransportBar (TransportControl&);
    ~TransportBar() override;

    void refresh();   // chamado pelo timer do MainComponent
    void setMasterDb (double db);   // valor inicial do volume master (sem avisar)

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    TransportControl& control;

    juce::TextButton rewindButton, playButton, recordButton, loopButton, metronomeButton, metronomeMenuButton;
    juce::Label clockLabel, barLabel, bpmLabel, signatureLabel, countInLabel;
    FocusWheelSlider bpmField;
    juce::Slider masterSlider;      // volume master, ao lado do medidor de saída
    bool lastPlaying = false;
    juce::ComboBox countInCombo;
    std::unique_ptr<BeatIndicator> beatIndicator;
    std::unique_ptr<LevelMeter> meterL, meterR;
    int separatorX = 0;
    juce::Rectangle<float> masterIcon;
};

} // namespace bb
