#include "engine/LooperEngine.h"

#include <cmath>

namespace bb
{

// ---------------------------------------------------------------------------
// Ciclo de vida (thread de mensagens, stream parado)
// ---------------------------------------------------------------------------

void LooperEngine::prepare (double sampleRate, int maxBlockSize)
{
    rampLength = juce::jmax (1, (int) std::lround (0.010 * sampleRate));
    bus.setSize (2, juce::jmax (maxBlockSize, 4096), false, true, false);

    const int capacity = juce::jmax (2, (int) std::ceil (2.0 * sampleRate) + 1);   // 2 s (o AbstractFifo usa n - 1)
    ring.setSize (2, capacity, false, true, false);
    ringData[0] = ring.getWritePointer (0);   // ponteiros crus: as duas threads nunca mexem no estado do AudioBuffer
    ringData[1] = ring.getWritePointer (1);
    fifo.setTotalSize (capacity);
    fifo.reset();
    Chunk c;
    while (chunks->pop (c)) {}

    // A thread de áudio não roda: copia o estado publicado direto (nada de ponteiro velho ao recomeçar).
    for (auto& l : loops)
    {
        l.buffer = l.pending.load();
        l.length = l.pendingLength.load();
        l.previous = nullptr;
        l.fading = false;
        l.level.snap (l.mute.load() ? 0.0f : l.gain.load());
    }
    anchorPos = previousAnchor = anchorValue.load();
    master.snap (masterGain.load());
    if (stopping)
        isRunning = stopping = false;
    run.snap (isRunning ? 1.0f : 0.0f);
    ackPending = false;
    adoptedSeq = updateSeq.load();
    ackSeq.store (adoptedSeq);
    audioRunning.store (true);
    releaseRetired();
}

void LooperEngine::deviceStopped() noexcept
{
    audioRunning.store (false);
}

// ---------------------------------------------------------------------------
// Thread de mensagens
// ---------------------------------------------------------------------------

void LooperEngine::beginUpdate() noexcept
{
    if (updateDepth++ == 0)
        updateSeq.fetch_add (1);   // ímpar: a thread de áudio não copia nada até o fim
}

void LooperEngine::endUpdate()
{
    jassert (updateDepth > 0);
    if (updateDepth <= 0 || --updateDepth > 0)
        return;
    updateSeq.fetch_add (1);
    releaseRetired();
}

void LooperEngine::publish (int loop, std::shared_ptr<const Buffer> mix, Pos loopLength)
{
    if (! juce::isPositiveAndBelow (loop, maxLoops))
        return;
    auto& l = loops[loop];
    beginUpdate();
    if (l.published != nullptr)
        retired.push_back ({ std::move (l.published), updateSeq.load() + 1 });   // versão par do fim da atualização
    l.published = std::move (mix);
    const auto* b = l.published.get();
    const Pos len = (b != nullptr && b->getNumChannels() > 0)
                        ? juce::jlimit<Pos> (0, b->getNumSamples(), loopLength) : 0;
    l.pending.store (len > 0 ? b : nullptr);
    l.pendingLength.store (len);
    endUpdate();
}

void LooperEngine::shiftAnchor (Pos delta)
{
    beginUpdate();
    anchorValue.fetch_add (delta);
    endUpdate();
}

void LooperEngine::releaseRetired()
{
    if (! audioRunning.load())
    {
        retired.clear();   // sem áudio rodando; prepare() recarrega os ponteiros antes de voltar
        return;
    }
    const auto acked = ackSeq.load();
    std::erase_if (retired, [acked] (const Retired& r) { return r.seq <= acked; });
}

void LooperEngine::setLoopGain (int loop, float linear) noexcept
{
    if (juce::isPositiveAndBelow (loop, maxLoops))
        loops[loop].gain.store (juce::jlimit (0.0f, maxLoopGain, linear));
}

void LooperEngine::setLoopMute (int loop, bool muted) noexcept
{
    if (juce::isPositiveAndBelow (loop, maxLoops))
        loops[loop].mute.store (muted);
}

void LooperEngine::setMasterGain (float linear) noexcept
{
    masterGain.store (juce::jlimit (0.0f, maxMasterGain, linear));
}

void LooperEngine::requestPlay (Pos atClock) noexcept
{
    requestedClock.store (atClock);
    pendingRequest.store (reqPlay);
}

void LooperEngine::requestStop() noexcept
{
    pendingRequest.store (reqStop);
}

void LooperEngine::setRecordSource (int channel, int skipSamples) noexcept
{
    if (channel < 0)
        recordSourcePacked.store (-1);
    else
        recordSourcePacked.store ((std::int64_t (channel) << 32) | std::int64_t (std::uint32_t (juce::jmax (0, skipSamples))));
}

int LooperEngine::recordChannelForBlock() noexcept
{
    blockRecordPacked = recording.load (std::memory_order_relaxed) ? recordSourcePacked.load (std::memory_order_relaxed) : -1;
    return blockRecordPacked < 0 ? -1 : int (blockRecordPacked >> 32);
}

bool LooperEngine::popRecorded (Buffer& dest, Chunk& info)
{
    releaseRetired();
    Chunk c;
    if (! chunks->pop (c))
        return false;

    dest.setSize (juce::jmax (1, c.numChannels), c.numSamples, false, false, true);
    int s1, z1, s2, z2;
    fifo.prepareToRead (c.numSamples, s1, z1, s2, z2);
    for (int ch = 0; ch < dest.getNumChannels(); ++ch)
    {
        const float* in = ringData[juce::jmin (ch, 1)];
        if (z1 > 0) dest.copyFrom (ch, 0, in + s1, z1);
        if (z2 > 0) dest.copyFrom (ch, z1, in + s2, z2);
    }
    fifo.finishedRead (z1 + z2);
    info = c;
    return true;
}

// ---------------------------------------------------------------------------
// Thread de áudio
// ---------------------------------------------------------------------------

void LooperEngine::adoptPublished() noexcept
{
    // seq_cst em tudo: se o contador for o mesmo (e par) antes e depois da cópia, ela é de uma versão completa.
    // Com crossfade em andamento o buffer anterior ainda toca: a versão nova espera.
    if (ackPending)
        return;
    const auto s1 = updateSeq.load();
    if ((s1 & 1) != 0 || s1 == adoptedSeq)
        return;

    const Buffer* buffers[maxLoops];
    Pos lengths[maxLoops];
    for (int i = 0; i < maxLoops; ++i)
    {
        buffers[i] = loops[i].pending.load();
        lengths[i] = loops[i].pendingLength.load();
    }
    const Pos a = anchorValue.load();
    if (updateSeq.load() != s1)
        return;   // atualização no meio da cópia: fica com a versão anterior neste bloco

    bool anyFade = false;
    for (int i = 0; i < maxLoops; ++i)
    {
        auto& l = loops[i];
        const bool changed = buffers[i] != l.buffer || lengths[i] != l.length || (a != anchorPos && l.buffer != nullptr);
        if (isRunning && changed)
        {
            l.previous = l.buffer;   // nulo: o novo entra do silêncio
            l.previousLength = l.length;
            l.fading = true;
            l.fadePos = 0;
            anyFade = true;
        }
        l.buffer = buffers[i];
        l.length = lengths[i];
    }
    previousAnchor = anchorPos;
    anchorPos = a;
    adoptedSeq = s1;
    if (anyFade)
        ackPending = true;   // confirma no fim do crossfade (os anteriores ainda tocam)
    else
        ackSeq.store (s1);   // daqui em diante os buffers anteriores podem ser soltos pela thread de mensagens
}

void LooperEngine::finishFades() noexcept
{
    for (auto& l : loops)
    {
        l.fading = false;
        l.previous = nullptr;
    }
    if (ackPending)
    {
        ackPending = false;
        ackSeq.store (adoptedSeq);
    }
}

void LooperEngine::render (Buffer& mixBus, int numSamplesIn, const float* const* recordSource, int recordChannels) noexcept
{
    jassert (numSamplesIn <= bus.getNumSamples());
    adoptPublished();

    const int request = pendingRequest.exchange (reqNone);
    if (request == reqPlay)
    {
        const Pos at = requestedClock.load();
        if (at >= 0)
            clockPos = at;
        if (! isRunning)
        {
            for (auto& l : loops)   // ganhos já no alvo; o som sobe pela rampa de tocar
                l.level.snap (l.mute.load (std::memory_order_relaxed) ? 0.0f : l.gain.load (std::memory_order_relaxed));
            master.snap (masterGain.load (std::memory_order_relaxed));
            run.snap (0.0f);
        }
        run.aim (1.0f, rampLength);
        isRunning = true;
        stopping = false;
        playing.store (true);
    }
    else if (request == reqStop)
    {
        if (isRunning)
        {
            run.aim (0.0f, rampLength);   // desce em 10 ms; o relógio congela no fim
            stopping = true;
        }
        playing.store (false);
    }

    blockStartClock = clockPos;
    blockStartAnchor = anchorPos;
    blockWasPlaying = isRunning;

    const int numSamples = juce::jmin (numSamplesIn, bus.getNumSamples());
    if (numSamples <= 0)
        return;

    if (recordChannels > 0 && isRunning)   // parado o relógio é velho: o bloco sairia com marca errada
    {
        const int skip = blockRecordPacked < 0 ? 0 : int (std::uint32_t (blockRecordPacked & 0xffffffff));
        pushRecorded (clockPos - skip, numSamples, recordSource, recordChannels);
    }

    if (! isRunning)
        return;

    renderLoops (numSamples);
    master.aim (masterGain.load (std::memory_order_relaxed), rampLength);
    if (mixBus.getNumChannels() >= 2 && mixBus.getNumSamples() >= numSamples)
    {
        const float* bl = bus.getReadPointer (0);
        const float* br = bus.getReadPointer (1);
        float* ml = mixBus.getWritePointer (0);
        float* mr = mixBus.getWritePointer (1);
        for (int i = 0; i < numSamples; ++i)
        {
            const float g = master.next() * run.next();
            ml[i] += bl[i] * g;
            mr[i] += br[i] * g;
        }
    }
    clockPos += numSamples;
    clockValue.store (clockPos, std::memory_order_release);

    if (stopping && run.value == 0.0f)
    {
        isRunning = stopping = false;
        finishFades();   // em silêncio: o anterior sai já, a versão é confirmada
    }
    else if (ackPending)
    {
        bool anyFading = false;
        for (const auto& l : loops)
            anyFading = anyFading || l.fading;
        if (! anyFading)
            finishFades();
    }
}

void LooperEngine::renderLoops (int numSamples) noexcept
{
    bus.clear (0, numSamples);
    float* outL = bus.getWritePointer (0);
    float* outR = bus.getWritePointer (1);
    const float fadeLen = float (rampLength);

    for (auto& l : loops)
    {
        l.level.aim (l.mute.load (std::memory_order_relaxed) ? 0.0f : l.gain.load (std::memory_order_relaxed), rampLength);
        const bool hasCurrent = l.buffer != nullptr && l.length > 0;
        const bool hasPrevious = l.fading && l.previous != nullptr && l.previousLength > 0;
        if (! hasCurrent && ! hasPrevious)
        {
            l.fading = false;
            l.previous = nullptr;
            l.level.snap (l.level.target);   // nada tocando: rampa sem efeito
            continue;
        }

        const auto right = [] (const Buffer* b) { return b->getReadPointer (juce::jmin (1, b->getNumChannels() - 1)); };
        const float* curL = hasCurrent ? l.buffer->getReadPointer (0) : nullptr;
        const float* curR = hasCurrent ? right (l.buffer) : nullptr;
        const float* prevL = hasPrevious ? l.previous->getReadPointer (0) : nullptr;
        const float* prevR = hasPrevious ? right (l.previous) : nullptr;
        Pos p = hasCurrent ? looper::phase (clockPos, anchorPos, l.length) : 0;
        Pos q = hasPrevious ? looper::phase (clockPos, previousAnchor, l.previousLength) : 0;

        for (int i = 0; i < numSamples; ++i)
        {
            const float g = l.level.next();
            float x = 1.0f;   // peso do buffer atual (crossfade linear)
            if (l.fading)
            {
                x = float (l.fadePos) / fadeLen;
                if (++l.fadePos >= rampLength)
                {
                    l.fading = false;
                    l.previous = nullptr;
                }
            }
            if (hasCurrent)
            {
                outL[i] += curL[p] * g * x;
                outR[i] += curR[p] * g * x;
                if (++p == l.length)
                    p = 0;
            }
            if (hasPrevious)
            {
                const float y = 1.0f - x;
                outL[i] += prevL[q] * g * y;
                outR[i] += prevR[q] * g * y;
                if (++q == l.previousLength)
                    q = 0;
            }
        }
    }
}

void LooperEngine::pushRecorded (Pos clockTag, int numSamples, const float* const* src, int numChannels) noexcept
{
    const int channels = juce::jmin (2, numChannels);
    if (ringData[0] == nullptr || fifo.getFreeSpace() < numSamples || chunks->size() >= chunks->capacity())
    {
        recordDropped.fetch_add (1, std::memory_order_relaxed);
        return;
    }

    int s1, z1, s2, z2;
    fifo.prepareToWrite (numSamples, s1, z1, s2, z2);
    for (int ch = 0; ch < channels; ++ch)
    {
        const float* in = src != nullptr ? src[ch] : nullptr;
        float* out = ringData[ch];
        if (in != nullptr)
        {
            if (z1 > 0) juce::FloatVectorOperations::copy (out + s1, in, z1);
            if (z2 > 0) juce::FloatVectorOperations::copy (out + s2, in + z1, z2);
        }
        else
        {
            if (z1 > 0) juce::FloatVectorOperations::clear (out + s1, z1);
            if (z2 > 0) juce::FloatVectorOperations::clear (out + s2, z2);
        }
    }
    fifo.finishedWrite (z1 + z2);
    chunks->push ({ clockTag, numSamples, channels });
}

} // namespace bb
