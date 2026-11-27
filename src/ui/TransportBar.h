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
    double bpm = 120.0;
    int beatsPerBar = 4;
    bool metronomeOn = false;
    int countInBars = 0;
    float peakL = 0.0f, peakR = 0.0f;   // já consumidos (take*Peak)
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
};

// Barra de transporte fixa (64px) no rodapé do Studio.
class TransportBar : public juce::Component
{
public:
    static constexpr int height = 64;

    explicit TransportBar (TransportControl&);
    ~TransportBar() override;

    void refresh();   // chamado pelo timer do MainComponent

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    TransportControl& control;

    juce::TextButton rewindButton, playButton, recordButton, metronomeButton;
    juce::Label clockLabel, barLabel, bpmLabel, signatureLabel, countInLabel;
    juce::Slider bpmField;
    juce::ComboBox countInCombo;
    std::unique_ptr<BeatIndicator> beatIndicator;
    std::unique_ptr<LevelMeter> meterL, meterR;
    int separatorX = 0;
};

} // namespace bb
