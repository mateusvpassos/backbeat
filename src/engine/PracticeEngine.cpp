#include "engine/PracticeEngine.h"

#include "engine/ClickSound.h"
#include "instruments/DrumKitInstrument.h"
#include "instruments/SonsInstrument.h"

#include <algorithm>
#include <cmath>
#include <thread>

namespace bb
{

namespace
{
    constexpr double eventEpsilon = 1.0e-9;   // evento "na" amostra: tolera o arredondamento de base + n × passo
    constexpr float clickGain = 0.5f;
    constexpr double tailSeconds = 3.0;       // depois de parar, a banda ainda roda isto (cauda do reverb/release)
    constexpr int midiBytesPerEvent = 16;      // MidiBuffer: posição + tamanho + 3 bytes, com folga

    inst::Kit kitFromName (const juce::String& name)
    {
        if (name == "eletronico") return inst::Kit::eletronico;
        if (name == "808")        return inst::Kit::b808;
        if (name == "lofi")       return inst::Kit::lofi;
        return inst::Kit::acustico;
    }

    std::unique_ptr<juce::AudioPluginInstance> createBandInstrument (const juce::String& preset, bool drums,
                                                                     const juce::String& kit)
    {
        if (drums)
        {
            auto d = std::make_unique<inst::DrumKitInstrument>();
            d->setKit (kitFromName (kit));
            return d;
        }
        auto s = std::make_unique<inst::SonsInstrument>();
        if (preset.isNotEmpty())
            s->setPreset (preset);
        return s;
    }
}

PracticeEngine::PracticeEngine() = default;

PracticeEngine::~PracticeEngine()
{
    // O dono já tirou o AudioEngine do dispositivo: ninguém mais renderiza a banda.
    if (band != nullptr)
        for (auto& p : band->parts)
            if (p.plugin != nullptr)
                p.plugin->releaseResources();
}

// ---------------------------------------------------------------------------
// Ciclo de vida (stream parado)
// ---------------------------------------------------------------------------

void PracticeEngine::prepare (double sampleRate, int maxBlockSize)
{
    // Dispositivo reaberto no meio da prática: o relógio continua de onde estava (na taxa nova).
    if (state != State::idle)
    {
        base = curPos;
        elapsed = 1;
    }
    if (sr > 0.0 && tailRemaining > 0)
        tailRemaining = (std::int64_t) ((double) tailRemaining * sampleRate / sr);
    sr = sampleRate;
    maxBlock = juce::jmax (1, maxBlockSize);
    preparedRate = sampleRate;
    preparedBlock = maxBlock;

    blockPos.assign ((size_t) maxBlock, 0.0);
    bandBus.setSize (2, maxBlock, false, true, false);
    levelStep = (float) (1.0 / juce::jmax (1.0, 0.010 * sampleRate));   // 0..1 em 10 ms

    // Cliques da contagem: os mesmos do metrônomo (tempo 1 mais agudo).
    clickLength = clickLengthFor (sampleRate);
    makeClick (clickAccent, sampleRate, clickAccentHz, clickAccentLevel);
    makeClick (clickBeat, sampleRate, clickBeatHz, clickBeatLevel);
    clickData = nullptr;

    if (band != nullptr)
        prepareBand (*band, sampleRate, maxBlock);
    activeBandId = 0;   // o render reencontra a banda e o índice
}

void PracticeEngine::deviceStopped()
{
    preparedRate = 0.0;
    if (band != nullptr)
        for (auto& p : band->parts)
            if (p.plugin != nullptr)
                p.plugin->releaseResources();
}

void PracticeEngine::prepareBand (Band& b, double rate, int bs)
{
    int channels = 2;
    for (auto& p : b.parts)
    {
        if (p.plugin == nullptr)
            continue;
        p.plugin->setNonRealtime (false);
        p.plugin->setRateAndBufferSizeDetails (rate, bs);
        p.plugin->prepareToPlay (rate, bs);
        channels = juce::jmax (channels, p.plugin->getTotalNumInputChannels(), p.plugin->getTotalNumOutputChannels());
    }
    b.scratch.setSize (channels, bs, false, true, false);
}

// ---------------------------------------------------------------------------
// Thread de mensagens
// ---------------------------------------------------------------------------

void PracticeEngine::load (std::shared_ptr<const std::vector<BandEvent>> events, std::vector<juce::String> partPresets,
                           std::vector<bool> partIsDrums, juce::String kit)
{
    auto next = std::make_unique<Band>();
    next->id = nextBandId++;
    next->events = events != nullptr ? std::move (events) : std::make_shared<const std::vector<BandEvent>>();
    next->parts.resize (partPresets.size());
    for (size_t i = 0; i < partPresets.size(); ++i)
    {
        auto& p = next->parts[i];
        p.drums = i < partIsDrums.size() && partIsDrums[i];
        p.plugin = factory != nullptr ? factory (partPresets[i], p.drums, kit)
                                      : createBandInstrument (partPresets[i], p.drums, kit);
        p.midi.ensureSize ((size_t) ((128 + 2 * maxNoteOnsPerBlock) * midiBytesPerEvent));
    }
    if (preparedRate > 0.0)
        prepareBand (*next, preparedRate, preparedBlock);
    else
        next->scratch.setSize (2, 512, false, true, false);

    // Padrão de Dekker (seq_cst), como o setTimelinePlayer: depois do laço a thread de áudio ou já viu a banda
    // nova, ou saiu do render da anterior.
    publishedBand.store (next.get());
    while (bandInUse.load())
        std::this_thread::yield();

    std::swap (band, next);
    if (next != nullptr)
        for (auto& p : next->parts)
            if (p.plugin != nullptr)
                p.plugin->releaseResources();
}   // a banda anterior é destruída aqui

bool PracticeEngine::push (const Command& c) noexcept
{
    // 32 pedidos entre dois blocos: só com a thread de áudio parada (pedido perdido).
    const bool ok = commands.push (c);
    jassert (ok);
    return ok;
}

void PracticeEngine::start (double fromSec, double countInSec, double speedFactor, int countInBeats, double beatSec)
{
    Command c;
    c.type = Cmd::start;
    c.fromSec = fromSec;
    c.countInSec = countInSec;
    c.speed = speedFactor;
    c.beats = countInBeats;
    c.beatSec = beatSec;
    push (c);
}

void PracticeEngine::pause() noexcept   { Command c; c.type = Cmd::pause;  push (c); }
void PracticeEngine::resume() noexcept  { Command c; c.type = Cmd::resume; push (c); }
void PracticeEngine::stop() noexcept    { Command c; c.type = Cmd::stop;   push (c); }

void PracticeEngine::setLoop (double fromSec, double toSec) noexcept
{
    loopRange.store ({ fromSec, toSec });   // SeqLock: um escritor (thread de mensagens)
}

// ---------------------------------------------------------------------------
// Thread de áudio
// ---------------------------------------------------------------------------

std::size_t PracticeEngine::firstEventFrom (const Band* b, double sec, bool inclusive) const noexcept
{
    if (b == nullptr || b->events == nullptr)
        return 0;
    const auto& ev = *b->events;
    const auto it = std::partition_point (ev.begin(), ev.end(), [sec, inclusive] (const BandEvent& e)
    {
        return inclusive ? e.sec < sec - eventEpsilon : e.sec <= sec + eventEpsilon;
    });
    return (std::size_t) (it - ev.begin());
}

void PracticeEngine::releaseSounding (Band* b, int offset) noexcept
{
    if (b == nullptr)
        return;
    for (auto& part : b->parts)
    {
        const std::uint8_t status = part.drums ? 0x89 : 0x80;
        for (int n = 0; n < 128; ++n)
            if (part.sounding[(size_t) n])
            {
                const std::uint8_t d[3] = { status, (std::uint8_t) n, 0 };
                part.midi.addEvent (d, 3, offset);
                part.sounding[(size_t) n] = false;
            }
    }
}

void PracticeEngine::beginSection (Band* b, double fromSec) noexcept
{
    sectionFrom = fromSec;
    base = fromSec - countIn;
    elapsed = 0;
    curPos = base;
    frozen = false;
    // cliques em from - k × clickBeat; os anteriores ao começo da antecedência não tocam
    clickIndex = countIn > 0.0 ? 0 : countBeats;
    while (clickIndex < countBeats && fromSec - (countBeats - clickIndex) * clickSpacing < base - eventEpsilon)
        ++clickIndex;
    firstClick = clickIndex;
    eventIndex = firstEventFrom (b, fromSec, true);
}

void PracticeEngine::applyCommands (Band* b) noexcept
{
    Command c;
    while (commands.pop (c))
    {
        switch (c.type)
        {
            case Cmd::start:
                releaseSounding (b, 0);
                speed = juce::jlimit (0.1, 4.0, c.speed);
                countIn = juce::jmax (0.0, c.countInSec);
                countBeats = juce::jmax (1, c.beats);
                clickSpacing = c.beatSec > 0.0 ? c.beatSec : countIn / countBeats;
                beginSection (b, c.fromSec);
                tailRemaining = 0;
                state = State::running;
                break;
            case Cmd::pause:
                if (state == State::running)
                {
                    state = State::paused;
                    releaseSounding (b, 0);
                }
                break;
            case Cmd::resume:
                if (state == State::paused)
                {
                    state = State::running;
                    base = curPos;   // próxima amostra = curPos + 1 passo
                    elapsed = 1;
                }
                break;
            case Cmd::stop:
                if (state != State::idle)
                {
                    state = State::idle;
                    frozen = false;
                    releaseSounding (b, 0);
                    tailRemaining = (std::int64_t) (tailSeconds * sr);
                }
                break;
        }
    }
    running.store (state != State::idle, std::memory_order_relaxed);
    playing.store (state == State::running, std::memory_order_relaxed);
}

void PracticeEngine::capture (const juce::MidiBuffer& slotMidi, int numSamples) noexcept
{
    for (const auto m : slotMidi)
    {
        if (m.numBytes < 3)
            continue;
        const int type = m.data[0] & 0xf0;
        if (type != 0x90 && type != 0x80)
            continue;
        if (numStashed >= maxStashed)
        {
            playerDropped.fetch_add (1, std::memory_order_relaxed);
            continue;
        }
        auto& s = stashed[(size_t) numStashed++];
        s.offset = juce::jlimit (0, juce::jmax (0, numSamples - 1), m.samplePosition);
        s.note = (std::uint8_t) (m.data[1] & 0x7f);
        s.velocity = (std::uint8_t) (m.data[2] & 0x7f);
        s.on = type == 0x90 && s.velocity > 0;
        s.channel = (std::uint8_t) ((m.data[0] & 0x0f) + 1);
    }
}

void PracticeEngine::render (juce::AudioBuffer<float>& mixBus, int numSamples) noexcept
{
    if (sr <= 0.0 || numSamples <= 0 || numSamples > maxBlock || mixBus.getNumChannels() < 2)
    {
        numStashed = 0;
        return;
    }

    // seq_cst nos dois lados: load() espera este render terminar antes de destruir a banda anterior.
    bandInUse.store (true);
    Band* b = publishedBand.load();
    if (b != nullptr && b->id != activeBandId)
    {
        // Banda nova (as notas da anterior foram com ela): retoma do ponto atual, sem repetir o que já passou.
        activeBandId = b->id;
        eventIndex = curPos < sectionFrom ? firstEventFrom (b, sectionFrom, true) : firstEventFrom (b, curPos, false);
    }
    if (b != nullptr)
        for (auto& part : b->parts)
        {
            part.midi.clear();
            part.noteOnsThisBlock = 0;
        }

    applyCommands (b);

    const bool on = bandOn.load (std::memory_order_relaxed);
    if (wasBandOn && ! on)
        releaseSounding (b, 0);
    wasBandOn = on;

    const double hold = holdAt.load (std::memory_order_relaxed);
    const auto loop = loopRange.load();
    const bool looping = loop.to > 0.0 && loop.to > loop.from;
    if (frozen && ! (hold >= 0.0 && curPos >= hold))
    {
        frozen = false;   // holdAt limpo ou movido para frente
        base = curPos;
        elapsed = 1;
    }

    const double step = speed / sr;
    const auto* ev = b != nullptr ? b->events.get() : nullptr;
    const std::size_t numEvents = ev != nullptr ? ev->size() : 0;
    const bool advancing = state == State::running;
    float* mixL = mixBus.getWritePointer (0);
    float* mixR = mixBus.getWritePointer (1);

    for (int i = 0; i < numSamples; ++i)
    {
        if (advancing && ! frozen)
        {
            double p = base + (double) elapsed * step;
            ++elapsed;
            if (looping && p >= loop.to)
            {
                releaseSounding (b, i);
                beginSection (b, loop.from);   // volta com a contagem
                p = base;
                elapsed = 1;
            }
            if (hold >= 0.0 && p >= hold)
            {
                p = curPos < hold ? hold : curPos;   // para exatamente em holdAt (ou onde está, se já passou)
                frozen = true;
            }
            curPos = p;
        }
        blockPos[(size_t) i] = curPos;

        if (advancing)
        {
            while (clickIndex < countBeats && sectionFrom - (countBeats - clickIndex) * clickSpacing <= curPos + eventEpsilon)
            {
                clickData = clickIndex == firstClick ? clickAccent.getReadPointer (0) : clickBeat.getReadPointer (0);
                clickPos = 0;
                ++clickIndex;
            }

            while (eventIndex < numEvents && (*ev)[eventIndex].sec <= curPos + eventEpsilon)
            {
                const auto& e = (*ev)[eventIndex++];
                if ((looping && e.sec >= loop.to) || e.part >= b->parts.size())
                    continue;
                auto& part = b->parts[e.part];
                const int note = e.note & 0x7f;
                const std::uint8_t channel = part.drums ? 9 : 0;
                if (e.on && e.velocity > 0)
                {
                    if (! on || part.noteOnsThisBlock >= maxNoteOnsPerBlock)
                        continue;   // banda desligada (ou bloco cheio): nenhuma nota nova
                    ++part.noteOnsThisBlock;
                    const std::uint8_t d[3] = { (std::uint8_t) (0x90 | channel), (std::uint8_t) note,
                                                (std::uint8_t) juce::jmin (127, (int) e.velocity) };
                    part.midi.addEvent (d, 3, i);
                    part.sounding[(size_t) note] = true;
                }
                else if (part.sounding[(size_t) note])
                {
                    const std::uint8_t d[3] = { (std::uint8_t) (0x80 | channel), (std::uint8_t) note, 0 };
                    part.midi.addEvent (d, 3, i);
                    part.sounding[(size_t) note] = false;
                }
            }
        }

        if (clickData != nullptr)
        {
            const float v = clickData[clickPos] * clickGain;
            mixL[i] += v;
            mixR[i] += v;
            if (++clickPos >= clickLength)
                clickData = nullptr;
        }
    }

    // Notas do jogador com a posição da música na amostra de cada uma (parado ou pausado: descartadas).
    if (state == State::running)
        for (int k = 0; k < numStashed; ++k)
        {
            const auto& s = stashed[(size_t) k];
            if (! playerNotes.push ({ blockPos[(size_t) s.offset], s.note, s.velocity, s.on, s.channel }))
                playerDropped.fetch_add (1, std::memory_order_relaxed);
        }
    numStashed = 0;

    // Banda: roda enquanto há MIDI, ou soando (volume > 0) com o relógio ativo ou na cauda depois de parar.
    if (state == State::idle && tailRemaining > 0)
        tailRemaining -= numSamples;
    const float target = on ? bandGain.load (std::memory_order_relaxed) : 0.0f;
    bool anyMidi = false;
    if (b != nullptr)
        for (auto& part : b->parts)
            anyMidi = anyMidi || ! part.midi.isEmpty();
    const bool active = state != State::idle || tailRemaining > 0;
    const bool audible = level > 0.0f || target > 0.0f;

    if (b != nullptr && (anyMidi || (audible && active)))
    {
        bandBus.clear (0, numSamples);
        auto& scratch = b->scratch;
        for (auto& part : b->parts)
        {
            if (part.plugin == nullptr)
                continue;
            scratch.setSize (scratch.getNumChannels(), numSamples, false, false, true);   // sem realocar
            scratch.clear();
            part.plugin->processBlock (scratch, part.midi);
            const int outs = juce::jmin (part.plugin->getTotalNumOutputChannels(), scratch.getNumChannels());
            if (outs <= 0)
                continue;
            bandBus.addFrom (0, 0, scratch, 0, 0, numSamples);
            bandBus.addFrom (1, 0, scratch, outs > 1 ? 1 : 0, 0, numSamples);
        }

        const float* bl = bandBus.getReadPointer (0);
        const float* br = bandBus.getReadPointer (1);
        for (int i = 0; i < numSamples; ++i)
        {
            if (level != target)
                level += juce::jlimit (-levelStep, levelStep, target - level);
            mixL[i] += bl[i] * level;
            mixR[i] += br[i] * level;
        }
    }
    else
    {
        const float moved = levelStep * (float) numSamples;
        level += juce::jlimit (-moved, moved, target - level);
    }
    bandInUse.store (false);

    position.store (curPos, std::memory_order_relaxed);
}

} // namespace bb
