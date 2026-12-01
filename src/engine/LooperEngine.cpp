#include "engine/LooperEngine.h"

#include <cmath>

namespace bb
{

// ---------------------------------------------------------------------------
// Ciclo de vida (thread de mensagens, stream parado)
// ---------------------------------------------------------------------------

void LooperEngine::prepare (double sampleRate, int maxBlockSize)
{
    rampStep = sampleRate > 0.0 ? float (1.0 / (0.010 * sampleRate)) : 1.0f;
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
        l.currentGain = l.mute.load() ? 0.0f : l.gain.load();
    }
    anchorPos = anchorValue.load();
    currentMaster = masterGain.load();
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
        loops[loop].gain.store (juce::jmax (0.0f, linear));
}

void LooperEngine::setLoopMute (int loop, bool muted) noexcept
{
    if (juce::isPositiveAndBelow (loop, maxLoops))
        loops[loop].mute.store (muted);
}

void LooperEngine::setMasterGain (float linear) noexcept
{
    masterGain.store (juce::jmax (0.0f, linear));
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

void LooperEngine::setRecordSource (int slot, int skipSamples) noexcept
{
    if (slot < 0)
        recordSourcePacked.store (-1);
    else
        recordSourcePacked.store ((std::int64_t (slot) << 32) | std::int64_t (std::uint32_t (juce::jmax (0, skipSamples))));
}

int LooperEngine::recordSlotForBlock() const noexcept
{
    if (! recording.load (std::memory_order_relaxed))
        return -1;
    const auto packed = recordSourcePacked.load (std::memory_order_relaxed);
    return packed < 0 ? -1 : int (packed >> 32);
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

    for (int i = 0; i < maxLoops; ++i)
    {
        auto& l = loops[i];
        if (l.buffer == nullptr && buffers[i] != nullptr)
            l.currentGain = l.mute.load (std::memory_order_relaxed) ? 0.0f : l.gain.load (std::memory_order_relaxed);
        l.buffer = buffers[i];
        l.length = lengths[i];
    }
    anchorPos = a;
    adoptedSeq = s1;
    ackSeq.store (s1);   // daqui em diante os buffers anteriores podem ser soltos pela thread de mensagens
}

void LooperEngine::render (Buffer& mixBus, int numSamplesIn, const float* const* recordSource, int recordChannels) noexcept
{
    adoptPublished();

    const int request = pendingRequest.exchange (reqNone);
    if (request == reqPlay)
    {
        const Pos at = requestedClock.load();
        if (at >= 0)
            clockPos = at;
        if (! isRunning)
        {
            for (auto& l : loops)   // começa no volume certo (a rampa é para mudanças tocando)
                l.currentGain = l.mute.load (std::memory_order_relaxed) ? 0.0f : l.gain.load (std::memory_order_relaxed);
            currentMaster = masterGain.load (std::memory_order_relaxed);
        }
        isRunning = true;
        playing.store (true);
    }
    else if (request == reqStop)
    {
        isRunning = false;
        playing.store (false);
    }

    blockStartClock = clockPos;
    blockStartAnchor = anchorPos;
    blockWasPlaying = isRunning;

    const int numSamples = juce::jmin (numSamplesIn, bus.getNumSamples());
    if (numSamples <= 0)
        return;

    if (recordChannels > 0)
    {
        const auto packed = recordSourcePacked.load (std::memory_order_relaxed);
        const int skip = packed < 0 ? 0 : int (std::uint32_t (packed & 0xffffffff));
        pushRecorded (clockPos - skip, numSamples, recordSource, recordChannels);
    }

    if (isRunning)
    {
        renderLoops (numSamples);
        if (mixBus.getNumChannels() >= 2 && mixBus.getNumSamples() >= numSamples)
        {
            const float target = masterGain.load (std::memory_order_relaxed);
            const float* bl = bus.getReadPointer (0);
            const float* br = bus.getReadPointer (1);
            float* ml = mixBus.getWritePointer (0);
            float* mr = mixBus.getWritePointer (1);
            float g = currentMaster;
            for (int i = 0; i < numSamples; ++i)
            {
                if (g != target)
                    g += juce::jlimit (-rampStep, rampStep, target - g);
                ml[i] += bl[i] * g;
                mr[i] += br[i] * g;
            }
            currentMaster = g;
        }
        clockPos += numSamples;
        clockValue.store (clockPos, std::memory_order_release);
    }
}

void LooperEngine::renderLoops (int numSamples) noexcept
{
    bus.clear (0, numSamples);
    float* outL = bus.getWritePointer (0);
    float* outR = bus.getWritePointer (1);

    for (auto& l : loops)
    {
        const float target = l.mute.load (std::memory_order_relaxed) ? 0.0f : l.gain.load (std::memory_order_relaxed);
        if (l.buffer == nullptr || l.length <= 0)
        {
            l.currentGain = target;
            continue;
        }
        const float* srcL = l.buffer->getReadPointer (0);
        const float* srcR = l.buffer->getReadPointer (juce::jmin (1, l.buffer->getNumChannels() - 1));
        const Pos len = l.length;
        Pos p = looper::phase (clockPos, anchorPos, len);
        float g = l.currentGain;
        if (g == 0.0f && target == 0.0f)
            continue;   // mudo e já em silêncio
        for (int i = 0; i < numSamples; ++i)
        {
            if (g != target)
                g += juce::jlimit (-rampStep, rampStep, target - g);
            outL[i] += srcL[p] * g;
            outR[i] += srcR[p] * g;
            if (++p == len)
                p = 0;
        }
        l.currentGain = g;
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
