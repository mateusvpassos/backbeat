#include "instruments/DrumSynth.h"

#include <algorithm>
#include <cmath>

namespace bb::inst
{

namespace
{
    constexpr double pi = juce::MathConstants<double>::pi;
}

const std::array<DrumInfo, numDrums>& drumTable()
{
    // id, nome, grupo, nota GM, fallback, ganho do fallback
    static const std::array<DrumInfo, numDrums> table { {
        { "kick",      L"Bumbo",             L"Bateria",   36, -1, 1.0f },
        { "snare",     L"Caixa",             L"Bateria",   38, -1, 1.0f },
        { "hat",       L"Chimbal",           L"Bateria",   42, -1, 1.0f },
        { "openhat",   L"Chimbal aberto",    L"Bateria",   46, -1, 1.0f },
        { "clap",      L"Palmas",            L"Bateria",   39, -1, 1.0f },
        { "tom",       L"Tom",               L"Bateria",   45, -1, 1.0f },
        { "cowbell",   L"Cowbell",           L"Percussão", 56, -1, 1.0f },
        { "crash",     L"Prato",             L"Pratos",    49, -1, 1.0f },
        { "tom2",      L"Tom grave",         L"Bateria",   41,  5, 1.0f },
        { "rim",       L"Aro (cross-stick)", L"Bateria",   37,  6, 1.0f },
        { "ghost",     L"Caixa fraca",       L"Bateria",   38,  1, 0.45f },
        { "pedalhat",  L"Chimbal no pé",     L"Bateria",   44,  2, 1.0f },
        { "ride",      L"Condução (ride)",   L"Pratos",    51,  3, 1.0f },
        { "ridebell",  L"Cúpula do ride",    L"Pratos",    53,  6, 1.0f },
        { "shaker",    L"Shaker",            L"Percussão", 70,  2, 1.0f },
        { "tamb",      L"Pandeirola",        L"Percussão", 54,  3, 1.0f },
        { "conga",     L"Conga",             L"Percussão", 63,  5, 1.0f },
        { "bongo",     L"Bongô",             L"Percussão", 60,  5, 1.0f },
        { "cajon",     L"Cajón grave",       L"Percussão", 35,  0, 1.0f },
        { "cajonslap", L"Cajón agudo",       L"Percussão", 40,  1, 1.0f },
        { "claves",    L"Claves",            L"Percussão", 75,  6, 1.0f },
        { "woodblock", L"Bloco de madeira",  L"Percussão", 76,  6, 1.0f },
        { "triangle",  L"Triângulo",         L"Percussão", 81,  6, 1.0f },
    } };
    return table;
}

int drumIndexFor (const juce::String& id)
{
    const auto& t = drumTable();
    for (int i = 0; i < numDrums; ++i)
        if (id == t[(size_t) i].id)
            return i;
    return -1;
}

void Biquad::set (double a0, double nb0, double nb1, double nb2, double na1, double na2) noexcept
{
    b0 = (float) (nb0 / a0);
    b1 = (float) (nb1 / a0);
    b2 = (float) (nb2 / a0);
    a1 = (float) (na1 / a0);
    a2 = (float) (na2 / a0);
}

void Biquad::highpass (double sr, double freq, double qDb) noexcept
{
    const double w = 2 * pi * std::min (freq, sr * 0.49) / sr;
    const double alpha = std::sin (w) / (2 * std::pow (10.0, qDb / 20.0));
    const double c = std::cos (w);
    set (1 + alpha, (1 + c) / 2, -(1 + c), (1 + c) / 2, -2 * c, 1 - alpha);
}

void Biquad::lowpass (double sr, double freq, double qDb) noexcept
{
    const double w = 2 * pi * std::min (freq, sr * 0.49) / sr;
    const double alpha = std::sin (w) / (2 * std::pow (10.0, qDb / 20.0));
    const double c = std::cos (w);
    set (1 + alpha, (1 - c) / 2, 1 - c, (1 - c) / 2, -2 * c, 1 - alpha);
}

void Biquad::bandpass (double sr, double freq, double q) noexcept
{
    const double w = 2 * pi * std::min (freq, sr * 0.49) / sr;
    const double alpha = std::sin (w) / (2 * q);
    set (1 + alpha, alpha, 0, -alpha, -2 * std::cos (w), 1 - alpha);
}

namespace
{
    constexpr float endLevel = 0.0008f;   // alvo das rampas exponenciais do Overtone
    constexpr float hpQ = 0.7f;           // Q padrão do filter() do Overtone (em dB nos passa-alto/baixa)
}

enum class DrumSrc { sine, triangle, noise, squares };
enum class DrumFilter { none, highpass, bandpass, bandHigh };
enum class DrumEnv { expo, clap };

// Uma camada de receita: fonte → filtro(s) → envelope. Valores do Overtone (audio.js, drum()).
struct DrumLayer
{
    DrumSrc src;
    float f0, f1, sweep;          // tom: f0 → f1 (f1 = 0: constante) em sweep s
    std::array<float, 6> freqs;   // squares: frequências fixas
    DrumFilter filter;
    float fa, qa;                 // passa-alto: fa Hz, qa dB; passa-faixa: fa Hz, qa linear
    float fb;                     // passa-alto depois do passa-faixa (bandHigh)
    DrumEnv env;
    float level, dur;
};

namespace
{
    using S = DrumSrc;
    using F = DrumFilter;
    using E = DrumEnv;

    constexpr std::array<float, 6> none6 {};

    constexpr DrumLayer tone (S s, float f0, float f1, float sweep, float dur, float level)
    {
        return { s, f0, f1, sweep, none6, F::none, 0, 0, 0, E::expo, level, dur };
    }
    constexpr DrumLayer noiseHp (float hp, float dur, float level)
    {
        return { S::noise, 0, 0, 0, none6, F::highpass, hp, hpQ, 0, E::expo, level, dur };
    }
    constexpr DrumLayer noiseBp (float f, float q, float dur, float level)
    {
        return { S::noise, 0, 0, 0, none6, F::bandpass, f, q, 0, E::expo, level, dur };
    }
    // metal(): seis quadradas 40 × [2, 3, 4.16, 5.43, 6.79, 8.21] → BP 10k Q.8 → HP
    constexpr DrumLayer metal (float dur, float level, float hp)
    {
        return { S::squares, 0, 0, 0, { 80.0f, 120.0f, 166.4f, 217.2f, 271.6f, 328.4f }, F::bandHigh,
                 10000.0f, 0.8f, hp, E::expo, level, dur };
    }

    struct Recipe
    {
        int n;
        DrumLayer layers[3];
    };

    const Recipe& recipe (bool kit808, int drum)
    {
        static constexpr DrumLayer cowbell { S::squares, 0, 0, 0, { 545.0f, 815.0f, 0, 0, 0, 0 }, F::bandpass,
                                         2100.0f, 1.4f, 0, E::expo, 0.35f, 0.3f };
        static constexpr DrumLayer clap { S::noise, 0, 0, 0, none6, F::bandpass, 1500.0f, 0.9f, 0, E::clap, 1.0f, 0.24f };

        static constexpr Recipe electronic[8] = {
            { 2, { tone (S::sine, 160, 42, 0.11f, 0.5f, 1.0f), noiseHp (3000, 0.02f, 0.25f) } },
            { 2, { noiseHp (1400, 0.22f, 0.6f), tone (S::triangle, 220, 160, 0.08f, 0.12f, 0.5f) } },
            { 1, { noiseHp (7500, 0.055f, 0.35f) } },
            { 1, { noiseHp (7000, 0.42f, 0.3f) } },
            { 1, { clap } },
            { 1, { tone (S::sine, 210, 105, 0.3f, 0.45f, 0.9f) } },
            { 1, { cowbell } },
            { 2, { noiseHp (4200, 1.6f, 0.45f), noiseBp (3000, 0.6f, 0.25f, 0.2f) } },
        };
        static constexpr Recipe b808[8] = {
            { 1, { tone (S::sine, 125, 48, 0.07f, 1.1f, 1.1f) } },
            { 3, { tone (S::triangle, 185, 0, 0, 0.12f, 0.45f), tone (S::triangle, 330, 0, 0, 0.08f, 0.3f),
                   noiseHp (2200, 0.18f, 0.45f) } },
            { 1, { metal (0.05f, 0.35f, 7000) } },
            { 1, { metal (0.38f, 0.3f, 7000) } },
            { 1, { clap } },     // o 808 do Overtone não tem palmas nem cowbell: usa a receita eletrônica
            { 1, { tone (S::sine, 165, 118, 0.25f, 0.6f, 0.9f) } },
            { 1, { cowbell } },
            { 1, { metal (1.2f, 0.3f, 5000) } },
        };
        return (kit808 ? b808 : electronic)[drum];
    }

    // Envelope das palmas: três rajadas (0, 11, 22 ms) 0,9 → 0,12 em 10 ms, depois 0,7 em 33 ms → ~0 em 240 ms.
    float clapEnvelope (float t) noexcept
    {
        const auto ramp = [] (float from, float to, float x) { return from * std::pow (to / from, std::clamp (x, 0.0f, 1.0f)); };
        if (t >= 0.033f)
            return ramp (0.7f, endLevel, (t - 0.033f) / (0.24f - 0.033f));
        for (int k = 2; k >= 0; --k)
        {
            const float start = 0.011f * (float) k;
            if (t >= start)
                return t < start + 0.01f ? ramp (0.9f, 0.12f, (t - start) / 0.01f) : 0.12f;
        }
        return 0.0f;
    }

    float squareBlep (double phase, double inc) noexcept
    {
        const auto blep = [] (double t, double dt)
        {
            if (t < dt)
            {
                t /= dt;
                return (float) (t + t - t * t - 1.0);
            }
            if (t > 1.0 - dt)
            {
                t = (t - 1.0) / dt;
                return (float) (t * t + t + t + 1.0);
            }
            return 0.0f;
        };
        float v = phase < 0.5 ? 1.0f : -1.0f;
        v += blep (phase, inc);
        v -= blep (std::fmod (phase + 0.5, 1.0), inc);
        return v;
    }
}

void DrumSynthVoice::start (bool kit808, int drum, float g, std::uint32_t noiseSeed) noexcept
{
    drum = std::clamp (drum, 0, 7);
    const auto& r = recipe (kit808, drum);
    gain = g;
    rng = noiseSeed != 0 ? noiseSeed : 1u;
    numLayers = r.n;
    for (int i = 0; i < r.n; ++i)
    {
        const auto& l = r.layers[i];
        auto& st = state[(size_t) i];
        layers[i] = &l;
        st = {};
        st.length = (int) (l.dur * sr);
        st.sweepSamples = std::max (1, (int) (l.sweep * sr));
        st.env = l.level;
        st.envCoef = (float) std::pow ((double) endLevel / l.level, 1.0 / std::max (1.0, l.dur * sr));
        switch (l.filter)
        {
            case DrumFilter::highpass:  st.f1.highpass (sr, l.fa, l.qa); break;
            case DrumFilter::bandpass:  st.f1.bandpass (sr, l.fa, l.qa); break;
            case DrumFilter::bandHigh:  st.f1.bandpass (sr, l.fa, l.qa); st.f2.highpass (sr, l.fb, hpQ); break;
            case DrumFilter::none:      break;
        }
    }
    active = true;
}

void DrumSynthVoice::render (float* out, int numSamples) noexcept
{
    if (! active)
        return;

    bool any = false;
    for (int li = 0; li < numLayers; ++li)
    {
        const auto& l = *layers[li];
        auto& st = state[(size_t) li];
        if (st.age >= st.length)
            continue;

        const int n = std::min (numSamples, st.length - st.age);
        for (int i = 0; i < n; ++i)
        {
            float x = 0.0f;
            switch (l.src)
            {
                case DrumSrc::noise:
                    x = noise();
                    break;
                case DrumSrc::sine:
                case DrumSrc::triangle:
                {
                    const double f = l.f1 > 0 && l.f0 > 0
                        ? l.f0 * std::pow ((double) l.f1 / l.f0, std::min (1.0, (double) st.age / st.sweepSamples))
                        : l.f0;
                    double& ph = st.phase[0];
                    x = l.src == DrumSrc::sine ? (float) std::sin (2 * pi * ph)
                                               : (float) (ph < 0.25 ? 4.0 * ph : ph < 0.75 ? 2.0 - 4.0 * ph : 4.0 * ph - 4.0);
                    ph += f / sr;
                    ph -= std::floor (ph);
                    break;
                }
                case DrumSrc::squares:
                    for (size_t o = 0; o < l.freqs.size() && l.freqs[o] > 0; ++o)
                    {
                        const double inc = l.freqs[o] / sr;
                        x += squareBlep (st.phase[o], inc);
                        st.phase[o] += inc;
                        st.phase[o] -= std::floor (st.phase[o]);
                    }
                    break;
            }

            if (l.filter != DrumFilter::none)
                x = st.f1.process (x);
            if (l.filter == DrumFilter::bandHigh)
                x = st.f2.process (x);

            float e;
            if (l.env == DrumEnv::clap)
                e = clapEnvelope ((float) st.age / (float) sr) * l.level;
            else
            {
                e = st.env;
                st.env *= st.envCoef;
            }
            ++st.age;
            out[i] += x * e * gain;
        }
        any = any || st.age < st.length;
    }
    active = any;
}

} // namespace bb::inst
