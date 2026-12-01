#include "instruments/SynthVoice.h"

#include <algorithm>
#include <cmath>

namespace bb::inst
{

namespace
{
    constexpr double twoPi = 6.283185307179586;

    // Correção PolyBLEP das descontinuidades (serra e quadrada sem aliasing forte, como as do WebAudio).
    inline float blep (double t, double dt)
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
    }

    inline double wrap (double p) { return p - std::floor (p); }

    // Formas de onda com a fase do OscillatorNode (todas começam em 0 subindo).
    inline float wave (Osc::Wave w, double p, double dt)
    {
        switch (w)
        {
            case Osc::sine:   return (float) std::sin (twoPi * p);
            case Osc::tri:    return (float) (p < 0.25 ? 4.0 * p : p < 0.75 ? 2.0 - 4.0 * p : 4.0 * p - 4.0);
            case Osc::saw:
            {
                const double q = wrap (p + 0.5);
                return (float) (2.0 * q - 1.0) - blep (q, dt);
            }
            case Osc::square:
                return (p < 0.5 ? 1.0f : -1.0f) + blep (p, dt) - blep (wrap (p + 0.5), dt);
        }
        return 0.0f;
    }

    inline float coefFor (double seconds, double sr) { return (float) (1.0 - std::exp (-1.0 / std::max (1.0, seconds * sr))); }
}

void SynthVoice::prepare (double sampleRate)
{
    sr = sampleRate;
    kill();
}

void SynthVoice::start (const Preset& p, int midiNote, int velocity, float attackMul, std::uint64_t voiceAge, const Zone* zone)
{
    if (isActive())
    {
        declick = lastOut;
        declickStep = std::abs (declick) / (float) (0.002 * sr);
    }

    preset = &p;
    note = midiNote;
    age = voiceAge;
    active = true;
    sustained = false;

    freq = (float) (440.0 * std::pow (2.0, (midiNote - 69) / 12.0));
    force = std::pow (juce::jlimit (0, 127, velocity) / 127.0f, 1.4f);
    peak = 0.3f * force;

    sampleData = nullptr;
    sampleEnded = false;
    if (zone != nullptr && zone->audio.getNumSamples() > 1)
    {
        // como o sampleOsc do Overtone: taxa 2^(Δ/12) a partir da nota gravada (com o shift do preset),
        // corrigida pela taxa do arquivo; ganho soft = ganho × 0,8 (sem ganho: soft 2,2 / hard 2,8)
        const int played = midiNote + p.sampleShift;
        sampleData = zone->audio.getReadPointer (0);
        sampleLength = zone->audio.getNumSamples();
        samplePos = 0;
        sampleStep = std::pow (2.0, (played - zone->note) / 12.0) * zone->sampleRate / sr;
        sampleGain = p.sampleGain > 0 ? (zone->soft ? p.sampleGain * 0.8f : p.sampleGain) : (zone->soft ? 2.2f : 2.8f);
        const double duration = sampleLength / zone->sampleRate;
        sampleLooping = p.sampleLoop && duration > 1.0;
        loopStart = 0.6 * zone->sampleRate;
        loopEnd = (duration - 0.15) * zone->sampleRate;
        if (loopEnd <= loopStart)
            sampleLooping = false;
    }

    numOsc = sampleData != nullptr ? 0 : std::min ((int) p.osc.size(), maxOsc);
    for (int o = 0; o < numOsc; ++o)
    {
        const auto& osc = p.osc[(size_t) o];
        phase[(size_t) o] = 0.0;
        oscWave[(size_t) o] = osc.wave;
        oscFreq[(size_t) o] = freq * osc.ratio;
        oscGain[(size_t) o] = osc.gain;
        oscDetune[(size_t) o] = std::pow (2.0f, osc.detuneCents / 1200.0f);
    }

    modPhase = 0.0;
    if (p.fmRatio > 0 && p.fmIndex > 0)
    {
        modFreq = freq * p.fmRatio;
        modDepth = freq * p.fmIndex * (0.5f + force);
        modTarget = freq * p.fmIndex * 0.08f;
        modCoef = coefFor (p.fmDecay / 3.0, sr);
    }
    else
    {
        modFreq = modDepth = modTarget = modCoef = 0;
    }

    z1 = z2 = 0;
    filterCountdown = 0;
    filterEnvAmount = p.filterEnv * (0.4f + 0.6f * force);
    filterEnvShape = 0;
    filterEnvRising = p.filterEnv != 0;
    filterEnvAttackInc = 1.0f / (float) ((p.filterEnvA > 0 ? p.filterEnvA : 0.004) * sr);
    filterEnvCoef = coefFor ((p.filterEnvD > 0 ? p.filterEnvD : 0.3) / 3.0, sr);

    const double attack = std::max (0.002, (double) p.a * attackMul);
    stage = Stage::attack;
    level = 0;
    attackInc = (float) (peak / (attack * sr));
    sustainLevel = peak * p.s;
    decayCoef = coefFor (p.d / 3.0, sr);
    elapsed = 0;
    autoStopAt = p.s == 0 ? (std::int64_t) ((attack + p.d * 2.2) * sr) : -1;
}

void SynthVoice::release (float releaseMul)
{
    if (! active || isReleased())
        return;

    // decai exponencial com constante R/4 (como o Overtone); em R uma rampa de 50 ms leva a 0 de vez
    const double length = std::max (0.02, (double) preset->r * releaseMul) * sr;
    stage = Stage::release;
    releaseFrom = level;
    releaseExp = 1;
    releaseExpCoef = (float) std::exp (-4.0 / length);
    releaseHold = (std::int64_t) length;
    releaseLin = 1;
    releaseLinStep = (float) (1.0 / (0.05 * sr));
}

void SynthVoice::kill()
{
    active = false;
    level = 0;
    declick = 0;
    lastOut = 0;
    sustained = false;
}

void SynthVoice::updateFilter (float cutoffHz, float qDb)
{
    // RBJ passa-baixa com Q em dB, igual ao BiquadFilterNode "lowpass".
    const double w0 = twoPi * cutoffHz / sr;
    const double q = std::pow (10.0, qDb / 20.0);
    const double alpha = std::sin (w0) / (2.0 * q);
    const double cosw = std::cos (w0);
    const double a0 = 1.0 + alpha;
    b1 = (float) ((1.0 - cosw) / a0);
    b0 = b2 = b1 * 0.5f;
    a1 = (float) (-2.0 * cosw / a0);
    a2 = (float) ((1.0 - alpha) / a0);
}

void SynthVoice::render (float* out, int numSamples, const VoiceControls& ctl)
{
    const float maxCutoff = (float) std::min (18000.0, sr * 0.45);
    const double invSr = 1.0 / sr;

    for (int i = 0; i < numSamples; ++i)
    {
        float y = 0.0f;

        if (active)
        {
            // envelope do filtro e coeficientes
            if (filterEnvRising)
            {
                filterEnvShape += filterEnvAttackInc;
                if (filterEnvShape >= 1.0f)
                {
                    filterEnvShape = 1.0f;
                    filterEnvRising = false;
                }
            }
            else
            {
                filterEnvShape -= filterEnvShape * filterEnvCoef;
            }

            if (--filterCountdown <= 0)
            {
                filterCountdown = 16;
                const float cutoff = (preset->filterHz + filterEnvAmount * filterEnvShape) * ctl.cutoffMul;
                updateFilter (juce::jlimit (30.0f, maxCutoff, cutoff), preset->filterQ + ctl.qAddDb);
            }

            // osciladores (+ FM)
            float mod = 0.0f;
            if (modFreq > 0)
            {
                mod = modDepth * (float) std::sin (twoPi * modPhase);
                modPhase = wrap (modPhase + modFreq * invSr);
                modDepth += (modTarget - modDepth) * modCoef;
            }

            const float pitch = ctl.pitch[i];
            float x = 0.0f;
            for (int o = 0; o < numOsc; ++o)
            {
                const double inc = (oscFreq[(size_t) o] + mod) * oscDetune[(size_t) o] * pitch * invSr;
                const double p = phase[(size_t) o];
                x += oscGain[(size_t) o] * wave (oscWave[(size_t) o], p, std::min (0.5, std::abs (inc)));
                phase[(size_t) o] = wrap (p + inc);
            }

            if (sampleData != nullptr)
            {
                // amostra com interpolação linear; o órgão repete o trecho [loopStart, loopEnd) enquanto soar
                if (sampleEnded)
                {
                    x = sampleGain * sampleData[sampleLength - 1];
                }
                else
                {
                    const int i0 = (int) samplePos;
                    const float frac = (float) (samplePos - i0);
                    const float s0 = sampleData[i0];
                    const float s1 = i0 + 1 < sampleLength ? sampleData[i0 + 1] : 0.0f;
                    x = sampleGain * (s0 + (s1 - s0) * frac);

                    samplePos += sampleStep * pitch;
                    if (sampleLooping)
                    {
                        while (samplePos >= loopEnd)
                            samplePos -= loopEnd - loopStart;
                    }
                    else if (samplePos >= sampleLength)
                    {
                        // fim da gravação (BufferSource do Overtone): segura o último valor e some em 5 ms
                        // (cortar para 0 de uma vez estala)
                        sampleEnded = true;
                        stage = Stage::fade;
                        fadeStep = std::max (1.0e-9f, level / (float) (0.005 * sr));
                    }
                }
            }

            const float filtered = b0 * x + z1;
            z1 = b1 * x - a1 * filtered + z2;
            z2 = b2 * x - a2 * filtered;

            // envelope de amplitude
            switch (stage)
            {
                case Stage::attack:
                    level += attackInc;
                    if (level >= peak)
                    {
                        level = peak;
                        stage = Stage::decay;
                    }
                    break;
                case Stage::decay:
                    level += (sustainLevel - level) * decayCoef;
                    break;
                case Stage::release:
                    releaseExp *= releaseExpCoef;
                    if (releaseHold > 0)
                        --releaseHold;
                    else
                        releaseLin -= releaseLinStep;
                    level = releaseLin > 0.0f ? releaseFrom * releaseExp * releaseLin : 0.0f;
                    if (releaseLin <= 0.0f)
                        active = false;
                    break;
                case Stage::fade:
                    level -= fadeStep;
                    if (level <= 0.0f)
                    {
                        level = 0.0f;
                        active = false;
                    }
                    break;
            }

            // sustain 0: o Overtone para a voz em ataque + decay × 2,2 (aqui com 5 ms de saída)
            if (active && autoStopAt >= 0 && ++elapsed >= autoStopAt && stage != Stage::fade)
            {
                stage = Stage::fade;
                fadeStep = std::max (1.0e-9f, level / (float) (0.005 * sr));
            }

            y = active ? filtered * level : 0.0f;
        }

        if (declick != 0.0f)
        {
            y += declick;
            if (std::abs (declick) <= declickStep)
                declick = 0.0f;
            else
                declick -= declick > 0 ? declickStep : -declickStep;
        }

        out[i] += y;
        lastOut = y;
    }
}

} // namespace bb::inst
