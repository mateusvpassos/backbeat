#include "engine/AudioEngine.h"

#include "engine/ClickSound.h"
#include "engine/TimelinePlayer.h"
#include "rec/DiskWriter.h"

#include <cmath>
#include <cstring>
#include <limits>
#include <thread>
#include <utility>

namespace bb
{

namespace
{
    constexpr int midiBufferBytes = 1024 * 16; // espaço reservado: ~1024 eventos por bloco sem alocar
}

AudioEngine::AudioEngine()
{
    midiBuffer.ensureSize (midiBufferBytes);
    chunkMidi.ensureSize (midiBufferBytes);
}

AudioEngine::~AudioEngine()
{
    // O dono deve ter removido este callback do AudioDeviceManager antes.
    for (auto& slot : instruments)
        if (slot.plugin != nullptr)
            slot.plugin->releaseResources();
}

namespace
{
    int maxInstrumentLatency (const bool* recorded, const int* pluginLatency, const tl::SourceKind* kinds) noexcept
    {
        int latency = 0;
        for (int i = 0; i < tl::maxTracks; ++i)
            if (recorded[i] && kinds[i] == tl::SourceKind::instrument)
                latency = juce::jmax (latency, pluginLatency[i]);
        return latency;
    }

    void recordedSlots (const RecordTargets& t, bool* recorded) noexcept
    {
        for (int i = 0; i < tl::maxTracks; ++i)
            recorded[i] = t.trackWriters[i] != nullptr;
    }
}

int maxRecordedInstrumentLatency (const RecordTargets& t, const tl::SourceKind* kinds) noexcept
{
    bool recorded[tl::maxTracks];
    recordedSlots (t, recorded);
    return maxInstrumentLatency (recorded, t.pluginLatency, kinds);
}

int recordSkipFor (const bool* recorded, const int* pluginLatency, int inputCompensation,
                   const tl::SourceKind* kinds, int slot) noexcept
{
    if (! juce::isPositiveAndBelow (slot, tl::maxTracks))
        return 0;
    switch (kinds[slot])
    {
        case tl::SourceKind::instrument: return juce::jmax (0, pluginLatency[slot]);
        case tl::SourceKind::input:      return juce::jmax (0, inputCompensation) + maxInstrumentLatency (recorded, pluginLatency, kinds);
        case tl::SourceKind::app:
        case tl::SourceKind::none:       break;
    }
    return maxInstrumentLatency (recorded, pluginLatency, kinds);
}

int recordSkipFor (const RecordTargets& t, const tl::SourceKind* kinds, int slot) noexcept
{
    bool recorded[tl::maxTracks];
    recordedSlots (t, recorded);
    return recordSkipFor (recorded, t.pluginLatency, t.inputCompensation, kinds, slot);
}

// ---------------------------------------------------------------------------
// Thread de mensagens
// ---------------------------------------------------------------------------

std::unique_ptr<juce::AudioPluginInstance> AudioEngine::setTrackInstrument (int slotIndex,
                                                                           std::unique_ptr<juce::AudioPluginInstance> newPlugin)
{
    if (! juce::isPositiveAndBelow (slotIndex, tl::maxTracks))
        return newPlugin;

    auto& slot = instruments[slotIndex];
    const auto sr = sampleRate.load();
    const auto bs = blockSize.load();

    // Prepara antes de publicar: a thread de áudio ainda não enxerga o plugin novo.
    if (newPlugin != nullptr)
        newPlugin->setPlayHead (&engineHead);   // BPM, compasso e posição do transporte
    if (newPlugin != nullptr && deviceRunning.load() && sr > 0.0 && bs > 0)
        preparePlugin (*newPlugin, sr, bs);

    std::unique_ptr<juce::AudioPluginInstance> old;

    {
        // A thread de áudio só faz tryLock: segurar aqui nunca a faz esperar (só cala este slot).
        const juce::SpinLock::ScopedLockType lock (slot.lock);
        old = std::move (slot.plugin);
        slot.plugin = std::move (newPlugin);
        allocateSlotBuffer (slot, juce::jmax (bs, 512));
    }

    if (old != nullptr)
    {
        old->releaseResources();
        old->setPlayHead (nullptr);
    }

    return old;
}

juce::Optional<juce::AudioPlayHead::PositionInfo> AudioEngine::EnginePlayHead::getPosition() const
{
    const auto state = engine.getTransportState();
    const double bpm = engine.tempoBpm.load (std::memory_order_relaxed);
    const double sr = engine.sampleRate.load (std::memory_order_relaxed);
    const auto samples = (std::int64_t) engine.playhead.load (std::memory_order_relaxed);

    PositionInfo info;
    info.setBpm (bpm);
    info.setTimeSignature (juce::AudioPlayHead::TimeSignature { engine.beatsPerBar.load (std::memory_order_relaxed), 4 });
    info.setTimeInSamples (samples);
    if (sr > 0.0)
    {
        info.setTimeInSeconds ((double) samples / sr);
        info.setPpqPosition ((double) samples / sr * bpm / 60.0);
    }
    info.setIsPlaying (state == TransportState::playing || state == TransportState::recording);
    info.setIsRecording (state == TransportState::recording);
    return info;
}

juce::AudioPluginInstance* AudioEngine::getTrackInstrument (int slot) const noexcept
{
    return juce::isPositiveAndBelow (slot, tl::maxTracks) ? instruments[slot].plugin.get() : nullptr;
}

void AudioEngine::setTrackMidiInput (int slot, int device) noexcept
{
    if (! juce::isPositiveAndBelow (slot, tl::maxTracks))
        return;
    auto& s = instruments[slot];
    const int value = device >= 0 && device <= maxMidiInputs ? device : -1;
    const int previous = s.midiInput.exchange (value);
    if (previous >= 0 && previous != value)   // escutava algo: o note-off das notas seguradas não chega mais
        s.panicRequest.store (true);
}

void AudioEngine::setTrackBlockedNoteChannels (int slot, std::uint16_t channelMask) noexcept
{
    if (! juce::isPositiveAndBelow (slot, tl::maxTracks))
        return;
    auto& s = instruments[slot];
    if (s.blockedNoteChannels.exchange (channelMask) != channelMask)
        s.panicRequest.store (true);   // note-off de nota já segurada não chegaria mais
}

void AudioEngine::setTrackMapping (int slot, const MappingTable& table) noexcept
{
    if (! juce::isPositiveAndBelow (slot, tl::maxTracks))
        return;
    auto& s = instruments[slot];
    const auto current = s.mapping.load();   // só esta thread escreve: leitura estável
    if (std::memcmp (&current, &table, sizeof (MappingTable)) == 0)
        return;
    s.mapping.store (table);   // SeqLock: um escritor (thread de mensagens)
    s.panicRequest.store (true);
}

int AudioEngine::getTrackLatency (int slot) const noexcept
{
    // O plugin só muda na thread de mensagens (quem chama): ler sem lock é seguro.
    const auto* p = getTrackInstrument (slot);
    return p != nullptr ? juce::jmax (0, p->getLatencySamples()) : 0;
}

void AudioEngine::panic()
{
    panicRequested.store (true);
}

static MidiEvent drumNote (int note, int velocity, bool on) noexcept
{
    MidiEvent e;
    e.size = 3;
    e.data[0] = on ? 0x99 : 0x89; // canal 10
    e.data[1] = (std::uint8_t) juce::jlimit (0, 127, note);
    e.data[2] = (std::uint8_t) (on ? juce::jlimit (1, 127, velocity) : 0);
    e.timeSec = juce::Time::getMillisecondCounterHiRes() * 0.001;
    return e;
}

void AudioEngine::playNote (int note, int velocity, bool on) noexcept
{
    pushUiMidi (drumNote (note, velocity, on));
}

void AudioEngine::auditionNote (int note, int velocity, bool on) noexcept
{
    auto e = drumNote (note, velocity, on);
    e.audition = true;
    pushUiMidi (e);
}

void AudioEngine::pushTargetedMessage (int slot, int status, int data1, int data2) noexcept
{
    if (! juce::isPositiveAndBelow (slot, tl::maxTracks))
        return;
    MidiEvent e;
    e.size = 3;
    e.data[0] = (std::uint8_t) status;
    e.data[1] = (std::uint8_t) juce::jlimit (0, 127, data1);
    e.data[2] = (std::uint8_t) juce::jlimit (0, 127, data2);
    e.timeSec = juce::Time::getMillisecondCounterHiRes() * 0.001;
    e.targetSlot = (std::int8_t) slot;
    pushUiMidi (e);
}

void AudioEngine::pushTargetedNote (int slot, int note, int velocity, bool on) noexcept
{
    pushTargetedMessage (slot, on ? 0x90 : 0x80, note, on ? juce::jlimit (1, 127, velocity) : 0);
}

void AudioEngine::preparePlugin (juce::AudioPluginInstance& p, double sr, int bs)
{
    p.setNonRealtime (false);
    p.setRateAndBufferSizeDetails (sr, bs);
    p.prepareToPlay (sr, bs);
}

void AudioEngine::allocateSlotBuffer (InstrumentSlot& slot, int bs)
{
    int channels = 2;

    if (slot.plugin != nullptr)
        channels = juce::jmax (2, slot.plugin->getTotalNumInputChannels(), slot.plugin->getTotalNumOutputChannels());

    slot.buffer.setSize (channels, bs, false, true, false);
    slot.bufferChannels = channels;
}

// ---------------------------------------------------------------------------
// Ciclo de vida do dispositivo (chamado fora da thread de áudio, com o stream parado)
// ---------------------------------------------------------------------------

void AudioEngine::audioDeviceAboutToStart (juce::AudioIODevice* device)
{
    const auto sr = device->getCurrentSampleRate();
    const auto bs = device->getCurrentBufferSizeSamples();

    sampleRate.store (sr);
    blockSize.store (bs);
    for (auto& slot : instruments)
    {
        const juce::SpinLock::ScopedLockType lock (slot.lock);
        allocateSlotBuffer (slot, bs);
        if (slot.plugin != nullptr)
            preparePlugin (*slot.plugin, sr, bs);
        slot.wasActive = false;
        slot.rendered = false;
    }

    midiBuffer.clear();
    chunkMidi.clear();

    // Mixer: barramento estéreo com folga (o ASIO sempre entrega o mesmo tamanho de bloco). Os barramentos dos
    // slots ficam aqui (e não em allocateSlotBuffer, que o setTrackInstrument chama com o áudio rodando).
    const int busSamples = juce::jmax (bs, 4096);
    mixBus.setSize (2, busSamples, false, true, false);
    slotBus.setSize (2 * tl::maxTracks, busSamples, false, true, false);
    instrumentBus.setSize (2 * tl::maxTracks, busSamples, false, true, false);
    timelineRendered = false;

    // Programas: resamplers e buffer alocados aqui (o stream de áudio ainda não começou).
    appChunk = juce::jmax (bs, 512);
    for (auto& r : appResamplers)
        r.prepare (sr, appChunk);
    appBuffer.setSize (2 * maxAppSources, busSamples, false, true, false);
    numDeviceInputs.store (device->getActiveInputChannels().countNumberOfSetBits());

    // Metrônomo: dois cliques curtos (tempo 1 mais agudo), sintetizados uma vez aqui.
    clickLength = clickLengthFor (sr);
    makeClick (clickAccent, sr, clickAccentHz, clickAccentLevel);
    makeClick (clickBeat, sr, clickBeatHz, clickBeatLevel);
    clickData = nullptr;
    metroSamplesPerBeat = 0.0;

    looper.prepare (sr, busSamples);
    practice.prepare (sr, busSamples);

    deviceRunning.store (true);
}

void AudioEngine::audioDeviceStopped()
{
    deviceRunning.store (false);
    looper.deviceStopped();
    practice.deviceStopped();

    // O stream parou: a thread de áudio não roda mais, então dá para encerrar o transporte daqui.
    const int pending = pendingRequest.exchange (reqNone);
    if (getTransportState() != TransportState::idle || pending == reqRecord || pending == reqPlay)
        endTransport();

    for (auto& slot : instruments)
    {
        const juce::SpinLock::ScopedLockType lock (slot.lock);
        if (slot.plugin != nullptr)
            slot.plugin->releaseResources();
    }
}

// ---------------------------------------------------------------------------
// Thread de áudio
// ---------------------------------------------------------------------------

void AudioEngine::collectMidi (int numSamples, double blockStartSec)
{
    const auto sr = sampleRate.load (std::memory_order_relaxed);
    const bool steady = midiTiming.load (std::memory_order_relaxed) == (int) MidiTiming::steady;

    if (panicRequested.exchange (false))
        for (auto& slot : instruments)
            slot.panicPending = true;   // chega a todos os instrumentos (na próxima vez que cada um rodar)

    numBlockMidi = 0;
    const auto drain = [&] (auto& queue)
    {
        MidiEvent e;
        while (queue.pop (e))
        {
            if (numBlockMidi >= maxBlockMidi)
            {
                droppedMidi.fetch_add (1, std::memory_order_relaxed);
                continue;
            }

            int offset = 0;

            if (steady)
            {
                // Atraso fixo de 1 bloco: o evento cai na mesma posição relativa em que chegou,
                // então o ritmo fica exato (sem a oscilação de até 1 buffer do modo rápido).
                offset = (int) std::floor ((e.timeSec - blockStartSec) * sr);
                offset = juce::jlimit (0, numSamples - 1, offset);
            }

            auto& m = blockMidi[numBlockMidi++];
            m.size = e.size;
            m.device = e.device;
            m.audition = e.audition;
            m.targetSlot = e.targetSlot;
            m.offset = offset;
            for (int i = 0; i < 3; ++i)
                m.data[i] = e.data[i];
        }
    };

    drain (midiQueue);
    drain (uiMidiQueue);
}

void AudioEngine::audioDeviceIOCallbackWithContext (const float* const* inputs, int numInputs,
                                                    float* const* outputs, int numOutputs,
                                                    int numSamplesIn, const juce::AudioIODeviceCallbackContext&)
{
    for (int ch = 0; ch < numOutputs; ++ch)
        if (outputs[ch] != nullptr)
            juce::FloatVectorOperations::clear (outputs[ch], numSamplesIn);

    const auto sr = sampleRate.load (std::memory_order_relaxed);
    const int numSamples = juce::jmin (numSamplesIn, mixBus.getNumSamples());
    if (sr <= 0.0 || numSamples <= 0)
        return;

    applyTransportRequest (numSamples);
    if (getTransportState() == TransportState::countIn && countInRemaining <= 0)
        beginRecording(); // a contagem acabou exatamente no começo deste bloco
    snapshotTracks();
    mixBus.clear (0, numSamples);

    // Início "virtual" deste bloco = agora menos a duração de um bloco (usado no modo estável).
    const double nowSec = juce::Time::getMillisecondCounterHiRes() * 0.001;
    const double blockStartSec = nowSec - numSamples / sr;

    collectMidi (numSamples, blockStartSec);
    renderInstruments (numSamples);
    processApps (numSamples);
    recordTracks (inputs, numInputs, numSamples);
    renderTimeline (numSamples);
    mixTracks (inputs, numInputs, numSamples);
    practice.render (mixBus, numSamples);
    renderLooper (inputs, numInputs, numSamples);
    renderMetronome (numSamples);
    processMaster (outputs, numOutputs, numSamples);
    advanceTransport (numSamples);
}

void AudioEngine::renderTimeline (int numSamples) noexcept
{
    timelineRendered = false;
    const auto state = getTransportState();
    if (state != TransportState::playing && state != TransportState::recording)
        return;

    // seq_cst nos dois lados (como nos programas): setTimelinePlayer espera este render terminar.
    timelineInUse.store (true);
    if (auto* p = timelinePlayer.load())
    {
        p->render (slotBus, numSamples); // só o que você ouve: a timeline nunca vai para a gravação
        timelineRendered = true;
    }
    timelineInUse.store (false);
}

void AudioEngine::advanceTransport (int numSamples) noexcept
{
    sampleCounter += (std::uint64_t) numSamples;
    const auto state = getTransportState();

    if (state == TransportState::countIn)
    {
        countInRemaining -= numSamples;
        metroPos += numSamples;
        return;
    }

    if (state == TransportState::idle)
    {
        metroPos += numSamples;
        return;
    }

    transportPosition.store (sampleCounter - transportStart, std::memory_order_relaxed);

    // Loop: mesma regra e mesmos valores do TimelinePlayer::writeChunk (copiados no início do transporte).
    auto next = playPos + numSamples;
    if (transportLoopOn)
    {
        const auto ls = transportLoopStart, le = transportLoopEnd;
        if (le > ls && playPos < le && next >= le)
            next = ls + (next - le) % (le - ls);
    }
    playPos = next;
    playhead.store (playPos, std::memory_order_relaxed);
    metroPos = playPos;
}

void AudioEngine::storePeak (std::atomic<float>& target, float value) noexcept
{
    float current = target.load (std::memory_order_relaxed);
    while (value > current && ! target.compare_exchange_weak (current, value, std::memory_order_relaxed)) {}
}

void AudioEngine::snapshotTracks() noexcept
{
    bool anySolo = false;
    for (auto& t : trackChannels)
        anySolo = anySolo || t.solo.load (std::memory_order_relaxed);

    for (int i = 0; i < tl::maxTracks; ++i)
    {
        const auto& t = trackChannels[i];
        auto& b = trackBlocks[i];
        const bool audible = ! t.mute.load (std::memory_order_relaxed)
                          && (! anySolo || t.solo.load (std::memory_order_relaxed));
        b.gain = audible ? t.gain.load (std::memory_order_relaxed) : 0.0f;
        b.source = t.source.load();
        b.live = t.monitor.load (std::memory_order_relaxed) && b.source.kind != tl::SourceKind::none;
        b.armed = t.armed.load (std::memory_order_relaxed) && b.source.kind != tl::SourceKind::none;
    }

    const int slot = looper.recordSlotForBlock();
    looperRecordSlot = juce::isPositiveAndBelow (slot, tl::maxTracks) ? slot : -1;
}

void AudioEngine::renderInstruments (int numSamples) noexcept
{
    const bool recording = getTransportState() == TransportState::recording;
    const int practiceSlot = practice.getPlayerSlot();

    for (int i = 0; i < tl::maxTracks; ++i)
    {
        auto& slot = instruments[i];
        const auto& b = trackBlocks[i];
        slot.rendered = false;
        if (slot.panicRequest.exchange (false))
            slot.panicPending = true;

        // Roda com "ouvir" ou armado (ou gravando este slot); parado, perde o que estiver soando.
        const bool recordingThis = recording && activeTrackWriters[i] != nullptr
                                && recordSources[i].kind == tl::SourceKind::instrument;
        const bool active = recordingThis
                         || (b.source.kind == tl::SourceKind::instrument && (b.live || b.armed || i == looperRecordSlot));
        if (! active)
        {
            if (slot.wasActive)
                slot.panicPending = true;   // nota segurada quando parou de rodar não fica presa ao voltar
            slot.wasActive = false;
            continue;
        }
        slot.wasActive = true;

        const int device = slot.midiInput.load (std::memory_order_relaxed);
        const bool audition = auditionSlot.load (std::memory_order_relaxed) == i;
        // Notas de "testar" só vão ao slot em audição; o resto, ao slot que escuta o dispositivo.
        const auto blocked = (unsigned) slot.blockedNoteChannels.load (std::memory_order_relaxed);
        const auto receives = [device, audition, i, blocked] (const BlockMidi& m)
        {
            if (m.targetSlot >= 0)   // nota da tela Tocar: só o slot endereçado
                return (int) m.targetSlot == i;
            if (m.audition)
                return audition;
            if ((int) m.device != device)
                return false;
            const int status = m.data[0] & 0xF0;
            return m.device == 0 || (status != 0x80 && status != 0x90) || (blocked & (1u << (m.data[0] & 0x0F))) == 0;
        };
        const juce::SpinLock::ScopedTryLockType lock (slot.lock);
        if (! lock.isLocked())
        {
            skippedBlocks.fetch_add (1, std::memory_order_relaxed);   // trocando o instrumento: silêncio
            for (int k = 0; k < numBlockMidi; ++k)
                if (receives (blockMidi[k]))
                {
                    slot.panicPending = true;   // perdeu MIDI (talvez um note-off) do seu dispositivo
                    break;
                }
            continue;
        }
        const int maxChunk = slot.buffer.getNumSamples();
        if (slot.plugin == nullptr || maxChunk <= 0)
            continue;

        // MIDI do dispositivo que o slot escuta, pelo mapeamento do slot (descartados ficam fora).
        midiBuffer.clear();
        if (slot.panicPending)
        {
            for (int ch = 1; ch <= 16; ++ch)
            {
                midiBuffer.addEvent (juce::MidiMessage::allSoundOff (ch), 0);
                midiBuffer.addEvent (juce::MidiMessage::allNotesOff (ch), 0);
            }
            slot.panicPending = false;
        }
        if (numBlockMidi > 0)   // receives() filtra: dispositivo, audição ou nota endereçada
        {
            const auto mapping = slot.mapping.load();
            for (int k = 0; k < numBlockMidi; ++k)
            {
                const auto& m = blockMidi[k];
                if (! receives (m))
                    continue;
                MidiEvent e;
                e.size = m.size;
                for (int j = 0; j < 3; ++j)
                    e.data[j] = m.data[j];
                // Dispositivo 0 ("testar" incluído) já vem com a nota do instrumento.
                if (m.device == 0 || mapping.apply (e))
                    midiBuffer.addEvent (e.data, (int) e.size, m.offset);
            }
        }

        if (i == practiceSlot)
            practice.capture (midiBuffer, numSamples);   // notas do jogador (posição na música marcada no render)

        instrumentBus.clear (2 * i, 0, numSamples);
        instrumentBus.clear (2 * i + 1, 0, numSamples);
        slot.rendered = true;
        for (int start = 0; start < numSamples; start += maxChunk)
            renderChunk (i, start, juce::jmin (maxChunk, numSamples - start));
    }
}

void AudioEngine::renderChunk (int slotIndex, int start, int len)
{
    auto& slot = instruments[slotIndex];
    auto& p = *slot.plugin;

    // Mesmo lock que o AudioProcessorPlayer usa, mas sem esperar.
    const juce::ScopedTryLock processorLock (p.getCallbackLock());
    if (! processorLock.isLocked() || p.isSuspended())
    {
        if (! midiBuffer.isEmpty())
            slot.panicPending = true;   // o MIDI deste bloco (talvez um note-off) se perdeu
        return;   // o slot segue em silêncio neste trecho
    }

    chunkMidi.clear();
    chunkMidi.addEvents (midiBuffer, start, len, -start);
    captureRecordedMidi (slotIndex, start); // antes do processBlock: o plugin pode reescrever o buffer de MIDI

    slot.buffer.setSize (slot.bufferChannels, len, false, false, true); // sem realocar
    slot.buffer.clear();
    p.processBlock (slot.buffer, chunkMidi);

    const int pluginOuts = juce::jmin (p.getTotalNumOutputChannels(), slot.bufferChannels);
    const float* left  = pluginOuts > 0 ? slot.buffer.getReadPointer (0) : nullptr;
    const float* right = pluginOuts > 1 ? slot.buffer.getReadPointer (1) : left;

    if (left == nullptr)
        return;

    // Saída crua do plugin (o volume só afeta o que você ouve): é a origem ao vivo do slot.
    juce::FloatVectorOperations::copy (instrumentBus.getWritePointer (2 * slotIndex, start), left, len);
    juce::FloatVectorOperations::copy (instrumentBus.getWritePointer (2 * slotIndex + 1, start), right, len);
}

// ---------------------------------------------------------------------------
// Transporte: pedidos (thread de mensagens)
// ---------------------------------------------------------------------------

bool AudioEngine::sampleRateMatches() const noexcept
{
    const int expected = expectedSampleRate.load();
    const double sr = sampleRate.load();
    return expected <= 0 || sr <= 0.0 || juce::roundToInt (sr) == expected;
}

bool AudioEngine::requestRecord (const RecordTargets& targets)
{
    if (getTransportState() != TransportState::idle || pendingRequest.load() != reqNone || ! sampleRateMatches())
        return false;

    requestedTargets = targets;
    for (auto& latency : requestedTargets.pluginLatency)
        latency = juce::jmax (0, latency);
    requestedTargets.inputCompensation = juce::jmax (0, targets.inputCompensation);
    requestedTargets.timelineStart = juce::jmax ((tl::SamplePos) 0, targets.timelineStart);
    if (auto* p = timelinePlayer.load())
    {
        p->setTransportLoop (0, 0, false);                 // a gravação nunca dá a volta
        if (! p->cue (requestedTargets.timelineStart))     // transporte parado: nenhum render em andamento
            return false;
    }
    playhead.store (requestedTargets.timelineStart);
    transportOrigin.store (requestedTargets.timelineStart);
    resourcesReleased.store (false);
    pendingRequest.store (reqRecord, std::memory_order_release);
    return true;
}

bool AudioEngine::requestPlayFrom (tl::SamplePos start)
{
    if (getTransportState() != TransportState::idle || pendingRequest.load() != reqNone || ! sampleRateMatches())
        return false;

    requestedPlayStart = juce::jmax ((tl::SamplePos) 0, start);
    requestedLoopStart = loopStart.load();
    requestedLoopEnd = loopEnd.load();
    requestedLoopOn = loopOn.load();
    if (auto* p = timelinePlayer.load())
    {
        p->setTransportLoop (requestedLoopStart, requestedLoopEnd, requestedLoopOn);
        if (! p->cue (requestedPlayStart))
            return false;
    }
    playhead.store (requestedPlayStart);
    transportOrigin.store (requestedPlayStart);
    resourcesReleased.store (false);
    pendingRequest.store (reqPlay, std::memory_order_release);
    return true;
}

bool AudioEngine::playbackReachedEnd (tl::SamplePos end) const noexcept
{
    if (getTransportState() != TransportState::playing || transportOrigin.load() >= end)
        return false;
    const auto pos = playhead.load (std::memory_order_relaxed);
    // requestedLoop* só muda em requestPlayFrom (thread de mensagens): é o loop desta reprodução.
    if (requestedLoopOn && requestedLoopEnd > requestedLoopStart && pos >= requestedLoopStart && pos < requestedLoopEnd)
        return false;
    return pos >= end;
}

void AudioEngine::setPlayhead (tl::SamplePos pos) noexcept
{
    if (getTransportState() == TransportState::idle && pendingRequest.load() == reqNone)
        playhead.store (juce::jmax ((tl::SamplePos) 0, pos));
}

void AudioEngine::setLoop (tl::SamplePos start, tl::SamplePos end, bool on) noexcept
{
    loopStart.store (start);
    loopEnd.store (end);
    loopOn.store (on);
}

void AudioEngine::setTimelinePlayer (TimelinePlayer* player) noexcept
{
    // Padrão de Dekker (seq_cst), igual ao setAppStream: depois deste laço, a thread de áudio ou já
    // viu o ponteiro novo, ou saiu do render do anterior.
    timelinePlayer.store (player);
    while (timelineInUse.load())
        std::this_thread::yield();
}

void AudioEngine::requestStop() noexcept
{
    const int previous = pendingRequest.exchange (reqStop, std::memory_order_acq_rel);

    // Gravar/tocar pedido mas ainda não aplicado: nunca começou, os recursos já podem ser liberados.
    if (previous == reqRecord || previous == reqPlay)
        resourcesReleased.store (true, std::memory_order_release);
}

// ---------------------------------------------------------------------------
// Transporte: thread de áudio
// ---------------------------------------------------------------------------

void AudioEngine::applyTransportRequest (int numSamples)
{
    const int request = pendingRequest.exchange (reqNone, std::memory_order_acquire);
    if (request == reqNone)
        return;

    const auto state = getTransportState();

    if (request == reqStop)
    {
        if (state != TransportState::idle)
            endTransport();
        return;
    }

    if (state != TransportState::idle)
    {
        resourcesReleased.store (true, std::memory_order_release); // pedido recusado: devolve os recursos
        return;
    }

    transportPosition.store (0, std::memory_order_relaxed);

    if (request == reqRecord)
    {
        const int beats = requestedTargets.countInBeats;
        const double sr = sampleRate.load (std::memory_order_relaxed);

        if (beats > 0 && sr > 0.0)
        {
            // A contagem é arredondada para blocos inteiros: a gravação começa no início de um bloco,
            // exatamente no tempo 0. O primeiro clique da contagem cai um pouco depois deste bloco começar.
            const double spb = 60.0 * sr / tempoBpm.load (std::memory_order_relaxed);
            const auto samples = (std::int64_t) std::ceil (beats * spb);
            const auto blocks = (samples + numSamples - 1) / numSamples;
            countInRemaining = blocks * numSamples;
            metroSamplesPerBeat = spb;
            metroPos = requestedTargets.timelineStart - countInRemaining;
            playhead.store (requestedTargets.timelineStart, std::memory_order_relaxed);
            transportState.store ((int) TransportState::countIn, std::memory_order_release);
        }
        else
        {
            beginRecording();
        }
    }
    else if (request == reqPlay)
    {
        transportStart = sampleCounter;
        playPos = requestedPlayStart;
        transportLoopStart = requestedLoopStart;
        transportLoopEnd = requestedLoopEnd;
        transportLoopOn = requestedLoopOn;
        playhead.store (playPos, std::memory_order_relaxed);
        metroPos = playPos; // o metrônomo segue a timeline: tempo 1 na amostra 0 do projeto
        if (auto* p = timelinePlayer.load())
            p->setRunning (true);
        transportState.store ((int) TransportState::playing, std::memory_order_release);
    }
}

void AudioEngine::beginRecording() noexcept
{
    const auto& t = requestedTargets;
    transportStart = sampleCounter;
    transportPosition.store (0, std::memory_order_relaxed);
    playPos = t.timelineStart;
    transportLoopOn = false;
    playhead.store (playPos, std::memory_order_relaxed);
    metroPos = playPos;
    countInRemaining = 0;
    if (auto* p = timelinePlayer.load())
        p->setRunning (true); // depois da contagem, no mesmo bloco em que a gravação começa
    // Origem de cada faixa travada aqui: trocar a origem no meio não muda o que vai para o arquivo.
    for (int i = 0; i < tl::maxTracks; ++i)
    {
        activeTrackWriters[i] = t.trackWriters[i];
        recordSources[i] = trackChannels[i].source.load();
    }
    tl::SourceKind kinds[tl::maxTracks];
    for (int i = 0; i < tl::maxTracks; ++i)
        kinds[i] = recordSources[i].kind;
    for (int i = 0; i < tl::maxTracks; ++i)
        recordSkipRemaining[i] = recordSkipFor (t, kinds, i);
    transportState.store ((int) TransportState::recording, std::memory_order_release);
}

void AudioEngine::renderMetronome (int numSamples) noexcept
{
    const double sr = sampleRate.load (std::memory_order_relaxed);
    if (sr <= 0.0 || clickLength <= 0)
        return;

    // O jogo do Praticar tem o próprio relógio e cliques: o metrônomo global fica mudo.
    if (practice.isPlaying())
    {
        metroWasAudible = false;
        clickData = nullptr;
        return;
    }

    const bool audible = isMetronomeAudible();
    const double spb = 60.0 * sr / tempoBpm.load (std::memory_order_relaxed);
    const bool idle = getTransportState() == TransportState::idle;
    // Timeline parada e looper tocando: a grade é o relógio do looper (tempo 1 na âncora). A timeline manda quando anda.
    // Com a timeline tocando, só a contagem do looper (metrônomo desligado) segue o relógio do looper.
    const auto countInEnd = looper.countInEnd();
    const bool looperCountIn = ! audible && looper.blockPlaying() && countInEnd >= 0 && looper.blockClock() < countInEnd;
    const bool followLooper = looperCountIn || (idle && looper.blockPlaying());
    // Contagem do primeiro loop: clica (mesmo com o metrônomo desligado) só nos tempos antes do fim da contagem.
    const std::int64_t clickLimit = looperCountIn ? countInEnd - looper.blockAnchor() : std::numeric_limits<std::int64_t>::max();

    if (audible && ! metroWasAudible && idle && ! followLooper)
        metroPos = 0; // acabou de ligar: o primeiro clique sai na hora
    metroWasAudible = audible;

    // Mudou o andamento parado: mantém a fase dentro do tempo (sem clique extra nem salto). Tocando ou
    // gravando a grade é a da timeline (metroPos = cursor); na contagem o fim tem de cair no cursor.
    if (followLooper)
        metroPos = looper.blockClock() - looper.blockAnchor();
    else if (metroSamplesPerBeat > 0.0 && spb != metroSamplesPerBeat && idle)
        metroPos = (std::int64_t) std::llround ((double) metroPos * spb / metroSamplesPerBeat);
    metroSamplesPerBeat = spb;

    // Tempos que caem neste bloco: [metroPos, metroPos + numSamples).
    constexpr int maxTriggers = 16;
    int triggerAt[maxTriggers];
    bool triggerAccent[maxTriggers];
    int numTriggers = 0;
    const int bpb = beatsPerBar.load (std::memory_order_relaxed);
    const auto blockEnd = metroPos + numSamples;

    for (auto beat = (std::int64_t) std::floor ((double) metroPos / spb) - 1;; ++beat)
    {
        const auto at = (std::int64_t) std::llround ((double) beat * spb);
        if (at < metroPos)
            continue;
        if (at >= blockEnd)
            break;

        metronomeBeat.store (beat, std::memory_order_relaxed);
        if (numTriggers < maxTriggers && at < clickLimit)
        {
            triggerAt[numTriggers] = (int) (at - metroPos);
            triggerAccent[numTriggers] = ((beat % bpb) + bpb) % bpb == 0;
            ++numTriggers;
        }
    }

    if (! audible && ! looperCountIn)
    {
        clickData = nullptr;
        return;
    }

    const float gain = metronomeGain.load (std::memory_order_relaxed);
    float* l = mixBus.getWritePointer (0);
    float* r = mixBus.getWritePointer (1);

    for (int i = 0, next = 0; i < numSamples; ++i)
    {
        if (next < numTriggers && triggerAt[next] == i)
        {
            clickData = triggerAccent[next] ? clickAccent.getReadPointer (0) : clickBeat.getReadPointer (0);
            clickPos = 0;
            ++next;
        }

        if (clickData != nullptr)
        {
            const float v = clickData[clickPos] * gain;
            l[i] += v;
            r[i] += v;
            if (++clickPos >= clickLength)
                clickData = nullptr;
        }
    }
}

void AudioEngine::renderLooper (const float* const* inputs, int numInputs, int numSamples) noexcept
{
    // Origem do looper = a mesma origem ao vivo antes do fader que a gravação da faixa usa (o descarte de
    // começo da faixa vira atraso fixo no relógio da fila; ver LooperEngine::setRecordSource).
    const float* channels[2] {};
    int numChannels = 0;
    if (looperRecordSlot >= 0)
    {
        liveSignal (looperRecordSlot, trackBlocks[looperRecordSlot].source, inputs, numInputs, channels[0], channels[1]);
        numChannels = 2;   // indisponível: grava silêncio (mantém o alinhamento)
    }
    looper.render (mixBus, numSamples, channels[0] != nullptr ? channels : nullptr, numChannels);
}

void AudioEngine::endTransport()
{
    for (auto& w : activeTrackWriters)
        w = nullptr;
    if (auto* p = timelinePlayer.load())
        p->setRunning (false);
    playhead.store (transportOrigin.load (std::memory_order_relaxed), std::memory_order_relaxed);   // como o Audacity
    transportState.store ((int) TransportState::idle, std::memory_order_release);
    resourcesReleased.store (true, std::memory_order_release);
}

void AudioEngine::captureRecordedMidi (int slot, int chunkStart)
{
    if (getTransportState() != TransportState::recording || activeTrackWriters[slot] == nullptr
        || recordSources[slot].kind != tl::SourceKind::instrument)
        return;

    const std::uint64_t base = (sampleCounter - transportStart) + (std::uint64_t) chunkStart;

    for (const auto metadata : chunkMidi)
    {
        if (metadata.numBytes < 1 || metadata.numBytes > 3)
            continue;

        TimedMidi e;
        e.samplePos = base + (std::uint64_t) metadata.samplePosition;
        e.size = (std::uint8_t) metadata.numBytes;
        e.slot = (std::uint8_t) slot;
        for (int i = 0; i < metadata.numBytes; ++i)
            e.data[i] = metadata.data[i];

        if (! recordedMidi.push (e))
            recordedMidiDropped.fetch_add (1, std::memory_order_relaxed);
    }
}

void AudioEngine::setTrackSource (int slot, const LiveSource& src) noexcept
{
    if (! juce::isPositiveAndBelow (slot, tl::maxTracks))
        return;
    trackChannels[slot].source.store (src);   // SeqLock: um escritor (thread de mensagens)
}

void AudioEngine::setTrackGain (int slot, float linear) noexcept
{
    if (juce::isPositiveAndBelow (slot, tl::maxTracks))
        trackChannels[slot].gain.store (linear);
}

void AudioEngine::setTrackMute (int slot, bool m) noexcept
{
    if (juce::isPositiveAndBelow (slot, tl::maxTracks))
        trackChannels[slot].mute.store (m);
}

void AudioEngine::setTrackSolo (int slot, bool s) noexcept
{
    if (juce::isPositiveAndBelow (slot, tl::maxTracks))
        trackChannels[slot].solo.store (s);
}

void AudioEngine::setTrackMonitor (int slot, bool on) noexcept
{
    if (juce::isPositiveAndBelow (slot, tl::maxTracks))
        trackChannels[slot].monitor.store (on);
}

void AudioEngine::setTrackArmed (int slot, bool on) noexcept
{
    if (juce::isPositiveAndBelow (slot, tl::maxTracks))
        trackChannels[slot].armed.store (on);
}

float AudioEngine::takeTrackPeak (int slot) noexcept
{
    return juce::isPositiveAndBelow (slot, tl::maxTracks) ? trackChannels[slot].peak.exchange (0.0f) : 0.0f;
}

bool AudioEngine::takeTrackClip (int slot) noexcept
{
    return juce::isPositiveAndBelow (slot, tl::maxTracks) && trackChannels[slot].clip.exchange (false);
}

void AudioEngine::setAppStream (int appSlot, LoopbackStream* stream) noexcept
{
    if (! juce::isPositiveAndBelow (appSlot, maxAppSources))
        return;
    // seq_cst nos dois lados (padrão de Dekker): depois deste laço, a thread de áudio ou já viu o
    // ponteiro novo, ou terminou de usar o antigo.
    appStreams[appSlot].store (stream);
    while (appInUse[appSlot].load())
        std::this_thread::yield();
    appResamplers[appSlot].requestReset();
}

const DriftResampler& AudioEngine::getAppResampler (int appSlot) const noexcept
{
    jassert (juce::isPositiveAndBelow (appSlot, maxAppSources));
    return appResamplers[juce::jlimit (0, maxAppSources - 1, appSlot)];
}

void AudioEngine::processApps (int numSamples) noexcept
{
    if (appChunk <= 0 || appBuffer.getNumSamples() < numSamples)
        return;

    // O bloco inteiro fica em appBuffer: quem ouve/grava são os canais de faixa com origem programa.
    for (int k = 0; k < maxAppSources; ++k)
    {
        for (int start = 0; start < numSamples; start += appChunk)
        {
            const int len = juce::jmin (appChunk, numSamples - start);
            appInUse[k].store (true);
            appResamplers[k].process (appStreams[k].load(), appBuffer.getWritePointer (2 * k, start),
                                      appBuffer.getWritePointer (2 * k + 1, start), len);   // sem stream: silêncio
            appInUse[k].store (false);
        }
    }
}

void AudioEngine::liveSignal (int slot, const LiveSource& src, const float* const* inputs, int numInputs,
                              const float*& left, const float*& right) const noexcept
{
    left = right = nullptr;
    const auto inputAt = [&] (int ch) -> const float*
    {
        return (inputs != nullptr && ch >= 0 && ch < numInputs) ? inputs[ch] : nullptr;
    };

    switch (src.kind)
    {
        case tl::SourceKind::input:
            left = inputAt (src.left);
            right = left == nullptr ? nullptr : (src.right < 0 ? left : inputAt (src.right));   // mono: igual nos dois lados
            if (right == nullptr)
                left = nullptr;   // par estéreo com um lado faltando: indisponível
            break;
        case tl::SourceKind::app:
            if (juce::isPositiveAndBelow (src.appSlot, maxAppSources))
            {
                left = appBuffer.getReadPointer (2 * src.appSlot);
                right = appBuffer.getReadPointer (2 * src.appSlot + 1);
            }
            break;
        case tl::SourceKind::instrument:
            if (instruments[slot].rendered)   // sem instrumento (ou trocando): indisponível
            {
                left = instrumentBus.getReadPointer (2 * slot);
                right = instrumentBus.getReadPointer (2 * slot + 1);
            }
            break;
        case tl::SourceKind::none:
            break;
    }
}

void AudioEngine::recordTracks (const float* const* inputs, int numInputs, int numSamples) noexcept
{
    if (getTransportState() != TransportState::recording)
        return;

    for (int i = 0; i < tl::maxTracks; ++i)
    {
        auto* w = activeTrackWriters[i];
        if (w == nullptr)
            continue;

        const float* l = nullptr;
        const float* r = nullptr;
        liveSignal (i, recordSources[i], inputs, numInputs, l, r);

        // Descarta o começo (recordSkipFor). Mono: o writer de 1 canal
        // ignora o segundo ponteiro.
        const int skip = juce::jmin (recordSkipRemaining[i], numSamples);
        recordSkipRemaining[i] -= skip;
        if (l != nullptr)
        {
            const float* channels[] = { l + skip, r + skip };
            w->write (channels, 2, numSamples - skip);
        }
        else
        {
            w->writeSilence (numSamples - skip);   // sem a origem: mantém o alinhamento e o tamanho
        }
    }
}

namespace
{
    float peakOf (const float* data, int n) noexcept
    {
        const auto range = juce::FloatVectorOperations::findMinAndMax (data, n);
        return juce::jmax (std::abs (range.getStart()), std::abs (range.getEnd()));
    }
}

void AudioEngine::mixTracks (const float* const* inputs, int numInputs, int numSamples) noexcept
{
    float* mixL = mixBus.getWritePointer (0);
    float* mixR = mixBus.getWritePointer (1);
    const bool recording = getTransportState() == TransportState::recording;

    for (int i = 0; i < tl::maxTracks; ++i)
    {
        const auto& b = trackBlocks[i];
        auto& t = trackChannels[i];

        // Origem ao vivo: soa com "ouvir"; o medidor a mostra antes do fader (o que vai para a gravação)
        // quando armada, ouvindo ou gravando esta faixa, se ela estiver disponível (armada sem "ouvir" não soa).
        const bool recordingThis = recording && activeTrackWriters[i] != nullptr;
        const float* l = nullptr;
        const float* r = nullptr;
        if (b.live || b.armed || recordingThis)
            liveSignal (i, recordingThis ? recordSources[i] : b.source, inputs, numInputs, l, r);
        const bool meterLive = l != nullptr;

        float peak = 0.0f;
        if (meterLive)
            peak = juce::jmax (peakOf (l, numSamples), peakOf (r, numSamples));

        // Reprodução do slot (depois do fader).
        if (timelineRendered && b.gain > 0.0f)
        {
            const float* pl = slotBus.getReadPointer (2 * i);
            const float* pr = slotBus.getReadPointer (2 * i + 1);
            juce::FloatVectorOperations::addWithMultiply (mixL, pl, b.gain, numSamples);
            juce::FloatVectorOperations::addWithMultiply (mixR, pr, b.gain, numSamples);
            if (! meterLive)
                peak = b.gain * juce::jmax (peakOf (pl, numSamples), peakOf (pr, numSamples));
        }

        if (b.live && b.gain > 0.0f)
        {
            const float* hl = nullptr;
            const float* hr = nullptr;
            liveSignal (i, b.source, inputs, numInputs, hl, hr);
            if (hl != nullptr)
            {
                juce::FloatVectorOperations::addWithMultiply (mixL, hl, b.gain, numSamples);
                juce::FloatVectorOperations::addWithMultiply (mixR, hr, b.gain, numSamples);
            }
        }

        if (peak > 0.0f)
        {
            storePeak (t.peak, peak);
            if (peak >= 0.999f)
                t.clip.store (true, std::memory_order_relaxed);
        }
    }
}

void AudioEngine::processMaster (float* const* outputs, int numOutputs, int numSamples) noexcept
{
    const float gain = masterGain.load (std::memory_order_relaxed);
    mixBus.applyGain (0, numSamples, gain);

    const int pair = outputPair.load (std::memory_order_relaxed);
    float* outL = (pair < numOutputs)     ? outputs[pair]     : nullptr;
    float* outR = (pair + 1 < numOutputs) ? outputs[pair + 1] : nullptr;
    if (outL != nullptr) juce::FloatVectorOperations::copy (outL, mixBus.getReadPointer (0), numSamples);
    if (outR != nullptr) juce::FloatVectorOperations::copy (outR, mixBus.getReadPointer (1), numSamples);

    const float pl = mixBus.getMagnitude (0, 0, numSamples);
    const float pr = mixBus.getMagnitude (1, 0, numSamples);
    storePeak (masterPeakL, pl);
    storePeak (masterPeakR, pr);
    if (pl >= 1.0f || pr >= 1.0f)
        masterClip.store (true, std::memory_order_relaxed);
}

} // namespace bb
