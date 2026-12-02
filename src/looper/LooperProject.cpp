#include "looper/LooperProject.h"

#include <juce_audio_formats/juce_audio_formats.h>

namespace bb::looper
{

namespace
{
    constexpr std::uint32_t palette[] { 0xff2dd4bf, 0xffffd60a, 0xffff7a59, 0xff7b74ff,
                                        0xffec4fc6, 0xff9be15d, 0xff22c3e6, 0xfff5b83d };
}

juce::var toVar (const LooperProject& p)
{
    auto* root = new juce::DynamicObject();
    root->setProperty ("tamanho", (juce::int64) p.masterLength);
    root->setProperty ("sincronizar", p.sync);
    root->setProperty ("compassos", p.bars);
    root->setProperty ("volume", (double) p.gain);

    juce::Array<juce::var> loops;
    for (const auto& l : p.loops)
    {
        auto* o = new juce::DynamicObject();
        o->setProperty ("id", l.id);
        o->setProperty ("nome", l.name);
        o->setProperty ("cor", juce::String::toHexString ((juce::int64) l.colour));
        o->setProperty ("faixa", l.sourceTrackId);
        o->setProperty ("multiplo", l.mult);
        o->setProperty ("volume", (double) l.gain);
        o->setProperty ("mudo", l.muted);
        juce::Array<juce::var> layers;
        for (const auto& f : l.layers)
            layers.add (f);
        o->setProperty ("camadas", layers);
        loops.add (juce::var (o));
    }
    root->setProperty ("loops", loops);
    return juce::var (root);
}

LooperProject fromVar (const juce::var& v)
{
    LooperProject p;
    if (! v.isObject())
        return p;
    p.masterLength = juce::jmax<juce::int64> (0, (juce::int64) v.getProperty ("tamanho", 0));
    p.sync = (bool) v.getProperty ("sincronizar", true);
    p.bars = juce::jlimit (0, 32, (int) v.getProperty ("compassos", 0));
    p.gain = juce::jlimit (0.0f, 2.0f, (float) (double) v.getProperty ("volume", 1.0));

    if (const auto* loops = v.getProperty ("loops", {}).getArray())
        for (const auto& lv : *loops)
        {
            LoopData l;
            l.id = lv.getProperty ("id", {}).toString();
            if (l.id.isEmpty())
                continue;
            l.name = lv.getProperty ("nome", {}).toString();
            const auto cor = lv.getProperty ("cor", {}).toString();
            l.colour = cor.isNotEmpty() ? (std::uint32_t) cor.getHexValue64() : loopColour ((int) p.loops.size());
            l.sourceTrackId = lv.getProperty ("faixa", {}).toString();
            const int m = (int) lv.getProperty ("multiplo", 1);
            l.mult = (m == 2 || m == 4 || m == 8) ? m : 1;
            l.gain = juce::jlimit (0.0f, 1.2f, (float) (double) lv.getProperty ("volume", 0.9));
            l.muted = (bool) lv.getProperty ("mudo", false);
            if (const auto* layers = lv.getProperty ("camadas", {}).getArray())
                for (const auto& f : *layers)
                    if (f.toString().isNotEmpty())
                        l.layers.push_back (f.toString());
            p.loops.push_back (std::move (l));
            if (p.loops.size() >= 12)
                break;
        }
    return p;
}

std::uint32_t loopColour (int index) noexcept
{
    return palette[(size_t) (((index % 8) + 8) % 8)];
}

juce::String layerFileName (const juce::String& loopId, int n)
{
    return "looper/" + loopId + "-" + juce::String (n) + ".wav";
}

int layerNumber (const juce::String& relativePath, const juce::String& loopId)
{
    const auto prefix = "looper/" + loopId + "-";
    if (! relativePath.startsWith (prefix) || ! relativePath.endsWithIgnoreCase (".wav"))
        return -1;
    const auto digits = relativePath.substring (prefix.length(), relativePath.length() - 4);
    return digits.isNotEmpty() && digits.containsOnly ("0123456789") ? digits.getIntValue() : -1;
}

bool isLayerFileName (const juce::String& fileName)
{
    if (! fileName.endsWithIgnoreCase (".wav") || fileName.contains ("-mix-"))
        return false;
    const auto stem = fileName.dropLastCharacters (4);
    const auto digits = stem.fromLastOccurrenceOf ("-", false, false);
    return stem.contains ("-") && digits.isNotEmpty() && digits.containsOnly ("0123456789");
}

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

bool readLayerWav (const juce::File& file, juce::AudioBuffer<float>& out)
{
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));
    if (reader == nullptr || reader->lengthInSamples <= 0 || reader->numChannels == 0)
        return false;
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
        writeLayerWav (job.file, *job.audio, job.sampleRate);
        g.lock();
        busy = false;
        busyFile = juce::File();
        if (jobs.empty())
            idle.notify_all();
    }
}

} // namespace bb::looper
