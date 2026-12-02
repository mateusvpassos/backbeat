#include "looper/LayerFiles.h"

#include <juce_audio_formats/juce_audio_formats.h>

namespace bb::looper
{

bool writeLayerWav (const juce::File& file, const juce::AudioBuffer<float>& audio, double sampleRate)
{
    if (! file.getParentDirectory().createDirectory())
        return false;
    const auto tmp = file.getSiblingFile (file.getFileName() + ".tmp");
    bool ok = false;
    tmp.deleteFile();
    {
        juce::WavAudioFormat wav;
        auto out = std::make_unique<juce::FileOutputStream> (tmp);
        if (! out->openedOk())
            return false;
        std::unique_ptr<juce::OutputStream> stream = std::move (out);
        auto writer = wav.createWriterFor (stream, juce::AudioFormatWriterOptions()
                                                       .withSampleRate (sampleRate)
                                                       .withNumChannels (audio.getNumChannels())
                                                       .withBitsPerSample (32)
                                                       .withSampleFormat (juce::AudioFormatWriterOptions::SampleFormat::floatingPoint));
        ok = writer != nullptr && writer->writeFromAudioSampleBuffer (audio, 0, audio.getNumSamples());
    }
    if (! ok || ! tmp.replaceFileIn (file))
    {
        tmp.deleteFile();
        return false;
    }
    return true;
}

bool readLayerWav (const juce::File& file, juce::AudioBuffer<float>& out, double* fileRate)
{
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));
    if (reader == nullptr || reader->lengthInSamples <= 0 || reader->numChannels == 0)
        return false;
    if (fileRate != nullptr)
        *fileRate = reader->sampleRate;
    const int n = (int) reader->lengthInSamples;
    out.setSize (2, n);
    out.clear();
    if (! reader->read (&out, 0, n, 0, true, reader->numChannels > 1))
        return false;
    if (reader->numChannels == 1)
        out.copyFrom (1, 0, out, 0, 0, n);
    return true;
}

// ---------------------------------------------------------------------------

LayerWriter::~LayerWriter()
{
    {
        std::lock_guard<std::mutex> g (lock);
        quit = true;
    }
    wake.notify_all();
    if (worker.joinable())
        worker.join();   // a thread esvazia a fila antes de sair
}

void LayerWriter::write (const juce::File& file, std::shared_ptr<const juce::AudioBuffer<float>> audio, double sampleRate)
{
    if (audio == nullptr || file == juce::File())
        return;
    {
        std::lock_guard<std::mutex> g (lock);
        jobs.push_back ({ file, std::move (audio), sampleRate });
        if (! worker.joinable())
            worker = std::thread ([this] { run(); });
    }
    wake.notify_all();
}

bool LayerWriter::isPending (const juce::File& file) const
{
    std::lock_guard<std::mutex> g (lock);
    if (busy && busyFile == file)
        return true;
    for (const auto& j : jobs)
        if (j.file == file)
            return true;
    return false;
}

bool LayerWriter::waitUntilIdle (int timeoutMs)
{
    std::unique_lock<std::mutex> g (lock);
    return idle.wait_for (g, std::chrono::milliseconds (timeoutMs), [this] { return jobs.empty() && ! busy; });
}

std::vector<juce::File> LayerWriter::takeFailures()
{
    std::lock_guard<std::mutex> g (lock);
    return std::exchange (failures, {});
}

void LayerWriter::run()
{
    std::unique_lock<std::mutex> g (lock);
    for (;;)
    {
        wake.wait (g, [this] { return quit || ! jobs.empty(); });
        if (jobs.empty())
        {
            if (quit)
                return;
            continue;
        }
        auto job = std::move (jobs.front());
        jobs.pop_front();
        busy = true;
        busyFile = job.file;
        g.unlock();
        const bool ok = writeLayerWav (job.file, *job.audio, job.sampleRate);
        g.lock();
        if (! ok)
            failures.push_back (job.file);
        busy = false;
        busyFile = juce::File();
        if (jobs.empty())
            idle.notify_all();
    }
}

} // namespace bb::looper
