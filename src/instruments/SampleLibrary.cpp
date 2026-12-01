#include "instruments/SampleLibrary.h"

#include <juce_audio_formats/juce_audio_formats.h>

#include <cmath>
#include <mutex>

namespace bb::inst
{

class SampleLibrary::Loader final : public juce::Thread
{
public:
    explicit Loader (SampleLibrary& o) : juce::Thread ("Backbeat amostras"), owner (o) {}

    void run() override
    {
        while (! threadShouldExit())
        {
            if (owner.paused.load())
            {
                wait (10);
                continue;
            }
            owner.loadPending();
            wait (-1);
        }
    }

private:
    SampleLibrary& owner;
};

SampleLibrary::SampleLibrary (const juce::File& samplesDir) : dir (samplesDir)
{
    const auto manifest = juce::JSON::parse (dir.getChildFile ("samples.json"));
    if (auto* instruments = manifest.getProperty ("instruments", {}).getDynamicObject())
    {
        for (const auto& prop : instruments->getProperties())
        {
            auto& entry = entries[prop.name.toString()];
            if (const auto* list = prop.value.getArray())
                for (const auto& z : *list)
                    entry.files.push_back ({ (int) z.getProperty ("note", 60),
                                             z.getProperty ("layer", "hard").toString() == "soft",
                                             z.getProperty ("file", "").toString(), {} });
        }
    }

    if (auto* drums = manifest.getProperty ("drums", {}).getDynamicObject())
    {
        auto& entry = entries["drums"];
        for (const auto& prop : drums->getProperties())
            if (const auto* list = prop.value.getArray())
                for (const auto& f : *list)
                    entry.files.push_back ({ 0, false, f.toString(), prop.name.toString() });
    }
}

SampleLibrary::~SampleLibrary()
{
    if (loader != nullptr)
        loader->stopThread (10000);
}

std::shared_ptr<SampleLibrary> SampleLibrary::shared (const juce::File& samplesDir)
{
    static std::mutex mutex;
    static std::map<juce::String, std::weak_ptr<SampleLibrary>> libraries;

    const std::lock_guard<std::mutex> guard (mutex);
    auto& slot = libraries[samplesDir.getFullPathName()];
    auto lib = slot.lock();
    if (lib == nullptr)
    {
        lib = std::make_shared<SampleLibrary> (samplesDir);
        slot = lib;
    }
    return lib;
}

juce::File SampleLibrary::defaultDir()
{
    return juce::File::getSpecialLocation (juce::File::currentExecutableFile).getSiblingFile ("samples");
}

void SampleLibrary::requestLoad (const juce::String& instrument)
{
    const auto it = entries.find (instrument);
    if (it == entries.end())
        return;

    {
        const juce::ScopedLock sl (lock);
        if (it->second.requested)
            return;
        it->second.requested = true;
        pending.add (instrument);
        if (loader == nullptr)
        {
            loader = std::make_unique<Loader> (*this);
            loader->startThread (juce::Thread::Priority::low);
        }
    }
    loader->notify();
}

const std::vector<Zone>* SampleLibrary::zonesIfLoaded (const juce::String& instrument) const noexcept
{
    const auto it = entries.find (instrument);
    return it == entries.end() ? nullptr : it->second.zones.load (std::memory_order_acquire);
}

void SampleLibrary::setLoadingPaused (bool p)
{
    paused.store (p);
    if (! p && loader != nullptr)
        loader->notify();
}

void SampleLibrary::loadPending()
{
    for (;;)
    {
        juce::String name;
        {
            const juce::ScopedLock sl (lock);
            if (pending.isEmpty())
                return;
            name = pending[0];
            pending.remove (0);
        }

        auto& entry = entries.find (name)->second;
        auto zones = load (entry);
        if (zones == nullptr)
            return;   // pedido de saída no meio da carga
        entry.owned = std::move (zones);
        entry.zones.store (entry.owned.get(), std::memory_order_release);
    }
}

std::unique_ptr<std::vector<Zone>> SampleLibrary::load (const Entry& entry)
{
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();

    auto zones = std::make_unique<std::vector<Zone>>();
    zones->reserve (entry.files.size());

    for (const auto& f : entry.files)
    {
        if (juce::Thread::currentThreadShouldExit())
            return nullptr;

        std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (dir.getChildFile (f.file)));
        if (reader == nullptr || reader->lengthInSamples <= 0 || reader->numChannels == 0)
            continue;   // arquivo faltando ou ilegível: a zona mais próxima cobre a nota

        const int length = (int) reader->lengthInSamples;
        const int channels = (int) reader->numChannels;
        juce::AudioBuffer<float> raw (channels, length);
        reader->read (&raw, 0, length, 0, true, true);

        Zone z;
        z.note = f.note;
        z.soft = f.soft;
        z.group = f.group;
        z.sampleRate = reader->sampleRate;
        z.audio.setSize (1, length);
        z.audio.copyFrom (0, 0, raw, 0, 0, length);
        for (int ch = 1; ch < channels; ++ch)
            z.audio.addFrom (0, 0, raw, ch, 0, length);
        if (channels > 1)
            z.audio.applyGain (1.0f / (float) channels);
        zones->push_back (std::move (z));
    }
    return zones;
}

const Zone* pickZone (const std::vector<Zone>& zones, int note, int velocity) noexcept
{
    bool hasSoft = false;
    for (const auto& z : zones)
        hasSoft = hasSoft || z.soft;
    const bool soft = hasSoft && velocity < 84;

    const Zone* best = nullptr;
    for (const auto& z : zones)
        if (z.soft == soft && (best == nullptr || std::abs (z.note - note) < std::abs (best->note - note)))
            best = &z;
    return best;
}

} // namespace bb::inst
