#include "instruments/DrumKitInstrument.h"

#include "util/BuiltinIds.h"

#include <cmath>

namespace bb::inst
{

namespace
{
    constexpr float sampleGain = 0.85f;      // g.gain do sampleDrum
    constexpr int ghostBelowVelocity = 35;   // nota 38 abaixo disso toca a "caixa fraca"
    constexpr int sampleFadeOut = 64;        // amostras: rampa no fim do arquivo (sem estalo)

    struct NoteMap
    {
        std::array<signed char, 128> drum {};
        NoteMap()
        {
            drum.fill (-1);
            const auto& t = drumTable();
            for (int i = 0; i < numDrums; ++i)
                if (const int n = t[(size_t) i].gmNote; drum[(size_t) n] < 0)   // ghost (38) fica com a caixa
                    drum[(size_t) n] = (signed char) i;
        }
    };

    const NoteMap& noteMap()
    {
        static const NoteMap m;
        return m;
    }

    const char* const kitNames[] = { "acustico", "eletronico", "808", "lofi" };

    // WaveShaper do Overtone: curva de 256 pontos round(tanh((i/128 - 1) x 2,2) x 12) / 12, interpolada.
    struct Crush
    {
        std::array<float, 256> curve {};
        Crush()
        {
            for (size_t i = 0; i < curve.size(); ++i)
                curve[i] = std::round ((float) std::tanh (((double) i / 128.0 - 1.0) * 2.2) * 12.0f) / 12.0f;
        }
        float operator() (float x) const noexcept
        {
            const float p = (std::clamp (x, -1.0f, 1.0f) + 1.0f) * 127.5f;
            const int i = std::min (254, (int) p);
            return curve[(size_t) i] + (curve[(size_t) i + 1] - curve[(size_t) i]) * (p - (float) i);
        }
    };

    const Crush& crush()
    {
        static const Crush c;
        return c;
    }
}

class DrumKitInstrument::Voice
{
public:
    void prepare (double rate)
    {
        sr = rate;
        synth.prepare (rate);
        active = false;
        declick = 0;
    }

    void startSynth (bool kit808, int base, float gain, std::uint32_t seed, bool toLofi, int drumIndex, std::uint64_t voiceAge)
    {
        begin (toLofi, drumIndex, voiceAge);
        useSample = false;
        synth.start (kit808, base, gain, seed);
    }

    void startSample (const Zone& z, float gain, float rate, bool toLofi, int drumIndex, std::uint64_t voiceAge)
    {
        begin (toLofi, drumIndex, voiceAge);
        useSample = true;
        data = z.audio.getReadPointer (0);
        length = z.audio.getNumSamples();
        pos = 0;
        step = z.sampleRate / sr * rate;
        sampleLevel = gain;
    }

    void choke()
    {
        if (active && chokeStep == 0.0f)
            chokeStep = 1.0f / (float) (0.01 * sr);
    }

    bool isActive() const noexcept { return active || declick != 0.0f; }
    bool isSounding() const noexcept { return active; }
    bool toLofi() const noexcept { return lofi; }
    int getDrum() const noexcept { return drum; }
    std::uint64_t getAge() const noexcept { return age; }

    // soma em out; tmp (>= n) é rascunho da voz sintetizada
    void render (float* out, float* tmp, int n) noexcept
    {
        if (! useSample && active)
        {
            for (int i = 0; i < n; ++i)
                tmp[i] = 0.0f;
            synth.render (tmp, n);
        }

        for (int i = 0; i < n; ++i)
        {
            float y = 0.0f;
            if (active)
            {
                if (useSample)
                {
                    const int i0 = (int) pos;
                    if (i0 >= length - 1)
                    {
                        active = false;
                    }
                    else
                    {
                        const float frac = (float) (pos - i0);
                        y = sampleLevel * (data[i0] + (data[i0 + 1] - data[i0]) * frac);
                        if (const int left = length - 1 - i0; left < sampleFadeOut)
                            y *= (float) left / (float) sampleFadeOut;
                        pos += step;
                    }
                }
                else
                {
                    y = tmp[i];
                }

                if (active && chokeStep > 0.0f)
                {
                    chokeGain -= chokeStep;
                    if (chokeGain <= 0.0f)
                    {
                        chokeGain = 0.0f;
                        active = false;
                    }
                    y *= chokeGain;
                }
            }

            if (declick != 0.0f)
            {
                y += declick;
                declick = std::abs (declick) <= declickStep ? 0.0f : declick - (declick > 0 ? declickStep : -declickStep);
            }

            out[i] += y;
            lastOut = y;
        }

        if (! useSample && ! synth.isActive())
            active = false;   // a receita acabou dentro deste bloco
    }

private:
    void begin (bool toLofi, int drumIndex, std::uint64_t voiceAge)
    {
        if (isActive())
        {
            declick = lastOut;
            declickStep = std::abs (declick) / (float) (0.002 * sr);
        }
        active = true;
        lofi = toLofi;
        drum = drumIndex;
        age = voiceAge;
        chokeGain = 1.0f;
        chokeStep = 0.0f;
    }

    double sr = 48000.0;
    DrumSynthVoice synth;
    bool active = false, useSample = false, lofi = false;
    int drum = 0;
    std::uint64_t age = 0;

    const float* data = nullptr;
    int length = 0;
    double pos = 0, step = 1;
    float sampleLevel = 0;

    float chokeGain = 1, chokeStep = 0;
    float lastOut = 0, declick = 0, declickStep = 0;
};

DrumKitInstrument::DrumKitInstrument (std::shared_ptr<SampleLibrary> sampleLibrary)
    : BuiltinInstrument ("Bateria Backbeat", builtin::bateria), samples (std::move (sampleLibrary)),
      voices (new Voice[maxVoices])
{
    noteMap();   // inicializa as tabelas aqui (thread de mensagens), nunca no primeiro bloco
    crush();
    drumTable();
    if (samples != nullptr)
        samples->requestLoad ("drums");
}

DrumKitInstrument::~DrumKitInstrument() = default;

void DrumKitInstrument::setKit (Kit k)
{
    if ((k == Kit::acustico || k == Kit::lofi) && samples != nullptr)
        samples->requestLoad ("drums");
    kit.store ((int) k);
}

Kit DrumKitInstrument::getKit() const
{
    return (Kit) kit.load();
}

void DrumKitInstrument::seedRandom (std::uint32_t seed)
{
    pendingSeed.store (seed != 0 ? seed : 1u);
}

void DrumKitInstrument::prepareToPlay (double sampleRate, int)
{
    sr = sampleRate;
    for (int i = 0; i < maxVoices; ++i)
        voices[i].prepare (sampleRate);
    lofiFilter.lowpass (sampleRate, 2600.0, 0.5);
    lofiFilter.reset();
    nextAge = 1;
    zonesBuiltFor = nullptr;
    zoneCount.fill (0);
    roundRobin.fill (0);
    activeVoices.store (0);
}

std::uint32_t DrumKitInstrument::nextRandom() noexcept
{
    rng ^= rng << 13;
    rng ^= rng >> 17;
    rng ^= rng << 5;
    return rng;
}

// Agrupa as zonas da biblioteca por peça (tabela fixa: sem alocação; compara strings sem copiar).
void DrumKitInstrument::refreshZones()
{
    const auto* zones = samples != nullptr ? samples->zonesIfLoaded ("drums") : nullptr;
    if (zones == zonesBuiltFor)
        return;

    zonesBuiltFor = zones;
    zoneCount.fill (0);
    if (zones == nullptr)
        return;

    const auto& table = drumTable();
    for (const auto& z : *zones)
        for (int d = 0; d < numDrums; ++d)
            if (z.group == table[(size_t) d].id)
            {
                auto& n = zoneCount[(size_t) d];
                if (n < maxZonesPerDrum)
                    zoneTable[(size_t) d][(size_t) n++] = &z;
                break;
            }
}

void DrumKitInstrument::noteOn (int note, int velocity)
{
    int drum = noteMap().drum[(size_t) note];
    if (drum < 0)
        return;
    if (drum == drumSnare && velocity < ghostBelowVelocity)
        drum = drumGhost;

    const auto k = (Kit) kit.load (std::memory_order_relaxed);
    const bool wantsSamples = k == Kit::acustico || k == Kit::lofi;
    const bool toLofi = k == Kit::lofi;
    const float level = std::pow ((float) velocity / 127.0f, 1.2f);

    // o chimbal fechado e o do pé cortam o aberto
    if (drum == drumHat || drum == drumPedalHat)
        for (int i = 0; i < maxVoices; ++i)
            if (voices[i].isSounding() && voices[i].getDrum() == drumOpenHat)
                voices[i].choke();

    Voice* target = nullptr;
    for (int i = 0; i < maxVoices; ++i)
        if (! voices[i].isSounding())
        {
            target = &voices[i];
            break;
        }
    if (target == nullptr)
    {
        target = &voices[0];
        for (int i = 0; i < maxVoices; ++i)
            if (voices[i].getAge() < target->getAge())
                target = &voices[i];
    }

    if (wantsSamples)
    {
        refreshZones();
        if (const int n = zoneCount[(size_t) drum]; n > 0)
        {
            int pick;
            if (drum == drumKick || drum == drumSnare)
                pick = std::min (n - 1, velocity * n / 128);
            else
                pick = roundRobin[(size_t) drum] = (roundRobin[(size_t) drum] + 1) % n;

            const float rate = 1.0f + ((float) (nextRandom() >> 8) / 16777216.0f - 0.5f) * 0.015f;
            target->startSample (*zoneTable[(size_t) drum][(size_t) pick], level * sampleGain, rate, toLofi, drum, nextAge++);
            return;
        }
    }

    // sintetizado: peças fora das 8 básicas usam o DRUM_FALLBACK (ghost = caixa x 0,45); o 808 sem receita própria
    // (palmas, cowbell) usa a eletrônica
    float gain = level;
    int base = drum;
    if (base >= 8)
    {
        const auto& info = drumTable()[(size_t) base];
        gain *= info.fallbackGain;
        base = info.fallback;
    }
    target->startSynth (k == Kit::b808, base, gain, nextRandom(), toLofi, drum, nextAge++);
}

// Bytes crus (sem juce::MidiMessage); só note-on com força > 0 (one-shot: note-off e o resto são ignorados).
void DrumKitInstrument::handleMidi (const juce::uint8* data, int size)
{
    if (size < 3 || (data[0] & 0xf0) != 0x90 || data[2] == 0)
        return;
    noteOn (data[1] & 0x7f, data[2] & 0x7f);
}

void DrumKitInstrument::renderChunk (float* left, float* right, int n)
{
    for (int i = 0; i < n; ++i)
        dry[i] = lofi[i] = 0.0f;

    for (int v = 0; v < maxVoices; ++v)
        if (voices[v].isActive())
            voices[v].render (voices[v].toLofi() ? lofi : dry, scratch, n);

    // bus lo-fi: satura em degraus e abafa (sempre roda, para o filtro esvaziar sozinho)
    const auto& shaper = crush();
    for (int i = 0; i < n; ++i)
    {
        const float y = dry[i] + lofiFilter.process (shaper (lofi[i]));
        left[i] = y;
        right[i] = y;
    }
}

void DrumKitInstrument::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;

    if (const auto seed = pendingSeed.exchange (0, std::memory_order_relaxed); seed != 0)
        rng = seed;

    const int numSamples = buffer.getNumSamples();
    float* left = buffer.getWritePointer (0);
    float scratchRight[chunk];
    float* right = buffer.getNumChannels() > 1 ? buffer.getWritePointer (1) : nullptr;
    for (int ch = 2; ch < buffer.getNumChannels(); ++ch)
        buffer.clear (ch, 0, numSamples);

    auto renderTo = [&] (int from, int to)
    {
        while (from < to)
        {
            const int n = std::min (chunk, to - from);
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
    for (int i = 0; i < maxVoices; ++i)
        if (voices[i].isSounding())
            ++count;
    activeVoices.store (count, std::memory_order_relaxed);
}

juce::String DrumKitInstrument::kitStateBase64 (Kit k)
{
    juce::XmlElement xml ("BateriaBackbeat");
    xml.setAttribute ("kit", kitNames[(int) k]);
    juce::MemoryBlock block;
    copyXmlToBinary (xml, block);
    return block.toBase64Encoding();
}

void DrumKitInstrument::getStateInformation (juce::MemoryBlock& dest)
{
    juce::XmlElement xml ("BateriaBackbeat");
    xml.setAttribute ("kit", kitNames[kit.load()]);
    copyXmlToBinary (xml, dest);
}

void DrumKitInstrument::setStateInformation (const void* data, int sizeInBytes)
{
    const auto xml = getXmlFromBinary (data, sizeInBytes);
    if (xml == nullptr || ! xml->hasTagName ("BateriaBackbeat"))
        return;

    const auto name = xml->getStringAttribute ("kit", "acustico");
    for (int i = 0; i < 4; ++i)
        if (name == kitNames[i])
            setKit ((Kit) i);
}

int gmNoteFor (const juce::String& drumId)
{
    const int i = drumIndexFor (drumId);
    return i < 0 ? -1 : drumTable()[(size_t) i].gmNote;
}

juce::String drumIdForNote (int note)
{
    if (note < 0 || note > 127)
        return {};
    const int i = noteMap().drum[(size_t) note];
    return i < 0 ? juce::String() : juce::String (drumTable()[(size_t) i].id);
}

} // namespace bb::inst
