#include "engine/TimelinePlayer.h"

namespace bb
{

namespace
{
    constexpr int chunkMax = 4096;   // amostras por volta de escrita (buffers de trabalho da thread de leitura)
}

PlaybackPlan makePlan (const tl::Project& project, const juce::File& audioDir)
{
    PlaybackPlan p;
    const int n = juce::jmin ((int) project.tracks.size(), tl::maxTracks);
    for (int i = 0; i < n; ++i)
        for (const auto& c : project.tracks[(size_t) i].clips)
            if (! c.missing)
                p.slots[(size_t) i].push_back ({ audioDir.getChildFile (c.file), c.start, c.offset, c.length });
    return p;
}

TimelinePlayer::TimelinePlayer() : juce::Thread ("Backbeat timeline")
{
    formats.registerBasicFormats();
}

TimelinePlayer::~TimelinePlayer()
{
    stopThread (2000);
}

void TimelinePlayer::prepare (double newSampleRate, int)
{
    {
        const juce::ScopedLock sl (fillLock);
        sampleRate = newSampleRate > 0 ? newSampleRate : 48000.0;
        capacity = (int) sampleRate + 1;   // AbstractFifo guarda size-1: exatamente 1 s
        for (auto& f : fifos)
            f = std::make_unique<juce::AbstractFifo> (capacity);
        rings.setSize (2 * tl::maxTracks, capacity);
        rings.clear();
        mixChunk.setSize (2, chunkMax);
        readChunk.setSize (2, chunkMax);
        writePos = 0;
    }

    if (! isThreadRunning())
        startThread (juce::Thread::Priority::high);
}

void TimelinePlayer::setPlan (PlaybackPlan newPlan)
{
    {
        const juce::ScopedLock sl (planLock);
        pendingPlan = std::move (newPlan);
    }
    hasPlan.store (true);
}

bool TimelinePlayer::cue (tl::SamplePos startPos, int timeoutMs)
{
    if (fifos[0] == nullptr)
        return false;

    // Handshake com render(): depois deste laço, nenhum render está lendo as filas e os próximos
    // veem cueing == true e devolvem silêncio (seq_cst nos dois lados).
    cueing.store (true);
    while (rendering.load())
        juce::Thread::yield();

    {
        const juce::ScopedLock sl (fillLock);   // nenhum produtor escrevendo
        for (auto& f : fifos)
            f->reset();
        deficit.store (0);
        writePos = startPos;
        loop = requestedLoop;
    }
    notify();

    const int target = juce::jmin (capacity - 1, (int) (sampleRate * 0.25));
    const auto deadline = juce::Time::getMillisecondCounter() + (juce::uint32) juce::jmax (0, timeoutMs);
    bool ok = true;
    while (minReady() < target)
    {
        if (juce::Time::getMillisecondCounter() >= deadline)
        {
            ok = false;
            break;
        }
        juce::Thread::sleep (1);
    }

    cueing.store (false);
    return ok;
}

void TimelinePlayer::setTransportLoop (tl::SamplePos start, tl::SamplePos end, bool on)
{
    requestedLoop = { start, end, on };
}

void TimelinePlayer::setRunning (bool shouldRun) noexcept
{
    running.store (shouldRun);   // a thread de leitura percebe na próxima volta (acorda sozinha)
}

void TimelinePlayer::render (juce::AudioBuffer<float>& mixBus, int numSamples) noexcept
{
    rendering.store (true);
    if (cueing.load() || ! hasPlan.load() || fifos[0] == nullptr || numSamples <= 0)
    {
        rendering.store (false);
        return;
    }

    // Depois de um underrun, descarta o que faltou para seguir alinhado com o cursor (pulo curto, sem deriva).
    auto owed = deficit.load (std::memory_order_relaxed);
    if (owed > 0)
    {
        const int skip = (int) juce::jmin ((tl::SamplePos) minReady(), owed);
        for (auto& f : fifos)
            f->finishedRead (skip);
        owed -= skip;
    }

    const int n = owed > 0 ? 0 : juce::jmin (minReady(), numSamples);
    if (n < numSamples)
    {
        underruns.fetch_add (1, std::memory_order_relaxed);
        owed += numSamples - n;
    }
    deficit.store (owed, std::memory_order_relaxed);

    bool anySolo = false;
    for (auto& c : controls)
        anySolo = anySolo || c.solo.load (std::memory_order_relaxed);

    const int outChannels = juce::jmin (2, mixBus.getNumChannels());

    for (int i = 0; i < tl::maxTracks; ++i)
    {
        auto& c = controls[(size_t) i];
        const bool audible = ! c.mute.load (std::memory_order_relaxed)
                          && (! anySolo || c.solo.load (std::memory_order_relaxed));
        const float gain = audible ? c.gain.load (std::memory_order_relaxed) : 0.0f;

        // Todos os slots consomem n amostras, mesmo mudos, para seguirem alinhados.
        const auto scope = fifos[(size_t) i]->read (n);
        if (gain == 0.0f)
            continue;

        float peak = 0.0f;
        for (int ch = 0; ch < 2; ++ch)
        {
            const int src = 2 * i + ch;
            if (scope.blockSize1 > 0)
                peak = juce::jmax (peak, rings.getMagnitude (src, scope.startIndex1, scope.blockSize1));
            if (scope.blockSize2 > 0)
                peak = juce::jmax (peak, rings.getMagnitude (src, scope.startIndex2, scope.blockSize2));
        }
        for (int ch = 0; ch < outChannels; ++ch)
        {
            const int src = 2 * i + ch;
            if (scope.blockSize1 > 0)
                mixBus.addFrom (ch, 0, rings, src, scope.startIndex1, scope.blockSize1, gain);
            if (scope.blockSize2 > 0)
                mixBus.addFrom (ch, scope.blockSize1, rings, src, scope.startIndex2, scope.blockSize2, gain);
        }

        peak *= gain;
        float old = c.peak.load (std::memory_order_relaxed);
        while (peak > old && ! c.peak.compare_exchange_weak (old, peak, std::memory_order_relaxed)) {}
    }

    rendering.store (false);
}

void TimelinePlayer::setSlotGain (int slot, float linear) noexcept
{
    if (juce::isPositiveAndBelow (slot, tl::maxTracks))
        controls[(size_t) slot].gain.store (linear, std::memory_order_relaxed);
}

void TimelinePlayer::setSlotMute (int slot, bool m) noexcept
{
    if (juce::isPositiveAndBelow (slot, tl::maxTracks))
        controls[(size_t) slot].mute.store (m, std::memory_order_relaxed);
}

void TimelinePlayer::setSlotSolo (int slot, bool s) noexcept
{
    if (juce::isPositiveAndBelow (slot, tl::maxTracks))
        controls[(size_t) slot].solo.store (s, std::memory_order_relaxed);
}

float TimelinePlayer::takeSlotPeak (int slot) noexcept
{
    return juce::isPositiveAndBelow (slot, tl::maxTracks)
               ? controls[(size_t) slot].peak.exchange (0.0f, std::memory_order_relaxed)
               : 0.0f;
}

std::int64_t TimelinePlayer::getUnderruns() const noexcept
{
    return underruns.load (std::memory_order_relaxed);
}

void TimelinePlayer::fillNowForTests()
{
    const juce::ScopedLock sl (fillLock);
    fillAvailable();
}

void TimelinePlayer::run()
{
    while (! threadShouldExit())
    {
        if (running.load() || cueing.load())
        {
            const juce::ScopedLock sl (fillLock);
            fillAvailable();
        }
        wait (5);   // acorda sozinha; a thread de áudio nunca sinaliza
    }
}

void TimelinePlayer::fillAvailable()
{
    if (fifos[0] == nullptr)
        return;

    adoptPendingPlan();

    while (! threadShouldExit())
    {
        const int space = minFree();
        if (space <= 0)
            return;
        writeChunk (juce::jmin (space, chunkMax));
    }
}

void TimelinePlayer::adoptPendingPlan()
{
    std::optional<PlaybackPlan> next;
    {
        const juce::ScopedLock sl (planLock);
        next.swap (pendingPlan);
    }
    if (! next)
        return;

    // Reaproveita os readers dos arquivos que continuam no plano; abre os novos.
    std::map<juce::String, std::unique_ptr<juce::AudioFormatReader>> opened;
    for (const auto& slot : next->slots)
        for (const auto& c : slot)
        {
            const auto key = c.file.getFullPathName();
            if (opened.count (key) != 0)
                continue;
            if (auto it = readers.find (key); it != readers.end())
                opened[key] = std::move (it->second);
            else if (c.file.existsAsFile())
                opened[key] = std::unique_ptr<juce::AudioFormatReader> (formats.createReaderFor (c.file));
        }

    readers = std::move (opened);
    plan = std::move (*next);
}

void TimelinePlayer::writeChunk (int numSamples)
{
    const tl::SamplePos pos = writePos;
    const bool looping = loop.on && loop.end > loop.start && pos < loop.end;
    const int n = looping ? (int) juce::jmin ((tl::SamplePos) numSamples, loop.end - pos) : numSamples;

    for (int i = 0; i < tl::maxTracks; ++i)
    {
        mixChunk.clear (0, n);

        for (const auto& c : plan.slots[(size_t) i])
        {
            const auto s = juce::jmax (pos, c.start);
            const auto e = juce::jmin (pos + n, c.start + c.length);
            if (s >= e)
                continue;

            const auto it = readers.find (c.file.getFullPathName());
            if (it == readers.end() || it->second == nullptr)
                continue;   // arquivo ausente: silêncio

            const int len = (int) (e - s);
            it->second->read (&readChunk, 0, len, c.offset + (s - c.start), true, true);
            for (int ch = 0; ch < 2; ++ch)
                mixChunk.addFrom (ch, (int) (s - pos), readChunk, ch, 0, len);
        }

        const auto scope = fifos[(size_t) i]->write (n);
        for (int ch = 0; ch < 2; ++ch)
        {
            if (scope.blockSize1 > 0)
                rings.copyFrom (2 * i + ch, scope.startIndex1, mixChunk, ch, 0, scope.blockSize1);
            if (scope.blockSize2 > 0)
                rings.copyFrom (2 * i + ch, scope.startIndex2, mixChunk, ch, scope.blockSize1, scope.blockSize2);
        }
    }

    writePos = pos + n;
    if (looping && writePos >= loop.end)
        writePos = loop.start;
}

int TimelinePlayer::minReady() const noexcept
{
    int m = capacity;
    for (const auto& f : fifos)
        m = juce::jmin (m, f->getNumReady());
    return m;
}

int TimelinePlayer::minFree() const noexcept
{
    int m = capacity;
    for (const auto& f : fifos)
        m = juce::jmin (m, f->getFreeSpace());
    return m;
}

} // namespace bb
