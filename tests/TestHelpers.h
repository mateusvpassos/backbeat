#pragma once

// Helpers compartilhados pelos testes que rodam o AudioEngine sem hardware.

#include <juce_audio_devices/juce_audio_devices.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_audio_processors/juce_audio_processors.h>

#include <memory>
#include <vector>

namespace bb::testing
{

// Dispositivo de áudio que não toca nada: só informa taxa e buffer ao AudioEngine.
class FakeDevice final : public juce::AudioIODevice
{
public:
    FakeDevice (double sampleRate, int blockSize)
        : juce::AudioIODevice ("Falso", "Teste"), rate (sampleRate), block (blockSize) {}

    juce::StringArray getOutputChannelNames() override { return { "1", "2" }; }
    juce::StringArray getInputChannelNames() override { return {}; }
    juce::Array<double> getAvailableSampleRates() override { return { rate }; }
    juce::Array<int> getAvailableBufferSizes() override { return { block }; }
    int getDefaultBufferSize() override { return block; }
    juce::String open (const juce::BigInteger&, const juce::BigInteger&, double, int) override { return {}; }
    void close() override {}
    bool isOpen() override { return true; }
    void start (juce::AudioIODeviceCallback*) override {}
    void stop() override {}
    bool isPlaying() override { return true; }
    juce::String getLastError() override { return {}; }
    int getCurrentBufferSizeSamples() override { return block; }
    double getCurrentSampleRate() override { return rate; }
    int getCurrentBitDepth() override { return 32; }
    juce::BigInteger getActiveOutputChannels() const override { return 3; }
    juce::BigInteger getActiveInputChannels() const override { return 0; }
    int getOutputLatencyInSamples() override { return 0; }
    int getInputLatencyInSamples() override { return 0; }

private:
    const double rate;
    const int block;
};

// WAV 24 bits com valor constante em cada canal.
inline void writeConstantWav (const juce::File& file, int channels, int length, float left, float right, double sampleRate)
{
    juce::AudioBuffer<float> data (channels, length);
    for (int i = 0; i < length; ++i)
    {
        data.setSample (0, i, left);
        if (channels > 1)
            data.setSample (1, i, right);
    }
    file.deleteFile();
    juce::WavAudioFormat wav;
    std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::FileOutputStream> (file);
    auto w = wav.createWriterFor (stream, juce::AudioFormatWriterOptions()
                                              .withSampleRate (sampleRate)
                                              .withNumChannels (channels)
                                              .withBitsPerSample (24));
    w->writeFromAudioSampleBuffer (data, 0, length);
}

// Efeito falso: multiplica por `gain` e atrasa `latency` amostras de verdade (e informa essa latência).
class GainDelayEffect final : public juce::AudioPluginInstance
{
public:
    GainDelayEffect (float g, int latencySamples)
        : juce::AudioPluginInstance (BusesProperties().withInput ("Entrada", juce::AudioChannelSet::stereo(), true)
                                                      .withOutput ("Saida", juce::AudioChannelSet::stereo(), true)),
          gain (g), latency (latencySamples)
    {
        setLatencySamples (latency);
        delay.assign (2, std::vector<float> ((size_t) juce::jmax (1, latency), 0.0f));
    }

    void fillInPluginDescription (juce::PluginDescription& d) const override { d.name = "Ganho"; d.isInstrument = false; }
    const juce::String getName() const override { return "Ganho"; }
    void prepareToPlay (double, int) override {}
    void releaseResources() override {}

    void processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&) override
    {
        ++processCalls;
        for (int ch = 0; ch < juce::jmin (2, buffer.getNumChannels()); ++ch)
        {
            auto* d = buffer.getWritePointer (ch);
            auto& line = delay[(size_t) ch];
            size_t pos = writePos;
            for (int i = 0; i < buffer.getNumSamples(); ++i)
            {
                const float in = d[i] * gain;
                if (latency > 0)
                {
                    d[i] = line[pos];
                    line[pos] = in;
                    pos = (pos + 1) % line.size();
                }
                else
                {
                    d[i] = in;
                }
            }
            if (ch == 1 || buffer.getNumChannels() == 1)
                writePos = pos;
        }
    }

    double getTailLengthSeconds() const override { return 0.0; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    juce::AudioProcessorEditor* createEditor() override { return nullptr; }
    bool hasEditor() const override { return false; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}
    void getStateInformation (juce::MemoryBlock&) override {}
    void setStateInformation (const void*, int) override {}

    int processCalls = 0;

private:
    const float gain;
    const int latency;
    std::vector<std::vector<float>> delay;
    size_t writePos = 0;
};

// Instrumento falso: soma das forças (velocity/127) das notas seguradas, atrasada `latency` amostras (que ele informa).
class GateSynth final : public juce::AudioPluginInstance
{
public:
    explicit GateSynth (int latencySamples = 0)
        : juce::AudioPluginInstance (BusesProperties().withOutput ("Saida", juce::AudioChannelSet::stereo(), true)),
          delay ((size_t) latencySamples, 0.0f)
    {
        setLatencySamples (latencySamples);
    }

    void fillInPluginDescription (juce::PluginDescription& d) const override { d.name = "Portao"; d.isInstrument = true; }
    const juce::String getName() const override { return "Portao"; }
    void prepareToPlay (double, int) override {}
    void releaseResources() override {}

    void processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi) override
    {
        auto it = midi.cbegin();
        for (int i = 0; i < buffer.getNumSamples(); ++i)
        {
            for (; it != midi.cend() && (*it).samplePosition <= i; ++it)
            {
                const auto m = (*it).getMessage();
                if (m.isNoteOn())
                    held[m.getNoteNumber()] = m.getFloatVelocity();
                else if (m.isNoteOff())
                    held[m.getNoteNumber()] = 0.0f;
                else if (m.isAllNotesOff() || m.isAllSoundOff())
                    std::fill (std::begin (held), std::end (held), 0.0f);
                else if (m.isController())
                    controllers[m.getControllerNumber()] = m.getControllerValue();
            }
            float v = 0.0f;
            for (const float h : held)
                v += h;
            if (! delay.empty())
            {
                std::swap (v, delay[pos]);
                pos = (pos + 1) % delay.size();
            }
            for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
                buffer.setSample (ch, i, v);
        }
    }

    double getTailLengthSeconds() const override { return 0.0; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    juce::AudioProcessorEditor* createEditor() override { return nullptr; }
    bool hasEditor() const override { return false; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}
    void getStateInformation (juce::MemoryBlock&) override {}
    void setStateInformation (const void*, int) override {}

    float held[128] {};
    int controllers[128] {};

private:
    std::vector<float> delay;
    size_t pos = 0;
};

} // namespace bb::testing
