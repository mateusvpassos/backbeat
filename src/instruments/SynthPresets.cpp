#include "instruments/SynthPresets.h"

namespace bb::inst
{

namespace
{
    using W = Osc;

    // Som gravado: sem osciladores; filtro, ataque e release do Overtone (decay 1, sustain 1).
    Preset sampled (const char* id, const wchar_t* name, const char* category, const char* sample,
                    float gain, float lpf, float attack, float release, int shift = 0, bool loop = false)
    {
        return { .id = id, .name = name, .category = category, .osc = {},
                 .filterHz = lpf, .filterQ = .3f,
                 .a = attack, .d = 1, .s = 1, .r = release,
                 .sample = sample, .sampleGain = gain, .sampleAttack = attack, .sampleRelease = release,
                 .sampleLpf = lpf, .sampleShift = shift, .sampleLoop = loop };
    }

    std::vector<Preset> build()
    {
        std::vector<Preset> p;

        // ---- Teclas ----
        p.push_back (sampled ("grand", L"Piano de cauda", "Teclas", "piano", 0, 16000, .001f, .45f));
        p.push_back ({ .id = "piano", .name = L"Piano elétrico", .category = "Teclas",
                       .osc = { { W::sine, .7f }, { W::tri, .18f, 2 } },
                       .fmRatio = 1, .fmIndex = 1.8f, .fmDecay = .8f,
                       .filterHz = 5200, .filterQ = .4f, .a = .003f, .d = 1.8f, .s = 0, .r = .4f });
        p.push_back ({ .id = "organ", .name = L"Órgão", .category = "Teclas",
                       .osc = { { W::sine, .32f, .5f }, { W::sine, .32f }, { W::sine, .2f, 1.5f }, { W::sine, .2f, 2 }, { W::sine, .1f, 4 } },
                       .filterHz = 7000, .filterQ = .3f, .a = .008f, .d = .1f, .s = 1, .r = .07f, .vib = 7 });
        p.push_back ({ .id = "clav", .name = L"Clavinet", .category = "Teclas",
                       .osc = { { W::square, .3f }, { W::saw, .15f, 2 } },
                       .filterHz = 1600, .filterQ = 5, .filterEnv = 3200, .filterEnvD = .08f,
                       .a = .001f, .d = .4f, .s = .3f, .r = .05f });
        p.push_back (sampled ("upright", L"Piano de armário", "Teclas", "upright", 2.4f, 15000, .001f, .4f));
        p.push_back (sampled ("harpsi", L"Cravo", "Teclas", "harpsi", 2.2f, 15000, .001f, .25f));
        p.push_back (sampled ("pipeorgan", L"Órgão de tubos", "Teclas", "pipeorgan", 1.9f, 15000, .04f, .5f, 0, true));

        // ---- Gravados ----
        p.push_back (sampled ("guitar", L"Violão nylon", "Gravados", "guitar", 1.5f, 15000, .001f, .5f));
        p.push_back (sampled ("ebass", L"Baixo elétrico", "Gravados", "bass", 1.6f, 9000, .001f, .2f, -12));
        p.push_back (sampled ("vibes", L"Vibrafone", "Gravados", "vibes", 1.4f, 15000, .001f, 1.2f));
        p.push_back (sampled ("charp", L"Harpa de concerto", "Gravados", "harp", 1.4f, 15000, .001f, 1.6f));
        p.push_back (sampled ("sax", L"Sax tenor", "Gravados", "sax", 1.4f, 12000, .015f, .18f));

        // ---- Synth ----
        p.push_back ({ .id = "lead", .name = L"Synth lead", .category = "Synth",
                       .osc = { { W::saw, .32f, 1, -9 }, { W::saw, .32f, 1, 9 }, { W::square, .2f, .5f } },
                       .filterHz = 2200, .filterQ = 3, .filterEnv = 2600, .filterEnvD = .35f,
                       .a = .005f, .d = .25f, .s = .75f, .r = .2f, .vib = 4 });
        p.push_back ({ .id = "supersaw", .name = L"Supersaw", .category = "Synth",
                       .osc = { { W::saw, .15f, 1, -24 }, { W::saw, .15f, 1, -12 }, { W::saw, .15f }, { W::saw, .15f, 1, 12 }, { W::saw, .15f, 1, 24 } },
                       .filterHz = 3800, .filterQ = 1, .a = .01f, .d = .3f, .s = .85f, .r = .4f });
        p.push_back ({ .id = "pad", .name = L"Pad", .category = "Synth",
                       .osc = { { W::saw, .22f, 1, -14 }, { W::saw, .22f }, { W::saw, .22f, 1, 14 }, { W::sine, .2f, .5f } },
                       .filterHz = 1100, .filterQ = 1, .filterEnv = 900, .filterEnvA = 1.4f, .filterEnvD = 2,
                       .a = .7f, .d = 1.2f, .s = .8f, .r = 1.8f, .vib = 3 });
        p.push_back ({ .id = "pluck", .name = L"Pluck", .category = "Synth",
                       .osc = { { W::saw, .35f }, { W::square, .2f, 1, 6 } },
                       .filterHz = 380, .filterQ = 4, .filterEnv = 4200, .filterEnvD = .16f,
                       .a = .002f, .d = .5f, .s = 0, .r = .25f });
        p.push_back ({ .id = "chip", .name = L"8-bit", .category = "Synth",
                       .osc = { { W::square, .3f } },
                       .filterHz = 9000, .filterQ = .2f, .a = .001f, .d = .12f, .s = .6f, .r = .05f });

        // ---- Baixo ----
        p.push_back ({ .id = "bass", .name = L"Baixo", .category = "Baixo",
                       .osc = { { W::square, .3f, .5f }, { W::saw, .3f, .5f }, { W::sine, .45f, .25f } },
                       .filterHz = 420, .filterQ = 6, .filterEnv = 1700, .filterEnvD = .2f,
                       .a = .003f, .d = .4f, .s = .55f, .r = .09f });
        p.push_back ({ .id = "acid", .name = L"Acid", .category = "Baixo",
                       .osc = { { W::saw, .45f, .5f } },
                       .filterHz = 260, .filterQ = 13, .filterEnv = 3200, .filterEnvD = .14f,
                       .a = .002f, .d = .25f, .s = .7f, .r = .06f });
        p.push_back ({ .id = "sub", .name = L"Sub 808", .category = "Baixo",
                       .osc = { { W::sine, .85f, .5f }, { W::tri, .12f, .5f } },
                       .filterHz = 900, .filterQ = .3f, .a = .003f, .d = 2.4f, .s = 0, .r = .3f });

        // ---- Orquestra ----
        p.push_back ({ .id = "strings", .name = L"Cordas", .category = "Orquestra",
                       .osc = { { W::saw, .26f, 1, -7 }, { W::saw, .26f, 1, 7 }, { W::tri, .2f, 2 } },
                       .filterHz = 2600, .filterQ = .7f, .a = .32f, .d = .5f, .s = .85f, .r = .9f, .vib = 9 });
        p.push_back ({ .id = "brass", .name = L"Metais", .category = "Orquestra",
                       .osc = { { W::saw, .3f, 1, -5 }, { W::saw, .3f, 1, 5 } },
                       .filterHz = 800, .filterQ = 1.5f, .filterEnv = 2400, .filterEnvA = .08f, .filterEnvD = .4f,
                       .a = .05f, .d = .3f, .s = .8f, .r = .2f, .vib = 5 });
        p.push_back ({ .id = "flute", .name = L"Flauta", .category = "Orquestra",
                       .osc = { { W::sine, .55f }, { W::tri, .08f, 2 } },
                       .filterHz = 3000, .filterQ = .3f, .a = .07f, .d = .2f, .s = .9f, .r = .15f, .vib = 12 });
        p.push_back ({ .id = "harp", .name = L"Harpa", .category = "Orquestra",
                       .osc = { { W::tri, .5f }, { W::sine, .15f, 2 } },
                       .filterHz = 2500, .filterQ = .5f, .filterEnv = 2000, .filterEnvD = .2f,
                       .a = .002f, .d = 2.2f, .s = 0, .r = 1 });

        // ---- Percussivo ----
        p.push_back ({ .id = "bell", .name = L"Sino", .category = "Percussivo",
                       .osc = { { W::sine, .6f }, { W::sine, .15f, 4.2f } },
                       .fmRatio = 3.5f, .fmIndex = 4, .fmDecay = 1.6f,
                       .filterHz = 9000, .filterQ = .2f, .a = .002f, .d = 3, .s = 0, .r = 1.4f });
        p.push_back ({ .id = "marimba", .name = L"Marimba", .category = "Percussivo",
                       .osc = { { W::sine, .7f } },
                       .fmRatio = 4, .fmIndex = .9f, .fmDecay = .08f,
                       .filterHz = 6000, .filterQ = .2f, .a = .002f, .d = .7f, .s = 0, .r = .3f });
        p.push_back ({ .id = "kalimba", .name = L"Kalimba", .category = "Percussivo",
                       .osc = { { W::sine, .6f } },
                       .fmRatio = 7, .fmIndex = 1.2f, .fmDecay = .05f,
                       .filterHz = 8000, .filterQ = .2f, .a = .001f, .d = 1.4f, .s = 0, .r = .5f });
        return p;
    }
}

const std::vector<Preset>& presets()
{
    static const std::vector<Preset> all = build();
    return all;
}

const Preset* findPreset (const juce::String& id)
{
    for (const auto& p : presets())
        if (p.id == id)
            return &p;
    return nullptr;
}

const Preset& synthFallback (const Preset& p)
{
    // resolvido uma vez (thread de mensagens, no primeiro uso); depois só aritmética de ponteiro, sem alocar
    static const std::vector<const Preset*> fallbacks = []
    {
        std::vector<const Preset*> f;
        for (const auto& q : presets())
            f.push_back (q.sample.isEmpty() ? &q : findPreset (q.sample == "bass" ? "bass" : "piano"));
        return f;
    }();

    const auto& all = presets();
    if (&p >= all.data() && &p < all.data() + all.size())
        return *fallbacks[(size_t) (&p - all.data())];
    return p;
}

} // namespace bb::inst
