#pragma once

#include <algorithm>
#include <cmath>

namespace bb
{

// Limitador do fim da cadeia: o volume master pode passar muito de 0 dB (caixa de notebook) sem a saída estourar.
// Sem lookahead, para não somar latência a quem toca ao vivo: o ganho cai na própria amostra que passaria do teto,
// segura (hold) e volta devagar. Abaixo do teto o sinal sai idêntico. Estéreo ligado (a imagem não anda).
class OutputLimiter
{
public:
    static constexpr float ceiling = 0.89f;   // -1 dBFS: folga para o pico entre amostras no conversor

    void prepare (double sampleRate) noexcept
    {
        holdSamples = (int) (0.012 * sampleRate);   // mais que meio ciclo de 50 Hz: o grave não modula o ganho
        release = 1.0f - (float) std::exp (-1.0 / (0.12 * sampleRate));
        gain = 1.0f;
        hold = 0;
    }

    // Devolve o menor ganho aplicado no bloco (1 = não limitou).
    float process (float* left, float* right, int numSamples) noexcept
    {
        float lowest = 1.0f;
        for (int i = 0; i < numSamples; ++i)
        {
            const float peak = std::max (std::abs (left[i]), std::abs (right[i]));
            if (! std::isfinite (left[i]) || ! std::isfinite (right[i]))   // plugin com defeito: silêncio, não estouro
            {
                left[i] = right[i] = 0.0f;
                continue;
            }

            const float needed = peak > ceiling ? ceiling / peak : 1.0f;
            if (needed <= gain && needed < 1.0f)
            {
                gain = needed;
                hold = holdSamples;
            }
            else if (hold > 0)
            {
                --hold;
            }
            else if (gain < 1.0f)
            {
                gain = std::min (needed, gain + (1.0f - gain) * release);
                if (gain > 0.9999f)
                    gain = needed;
            }

            if (gain < 1.0f)
            {
                left[i] *= gain;
                right[i] *= gain;
                lowest = std::min (lowest, gain);
            }
        }
        return lowest;
    }

private:
    float gain = 1.0f, release = 0.0002f;
    int hold = 0, holdSamples = 576;
};

} // namespace bb
