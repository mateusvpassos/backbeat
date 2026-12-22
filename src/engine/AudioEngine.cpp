#include "engine/AudioEngine.h"

#include "engine/ClickSound.h"
#include "engine/TimelinePlayer.h"
#include "rec/DiskWriter.h"
#include "timeline/ClipEnvelope.h"

#include <algorithm>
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

    bool validChannel (int c) noexcept { return juce::isPositiveAndBelow (c, tl::maxInstruments); }
}

AudioEngine::AudioEngine()
{
    midiBuffer.ensureSize (midiBufferBytes);
    chunkMidi.ensureSize (2 * midiBufferBytes);   // ao vivo + clipes de notas
    sequenceMidi.ensureSize (midiBufferBytes);
    std::fill (std::begin (recordChannels), std::end (recordChannels), -1);   // nenhuma faixa grava antes do 1º take
}

AudioEngine::~AudioEngine()
{
    // O dono deve ter removido este callback do AudioDeviceManager antes.
    delete pendingPlan.load();
    delete retiredPlan.load();
    delete currentPlan;
    for (auto& ch : instruments)
    {
        if (ch.plugin != nullptr)
            ch.plugin->releaseResources();
        for (auto& fx : ch.effects)
            if (fx.plugin != nullptr)
                fx.plugin->releaseResources();
    }
}

namespace
{
    int maxInstrumentLatency (const bool* recorded, const int* latency, const tl::SourceKind* kinds) noexcept
    {
        int result = 0;
        for (int i = 0; i < tl::maxTracks; ++i)
            if (recorded[i] && kinds[i] == tl::SourceKind::instrument)
                result = juce::jmax (result, latency[i]);
        return result;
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
    return maxInstrumentLatency (recorded, t.latency, kinds);
}

int recordSkipFor (const bool* recorded, const int* latency, int inputCompensation,
                   const tl::SourceKind* kinds, int slot) noexcept
{
    if (! juce::isPositiveAndBelow (slot, tl::maxTracks))
        return 0;
    const int own = juce::jmax (0, latency[slot]);   // entrada/programa: só a dos efeitos
    switch (kinds[slot])
    {
        case tl::SourceKind::instrument: return own;
        case tl::SourceKind::input:      return juce::jmax (0, inputCompensation) + maxInstrumentLatency (recorded, latency, kinds) + own;
        case tl::SourceKind::app:
        case tl::SourceKind::none:       break;
    }
    return maxInstrumentLatency (recorded, latency, kinds) + own;
}

int recordSkipFor (const RecordTargets& t, const tl::SourceKind* kinds, int slot) noexcept
{
    bool recorded[tl::maxTracks];
    recordedSlots (t, recorded);
    return recordSkipFor (recorded, t.latency, t.inputCompensation, kinds, slot);
}

// ---------------------------------------------------------------------------
// Thread de mensagens
// ---------------------------------------------------------------------------

std::unique_ptr<juce::AudioPluginInstance> AudioEngine::swapPlugin (juce::SpinLock& lock,
                                                                    std::unique_ptr<juce::AudioPluginInstance>& current,
                                                                    juce::AudioBuffer<float>& buffer, int& channels,
                                                                    std::unique_ptr<juce::AudioPluginInstance> newPlugin)
{
    const auto sr = sampleRate.load();
    const auto bs = blockSize.load();

    // Prepara antes de publicar: a thread de áudio ainda não enxerga o plugin novo.
    if (newPlugin != nullptr)
        newPlugin->setPlayHead (&engineHead);   // BPM, compasso e posição do transporte
    if (newPlugin != nullptr && deviceRunning.load() && sr > 0.0 && bs > 0)
        preparePlugin (*newPlugin, sr, bs);

    std::unique_ptr<juce::AudioPluginInstance> old;
    {
        // A thread de áudio só faz tryLock: segurar aqui nunca a faz esperar (só pula este plugin).
        const juce::SpinLock::ScopedLockType sl (lock);
        old = std::move (current);
        current = std::move (newPlugin);
        allocatePluginBuffer (buffer, channels, current.get(), juce::jmax (bs, 512));
    }

    if (old != nullptr)
    {
        old->releaseResources();
        old->setPlayHead (nullptr);
    }
    return old;
}

std::unique_ptr<juce::AudioPluginInstance> AudioEngine::setInstrumentPlugin (int c, std::unique_ptr<juce::AudioPluginInstance> p)
{
    if (! validChannel (c))
        return p;
    auto& ch = instruments[c];
    return swapPlugin (ch.lock, ch.plugin, ch.buffer, ch.bufferChannels, std::move (p));
}

std::unique_ptr<juce::AudioPluginInstance> AudioEngine::setInstrumentEffect (int c, int index,
                                                                            std::unique_ptr<juce::AudioPluginInstance> p)
{
    if (! validChannel (c) || ! juce::isPositiveAndBelow (index, tl::maxEffects))
        return p;
    auto& fx = instruments[c].effects[index];
    return swapPlugin (fx.lock, fx.plugin, fx.buffer, fx.bufferChannels, std::move (p));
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

juce::AudioPluginInstance* AudioEngine::getInstrumentPlugin (int c) const noexcept
{
    return validChannel (c) ? instruments[c].plugin.get() : nullptr;
}

juce::AudioPluginInstance* AudioEngine::getInstrumentEffect (int c, int index) const noexcept
{
    return validChannel (c) && juce::isPositiveAndBelow (index, tl::maxEffects) ? instruments[c].effects[index].plugin.get()
                                                                                 : nullptr;
}

void AudioEngine::setInstrumentEffectBypass (int c, int index, bool bypass) noexcept
{
    if (validChannel (c) && juce::isPositiveAndBelow (index, tl::maxEffects))
        instruments[c].effects[index].bypass.store (bypass);
}

void AudioEngine::setInstrumentInput (int c, const LiveSource& src) noexcept
{
    if (validChannel (c))
        instruments[c].input.store (src);   // SeqLock: um escritor (thread de mensagens)
}

void AudioEngine::setInstrumentGain (int c, float linear) noexcept
{
    if (validChannel (c))
        instruments[c].gain.store (linear);
}

void AudioEngine::setInstrumentPan (int c, float pan) noexcept
{
    if (validChannel (c))
        instruments[c].pan.store (pan);
}

void AudioEngine::setInstrumentMonitor (int c, bool on) noexcept
{
    if (validChannel (c))
        instruments[c].monitor.store (on);
}

float AudioEngine::takeInstrumentPeak (int c) noexcept
{
    return validChannel (c) ? instruments[c].peak.exchange (0.0f) : 0.0f;
}

void AudioEngine::setInstrumentMidiInput (int c, int device) noexcept
{
    if (! validChannel (c))
        return;
    auto& ch = instruments[c];
    const int value = device >= 0 && device <= maxMidiInputs ? device : -1;
    const int previous = ch.midiInput.exchange (value);
    if (previous >= 0 && previous != value)   // escutava algo: o note-off das notas seguradas não chega mais
        ch.panicRequest.store (true);
}

void AudioEngine::setInstrumentBlockedNoteChannels (int c, std::uint16_t channelMask) noexcept
{
    if (! validChannel (c))
        return;
    auto& ch = instruments[c];
    if (ch.blockedNoteChannels.exchange (channelMask) != channelMask)
        ch.panicRequest.store (true);   // note-off de nota já segurada não chegaria mais
}

void AudioEngine::setInstrumentMapping (int c, const MappingTable& table) noexcept
{
    if (! validChannel (c))
        return;
    auto& ch = instruments[c];
    const auto current = ch.mapping.load();   // só esta thread escreve: leitura estável
    if (std::memcmp (&current, &table, sizeof (MappingTable)) == 0)
        return;
    ch.mapping.store (table);   // SeqLock: um escritor (thread de mensagens)
    ch.panicRequest.store (true);
}

int AudioEngine::getInstrumentLatency (int c) const noexcept
{
    // Os plugins só mudam na thread de mensagens (quem chama): ler sem lock é seguro.
    if (! validChannel (c))
        return 0;
    const auto& ch = instruments[c];
    int latency = ch.plugin != nullptr ? juce::jmax (0, ch.plugin->getLatencySamples()) : 0;
    for (const auto& fx : ch.effects)
        if (fx.plugin != nullptr && ! fx.bypass.load())
            latency += juce::jmax (0, fx.plugin->getLatencySamples());
    return latency;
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

void AudioEngine::pushTargetedMessage (int c, int status, int data1, int data2) noexcept
{
    if (! validChannel (c))
        return;
    MidiEvent e;
    e.size = 3;
    e.data[0] = (std::uint8_t) status;
    e.data[1] = (std::uint8_t) juce::jlimit (0, 127, data1);
    e.data[2] = (std::uint8_t) juce::jlimit (0, 127, data2);
    e.timeSec = juce::Time::getMillisecondCounterHiRes() * 0.001;
    e.targetChannel = (std::int8_t) c;
    pushUiMidi (e);
}

void AudioEngine::pushTargetedNote (int c, int note, int velocity, bool on) noexcept
{
    pushTargetedMessage (c, on ? 0x90 : 0x80, note, on ? juce::jlimit (1, 127, velocity) : 0);
}

void AudioEngine::preparePlugin (juce::AudioPluginInstance& p, double sr, int bs)
{
    p.setNonRealtime (false);
    p.setRateAndBufferSizeDetails (sr, bs);
    p.prepareToPlay (sr, bs);
}

void AudioEngine::allocatePluginBuffer (juce::AudioBuffer<float>& buffer, int& channels,
                                        const juce::AudioPluginInstance* plugin, int bs)
{
    channels = 2;
    if (plugin != nullptr)
        channels = juce::jmax (2, plugin->getTotalNumInputChannels(), plugin->getTotalNumOutputChannels());
    buffer.setSize (channels, bs, false, true, false);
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
    for (auto& ch : instruments)
    {
        {
            const juce::SpinLock::ScopedLockType lock (ch.lock);
            allocatePluginBuffer (ch.buffer, ch.bufferChannels, ch.plugin.get(), bs);
            if (ch.plugin != nullptr)
                preparePlugin (*ch.plugin, sr, bs);
        }
        for (auto& fx : ch.effects)
        {
            const juce::SpinLock::ScopedLockType lock (fx.lock);
            allocatePluginBuffer (fx.buffer, fx.bufferChannels, fx.plugin.get(), bs);
            if (fx.plugin != nullptr)
                preparePlugin (*fx.plugin, sr, bs);
        }
        ch.wasActive = false;
        ch.rendered = false;
    }

    midiBuffer.clear();
    chunkMidi.clear();

    // Mixer: barramento estéreo com folga (o ASIO sempre entrega o mesmo tamanho de bloco). Os barramentos dos
    // canais ficam aqui (e não em allocatePluginBuffer, que as trocas de plugin chamam com o áudio rodando).
    const int busSamples = juce::jmax (bs, 4096);
    mixBus.setSize (2, busSamples, false, true, false);
    slotBus.setSize (2 * tl::maxTracks, busSamples, false, true, false);
    instrumentBus.setSize (2 * tl::maxInstruments, busSamples, false, true, false);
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

    outputLimiter.prepare (sr);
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

    for (auto& ch : instruments)
    {
        {
            const juce::SpinLock::ScopedLockType lock (ch.lock);
            if (ch.plugin != nullptr)
                ch.plugin->releaseResources();
        }
        for (auto& fx : ch.effects)
        {
            const juce::SpinLock::ScopedLockType lock (fx.lock);
            if (fx.plugin != nullptr)
                fx.plugin->releaseResources();
        }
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
        for (auto& ch : instruments)
            ch.panicPending = true;   // chega a todos os instrumentos (na próxima vez que cada um rodar)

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
            m.targetChannel = e.targetChannel;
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
    const juce::ScopedNoDenormals noDenormals;   // plugins de terceiros nem sempre ligam

    for (int ch = 0; ch < numOutputs; ++ch)
        if (outputs[ch] != nullptr)
            juce::FloatVectorOperations::clear (outputs[ch], numSamplesIn);

    const auto sr = sampleRate.load (std::memory_order_relaxed);
    const int numSamples = juce::jmin (numSamplesIn, mixBus.getNumSamples());
    if (sr <= 0.0 || numSamples <= 0)
        return;

    takeMidiPlan();
    applyTransportRequest (numSamples);
    if (getTransportState() == TransportState::countIn && countInRemaining <= 0)
        beginRecording(); // a contagem acabou exatamente no começo deste bloco
    snapshotTracks();
    mixBus.clear (0, numSamples);

    // Início "virtual" deste bloco = agora menos a duração de um bloco (usado no modo estável).
    const double nowSec = juce::Time::getMillisecondCounterHiRes() * 0.001;
    const double blockStartSec = nowSec - numSamples / sr;

    collectMidi (numSamples, blockStartSec);
    processApps (numSamples);
    renderInstruments (inputs, numInputs, numSamples);
    recordTracks (numSamples);
    renderTimeline (numSamples);
    mixTracks (numSamples);
    mixInstruments (numSamples);
    practice.render (mixBus, numSamples);
    renderLooper (numSamples);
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

namespace
{
    float peakOf (const float* data, int n) noexcept
    {
        const auto range = juce::FloatVectorOperations::findMinAndMax (data, n);
        return juce::jmax (std::abs (range.getStart()), std::abs (range.getEnd()));
    }
}

void AudioEngine::snapshotTracks() noexcept
{
    bool anySolo = false;
    for (auto& t : trackChannels)
        anySolo = anySolo || t.solo.load (std::memory_order_relaxed);

    // Canais de instrumento: entrada, ganho e "ouvir" (o solo das faixas não vale para o som ao vivo).
    for (auto& ch : instruments)
    {
        ch.source = ch.input.load();
        ch.blockGain = ch.gain.load (std::memory_order_relaxed);
        ch.blockPan = ch.pan.load (std::memory_order_relaxed);
        ch.live = ch.monitor.load (std::memory_order_relaxed) && ch.source.kind != tl::SourceKind::none;
        ch.needed = ch.live;
        ch.hearsDevice = true;
    }

    const bool recording = getTransportState() == TransportState::recording;
    const auto need = [this] (int c)
    {
        if (validChannel (c) && instruments[c].source.kind != tl::SourceKind::none)
            instruments[c].needed = true;
    };

    for (int i = 0; i < tl::maxTracks; ++i)
    {
        const auto& t = trackChannels[i];
        auto& b = trackBlocks[i];
        const bool audible = ! t.mute.load (std::memory_order_relaxed)
                          && (! anySolo || t.solo.load (std::memory_order_relaxed));
        b.gain = audible ? t.gain.load (std::memory_order_relaxed) : 0.0f;
        b.pan = t.pan.load (std::memory_order_relaxed);
        const int source = t.recordSource.load (std::memory_order_relaxed);
        b.armedChannel = t.armed.load (std::memory_order_relaxed) && validChannel (source) ? source : -1;
        need (b.armedChannel);
        if (recording && activeTrackWriters[i] != nullptr)
            need (recordChannels[i]);
    }

    const int looperChannel = looper.recordChannelForBlock();
    looperRecordChannel = validChannel (looperChannel) ? looperChannel : -1;
    need (looperRecordChannel);
    need (practice.getPlayerChannel());

    // Canais com clipes de notas: rodam sempre (a cauda soa depois de parar), com o volume da primeira faixa audível.
    const bool running = recording || getTransportState() == TransportState::playing;
    for (int c = 0; c < tl::maxInstruments; ++c)
    {
        auto& ch = instruments[c];
        const unsigned tracks = currentPlan != nullptr ? currentPlan->plan->tracks[(size_t) c] : 0u;
        ch.sequenced = tracks != 0 && ch.source.kind == tl::SourceKind::instrument;
        ch.sequenceL = ch.sequenceR = 1.0f;
        if (! ch.sequenced)
            continue;
        ch.hearsDevice = ch.needed;   // só por causa dos clipes: o teclado não passa a soar sem "ouvir"
        ch.needed = true;
        if (ch.live && ! running)
            continue;   // parado com "ouvir": só o volume do instrumento
        const TrackBlock* first = nullptr;
        for (int i = 0; i < tl::maxTracks && first == nullptr; ++i)
            if ((tracks & (1u << i)) != 0 && trackBlocks[i].gain > 0.0f)
                first = &trackBlocks[i];
        if (first != nullptr)
        {
            ch.sequenceL = first->gain * tl::panLeft (first->pan);
            ch.sequenceR = first->gain * tl::panRight (first->pan);
        }
        else if (! ch.live)
            ch.sequenceL = ch.sequenceR = 0.0f;
    }
}

void AudioEngine::renderInstruments (const float* const* inputs, int numInputs, int numSamples) noexcept
{
    for (int c = 0; c < tl::maxInstruments; ++c)
    {
        auto& ch = instruments[c];
        ch.rendered = false;
        if (ch.panicRequest.exchange (false))
            ch.panicPending = true;

        // Roda com "ouvir", armado, gravando, no looper ou no Praticar; parado, perde o que estiver soando.
        if (! ch.needed)
        {
            if (ch.wasActive)
                ch.panicPending = true;   // nota segurada quando parou de rodar não fica presa ao voltar
            ch.wasActive = false;
            continue;
        }
        ch.wasActive = true;

        if (ch.source.kind == tl::SourceKind::instrument)
        {
            ch.rendered = renderInstrumentPlugin (c, numSamples);
        }
        else
        {
            const float* l = nullptr;
            const float* r = nullptr;
            inputSignal (ch.source, inputs, numInputs, l, r);
            if (l != nullptr)
            {
                juce::FloatVectorOperations::copy (instrumentBus.getWritePointer (2 * c), l, numSamples);
                juce::FloatVectorOperations::copy (instrumentBus.getWritePointer (2 * c + 1), r, numSamples);
                ch.rendered = true;
            }
        }

        if (! ch.rendered)
            continue;
        processEffects (c, numSamples);
        storePeak (ch.peak, juce::jmax (peakOf (instrumentBus.getReadPointer (2 * c), numSamples),
                                        peakOf (instrumentBus.getReadPointer (2 * c + 1), numSamples)));
    }
}

bool AudioEngine::renderInstrumentPlugin (int c, int numSamples) noexcept
{
    auto& ch = instruments[c];
    const int device = ch.midiInput.load (std::memory_order_relaxed);
    const bool audition = auditionChannel.load (std::memory_order_relaxed) == c;
    // Notas de "testar" só vão ao canal em audição; o resto, ao canal que escuta o dispositivo.
    const auto blocked = (unsigned) ch.blockedNoteChannels.load (std::memory_order_relaxed);
    const bool hears = ch.hearsDevice;
    const auto receives = [device, audition, c, blocked, hears] (const BlockMidi& m)
    {
        if (m.targetChannel >= 0)   // nota da tela Tocar/Praticar: só o canal endereçado
            return (int) m.targetChannel == c;
        if (m.audition)
            return audition;
        if (! hears || (int) m.device != device)
            return false;
        const int status = m.data[0] & 0xF0;
        return m.device == 0 || (status != 0x80 && status != 0x90) || (blocked & (1u << (m.data[0] & 0x0F))) == 0;
    };
    const juce::SpinLock::ScopedTryLockType lock (ch.lock);
    if (! lock.isLocked())
    {
        skippedBlocks.fetch_add (1, std::memory_order_relaxed);   // trocando o instrumento: silêncio
        for (int k = 0; k < numBlockMidi; ++k)
            if (receives (blockMidi[k]))
            {
                ch.panicPending = true;   // perdeu MIDI (talvez um note-off) do seu dispositivo
                break;
            }
        return false;
    }
    const int maxChunk = ch.buffer.getNumSamples();
    if (ch.plugin == nullptr || maxChunk <= 0)
        return false;

    // MIDI do dispositivo que o canal escuta, pelo mapeamento do canal (descartados ficam fora).
    midiBuffer.clear();
    if (ch.panicPending)
    {
        for (int midiChannel = 1; midiChannel <= 16; ++midiChannel)
        {
            midiBuffer.addEvent (juce::MidiMessage::allSoundOff (midiChannel), 0);
            midiBuffer.addEvent (juce::MidiMessage::allNotesOff (midiChannel), 0);
        }
        ch.panicPending = false;
    }
    if (numBlockMidi > 0)   // receives() filtra: dispositivo, audição ou nota endereçada
    {
        const auto mapping = ch.mapping.load();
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

    if (c == practice.getPlayerChannel())
        practice.capture (midiBuffer, numSamples);   // notas do jogador (posição na música marcada no render)

    sequenceMidi.clear();
    sequenceNotes (c, numSamples);

    instrumentBus.clear (2 * c, 0, numSamples);
    instrumentBus.clear (2 * c + 1, 0, numSamples);
    for (int start = 0; start < numSamples; start += maxChunk)
        renderChunk (c, start, juce::jmin (maxChunk, numSamples - start));
    return true;
}

// ---------------------------------------------------------------------------
// Clipes de notas
// ---------------------------------------------------------------------------

void AudioEngine::setMidiPlan (std::shared_ptr<const tl::MidiPlan> plan)
{
    delete retiredPlan.exchange (nullptr);
    delete pendingPlan.exchange (new PlanBox { plan != nullptr ? std::move (plan) : std::make_shared<const tl::MidiPlan>() });
}

void AudioEngine::takeMidiPlan() noexcept
{
    // Só pega o novo se a vaga do velho está livre: a thread de áudio nunca libera memória.
    if (retiredPlan.load() != nullptr)
        return;
    if (auto* next = pendingPlan.exchange (nullptr))
    {
        retiredPlan.store (currentPlan);
        currentPlan = next;
        for (auto& ch : instruments)
            if (ch.notesOn > 0)
                ch.releaseNotes = true;   // o fim delas pode não existir mais
    }
}

void AudioEngine::addSequence (int c, const std::uint8_t* data, int size, int offset) noexcept
{
    // Nunca passa do reservado (sem alocar): perdeu mensagem, solta tudo no próximo bloco.
    if (sequenceMidi.data.size() + 16 > midiBufferBytes)
    {
        instruments[c].panicPending = true;
        return;
    }
    sequenceMidi.addEvent (data, size, offset);
}

void AudioEngine::releaseSequence (int c, int offset, bool resetPedals) noexcept
{
    auto& ch = instruments[c];
    for (int midiChannel = 0; midiChannel < 16 && ch.usedMidiChannels != 0; ++midiChannel)
    {
        if ((ch.usedMidiChannels & (1u << midiChannel)) == 0)
            continue;
        for (int note = 0; note < 128; ++note)
            if (ch.noteOwner[midiChannel][note] != 0)
            {
                const std::uint8_t off[] = { (std::uint8_t) (0x80 | midiChannel), (std::uint8_t) note, 0 };
                addSequence (c, off, 3, offset);
                ch.noteOwner[midiChannel][note] = 0;
            }
        if (resetPedals)
        {
            const std::uint8_t sustain[] = { (std::uint8_t) (0xB0 | midiChannel), 64, 0 }, bend[] = { (std::uint8_t) (0xE0 | midiChannel), 0, 64 };
            addSequence (c, sustain, 3, offset);
            addSequence (c, bend, 3, offset);
        }
    }
    ch.notesOn = 0;
    if (resetPedals)
        ch.usedMidiChannels = 0;
}

void AudioEngine::chaseSequence (int c, tl::SamplePos before, int offset) noexcept
{
    // Começou no meio: cada controle no último valor que teve antes daqui (pedal do chimbal, bend).
    std::int16_t last[16][129];
    for (auto& row : last)
        std::fill (std::begin (row), std::end (row), (std::int16_t) -1);
    for (const auto& e : currentPlan->plan->channels[(size_t) c])
    {
        if (e.pos >= before)
            break;
        const int status = e.data[0] & 0xF0;
        if (trackBlocks[e.track].gain <= 0.0f)
            continue;
        if (status == 0xB0)
            last[e.data[0] & 0x0F][e.data[1] & 0x7F] = e.data[2];
        else if (status == 0xE0)
            last[e.data[0] & 0x0F][128] = (std::int16_t) (e.data[1] | (e.data[2] << 7));
    }
    for (int midiChannel = 0; midiChannel < 16; ++midiChannel)
        for (int k = 0; k <= 128; ++k)
            if (const int v = last[midiChannel][k]; v >= 0)
            {
                const std::uint8_t cc[] = { (std::uint8_t) (0xB0 | midiChannel), (std::uint8_t) k, (std::uint8_t) (v & 0x7F) };
                const std::uint8_t bend[] = { (std::uint8_t) (0xE0 | midiChannel), (std::uint8_t) (v & 0x7F), (std::uint8_t) (v >> 7) };
                addSequence (c, k < 128 ? cc : bend, 3, offset);
                instruments[c].usedMidiChannels |= (std::uint16_t) (1u << midiChannel);
            }
}

void AudioEngine::emitSequence (int c, tl::SamplePos from, int count, int offset, bool atOnce) noexcept
{
    auto& ch = instruments[c];
    const auto& events = currentPlan->plan->channels[(size_t) c];
    auto it = std::lower_bound (events.begin(), events.end(), from, [] (const tl::SequenceEvent& e, tl::SamplePos p) { return e.pos < p; });
    for (; it != events.end() && it->pos < from + count; ++it)
    {
        const int at = atOnce ? offset : offset + (int) (it->pos - from);
        const int midiChannel = it->data[0] & 0x0F;
        auto& owner = ch.noteOwner[midiChannel][it->data[1] & 0x7F];
        const bool on = it->isNoteOn();
        if (it->isNoteOff())
        {
            if (owner != it->track + 1)
                continue;   // calada antes (mudo) ou já é de outra faixa
            owner = 0;
            --ch.notesOn;
        }
        else if (trackBlocks[it->track].gain <= 0.0f)
        {
            continue;
        }
        else if (on)
        {
            ch.notesOn += owner == 0 ? 1 : 0;
            owner = (std::uint8_t) (it->track + 1);
        }
        ch.usedMidiChannels |= (std::uint16_t) (1u << midiChannel);
        addSequence (c, it->data, it->size, at);
    }
}

void AudioEngine::sequenceNotes (int c, int numSamples) noexcept
{
    auto& ch = instruments[c];
    const auto state = getTransportState();
    bool plays = ch.sequenced && (state == TransportState::playing || state == TransportState::recording);
    if (state == TransportState::recording)
        for (int t = 0; t < tl::maxTracks; ++t)
            if (activeTrackWriters[t] != nullptr && recordChannels[t] == c && ! trackChannels[t].recordsNotes.load (std::memory_order_relaxed))
                plays = false;   // o clipe entraria no áudio que está sendo gravado

    if (! plays)
    {
        if (ch.sequenceRunning || ch.notesOn > 0)
            releaseSequence (c, 0, true);
        ch.sequenceRunning = false;
        ch.releaseNotes = false;
        return;
    }
    if (ch.releaseNotes)
        releaseSequence (c, 0, false);
    ch.releaseNotes = false;
    for (int i = 0; i < tl::maxTracks; ++i)   // faixa que ficou muda: solta o que ela segurava
        if (trackBlocks[i].gain <= 0.0f && (currentPlan->plan->tracks[(size_t) c] & (1u << i)) != 0 && ch.notesOn > 0)
            for (int midiChannel = 0; midiChannel < 16; ++midiChannel)
                for (int note = 0; note < 128; ++note)
                    if (ch.noteOwner[midiChannel][note] == i + 1)
                    {
                        const std::uint8_t off[] = { (std::uint8_t) (0x80 | midiChannel), (std::uint8_t) note, 0 };
                        addSequence (c, off, 3, 0);
                        ch.noteOwner[midiChannel][note] = 0;
                        --ch.notesOn;
                    }

    // Adianta pela latência dos plugins do canal: a nota soa no lugar certo da timeline.
    const auto ls = transportLoopStart, le = transportLoopEnd;
    const bool loops = transportLoopOn && le > ls && playPos < le;
    const auto wrap = [&] (tl::SamplePos p) { return loops && p >= le ? ls + (p - le) % (le - ls) : p; };
    const auto run = [&] (tl::SamplePos from, int count, bool atOnce)
    {
        for (int done = 0; done < count;)
        {
            const int n = loops ? (int) juce::jmin<tl::SamplePos> (count - done, le - from) : count - done;
            emitSequence (c, from, n, atOnce ? 0 : done, atOnce);
            done += n;
            from += n;
            if (loops && from >= le)
            {
                const int at = atOnce ? 0 : juce::jmin (done, numSamples - 1);
                releaseSequence (c, at, false);
                chaseSequence (c, ls, at);
                from = ls;
            }
        }
    };
    if (! ch.sequenceRunning)
    {
        ch.sequenceRunning = true;
        ch.sequenceLatency = channelLatency (c);
        chaseSequence (c, playPos, 0);
        run (playPos, ch.sequenceLatency, true);   // o que já devia ter saído: agora
    }
    run (wrap (playPos + ch.sequenceLatency), numSamples, false);
}

int AudioEngine::channelLatency (int c) const noexcept
{
    // Thread de áudio com o lock do instrumento na mão; efeito sendo trocado conta zero.
    const auto& ch = instruments[c];
    int latency = ch.plugin != nullptr ? juce::jmax (0, ch.plugin->getLatencySamples()) : 0;
    for (const auto& fx : ch.effects)
    {
        const juce::SpinLock::ScopedTryLockType lock (fx.lock);
        if (lock.isLocked() && fx.plugin != nullptr && ! fx.bypass.load (std::memory_order_relaxed))
            latency += juce::jmax (0, fx.plugin->getLatencySamples());
    }
    return latency;
}

void AudioEngine::renderChunk (int c, int start, int len)
{
    auto& ch = instruments[c];
    auto& p = *ch.plugin;

    // Mesmo lock que o AudioProcessorPlayer usa, mas sem esperar.
    const juce::ScopedTryLock processorLock (p.getCallbackLock());
    if (! processorLock.isLocked() || p.isSuspended())
    {
        if (! midiBuffer.isEmpty() || ! sequenceMidi.isEmpty())
            ch.panicPending = true;   // o MIDI deste bloco (talvez um note-off) se perdeu
        return;   // o canal segue em silêncio neste trecho
    }

    chunkMidi.clear();
    chunkMidi.addEvents (midiBuffer, start, len, -start);
    captureRecordedMidi (c, start); // antes do processBlock: o plugin pode reescrever o buffer de MIDI
    chunkMidi.addEvents (sequenceMidi, start, len, -start);   // depois: clipe tocando não vai para o .mid

    ch.buffer.setSize (ch.bufferChannels, len, false, false, true); // sem realocar
    ch.buffer.clear();
    p.processBlock (ch.buffer, chunkMidi);

    const int pluginOuts = juce::jmin (p.getTotalNumOutputChannels(), ch.bufferChannels);
    const float* left  = pluginOuts > 0 ? ch.buffer.getReadPointer (0) : nullptr;
    const float* right = pluginOuts > 1 ? ch.buffer.getReadPointer (1) : left;

    if (left == nullptr)
        return;

    juce::FloatVectorOperations::copy (instrumentBus.getWritePointer (2 * c, start), left, len);
    juce::FloatVectorOperations::copy (instrumentBus.getWritePointer (2 * c + 1, start), right, len);
}

void AudioEngine::processEffects (int c, int numSamples) noexcept
{
    // Em série, in-place no instrumentBus. Desligado, vaga vazia ou plugin ocupado (trocando): passa direto.
    float* left = instrumentBus.getWritePointer (2 * c);
    float* right = instrumentBus.getWritePointer (2 * c + 1);

    for (auto& fx : instruments[c].effects)
    {
        if (fx.bypass.load (std::memory_order_relaxed))
            continue;
        const juce::SpinLock::ScopedTryLockType lock (fx.lock);
        if (! lock.isLocked() || fx.plugin == nullptr)
            continue;
        auto& p = *fx.plugin;
        const juce::ScopedTryLock processorLock (p.getCallbackLock());
        const int maxChunk = fx.buffer.getNumSamples();
        if (! processorLock.isLocked() || p.isSuspended() || maxChunk <= 0)
            continue;

        const int outs = juce::jmin (p.getTotalNumOutputChannels(), fx.bufferChannels);
        if (outs <= 0)
            continue;
        for (int start = 0; start < numSamples; start += maxChunk)
        {
            const int len = juce::jmin (maxChunk, numSamples - start);
            fx.buffer.setSize (fx.bufferChannels, len, false, false, true); // sem realocar
            fx.buffer.clear();
            fx.buffer.copyFrom (0, 0, left + start, len);
            fx.buffer.copyFrom (1, 0, right + start, len);
            chunkMidi.clear();
            p.processBlock (fx.buffer, chunkMidi);
            juce::FloatVectorOperations::copy (left + start, fx.buffer.getReadPointer (0), len);
            juce::FloatVectorOperations::copy (right + start, fx.buffer.getReadPointer (outs > 1 ? 1 : 0), len);
        }
    }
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
    for (auto& latency : requestedTargets.latency)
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
    // Canal de cada faixa travado aqui: trocar a origem no meio não muda o que vai para o arquivo.
    tl::SourceKind kinds[tl::maxTracks];
    for (int i = 0; i < tl::maxTracks; ++i)
    {
        activeTrackWriters[i] = t.trackWriters[i];
        const int c = trackChannels[i].recordSource.load();
        recordChannels[i] = validChannel (c) ? c : -1;
        kinds[i] = recordChannels[i] >= 0 ? instruments[recordChannels[i]].input.load().kind : tl::SourceKind::none;
    }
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

void AudioEngine::renderLooper (int numSamples) noexcept
{
    // Origem do looper = o mesmo sinal que a gravação de uma faixa usaria (canal depois dos efeitos, antes do
    // ganho; o descarte de começo vira atraso fixo no relógio da fila; ver LooperEngine::setRecordSource).
    const float* channels[2] {};
    int numChannels = 0;
    if (looperRecordChannel >= 0)
    {
        channelSignal (looperRecordChannel, channels[0], channels[1]);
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

void AudioEngine::captureRecordedMidi (int c, int chunkStart)
{
    if (getTransportState() != TransportState::recording)
        return;

    const std::uint64_t base = (sampleCounter - transportStart) + (std::uint64_t) chunkStart;

    // Uma cópia por faixa que grava este canal (cada faixa escreve o próprio .mid).
    for (int t = 0; t < tl::maxTracks; ++t)
    {
        if (activeTrackWriters[t] == nullptr || recordChannels[t] != c)
            continue;
        for (const auto metadata : chunkMidi)
        {
            if (metadata.numBytes < 1 || metadata.numBytes > 3)
                continue;

            TimedMidi e;
            e.samplePos = base + (std::uint64_t) metadata.samplePosition;
            e.size = (std::uint8_t) metadata.numBytes;
            e.slot = (std::uint8_t) t;
            for (int i = 0; i < metadata.numBytes; ++i)
                e.data[i] = metadata.data[i];

            if (! recordedMidi.push (e))
                recordedMidiDropped.fetch_add (1, std::memory_order_relaxed);
        }
    }
}

void AudioEngine::setTrackRecordSource (int t, int instrumentChannel) noexcept
{
    if (juce::isPositiveAndBelow (t, tl::maxTracks))
        trackChannels[t].recordSource.store (validChannel (instrumentChannel) ? instrumentChannel : -1);
}

int AudioEngine::getTrackRecordSource (int t) const noexcept
{
    return juce::isPositiveAndBelow (t, tl::maxTracks) ? trackChannels[t].recordSource.load() : -1;
}

void AudioEngine::setTrackGain (int t, float linear) noexcept
{
    if (juce::isPositiveAndBelow (t, tl::maxTracks))
        trackChannels[t].gain.store (linear);
}

void AudioEngine::setTrackPan (int t, float pan) noexcept
{
    if (juce::isPositiveAndBelow (t, tl::maxTracks))
        trackChannels[t].pan.store (pan);
}

void AudioEngine::setTrackRecordsNotes (int t, bool on) noexcept
{
    if (juce::isPositiveAndBelow (t, tl::maxTracks))
        trackChannels[t].recordsNotes.store (on);
}

void AudioEngine::setTrackMute (int t, bool m) noexcept
{
    if (juce::isPositiveAndBelow (t, tl::maxTracks))
        trackChannels[t].mute.store (m);
}

void AudioEngine::setTrackSolo (int t, bool s) noexcept
{
    if (juce::isPositiveAndBelow (t, tl::maxTracks))
        trackChannels[t].solo.store (s);
}

void AudioEngine::setTrackArmed (int t, bool on) noexcept
{
    if (juce::isPositiveAndBelow (t, tl::maxTracks))
        trackChannels[t].armed.store (on);
}

float AudioEngine::takeTrackPeak (int t) noexcept
{
    return juce::isPositiveAndBelow (t, tl::maxTracks) ? trackChannels[t].peak.exchange (0.0f) : 0.0f;
}

bool AudioEngine::takeTrackClip (int t) noexcept
{
    return juce::isPositiveAndBelow (t, tl::maxTracks) && trackChannels[t].clip.exchange (false);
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

void AudioEngine::inputSignal (const LiveSource& src, const float* const* inputs, int numInputs,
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
        case tl::SourceKind::instrument:   // MIDI: vem do plugin (renderInstrumentPlugin)
        case tl::SourceKind::none:
            break;
    }
}

void AudioEngine::channelSignal (int c, const float*& left, const float*& right) const noexcept
{
    left = right = nullptr;
    if (validChannel (c) && instruments[c].rendered)   // sem plugin/entrada (ou trocando o instrumento): indisponível
    {
        left = instrumentBus.getReadPointer (2 * c);
        right = instrumentBus.getReadPointer (2 * c + 1);
    }
}

void AudioEngine::recordTracks (int numSamples) noexcept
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
        channelSignal (recordChannels[i], l, r);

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

void AudioEngine::mixTracks (int numSamples) noexcept
{
    float* mixL = mixBus.getWritePointer (0);
    float* mixR = mixBus.getWritePointer (1);
    const bool recording = getTransportState() == TransportState::recording;

    for (int i = 0; i < tl::maxTracks; ++i)
    {
        const auto& b = trackBlocks[i];
        auto& t = trackChannels[i];

        // Medidor: armada ou gravando = canal de instrumento gravado (antes do ganho), se rodando; senão a
        // reprodução depois do fader.
        const bool recordingThis = recording && activeTrackWriters[i] != nullptr;
        const float* l = nullptr;
        const float* r = nullptr;
        channelSignal (recordingThis ? recordChannels[i] : b.armedChannel, l, r);
        const bool meterLive = l != nullptr;

        float peak = 0.0f;
        if (meterLive)
            peak = juce::jmax (peakOf (l, numSamples), peakOf (r, numSamples));

        // Reprodução da faixa (depois do fader).
        if (timelineRendered && b.gain > 0.0f)
        {
            const float gl = b.gain * tl::panLeft (b.pan), gr = b.gain * tl::panRight (b.pan);
            const float* pl = slotBus.getReadPointer (2 * i);
            const float* pr = slotBus.getReadPointer (2 * i + 1);
            juce::FloatVectorOperations::addWithMultiply (mixL, pl, gl, numSamples);
            juce::FloatVectorOperations::addWithMultiply (mixR, pr, gr, numSamples);
            if (! meterLive)
                peak = juce::jmax (gl * peakOf (pl, numSamples), gr * peakOf (pr, numSamples));
        }

        // Faixa de notas: o que o instrumento dela soa, depois dos dois volumes.
        if (! meterLive && timelineRendered && b.gain > 0.0f && currentPlan != nullptr)
        {
            const int c = t.recordSource.load (std::memory_order_relaxed);
            if (validChannel (c) && (currentPlan->plan->tracks[(size_t) c] & (1u << i)) != 0)
            {
                channelSignal (c, l, r);
                if (l != nullptr)
                    peak = juce::jmax (peak, b.gain * instruments[c].blockGain * juce::jmax (peakOf (l, numSamples), peakOf (r, numSamples)));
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

void AudioEngine::mixInstruments (int numSamples) noexcept
{
    // Som ao vivo: uma vez por canal com "ouvir" (duas faixas no mesmo instrumento não dobram), com o ganho dele.
    float* mixL = mixBus.getWritePointer (0);
    float* mixR = mixBus.getWritePointer (1);
    for (int c = 0; c < tl::maxInstruments; ++c)
    {
        const auto& ch = instruments[c];
        if (! (ch.live || ch.sequenced) || ! ch.rendered || ch.blockGain <= 0.0f)
            continue;
        juce::FloatVectorOperations::addWithMultiply (mixL, instrumentBus.getReadPointer (2 * c), ch.blockGain * ch.sequenceL * tl::panLeft (ch.blockPan), numSamples);
        juce::FloatVectorOperations::addWithMultiply (mixR, instrumentBus.getReadPointer (2 * c + 1), ch.blockGain * ch.sequenceR * tl::panRight (ch.blockPan), numSamples);
    }
}

void AudioEngine::processMaster (float* const* outputs, int numOutputs, int numSamples) noexcept
{
    const float gain = masterGain.load (std::memory_order_relaxed);
    mixBus.applyGain (0, numSamples, gain);
    const float limited = outputLimiterOn.load (std::memory_order_relaxed)
                            ? outputLimiter.process (mixBus.getWritePointer (0), mixBus.getWritePointer (1), numSamples)
                            : 1.0f;

    const int pair = outputPair.load (std::memory_order_relaxed);
    float* outL = (pair < numOutputs)     ? outputs[pair]     : nullptr;
    float* outR = (pair + 1 < numOutputs) ? outputs[pair + 1] : nullptr;
    if (outL != nullptr) juce::FloatVectorOperations::copy (outL, mixBus.getReadPointer (0), numSamples);
    if (outR != nullptr) juce::FloatVectorOperations::copy (outR, mixBus.getReadPointer (1), numSamples);

    const float pl = mixBus.getMagnitude (0, 0, numSamples);
    const float pr = mixBus.getMagnitude (1, 0, numSamples);
    storePeak (masterPeakL, pl);
    storePeak (masterPeakR, pr);
    if (limited <= 0.5f)
        masterClip.store (true, std::memory_order_relaxed);
}

} // namespace bb
