#include "instruments/BuiltinInstrument.h"

namespace bb::inst
{

BuiltinInstrument::BuiltinInstrument (juce::String n, juce::String id)
    : juce::AudioPluginInstance (BusesProperties().withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      name (std::move (n)), identifier (std::move (id))
{
}

void BuiltinInstrument::fillInPluginDescription (juce::PluginDescription& d) const
{
    d.name = name;
    d.descriptiveName = name;
    d.pluginFormatName = "Backbeat";
    d.category = "Instrument";
    d.manufacturerName = "Backbeat";
    d.version = "1.0";
    d.fileOrIdentifier = identifier;
    d.uniqueId = d.deprecatedUid = identifier.hashCode();
    d.isInstrument = true;
    d.numInputChannels = 0;
    d.numOutputChannels = 2;
    d.hasSharedContainer = false;
}

bool BuiltinInstrument::isBusesLayoutSupported (const BusesLayout& layout) const
{
    return layout.inputBuses.isEmpty() && layout.outputBuses.size() == 1
        && layout.getMainOutputChannelSet() == juce::AudioChannelSet::stereo();
}

} // namespace bb::inst
