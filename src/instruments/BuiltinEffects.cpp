#include "instruments/BuiltinEffects.h"

#include "instruments/PitchDetector.h"
#include "util/BuiltinIds.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace bb::inst
{

std::function<juce::AudioProcessorEditor* (BuiltinEffect&)> BuiltinEffect::editorFactory;

BuiltinEffect::BuiltinEffect (juce::String n, juce::String id, std::vector<EffectParam> p)
    : juce::AudioPluginInstance (BusesProperties().withInput ("Input", juce::AudioChannelSet::stereo(), true)
                                                  .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      name (std::move (n)), identifier (std::move (id)), params (std::move (p)), values (params.size())
{
    for (size_t i = 0; i < params.size(); ++i)
        values[i].store (params[i].def);
}

void BuiltinEffect::setValue (int index, float v) noexcept
{
    const auto& p = params[(size_t) index];
    if (std::isfinite (v))
        values[(size_t) index].store (juce::jlimit (p.min, p.max, v), std::memory_order_relaxed);
}

void BuiltinEffect::fillInPluginDescription (juce::PluginDescription& d) const
{
    d.name = d.descriptiveName = name;
    d.pluginFormatName = "Backbeat";
    d.category = "Fx";
    d.manufacturerName = "Backbeat";
    d.version = "1.0";
    d.fileOrIdentifier = identifier;
    d.uniqueId = d.deprecatedUid = identifier.hashCode();
    d.isInstrument = false;
    d.numInputChannels = d.numOutputChannels = 2;
    d.hasSharedContainer = false;
}

bool BuiltinEffect::isBusesLayoutSupported (const BusesLayout& layout) const
{
    return layout.getMainInputChannelSet() == juce::AudioChannelSet::stereo()
        && layout.getMainOutputChannelSet() == juce::AudioChannelSet::stereo();
}

void BuiltinEffect::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    if (buffer.getNumChannels() >= 2)
        process (buffer.getWritePointer (0), buffer.getWritePointer (1), buffer.getNumSamples());
}

void BuiltinEffect::getStateInformation (juce::MemoryBlock& dest)
{
    juce::XmlElement xml ("EfeitoBackbeat");
    xml.setAttribute ("efeito", identifier);
    for (size_t i = 0; i < params.size(); ++i)
        xml.setAttribute (params[i].id, (double) getValue ((int) i));
    copyXmlToBinary (xml, dest);
}

void BuiltinEffect::setStateInformation (const void* data, int size)
{
    const auto xml = getXmlFromBinary (data, size);
    if (xml == nullptr || ! xml->hasTagName ("EfeitoBackbeat") || xml->getStringAttribute ("efeito") != identifier)
        return;
    for (size_t i = 0; i < params.size(); ++i)
        setValue ((int) i, (float) xml->getDoubleAttribute (params[i].id, params[i].def));
}

namespace
{

// ---------------------------------------------------------------------------
// EQ: corte de graves, grave (prateleira), médio (sino móvel) e agudo (prateleira). Em 0 dB a banda sai do caminho.
// ---------------------------------------------------------------------------
class Eq final : public BuiltinEffect
{
public:
    enum { corte, grave, medioFreq, medio, agudo };

    Eq() : BuiltinEffect ("EQ Backbeat", builtin::eq,
                          { { "corte", L"Corte grave", 20, 400, 20, 80, L" Hz" },
                            { "grave", L"Grave", -15, 15, 0, 0, L" dB", 1 },
                            { "medioFreq", L"Freq. médio", 200, 6000, 1000, 1000, L" Hz" },
                            { "medio", L"Médio", -15, 15, 0, 0, L" dB", 1 },
                            { "agudo", L"Agudo", -15, 15, 0, 0, L" dB", 1 } }) {}

    void prepareToPlay (double sampleRate, int) override
    {
        sr = sampleRate;
        for (auto& f : filters)
            for (auto& ch : f)
                ch.reset();
        last.fill (std::numeric_limits<float>::quiet_NaN());   // recalcula tudo no próximo bloco
    }

private:
    void update() noexcept
    {
        std::array<float, 5> now;
        for (int i = 0; i < 5; ++i)
            now[(size_t) i] = getValue (i);
        if (now == last)
            return;
        last = now;
        const double top = sr * 0.45;
        set (0, now[corte] > 20.5f, juce::IIRCoefficients::makeHighPass (sr, juce::jmin (top, (double) now[corte]), 0.707));
        set (1, std::abs (now[grave]) > 0.05f, juce::IIRCoefficients::makeLowShelf (sr, 120.0, 0.707, gain (now[grave])));
        set (2, std::abs (now[medio]) > 0.05f, juce::IIRCoefficients::makePeakFilter (sr, juce::jmin (top, (double) now[medioFreq]), 0.9, gain (now[medio])));
        set (3, std::abs (now[agudo]) > 0.05f, juce::IIRCoefficients::makeHighShelf (sr, juce::jmin (top, 6000.0), 0.707, gain (now[agudo])));
    }

    static float gain (float db) { return juce::Decibels::decibelsToGain (db); }

    void set (int band, bool on, const juce::IIRCoefficients& c) noexcept
    {
        if (on && ! active[(size_t) band])
            for (auto& ch : filters[(size_t) band])
                ch.reset();
        active[(size_t) band] = on;
        for (auto& ch : filters[(size_t) band])
            ch.setCoefficients (c);
    }

    void process (float* l, float* r, int n) noexcept override
    {
        update();
        for (size_t b = 0; b < filters.size(); ++b)
            if (active[b])
            {
                filters[b][0].processSamples (l, n);
                filters[b][1].processSamples (r, n);
            }
    }

    double sr = 48000.0;
    std::array<std::array<juce::SingleThreadedIIRFilter, 2>, 4> filters;
    std::array<bool, 4> active {};
    std::array<float, 5> last {};
};

// ---------------------------------------------------------------------------
// Compressor: detector de pico estéreo ligado, joelho de 6 dB.
// ---------------------------------------------------------------------------
class Compressor final : public BuiltinEffect, public CompressorMeter
{
public:
    enum { limiar, proporcao, ataque, soltura, ganho };

    Compressor() : BuiltinEffect ("Compressor Backbeat", builtin::compressor,
                                  { { "limiar", L"Limiar", -60, 0, -20, -24, L" dB", 1 },
                                    { "proporcao", L"Proporção", 1, 20, 4, 4, L":1", 1 },
                                    { "ataque", L"Ataque", 0.1f, 100, 10, 10, L" ms", 1 },
                                    { "soltura", L"Soltura", 20, 1000, 150, 150, L" ms" },
                                    { "ganho", L"Ganho", 0, 24, 0, 9, L" dB", 1 } }) {}

    void prepareToPlay (double sampleRate, int) override
    {
        sr = sampleRate;
        env = 0.0f;
    }

    float takeReductionDb() noexcept override { return reduction.exchange (0.0f); }

private:
    void process (float* l, float* r, int n) noexcept override
    {
        const float threshold = getValue (limiar), slope = 1.0f - 1.0f / getValue (proporcao);
        const float attack = coef (getValue (ataque)), release = coef (getValue (soltura));
        const float makeup = juce::Decibels::decibelsToGain (getValue (ganho));
        constexpr float knee = 6.0f;
        float most = 0.0f;
        for (int i = 0; i < n; ++i)
        {
            const float level = 20.0f * std::log10 (juce::jmax (1.0e-6f, std::abs (l[i]), std::abs (r[i])));
            const float over = level - threshold;
            const float target = over <= -knee / 2 ? 0.0f
                               : over < knee / 2   ? slope * (over + knee / 2) * (over + knee / 2) / (2 * knee)
                                                   : slope * over;
            env += (target - env) * (target > env ? attack : release);   // dB a abaixar
            most = juce::jmax (most, env);
            const float g = std::exp (env * -0.11512925f) * makeup;      // 10^(-env/20)
            l[i] *= g;
            r[i] *= g;
        }
        if (most > reduction.load (std::memory_order_relaxed))
            reduction.store (most, std::memory_order_relaxed);
    }

    float coef (float ms) const noexcept { return 1.0f - (float) std::exp (-1.0 / (0.001 * ms * sr)); }

    double sr = 48000.0;
    float env = 0.0f;
    std::atomic<float> reduction { 0.0f };
};

// Ganho que anda suave de um valor a outro (o knob não estala).
struct Smooth
{
    float value = -1.0f;
    float next (float target, float c) noexcept { return value = value < 0.0f ? target : value + (target - value) * c; }
};

// ---------------------------------------------------------------------------
// Reverb
// ---------------------------------------------------------------------------
class Reverb final : public BuiltinEffect
{
public:
    enum { tamanho, abafar, mistura };

    Reverb() : BuiltinEffect ("Reverb Backbeat", builtin::reverb,
                              { { "tamanho", L"Tamanho", 0, 100, 60, 50, L"%" },
                                { "abafar", L"Abafar", 0, 100, 40, 50, L"%" },
                                { "mistura", L"Mistura", 0, 100, 25, 50, L"%" } }) {}

    void prepareToPlay (double sampleRate, int maxBlock) override
    {
        reverb.setSampleRate (sampleRate);
        reverb.reset();
        wet.setSize (2, juce::jmax (64, maxBlock));
        smoothing = 1.0f - (float) std::exp (-1.0 / (0.02 * sampleRate));
        mix = {};
        lastSize = lastDamp = -1.0f;
    }

private:
    void process (float* l, float* r, int total) noexcept override
    {
        if (const float s = getValue (tamanho), d = getValue (abafar); s != lastSize || d != lastDamp)
        {
            lastSize = s;
            lastDamp = d;
            juce::Reverb::Parameters p;
            p.roomSize = 0.3f + s * 0.0068f;   // 0,3 a 0,98: abaixo disso soa a lata, acima não acaba
            p.damping = d * 0.01f;
            p.wetLevel = 1.0f;
            p.dryLevel = 0.0f;
            p.width = 1.0f;
            reverb.setParameters (p);
        }
        for (int start = 0; start < total; start += wet.getNumSamples())
        {
            const int n = juce::jmin (wet.getNumSamples(), total - start);
            float* wl = wet.getWritePointer (0);
            float* wr = wet.getWritePointer (1);
            std::copy (l + start, l + start + n, wl);
            std::copy (r + start, r + start + n, wr);
            reverb.processStereo (wl, wr, n);
            for (int i = 0; i < n; ++i)
            {
                const float m = mix.next (getValue (mistura) * 0.01f, smoothing);
                l[start + i] = l[start + i] * (1.0f - m) + wl[i] * m;
                r[start + i] = r[start + i] * (1.0f - m) + wr[i] * m;
            }
        }
    }

    juce::Reverb reverb;
    juce::AudioBuffer<float> wet { 2, 64 };
    Smooth mix;
    float smoothing = 0.001f, lastSize = -1.0f, lastDamp = -1.0f;
};

// ---------------------------------------------------------------------------
// Delay: tempo livre ou preso ao andamento do projeto; a repetição perde agudo a cada volta.
// ---------------------------------------------------------------------------
class Delay final : public BuiltinEffect
{
public:
    enum { sincronia, tempo, repeticoes, mistura };

    Delay() : BuiltinEffect ("Delay Backbeat", builtin::delay,
                             { { "sincronia", L"Andamento", 0, 4, 2, 2, L"", 0, { L"Livre", L"1/4", L"1/8 pont.", L"1/8", L"1/16" } },
                               { "tempo", L"Tempo livre", 20, 1500, 350, 350, L" ms" },
                               { "repeticoes", L"Repetições", 0, 90, 35, 45, L"%" },
                               { "mistura", L"Mistura", 0, 100, 25, 50, L"%" } }) {}

    void prepareToPlay (double sampleRate, int) override
    {
        sr = sampleRate;
        for (auto& line : lines)
            line.assign ((size_t) (2.0 * sampleRate) + 4, 0.0f);
        pos = 0;
        tone[0] = tone[1] = 0.0f;
        toneCoef = 1.0f - (float) std::exp (-juce::MathConstants<double>::twoPi * 4500.0 / sampleRate);
        smoothing = 1.0f - (float) std::exp (-1.0 / (0.02 * sampleRate));
        length = mix = feedback = {};
    }

private:
    double delaySeconds() const noexcept
    {
        const int sync = juce::roundToInt (getValue (sincronia));
        if (sync <= 0)
            return getValue (tempo) * 0.001;
        double bpm = 120.0;
        if (auto* head = getPlayHead())
            if (const auto p = head->getPosition())
                if (const auto b = p->getBpm(); b.hasValue() && *b > 0)
                    bpm = *b;
        constexpr double beats[] = { 0.0, 1.0, 0.75, 0.5, 0.25 };
        return juce::jmin (2.0, 60.0 / bpm * beats[juce::jmin (sync, 4)]);
    }

    void process (float* l, float* r, int n) noexcept override
    {
        const int size = (int) lines[0].size();
        if (size == 0)
            return;
        const float wanted = (float) (delaySeconds() * sr), fb = getValue (repeticoes) * 0.01f, m = getValue (mistura) * 0.01f;
        float* out[] = { l, r };
        for (int i = 0; i < n; ++i)
        {
            const float len = length.next (wanted, smoothing * 0.3f), k = feedback.next (fb, smoothing), w = mix.next (m, smoothing);
            float at = (float) pos - len;
            if (at < 0.0f)
                at += (float) size;
            const int a = juce::jmin ((int) at, size - 1), b = a + 1 < size ? a + 1 : 0;
            const float frac = at - (float) a;
            for (int ch = 0; ch < 2; ++ch)
            {
                auto& line = lines[(size_t) ch];
                const float echo = line[(size_t) a] + (line[(size_t) b] - line[(size_t) a]) * frac;
                tone[ch] += (echo - tone[ch]) * toneCoef;
                line[(size_t) pos] = out[ch][i] + tone[ch] * k;
                out[ch][i] += echo * w;   // o som direto fica inteiro
            }
            pos = pos + 1 < size ? pos + 1 : 0;
        }
    }

    double sr = 48000.0;
    std::array<std::vector<float>, 2> lines;
    int pos = 0;
    float tone[2] {}, toneCoef = 0.5f, smoothing = 0.001f;
    Smooth length, mix, feedback;
};

// ---------------------------------------------------------------------------
// Afinador: passa direto e guarda o último trecho num anel de atômicos.
// ---------------------------------------------------------------------------
class Tuner final : public BuiltinEffect, public PitchSource
{
public:
    Tuner() : BuiltinEffect ("Afinador Backbeat", builtin::afinador, {}) {}

    void prepareToPlay (double sampleRate, int) override
    {
        sr.store (sampleRate);
        for (auto& s : ring)
            s.store (0.0f, std::memory_order_relaxed);
    }

    double readPitch() override
    {
        // Metade da taxa basta (e custa 4x menos): média de cada par.
        const double half = sr.load() * 0.5;
        const int n = juce::jmin (pitchWindow (half), ringSize / 2 - 64);
        std::vector<float> samples ((size_t) n);
        const auto end = written.load (std::memory_order_acquire);
        for (int i = 0; i < n; ++i)
        {
            const auto at = end - 2u * (unsigned) (n - i);
            samples[(size_t) i] = 0.5f * (ring[at & mask].load (std::memory_order_relaxed)
                                          + ring[(at + 1) & mask].load (std::memory_order_relaxed));
        }
        return detectPitch (samples, half);
    }

private:
    void process (float* l, float* r, int n) noexcept override
    {
        auto at = written.load (std::memory_order_relaxed);
        for (int i = 0; i < n; ++i)
            ring[at++ & mask].store (0.5f * (l[i] + r[i]), std::memory_order_relaxed);
        written.store (at, std::memory_order_release);
    }

    static constexpr int ringSize = 32768;
    static constexpr unsigned mask = ringSize - 1;
    std::array<std::atomic<float>, ringSize> ring {};
    std::atomic<unsigned> written { 0 };
    std::atomic<double> sr { 48000.0 };
};

} // namespace

juce::String builtinEffectName (const juce::String& path)
{
    if (path == builtin::eq)         return "EQ Backbeat";
    if (path == builtin::compressor) return "Compressor Backbeat";
    if (path == builtin::reverb)     return "Reverb Backbeat";
    if (path == builtin::delay)      return "Delay Backbeat";
    if (path == builtin::afinador)   return "Afinador Backbeat";
    return {};
}

bool isBuiltinEffect (const juce::String& path) { return builtinEffectName (path).isNotEmpty(); }

std::unique_ptr<BuiltinEffect> createBuiltinEffect (const juce::String& path)
{
    if (path == builtin::eq)         return std::make_unique<Eq>();
    if (path == builtin::compressor) return std::make_unique<Compressor>();
    if (path == builtin::reverb)     return std::make_unique<Reverb>();
    if (path == builtin::delay)      return std::make_unique<Delay>();
    if (path == builtin::afinador)   return std::make_unique<Tuner>();
    return nullptr;
}

} // namespace bb::inst
