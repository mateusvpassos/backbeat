#include "looper/LooperProject.h"

namespace bb::looper
{

namespace
{
    constexpr std::uint32_t palette[] { 0xff2dd4bf, 0xffffd60a, 0xffff7a59, 0xff7b74ff,
                                        0xffec4fc6, 0xff9be15d, 0xff22c3e6, 0xfff5b83d };
}

juce::var toVar (const LooperProject& p)
{
    auto* root = new juce::DynamicObject();
    root->setProperty ("tamanho", (juce::int64) p.masterLength);
    root->setProperty ("sincronizar", p.sync);
    root->setProperty ("compassos", p.bars);
    root->setProperty ("volume", (double) p.gain);

    juce::Array<juce::var> loops;
    for (const auto& l : p.loops)
    {
        auto* o = new juce::DynamicObject();
        o->setProperty ("id", l.id);
        o->setProperty ("nome", l.name);
        o->setProperty ("cor", juce::String::toHexString ((juce::int64) l.colour));
        o->setProperty ("instrumento", l.sourceInstrumentId);
        o->setProperty ("multiplo", l.mult);
        o->setProperty ("volume", (double) l.gain);
        o->setProperty ("mudo", l.muted);
        juce::Array<juce::var> layers;
        for (const auto& f : l.layers)
            layers.add (f);
        o->setProperty ("camadas", layers);
        loops.add (juce::var (o));
    }
    root->setProperty ("loops", loops);
    return juce::var (root);
}

LooperProject fromVar (const juce::var& v)
{
    LooperProject p;
    if (! v.isObject())
        return p;
    p.masterLength = juce::jmax<juce::int64> (0, (juce::int64) v.getProperty ("tamanho", 0));
    p.sync = (bool) v.getProperty ("sincronizar", true);
    p.bars = juce::jlimit (0, 32, (int) v.getProperty ("compassos", 0));
    p.gain = juce::jlimit (0.0f, 2.0f, (float) (double) v.getProperty ("volume", 1.0));

    if (const auto* loops = v.getProperty ("loops", {}).getArray())
        for (const auto& lv : *loops)
        {
            LoopData l;
            l.id = lv.getProperty ("id", {}).toString();
            if (l.id.isEmpty())
                continue;
            l.name = lv.getProperty ("nome", {}).toString();
            const auto cor = lv.getProperty ("cor", {}).toString();
            l.colour = cor.isNotEmpty() ? (std::uint32_t) cor.getHexValue64() : loopColour ((int) p.loops.size());
            l.sourceInstrumentId = lv.getProperty ("instrumento", {}).toString();
            l.legacySourceTrackId = lv.getProperty ("faixa", {}).toString();
            const int m = (int) lv.getProperty ("multiplo", 1);
            l.mult = (m == 2 || m == 4 || m == 8) ? m : 1;
            l.gain = juce::jlimit (0.0f, 1.2f, (float) (double) lv.getProperty ("volume", 0.9));
            l.muted = (bool) lv.getProperty ("mudo", false);
            if (const auto* layers = lv.getProperty ("camadas", {}).getArray())
                for (const auto& f : *layers)
                    if (isLayerPath (f.toString()))
                        l.layers.push_back (f.toString());
            p.loops.push_back (std::move (l));
            if (p.loops.size() >= 12)
                break;
        }
    return p;
}

std::uint32_t loopColour (int index) noexcept
{
    return palette[(size_t) (((index % 8) + 8) % 8)];
}

juce::String layerFileName (const juce::String& loopId, int n)
{
    return "looper/" + loopId + "-" + juce::String (n) + ".wav";
}

int layerNumber (const juce::String& relativePath, const juce::String& loopId)
{
    const auto prefix = "looper/" + loopId + "-";
    if (! relativePath.startsWith (prefix) || ! relativePath.endsWithIgnoreCase (".wav"))
        return -1;
    const auto digits = relativePath.substring (prefix.length(), relativePath.length() - 4);
    return digits.isNotEmpty() && digits.containsOnly ("0123456789") ? digits.getIntValue() : -1;
}

bool isLayerPath (const juce::String& relativePath)
{
    if (! relativePath.startsWith ("looper/"))
        return false;
    const auto name = relativePath.substring (7);
    return name.isNotEmpty() && ! name.containsAnyOf ("/\\:") && ! name.contains ("..");
}

bool isLayerFileName (const juce::String& fileName)
{
    if (! fileName.endsWithIgnoreCase (".wav") || fileName.contains ("-mix-"))
        return false;
    const auto stem = fileName.dropLastCharacters (4);
    const auto digits = stem.fromLastOccurrenceOf ("-", false, false);
    return stem.contains ("-") && digits.isNotEmpty() && digits.containsOnly ("0123456789");
}

} // namespace bb::looper
