#pragma once

#include "timeline/Project.h"

#include <vector>

namespace bb::tl
{

// Edições em vários clipes de uma vez (mover, copiar, colar, apagar). false/vazio = nada mudou.
struct ClipboardClip
{
    int trackOffset = 0;          // linhas abaixo do primeiro clipe copiado
    Clip clip;                    // start relativo ao começo da cópia
};
using ClipClipboard = std::vector<ClipboardClip>;

// `tracksDown` pode ser negativo. Se algum clipe sairia das faixas ou antes do zero, o grupo todo para na borda.
bool moveClips (Project&, const std::vector<juce::String>& ids, SamplePos delta, int tracksDown);
bool deleteClips (Project&, const std::vector<juce::String>& ids);
ClipClipboard copyClips (const Project&, const std::vector<juce::String>& ids);
SamplePos clipboardLength (const ClipClipboard&);
// Cola com o começo em `at` e a primeira linha em `trackIndex`; sobrescreve o que estiver embaixo. Devolve os ids
// novos; vazio (projeto intacto) se faltarem faixas embaixo.
std::vector<juce::String> pasteClips (Project&, const ClipClipboard&, SamplePos at, int trackIndex);
int firstTrackOf (const Project&, const std::vector<juce::String>& ids);   // -1 = nenhum
bool setClipFades (Project&, const juce::String& clipId, SamplePos fadeIn, SamplePos fadeOut);

} // namespace bb::tl
