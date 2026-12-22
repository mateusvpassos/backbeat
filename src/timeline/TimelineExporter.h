#pragma once

#include "rec/MixExporter.h"
#include "timeline/Project.h"

namespace bb::tl
{

// Mixagem do projeto inteiro (de 0 até projectEnd) em um WAV estéreo 24 bits, fora do tempo real.
// Ganho/mudo/solo das faixas (com solo, só as soloed tocam; mudo vence); clipes `missing` ficam de fora.
// Pico acima de 0 dBFS: normaliza a -1 dBFS. `audioDir` é a pasta audio/ do projeto.
mixexport::Result exportProject (const Project&, const juce::File& audioDir, const juce::File& outFile,
                                 float masterGain, const std::function<bool (float)>& progress = {});

// Uma faixa por arquivo em `folder` ("01 Nome.wav"): as que soam na mixagem, todas do zero ao fim do projeto, para
// abrir alinhadas em outro programa. Se alguma passar de 0 dBFS, todas abaixam igual. tracksUsed = arquivos.
mixexport::Result exportTracks (const Project&, const juce::File& audioDir, const juce::File& folder,
                                const std::function<bool (float)>& progress = {});

} // namespace bb::tl
