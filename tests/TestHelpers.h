#pragma once

// Helpers compartilhados pelos testes que rodam o AudioEngine sem hardware.

#include <juce_audio_devices/juce_audio_devices.h>
#include <juce_audio_formats/juce_audio_formats.h>

#include <memory>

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

} // namespace bb::testing
