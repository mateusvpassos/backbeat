#include "instruments/SonsInstrument.h"

#include "util/BuiltinIds.h"

#include <cmath>

namespace bb::inst
{

namespace
{
    constexpr double lfoHz = 5.4;
    constexpr float bendRangeCents = 200.0f;
    constexpr float wheelCents = 45.0f;

    int indexOf (const juce::String& id)
    {
        const auto& all = presets();
        for (size_t i = 0; i < all.size(); ++i)
            if (all[i].id == id)
                return (int) i;
        return -1;
    }
}

SonsInstrument::SonsInstrument (std::shared_ptr<SampleLibrary> sampleLibrary)
    : BuiltinInstrument ("Sons Backbeat", builtin::sons), samples (std::move (sampleLibrary))
{
    synthFallback (presets().front());   // monta as tabelas aqui (thread de mensagens), nunca no primeiro bloco
    if (samples != nullptr && presets().front().sample.isNotEmpty())
        samples->requestLoad (presets().front().sample);
}

void SonsInstrument::setPreset (const juce::String& id)
{
    const int i = indexOf (id);
    if (i >= 0)
    {
        if (const auto& sample = presets()[(size_t) i].sample; samples != nullptr && sample.isNotEmpty())
            samples->requestLoad (sample);
        presetIndex.store (i);
        // como o Overtone (setPreset): a profundidade do vibrato muda já, sem esperar o note-on
        pendingVib.store (synthFallback (presets()[(size_t) i]).vib);
    }
}

juce::String SonsInstrument::getPresetId() const
{
    return presets()[(size_t) presetIndex.load()].id;
}

void SonsInstrument::setKnobs (const Knobs& k)
{
    cutoff.store (juce::jlimit (0.0f, 1.0f, k.cutoff));
    reso.store (juce::jlimit (0.0f, 1.0f, k.reso));
    attack.store (juce::jlimit (0.0f, 1.0f, k.attack));
    release.store (juce::jlimit (0.0f, 1.0f, k.release));
    reverb.store (juce::jlimit (0.0f, 1.0f, k.reverb));
    delay.store (juce::jlimit (0.0f, 1.0f, k.delay));
    vibrato.store (juce::jlimit (0.0f, 1.0f, k.vibrato));
}

Knobs SonsInstrument::getKnobs() const
{
    Knobs k;
    k.cutoff = cutoff.load();
    k.reso = reso.load();
    k.attack = attack.load();
    k.release = release.load();
    k.reverb = reverb.load();
    k.delay = delay.load();
    k.vibrato = vibrato.load();
    return k;
}

void SonsInstrument::prepareToPlay (double sampleRate, int)
{
    sr = sampleRate;
    for (auto& v : voices)
        v.prepare (sampleRate);
    fx.prepare (sampleRate);

    nextAge = 1;
    sustainPedal = false;
    bendCents = bendTarget = 0;
    wheel = 0;
    presetVib = 0;
    vibDepth = 0;
    lfoPhase = 0;
    bendCoef = (float) (1.0 - std::exp (-1.0 / (0.01 * sampleRate)));
    vibCoef = (float) (1.0 - std::exp (-1.0 / (0.05 * sampleRate)));
    controls.pitch = pitch;
    activeVoices.store (0);
}

void SonsInstrument::noteOn (int note, int velocity)
{
    const auto& chosen = presets()[(size_t) presetIndex.load (std::memory_order_relaxed)];

    // som gravado com amostras já na memória: zona mais próxima (com o shift); senão o fallback sintetizado
    const Zone* zone = nullptr;
    if (chosen.sample.isNotEmpty() && samples != nullptr)
        if (const auto* zones = samples->zonesIfLoaded (chosen.sample))
            zone = pickZone (*zones, note + chosen.sampleShift, velocity);
    const auto& p = zone != nullptr ? chosen : synthFallback (chosen);

    // voz livre; senão rouba a mais antiga (soando ou soltando)
    SynthVoice* target = nullptr;
    for (auto& v : voices)
        if (! v.isSounding())
        {
            target = &v;
            break;
        }
    if (target == nullptr)
    {
        target = &voices[0];
        for (auto& v : voices)
            if (v.getAge() < target->getAge())
                target = &v;
    }

    target->start (p, note, velocity, attackMul, nextAge++, zone);
    presetVib = p.vib;   // como o Overtone: a profundidade do vibrato segue o último som tocado
}

void SonsInstrument::noteOff (int note)
{
    for (auto& v : voices)
        if (v.isSounding() && ! v.isReleased() && v.getNote() == note && ! v.sustained)
        {
            if (sustainPedal)
                v.sustained = true;
            else
                v.release (releaseMul);
        }
}

void SonsInstrument::releaseAll()
{
    sustainPedal = false;
    for (auto& v : voices)
    {
        v.sustained = false;
        v.release (releaseMul);
    }
}

// Bytes crus (sem juce::MidiMessage, que aloca para SysEx); SysEx e mensagens curtas demais são ignorados.
void SonsInstrument::handleMidi (const juce::uint8* data, int size)
{
    if (size < 2 || data[0] < 0x80 || data[0] >= 0xf0)
        return;

    const int type = data[0] & 0xf0;
    const int d1 = data[1] & 0x7f;
    const int d2 = size > 2 ? (data[2] & 0x7f) : 0;

    if (type == 0x90 && d2 > 0)
        noteOn (d1, d2);
    else if (type == 0x80 || type == 0x90)
        noteOff (d1);
    else if (type == 0xe0)
        bendTarget = (float) ((d1 | (d2 << 7)) - 8192) / 8192.0f * bendRangeCents;
    else if (type == 0xb0)
    {
        const int cc = d1;
        const int value = d2;
        if (cc == 1)
            wheel = (float) value / 127.0f;
        else if (cc == 64)
        {
            sustainPedal = value >= 64;
            if (! sustainPedal)
                for (auto& v : voices)
                    if (v.sustained)
                    {
                        v.sustained = false;
                        v.release (releaseMul);
                    }
        }
        else if (cc == 120 || cc == 123)
            releaseAll();
    }
}

void SonsInstrument::renderChunk (float* left, float* right, int numSamples)
{
    const float vibTarget = presetVib + (vibrato.load (std::memory_order_relaxed) + wheel) * wheelCents;
    const double lfoInc = lfoHz / sr;

    for (int i = 0; i < numSamples; ++i)
    {
        bendCents += (bendTarget - bendCents) * bendCoef;
        vibDepth += (vibTarget - vibDepth) * vibCoef;
        const float lfo = (float) std::sin (juce::MathConstants<double>::twoPi * lfoPhase);
        lfoPhase += lfoInc;
        if (lfoPhase >= 1.0)
            lfoPhase -= 1.0;
        const float cents = bendCents + lfo * vibDepth;
        pitch[i] = cents == 0.0f ? 1.0f : std::exp2 (cents / 1200.0f);
        mono[i] = 0.0f;
    }

    for (auto& v : voices)
        if (v.isActive())
            v.render (mono, numSamples, controls);

    fx.process (mono, left, right, numSamples);
}

void SonsInstrument::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;

    if (const float v = pendingVib.exchange (-1.0f, std::memory_order_relaxed); v >= 0.0f)
        presetVib = v;

    // knobs do bloco
    const float c = cutoff.load (std::memory_order_relaxed);
    controls.cutoffMul = std::exp2 ((c - 0.5f) * 5.0f);
    controls.qAddDb = reso.load (std::memory_order_relaxed) * 16.0f;
    attackMul = std::exp2 ((attack.load (std::memory_order_relaxed) - 0.5f) * 7.0f);
    releaseMul = std::exp2 ((release.load (std::memory_order_relaxed) - 0.5f) * 6.0f);

    double bpm = 120.0;
    if (auto* head = getPlayHead())
        if (const auto pos = head->getPosition())
            if (const auto b = pos->getBpm(); b.hasValue() && *b > 0)
                bpm = *b;
    fx.setTargets (reverb.load (std::memory_order_relaxed), delay.load (std::memory_order_relaxed), bpm);

    const int numSamples = buffer.getNumSamples();
    float* left = buffer.getWritePointer (0);
    float* right = buffer.getNumChannels() > 1 ? buffer.getWritePointer (1) : nullptr;
    for (int ch = 2; ch < buffer.getNumChannels(); ++ch)
        buffer.clear (ch, 0, numSamples);

    float scratchRight[FxChain::maxChunk];
    auto renderTo = [&] (int from, int to)
    {
        while (from < to)
        {
            const int n = std::min (FxChain::maxChunk, to - from);
            renderChunk (left + from, right != nullptr ? right + from : scratchRight, n);
            from += n;
        }
    };

    int pos = 0;
    for (const auto event : midi)
    {
        const int at = juce::jlimit (0, numSamples, event.samplePosition);
        renderTo (pos, at);
        pos = at;
        handleMidi (event.data, event.numBytes);
    }
    renderTo (pos, numSamples);

    int count = 0;
    for (const auto& v : voices)
        if (v.isSounding())
            ++count;
    activeVoices.store (count, std::memory_order_relaxed);
}

juce::String SonsInstrument::presetStateBase64 (const juce::String& presetId)
{
    juce::XmlElement xml ("SonsBackbeat");
    xml.setAttribute ("preset", presetId);
    juce::MemoryBlock block;
    copyXmlToBinary (xml, block);
    return block.toBase64Encoding();
}

void SonsInstrument::getStateInformation (juce::MemoryBlock& dest)
{
    juce::XmlElement xml ("SonsBackbeat");
    xml.setAttribute ("preset", getPresetId());
    const auto k = getKnobs();
    xml.setAttribute ("cutoff", (double) k.cutoff);
    xml.setAttribute ("reso", (double) k.reso);
    xml.setAttribute ("attack", (double) k.attack);
    xml.setAttribute ("release", (double) k.release);
    xml.setAttribute ("reverb", (double) k.reverb);
    xml.setAttribute ("delay", (double) k.delay);
    xml.setAttribute ("vibrato", (double) k.vibrato);
    copyXmlToBinary (xml, dest);
}

void SonsInstrument::setStateInformation (const void* data, int sizeInBytes)
{
    const auto xml = getXmlFromBinary (data, sizeInBytes);
    if (xml == nullptr || ! xml->hasTagName ("SonsBackbeat"))
        return;

    setPreset (xml->getStringAttribute ("preset", "piano"));
    const Knobs d;
    Knobs k;
    k.cutoff = (float) xml->getDoubleAttribute ("cutoff", d.cutoff);
    k.reso = (float) xml->getDoubleAttribute ("reso", d.reso);
    k.attack = (float) xml->getDoubleAttribute ("attack", d.attack);
    k.release = (float) xml->getDoubleAttribute ("release", d.release);
    k.reverb = (float) xml->getDoubleAttribute ("reverb", d.reverb);
    k.delay = (float) xml->getDoubleAttribute ("delay", d.delay);
    k.vibrato = (float) xml->getDoubleAttribute ("vibrato", d.vibrato);
    setKnobs (k);
}

} // namespace bb::inst
